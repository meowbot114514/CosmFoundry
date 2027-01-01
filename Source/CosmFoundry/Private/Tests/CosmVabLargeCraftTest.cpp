#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/InstancedStaticMeshComponent.h"
#include "CosmPlayerController.h"
#include "CosmSessionSubsystem.h"
#include "CosmVabGraph.h"
#include "CosmVabHangar.h"
#include "CosmVabPawn.h"
#include "CosmVabSubsystem.h"
#include "CosmVabScreen.h"
#include "CosmVabCatalogView.h"
#include "CosmVesselActor.h"
#include "CosmVesselPartCatalog.h"
#include "CosmPlayMenuSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/World.h"
#include "Misc/Paths.h"
#include <limits>
#include "Misc/ScopeExit.h"
#include "UnrealClient.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmVabTransformPanelTest, "CosmFoundry.Vab.TransformPanel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmVabTransformPanelTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Transform test world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UCosmVabSubsystem* Vab = World->GetSubsystem<UCosmVabSubsystem>();
	Vab->Hangar = World->SpawnActor<ACosmVabHangar>();
	if (!TestNotNull(TEXT("Transform test hangar"), Vab->Hangar.Get()))
	{
		return false;
	}

	UPartDefinition* Tank = NewObject<UPartDefinition>(Vab);
	Tank->PartId = TEXT("transform_tank");
	Tank->Category = EPartCategory::FuelTank;
	Tank->Tank.CapacityKg = 1000.0;
	Tank->Physics.SizeM = FVector(2.5, 2.5, 6.0);
	Tank->Visual.MeshScaleM = Tank->Physics.SizeM;
	UPartDefinition* Fin = NewObject<UPartDefinition>(Vab);
	Fin->PartId = TEXT("transform_fin");
	Fin->Category = EPartCategory::Wing;
	Fin->Physics.SizeM = FVector(0.2, 2.0, 2.0);
	Fin->Visual.MeshScaleM = Fin->Physics.SizeM;

	auto AddManual = [Vab](UPartDefinition* Def, const FTransform& Transform,
		int32 Stage, int32 Parent, ECosmVabAttach Attach,
		int32 Group, int32 SymIndex, int32 SymCount, ECosmVabSymmetryMode Mode)
	{
		FCosmVabPart& P = Vab->Parts.AddDefaulted_GetRef();
		P.Links.InstanceId = FGuid::NewGuid();
		P.Part = Def;
		P.PartId = Def->PartId;
		P.Transform = Transform;
		P.Stage = Stage;
		P.Parent = Parent;
		P.ParentAttach = Attach;
		P.SymmetryGroup = Group;
		P.SymmetryIndex = SymIndex;
		P.SymmetryCount = SymCount;
		P.SymmetryMode = Mode;
		return Vab->Parts.Num() - 1;
	};
	const FTransform FinRot(FRotator::ZeroRotator, FVector::ZeroVector, Fin->GetVisualScaleM());
	auto MakeFin = [&](const FVector& Loc)
	{
		return FTransform(FinRot.GetRotation(), Loc, FinRot.GetScale3D());
	};
	const int32 Root = AddManual(Tank, FTransform(FRotator::ZeroRotator,
		FVector(0.0, 0.0, 180.0), Tank->GetVisualScaleM()), 0, INDEX_NONE,
		ECosmVabAttach::Root, INDEX_NONE, 0, 1, ECosmVabSymmetryMode::Radial);
	const int32 FinA = AddManual(Fin, MakeFin(FVector(100.0, 0.0, 180.0)), 0, Root,
		ECosmVabAttach::Radial, 10, 0, 2, ECosmVabSymmetryMode::MirrorX);
	const int32 FinAChild = AddManual(Fin, MakeFin(FVector(140.0, 0.0, 220.0)), 0, FinA,
		ECosmVabAttach::Radial, INDEX_NONE, 0, 1, ECosmVabSymmetryMode::Radial);
	const int32 FinB = AddManual(Fin, MakeFin(FVector(-100.0, 0.0, 180.0)), 0, Root,
		ECosmVabAttach::Radial, 10, 1, 2, ECosmVabSymmetryMode::MirrorX);
	const int32 FinBChild = AddManual(Fin, MakeFin(FVector(-140.0, 0.0, 220.0)), 0, FinB,
		ECosmVabAttach::Radial, INDEX_NONE, 0, 1, ECosmVabSymmetryMode::Radial);
	TArray<int32> Radial;
	const FVector RadialOffsets[4] = {
		FVector(100, 0, 180), FVector(0, 100, 180),
		FVector(-100, 0, 180), FVector(0, -100, 180)
	};
	for (int32 I = 0; I < 4; ++I)
	{
		Radial.Add(AddManual(Fin, MakeFin(RadialOffsets[I]), 0, Root,
			ECosmVabAttach::Radial, 11, I, 4, ECosmVabSymmetryMode::Radial));
	}
	Vab->RefreshCraft();

	auto CheckLoc = [this, Vab](const TCHAR* What, int32 Index, const FVector& Expected)
	{
		TestTrue(*FString::Printf(TEXT("%s (%d -> %s)"), What, Index, *Expected.ToString()),
			Vab->Parts.IsValidIndex(Index)
			&& Vab->Parts[Index].Transform.GetLocation().Equals(Expected, 0.02));
	};
	auto CheckYaw = [this, Vab](const TCHAR* What, int32 Index, double Expected)
	{
		TestTrue(*FString::Printf(TEXT("%s (%d yaw %.2f)"), What, Index, Expected),
			Vab->Parts.IsValidIndex(Index)
			&& FMath::IsNearlyEqual(Vab->Parts[Index].Transform.Rotator().Yaw, Expected, 0.05));
	};

	// Absolute numeric location on the root moves its subtree.
	const FCosmStaticStability InitialAero = Vab->GetAeroPreview();
	TestTrue(TEXT("Connected preview resolves a pressure centre"), InitialAero.bHasPressure);
	Vab->SetSelectedIndex(Root);
	TestEqual(TEXT("Transform field text reflects selection"),
		Vab->GetTransformFieldText(ECosmVabTransformField::LocationX), FString(TEXT("0.00")));
	TestTrue(TEXT("Set root X to 20"), Vab->SetSelectedTransformField(
		ECosmVabTransformField::LocationX, 20.0));
	CheckLoc(TEXT("Root moved to X=20"), Root, FVector(20, 0, 180));
	CheckLoc(TEXT("FinA subtree follows root"), FinA, FVector(120, 0, 180));
	CheckLoc(TEXT("FinA child follows root"), FinAChild, FVector(160, 0, 220));
	CheckLoc(TEXT("FinB subtree follows root"), FinB, FVector(-80, 0, 180));
	CheckLoc(TEXT("FinB child follows root"), FinBChild, FVector(-120, 0, 220));
	CheckLoc(TEXT("Radial child follows root"), Radial[0], FVector(120, 0, 180));
	TestTrue(TEXT("CM marker tracks root translations in metres"),
		Vab->GetAeroPreview().CenterM.Equals(InitialAero.CenterM + FVector(0.2,0,0), 1.e-6));
	TestTrue(TEXT("Translating the whole craft preserves the static margin"),
		FMath::IsNearlyEqual(Vab->GetAeroPreview().Margin, InitialAero.Margin, 1.e-6));
	Vab->Undo();
	TestTrue(TEXT("Undo restores the pressure marker"),
		Vab->GetAeroPreview().PressureM.Equals(InitialAero.PressureM, 1.e-6));
	CheckLoc(TEXT("Undo restores root"), Root, FVector(0, 0, 180));
	CheckLoc(TEXT("Undo restores FinA child"), FinAChild, FVector(140, 0, 220));

	// Numeric location on a mirror member maps the delta through the mirror.
	Vab->SetSelectedIndex(FinA);
	TestTrue(TEXT("Set FinA X to 130"), Vab->SetSelectedTransformField(
		ECosmVabTransformField::LocationX, 130.0));
	CheckLoc(TEXT("FinA moved to X=130"), FinA, FVector(130, 0, 180));
	CheckLoc(TEXT("FinA child moved with it"), FinAChild, FVector(170, 0, 220));
	CheckLoc(TEXT("Mirror peer gets flipped delta"), FinB, FVector(-130, 0, 180));
	CheckLoc(TEXT("Mirror peer child follows peer"), FinBChild, FVector(-170, 0, 220));
	CheckLoc(TEXT("Root stays put"), Root, FVector(0, 0, 180));

	// Numeric yaw mirrors to the opposite angle on a MirrorX peer without
	// moving centres.
	TestTrue(TEXT("Set FinA yaw 30"), Vab->SetSelectedTransformField(
		ECosmVabTransformField::Yaw, 30.0));
	TestEqual(TEXT("Yaw text shows 30.0"),
		Vab->GetTransformFieldText(ECosmVabTransformField::Yaw), FString(TEXT("30.0")));
	CheckYaw(TEXT("FinA yaw 30"), FinA, 30.0);
	CheckYaw(TEXT("Mirror peer yaw -30"), FinB, -30.0);
	CheckLoc(TEXT("Rotation keeps FinA centre"), FinA, FVector(130, 0, 180));
	CheckLoc(TEXT("Rotation keeps mirror peer centre"), FinB, FVector(-130, 0, 180));

	// Radial group maps translation delta by the group's angular step.
	Vab->SetSelectedIndex(Radial[0]);
	TestTrue(TEXT("Set radial peer X to 120"), Vab->SetSelectedTransformField(
		ECosmVabTransformField::LocationX, 120.0));
	CheckLoc(TEXT("Radial 0 expands +X"), Radial[0], FVector(120, 0, 180));
	CheckLoc(TEXT("Radial 1 rotates delta to +Y"), Radial[1], FVector(0, 120, 180));
	CheckLoc(TEXT("Radial 2 rotates delta to -X"), Radial[2], FVector(-120, 0, 180));
	CheckLoc(TEXT("Radial 3 rotates delta to -Y"), Radial[3], FVector(0, -120, 180));

	// Stage edits follow the linked symmetry group.
	Vab->SetSelectedIndex(FinA);
	Vab->MoveSelectedStage(1);
	TestEqual(TEXT("FinA stage moved"), Vab->Parts[FinA].Stage, 1);
	TestEqual(TEXT("Mirror peer stage moved"), Vab->Parts[FinB].Stage, 1);
	TestEqual(TEXT("Radial stage unchanged"), Vab->Parts[Radial[0]].Stage, 0);

	// Disabling the link edits only the selected part's subtree.
	Vab->ToggleSymmetryLink();
	TestFalse(TEXT("Symmetry link can be disabled"), Vab->IsSymmetryLinkEnabled());
	const FVector PeerBefore = Vab->Parts[FinB].Transform.GetLocation();
	const FVector ChildBefore = Vab->Parts[FinAChild].Transform.GetLocation();
	TestTrue(TEXT("Set FinA X to 140 with link off"), Vab->SetSelectedTransformField(
		ECosmVabTransformField::LocationX, 140.0));
	CheckLoc(TEXT("Linked-off FinA moved"), FinA, FVector(140, 0, 180));
	TestTrue(TEXT("Linked-off FinA child moved with its part"),
		Vab->Parts[FinAChild].Transform.GetLocation().Equals(
			ChildBefore + FVector(10.0, 0.0, 0.0), 0.02));
	CheckLoc(TEXT("Linked-off mirror peer stayed"), FinB, PeerBefore);
	Vab->ToggleSymmetryLink();
	TestTrue(TEXT("Symmetry link re-enabled"), Vab->IsSymmetryLinkEnabled());

	// Linked delete removes both group subtrees, Undo restores them.
	const int32 BeforeDelete = Vab->Parts.Num();
	Vab->SetSelectedIndex(FinA);
	Vab->DeleteSelected();
	TestEqual(TEXT("Linked delete removes both group subtrees"),
		Vab->Parts.Num(), BeforeDelete - 4);
	Vab->Undo();
	TestEqual(TEXT("Undo restores deleted symmetry group"), Vab->Parts.Num(), BeforeDelete);

	// Validation rejects non-finite and out-of-range inputs without mutation.
	Vab->SetSelectedIndex(FinA);
	const FTransform BeforeInvalid = Vab->Parts[FinA].Transform;
	TestFalse(TEXT("NaN transform rejected"), Vab->SetSelectedTransformField(
		ECosmVabTransformField::Yaw, std::numeric_limits<double>::quiet_NaN()));
	TestFalse(TEXT("Out-of-range location rejected"), Vab->SetSelectedTransformField(
		ECosmVabTransformField::LocationX, 60000.0));
	TestTrue(TEXT("Rejected edits do not mutate transform"),
		Vab->Parts[FinA].Transform.GetLocation().Equals(BeforeInvalid.GetLocation(), 1.0e-6));

	// An X handle must not round Y/Z or detach the branch before release.
	Vab->bInVab = true;
	Vab->Parts[FinA].Transform.SetLocation(FVector(143, 11, 183));
	const auto BeforeDrag = Vab->Parts[FinA].Transform;
	const int32 History = Vab->UndoStack.Num();
	auto BeginX = [&]()
	{
		Vab->GizmoSubtree = {FinA, FinAChild};
		Vab->GizmoStartTransforms = {Vab->Parts[FinA].Transform, Vab->Parts[FinAChild].Transform};
		Vab->GizmoMode = ECosmVabGizmoMode::AxisX;
		Vab->GizmoAxisLocal = FVector::ForwardVector;
		Vab->GizmoStartCenter = BeforeDrag.GetLocation();
		Vab->bGizmoDragging = Vab->bGizmoDetached = true;
		Vab->bDragTransformCurrent = false;
		Vab->bDragSnapActive = true;
		Vab->Interaction = ECosmVabInteraction::GizmoDrag;
	};
	BeginX();
	Vab->ApplyGizmoTranslation(31.0);
	CheckLoc(TEXT("Grid rounds only the active axis"), FinA, FVector(170,11,183));
	TestTrue(TEXT("Cancel restores the moving subtree"), Vab->CancelActiveEdit());
	TestTrue(TEXT("Cancelled move leaves history and attachment intact"),
		Vab->UndoStack.Num() == History && Vab->Parts[FinA].Parent == Root
		&& Vab->Parts[FinA].Transform.Equals(BeforeDrag));
	BeginX();
	Vab->bDragSnapActive = false;
	Vab->ApplyGizmoTranslation(31.0);
	CheckLoc(TEXT("Bypass keeps fractional grid position"), FinA, FVector(174,11,183));
	Vab->EndGizmoDrag();
	TestEqual(TEXT("One committed drag adds one undo"), Vab->UndoStack.Num(), History+1);
	Vab->Undo();
	TestTrue(TEXT("Undo restores branch and pose"), Vab->Parts[FinA].Parent == Root
		&& Vab->Parts[FinA].Transform.Equals(BeforeDrag));
	Vab->bInVab = false;
	return true;
}

	// Ensure the panel/API mapping stays grounded even when no renderer is present.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmVabLargeCraftPreviewTest, "CosmFoundry.Vab.LargeCraftPreview",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmVabLargeCraftPreviewTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	UCosmVabSubsystem* Vab = World->GetSubsystem<UCosmVabSubsystem>();
	Vab->Hangar = World->SpawnActor<ACosmVabHangar>();
	if (!TestNotNull(TEXT("Hangar"), Vab->Hangar.Get()))
	{
		return false;
	}
	UPartDefinition* Tank = NewObject<UPartDefinition>(Vab);
	Tank->PartId = TEXT("tank_s_long");
	Tank->Category = EPartCategory::FuelTank;
	Tank->Tank.CapacityKg = 4109.0;
	Tank->Physics.SizeM = FVector(1.25, 1.25, 3.6);
	Tank->Visual.MeshScaleM = Tank->Physics.SizeM;
	Tank->bConfigMigrated = true;

	// The last (top) part is the root. Every parent is after its child in
	// the serialized array, which used to require retracing the whole stack.
	constexpr int32 Count = 10000;
	for (int32 I = 0; I < Count; ++I)
	{
		FCosmVabPart& Part = Vab->Parts.AddDefaulted_GetRef();
		Part.Part = Tank;
		Part.PartId = Tank->PartId;
		Part.Transform = FTransform(FQuat::Identity, FVector(0.0, 0.0, I * 360.0), Tank->GetVisualScaleM());
		Part.Parent = I + 1 < Count ? I + 1 : INDEX_NONE;
		Part.ParentAttach = ECosmVabAttach::Bottom;
	}
	TestEqual(TEXT("Ten thousand parent links validate"), CosmVabGraph::FindInvalidParentChain(Vab->Parts), INDEX_NONE);
	Vab->Parts.Last().Parent = 0;
	TestEqual(TEXT("A cycle at the far end is rejected"), CosmVabGraph::FindInvalidParentChain(Vab->Parts), 0);
	Vab->Parts.Last().Parent = INDEX_NONE;

	// Legacy recipes store transforms only. A separated copy lies on the
	// negative side of the grid and must stay outside the inferred tree.
	TArray<FCosmVabPart> Legacy = Vab->Parts;
	for (FCosmVabPart& Part : Legacy)
	{
		Part.Parent = INDEX_NONE;
	}
	Legacy[0].Transform.AddToTranslation(FVector(-12345, 0, 0));
	const double InferenceStart = FPlatformTime::Seconds();
	CosmVabGraph::InferParentLinks(Legacy);
	const double InferenceMs = (FPlatformTime::Seconds() - InferenceStart) * 1000.0;
	bool bLegacyLinksMatch = Legacy[0].Parent == INDEX_NONE && Legacy.Last().Parent == INDEX_NONE;
	for (int32 I = 1; I < Count - 1; ++I)
	{
		bLegacyLinksMatch &= Legacy[I].Parent == I + 1;
	}
	TestTrue(TEXT("Legacy stack inference preserves the entire chain and detached part"), bLegacyLinksMatch);
	// Mix a transform-only contact into the explicitly attached ship.
	Vab->Parts[Count / 2].Parent = INDEX_NONE;

	const double BuildStart = FPlatformTime::Seconds();
	Vab->RefreshCraft();
	const double BuildMs = (FPlatformTime::Seconds() - BuildStart) * 1000.0;
	TestEqual(TEXT("Connected part count"), Vab->GetConnectedPartCount(), Count);
	TestTrue(TEXT("Large connected stacks retain finite aero estimates"),
		Vab->GetAeroPreview().bHasPressure && FMath::IsFinite(Vab->GetAeroPreview().Margin));
	if (!TestEqual(TEXT("Identical previews share one batch"), Vab->PreviewBatches.Num(), 1))
	{
		return false;
	}
	UInstancedStaticMeshComponent* Batch = Vab->PreviewBatches[0].Mesh;
	TestEqual(TEXT("All preview instances built"), Batch->GetInstanceCount(), Count);
	TestEqual(TEXT("Tank detail layers batch together"), Vab->GetDetailPreviewBatchCount(), 1);
	TestEqual(TEXT("Each tank contributes two detail instances"),
		Vab->GetDetailPreviewInstanceCount(), Count * 2);
	if (!TestEqual(TEXT("All connected parts exported"), Vab->PreviewDefinition->Parts.Num(), Count))
	{
		return false;
	}
	TestTrue(TEXT("Exported instances share their stock definition"),
		Vab->PreviewDefinition->Parts[0].Part == Vab->PreviewDefinition->Parts.Last().Part);

	TestTrue(TEXT("Child occupies its parent's bottom socket"), Vab->IsNodeOccupied(1, ECosmVabAttach::Bottom));
	TestFalse(TEXT("Top socket is free"), Vab->IsNodeOccupied(1, ECosmVabAttach::Top));
	Vab->SetSelectedIndex(0);
	TestTrue(TEXT("Selected part shows a highlight overlay"), Vab->IsSelectionHighlightVisible());
	TestTrue(TEXT("Selected part exposes free node markers"), Vab->GetNodeMarkerCount() >= 1);
	TestEqual(TEXT("Selection highlight does not rebuild detail batches"),
		Vab->GetDetailPreviewInstanceCount(), Count * 2);
	TestFalse(TEXT("Hover highlight stays hidden without a hovered part"),
		Vab->IsHoverHighlightVisible());
	const FTransform Original = Vab->Parts[0].Transform;
	Vab->Parts[0].Transform.AddToTranslation(FVector(-20, 0, 0));
	FVector Adjustment;
	int32 SnapParent;
	ECosmVabAttach Side;
	TestTrue(TEXT("Snap crosses a grid cell boundary"),
		Vab->FindGizmoSnap(Adjustment, SnapParent, Side, {0}, 70.0));
	TestEqual(TEXT("Local snap finds the adjacent tank"), SnapParent, 1);
	TestTrue(TEXT("Snap aligns the axial nodes"), Adjustment.Equals(FVector(20, 0, 0), 0.01));
	Vab->Parts[0].Transform = Original;

	auto HitIndexAt = [&](int32 I)
	{
		const FVector Center = Vab->Hangar->GetCraftRoot()->GetComponentTransform().TransformPosition(
			FVector(0.0, 0.0, I * 360.0));
		FHitResult Hit;
		World->LineTraceSingleByChannel(Hit, Center + FVector(200, 0, 0), Center, ECC_Visibility);
		return Vab->GetHitPartIndex(Hit);
	};
	TestEqual(TEXT("Visibility trace picks one concrete part"), HitIndexAt(210), 210);
	Vab->SetSelectedIndex(99);
	Vab->DeleteSelected();
	TestEqual(TEXT("Deleting a subtree removes its 100 parts"), Vab->Parts.Num(), Count - 100);
	TestEqual(TEXT("Deleting a subtree rebuilds surviving details"),
		Vab->GetDetailPreviewInstanceCount(), (Count - 100) * 2);
	TestTrue(TEXT("Edits reuse the existing preview component"), Vab->PreviewBatches[0].Mesh.Get() == Batch);
	TestEqual(TEXT("Picking follows compacted indices"), HitIndexAt(210), 110);
	Vab->Undo();
	TestEqual(TEXT("Undo restores original picking"), HitIndexAt(210), 210);

	Vab->Parts[0].Parent = INDEX_NONE;
	Vab->Parts[0].Transform.AddToTranslation(FVector(-12345, 0, 0));
	Vab->RefreshCraft();
	TestEqual(TEXT("Detached part omitted from launch"), Vab->PreviewDefinition->Parts.Num(), Count - 1);
	TestTrue(TEXT("Detached part omitted from mass and pressure preview"),
		FMath::IsNearlyZero(Vab->GetAeroPreview().CenterM.X)
		&& FMath::IsNearlyZero(Vab->GetAeroPreview().PressureM.X));
	TestEqual(TEXT("Detached tint has a second batch"), Vab->PreviewBatches.Num(), 2);
	TestEqual(TEXT("Detached parts do not draw detail layers"),
		Vab->GetDetailPreviewInstanceCount(), (Count - 1) * 2);
	AddInfo(FString::Printf(TEXT("10,000 parts: legacy contact inference %.2f ms, initial selectable preview and stats %.2f ms"), InferenceMs, BuildMs));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmVabEditorPlayTest, "CosmFoundry.Rendered.VabEditor",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FCosmVabEditorPlayTest::RunTest(const FString& Parameters)
{
	AddCommand(new FFunctionLatentCommand([this, Step = -1, PreviousWorld = TWeakObjectPtr<UWorld>(),
		BeforeOrbit = FVector2D::ZeroVector,
		ShotWait = 0,
		bShotStarted = false,
		bShotRequested = false,
		Phase = 0, PhaseWait = 0, FairingIndex = -1,
		CamLoc0 = FVector::ZeroVector, CamRot0 = FRotator::ZeroRotator,
		Focus0 = FVector::ZeroVector, Dist0 = 0.0f, Summary0 = FString(),
		Deadline = FPlatformTime::Seconds() + 120.0]() mutable
	{
		UWorld* World = GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
		ACosmPlayerController* PC = World && World->HasBegunPlay()
			? Cast<ACosmPlayerController>(World->GetFirstPlayerController()) : nullptr;
		UCosmVabSubsystem* Vab = PC ? World->GetSubsystem<UCosmVabSubsystem>() : nullptr;
		ON_SCOPE_EXIT
		{
			if (Vab && Vab->IsInVab() && HasAnyErrors())
			{
				Vab->ExitVab(false);
			}
		};
		if (FPlatformTime::Seconds() > Deadline)
		{
			AddError(FString::Printf(TEXT("Timed out waiting for the VAB viewport at step %d"), Step));
			return true;
		}
		if (!Vab || World == PreviousWorld.Get())
		{
			return false;
		}
		if (HasAnyErrors())
		{
			// The scope exit above already left the bay after a failed check.
			return true;
		}
		if (Step < 0)
		{
			PreviousWorld = World;
			auto* Session = World->GetGameInstance()->GetSubsystem<UCosmSessionSubsystem>();
			Session->bSurfaceMode = false;
			Session->Landing = FCosmLandingSite{};
			Session->FlightHandoff = FCosmFlightHandoff{};
			Session->HandoffCraft = nullptr;
			Session->SpaceTimeSec = 0.0;
			UGameplayStatics::OpenLevel(World, TEXT("/Engine/Maps/Entry"));
			++Step;
			return false;
		}
		if (Step == 0)
		{
			if (!Cast<AVessel>(PC->GetPawn()))
			{
				PC->CosmPossessVessel();
				return false;
			}
			if (!TestTrue(TEXT("Open the editor on the possessed ship"), Vab->EnterVab(PC)))
			{
				return true;
			}
			TestTrue(TEXT("VAB entry samples the launch construct"), Vab->GetAeroPreview().bHasPressure);
			const auto Screen = StaticCastSharedPtr<SCosmVabScreen>(Vab->ScreenWidget);
			if (!TestTrue(TEXT("Rendered VAB owns a catalog scene"), Screen && Screen->CatalogView)) { return true; }
			int32 PreviewCount = 0;
			for (const auto& Entry : Vab->GetCatalog())
			{
				const auto* Brush = Entry ? Screen->CatalogView->Image(Entry->PartId) : nullptr;
				if (Brush && Brush->GetResourceObject()) { ++PreviewCount; }
			}
			AddInfo(FString::Printf(TEXT("VAB catalog meshes %d/%d"), PreviewCount, Vab->GetCatalog().Num()));
			TestEqual(TEXT("Every available part has a mesh preview"), PreviewCount, Vab->GetCatalog().Num());
			const FName PreviewId(TEXT("tank_s_long"));
			auto& View = *Screen->CatalogView;
			const auto* StaticImage = View.Image(PreviewId);
			View.Hover(PreviewId, true);
			View.Tick(FPlatformTime::Seconds() + 0.4);
			const auto* RotatingImage = View.Image(PreviewId);
			TestTrue(TEXT("Hover activates the isolated rotating part"), StaticImage && RotatingImage
				&& StaticImage->GetResourceObject() != RotatingImage->GetResourceObject());
			View.Hover(PreviewId, false);
			TestTrue(TEXT("Leaving returns to the atlas"), View.Image(PreviewId) == StaticImage);
			const auto& Events = Vab->GetReleaseEvents();
			if (!TestTrue(TEXT("Stock craft has two release slots"), Events.Num() >= 2))
			{
				return true;
			}
			const int32 Promoted = Events[1].PartIndex;
			TestTrue(TEXT("Move a release event to slot zero"), Vab->MoveReleaseToIndex(Promoted, 0));
			TestEqual(TEXT("Release chip reflects its new slot"), Events[0].PartIndex, Promoted);
			Vab->NewEmptyCraft();
			Vab->SetPendingPart(TEXT("tank_s_long"));
			Vab->AttachPending(ECosmVabAttach::Top);
			const FTransform Root = Vab->Hangar->GetCraftRoot()->GetComponentTransform();
			// Interior camera focus is clamped to 10 m above the floor. Keep the
			// low stack visible above the stage strip at the normal editing zoom.
			Vab->VabPawn->FocusOn(Root.TransformPosition(FVector(0, 0, 360)), 3500.0f);
			++Step;
			return false;
		}

		const FTransform Root = Vab->Hangar->GetCraftRoot()->GetComponentTransform();
		auto Project = [&](const FVector& Local, FVector2D& Screen)
		{
			return UGameplayStatics::ProjectWorldToScreen(PC, Root.TransformPosition(Local), Screen, true);
		};
		auto CheckSocket = [&](const FVector2D& Screen, int32 ExpectedPart, ECosmVabAttach ExpectedSide)
		{
			int32 Parent;
			ECosmVabAttach Side;
			FVector Direction;
			return Vab->FindNearestFreeNode(Screen, Parent, Side, Direction, 0.5)
				&& Parent == ExpectedPart && Side == ExpectedSide;
		};
		if (Step == 1)
		{
			FVector2D CM, CP;
			TestTrue(TEXT("Mass and pressure project into the active VAB camera"),
				Vab->ProjectAeroMarker(false, CM) && Vab->ProjectAeroMarker(true, CP)
				&& !CM.ContainsNaN() && !CP.ContainsNaN());
			FVector2D Top, Center;
			if (!Project(CosmVabGraph::GetNodeLocal(Vab->Parts[0], true), Top)
				|| !Project(Vab->Parts[0].Transform.GetLocation(), Center))
			{
				return false;
			}
			if (!TestTrue(TEXT("Root top projects to a free socket"), CheckSocket(Top, 0, ECosmVabAttach::Top)))
			{
				return true;
			}
			// Miss the mesh and place through the same screen-space fallback as a catalog drop.
			const FVector2D Drop = Top + (Top - Center).GetSafeNormal() * 45.0;
			FCosmVabDropTarget Target;
			Vab->ToggleSnap();
			TestTrue(TEXT("A disabled snap leaves even the exact socket free"),
				Vab->ComputeDropTarget(TEXT("tank_s_long"), Top, Target) && Target.bValid && !Target.bAttach);
			Vab->ToggleSnap();
			TestTrue(TEXT("Fallback marker is the actual world socket"),
				Vab->ComputeDropTarget(TEXT("tank_s_long"), Drop, Target) && Target.bAttach
				&& Target.ContactPoint.Equals(Root.TransformPosition(CosmVabGraph::GetNodeLocal(Vab->Parts[0], true)), 0.1));
			int32 Width, Height;
			PC->GetViewportSize(Width, Height);
			if (!TestTrue(FString::Printf(TEXT("Drop point %s is in the %dx%d build area (tank top %s)"),
				*Drop.ToString(), Width, Height, *Top.ToString()), Vab->IsScreenInBuildArea(Drop))
				|| !TestTrue(TEXT("Drop a tank above the visible stack"), Vab->DropPartAtScreen(TEXT("tank_s_long"), Drop))
				|| !TestEqual(TEXT("Dropped tank connected"), Vab->GetConnectedPartCount(), 2))
			{
				return true;
			}
			TestEqual(TEXT("Drop attached to the top"), Vab->Parts[1].ParentAttach, ECosmVabAttach::Top);
			TestTrue(TEXT("Occupying the root socket updates projected nodes"),
				CheckSocket(Top, 1, ECosmVabAttach::Bottom));

			Vab->SetSelectedIndex(1);
			Vab->SetSymmetryMode(ECosmVabSymmetryMode::MirrorX);
			Vab->SetPendingPart(TEXT("fin_basic"));
			const FVector TankCenter = Vab->Parts[1].Transform.GetLocation();
			Vab->AttachToPart(1, ECosmVabAttach::Radial, Root.TransformPosition(TankCenter + FVector(100, 0, 0)));
			if (!TestEqual(TEXT("Mirror placement creates two fins"), Vab->Parts.Num(), 4))
			{
				return true;
			}
			const FVector First = Vab->Parts[2].Transform.GetLocation();
			const FVector Mirror = Vab->Parts[3].Transform.GetLocation();
			TestTrue(TEXT("World-space contact lands on the tank's local +X side"), First.X > 0
				&& FMath::IsNearlyEqual(First.Y, TankCenter.Y, 0.01));
			TestTrue(TEXT("Fins sit on opposite sides"), FVector(-First.X, First.Y, First.Z).Equals(Mirror, 0.01));
			TestTrue(TEXT("An occupied radial slot accepts its own branch only"),
				Vab->RadialSlotTaken(1, FVector::ForwardVector)
				&& !Vab->RadialSlotTaken(1, FVector::ForwardVector, 2));
			for (int32 I = 2; I < 4; ++I)
			{
				const FTransform& Fin = Vab->Parts[I].Transform;
				TestTrue(TEXT("Mirrored roots face the tank"), Fin.GetUnitAxis(EAxis::Y).Equals(
					(Fin.GetLocation() - TankCenter).GetSafeNormal(), 0.001));
			}
			TestTrue(TEXT("Mirroring preserves fin dimensions on a scaled tank"),
				Vab->Parts[2].Transform.GetScale3D().Equals(Vab->Parts[3].Transform.GetScale3D(), 0.001));
			Vab->SetSelectedIndex(0);
			Vab->SetSymmetryMode(ECosmVabSymmetryMode::Radial);
			Vab->SetSymmetry(3);
			Vab->SetPendingPart(TEXT("fin_basic"));
			Vab->AttachPending(ECosmVabAttach::Radial);
			if (!TestEqual(TEXT("Three radial copies join the stack"), Vab->GetConnectedPartCount(), 7))
			{
				return true;
			}
			const FVector Base = Vab->Parts[0].Transform.GetLocation();
			const FVector FirstOffset = Vab->Parts[4].Transform.GetLocation() - Base;
			for (int32 I = 4; I < 7; ++I)
			{
				const FTransform& Fin = Vab->Parts[I].Transform;
				TestTrue(TEXT("Radial roots face the tank"), Fin.GetUnitAxis(EAxis::Y).Equals(
					(Fin.GetLocation() - Base).GetSafeNormal(), 0.001));
			}
			for (int32 I = 1; I < 3; ++I)
			{
				const FVector Expected = Base + FirstOffset.RotateAngleAxis(120.0 * I, FVector::UpVector);
				TestTrue(TEXT("Radial copy at 120 degree interval"), Vab->Parts[4 + I].Transform.GetLocation().Equals(Expected, 0.01));
			}
			Project(CosmVabGraph::GetNodeLocal(Vab->Parts[2], true), BeforeOrbit);
			TestTrue(TEXT("Fin socket is selectable before orbit"), CheckSocket(BeforeOrbit, 2, ECosmVabAttach::Top));

			// P0 ghost feedback: catalog drag creates an emissive ghost and
			// distinguishes attach (green), free (amber) and invalid (red/hidden).
			Vab->NotifyCatalogPressed(TEXT("engine_terrier"));
			Vab->BeginCatalogDrag();
			if (!TestNotNull(TEXT("Catalog drag creates a ghost part"), Vab->DragPart.Get()))
			{
				return true;
			}
			FCosmVabDropTarget FreeTarget;
			FreeTarget.bValid = true;
			FreeTarget.Transform = FTransform(FRotator::ZeroRotator,
				FVector(0.0, 0.0, 900.0), FVector(1.5, 1.5, 2.6));
			Vab->UpdateGhostPreview(FreeTarget);
			TestEqual(TEXT("Free placement ghost state"), Vab->GetGhostStateText(), FString(TEXT("free")));
			TestTrue(TEXT("Free ghost is amber and visible"), Vab->IsGhostPreviewVisible()
				&& Vab->GetLastGhostColor().R > Vab->GetLastGhostColor().G);
			TestTrue(TEXT("Free ghost keeps free-node markers visible"), Vab->GetNodeMarkerCount() >= 1);
			FCosmVabDropTarget AttachTarget;
			AttachTarget.bValid = true;
			AttachTarget.bAttach = true;
			AttachTarget.Parent = 1;
			AttachTarget.Side = ECosmVabAttach::Top;
			AttachTarget.RadialDir = FVector::ForwardVector;
			AttachTarget.Transform = FreeTarget.Transform;
			Vab->UpdateGhostPreview(AttachTarget);
			TestEqual(TEXT("Attach ghost state"), Vab->GetGhostStateText(), FString(TEXT("attach")));
			TestTrue(TEXT("Attach ghost is green"),
				Vab->GetLastGhostColor().G > Vab->GetLastGhostColor().R);
			FCosmVabDropTarget InvalidTarget;
			Vab->UpdateGhostPreview(InvalidTarget);
			TestEqual(TEXT("Invalid ghost state"), Vab->GetGhostStateText(), FString(TEXT("invalid")));
			TestFalse(TEXT("Invalid ghost hides the preview mesh"), Vab->IsGhostPreviewVisible());
			TestTrue(TEXT("Invalid ghost color is red"),
				Vab->GetLastGhostColor().R > Vab->GetLastGhostColor().G * 2.0f);
			Vab->CancelCatalogDrag();
			Vab->VabPawn->Orbit(130.0f, 0.0f);
			Vab->Zoom(2.0f);
			++Step;
			return false;
		}

		FVector2D AfterOrbit;
		if (!Project(CosmVabGraph::GetNodeLocal(Vab->Parts[2], true), AfterOrbit)
			|| FVector2D::Distance(BeforeOrbit, AfterOrbit) < 1.0)
		{
			return false;
		}
		TestTrue(TEXT("Orbit and zoom reproject the fin socket"), CheckSocket(AfterOrbit, 2, ECosmVabAttach::Top));
		const FString ShotPath = FPaths::ConvertRelativePathToFull(
			FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Screenshots/VabEditor_P0_20261224.png")));
		if (!bShotStarted)
		{
			Vab->SetSelectedIndex(1);
			TestTrue(TEXT("VAB selection highlight is active in the scene"),
				Vab->IsSelectionHighlightVisible());
			Vab->VabPawn->FocusOn(Root.TransformPosition(FVector(0.0, 0.0, 320.0)), 900.0f);
			FString BatchDiag;
			for (const FCosmVabPreviewBatch& PreviewBatch : Vab->PreviewBatches)
			{
				BatchDiag += FString::Printf(TEXT("[n=%d rgb=%.2f,%.2f,%.2f style=%d] "),
					PreviewBatch.PartIndices.Num(), PreviewBatch.Color.R,
					PreviewBatch.Color.G, PreviewBatch.Color.B, PreviewBatch.Style);
			}
			AddInfo(FString::Printf(TEXT("RBTest:Vab:Visual connected=%d detailBatches=%d detailInstances=%d batches=%s"),
				Vab->GetConnectedPartCount(), Vab->GetDetailPreviewBatchCount(),
				Vab->GetDetailPreviewInstanceCount(), *BatchDiag));
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(ShotPath), true);
			IFileManager::Get().Delete(*ShotPath, false, true, true);
			bShotStarted = true;
			ShotWait = 26;
			return false;
		}
		if (!bShotRequested)
		{
			if (ShotWait > 0)
			{
				--ShotWait;
				return false;
			}
			FScreenshotRequest::RequestScreenshot(ShotPath, true, false);
			bShotRequested = true;
			ShotWait = 45;
			return false;
		}
		if (ShotWait > 2)
		{
			--ShotWait;
			return false;
		}
		if (!IFileManager::Get().FileExists(*ShotPath))
		{
			if (ShotWait > 0)
			{
				--ShotWait;
				return false;
			}
			TestTrue(TEXT("VAB P0 screenshot was written"), false);
			return false;
		}
		TestTrue(TEXT("VAB P0 screenshot was written"), true);
		AddInfo(FString::Printf(TEXT("RBTest:Vab:Visual screenshot=%s"), *ShotPath));

		// ---- tighter gizmo hit area + clear part centre ----
		if (Phase == 0)
		{
		// ---- continuous side snap on screen space (not four cardinal slots) ----
		// Runs once on the screenshot camera where the stack is centred in the bay.
		{
			Vab->SetSymmetryMode(ECosmVabSymmetryMode::Radial);
			Vab->SetSymmetry(1);
			const FVector ProbeCenter = Vab->GetPartCenterLocal(1);
			FVector2D ProbeCenterScreen(0.0, 0.0);
			const bool bProbeProjected = Project(ProbeCenter, ProbeCenterScreen);
			const bool bProbeInArea = bProbeProjected
				&& Vab->IsScreenInBuildArea(ProbeCenterScreen);
			if (TestTrue(*FString::Printf(
				TEXT("Probe tank centre projects on screen [c=%s screen=(%.1f,%.1f) proj=%d area=%d]"),
				*ProbeCenter.ToCompactString(), ProbeCenterScreen.X, ProbeCenterScreen.Y,
				bProbeProjected ? 1 : 0, bProbeInArea ? 1 : 0), bProbeInArea))
			{
				const FVector2D PixelOffsets[] = {
					FVector2D(18.0, 5.0), FVector2D(-18.0, -5.0),
					FVector2D(5.0, 18.0), FVector2D(-5.0, -18.0),
					FVector2D(14.0, -12.0), FVector2D(-14.0, 12.0),
					FVector2D(22.0, 0.0), FVector2D(-22.0, 0.0),
					FVector2D(0.0, 22.0), FVector2D(0.0, -22.0)
				};
				bool bSideProbe = false;
				FVector FreeSideDir = FVector::ZeroVector;
				FVector2D ProbeScreen = FVector2D::ZeroVector;
				FString ProbeDiag;
				for (const FVector2D& PixelOffset : PixelOffsets)
				{
					const FVector2D CandidateScreen = ProbeCenterScreen + PixelOffset;
					if (!Vab->IsScreenInBuildArea(CandidateScreen))
					{
						ProbeDiag += TEXT(" [out]");
						continue;
					}
					FVector RayOrigin, RayDir;
					if (!PC->DeprojectScreenPositionToWorld(
						CandidateScreen.X, CandidateScreen.Y, RayOrigin, RayDir))
					{
						ProbeDiag += TEXT(" [ray]");
						continue;
					}
					const FVector LocalOrigin = Root.InverseTransformPosition(RayOrigin);
					const FVector LocalDir = Root.InverseTransformVectorNoScale(RayDir).GetSafeNormal();
					if (FMath::Abs(LocalDir.Z) < 0.05)
					{
						ProbeDiag += TEXT(" [parallel]");
						continue;
					}
					const double T = (ProbeCenter.Z - LocalOrigin.Z) / LocalDir.Z;
					if (T <= 0.0)
					{
						ProbeDiag += TEXT(" [behind]");
						continue;
					}
					FVector Desired = LocalOrigin + LocalDir * T - ProbeCenter;
					Desired.Z = 0.0;
					if (!Desired.Normalize())
					{
						ProbeDiag += TEXT(" [centre]");
						continue;
					}
					// Skip directions aimed at the two fins (local +-X) and the
					// other cardinal axis so the probe proves a true free angle.
					if (FMath::Abs(Desired.X) < 0.2 || FMath::Abs(Desired.Y) < 0.2)
					{
						ProbeDiag += TEXT(" [cardinal]");
						continue;
					}
					int32 FnParent = INDEX_NONE;
					ECosmVabAttach FnSide = ECosmVabAttach::Root;
					FVector FnDir = FVector::ZeroVector;
					const bool bFound = Vab->FindNearestFreeNode(
						CandidateScreen, FnParent, FnSide, FnDir, 90.0);
					if (bFound && FnParent == 1 && FnSide == ECosmVabAttach::Radial
						&& FnDir.Equals(Desired, 0.03))
					{
						ProbeScreen = CandidateScreen;
						FreeSideDir = Desired;
						bSideProbe = true;
						break;
					}
					ProbeDiag += FString::Printf(TEXT(" [found=%d p=%d s=%d dot=%.3f]"),
						bFound ? 1 : 0, FnParent, static_cast<int32>(FnSide),
						FVector::DotProduct(FnDir, Desired));
				}
				if (TestTrue(*FString::Printf(
					TEXT("Screen-space scan finds a free-angle side socket away from the fins%s"),
					*ProbeDiag), bSideProbe))
				{
					TestTrue(TEXT("Free-angle side probe is not a cardinal slot"),
						FMath::Abs(FreeSideDir.X) > 0.2 && FMath::Abs(FreeSideDir.Y) > 0.2);
					FCosmVabDropTarget FreeDrop;
					TestTrue(TEXT("Catalog drop snaps to a free-angle side direction"),
						Vab->ComputeDropTarget(TEXT("fin_basic"), ProbeScreen, FreeDrop)
						&& FreeDrop.bValid && FreeDrop.bAttach && FreeDrop.Parent == 1
						&& FreeDrop.Side == ECosmVabAttach::Radial);
					TestTrue(TEXT("Dropped part faces a collision-free radial direction"),
						Vab->RadialDirectionFreeForChild(1, FreeDrop.RadialDir,
							Vab->CreateCatalogPart(TEXT("fin_basic")), INDEX_NONE, INDEX_NONE, false));
				}
			}
		}

			Vab->SetSelectedIndex(1);
			Vab->VabPawn->FocusOn(Root.TransformPosition(Vab->GetPartCenterLocal(1)), 350.0f);
			Phase = 1;
			PhaseWait = 4;
			return false;
		}
		if (Phase == 1)
		{
			if (PhaseWait > 0) { --PhaseWait; return false; }
			USceneComponent* GizmoRoot = Vab->Hangar->GetCraftRoot();
			const FTransform RootT = GizmoRoot->GetComponentTransform();
			auto ProjectGizmo = [&](const FVector& Local, FVector2D& Screen)
			{
				return UGameplayStatics::ProjectWorldToScreen(
					PC, RootT.TransformPosition(Local), Screen, true);
			};
			const FVector GC = Vab->GetPartCenterLocal(1);
			FVector2D CScreen;
			if (!TestTrue(TEXT("Gizmo centre projects"), ProjectGizmo(GC, CScreen)))
			{
				return true;
			}
			TestTrue(TEXT("Gizmo centre keeps the part body free to drag"),
				Vab->HitTestGizmo(CScreen) == ECosmVabGizmoMode::None);
			TestTrue(TEXT("Gizmo centre dead zone covers small offsets"),
				Vab->HitTestGizmo(CScreen + FVector2D(3.0, -2.0)) == ECosmVabGizmoMode::None);
			const double AxisLen = Vab->GetGizmoAxisLengthCm();
			TestTrue(TEXT("Gizmo axes are shorter than the old oversized handles"),
				AxisLen >= 90.0 && AxisLen <= 360.0);
			const FVector GizmoAxes[3] = {
				FVector(1.0, 0.0, 0.0), FVector(0.0, 1.0, 0.0), FVector(0.0, 0.0, 1.0)
			};
			const ECosmVabGizmoMode GizmoModes[3] = {
				ECosmVabGizmoMode::AxisX, ECosmVabGizmoMode::AxisY, ECosmVabGizmoMode::AxisZ
			};
			int32 AxisChecked = 0;
			for (int32 A = 0; A < 3; ++A)
			{
				FVector2D End;
				if (!ProjectGizmo(GC + GizmoAxes[A] * AxisLen, End))
				{
					continue;
				}
				const FVector2D Seg = End - CScreen;
				const double Px = Seg.Size();
				if (Px < 40.0)
				{
					continue;
				}
				const FVector2D Dir = Seg / Px;
				const FVector2D Perp(-Dir.Y, Dir.X);
				const FVector2D Mid = CScreen + Dir * (Px * 0.55);
				TestTrue(*FString::Printf(TEXT("Gizmo axis %d grabbed on the handle"), A),
					Vab->HitTestGizmo(Mid + Perp * 4.0) == GizmoModes[A]);
				TestTrue(*FString::Printf(TEXT("Gizmo axis %d leaves clicks 11px away free"), A),
					Vab->HitTestGizmo(Mid + Perp * 11.0) != GizmoModes[A]);
				++AxisChecked;
			}
			TestTrue(TEXT("At least two projected gizmo axes were measured"), AxisChecked >= 2);
			const double RingR = AxisLen * 0.80;
			FVector2D RingMid, RingOuter;
			const FVector RingLocal = GC + (GizmoAxes[0] * FMath::Cos(0.7)
				+ GizmoAxes[1] * FMath::Sin(0.7)) * RingR;
			const FVector RingOutLocal = GC + (GizmoAxes[0] * FMath::Cos(0.7)
				+ GizmoAxes[1] * FMath::Sin(0.7)) * (RingR + 40.0);
			if (TestTrue(TEXT("Yaw ring point projects"),
				ProjectGizmo(RingLocal, RingMid) && ProjectGizmo(RingOutLocal, RingOuter)))
			{
				TestTrue(TEXT("Yaw ring handle is picked"),
					Vab->HitTestGizmo(RingMid) == ECosmVabGizmoMode::Yaw);
				const FVector2D OutDir = (RingOuter - RingMid).GetSafeNormal();
				TestTrue(TEXT("Yaw ring leaves clicks 9px outside free"),
					Vab->HitTestGizmo(RingMid + OutDir * 9.0) != ECosmVabGizmoMode::Yaw);
			}
			// ---- fairing editor: free camera, frozen construction plane ----
			Vab->SetSelectedIndex(1);
			Vab->SetPendingPart(TEXT("fairing_m"));
			Vab->AttachPending(ECosmVabAttach::Top);
			FairingIndex = Vab->Parts.Num() - 1;
			if (!TestTrue(TEXT("Fairing part attached for the drawing test"),
				Vab->Parts.IsValidIndex(FairingIndex)))
			{
				return true;
			}
			Vab->SetSelectedIndex(FairingIndex);
			Vab->OpenFairingDesignerForSelected();
			Vab->AddFairingProfileNode(1.0, 0.7);
			if (!TestTrue(TEXT("Fairing drawing starts in the rendered bay"), Vab->BeginFairingDrawing()))
			{
				return true;
			}
			Phase = 2;
			PhaseWait = 6;
			return false;
		}
		if (Phase == 2)
		{
			if (PhaseWait > 0) { --PhaseWait; return false; }
			CamLoc0 = PC->PlayerCameraManager->GetCameraLocation();
			CamRot0 = PC->PlayerCameraManager->GetCameraRotation();
			Focus0 = Vab->VabPawn->GetFocus();
			Dist0 = Vab->VabPawn->GetDistance();
			Summary0 = Vab->GetFairingProfileSummary();
			Phase = 3;
			PhaseWait = 20;
			return false;
		}
		if (Phase == 3)
		{
			if (PhaseWait > 0) { --PhaseWait; return false; }
			TestTrue(TEXT("Fairing drawing never moves the bay camera focus"),
				Vab->VabPawn->GetFocus().Equals(Focus0, 0.01)
				&& FMath::IsNearlyEqual(Vab->VabPawn->GetDistance(), Dist0, 0.01f));
			TestTrue(TEXT("Fairing drawing never auto-orbits the bay camera"),
				PC->PlayerCameraManager->GetCameraLocation().Equals(CamLoc0, 0.1)
				&& PC->PlayerCameraManager->GetCameraRotation().Equals(CamRot0, 0.05));
			// The player orbits and pans freely while drawing.
			Vab->VabPawn->Orbit(160.0f, 40.0f);
			Vab->VabPawn->Pan(25.0f, -12.0f);
			Phase = 4;
			PhaseWait = 10;
			return false;
		}
		if (Phase == 4)
		{
			if (PhaseWait > 0) { --PhaseWait; return false; }
			TestTrue(TEXT("Free camera navigation changes the view"),
				!PC->PlayerCameraManager->GetCameraLocation().Equals(CamLoc0, 1.0));
			TestEqual(TEXT("Camera orbit/pan never edits the fairing profile"),
				Vab->GetFairingProfileSummary(), Summary0);
			TestTrue(TEXT("Drawing stays active across camera navigation"), Vab->IsFairingDrawing());
			Vab->HandleClick();
			TestTrue(TEXT("Click release cannot steal selection while drawing"),
				Vab->IsFairingDrawing() && Vab->SelectedIndex == FairingIndex);
			Vab->CancelPending();
			TestTrue(TEXT("RMB cancel placement never ends fairing drawing"), Vab->IsFairingDrawing());
			if (auto* PlayMenu = World->GetGameInstance()->GetSubsystem<UCosmPlayMenuSubsystem>())
			{
				PlayMenu->Pause();
				TestFalse(TEXT("ESC finishes drawing without pausing the game"),
					Vab->IsFairingDrawing() || UGameplayStatics::IsGamePaused(World));
			}
			else
			{
				Vab->EndFairingDrawing();
			}
			TestFalse(TEXT("Drawing ends through the ESC/STOP finish"), Vab->IsFairingDrawing());
			Vab->ExitVab(false);
			return true;
		}
		Vab->ExitVab(false);
		return true;
	}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmVabFreeRadialAxisTest, "CosmFoundry.Vab.FreeRadialAxis",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmVabFreeRadialAxisTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Free radial test world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UCosmVabSubsystem* Vab = World->GetSubsystem<UCosmVabSubsystem>();
	Vab->Hangar = World->SpawnActor<ACosmVabHangar>();
	if (!TestNotNull(TEXT("Free radial hangar"), Vab->Hangar.Get()))
	{
		return false;
	}
	UPartDefinition* Tank = CosmPartCatalog::CreatePart(Vab, TEXT("tank_s_long"));
	UPartDefinition* Fin = CosmPartCatalog::CreatePart(Vab, TEXT("fin_basic"));
	if (!TestNotNull(TEXT("tank_s_long definition"), Tank)
		|| !TestNotNull(TEXT("fin_basic definition"), Fin))
	{
		return false;
	}

	auto LocalDir = [](double Deg)
	{
		const double R = FMath::DegreesToRadians(Deg);
		return FVector(FMath::Cos(R), FMath::Sin(R), 0.0);
	};
	auto MakeSingleTank = [&]()
	{
		Vab->NewEmptyCraft();
		Vab->SetSymmetryMode(ECosmVabSymmetryMode::Radial);
		Vab->SetSymmetry(1);
		Vab->SetPendingPart(TEXT("tank_s_long"));
		Vab->AttachPending(ECosmVabAttach::Root);
	};
	MakeSingleTank();
	if (!TestEqual(TEXT("Root tank created"), Vab->Parts.Num(), 1))
	{
		return false;
	}
	USceneComponent* CraftRoot = Vab->Hangar->GetCraftRoot();
	if (!TestNotNull(TEXT("Craft root"), CraftRoot))
	{
		return false;
	}
	const FTransform RootTransform = CraftRoot->GetComponentTransform();
	const FVector TankCenter = Vab->GetPartCenterLocal(0);
	const double TankRadius = Vab->GetPartRadiusCm(0);

	// 1) Free-angle lateral attachment (not one of the four old cardinal slots).
	Vab->SetPendingPart(TEXT("fin_basic"));
	Vab->AttachToPart(0, ECosmVabAttach::Radial,
		RootTransform.TransformPosition(TankCenter + LocalDir(37.0) * 10.0));
	if (!TestEqual(TEXT("Free-angle attach adds one fin"), Vab->Parts.Num(), 2))
	{
		return false;
	}
	const FVector FinOffset = Vab->GetPartCenterLocal(1) - TankCenter;
	const double FinRadius = Vab->GetPartRadiusCm(1);
	TestTrue(TEXT("Fin attaches on the continuous 37 degree ring direction"),
		FinOffset.GetSafeNormal().Equals(LocalDir(37.0), 0.001));
	TestTrue(TEXT("Free-angle fin sits on the radial contact ring"),
		FMath::IsNearlyEqual(FinOffset.Size(), TankRadius + FinRadius, 0.05));
	TestTrue(TEXT("Placed free-angle direction is occupied"),
		Vab->RadialSlotTaken(0, LocalDir(37.0)));
	TestTrue(TEXT("Occupied direction accepts its own branch"),
		!Vab->RadialSlotTaken(0, LocalDir(37.0), 1));
	TestFalse(TEXT("Other continuous side directions remain free"),
		Vab->RadialSlotTaken(0, LocalDir(121.0)));
	const FVector Resolved = Vab->ResolveFreeRadialDirection(
		0, LocalDir(37.0), Fin, INDEX_NONE, INDEX_NONE, false);
	TestFalse(TEXT("A blocked angle resolves away from the existing fin"),
		Resolved.Equals(LocalDir(37.0), 0.001));
	TestTrue(TEXT("Resolved direction is collision free"),
		Vab->RadialDirectionFreeForChild(0, Resolved, Fin, INDEX_NONE, INDEX_NONE, false));

	// 2) Free-angle lateral snap while moving a part.
	Vab->Parts[1].Transform.SetLocation(
		TankCenter + LocalDir(205.0) * (TankRadius + FinRadius + 40.0));
	Vab->SetSelectedIndex(1);
	FVector Adjustment = FVector::ZeroVector;
	int32 SnapParent = INDEX_NONE;
	ECosmVabAttach SnapAttach = ECosmVabAttach::Root;
	TestTrue(TEXT("Moving a fin near an arbitrary side angle snaps"),
		Vab->FindGizmoSnap(Adjustment, SnapParent, SnapAttach, {1}, 80.0));
	TestEqual(TEXT("Free-angle snap targets the tank"), SnapParent, 0);
	TestEqual(TEXT("Free-angle snap uses a radial socket"), SnapAttach, ECosmVabAttach::Radial);
	TestTrue(TEXT("Snap lands on the continuous 205 degree ring"),
		(Vab->GetPartCenterLocal(1) + Adjustment - TankCenter).GetSafeNormal()
			.Equals(LocalDir(205.0), 0.002));

	// 3) Axis edit: configured copies wrap a free-angle placement around the stack axis.
	MakeSingleTank();
	Vab->SetSelectedIndex(0);
	Vab->SetAxisEditEnabled(true);
	TestTrue(TEXT("Axis edit toggles on"), Vab->IsAxisEditEnabled());
	TestEqual(TEXT("Axis edit restores the remembered count"), Vab->GetAxisCount(), 4);
	Vab->SetAxisCount(5);
	TestEqual(TEXT("Axis count accepts 5"), Vab->GetAxisCount(), 5);
	Vab->SetAxisCount(99);
	TestEqual(TEXT("Axis count clamps to the editor maximum"),
		Vab->GetAxisCount(), UCosmVabSubsystem::MaxAxisCount);
	Vab->SetAxisCount(1);
	TestEqual(TEXT("Axis count never drops below two while editing"), Vab->GetAxisCount(), 2);
	Vab->SetAxisCount(5);
	const TArray<FTransform> Copies = Vab->MakeSymmetryTransforms(
		0, ECosmVabAttach::Radial, LocalDir(17.0), *Fin);
	TestEqual(TEXT("Axis edit produces one part per configured axis"), Copies.Num(), 5);
	for (int32 I = 1; I < Copies.Num(); ++I)
	{
		const FVector Offset = Copies[I].GetLocation() - TankCenter;
		TestTrue(TEXT("Axis copies evenly wrap the free-angle ring"),
			Offset.GetSafeNormal().Equals(LocalDir(17.0 + 72.0 * I), 0.002));
	}
	Vab->SetPendingPart(TEXT("fin_basic"));
	Vab->AttachPending(ECosmVabAttach::Radial);
	if (!TestEqual(TEXT("Axis edit places five symmetric parts on build"), Vab->Parts.Num(), 6))
	{
		return false;
	}
	const double FinRadiusAfter = Vab->GetPartRadiusCm(1);
	for (int32 I = 1; I < 6; ++I)
	{
		const FVector Offset = Vab->GetPartCenterLocal(I) - TankCenter;
		TestTrue(TEXT("Built axis copy sits on its equal-angle ring"),
			Offset.GetSafeNormal().Equals(LocalDir(72.0 * (I - 1)), 0.002));
		TestTrue(TEXT("Built axis copy keeps radial contact distance"),
			FMath::IsNearlyEqual(Offset.Size(), TankRadius + FinRadiusAfter, 0.05));
		TestEqual(TEXT("Built axis copy remembers its group size"), Vab->Parts[I].SymmetryCount, 5);
		TestTrue(TEXT("Built axis copy is linked to the same group"),
			Vab->Parts[I].SymmetryGroup != INDEX_NONE
				&& Vab->Parts[I].SymmetryGroup == Vab->Parts[1].SymmetryGroup);
		TestTrue(TEXT("Built axis copy is radial"), Vab->Parts[I].Parent == 0
			&& Vab->Parts[I].ParentAttach == ECosmVabAttach::Radial);
	}
	FString Saved;
	TestTrue(TEXT("Axis-edited craft serializes"), Vab->EncodeCraft(Saved));

	// 4) Switching axis edit off returns to single placement and keeps the slider setting.
	Vab->SetAxisEditEnabled(false);
	TestFalse(TEXT("Axis edit toggles off"), Vab->IsAxisEditEnabled());
	TestEqual(TEXT("Axis edit off is single placement"), Vab->GetSymmetry(), 1);
	TestEqual(TEXT("Axis count setting is remembered while off"), Vab->GetAxisCountSetting(), 5);
	Vab->SetSelectedIndex(0);
	Vab->SetPendingPart(TEXT("fin_basic"));
	const int32 BeforeSingle = Vab->Parts.Num();
	Vab->AttachPending(ECosmVabAttach::Radial);
	TestEqual(TEXT("Axis edit off places exactly one part"), Vab->Parts.Num(), BeforeSingle + 1);
	Vab->SetAxisEditEnabled(true);
	TestEqual(TEXT("Re-enabling axis edit restores the slider count"), Vab->GetAxisCount(), 5);

	// 5) Save/load keeps axis edit state and count.
	Vab->SetAxisCount(7);
	TestTrue(TEXT("Axis-edited craft serializes again"), Vab->EncodeCraft(Saved));
	Vab->SetAxisEditEnabled(false);
	TestTrue(TEXT("Saved axis-edited craft loads"), Vab->DecodeCraft(Saved, FString(), false));
	TestTrue(TEXT("Loaded craft restores axis edit"), Vab->IsAxisEditEnabled());
	TestEqual(TEXT("Loaded craft restores its axis count"), Vab->GetAxisCount(), 7);
	TestEqual(TEXT("Loaded craft restores the remembered axis count"), Vab->GetAxisCountSetting(), 7);
	return true;
}

#endif
