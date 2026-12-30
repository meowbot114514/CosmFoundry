#include "CosmPlayerController.h"
#include "Cosm3DMapPawn.h"
#include "CosmFlightState.h"
#include "CosmPlayerDebugMessage.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselActor.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "InputKeyEventArgs.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SViewport.h"

bool ACosmPlayerController::MapPointerBlocked() const
{
	return bVirtualControlPanelOpen || bDevConsoleOpen || MapBodyMenu.IsValid() || MapVesselMenu.IsValid()
		|| IsTransferPlannerPointerOver() || IsVisualizationPointerOver() || IsArchWindowPointerOver() || IsMonitorPointerOver();
}

bool ACosmPlayerController::InputKey(const FInputKeyEventArgs& Params)
{
	if (!bMapMode || !MapPawn || bDevConsoleOpen) { return Super::InputKey(Params); }
	const FKey Key = Params.Key;
	if (Params.Event == IE_Released && Key == EKeys::MiddleMouseButton) { bMapPan = false; }
	if (Params.Event != IE_Pressed && Params.Event != IE_DoubleClick) { return Super::InputKey(Params); }
	const bool bDragging = bManeuverTimeDragging || bManeuverHandleDragging;
	if (Key == EKeys::Escape && (bDragging || MapBodyMenu.IsValid() || MapVesselMenu.IsValid() || bMapPan))
	{
		bMapPan = bMapClickPending = bMapNodeMenuPending = false;
		EndManeuverHandleDrag(true);
		EndManeuverTimeDrag(true);
		CloseMapBodyMenu();
		return true;
	}
	const bool bCtrl = IsInputKeyDown(EKeys::LeftControl) || IsInputKeyDown(EKeys::RightControl)
		|| FSlateApplication::Get().GetModifierKeys().IsControlDown();
	if (Key == EKeys::Z && bCtrl)
	{
		if (!bDragging && !MapPointerBlocked()) { UndoMapEdit(); }
		return true;
	}
	if (Key == EKeys::LeftMouseButton && (MapBodyMenu.IsValid() || MapVesselMenu.IsValid()))
	{
		// A Slate button consumes its own press. A viewport press dismisses the menu.
		float X, Y;
		if (GetMousePosition(X, Y) && FPlatformTime::Seconds() - MapLastClickSec < 0.38
			&& (FVector2D(X, Y) - MapLastClick).Size() < 6.0)
		{
			const FCosmBodyHandle Body = MapBodyMenuSelection;
			AVessel* Ship = MapVesselMenuSelection.Get();
			if (Ship && MapMenuTemporaryRecord.IsNone()) { MapPawn->SmoothFocus([&] { MapPawn->SetFocusVessel(Ship); }); }
			else if (Body.IsValid()) { MapPawn->SmoothFocus([&] { MapPawn->SetFocusBody(Body); }); }
		}
		CloseMapBodyMenu();
		bMapBlockLook = true;
		return true;
	}
	if (!bDragging && !MapPointerBlocked())
	{
		if (Key == EKeys::RightMouseButton || Key == EKeys::LeftMouseButton) { bMapBlockLook = false; }
		if (Key == EKeys::BackSpace)
		{
			if (bCtrl) { ToggleDevConsole(); } else { MapPawn->PreviousFocus(); }
			return true;
		}
		if (Key == EKeys::Delete) { DeleteMapStage(); return true; }
		if (Key == EKeys::MiddleMouseButton)
		{
			float X, Y;
			if (GetMousePosition(X, Y))
			{
				LastMapMousePos = FVector2D(X, Y);
				bMapPan = true;
				bMapClickPending = false;
			}
			return true;
		}
		if (Key == EKeys::RightMouseButton)
		{
			FVector2D Center;
			float X, Y;
			if (MapPawn->HitTestManeuverTimeHandleAtScreen(this, Center) && GetMousePosition(X, Y))
			{
				MapNodeMenuStart = FVector2D(X, Y);
				bMapNodeMenuPending = true;
			}
		}
		if (Key == EKeys::LeftMouseButton && Params.Event == IE_DoubleClick)
		{
			OnConfirmPlacement();
			return true;
		}
	}
	return Super::InputKey(Params);
}

