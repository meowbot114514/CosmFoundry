#include "CosmDevCommands.h"

#include "Cosm3DMapPawn.h"
#include "CosmArchTrace.h"
#include "CosmArchWindow.h"
#include "CosmColonyViewPawn.h"
#include "CosmOrbitSubsystem.h"
#include "CosmSignalSubsystem.h"
#include "CosmVesselActor.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "CosmPlayerController.h"
#include "CosmPlayerDebugMessage.h"

ACosmPlayerController& UCosmDevCommands::GetController() const
{
	return *CastChecked<ACosmPlayerController>(GetOwner());
}

void UCosmDevCommands::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UWorld* World = GetWorld())
	{
		FTimerManager& Timers = World->GetTimerManager();
		Timers.ClearTimer(DemoExperienceTimer);
		Timers.ClearTimer(SwarmWarpTestTimer);
		Timers.ClearTimer(SwarmSwitchTestTimer);
	}
	Super::EndPlay(EndPlayReason);
}

void UCosmDevCommands::CosmArchFreeze()
{
	ACosmPlayerController& Controller = GetController();
	COSM_ARCH_SCOPE_CAT(TEXT("CosmArchFreeze"), TEXT("Arch"));
	if (!Controller.ArchWindow.IsValid())
	{
		Controller.CreateArchWindow();
		Controller.SetArchWindowVisible(true);
	}
	if (!Controller.ArchWindow.IsValid())
	{
		return;
	}
	const bool bNowFrozen = !CosmArchTrace::IsFrozen();
	CosmArchTrace::SetFrozen(bNowFrozen);
	Controller.ArchWindow->SetCaptureEnabled(!bNowFrozen);
	CosmShowMessage(
		bNowFrozen
			? TEXT("ARCH: capture frozen")
			: TEXT("ARCH: capture resumed"),
		bNowFrozen ? FColor::Orange : FColor::Green);
}

void UCosmDevCommands::WriteArchitectureDump() const
{
	FCosmArchSnapshot Snapshot;
	CosmArchTrace::GetSnapshot(Snapshot);

	FString Out;
	Out += TEXT("# CosmFoundry runtime architecture trace\n");
	Out += FString::Printf(
		TEXT("# ops=%d spans=%d nodes=%d edges=%d dropped=%d\n\n"),
		Snapshot.Stats.OperationCount, Snapshot.Stats.TotalSpans,
		Snapshot.Stats.NodeCount, Snapshot.Stats.EdgeCount,
		Snapshot.Stats.DroppedSpans);

	Out += TEXT("## Recent operations\n");
	for (const FCosmArchOperationSummary& Op : Snapshot.Operations)
	{
		Out += FString::Printf(
			TEXT("%s  [%s]  %.3f ms  spans=%d%s\n"),
			*Op.Name.ToString(), *Op.Category.ToString(),
			Op.GetDurationMs(), Op.SpanCount,
			Op.bActive ? TEXT("  ACTIVE") : TEXT(""));
	}

	Out += TEXT("\n## Aggregated call edges\n");
	for (const FCosmArchEdge& Edge : Snapshot.Edges)
	{
		Out += FString::Printf(
			TEXT("%s -> %s  x%d  %.3f ms\n"),
			*Edge.From.ToString(), *Edge.To.ToString(),
			Edge.Count, Edge.TotalMs);
	}

	Out += TEXT("\n## Nodes\n");
	for (const FCosmArchNodeInfo& Node : Snapshot.Nodes)
	{
		Out += FString::Printf(
			TEXT("[d%d] %s  [%s]  x%d  %.3f ms%s\n"),
			Node.Depth, *Node.Name.ToString(), *Node.Category.ToString(),
			Node.Count, Node.TotalMs, Node.bActive ? TEXT("  ACTIVE") : TEXT(""));
	}

	const FString Path = FPaths::ProjectSavedDir() / TEXT("CosmArchitecture.txt");
	if (FFileHelper::SaveStringToFile(Out, *Path))
	{
		CosmShowMessage(FString::Printf(TEXT("ARCH dump: %s"), *Path), FColor::Green);
		UE_LOG(LogTemp, Display, TEXT("CosmArch: dump written to %s"), *Path);
	}
	else
	{
		CosmShowMessage(TEXT("ARCH: dump write failed"), FColor::Orange);
	}
}

void UCosmDevCommands::CosmArchDump()
{
	COSM_ARCH_SCOPE_CAT(TEXT("CosmArchDump"), TEXT("Arch"));
	WriteArchitectureDump();
}

