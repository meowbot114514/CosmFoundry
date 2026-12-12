#include "CosmDevCommands.h"

#include "Cosm3DMapPawn.h"
#include "CosmKepler.h"
#include "CosmOrbitSubsystem.h"
#include "CosmSignalSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselActor.h"
#include "CosmVesselAssembler.h"
#include "CosmVesselSimulationSubsystem.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/App.h"
#include "CosmPlayerController.h"
#include "CosmPlayerDebugMessage.h"

void UCosmDevCommands::CosmSignalSatelliteStress(int32 Count)
{
	if (!GetController().AllowSandboxTools()) { return; }
	ACosmPlayerController& Controller = GetController();
	UWorld* World = GetWorld();
	UCosmSignalSubsystem* Signal = World
		? World->GetSubsystem<UCosmSignalSubsystem>() : nullptr;
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmVesselSimulationSubsystem* Swarm = World
		? World->GetSubsystem<UCosmVesselSimulationSubsystem>() : nullptr;
	if (!World || !Signal || !Orbit || !Swarm)
	{
		return;
	}
	Count = FMath::Clamp(Count, 1, 50000);
	for (TActorIterator<AVessel> It(World); It; ++It)
	{
		if (It->ActorHasTag(TEXT("CosmStressSatellite")))
		{
			It->Destroy();
		}
	}
	Swarm->ClearStressRecords();

	TArray<FCosmBodyInfo> AllBodies;
	Orbit->GetAllBodies(AllBodies);
	TArray<FCosmBodyInfo> Bodies;
	const FCosmBodyInfo* RootBody = nullptr;
	for (const FCosmBodyInfo& Body : AllBodies)
	{
		if (!Body.ParentHandle.IsValid() && Body.GM > 0.0
			&& Body.VisualRadiusM > 0.0)
		{
			RootBody = &Body;
		}
		if (Body.bHasSurface && Body.GM > 0.0
			&& Body.SurfaceRadiusM > 0.0)
		{
			Bodies.Add(Body);
		}
	}
	if (Bodies.IsEmpty())
	{
		CosmShowMessage(TEXT("Satellite stress: no surface bodies"), FColor::Orange);
		return;
	}

	UVesselDefinition* SatelliteDefinition =
		CosmVesselAssembler::CreateSignalSatellite(&Controller, true);
	if (!SatelliteDefinition)
	{
		CosmShowMessage(TEXT("Satellite stress: definition failed"), FColor::Orange);
		return;
	}
	TArray<FCosmAntennaSpec> SatelliteAntennas;
	for (const FCosmVesselPartInstance& Instance : SatelliteDefinition->Parts)
	{
		if (Instance.Part && Instance.Part->HasAntenna())
		{
			SatelliteAntennas.Add(Instance.Part->Antenna);
		}
	}
	if (SatelliteAntennas.IsEmpty())
	{
		CosmShowMessage(TEXT("Satellite stress: no antennas"), FColor::Orange);
		return;
	}

	UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>();
	const double EpochSec = Time ? Time->GetUniverseTime() : 0.0;
	const int32 DeepSpaceCount = RootBody
		? FMath::Max(8, Count / 5) : 0;
	FRandomStream Rng(0x5A7E11 + Count * 131);
	const double StartSec = FPlatformTime::Seconds();
	int32 Added = 0;
	int32 AddedDeep = 0;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const bool bDeepSpace = RootBody && Index < DeepSpaceCount;
		const FCosmBodyInfo& Body = bDeepSpace
			? *RootBody
			: Bodies[(Index - DeepSpaceCount) % Bodies.Num()];
		const double BaseRadiusM = Body.bHasSurface
			? Body.SurfaceRadiusM
			: FMath::Max(Body.VisualRadiusM, 1.0);
		const double MinAltM = Body.bHasSurface
			? FMath::Max(80000.0, BaseRadiusM * 0.08) : 0.0;

		const double PeriapsisM = bDeepSpace
			? Rng.FRandRange(0.8e8, 7.0e8)
			: BaseRadiusM + MinAltM * Rng.FRandRange(0.6, 3.0);
		const double Eccentricity = Rng.FRandRange(
			0.0, bDeepSpace ? 0.25 : 0.32);
		double SemiMajorM = PeriapsisM / FMath::Max(1.0 - Eccentricity, 0.05);
		const double ApoapsisM = SemiMajorM * (1.0 + Eccentricity);
		if (Body.SOIRadiusM > 0.0 && ApoapsisM > Body.SOIRadiusM * 0.90)
		{
			SemiMajorM = Body.SOIRadiusM * 0.90
				/ FMath::Max(1.0 + Eccentricity, 1.01);
		}

		FOrbitalElements Elements;
		Elements.SemiMajorAxisM = SemiMajorM;
		Elements.Eccentricity = Eccentricity;
		Elements.InclinationDeg = bDeepSpace
			? Rng.FRandRange(0.0, 22.0)
			: Rng.FRandRange(5.0, 85.0);
		Elements.AscendingNodeDeg = Rng.FRandRange(0.0, 360.0);
		Elements.ArgPeriapsisDeg = Rng.FRandRange(0.0, 360.0);
		Elements.MeanAnomalyAtEpoch = Rng.FRandRange(0.0, 2.0 * UE_DOUBLE_PI);
		Elements.EpochTimeSec = EpochSec;

		Swarm->AddRecord(
			SatelliteDefinition, Elements, Body.Handle,
			SatelliteAntennas, true, bDeepSpace);
		++Added;
		if (bDeepSpace)
		{
			++AddedDeep;
		}
	}
	Swarm->UpdateOrbits(EpochSec, true);

	Signal->SetRefreshInterval(0.25f);
	Signal->InvalidateRouteCache();
	Signal->Recalculate();
	Signal->WaitForSparseRoutes();
	int32 Connected = 0;
	for (const FCosmSignalStatus& Status : Signal->GetStatuses())
	{
		if (Status.bConnected)
		{
			++Connected;
		}
	}
	const double ElapsedMs =
		(FPlatformTime::Seconds() - StartSec) * 1000.0;
	UE_LOG(LogTemp, Display,
		TEXT("CosmSatNet: records=%d/%d bodies=%d deep=%d routed=%d connected=%d elapsed=%.1fms"),
		Added, Count, Bodies.Num(), AddedDeep,
		Signal->GetStatuses().Num(), Connected, ElapsedMs);
	CosmShowMessage(FString::Printf(
		TEXT("Satellite swarm: %d records / %d bodies / %d deep / %d routed / %d connected"),
		Added, Bodies.Num(), AddedDeep,
		Signal->GetStatuses().Num(), Connected), FColor::Cyan);
}