void ACosmPlayerController::UpdateMapPick()
{
	if (bMapClickPending && !bMapClickMoved) { return; }
	float X, Y;
	if (!MapPawn || bMapPan || bMapMouseDragging || bManeuverHandleDragging || bManeuverTimeDragging
		|| MapPointerBlocked() || MapPawn->GetHoveredManeuverHandle() >= 0 || MapPawn->IsManeuverTimeHandleHovered()
		|| !GetMousePosition(X, Y))
	{
		MapPicks.Reset();
		return;
	}
	const FVector2D Mouse(X, Y);
	const FCosmMapPick* Previous = GetMapPick();
	const int32 Stage = Previous ? Previous->Stage : INDEX_NONE;
	const FString Label = Previous ? Previous->Label : FString();
	const bool bKeep = Previous && (Mouse - MapPickAnchor).Size() < 4.0;
	MapPawn->CollectMapPicks(*this, Mouse, MapPicks);
	MapPickIndex = 0;
	if (bKeep)
	{
		const int32 Index = MapPicks.IndexOfByPredicate([&](const FCosmMapPick& P) { return P.Stage == Stage && P.Label == Label; });
		if (Index >= 0) { MapPickIndex = Index; }
	}
	else { MapPickAnchor = Mouse; }
}

bool ACosmPlayerController::CanEditMapPlan()
{
	return bMapMode && GetMapVessel() && CanIssueFlightCommand() && !GetFlightState().OwnsFlightControls()
		&& !GetFlightState().bWarpToTargetActive && !bManeuverHandleDragging && !bManeuverTimeDragging;
}

ACosmPlayerController::FMapPlan ACosmPlayerController::CaptureMapPlan() const
{
	FMapPlan Plan;
	GetManeuverNodeChain(Plan.Nodes);
	const auto& Flight = GetFlightState();
	Plan.Selected = Flight.SelectedManeuverStage;
	Plan.Owner = GetMapVessel();
	Plan.bBaseOverride = Flight.bNodeBaseOverride;
	Plan.Base = Flight.NodeBaseOverrideElements;
	Plan.Parent = Flight.NodeBaseOverrideParent;
	return Plan;
}

bool ACosmPlayerController::SameMapPlan(const FMapPlan& A, const FMapPlan& B)
{
	if (A.Owner != B.Owner || A.Nodes.Num() != B.Nodes.Num() || A.bBaseOverride != B.bBaseOverride) { return false; }
	for (int32 I = 0; I < A.Nodes.Num(); ++I)
	{
		const auto& Left = A.Nodes[I];
		const auto& Right = B.Nodes[I];
		if (Left.NodeTimeSec != Right.NodeTimeSec || Left.ParentBody.Handle != Right.ParentBody.Handle
			|| Left.ProgradeMps != Right.ProgradeMps || Left.NormalMps != Right.NormalMps
			|| Left.RadialMps != Right.RadialMps) { return false; }
	}
	return true;
}

void ACosmPlayerController::RestoreMapPlan(const FMapPlan& Plan)
{
	SetManeuverStages(Plan.Nodes);
	auto& Flight = GetFlightState();
	Flight.SelectedManeuverStage = Plan.Selected;
	Flight.bNodeBaseOverride = Plan.bBaseOverride;
	Flight.NodeBaseOverrideElements = Plan.Base;
	Flight.NodeBaseOverrideParent = Plan.Parent;
}

void ACosmPlayerController::RecordMapEdit(FMapPlan Before)
{
	if (!bMapMode || !Before.Owner.IsValid() || MatchesMapPlan(Before)) { return; }
	// VIS, automation or a burn can replace the plan between map gestures.
	if (!MapUndo.IsEmpty() && !SameMapPlan(Before, MapLastEdit)) { MapUndo.Reset(); }
	if (MapUndo.Num() >= 32) { MapUndo.RemoveAt(0); }
	MapUndo.Add(MoveTemp(Before));
	MapLastEdit = CaptureMapPlan();
}