void UCosmDevCommands::CosmReentryTest(float AltitudeKm)
{
	if (!GetController().AllowSandboxTools()) { return; }
	ACosmPlayerController& Controller = GetController();
	COSM_ARCH_SCOPE_CAT(TEXT("CosmReentryTest"), TEXT("Debug"));
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	AVessel* Vessel = Cast<AVessel>(Controller.GetPawn());
	if (!Orbit || !Vessel)
	{
		CosmShowMessage(TEXT("Possess a space vessel first"), FColor::Orange);
		return;
	}
	FCosmBodyInfo Info;
	const FCosmBodyHandle Soi = Orbit->FindSOIBody(Vessel->GetUniversePosMeters());
	if (!Orbit->GetBodyInfo(Soi, Info) || !Info.bHasSurface || Info.GM <= 0.0)
	{
		CosmShowMessage(TEXT("No surface body in this SOI"), FColor::Orange);
		return;
	}
	const FVector Rel = Vessel->GetUniversePosMeters() - Info.UniPosM;
	const FVector Dir = Rel.GetSafeNormal();
	if (AltitudeKm <= 0.0f)
	{
		if (Info.AtmosphereTopM <= 0.0 || Dir.IsNearlyZero())
		{
			CosmShowMessage(TEXT("Standard entry requires an atmosphere"), FColor::Orange);
			return;
		}
		// Descending branch of a 200 x 35 km ellipse on Foundry-1. The actual
		// body parameters set the equivalent entry speed on other planets.
		const double EntryM = Info.SurfaceRadiusM + Info.AtmosphereTopM;
		const double ApoM = Info.SurfaceRadiusM + 2.0 * Info.AtmosphereTopM;
		const double PeriM = Info.SurfaceRadiusM + 0.35 * Info.AtmosphereTopM;
		const double A = 0.5 * (ApoM + PeriM);
		const double HorizontalMps = FMath::Sqrt(Info.GM * ApoM * PeriM / A) / EntryM;
		const double DownMps = FMath::Sqrt(FMath::Max(0.0, Info.GM * (2.0 / EntryM - 1.0 / A)
			- FMath::Square(HorizontalMps)));
		FVector East = FVector::CrossProduct(Vessel->GetBodyAngularVelocityRadPerSec(), Dir);
		if (!East.Normalize(1.e-24))
		{
			East = FVector::CrossProduct(FMath::Abs(Dir.Z) > 0.95 ? FVector::ForwardVector : FVector::UpVector, Dir).GetSafeNormal();
		}
		const FVector EntryVel = East * HorizontalMps - Dir * DownMps;
		Vessel->CutThrottle();
		Vessel->SetActorRotation(FRotationMatrix::MakeFromZX(-EntryVel.GetSafeNormal(), Dir).ToQuat());
		Vessel->SetBodyRelativeState(Soi, Dir * EntryM, EntryVel);
		Vessel->SetSasMode(int32(ECosmVesselSasMode::Retrograde));
		CosmShowMessage(FString::Printf(TEXT("RET entry  %.0f km  %.0f m/s  Pe %.0f km"),
			Info.AtmosphereTopM * 0.001, EntryVel.Size(), (PeriM - Info.SurfaceRadiusM) * 0.001), FColor::Cyan);
		return;
	}
	const double R = Info.SurfaceRadiusM + FMath::Max(AltitudeKm, 0.5f) * 1000.0;
	const FVector Pos = Info.UniPosM + Dir * R;
	FVector Tangent = FVector::CrossProduct(Dir, FVector(0.0, 0.0, 1.0));
	if (Tangent.SizeSquared() < 1.0)
	{
		Tangent = FVector::CrossProduct(Dir, FVector(1.0, 0.0, 0.0));
	}
	Tangent = Tangent.GetSafeNormal();
	const double VCirc = FMath::Sqrt(Info.GM / R);
	const FVector Vel = Tangent * (0.90 * VCirc) - Dir * 35.0;
	Vessel->SetUniverseState(Pos, Vel);

	CosmShowMessage(
		FString::Printf(TEXT("Reentry test at %.0f km: speed %.0f m/s (%.0f%% circular)"),
			AltitudeKm, Vel.Size(), 90.0),
		FColor(255, 190, 80));
}

void UCosmDevCommands::CosmTravel1km()
{
	const ACosmPlayerController& Controller = GetController();
	if (!Controller.IsSurveying())
	{
		return;
	}
	if (APawn* CurrentPawn = Controller.GetPawn())
	{
		const FVector Up = CurrentPawn->GetAttachParentActor() ? CurrentPawn->GetAttachParentActor()->GetActorUpVector() : CurrentPawn->GetActorUpVector();
		const FVector Forward = FVector::VectorPlaneProject(Controller.GetControlRotation().Vector(), Up).GetSafeNormal();
		CurrentPawn->SetActorLocation(CurrentPawn->GetActorLocation() + Forward * 100000.0);
	}
}

void UCosmDevCommands::CosmTravel10km()
{
	const ACosmPlayerController& Controller = GetController();
	if (!Controller.IsSurveying())
	{
		return;
	}
	if (APawn* CurrentPawn = Controller.GetPawn())
	{
		const FVector Up = CurrentPawn->GetAttachParentActor() ? CurrentPawn->GetAttachParentActor()->GetActorUpVector() : CurrentPawn->GetActorUpVector();
		const FVector Forward = FVector::VectorPlaneProject(Controller.GetControlRotation().Vector(), Up).GetSafeNormal();
		CurrentPawn->SetActorLocation(CurrentPawn->GetActorLocation() + Forward * 1000000.0);
	}
}