void UCosmDevCommands::CosmSignalSatelliteClear()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	int32 Removed = 0;
	if (UCosmVesselSimulationSubsystem* Swarm =
		World->GetSubsystem<UCosmVesselSimulationSubsystem>())
	{
		const int32 Before = Swarm->Num();
		Swarm->ClearStressRecords();
		Removed += Before - Swarm->Num();
	}
	for (TActorIterator<AVessel> It(World); It; ++It)
	{
		if (It->ActorHasTag(TEXT("CosmStressSatellite")))
		{
			It->Destroy();
			++Removed;
		}
	}
	if (UCosmSignalSubsystem* Signal =
		World->GetSubsystem<UCosmSignalSubsystem>())
	{
		Signal->SetRefreshInterval(0.0f);
		Signal->InvalidateRouteCache();
		Signal->Recalculate();
	}
	UE_LOG(LogTemp, Display,
		TEXT("CosmSatNet: cleared %d stress satellites"), Removed);
	CosmShowMessage(FString::Printf(
		TEXT("Satellite stress cleared (%d)"), Removed), FColor::Cyan);
}

void UCosmDevCommands::CosmSwarmOrbits(int32 bEnable)
{
	ACosm3DMapPawn* Map = GetController().GetMapPawn();
	if (!Map)
	{
		CosmShowMessage(TEXT("Swarm orbits: open the map first"), FColor::Orange);
		return;
	}
	Map->SetShowAllSwarmOrbits(bEnable != 0);
	CosmShowMessage(bEnable != 0
		? TEXT("All swarm orbits ON (heavy at 10k)")
		: TEXT("Swarm orbit LOD ON"), FColor::Cyan);
}

void UCosmDevCommands::CosmSwarmWarpTest()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	World->GetTimerManager().ClearTimer(SwarmWarpTestTimer);
	SwarmWarpTestStep = 0;
	UE_LOG(LogTemp, Display, TEXT("CosmWarpTest: START 10k"));
	World->GetTimerManager().SetTimer(
		SwarmWarpTestTimer, this,
		&UCosmDevCommands::RunSwarmWarpTestStep, 1.5f, true, 0.2f);
}