void ACosmPlayerController::UndoMapEdit()
{
	if (!CanEditMapPlan() || MapUndo.IsEmpty()) { return; }
	if (!MatchesMapPlan(MapLastEdit)) { MapUndo.Reset(); return; }
	const FMapPlan Plan = MapUndo.Pop();
	RestoreMapPlan(Plan);
	MapLastEdit = Plan;
}

void ACosmPlayerController::DeleteMapStage()
{
	if (!CanEditMapPlan()) { return; }
	const FMapPlan Before = CaptureMapPlan();
	if (!Before.Nodes.IsValidIndex(Before.Selected)) { return; }
	auto Nodes = Before.Nodes;
	Nodes.RemoveAt(Before.Selected);
	SetManeuverStages(Nodes);
	if (Before.Selected < Nodes.Num() && !RebuildManeuverChain(Before.Selected, true))
	{
		RestoreMapPlan(Before);
		return;
	}
	RecordMapEdit(Before);
}

void ACosmPlayerController::ApplyOrbitPick(const FCosmMapPick& Pick)
{
	if (!CanEditMapPlan() || !Pick.bCanPlace || Pick.Vessel.Get() != GetMapVessel()) { return; }
	const auto* Time = GetWorld()->GetSubsystem<UCosmTimeSubsystem>();
	FOrbitalElements Live;
	FCosmBodyHandle Parent;
	if (!Time || Pick.TimeSec <= Time->GetUniverseTime() || !GetMapVessel()->GetOrbitElements(Live, Parent)
		|| Parent.Handle != Pick.Parent.Handle) { return; }
	const FMapPlan Before = CaptureMapPlan();
	if (Pick.Stage < 0 || Pick.Stage > Before.Nodes.Num()) { return; }
	auto Nodes = Before.Nodes;
	if (Pick.Stage == Nodes.Num())
	{
		FCosmManeuverNode& Node = Nodes.AddDefaulted_GetRef();
		Node.bValid = true;
		Node.NodeTimeSec = Pick.TimeSec;
	}
	else
	{
		const double Delta = Pick.TimeSec - Nodes[Pick.Stage].NodeTimeSec;
		for (int32 I = Pick.Stage; I < Nodes.Num(); ++I) { Nodes[I].NodeTimeSec += Delta; }
	}
	SetManeuverStages(Nodes);
	GetFlightState().SelectedManeuverStage = Pick.Stage;
	if (!RebuildManeuverChain(Pick.Stage, true)) { RestoreMapPlan(Before); return; }
	RecordMapEdit(Before);
}

void ACosmPlayerController::WarpToMapEvent(const FCosmMapPick& Pick)
{
	AVessel* Vessel = GetMapVessel();
	auto* Time = GetWorld()->GetSubsystem<UCosmTimeSubsystem>();
	FCosmBodyHandle Parent;
	FOrbitalElements Elements;
	if (!CanEditMapPlan() || !Pick.bCanWarp || !Time || Pick.Vessel.Get() != Vessel || !Vessel->IsOnRails()
		|| !Vessel->GetOrbitElements(Elements, Parent) || Parent.Handle != Pick.Parent.Handle
		|| Pick.TimeSec - Pick.WarpLeadSec <= Time->GetUniverseTime() + 1.0) { return; }
	FCosmManeuverNode Next;
	if (GetNextManeuverNode(Next) && Next.NodeTimeSec <= Pick.TimeSec) { return; }
	BeginTargetWarp(*Time, *Vessel, Pick.TimeSec - Pick.WarpLeadSec);
	GetFlightState().bWarpToMapEvent = true;
	GetFlightState().WarpEventParent = Parent;
	MapWarpIndexBeforeOpen = 0;
}