void UCosmDevCommands::CosmFlyerHigh()
{
	const ACosmPlayerController& Controller = GetController();
	if (!Controller.IsSurveying())
	{
		return;
	}
	if (APawn* CurrentPawn = Controller.GetPawn())
	{
		CurrentPawn->SetActorLocation(CurrentPawn->GetActorLocation() + (CurrentPawn->GetAttachParentActor() ? CurrentPawn->GetAttachParentActor()->GetActorUpVector() : CurrentPawn->GetActorUpVector()) * 300000.0);
	}
}

void UCosmDevCommands::CosmDemoExperience()
{
	if (!GetController().AllowSandboxTools()) { return; }
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	World->GetTimerManager().ClearTimer(DemoExperienceTimer);
	DemoExperienceStep = 0;
	DemoExperienceFailures = 0;
	UE_LOG(LogTemp, Display, TEXT("CosmDemoFlow: START"));
	World->GetTimerManager().SetTimer(
		DemoExperienceTimer, this,
		&UCosmDevCommands::RunDemoExperienceStep, 1.5f, true, 0.2f);
}

void UCosmDevCommands::RunDemoExperienceStep()
{
	ACosmPlayerController& Controller = GetController();
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const int32 Step = DemoExperienceStep++;
	switch (Step)
	{
	case 0:
		UE_LOG(LogTemp, Display, TEXT("CosmDemoFlow: [1/7] radar colony demo"));
		CosmSignalRadarDemo();
		break;
	case 1:
		UE_LOG(LogTemp, Display, TEXT("CosmDemoFlow: [2/7] colony district view"));
		if (!Controller.IsColonyScreenOpen())
		{
			Controller.OpenColonyScreen();
		}
		if (!Controller.IsColonyScreenOpen() || !Controller.GetColonyViewPawn())
		{
			++DemoExperienceFailures;
			UE_LOG(LogTemp, Warning, TEXT("CosmDemoFlow: colony view failed"));
		}
		break;
	case 2:
	{
		UE_LOG(LogTemp, Display, TEXT("CosmDemoFlow: [3/7] district building placement"));
		ACosmColonyViewPawn* ColonyView = Controller.GetColonyViewPawn();
		if (ColonyView && ColonyView->IsDistrictFocus())
		{
			if (!ColonyView->PlaceBuildingInFocusedDistrict(
				TEXT("CommandCenter"), 0.0f, 0.0f))
			{
				++DemoExperienceFailures;
			}
			if (!ColonyView->PlaceBuildingInFocusedDistrict(
				TEXT("Solar"), 120.0f, 0.65f))
			{
				++DemoExperienceFailures;
			}
			UE_LOG(LogTemp, Display,
				TEXT("CosmDemoFlow: placed demo buildings in district H%d"),
				ColonyView->GetSelectedTile().CellIndex);
		}
		else
		{
			++DemoExperienceFailures;
			UE_LOG(LogTemp, Warning, TEXT("CosmDemoFlow: no district focus"));
		}
		break;
	}
	case 3:
		UE_LOG(LogTemp, Display, TEXT("CosmDemoFlow: [4/7] system map + SAS"));
		Controller.CloseColonyScreen();
		Controller.OpenMapMode();
		if (AVessel* MapVessel = Controller.GetMapVessel())
		{
			MapVessel->ToggleSas();
		}
		if (ACosm3DMapPawn* Map = Controller.GetMapPawn())
		{
			Map->SetSignalLinksVisible(true);
		}
		break;
	case 4:
		UE_LOG(LogTemp, Display, TEXT("CosmDemoFlow: [5/7] satellite stress 120"));
		CosmSignalSatelliteStress(120);
		break;
	case 5:
	{
		UE_LOG(LogTemp, Display, TEXT("CosmDemoFlow: [6/7] network check"));
		int32 Connected = 0;
		int32 Terminals = 0;
		if (UCosmSignalSubsystem* Signal = World->GetSubsystem<UCosmSignalSubsystem>())
		{
			Terminals = Signal->GetTerminals().Num();
			for (const FCosmSignalStatus& Status : Signal->GetStatuses())
			{
				Connected += Status.bConnected ? 1 : 0;
			}
		}
		UE_LOG(LogTemp, Display,
			TEXT("CosmDemoFlow: terminals=%d connected=%d"), Terminals, Connected);
		if (Connected <= 0)
		{
			++DemoExperienceFailures;
		}
		break;
	}
	case 6:
		UE_LOG(LogTemp, Display, TEXT("CosmDemoFlow: [7/7] cleanup"));
		CosmSignalSatelliteClear();
		Controller.CloseMapMode();
		break;
	default:
		World->GetTimerManager().ClearTimer(DemoExperienceTimer);
		UE_LOG(LogTemp, Display,
			TEXT("CosmDemoFlow: COMPLETE failures=%d"), DemoExperienceFailures);
		CosmShowMessage(
			DemoExperienceFailures == 0
				? TEXT("Demo experience complete")
				: TEXT("Demo experience complete with failures"),
			DemoExperienceFailures == 0 ? FColor::Green : FColor::Orange);
		break;
	}
}