void UCosmDevCommands::RunSwarmWarpTestStep()
{
	ACosmPlayerController& Controller = GetController();
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const int32 Step = SwarmWarpTestStep++;
	if (Step == 0)
	{
		CosmSignalSatelliteStress(10000);
		return;
	}
	if (Step == 1)
	{
		if (!Controller.IsMapMode())
		{
			Controller.OpenMapMode();
		}
		return;
	}
	if (Step >= 2 && Step <= 10)
	{
		UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>();
		const int32 Level = Step - 2;
		if (Time)
		{
			Time->SetWarpIndex(Level);
		}
		const double Fps = FApp::GetDeltaTime() > 0.0
			? 1.0 / FApp::GetDeltaTime() : 0.0;
		UE_LOG(LogTemp, Display,
			TEXT("CosmWarpTest: level=%d fps=%.1f records=10000 map=1"),
			Level, Fps);
		return;
	}
	World->GetTimerManager().ClearTimer(SwarmWarpTestTimer);
	if (UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>())
	{
		Time->SetWarpIndex(0);
	}
	UE_LOG(LogTemp, Display, TEXT("CosmWarpTest: COMPLETE"));
}

void UCosmDevCommands::CosmSwarmSwitchTest()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	World->GetTimerManager().ClearTimer(SwarmSwitchTestTimer);
	SwarmSwitchTestStep = 0;
	UE_LOG(LogTemp, Display, TEXT("CosmSwitchTest: START"));
	World->GetTimerManager().SetTimer(
		SwarmSwitchTestTimer, this,
		&UCosmDevCommands::RunSwarmSwitchTestStep, 2.0f, true, 0.2f);
}

void UCosmDevCommands::RunSwarmSwitchTestStep()
{
	ACosmPlayerController& Controller = GetController();
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const int32 Step = SwarmSwitchTestStep++;
	if (Step == 0)
	{
		CosmSignalSatelliteStress(10000);
		return;
	}
	if (Step == 1)
	{
		Controller.OpenMapMode();
		return;
	}
	if (Step == 2)
	{
		if (UCosmVesselSimulationSubsystem* Swarm =
			World->GetSubsystem<UCosmVesselSimulationSubsystem>())
		{
			if (!Swarm->GetRecords().IsEmpty())
			{
				const FName Id = Swarm->GetRecords()[0].Id;
				if (AVessel* Vessel = Swarm->PromoteRecord(Id))
				{
					Controller.SwitchToVesselFromMap(Vessel);
					UE_LOG(LogTemp, Display,
						TEXT("CosmSwitchTest: switched %s"), *Id.ToString());
				}
			}
		}
		return;
	}
	World->GetTimerManager().ClearTimer(SwarmSwitchTestTimer);
	CosmSwarmDebug();
	UE_LOG(LogTemp, Display, TEXT("CosmSwitchTest: COMPLETE"));
}

void UCosmDevCommands::CosmSwarmDebug()
{
	const ACosmPlayerController& Controller = GetController();
	AVessel* V = Cast<AVessel>(Controller.GetPawn());
	UWorld* World = GetWorld();
	UCosmVesselSimulationSubsystem* Swarm = World
		? World->GetSubsystem<UCosmVesselSimulationSubsystem>() : nullptr;
	if (!V)
	{
		UE_LOG(LogTemp, Display, TEXT("CosmSwarmDbg: pawn is not AVessel"));
		return;
	}
	FOrbitalElements Elements;
	FCosmBodyHandle Body;
	const bool bOrbit = V->GetOrbitElements(Elements, Body);
	FVector CameraLoc = FVector::ZeroVector;
	if (Controller.PlayerCameraManager)
	{
		CameraLoc = Controller.PlayerCameraManager->GetCameraLocation();
	}
	UE_LOG(LogTemp, Display,
		TEXT("CosmSwarmDbg: pawn=%s view=%s pos=%s vel=%s onRails=%d orbit=%d a=%.3g e=%.3f body=%d cam=%s"),
		*V->GetName(),
		Controller.GetViewTarget() ? *Controller.GetViewTarget()->GetName() : TEXT("NONE"),
		*V->GetActorLocation().ToCompactString(),
		*V->GetUniverseVelMps().ToCompactString(), V->IsOnRails() ? 1 : 0,
		bOrbit ? 1 : 0, Elements.SemiMajorAxisM, Elements.Eccentricity,
		Body.Handle, *CameraLoc.ToCompactString());
	if (Swarm && !Controller.GetMapPawn())
	{
		UE_LOG(LogTemp, Display, TEXT("CosmSwarmDbg: records=%d"), Swarm->Num());
	}
}