void ACosmPlayerController::OpenOrbitMenu(FVector2D Mouse, bool bNode)
{
	UGameViewportClient* Viewport = GetWorld()->GetGameViewport();
	if (!Viewport || !MapPawn || (!bNode && !GetMapPick())) { return; }
	const FCosmMapPick Pick = bNode ? FCosmMapPick() : *GetMapPick();
	const FMapPlan Before = CaptureMapPlan();
	CloseMapBodyMenu();
	TSharedRef<SVerticalBox> Items = SNew(SVerticalBox);
	auto Button = [&](FString Text, TFunction<void()> Action)
	{
		Items->AddSlot().AutoHeight().Padding(0, 1)
		[
			SNew(SButton).Text(FText::FromString(Text))
			.OnClicked_Lambda([this, Action]()
			{
				if (bMapMode && MapPawn) { Action(); }
				CloseMapBodyMenu();
				return FReply::Handled();
			})
		];
	};
	const bool bUnlocked = CanEditMapPlan();
	if (bNode)
	{
		Button(TEXT("MANEUVER PLANNER"), [this] { OpenVisualizationPanel(ECosmVizPanel::Maneuver); });
		if (bUnlocked && Before.Nodes.IsValidIndex(Before.Selected))
		{
			if (Before.Selected == 0)
			{
				Button(TEXT("WARP TO NODE"), [this, Before] { if (CanEditMapPlan() && MatchesMapPlan(Before) && GetSelectedManeuverStage() == 0) { WarpToManeuverNode(); } });
			}
			Button(TEXT("DELETE NODE"), [this, Before] { if (MatchesMapPlan(Before) && GetSelectedManeuverStage() == Before.Selected) { DeleteMapStage(); } });
		}
	}
	else if (Pick.Stage == INDEX_NONE)
	{
		Button(TEXT("FOCUS VESSEL"), [this, Pick] { if (Pick.Vessel.IsValid()) { MapPawn->SmoothFocus([&] { MapPawn->SetFocusVessel(Pick.Vessel.Get()); }); } });
		Button(TEXT("SET TARGET"), [this, Pick] { if (Pick.Vessel.IsValid()) { SetNavigationVesselTarget(Pick.Vessel.Get()); } });
	}
	else
	{
		Items->AddSlot().AutoHeight()[SNew(STextBlock).Text(FText::FromString(Pick.Label))];
		if (Pick.bCanPlace && bUnlocked && Pick.Stage <= Before.Nodes.Num())
		{
			const FString Caption = Pick.Stage == Before.Nodes.Num() ? FString(TEXT("ADD NODE"))
				: FString::Printf(TEXT("MOVE NODE %d HERE"), Pick.Stage + 1);
			Button(Caption, [this, Pick, Before] { if (MatchesMapPlan(Before)) { ApplyOrbitPick(Pick); } });
		}
		FCosmManeuverNode Next;
		if (Pick.bCanWarp && bUnlocked && GetMapVessel()->IsOnRails()
			&& (!GetNextManeuverNode(Next) || Next.NodeTimeSec > Pick.TimeSec))
		{
			const FString WarpCaption = Pick.WarpLeadSec > 0
				? FString::Printf(TEXT("WARP TO T-%.0fs"), Pick.WarpLeadSec) : FString(TEXT("WARP HERE"));
			Button(WarpCaption, [this, Pick] { WarpToMapEvent(Pick); });
		}
		Button(TEXT("CENTER VIEW"), [this, Pick] { MapPawn->CenterOnMapPoint(Pick.PositionCm); });
	}
	Button(TEXT("CANCEL"), [] {});
	FVector2D Size;
	Viewport->GetViewportSize(Size);
	if (const auto View = Viewport->GetGameViewportWidget())
	{
		const FVector2D Local = View->GetCachedGeometry().GetLocalSize();
		if (Size.GetMin() > 0 && Local.GetMin() > 0) { Mouse = Mouse * Local / Size; Size = Local; }
	}
	const double X = FMath::Clamp(Mouse.X + 14.0, 4.0, FMath::Max(4.0, Size.X - 220.0));
	const double Y = FMath::Clamp(Mouse.Y + 12.0, 4.0, FMath::Max(4.0, Size.Y - 165.0));
	TSharedRef<SConstraintCanvas> Canvas = SNew(SConstraintCanvas).Visibility(EVisibility::SelfHitTestInvisible);
	Canvas->AddSlot().Offset(FMargin(X, Y, 0, 0)).Alignment(FVector2D::ZeroVector).AutoSize(true)
	[
		SNew(SBorder).Padding(6)[Items]
	];
	Viewport->AddViewportWidgetContent(Canvas, 300);
	MapBodyMenu = Canvas;
}