void UCosmDevCommands::CosmSwarmFocus(FName Id)
{
	ACosmPlayerController& Controller = GetController();
	UWorld* World = GetWorld();
	UCosmVesselSimulationSubsystem* Swarm = World
		? World->GetSubsystem<UCosmVesselSimulationSubsystem>() : nullptr;
	if (!Swarm)
	{
		return;
	}
	AVessel* Vessel = Swarm->PromoteRecord(Id);
	if (!Vessel)
	{
		CosmShowMessage(FString::Printf(
			TEXT("Cannot activate %s"), *Id.ToString()), FColor::Orange);
		return;
	}
	if (Controller.IsMapMode())
	{
		// Reuse the normal vessel menu switch path: it updates PreMapPawn,
		// closes the map, possesses the promoted satellite and rebases the
		// origin around it.  SetViewTargetWithBlend alone left the old
		// surface pawn in control.
		Controller.SwitchToVesselFromMap(Vessel);
		return;
	}
	Controller.SetViewTargetWithBlend(Vessel, 0.45f, VTBlend_Cubic);
	CosmShowMessage(FString::Printf(
		TEXT("Viewing %s vessel"), *Id.ToString()), FColor::Cyan);
}

void UCosmDevCommands::CosmSwarmNear()
{
	ACosmPlayerController& Controller = GetController();
	UWorld* World = GetWorld();
	AVessel* PlayerVessel = Cast<AVessel>(Controller.GetPawn());
	UCosmVesselSimulationSubsystem* Swarm = World
		? World->GetSubsystem<UCosmVesselSimulationSubsystem>() : nullptr;
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmTimeSubsystem* Time = World
		? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	if (!World || !PlayerVessel || !Swarm || !Orbit || !Time)
	{
		CosmShowMessage(TEXT("SwarmNear: need a flown vessel"), FColor::Orange);
		return;
	}
	const FCosmBodyHandle Body = PlayerVessel->GetVelocityReferenceBody();
	FCosmBodyInfo Info;
	const double NowSec = Time->GetUniverseTime();
	if (!Orbit->GetBodyInfoAtTime(Body, NowSec, Info))
	{
		return;
	}
	FOrbitalElements Elements;
	if (!CosmKepler::StateToElements(
		PlayerVessel->GetUniversePosMeters() - Info.UniPosM,
		PlayerVessel->GetUniverseVelMps() - Info.UniVelMps,
		Info.GM, NowSec, Elements))
	{
		CosmShowMessage(TEXT("SwarmNear: state conversion failed"), FColor::Orange);
		return;
	}
	UVesselDefinition* Definition =
		CosmVesselAssembler::CreateSignalSatellite(&Controller, true);
	if (!Definition)
	{
		return;
	}
	TArray<FCosmAntennaSpec> Antennas;
	for (const FCosmVesselPartInstance& Instance : Definition->Parts)
	{
		if (Instance.Part && Instance.Part->HasAntenna())
		{
			Antennas.Add(Instance.Part->Antenna);
		}
	}
	const FName Id = Swarm->AddRecord(
		Definition, Elements, Body, Antennas, true, false);
	Swarm->UpdateOrbits(NowSec, true);
	Swarm->PromoteNearby(PlayerVessel, 5000.0, 8);
	UE_LOG(LogTemp, Display,
		TEXT("CosmSwarm: near record=%s active=%d"),
		*Id.ToString(), Swarm->FindRecord(Id)
			&& Swarm->FindRecord(Id)->IsActive() ? 1 : 0);
}

void UCosmDevCommands::CosmPerfStats()
{
	const ACosmPlayerController& Controller = GetController();
	const double Delta = FApp::GetDeltaTime();
	const double Fps = Delta > 0.0 ? 1.0 / Delta : 0.0;
	int32 Records = 0;
	int32 Active = 0;
	if (UWorld* World = GetWorld())
	{
		if (UCosmVesselSimulationSubsystem* Swarm =
			World->GetSubsystem<UCosmVesselSimulationSubsystem>())
		{
			Records = Swarm->Num();
			for (const FCosmVesselRecord& Record : Swarm->GetRecords())
			{
				Active += Record.IsActive() ? 1 : 0;
			}
		}
	}
	UE_LOG(LogTemp, Display,
		TEXT("CosmPerf: fps=%.1f frame=%.2fms records=%d active=%d map=%d"),
		Fps, Delta * 1000.0, Records, Active, Controller.IsMapMode() ? 1 : 0);
}
