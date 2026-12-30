#include "CosmTelemetrySubsystem.h"

#include "Async/Async.h"
#include "CosmAscentTask.h"
#include "CosmCommandAuthority.h"
#include "CosmDispersion.h"
#include "CosmDocking.h"
#include "CosmFlightControlSubsystem.h"
#include "CosmFlightState.h"
#include "CosmKepler.h"
#include "CosmLandingTask.h"
#include "CosmMissionScript.h"
#include "CosmOrbitSubsystem.h"
#include "CosmPlayerController.h"
#include "CosmRendezvousTask.h"
#include "CosmSignalSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmTransferCandidates.h"
#include "CosmTransferPlan.h"
#include "CosmTransferPlanner.h"
#include "CosmVesselActor.h"
#include "CosmVesselTypes.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Performance/CosmPerf.h"

namespace
{
	constexpr double SampleIntervalSec = 0.25;
	constexpr double SnapshotIntervalSec = 1.0 / 15.0;
	constexpr double FlushIntervalSec = 1.0;
	constexpr int64 MaxExportBytes = 16 * 1024 * 1024;
	constexpr int32 EventRingCapacity = 256;

	const TCHAR* const SampleHeader = TEXT(
		"utc,universe_sec,vessel_guid,vessel,soi,altitude_m,speed_mps,vertical_mps,apo_m,peri_m,ecc,inc_deg,"
		"mass_kg,fuel_kg,stage,throttle,thrust_n,accel_mps2,q_pa,ec,ec_cap,heat_flux_wm2,heat_k,"
		"guidance_kind,guidance_phase,node_dv_mps,sas_mode,flags,state_version\n");
	const TCHAR* const EventHeader = TEXT("utc,universe_sec,vessel_guid,vessel,kind,warning,detail,mass_kg,fuel_kg\n");

	enum : uint8
	{
		GuideNone = 0,
		GuideAscent = 1,
		GuideLanding = 2,
		GuideRendezvous = 3,
		GuideAutoTransfer = 4,
		GuideScript = 5,
		GuideNodeBurn = 6
	};

	FString Sanitize(const FString& In)
	{
		FString Out = In;
		Out.ReplaceInline(TEXT(","), TEXT(";"));
		Out.ReplaceInline(TEXT("\""), TEXT("'"));
		Out.ReplaceInline(TEXT("\n"), TEXT(" "));
		Out.ReplaceInline(TEXT("\r"), TEXT(""));
		return Out;
	}

	FString UtcStamp()
	{
		return FDateTime::UtcNow().ToString(TEXT("%Y-%m-%dT%H:%M:%S"));
	}

	FString VizDuration(double Seconds)
	{
		if (!FMath::IsFinite(Seconds) || Seconds < 0.0)
		{
			return TEXT("--");
		}
		return CosmTransferPlanner::FormatDuration(Seconds);
	}

	FString VizCountdown(double Seconds)
	{
		if (!FMath::IsFinite(Seconds))
		{
			return TEXT("T--");
		}
		if (Seconds <= 0.0)
		{
			return TEXT("T-0");
		}
		return TEXT("T-") + CosmTransferPlanner::FormatDuration(Seconds);
	}

	void ClassifyGuidance(const FCosmVesselFlightState& State, uint8& OutKind, uint8& OutPhase, FString* OutLabel = nullptr)
	{
		OutKind = GuideNone;
		OutPhase = 0;
		if (State.Ascent && State.Ascent->IsRunning())
		{
			OutKind = GuideAscent;
			OutPhase = static_cast<uint8>(State.Ascent->Mode);
			if (OutLabel) { *OutLabel = TEXT("ASCENT"); }
			return;
		}
		if (State.Landing && State.Landing->IsRunning())
		{
			OutKind = GuideLanding;
			OutPhase = static_cast<uint8>(State.Landing->Phase);
			if (OutLabel) { *OutLabel = TEXT("LANDING"); }
			return;
		}
		if (State.Rendezvous && State.Rendezvous->IsRunning())
		{
			OutKind = GuideRendezvous;
			OutPhase = static_cast<uint8>(State.Rendezvous->Phase);
			if (OutLabel) { *OutLabel = TEXT("RENDEZVOUS"); }
			return;
		}
		if (State.bAutoTransferActive)
		{
			OutKind = GuideAutoTransfer;
			OutPhase = State.AutoTransferPhase;
			if (OutLabel) { *OutLabel = TEXT("AUTO TRANSFER"); }
			return;
		}
		if (State.Mission && State.Mission->IsRunning())
		{
			OutKind = GuideScript;
			OutPhase = static_cast<uint8>(FMath::Clamp(State.Mission->Index, 0, 255));
			if (OutLabel) { *OutLabel = TEXT("MISSION SCRIPT"); }
			return;
		}
		if (State.bNodeBurnActive || State.bNodeBurnWaiting || State.bNodeBurnAligning)
		{
			OutKind = GuideNodeBurn;
			OutPhase = State.bNodeBurnActive ? 2 : (State.bNodeBurnWaiting ? 1 : 0);
			if (OutLabel) { *OutLabel = TEXT("MANEUVER BURN"); }
			return;
		}
		if (OutLabel)
		{
			*OutLabel = State.bWarpToTargetActive ? TEXT("WARP") : TEXT("MANUAL");
		}
	}

	FString GuidancePhaseName(uint8 Kind, uint8 Phase)
	{
		switch (Kind)
		{
		case GuideAscent:
		{
			static const TCHAR* Names[] = { TEXT("Vertical"), TEXT("GravityTurn"), TEXT("Coast"), TEXT("Circularize") };
			return Names[FMath::Clamp<int32>(Phase, 0, 3)];
		}
		case GuideLanding:
		{
			static const TCHAR* Names[] = { TEXT("Coast"), TEXT("Approach"), TEXT("Landed"), TEXT("Cancelled"), TEXT("Failed") };
			return Names[FMath::Clamp<int32>(Phase, 0, 4)];
		}
		case GuideRendezvous:
		{
			static const TCHAR* Names[] = { TEXT("Departure"), TEXT("Coast"), TEXT("MatchVelocity"), TEXT("Approach"),
				TEXT("Closing"), TEXT("Complete"), TEXT("Failed"), TEXT("Cancelled") };
			return Names[FMath::Clamp<int32>(Phase, 0, 7)];
		}
		case GuideAutoTransfer:
			switch (Phase)
			{
			case 0: return TEXT("idle");
			case 1: return TEXT("departure");
			case 2: return TEXT("coast / capture");
			case 3: return TEXT("capture burn");
			case 4: return TEXT("next leg");
			default: return TEXT("phase");
			}
		case GuideScript:
			return FString::Printf(TEXT("step %d"), static_cast<int32>(Phase) + 1);
		case GuideNodeBurn:
			return Phase == 0 ? TEXT("aligning") : (Phase == 1 ? TEXT("waiting") : TEXT("burning"));
		default:
			return TEXT("manual");
		}
	}

	ECosmTelemetryEventKind EventKindForGuide(uint8 Kind)
	{
		switch (Kind)
		{
		case GuideAscent: return ECosmTelemetryEventKind::Ascent;
		case GuideLanding: return ECosmTelemetryEventKind::Landing;
		case GuideRendezvous: return ECosmTelemetryEventKind::Rendezvous;
		case GuideAutoTransfer: return ECosmTelemetryEventKind::Transfer;
		case GuideScript: return ECosmTelemetryEventKind::Script;
		case GuideNodeBurn: return ECosmTelemetryEventKind::Node;
		default: return ECosmTelemetryEventKind::Autopilot;
		}
	}

	FString EventKindText(ECosmTelemetryEventKind Kind)
	{
		switch (Kind)
		{
		case ECosmTelemetryEventKind::Stage: return TEXT("STAGE");
		case ECosmTelemetryEventKind::Ignition: return TEXT("IGNITION");
		case ECosmTelemetryEventKind::Cutoff: return TEXT("CUTOFF");
		case ECosmTelemetryEventKind::SoiChange: return TEXT("SOI");
		case ECosmTelemetryEventKind::Apoapsis: return TEXT("APOAPSIS");
		case ECosmTelemetryEventKind::Periapsis: return TEXT("PERIAPSIS");
		case ECosmTelemetryEventKind::Contact: return TEXT("CONTACT");
		case ECosmTelemetryEventKind::Dock: return TEXT("DOCK");
		case ECosmTelemetryEventKind::Ascent: return TEXT("ASCENT");
		case ECosmTelemetryEventKind::Landing: return TEXT("LANDING");
		case ECosmTelemetryEventKind::Rendezvous: return TEXT("RENDEZVOUS");
		case ECosmTelemetryEventKind::Transfer: return TEXT("TRANSFER");
		case ECosmTelemetryEventKind::Script: return TEXT("SCRIPT");
		case ECosmTelemetryEventKind::Node: return TEXT("NODE");
		case ECosmTelemetryEventKind::Autopilot: return TEXT("AUTO");
		default: return TEXT("EVENT");
		}
	}

	FVector RotateAround(const FVector& Dir, const FVector& Omega, double DeltaSec)
	{
		const double Rate = Omega.Size();
		if (Rate * FMath::Abs(DeltaSec) < 1.0e-10)
		{
			return Dir;
		}
		return FQuat(Omega / Rate, Rate * DeltaSec).RotateVector(Dir);
	}

	FString MissionActionName(ECosmMissionAction Action)
	{
		switch (Action)
		{
		case ECosmMissionAction::Wait: return TEXT("WAIT");
		case ECosmMissionAction::Record: return TEXT("RECORD");
		case ECosmMissionAction::CircularizeAp: return TEXT("CIRCULARIZE AP");
		case ECosmMissionAction::CircularizePe: return TEXT("CIRCULARIZE PE");
		case ECosmMissionAction::Apoapsis: return TEXT("APOAPSIS");
		case ECosmMissionAction::Periapsis: return TEXT("PERIAPSIS");
		case ECosmMissionAction::Inclination: return TEXT("INCLINATION");
		case ECosmMissionAction::Transfer: return TEXT("TRANSFER");
		case ECosmMissionAction::Stage: return TEXT("STAGE");
		default: return TEXT("STEP");
		}
	}

	/** Build the core vessel sample used by both the telemetry ring and snapshot. */
	bool SampleVesselCore(const AVessel& Vessel, const UCosmOrbitSubsystem& Orbit,
		const FCosmVesselFlightState* FlightState, double NowSec, FCosmTelemetrySample& Out)
	{
		const FCosmBodyHandle Frame = Vessel.GetVelocityReferenceBody();
		FCosmBodyInfo Body;
		FVector P, V;
		if (NowSec < 0.0 || !Orbit.GetBodyInfoAtTime(Frame, NowSec, Body)
			|| !Vessel.GetBodyRelativeState(Frame, P, V))
		{
			return false;
		}
		Out = FCosmTelemetrySample();
		Out.EpochSec = NowSec;
		Out.Body = Frame;
		Out.BodyName = Body.Name.ToString();
		Out.PositionRelM = P;
		Out.VelocityRelMps = V;
		Out.bHasSurface = Body.bHasSurface;
		const double Radius = P.Size();
		Out.AltitudeM = Radius - Body.SurfaceRadiusM;
		Out.OrbitalSpeedMps = V.Size();
		Out.VerticalSpeedMps = Radius > 1.0 ? (V | (P / Radius)) : 0.0;

		FOrbitalElements Elements;
		FCosmBodyHandle Parent;
		if (Vessel.GetOrbitElements(Elements, Parent) && Parent == Frame
			&& Elements.SemiMajorAxisM > 0.0 && Elements.Eccentricity >= 0.0 && Elements.Eccentricity < 1.0)
		{
			Out.bBoundOrbit = true;
			Out.ApoapsisAltM = Elements.SemiMajorAxisM * (1.0 + Elements.Eccentricity) - Body.SurfaceRadiusM;
			Out.PeriapsisAltM = Elements.SemiMajorAxisM * (1.0 - Elements.Eccentricity) - Body.SurfaceRadiusM;
			Out.Eccentricity = Elements.Eccentricity;
			Out.InclinationDeg = Elements.InclinationDeg;
		}

		Out.MassKg = Vessel.GetWetMassKg();
		Out.FuelKg = Vessel.GetFuelKg();
		Out.Stage = Vessel.GetCurrentStage();
		Out.Throttle = Vessel.GetThrottle();
		Out.ThrustN = Vessel.GetLastAppliedThrustN();
		Out.AccelMps2 = Out.MassKg > 1.0 ? Out.ThrustN / Out.MassKg : 0.0;
		Out.DynamicPressurePa = Vessel.IsOnRails() ? 0.0 : Vessel.LastAero.DynamicPressurePa;
		const FCosmElectricalBus& Bus = Vessel.GetElectricalBus();
		Out.ChargeEC = Bus.ChargeEC;
		Out.ChargeCapacityEC = Bus.CapacityEC;
		Out.HeatFluxWm2 = Vessel.HeatFluxWm2;
		Out.HeatTempK = Vessel.HeatTempK;
		Out.SasMode = static_cast<uint8>(Vessel.GetSasMode());
		Out.bOnRails = Vessel.IsOnRails();
		Out.bLanded = Vessel.IsLandedSleeping();
		Out.bManual = !Out.bOnRails && !Out.bLanded;
		if (FlightState)
		{
			ClassifyGuidance(*FlightState, Out.GuidanceKind, Out.GuidancePhase);
			Out.NodeDvMps = FlightState->ActiveManeuverNode.bValid
				? FlightState->ActiveManeuverNode.DeltaVMps.Size() : 0.0;
			Out.StateVersion = FlightState->StateVersion;
		}
		return true;
	}
}

UCosmTelemetrySubsystem* UCosmTelemetrySubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UCosmTelemetrySubsystem>() : nullptr;
}

void UCosmTelemetrySubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Collection.InitializeDependency<UCosmTimeSubsystem>()->OnStepAdvanced().AddUObject(this, &ThisClass::OnStep);
	bAutoExport = !FParse::Param(FCommandLine::Get(), TEXT("CosmTelemetryOff"))
		&& !FParse::Param(FCommandLine::Get(), TEXT("CosmTelemetryNoExport"));
	Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Telemetry") / TEXT("Flights"));
	const FString Stamp = FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S"));
	SessionStamp = Stamp + TEXT("-") + FGuid::NewGuid().ToString().Left(6);
	RotationIndex = 0;
	ExportedSamples = ExportedEvents = 0;
	TotalSampleRows = TotalEventRows = 0;
	ExportStartUtc = static_cast<double>(FDateTime::UtcNow().ToUnixTimestamp());
	LastFlushWall = FPlatformTime::Seconds();
	StartExportSegment();
}

void UCosmTelemetrySubsystem::Deinitialize()
{
	if (UWorld* World = GetWorld())
	{
		if (UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>())
		{
			Time->OnStepAdvanced().RemoveAll(this);
		}
	}
	FlushBuffers(true);
	WriteSummaryFile();
	Super::Deinitialize();
}

void UCosmTelemetrySubsystem::StartExportSegment()
{
	IFileManager::Get().MakeDirectory(*Directory, true);
	const FString Suffix = RotationIndex > 0 ? FString::Printf(TEXT("-p%d"), RotationIndex + 1) : FString();
	SamplePath = Directory / FString::Printf(TEXT("flight-%s%s-samples.csv"), *SessionStamp, *Suffix);
	EventPath = Directory / FString::Printf(TEXT("flight-%s%s-events.csv"), *SessionStamp, *Suffix);
	SummaryPath = Directory / FString::Printf(TEXT("flight-%s%s-summary.json"), *SessionStamp, *Suffix);
	PendingSamples.Reset();
	PendingEvents.Reset();
	PendingSampleLines = 0;
	PendingEventLines = 0;
	bSampleFileCreated = false;
	bEventFileCreated = false;
}

void UCosmTelemetrySubsystem::ResetEdgeState(FVesselState& State)
{
	State.bHasPrevious = false;
	State.PreviousStage = -1;
	State.PreviousThrustN = 0.0;
	State.PreviousVerticalSpeed = 0.0;
	State.bPreviousBound = false;
	State.PreviousGuidanceKind = 0;
	State.PreviousGuidancePhase = 0;
	State.bPreviousNodeBurn = false;
	State.bPreviousDocked = false;
	State.bPreviousContact = false;
	State.bPreviousAutoTransfer = false;
}

void UCosmTelemetrySubsystem::OnStep(const FCosmSimulationStep& Step)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const double WallNow = FPlatformTime::Seconds();
	ACosmPlayerController* PC = Cast<ACosmPlayerController>(World->GetFirstPlayerController());
	AVessel* Primary = PC ? PC->GetVizVessel() : nullptr;
	bool bPrimarySeen = false;
	for (TActorIterator<AVessel> It(World); It; ++It)
	{
		AVessel* Vessel = *It;
		if (!IsValid(Vessel))
		{
			continue;
		}
		const FGuid Id = Vessel->GetPersistentId();
		if (!Id.IsValid())
		{
			continue;
		}
		FVesselState& State = VesselStates.FindOrAdd(Id);
		if (State.Vessel.Get() != Vessel)
		{
			State.Vessel = Vessel;
			State.LastSampleEpoch = -1.0e9;
			ResetEdgeState(State);
		}
		State.LastSeenWall = WallNow;
		const double NowSec = Vessel->GetStateUniverseTimeSec() >= 0.0
			? Vessel->GetStateUniverseTimeSec() : Step.EndUniverseTimeSec;
		if (State.LastSampleEpoch > -1.0e8 && NowSec >= State.LastSampleEpoch
			&& NowSec - State.LastSampleEpoch < SampleIntervalSec)
		{
			continue;
		}
		const bool bPrimary = (Primary && Vessel == Primary) || (!Primary && !bPrimarySeen);
		if (bPrimary)
		{
			bPrimarySeen = true;
		}
		UpdateVessel(*Vessel, State, NowSec, bPrimary, WallNow);
	}

	// Drop state for long-gone vessels so the map stays bounded.
	if (VesselStates.Num() > 32)
	{
		for (auto It = VesselStates.CreateIterator(); It; ++It)
		{
			if (!It.Value().Vessel.IsValid() && WallNow - It.Value().LastSeenWall > 30.0)
			{
				It.RemoveCurrent();
			}
		}
	}
	if (bAutoExport && WallNow - LastFlushWall >= FlushIntervalSec)
	{
		FlushBuffers(false);
	}
}

void UCosmTelemetrySubsystem::UpdateVessel(AVessel& Vessel, FVesselState& State, double NowSec, bool bPrimary, double WallNow)
{
	UWorld* World = GetWorld();
	const UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	const UCosmFlightControlSubsystem* Control = World ? World->GetSubsystem<UCosmFlightControlSubsystem>() : nullptr;
	const FCosmVesselFlightState* FlightState = Control ? &Control->ReadState(&Vessel) : nullptr;
	FCosmTelemetrySample Sample;
	if (!Orbit || !SampleVesselCore(Vessel, *Orbit, FlightState, NowSec, Sample))
	{
		return;
	}
	State.LastSampleEpoch = NowSec;
	State.Ring.Add(Sample);
	const FGuid Id = Vessel.GetPersistentId();
	const FString Name = Vessel.GetName();
	if (bPrimary)
	{
		QueueSampleRow(Sample, Id, Name);
	}

	auto Emit = [&](ECosmTelemetryEventKind Kind, const FString& Detail, bool bWarning = false)
	{
		AddEvent(Id, Name, Kind, Detail, NowSec, bWarning, true, Sample.MassKg, Sample.FuelKg);
	};
	if (State.bHasPrevious)
	{
		if (Sample.Stage != State.PreviousStage)
		{
			Emit(ECosmTelemetryEventKind::Stage, FString::Printf(TEXT("stage %d -> %d"), State.PreviousStage, Sample.Stage));
		}
		if (Sample.Body.Handle != State.PreviousBody.Handle)
		{
			Emit(ECosmTelemetryEventKind::SoiChange, FString::Printf(TEXT("entered %s"), *Sample.BodyName));
		}
		if (State.PreviousThrustN <= 1.0 && Sample.ThrustN > 1.0)
		{
			Emit(ECosmTelemetryEventKind::Ignition, FString::Printf(TEXT("ignition stage %d, %.0f kN"), Sample.Stage, Sample.ThrustN / 1000.0));
		}
		else if (State.PreviousThrustN > 1.0 && Sample.ThrustN <= 1.0)
		{
			Emit(ECosmTelemetryEventKind::Cutoff, FString::Printf(TEXT("cutoff stage %d"), Sample.Stage));
		}
		if (State.bPreviousBound && Sample.bBoundOrbit)
		{
			if (State.PreviousVerticalSpeed > 0.5 && Sample.VerticalSpeedMps <= -0.5)
			{
				Emit(ECosmTelemetryEventKind::Apoapsis, FString::Printf(TEXT("apoapsis %.1f km"), Sample.ApoapsisAltM / 1000.0));
			}
			else if (State.PreviousVerticalSpeed < -0.5 && Sample.VerticalSpeedMps >= 0.5)
			{
				Emit(ECosmTelemetryEventKind::Periapsis, FString::Printf(TEXT("periapsis %.1f km"), Sample.PeriapsisAltM / 1000.0));
			}
		}
		if (Sample.GuidanceKind != State.PreviousGuidanceKind || Sample.GuidancePhase != State.PreviousGuidancePhase)
		{
			if (Sample.GuidanceKind != GuideNone)
			{
				Emit(EventKindForGuide(Sample.GuidanceKind),
					FString::Printf(TEXT("%s: %s"), *GuidancePhaseName(Sample.GuidanceKind, Sample.GuidancePhase), *Sample.BodyName));
			}
			else if (State.PreviousGuidanceKind != GuideNone)
			{
				Emit(EventKindForGuide(State.PreviousGuidanceKind),
					FString::Printf(TEXT("%s finished"), *GuidancePhaseName(State.PreviousGuidanceKind, State.PreviousGuidancePhase)));
			}
		}
		if (FlightState && FlightState->bNodeBurnActive != State.bPreviousNodeBurn)
		{
			Emit(ECosmTelemetryEventKind::Node, FlightState->bNodeBurnActive
				? FString::Printf(TEXT("node burn started (%.0f m/s)"), FlightState->NodeBurnTargetDv)
				: FString(TEXT("node burn ended")));
		}
		const bool bDocked = Vessel.IsDocked();
		if (bDocked != State.bPreviousDocked)
		{
			Emit(ECosmTelemetryEventKind::Dock, bDocked ? TEXT("docked") : TEXT("undocked"));
		}
		const bool bContact = Vessel.HasGroundContact();
		if (bContact != State.bPreviousContact)
		{
			Emit(ECosmTelemetryEventKind::Contact, bContact ? TEXT("terrain contact") : TEXT("lift off"));
		}
		if (FlightState && FlightState->bAutoTransferActive != State.bPreviousAutoTransfer)
		{
			Emit(ECosmTelemetryEventKind::Transfer, FlightState->bAutoTransferActive ? TEXT("auto transfer engaged") : TEXT("auto transfer ended"));
		}
	}
	State.bHasPrevious = true;
	State.PreviousBody = Sample.Body;
	State.PreviousStage = Sample.Stage;
	State.PreviousThrustN = Sample.ThrustN;
	State.PreviousVerticalSpeed = Sample.VerticalSpeedMps;
	State.bPreviousBound = Sample.bBoundOrbit;
	State.PreviousGuidanceKind = Sample.GuidanceKind;
	State.PreviousGuidancePhase = Sample.GuidancePhase;
	State.bPreviousNodeBurn = FlightState && FlightState->bNodeBurnActive;
	State.bPreviousDocked = Vessel.IsDocked();
	State.bPreviousContact = Vessel.HasGroundContact();
	State.bPreviousAutoTransfer = FlightState && FlightState->bAutoTransferActive;
}

void UCosmTelemetrySubsystem::AddEvent(const FGuid& VesselId, const FString& VesselName,
	ECosmTelemetryEventKind Kind, const FString& Detail, double NowSec, bool bWarning, bool bWriteCsv,
	double MassKg, double FuelKg)
{
	FCosmTelemetryEvent Event;
	Event.EpochSec = NowSec;
	Event.VesselId = VesselId;
	Event.VesselName = VesselName;
	Event.Kind = Kind;
	Event.KindText = EventKindText(Kind);
	Event.Detail = Detail;
	Event.bWarning = bWarning;
	Event.MassKg = MassKg;
	Event.FuelKg = FuelKg;
	Events.Add(Event);
	if (Events.Num() > EventRingCapacity)
	{
		Events.RemoveAt(0, Events.Num() - EventRingCapacity, EAllowShrinking::No);
	}
	++TotalEventRows;
	if (bWriteCsv)
	{
		QueueEventRow(Event);
	}
}

void UCosmTelemetrySubsystem::QueueSampleRow(const FCosmTelemetrySample& S, const FGuid& VesselId, const FString& VesselName)
{
	if (!bAutoExport)
	{
		return;
	}
	int32 Flags = 0;
	if (S.bOnRails) { Flags |= 1; }
	if (S.bLanded) { Flags |= 2; }
	if (S.bManual) { Flags |= 4; }
	if (S.bHasSurface) { Flags |= 8; }
	if (S.bBoundOrbit) { Flags |= 16; }
	PendingSamples += FString::Printf(
		TEXT("%s,%.6f,%s,\"%s\",\"%s\",%.3f,%.3f,%.3f,%.3f,%.3f,%.5f,%.3f,%.3f,%.3f,%d,%.5f,%.3f,%.5f,%.3f,%.3f,%.3f,%.3f,%.3f,%d,%d,%.3f,%d,%d,%llu\n"),
		*UtcStamp(), S.EpochSec, *VesselId.ToString(), *Sanitize(VesselName), *Sanitize(S.BodyName),
		S.AltitudeM, S.OrbitalSpeedMps, S.VerticalSpeedMps,
		S.bBoundOrbit ? S.ApoapsisAltM : -1.0, S.bBoundOrbit ? S.PeriapsisAltM : -1.0,
		S.bBoundOrbit ? S.Eccentricity : -1.0, S.InclinationDeg,
		S.MassKg, S.FuelKg, S.Stage, S.Throttle, S.ThrustN, S.AccelMps2, S.DynamicPressurePa,
		S.ChargeEC, S.ChargeCapacityEC, S.HeatFluxWm2, S.HeatTempK,
		static_cast<int32>(S.GuidanceKind), static_cast<int32>(S.GuidancePhase), S.NodeDvMps,
		static_cast<int32>(S.SasMode), Flags, static_cast<unsigned long long>(S.StateVersion));
	++PendingSampleLines;
	++TotalSampleRows;
}

void UCosmTelemetrySubsystem::QueueEventRow(const FCosmTelemetryEvent& Event)
{
	if (!bAutoExport)
	{
		return;
	}
	PendingEvents += FString::Printf(TEXT("%s,%.6f,%s,\"%s\",\"%s\",%d,\"%s\",%.3f,%.3f\n"),
		*UtcStamp(), Event.EpochSec, *Event.VesselId.ToString(), *Sanitize(Event.VesselName),
		*Sanitize(Event.KindText), Event.bWarning ? 1 : 0, *Sanitize(Event.Detail),
		Event.MassKg >= 0.0 ? Event.MassKg : 0.0, Event.FuelKg >= 0.0 ? Event.FuelKg : 0.0);
	++PendingEventLines;
}

void UCosmTelemetrySubsystem::FlushBuffers(bool bForce)
{
	if (!bAutoExport)
	{
		PendingSamples.Reset();
		PendingEvents.Reset();
		PendingSampleLines = 0;
		PendingEventLines = 0;
		return;
	}
	const double Wall = FPlatformTime::Seconds();
	if (bForce)
	{
		// Explicit flush / teardown / tests need a completed write.
		if (ExportWrite.IsValid())
		{
			ExportWrite.Wait();
			ExportWrite = TFuture<void>();
		}
		IFileManager& FM = IFileManager::Get();
		if (!PendingSamples.IsEmpty())
		{
			FString Text = MoveTemp(PendingSamples);
			PendingSamples.Reset();
			if (!bSampleFileCreated)
			{
				Text = FString(SampleHeader) + Text;
				bSampleFileCreated = true;
			}
			if (FFileHelper::SaveStringToFile(Text, *SamplePath,
				FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &FM, FILEWRITE_Append))
			{
				ExportedSamples += PendingSampleLines;
			}
			PendingSampleLines = 0;
		}
		if (!PendingEvents.IsEmpty())
		{
			FString Text = MoveTemp(PendingEvents);
			PendingEvents.Reset();
			if (!bEventFileCreated)
			{
				Text = FString(EventHeader) + Text;
				bEventFileCreated = true;
			}
			if (FFileHelper::SaveStringToFile(Text, *EventPath,
				FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &FM, FILEWRITE_Append))
			{
				ExportedEvents += PendingEventLines;
			}
			PendingEventLines = 0;
		}
		LastFlushWall = Wall;
		WriteSummaryFile();
		return;
	}
	if (PendingSampleLines < 32 && PendingEventLines < 8 && Wall - LastFlushWall < FlushIntervalSec)
	{
		return;
	}
	if (PendingSamples.IsEmpty() && PendingEvents.IsEmpty())
	{
		return;
	}
	if (ExportWrite.IsValid())
	{
		if (!ExportWrite.IsReady()) { return; }
		ExportWrite.Wait();
		ExportWrite = TFuture<void>();
	}
	const bool bWriteSample = !PendingSamples.IsEmpty();
	const bool bWriteEvents = !PendingEvents.IsEmpty();
	FString SampleText, EventText;
	if (bWriteSample)
	{
		SampleText = MoveTemp(PendingSamples);
		PendingSamples.Reset();
		if (!bSampleFileCreated)
		{
			SampleText = FString(SampleHeader) + SampleText;
			bSampleFileCreated = true;
		}
		ExportedSamples += PendingSampleLines;
		PendingSampleLines = 0;
	}
	if (bWriteEvents)
	{
		EventText = MoveTemp(PendingEvents);
		PendingEvents.Reset();
		if (!bEventFileCreated)
		{
			EventText = FString(EventHeader) + EventText;
			bEventFileCreated = true;
		}
		ExportedEvents += PendingEventLines;
		PendingEventLines = 0;
	}
	LastFlushWall = Wall;
	const FString SamplePathCopy = SamplePath;
	const FString EventPathCopy = EventPath;
	ExportWrite = Async(EAsyncExecution::ThreadPool,
		[SamplePathCopy, EventPathCopy, SampleText = MoveTemp(SampleText), EventText = MoveTemp(EventText),
			bWriteSample, bWriteEvents]()
		{
			IFileManager& Files = IFileManager::Get();
			if (bWriteSample)
			{
				FFileHelper::SaveStringToFile(SampleText, *SamplePathCopy,
					FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &Files, FILEWRITE_Append);
			}
			if (bWriteEvents)
			{
				FFileHelper::SaveStringToFile(EventText, *EventPathCopy,
					FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &Files, FILEWRITE_Append);
			}
		});

	// Rotate oversized logs so long sessions stay manageable. Only happens
	// after ~16 MB; waiting here keeps segment headers deterministic.
	IFileManager& FM = IFileManager::Get();
	if (FM.FileSize(*SamplePath) > MaxExportBytes || FM.FileSize(*EventPath) > MaxExportBytes)
	{
		ExportWrite.Wait();
		ExportWrite = TFuture<void>();
		WriteSummaryFile();
		++RotationIndex;
		StartExportSegment();
	}
}

void UCosmTelemetrySubsystem::WriteSummaryFile()
{
	if (!bAutoExport || Directory.IsEmpty() || SummaryPath.IsEmpty())
	{
		return;
	}
	IFileManager::Get().MakeDirectory(*Directory, true);
	const FString Json = FString::Printf(
		TEXT("{\n  \"schema\": 1,\n  \"contract_schema\": 1,\n  \"model_version\": \"%s\",\n  \"session\": \"%s\",\n  \"segment\": %d,\n  \"rotations\": %d,\n  \"samples\": %lld,\n  \"events\": %lld,\n  \"sample_interval_sim_sec\": %.2f,\n  \"samples_file\": \"%s\",\n  \"events_file\": \"%s\",\n  \"started_unix\": %.0f\n}\n"),
		*Sanitize(CosmFlightContracts::ModelVersion()), *SessionStamp, RotationIndex + 1, RotationIndex, ExportedSamples, ExportedEvents,
		SampleIntervalSec, *Sanitize(FPaths::GetCleanFilename(SamplePath)), *Sanitize(FPaths::GetCleanFilename(EventPath)),
		ExportStartUtc);
	FFileHelper::SaveStringToFile(Json, *SummaryPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

void UCosmTelemetrySubsystem::FlushExports()
{
	FlushBuffers(true);
}

int32 UCosmTelemetrySubsystem::GetSampleCount(const FGuid& VesselId) const
{
	const FVesselState* State = VesselStates.Find(VesselId);
	return State ? State->Ring.Num() : 0;
}

const FCosmVisualizationSnapshot& UCosmTelemetrySubsystem::GetSnapshot(ACosmPlayerController& Controller)
{
	const double Wall = FPlatformTime::Seconds();
	if (CachedSnapshotWall < 0.0 || Wall - CachedSnapshotWall >= SnapshotIntervalSec
		|| CachedController.Get() != &Controller)
	{
		CachedController = &Controller;
		CachedSnapshot = BuildSnapshot(Controller);
		CachedSnapshotWall = Wall;
		LastSnapshotMs = (FPlatformTime::Seconds() - Wall) * 1000.0;
		CosmPerf::SetGauge(TEXT("cosm.ui.viz_snapshot_ms"), LastSnapshotMs);
	}
	return CachedSnapshot;
}

FCosmVisualizationSnapshot UCosmTelemetrySubsystem::BuildSnapshot(ACosmPlayerController& Controller) const
{
	const double WallStart = FPlatformTime::Seconds();
	FCosmVisualizationSnapshot Out;
	Out.BuildWallSec = WallStart;
	Out.Overlays = Controller.GetMapOverlayFlags();
	Out.DisplayUnits = Controller.GetDisplayUnitSystem();
	Out.CursorRelSec = Controller.GetVizCursorRelSec();
	Out.TelemetryExportText = bAutoExport
		? FString::Printf(TEXT("AUTO-EXPORT %s"), *FPaths::GetCleanFilename(SamplePath))
		: FString(TEXT("EXPORT OFF"));
	Out.TelemetryEventCount = Events.Num();

	UWorld* World = GetWorld();
	AVessel* Vessel = World ? Controller.GetVizVessel() : nullptr;
	if (!World || !IsValid(Vessel))
	{
		return Out;
	}
	const UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	const UCosmFlightControlSubsystem* Control = World->GetSubsystem<UCosmFlightControlSubsystem>();
	const UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>();
	const UCosmSignalSubsystem* Signal = World->GetSubsystem<UCosmSignalSubsystem>();
	if (!Orbit || !Time)
	{
		Out.Validity = ECosmDataValidity::Invalid;
		return Out;
	}
	const FCosmVesselFlightState& State = Control ? Control->ReadState(Vessel) : UCosmFlightControlSubsystem::EmptyState();
	Out.SourceStateVersion = State.StateVersion;
	Out.ModelVersion = CosmFlightContracts::ModelVersion();
	Out.bHasExecution = State.bHasExecutionReport;
	if (State.bHasExecutionReport)
	{
		Out.Execution = State.ExecutionReport;
	}
	const FCosmBodyHandle Frame = Vessel->GetVelocityReferenceBody();
	FCosmBodyInfo Body;
	FVector P, V;
	if (!Orbit->GetBodyInfoAtTime(Frame, Vessel->GetStateUniverseTimeSec(), Body)
		|| !Vessel->GetBodyRelativeState(Frame, P, V))
	{
		return Out;
	}
	const double Now = Vessel->GetStateUniverseTimeSec();
	Out.TelemetrySampleCount = GetSampleCount(Vessel->GetPersistentId());
	const FGuid VesselId = Vessel->GetPersistentId();
	const FString VesselName = Vessel->GetName();
	const double Radius = P.Size();
	const FVector Up = Radius > 1.0 ? P / Radius : FVector::UpVector;
	const FVector Omega = Vessel->GetBodyAngularVelocityRadPerSec();
	const FVector SurfaceVel = FVector::CrossProduct(Omega, P);
	const FVector AirVel = V - SurfaceVel;
	const double GM = Body.GM;

	// ---------------------------------------------------------------- vessel
	{
		FCosmVizVessel& Vz = Out.Vessel;
		Vz.bValid = true;
		Vz.Name = VesselName;
		Vz.SoiName = Body.Name.ToString();
		Vz.bOnRails = Vessel->IsOnRails();
		Vz.bLanded = Vessel->IsLandedSleeping();
		Vz.bManual = !Vz.bOnRails && !Vz.bLanded;
		Vz.bDocked = Vessel->IsDocked();
		Vz.ModeLabel = Vz.bLanded ? TEXT("LANDED") : (Vz.bOnRails ? TEXT("RAILS") : TEXT("MANUAL"));
		if (Vz.bDocked) { Vz.ModeLabel += TEXT(" / DOCKED"); }
		Vz.SasLabel = Vessel->GetSasModeName();
		Vz.SignalText = Signal ? Signal->DescribeConnection(*Vessel) : FString(TEXT("n/a"));
		Vz.WarpText = FString::Printf(TEXT("x%.0f req x%.0f cap x%.0f%s"), Time->GetEffectiveWarpRate(),
			Time->GetRequestedWarpRate(), Time->GetWarpRateCap(), Time->IsWarpLocked() ? TEXT(" LOCKED") : TEXT(""));
		Vz.ExportText = Out.TelemetryExportText;
		Vz.EpochSec = Now;
		Vz.AltitudeM = Radius - Body.SurfaceRadiusM;
		Vz.OrbitalSpeedMps = V.Size();
		Vz.SurfaceSpeedMps = AirVel.Size();
		Vz.VerticalSpeedMps = V | Up;
		Vz.HorizontalSpeedMps = FMath::Sqrt(FMath::Max(0.0, V.SizeSquared() - Vz.VerticalSpeedMps * Vz.VerticalSpeedMps));
		Vz.DynamicPressurePa = Vessel->IsOnRails() ? 0.0 : Vessel->LastAero.DynamicPressurePa;
		Vz.MachNumber = Vessel->IsOnRails() ? 0.0 : Vessel->LastAero.Mach;
		if (!Vessel->IsOnRails() && Vz.DynamicPressurePa > 0.0)
		{
			Vz.AngleOfAttackDeg = Vessel->LastAero.AngleOfAttackDeg;
			Vz.AeroLiftN = Vessel->LastAero.LiftN;
			Vz.AeroDragN = Vessel->LastAero.DragN;
			Vz.AeroTorqueNm = Vessel->LastAero.TorqueLocalNm.Size();
		}
		Vz.ThrustN = Vessel->GetLastAppliedThrustN();
		Vz.Throttle = Vessel->GetThrottle();
		Vz.MassKg = Vessel->GetWetMassKg();
		Vz.FuelKg = Vessel->GetTotalActiveFuelKg();
		Vz.DryMassKg = FMath::Max(0.0, Vz.MassKg - Vz.FuelKg);
		Vz.TWR = (Vz.MassKg > 1.0 && GM > 0.0) ? Vessel->MaxThrustN / (Vz.MassKg * (GM / FMath::Max(Radius * Radius, 1.0))) : 0.0;
		Vz.IspSec = Vessel->IspSec;
		Vz.AccelMps2 = Vz.MassKg > 1.0 ? Vz.ThrustN / Vz.MassKg : 0.0;
		Vz.GForce = Vz.AccelMps2 / 9.80665;
		Vz.MassFlowKgSec = Vessel->IspSec > 0.0 ? Vz.ThrustN / (Vessel->IspSec * 9.80665) : 0.0;
		const FCosmElectricalBus& Bus = Vessel->GetElectricalBus();
		Vz.ChargeEC = Bus.ChargeEC;
		Vz.ChargeCapacityEC = Bus.CapacityEC;
		Vz.NetPowerECPerSec = Bus.GenerationECPerSec - Bus.DrawECPerSec;
		Vz.HeatTempK = Vessel->HeatTempK;
		Vz.HeatLimitK = Vessel->GetHullMaxTemperatureK();
		Vz.HeatFluxWm2 = Vessel->HeatFluxWm2;
		Vz.HeatShieldCoverage = Vessel->GetHeatShieldCoverage();
		Vz.CriticalShieldProtection01 = Vessel->GetThermal().CriticalShieldProtection01;
		Vz.CriticalPartId = Vessel->GetThermal().CriticalPartId;
		Vz.ShieldTemperatureK = Vessel->GetThermal().HottestShieldK;
		Vz.AblatorRemaining01 = Vessel->GetThermal().AblatorFraction();
		Vz.MaxJointUtilization = Vessel->GetLastJointUtilization();
		for (const CosmStructure::FCosmPartForceRecord& Row : Vessel->GetStepForceRecords())
		{
			Vz.WorstLoadN = FMath::Max(Vz.WorstLoadN, Row.ForceLocalN.Size());
		}

		const FCosmVesselStats& Stats = Vessel->GetStats();
		Vz.PartCount = Stats.PartCount;
		Vz.CurrentStage = Vessel->GetCurrentStage();
		Vz.StageCount = Stats.StageCount;
		if (const UVesselDefinition* Def = Vessel->GetVesselDefinition())
		{
			for (const FCosmVesselPartInstance& Inst : Def->Parts)
			{
				if (Inst.Part && Inst.Stage >= Vz.CurrentStage)
				{
					Vz.CrewCount += FMath::Max(Inst.Part->CrewCapacity, 0);
				}
			}
		}
		const TArray<double>& StageFuel = Vessel->GetStageFuelKgArray();
		double RemainingMass = Vz.MassKg;
		for (int32 Stage = Vz.CurrentStage; Stage < Vz.StageCount; ++Stage)
		{
			FCosmVizStageRow Row;
			Row.Stage = Stage;
			Row.DryMassKg = Stats.StageDryMassKg.IsValidIndex(Stage) ? Stats.StageDryMassKg[Stage] : 0.0;
			Row.CapacityKg = Stats.StageFuelCapacityKg.IsValidIndex(Stage) ? Stats.StageFuelCapacityKg[Stage] : 0.0;
			Row.FuelKg = StageFuel.IsValidIndex(Stage) ? StageFuel[Stage] : 0.0;
			Row.ThrustN = Stats.StageThrustN.IsValidIndex(Stage) ? Stats.StageThrustN[Stage] : 0.0;
			Row.IspSec = Stats.StageIspSec.IsValidIndex(Stage) ? Stats.StageIspSec[Stage] : 0.0;
			Row.bCurrent = Stage == Vz.CurrentStage;
			if (const UVesselDefinition* Def = Vessel->GetVesselDefinition())
			{
				for (const FCosmVesselPartInstance& Inst : Def->Parts)
				{
					if (Inst.Part && Inst.Stage == Stage && Inst.Part->Category == EPartCategory::Engine
						&& Inst.Part->Engine.MaxThrustN > 0.0)
					{
						++Row.Engines;
					}
				}
			}
			const double Fuel = FMath::Clamp(Row.FuelKg, 0.0, FMath::Max(RemainingMass - 1.0, 0.0));
			if (Row.IspSec > 0.0 && Fuel > 0.01 && RemainingMass > Fuel)
			{
				Row.DeltaVMps = Row.IspSec * 9.80665 * FMath::Loge(RemainingMass / (RemainingMass - Fuel));
			}
			Vz.TotalDeltaVMps += Row.DeltaVMps;
			if (Row.bCurrent)
			{
				Vz.CurrentStageDeltaVMps = Row.DeltaVMps;
			}
			Vz.Stages.Add(Row);
			RemainingMass = FMath::Max(RemainingMass - Fuel - Row.DryMassKg, 0.0);
		}

		auto AddAlarm = [&Vz](uint8 Severity, const FString& Text)
		{
			Vz.Alarms.Add({ Severity, Text });
		};
		if (Bus.CapacityEC > 0.0 && Vz.NetPowerECPerSec < -1.0e-6)
		{
			const double SecondsLeft = Bus.DrawECPerSec > Bus.GenerationECPerSec
				? Bus.ChargeEC / (Bus.DrawECPerSec - Bus.GenerationECPerSec) : 0.0;
			AddAlarm(Bus.IsPowered() ? 1 : 2,
				FString::Printf(TEXT("POWER %.1f EC/s (-%s)"), Vz.NetPowerECPerSec, *VizDuration(SecondsLeft)));
		}
		if (Vz.HeatLimitK > 0.0 && Vz.HeatTempK > 0.75 * Vz.HeatLimitK)
		{
			AddAlarm(Vz.HeatTempK > 0.95 * Vz.HeatLimitK ? 2 : 1,
				FString::Printf(TEXT("HEAT %s %.0f / %.0f K"), *Vz.CriticalPartId.ToString(), Vz.HeatTempK, Vz.HeatLimitK));
		}
		if (Vz.MaxJointUtilization > 0.35)
		{
			AddAlarm(Vz.MaxJointUtilization > 0.8 ? 2 : 1,
				FString::Printf(TEXT("JOINT LOAD %.2f"), Vz.MaxJointUtilization));
		}
		if (Vz.FuelKg <= 1.0)
		{
			AddAlarm(2, TEXT("FUEL EMPTY"));
		}
		else if (Vz.Stages.Num() > 0 && Vz.Stages[0].CapacityKg > 0.0 && Vz.Stages[0].FuelKg < 0.05 * Vz.Stages[0].CapacityKg)
		{
			AddAlarm(1, FString::Printf(TEXT("LOW FUEL STAGE %d"), Vz.CurrentStage));
		}
		if (!CosmCommandAuthority::CanCommand(*Vessel))
		{
			AddAlarm(2, TEXT("NO COMMAND LINK"));
		}
		if (Vessel->HasImpactDamage() || Vessel->bStructuralFailure)
		{
			AddAlarm(2, TEXT("HULL DAMAGE"));
		}
	}

	// ---------------------------------------------------------------- series
	{
		const FVesselState* RingState = VesselStates.Find(VesselId);
		if (RingState && !RingState->Ring.IsEmpty())
		{
			const int32 Count = RingState->Ring.Num();
			const int32 Start = FMath::Max(0, Count - 900);
			for (int32 Index = Start; Index < Count; ++Index)
			{
				const FCosmTelemetrySample& S = RingState->Ring.At(Index);
				const double X = S.EpochSec - Now;
				Out.Series.AltitudeM.Add(FVector2D(X, S.AltitudeM));
				Out.Series.SpeedMps.Add(FVector2D(X, S.OrbitalSpeedMps));
				Out.Series.Throttle01.Add(FVector2D(X, S.Throttle));
				Out.Series.DynamicPressurePa.Add(FVector2D(X, S.DynamicPressurePa));
				Out.Series.AccelMps2.Add(FVector2D(X, S.AccelMps2));
			}
		}
		Out.Series.AltitudeM.Add(FVector2D(0.0, Out.Vessel.AltitudeM));
		Out.Series.SpeedMps.Add(FVector2D(0.0, Out.Vessel.OrbitalSpeedMps));
		Out.Series.Throttle01.Add(FVector2D(0.0, Out.Vessel.Throttle));
		Out.Series.DynamicPressurePa.Add(FVector2D(0.0, Out.Vessel.DynamicPressurePa));
		Out.Series.AccelMps2.Add(FVector2D(0.0, Out.Vessel.AccelMps2));
	}

	// ---------------------------------------------------------------- orbit
	FOrbitalElements Elements;
	const bool bElements = CosmKepler::StateToElements(P, V, GM, Now, Elements)
		&& FMath::IsFinite(Elements.SemiMajorAxisM) && FMath::IsFinite(Elements.Eccentricity);
	const bool bBound = bElements && Elements.SemiMajorAxisM > 0.0 && Elements.Eccentricity >= 0.0 && Elements.Eccentricity < 1.0;
	{
		FCosmVizOrbit& Ob = Out.Orbit;
		Ob.bValid = bElements;
		Ob.bBound = bBound;
		Ob.BodyName = Body.Name.ToString();
		Ob.SurfaceRadiusM = Body.SurfaceRadiusM;
		Ob.AtmoTopM = Body.AtmosphereTopM;
		Ob.bHasAtmosphere = Body.AtmosphereTopM > 0.0;
		Ob.SafeWarpM = Body.SafeWarpAltitudeM;
		Ob.SoiRadiusM = Body.SOIRadiusM;
		Ob.RadiusM = Radius;
		Ob.SpeedMps = V.Size();
		Ob.CircularSpeedMps = Radius > 1.0 ? FMath::Sqrt(GM / Radius) : 0.0;
		Ob.EscapeDeltaVMps = Radius > 1.0 ? FMath::Sqrt(2.0 * GM / Radius) - V.Size() : 0.0;
		Ob.SpecificEnergyJ = 0.5 * V.SizeSquared() - GM / FMath::Max(Radius, 1.0);
		Ob.ModeText = Out.Vessel.ModeLabel;
		if (bElements)
		{
			Ob.A = Elements.SemiMajorAxisM;
			Ob.E = Elements.Eccentricity;
			Ob.IncDeg = Elements.InclinationDeg;
			Ob.RaanDeg = Elements.AscendingNodeDeg;
			Ob.ArgPeDeg = Elements.ArgPeriapsisDeg;
			if (bBound)
			{
				Ob.PeriodSec = 2.0 * UE_DOUBLE_PI * FMath::Sqrt(FMath::Pow(Ob.A, 3.0) / FMath::Max(GM, 1.0));
				Ob.ApAltM = Ob.A * (1.0 + Ob.E) - Body.SurfaceRadiusM;
				Ob.PeAltM = Ob.A * (1.0 - Ob.E) - Body.SurfaceRadiusM;
				Ob.TimeToApSec = CosmTransferPlanner::TimeToApsisFromElements(Elements, GM, Now, true);
				Ob.TimeToPeSec = CosmTransferPlanner::TimeToPeriapsisFromElements(Elements, GM, Now);
			}
			else if (Ob.E > 1.0)
			{
				Ob.PeAltM = Ob.A * (1.0 - Ob.E) - Body.SurfaceRadiusM;
				Ob.TimeToPeSec = CosmTransferPlanner::TimeToPeriapsisFromElements(Elements, GM, Now);
			}

			// Orbital plane basis for the 2D plot.
			const FVector H = FVector::CrossProduct(P, V);
			const double HMag = H.Size();
			const FVector Hhat = HMag > 1.0e-6 ? H / HMag : FVector::UpVector;
			const FVector EccVec = GM > 0.0 ? FVector::CrossProduct(V, H) / GM - P.GetSafeNormal() : FVector::ZeroVector;
			Ob.PlaneN = Hhat;
			if (Ob.E > 1.0e-6 && !EccVec.IsNearlyZero())
			{
				Ob.PlaneP = EccVec.GetSafeNormal();
			}
			else
			{
				FVector Ref = FMath::Abs(Hhat.Z) > 0.9 ? FVector::ForwardVector : FVector::UpVector;
				Ob.PlaneP = FVector::VectorPlaneProject(Ref, Hhat).GetSafeNormal();
				if (Ob.PlaneP.IsNearlyZero()) { Ob.PlaneP = FVector::ForwardVector; }
			}
			Ob.PlaneQ = FVector::CrossProduct(Hhat, Ob.PlaneP).GetSafeNormal();
			Ob.NuRad = FMath::Atan2(P | Ob.PlaneQ, P | Ob.PlaneP);

			// Current orbit outline.
			if (bBound)
			{
				FOrbitalElements Sample = Elements;
				Sample.EpochTimeSec = 0.0;
				const int32 Segments = 160;
				Ob.CurrentPointsRelM.Reserve(Segments + 1);
				for (int32 I = 0; I <= Segments; ++I)
				{
					Sample.MeanAnomalyAtEpoch = 2.0 * UE_DOUBLE_PI * I / Segments;
					CosmKepler::FOrbitalState St;
					if (CosmKepler::SolveState(Sample, GM, 0.0, St))
					{
						Ob.CurrentPointsRelM.Add(St.PosM);
					}
				}
			}
			else if (Ob.E > 1.0 && HMag > 1.0)
			{
				const double Param = HMag * HMag / GM;
				double NuLim = FMath::Acos(FMath::Clamp(-1.0 / Ob.E, -1.0, 1.0)) * 0.97;
				if (Body.SOIRadiusM > 0.0)
				{
					const double CosLim = (Param / Body.SOIRadiusM - 1.0) / Ob.E;
					if (CosLim > -1.0 && CosLim < 1.0)
					{
						NuLim = FMath::Min(NuLim, FMath::Acos(CosLim));
					}
				}
				const int32 Segments = 160;
				Ob.CurrentPointsRelM.Reserve(Segments + 1);
				for (int32 I = 0; I <= Segments; ++I)
				{
					const double Nu = -NuLim + 2.0 * NuLim * I / Segments;
					const double R = Param / (1.0 + Ob.E * FMath::Cos(Nu));
					if (FMath::IsFinite(R) && R > 0.0)
					{
						Ob.CurrentPointsRelM.Add((Ob.PlaneP * FMath::Cos(Nu) + Ob.PlaneQ * FMath::Sin(Nu)) * R);
					}
				}
			}
		}

		// Selected maneuver node's result orbit.
		FCosmManeuverNode SelNode;
		if (Controller.GetSelectedManeuverNode(SelNode) && SelNode.bValid && SelNode.bResultBound
			&& SelNode.ParentBody.Handle == Frame.Handle && SelNode.ResultElements.SemiMajorAxisM > 0.0
			&& SelNode.ResultElements.Eccentricity >= 0.0 && SelNode.ResultElements.Eccentricity < 1.0)
		{
			Ob.bHasNodeResult = true;
			Ob.bHasNodePos = true;
			Ob.NodePosRelM = SelNode.BasePosRelM;
			const int32 Segments = 128;
			FOrbitalElements Sample = SelNode.ResultElements;
			Sample.EpochTimeSec = 0.0;
			Ob.ResultPointsRelM.Reserve(Segments + 1);
			for (int32 I = 0; I <= Segments; ++I)
			{
				Sample.MeanAnomalyAtEpoch = 2.0 * UE_DOUBLE_PI * I / Segments;
				CosmKepler::FOrbitalState St;
				if (CosmKepler::SolveState(Sample, GM, 0.0, St))
				{
					Ob.ResultPointsRelM.Add(St.PosM);
				}
			}
		}

		// Target body orbit + current position when it orbits the same body.
		const FCosmBodyHandle NavTarget = Controller.GetNavigationTarget();
		if (NavTarget.IsValid() && NavTarget.Handle != Frame.Handle)
		{
			FCosmBodyInfo TargetInfo;
			FOrbitalElements TargetElem;
			if (Orbit->GetBodyInfoAtTime(NavTarget, Now, TargetInfo) && Orbit->GetBodyElements(NavTarget, TargetElem)
				&& TargetInfo.ParentHandle.Handle == Frame.Handle && TargetElem.SemiMajorAxisM > 0.0
				&& TargetElem.Eccentricity >= 0.0 && TargetElem.Eccentricity < 1.0)
			{
				Ob.bHasTarget = true;
				Ob.TargetRelM = TargetInfo.UniPosM - Body.UniPosM;
				const int32 Segments = 128;
				FOrbitalElements Sample = TargetElem;
				Sample.EpochTimeSec = 0.0;
				Ob.TargetPointsRelM.Reserve(Segments + 1);
				for (int32 I = 0; I <= Segments; ++I)
				{
					Sample.MeanAnomalyAtEpoch = 2.0 * UE_DOUBLE_PI * I / Segments;
					CosmKepler::FOrbitalState St;
					if (CosmKepler::SolveState(Sample, GM, 0.0, St))
					{
						Ob.TargetPointsRelM.Add(St.PosM);
					}
				}
			}
		}

		// Past trail from the telemetry ring.
		const FVesselState* RingState = VesselStates.Find(VesselId);
		if (RingState && !RingState->Ring.IsEmpty())
		{
			const int32 Count = RingState->Ring.Num();
			const int32 Start = FMath::Max(0, Count - 200);
			for (int32 Index = Start; Index < Count; ++Index)
			{
				const FCosmTelemetrySample& S = RingState->Ring.At(Index);
				if (S.Body.Handle == Frame.Handle)
				{
					Ob.TrackPointsRelM.Add(S.PositionRelM);
				}
			}
		}

		// Altitude profile (past ring + future one orbit / 1800 s) and ground track.
		const double FutureSpan = bBound ? FMath::Clamp(Ob.PeriodSec, 60.0, 86400.0) : 1800.0;
		if (bElements)
		{
			for (int32 I = 1; I <= 48; ++I)
			{
				const double Dt = FutureSpan * I / 48.0;
				CosmKepler::FOrbitalState St;
				if (CosmKepler::SolveState(Elements, GM, Now + Dt, St))
				{
					const double Alt = St.PosM.Size() - Body.SurfaceRadiusM;
					Out.Series.AltitudeM.Add(FVector2D(Dt, Alt));
				}
			}
		}

		// Time cursor readout + marker: past samples come from the telemetry ring,
		// future (or ring-missed) positions from the current orbit prediction.
		{
			const double CursorRel = Out.CursorRelSec;
			Out.Series.CursorRelSec = CursorRel;
			if (FMath::Abs(CursorRel) > 1.0e-3)
			{
				const double TargetEpoch = Now + CursorRel;
				bool bHaveCursor = false;
				FVector CursorPos = FVector::ZeroVector;
				double CursorSpeed = 0.0;
				double CursorAlt = 0.0;
				if (CursorRel <= 0.0 && RingState && !RingState->Ring.IsEmpty())
				{
					const FCosmTelemetrySample* Best = nullptr;
					double BestDt = 1.0e18;
					for (int32 Index = 0; Index < RingState->Ring.Num(); ++Index)
					{
						const FCosmTelemetrySample& Sample = RingState->Ring.At(Index);
						if (Sample.Body.Handle != Frame.Handle) { continue; }
						const double Dt = FMath::Abs(Sample.EpochSec - TargetEpoch);
						if (Dt < BestDt) { BestDt = Dt; Best = &Sample; }
					}
					if (Best && BestDt <= 2.0)
					{
						bHaveCursor = true;
						CursorPos = Best->PositionRelM;
						CursorSpeed = Best->OrbitalSpeedMps;
						CursorAlt = Best->AltitudeM;
					}
				}
				if (!bHaveCursor && bElements)
				{
					CosmKepler::FOrbitalState St;
					if (CosmKepler::SolveState(Elements, GM, TargetEpoch, St))
					{
						bHaveCursor = true;
						CursorPos = St.PosM;
						CursorSpeed = St.VelMps.Size();
						CursorAlt = St.PosM.Size() - Body.SurfaceRadiusM;
					}
				}
				if (bHaveCursor)
				{
					Ob.bHasCursorPos = true;
					Ob.CursorPosRelM = CursorPos;
					Out.Series.bHasCursor = true;
					Out.Series.CursorAltitudeM = CursorAlt;
					Out.Series.CursorSpeedMps = CursorSpeed;
				}
			}
		}

		// Ground track: past ring samples + now + future, body-fixed.
		if (Body.SurfaceRadiusM > 0.0)
		{
			const FVector NowDir = P.GetSafeNormal();
			Ob.CurrentLatDeg = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(NowDir.Z, -1.0, 1.0)));
			Ob.CurrentLonDeg = FMath::RadiansToDegrees(FMath::Atan2(NowDir.Y, NowDir.X));
			auto AddGround = [&](const FVector& InertialDir, double RelSec)
			{
				const FVector Fixed = RotateAround(InertialDir.GetSafeNormal(), Omega, -RelSec);
				Ob.GroundLatLon.Add(FVector2D(
					FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(Fixed.Z, -1.0, 1.0))),
					FMath::RadiansToDegrees(FMath::Atan2(Fixed.Y, Fixed.X))));
				Ob.GroundPointsRelM.Add(InertialDir.GetSafeNormal() * Body.SurfaceRadiusM);
				Ob.GroundRelSec.Add(RelSec);
			};
			if (RingState && !RingState->Ring.IsEmpty())
			{
				const int32 Count = RingState->Ring.Num();
				const int32 Start = FMath::Max(0, Count - 80);
				for (int32 Index = Start; Index < Count - 1; ++Index)
				{
					const FCosmTelemetrySample& S = RingState->Ring.At(Index);
					if (S.Body.Handle == Frame.Handle && S.PositionRelM.SizeSquared() > 1.0)
					{
						AddGround(S.PositionRelM / S.PositionRelM.Size(), S.EpochSec - Now);
					}
				}
			}
			Ob.GroundNowIndex = Ob.GroundLatLon.Num();
			AddGround(NowDir, 0.0);
			if (bElements)
			{
				for (int32 I = 1; I <= 40; ++I)
				{
					const double Dt = FutureSpan * I / 40.0;
					CosmKepler::FOrbitalState St;
					if (CosmKepler::SolveState(Elements, GM, Now + Dt, St))
					{
						AddGround(St.PosM.GetSafeNormal(), Dt);
					}
				}
			}
		}

		// Upcoming event schedule.
		{
			auto AddFuture = [&Ob, Now](double Epoch, const TCHAR* Kind, const FString& Text, bool bWarning = false)
			{
				if (Epoch > Now + 0.25 && FMath::IsFinite(Epoch))
				{
					FCosmVizEvent Ev;
					Ev.EpochSec = Epoch;
					Ev.Kind = Kind;
					Ev.Text = Text;
					Ev.bFuture = true;
					Ev.bWarning = bWarning;
					Ob.Schedule.Add(Ev);
				}
			};
			if (bBound)
			{
				AddFuture(Now + Ob.TimeToApSec, TEXT("APOAPSIS"), FString::Printf(TEXT("Ap %.0f km"), Ob.ApAltM / 1000.0));
				AddFuture(Now + Ob.TimeToPeSec, TEXT("PERIAPSIS"), FString::Printf(TEXT("Pe %.0f km"), Ob.PeAltM / 1000.0));
			}
			FCosmManeuverNode NextNode;
			if (Controller.GetNextManeuverNode(NextNode) && NextNode.bValid)
			{
				double BurnSec = 0.0, LeadSec = 0.0;
				UCosmFlightControlSubsystem::GetNodeBurnTiming(*Vessel, NextNode, BurnSec, LeadSec);
				AddFuture(NextNode.NodeTimeSec - LeadSec, TEXT("NODE BURN"),
					FString::Printf(TEXT("%.0f m/s, burn %.0f s"), NextNode.DeltaVMps.Size(), BurnSec));
			}
			FCosmTransferPlan Plan;
			if (Controller.GetActiveTransferPlan(Plan) && Plan.bValid)
			{
				AddFuture(Plan.DepartureTimeSec, TEXT("DEPARTURE"), FString::Printf(TEXT("%s -> %s"), *Plan.OriginName, *Plan.TargetName));
				AddFuture(Plan.ArrivalTimeSec, TEXT("ARRIVAL"), FString::Printf(TEXT("%s capture"), *Plan.TargetName));
			}
			if (State.Rendezvous && State.Rendezvous->IsRunning() && State.Rendezvous->ArrivalSec > Now)
			{
				AddFuture(State.Rendezvous->ArrivalSec, TEXT("RENDEZVOUS"), TEXT("arrival / velocity match"));
			}
			Ob.Schedule.Sort([](const FCosmVizEvent& A, const FCosmVizEvent& B) { return A.EpochSec < B.EpochSec; });
			if (Ob.Schedule.Num() > 8)
			{
				Ob.Schedule.SetNum(8);
			}
		}
	}

	// ---------------------------------------------------------------- uncertainty (Monte Carlo dispersion)
	if (bElements && bBound)
	{
		CosmDispersion::FOptions Options;
		Options.HorizonSec = FMath::Clamp(Out.Orbit.PeriodSec > 0.0 ? Out.Orbit.PeriodSec : 600.0, 60.0, 3600.0);
		const CosmDispersion::FResult Dispersion = CosmDispersion::Build(Elements, GM, Now, Options);
		if (Dispersion.bValid)
		{
			FCosmVizUncertainty& U = Out.Uncertainty;
			U.bEnabled = true;
			U.SampleCount = Dispersion.SampleCount;
			U.ConfidenceLevel = Dispersion.ConfidenceLevel;
			U.Seed = Dispersion.Seed;
			U.Method = Dispersion.Method;
			U.ModelAssumption = Dispersion.ModelAssumption;
			U.HorizonSec = Dispersion.HorizonSec;
			U.PositionSigmaM = Dispersion.PositionSigmaM;
			U.VelocitySigmaMps = Dispersion.VelocitySigmaMps;
			for (const CosmDispersion::FPoint& Point : Dispersion.Points)
			{
				const double Dt = Point.EpochSec - Now;
				U.EnvelopeRadiusM.Add(FVector2D(Dt, Point.EnvelopeRadiusM));
				U.PositionSigmaMByTime.Add(FVector2D(Dt, Point.PositionSigmaM));
			}
		}
	}

	// ---------------------------------------------------------------- maneuver
	{
		FCosmVizManeuver& Mn = Out.Maneuver;
		Controller.GetManeuverNodeChain(Mn.Nodes);
		Mn.bHasNode = Mn.Nodes.Num() > 0;
		Mn.SelectedStage = FMath::Clamp(Controller.GetSelectedManeuverStage(), 0, FMath::Max(Mn.Nodes.Num() - 1, 0));
		Mn.AvailableDvMps = Out.Vessel.TotalDeltaVMps;
		Mn.CurrentStageDvMps = Out.Vessel.CurrentStageDeltaVMps;
		FCosmManeuverNode Selected;
		if (Controller.GetSelectedManeuverNode(Selected) && Selected.bValid)
		{
			Mn.SelectedProgradeMps = Selected.ProgradeMps;
			Mn.SelectedNormalMps = Selected.NormalMps;
			Mn.SelectedRadialMps = Selected.RadialMps;
			Mn.SelectedTotalDvMps = Selected.DeltaVMps.Size();
			Mn.SelectedStatus = Selected.Status;
			if (Selected.bResultBound && Selected.ResultElements.SemiMajorAxisM > 0.0)
			{
				FCosmBodyInfo Parent;
				if (Orbit->GetBodyInfo(Selected.ParentBody, Parent))
				{
					Mn.bResultBound = true;
					const double A = Selected.ResultElements.SemiMajorAxisM;
					const double E = Selected.ResultElements.Eccentricity;
					Mn.ResultApAltM = A * (1.0 + E) - Parent.SurfaceRadiusM;
					Mn.ResultPeAltM = A * (1.0 - E) - Parent.SurfaceRadiusM;
					Mn.ResultEcc = E;
					Mn.ResultIncDeg = Selected.ResultElements.InclinationDeg;
					Mn.ResultPeriodSec = Parent.GM > 0.0 ? 2.0 * UE_DOUBLE_PI * FMath::Sqrt(FMath::Pow(A, 3.0) / Parent.GM) : 0.0;
				}
			}
			FCosmManeuverNode BurnNode = Selected;
			if (State.ActiveManeuverNode.bValid)
			{
				BurnNode = State.ActiveManeuverNode;
			}
			if (UCosmFlightControlSubsystem::GetNodeBurnTiming(*Vessel, BurnNode, Mn.BurnSec, Mn.BurnLeadSec))
			{
				Mn.BurnIgnitionUT = BurnNode.NodeTimeSec - Mn.BurnLeadSec;
				Mn.BurnCountdownSec = Mn.BurnIgnitionUT - Now;
			}
		}
		const FCosmVesselAutomationCommand& Cmd = Vessel->GetAutomationCommand();
		Mn.bBurnActive = State.bNodeBurnActive;
		Mn.bBurnWaiting = State.bNodeBurnWaiting;
		Mn.bBurnAligning = State.bNodeBurnAligning;
		Mn.bBurnAuto = State.bNodeBurnAuto;
		Mn.bBurnForceWarp = State.bNodeBurnForceWarp;
		Mn.bWarpToTargetActive = State.bWarpToTargetActive;
		Mn.BurnTargetDvMps = State.NodeBurnTargetDv;
		if (State.bNodeBurnActive)
		{
			const FVector Delta = State.NodeBurnEngineBaselineMps.IsSet()
				? Vessel->GetEngineDeltaVMps() - *State.NodeBurnEngineBaselineMps
				: V - State.NodeBurnStartVel;
			Mn.BurnProgressMps = FVector::DotProduct(Delta, State.NodeBurnDirection);
			Mn.BurnRemainingSec = Out.Vessel.AccelMps2 > 0.01
				? FMath::Max(0.0, State.NodeBurnTargetDv - Mn.BurnProgressMps) / Out.Vessel.AccelMps2 : 0.0;
		}
		const FVector DesiredDir = !Cmd.GuidanceDirection.IsNearlyZero() ? Cmd.GuidanceDirection.GetSafeNormal()
			: (!State.NodeBurnDirection.IsNearlyZero() ? State.NodeBurnDirection : FVector::ZeroVector);
		if (!DesiredDir.IsNearlyZero())
		{
			const FVector Nose = Vessel->GetPhysicsUpVector().GetSafeNormal();
			Mn.bHasAttitudeError = true;
			Mn.AttitudeErrorDeg = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Nose | DesiredDir, -1.0, 1.0)));
		}
		Mn.CommandThrottle = Cmd.ThrottleTarget.IsSet() ? *Cmd.ThrottleTarget : -1.0;
		Mn.ActualThrottle = Vessel->GetThrottle();
		Mn.Summary = Controller.GetManeuverSummary();

		if (const FCosmTransferCandidate* Cand = Controller.GetSelectedTransferCandidate())
		{
			Mn.bHasCandidate = true;
			Mn.CandidateTitle = FString::Printf(TEXT("%s -> %s"), *Out.Vessel.SoiName, *Cand->RouteSummary);
			Mn.CandidateSummary = FString::Printf(TEXT("dV %.2f km/s  (esc %.2f + cap %.2f)  margin %+.0f%%  %s"),
				Cand->TotalDeltaVMps / 1000.0, Cand->DepartureDeltaVMps / 1000.0, Cand->CaptureDeltaVMps / 1000.0,
				100.0 * Cand->MarginFraction, *Cand->CaptureModeLabel);
			Mn.CandidateDetail = FString::Printf(TEXT("%s  T+%s  TOF %s  %s"), *Cand->Summary,
				*VizDuration(Cand->TimeToWindowSec), *VizDuration(Cand->TransferDurationSec),
				Cand->bExecutable ? TEXT("EXECUTABLE") : TEXT("PREVIEW ONLY"));
			Mn.bCandidateExecutable = Cand->bExecutable;
		}
		FCosmTransferPlan Plan;
		if (Controller.GetActiveTransferPlan(Plan) && Plan.bValid)
		{
			Mn.bHasTransferPlan = true;
			Mn.TransferPlanText = FString::Printf(TEXT("ACTIVE: %s  dV %.2f km/s  T+%s  flight %s"),
				*Plan.Status, Plan.DeltaVMps / 1000.0,
				*VizDuration(FMath::Max(0.0, Plan.DepartureTimeSec - Now)), *VizDuration(Plan.TransferDurationSec));
		}
	}

	// ---------------------------------------------------------------- nav
	{
		FCosmVizNav& Nv = Out.Nav;
		Nv.NowSec = Now;
		Nv.SignalText = Out.Vessel.SignalText;
		Nv.WarpText = Out.Vessel.WarpText;
		auto PushStep = [&Nv](const TCHAR* Label, uint8 StepState) { Nv.Steps.Add({ Label, StepState }); };
		if (State.Ascent && State.Ascent->IsRunning())
		{
			const FCosmAscentTask& Task = *State.Ascent;
			Nv.TaskKind = TEXT("ASCENT");
			const int32 CurrentMode = static_cast<int32>(Task.Mode);
			static const TCHAR* ModeNames[] = { TEXT("VERTICAL"), TEXT("GRAVITY TURN"), TEXT("COAST TO APOAPSIS"), TEXT("CIRCULARIZE") };
			for (int32 I = 0; I < 4; ++I)
			{
				PushStep(ModeNames[I], I < CurrentMode ? 2 : (I == CurrentMode ? 1 : 0));
			}
			Nv.TaskDetail = FString::Printf(TEXT("Target orbit %.0f km  |  maxQ %.1f kPa  |  maxG %.2f  |  mode %s"),
				Task.TargetAltitudeM / 1000.0, Task.MaxDynamicPressurePa / 1000.0, Task.MaxAccelerationG, ModeNames[CurrentMode]);
			Nv.PhaseText = ModeNames[CurrentMode];
		}
		else if (State.Landing && State.Landing->IsRunning())
		{
			const FCosmLandingTask& Task = *State.Landing;
			Nv.TaskKind = TEXT("LANDING");
			const int32 Phase = static_cast<int32>(Task.Phase);
			PushStep(TEXT("COAST"), Phase > 0 ? 2 : 1);
			PushStep(TEXT("APPROACH"), Phase == 1 ? 1 : (Phase > 1 ? 2 : 0));
			PushStep(TEXT("LANDED"), Phase == 2 ? 2 : 0);
			Nv.TaskDetail = FString::Printf(TEXT("Site radius %.1f km  |  miss %.1f m  |  contact %.1f m/s"),
				Task.SiteRadiusM / 1000.0, Task.MissDistanceM, Task.ContactVelocityMps.Size());
			Nv.PhaseText = Phase == 0 ? TEXT("COAST") : (Phase == 1 ? TEXT("APPROACH") : TEXT("LANDED"));
		}
		else if (State.Rendezvous && State.Rendezvous->IsRunning())
		{
			const FCosmRendezvousTask& Task = *State.Rendezvous;
			Nv.TaskKind = TEXT("RENDEZVOUS");
			const int32 Phase = static_cast<int32>(Task.Phase);
			static const TCHAR* PhaseNames[] = { TEXT("DEPARTURE"), TEXT("COAST"), TEXT("MATCH VELOCITY"), TEXT("APPROACH"), TEXT("CLOSING"), TEXT("COMPLETE") };
			for (int32 I = 0; I < 6; ++I)
			{
				PushStep(PhaseNames[I], Phase > I ? 2 : (Phase == I ? 1 : 0));
			}
			Nv.TaskDetail = FString::Printf(TEXT("%s  |  arrival T-%s  |  %s"),
				Task.bDock ? TEXT("dock") : TEXT("rendezvous"), *VizDuration(FMath::Max(0.0, Task.ArrivalSec - Now)), *Task.Status);
			Nv.PhaseText = PhaseNames[FMath::Clamp(Phase, 0, 5)];
		}
		else if (State.bAutoTransferActive)
		{
			Nv.TaskKind = TEXT("AUTO TRANSFER");
			PushStep(TEXT("DEPARTURE BURN"), State.AutoTransferPhase == 1 ? 1 : (State.AutoTransferPhase > 1 ? 2 : 0));
			PushStep(TEXT("COAST / MCC"), State.AutoTransferPhase == 2 ? 1 : (State.AutoTransferPhase > 2 ? 2 : 0));
			PushStep(TEXT("CAPTURE BURN"), State.AutoTransferPhase == 3 ? 1 : (State.AutoTransferPhase > 3 ? 2 : 0));
			PushStep(TEXT("NEXT LEG"), State.AutoTransferPhase == 4 ? 1 : 0);
			Nv.AutoStatus = Controller.GetAutoTransferStatus();
			Nv.RouteText = Controller.GetRouteSummary();
			Nv.TaskDetail = FString::Printf(TEXT("leg %d/%d  |  progress %.0f%%  |  %s"),
				State.ActiveRouteStep + 1, FMath::Max(1, State.ActiveRoute.Num()),
				100.0 * Controller.GetTransferPlannerTrackProgress(), *Nv.RouteText);
			Nv.PhaseText = GuidancePhaseName(GuideAutoTransfer, State.AutoTransferPhase);
		}
		else if (State.Mission && State.Mission->IsRunning())
		{
			const FCosmMissionScript& Script = *State.Mission;
			Nv.TaskKind = TEXT("MISSION SCRIPT");
			for (int32 I = 0; I < Script.Steps.Num() && I < 8; ++I)
			{
				const uint8 StepState = I < Script.Index ? 2 : (I == Script.Index ? 1 : 0);
				PushStep(*MissionActionName(Script.Steps[I].Action), StepState);
			}
			Nv.TaskDetail = FString::Printf(TEXT("phase %s  |  step %d/%d  |  %s"),
				*Script.Describe(), Script.Index + 1, FMath::Max(1, Script.Steps.Num()), *Script.Reason);
			Nv.PhaseText = Script.Describe();
		}
		else if (State.bNodeBurnActive || State.bNodeBurnWaiting || State.bNodeBurnAligning)
		{
			Nv.TaskKind = TEXT("MANEUVER BURN");
			PushStep(TEXT("ALIGN"), State.bNodeBurnAligning ? 1 : 2);
			PushStep(TEXT("WAIT"), State.bNodeBurnWaiting ? 1 : (State.bNodeBurnActive ? 2 : 0));
			PushStep(TEXT("BURN"), State.bNodeBurnActive ? 1 : 0);
			Nv.TaskDetail = FString::Printf(TEXT("dV %.0f m/s  |  progress %.0f m/s  |  throttle %.0f%%"),
				State.NodeBurnTargetDv, Out.Maneuver.BurnProgressMps, 100.0 * Vessel->GetThrottle());
			Nv.PhaseText = State.bNodeBurnActive ? TEXT("BURNING") : (State.bNodeBurnWaiting ? TEXT("WAITING") : TEXT("ALIGNING"));
		}
		else
		{
			Nv.TaskKind = State.bWarpToTargetActive ? TEXT("WARP TO TARGET") : Out.Vessel.ModeLabel;
			Nv.TaskDetail = TEXT("No active guidance program - manual flight.");
			Nv.PhaseText = Out.Vessel.ModeLabel;
		}
		if (State.Mission && !State.Mission->IsRunning() && !Nv.TaskKind.Contains(TEXT("MISSION")))
		{
			// Keep the last script outcome visible when nothing else is running.
		}

		// Navigation target / phase.
		{
			const FCosmBodyHandle NavTarget = Controller.GetNavigationTarget();
			FCosmBodyInfo TargetInfo;
			if (NavTarget.IsValid() && Orbit->GetBodyInfoAtTime(NavTarget, Now, TargetInfo))
			{
				const double Distance = (TargetInfo.UniPosM - Vessel->GetUniversePosMeters()).Size();
				Nv.NavTargetText = FString::Printf(TEXT("%s  (%.3g km)"), *TargetInfo.Name.ToString(), Distance / 1000.0);
			}
			else if (AVessel* VesselTarget = Controller.GetNavigationVesselTarget())
			{
				FVector TP, TV;
				if (VesselTarget->SampleFlightState(Frame, Now, TP, TV))
				{
					Nv.NavTargetText = FString::Printf(TEXT("%s  (%.2f km)"), *VesselTarget->GetName(), (TP - P).Size() / 1000.0);
				}
			}
			else
			{
				Nv.NavTargetText = TEXT("none");
			}
			FCosmTransferPlan Plan;
			if (Controller.GetActiveTransferPlan(Plan) && Plan.bValid)
			{
				Nv.bHasPhaseAngle = true;
				Nv.PhaseAngleDeg = Plan.PhaseAngleDeg;
				Nv.RequiredPhaseDeg = Plan.RequiredPhaseDeg;
			}
		}

		// Recent events (vessel-filtered).
		TArray<FCosmVizEvent> RecentTemp;
		for (const FCosmTelemetryEvent& Ev : Events)
		{
			if (Ev.VesselId != VesselId || Ev.EpochSec > Now + 0.5)
			{
				continue;
			}
			FCosmVizEvent Item;
			Item.EpochSec = Ev.EpochSec;
			Item.Kind = Ev.KindText;
			Item.Text = Ev.Detail;
			Item.bWarning = Ev.bWarning;
			RecentTemp.Add(Item);
		}
		const int32 RecentStart = FMath::Max(0, RecentTemp.Num() - 8);
		for (int32 I = RecentStart; I < RecentTemp.Num(); ++I)
		{
			Nv.Recent.Add(RecentTemp[I]);
		}

		// Upcoming events for the nav list.
		TArray<FCosmVizEvent> Upcoming = Out.Orbit.Schedule;
		auto AddUpcoming = [&Upcoming, Now](double Epoch, const TCHAR* Kind, const FString& Text)
		{
			if (Epoch > Now + 0.25 && FMath::IsFinite(Epoch))
			{
				FCosmVizEvent Ev;
				Ev.EpochSec = Epoch;
				Ev.Kind = Kind;
				Ev.Text = Text;
				Ev.bFuture = true;
				Upcoming.Add(Ev);
			}
		};
		if (State.Mission && State.Mission->IsRunning() && State.Mission->ResumeTimeSec > Now)
		{
			AddUpcoming(State.Mission->ResumeTimeSec, TEXT("SCRIPT"), TEXT("next mission step"));
		}
		if (State.Rendezvous && State.Rendezvous->IsRunning())
		{
			AddUpcoming(State.Rendezvous->ArrivalSec, TEXT("RENDEZVOUS"), TEXT("arrival"));
		}
		if (State.bNodeBurnWaiting && State.NodeBurnIgnitionTime > Now)
		{
			AddUpcoming(State.NodeBurnIgnitionTime, TEXT("IGNITION"), FString::Printf(TEXT("%.0f m/s"), State.NodeBurnTargetDv));
		}
		Upcoming.RemoveAll([](const FCosmVizEvent& Ev) { return !Ev.bFuture || Ev.EpochSec <= 0.0; });
		Upcoming.Sort([](const FCosmVizEvent& A, const FCosmVizEvent& B) { return A.EpochSec < B.EpochSec; });
		// Deduplicate close events of the same kind.
		for (int32 I = Upcoming.Num() - 1; I > 0; --I)
		{
			if (Upcoming[I].Kind == Upcoming[I - 1].Kind && FMath::Abs(Upcoming[I].EpochSec - Upcoming[I - 1].EpochSec) < 1.0)
			{
				Upcoming.RemoveAt(I);
			}
		}
		if (Upcoming.Num() > 6)
		{
			Upcoming.SetNum(6);
		}
		Nv.Upcoming = Upcoming;
		if (!Nv.Upcoming.IsEmpty())
		{
			Nv.NextEventSec = Nv.Upcoming[0].EpochSec;
			Nv.NextEventText = FString::Printf(TEXT("%s  %s  (%s)"), *Nv.Upcoming[0].Kind,
				*Nv.Upcoming[0].Text, *VizCountdown(Nv.Upcoming[0].EpochSec - Now));
		}

		// Timeline strip.
		Nv.Timeline = Nv.Recent;
		for (FCosmVizEvent& Ev : Nv.Upcoming)
		{
			Ev.bFuture = true;
			Nv.Timeline.Add(Ev);
		}
		Nv.TimelineStartSec = Now - 60.0;
		Nv.TimelineEndSec = Now + 60.0;
		if (!Nv.Timeline.IsEmpty())
		{
			Nv.Timeline.Sort([](const FCosmVizEvent& A, const FCosmVizEvent& B) { return A.EpochSec < B.EpochSec; });
			Nv.TimelineStartSec = FMath::Min(Now - 10.0, Nv.Timeline[0].EpochSec);
			Nv.TimelineEndSec = FMath::Max(Now + 10.0, Nv.Timeline.Last().EpochSec);
		}
		if (Nv.TimelineEndSec - Nv.TimelineStartSec < 1.0)
		{
			Nv.TimelineEndSec = Nv.TimelineStartSec + 1.0;
		}

		// Decision explanation (Phase 6): what/why/constraints/next/abort conditions.
		{
			auto Explain = [&Nv](const FString& Line)
			{
				if (Nv.Explanation.Num() < 6) { Nv.Explanation.Add(Line); }
			};
			if (Out.bHasExecution && !Out.Execution.TaskId.IsEmpty())
			{
				const FCosmExecutionReport& R = Out.Execution;
				FString Line = FString::Printf(TEXT("EXECUTION: %s  plan v%u  %s  step %d"),
					*R.TaskId, R.PlanVersion, CosmFlightContracts::TaskStateName(R.ExecutionState), R.CurrentStep);
				if (!R.Deviations.IsEmpty())
				{
					const FCosmExecutionDeviation& D = R.Deviations[0];
					Line += FString::Printf(TEXT("  |  %s planned %.1f actual %.1f %s"), *D.Id, D.Planned, D.Actual, *D.Unit);
				}
				Explain(Line);
			}
			if (State.bAutoTransferActive)
			{
				const FCosmTransferCandidate* Selected = Controller.GetSelectedTransferCandidate();
				Explain(FString::Printf(TEXT("WHY: auto transfer to %s (%s) via %s."), *Nv.RouteText,
					Selected ? *Selected->CaptureModeLabel : TEXT("ellipse capture + circularize"),
					State.bAutoUseSelectedCandidate ? TEXT("selected planner candidate") : TEXT("automatic route scan")));
				Explain(FString::Printf(TEXT("PLAN: plan v%u  flight state v%llu  leg %d/%d  capture mode %d."),
					Out.bHasExecution ? Out.Execution.PlanVersion : 1u,
					static_cast<unsigned long long>(State.StateVersion), State.ActiveRouteStep + 1,
					FMath::Max(1, State.ActiveRoute.Num()), static_cast<int32>(State.AutoSelectedCaptureMode)));
				Explain(FString::Printf(TEXT("CONSTRAINTS: %s."),
					Out.bHasExecution && !Out.Execution.ConstraintStatus.IsEmpty() ? *Out.Execution.ConstraintStatus : TEXT("within route budget")));
				Explain(FString::Printf(TEXT("NEXT: %s; %s."), *Nv.PhaseText,
					Nv.NextEventSec > 0.0 ? *Nv.NextEventText : TEXT("waiting for the next leg")));
				Explain(TEXT("ABORT IF: ABORT AUTO is pressed, the target window is missed after MCC retries, propellant is depleted, or the plan is stale before start."));
			}
			else if (State.bNodeBurnActive || State.bNodeBurnWaiting || State.bNodeBurnAligning)
			{
				Explain(FString::Printf(TEXT("WHY: finite maneuver burn %s: %.0f m/s target, flight state v%llu."),
					State.bNodeBurnActive ? TEXT("burning") : (State.bNodeBurnWaiting ? TEXT("waiting for ignition") : TEXT("aligning")),
					State.NodeBurnTargetDv, static_cast<unsigned long long>(State.StateVersion)));
				Explain(FString::Printf(TEXT("CONSTRAINTS: auto throttle feathering; progress %.1f / %.0f m/s."),
					Out.Maneuver.BurnProgressMps, State.NodeBurnTargetDv));
				Explain(FString::Printf(TEXT("NEXT: %s."), State.bNodeBurnWaiting
					? *FString::Printf(TEXT("ignition %s"), *VizCountdown(State.NodeBurnIgnitionTime - Now))
					: (State.bNodeBurnActive ? TEXT("cut off at the target delta-v") : TEXT("align with the node direction"))));
				Explain(TEXT("ABORT IF: STOP BURN/cancel, attitude authority or command link is lost, propellant runs out, or the source state version changes (replan)."));
			}
			else if (State.Ascent)
			{
				const FCosmAscentTask& Task = *State.Ascent;
				Explain(FString::Printf(TEXT("WHY: ASCENT guidance %s: target %.0f km, flight state v%llu."),
					Task.IsRunning() ? TEXT("running") : *Task.Reason, Task.TargetAltitudeM / 1000.0,
					static_cast<unsigned long long>(State.StateVersion)));
				Explain(FString::Printf(TEXT("CONSTRAINTS: MaxQ 42 kPa / MaxG 4 g; peaks %.1f kPa and %.2f g; losses ideal %.0f, gravity %.0f, drag %.0f, steering %.0f m/s."),
					Task.MaxDynamicPressurePa / 1000.0, Task.MaxAccelerationG, Task.IdealDeltaVMps,
					Task.GravityLossMps, Task.DragLossMps, Task.SteeringLossMps));
				Explain(FString::Printf(TEXT("NEXT: %s mode; %s."), *Nv.PhaseText,
					Nv.NextEventSec > 0.0 ? *Nv.NextEventText : TEXT("continue the ascent profile")));
				Explain(TEXT("ABORT IF: the pilot takes over, hull/power fails, the reference body changes, ascent stalls, or the upper stage runs out of fuel."));
			}
			else if (State.Mission && State.Mission->IsRunning())
			{
				const FCosmMissionScript& Script = *State.Mission;
				Explain(FString::Printf(TEXT("WHY: mission script running: %s (step %d/%d)."), *Script.Describe(),
					Script.Index + 1, FMath::Max(1, Script.Steps.Num())));
				Explain(FString::Printf(TEXT("NEXT: %s; resume %s."), *Script.Reason,
					*VizCountdown(FMath::Max(0.0, Script.ResumeTimeSec - Now))));
				Explain(TEXT("ABORT IF: the pilot takes over or cancels the script, command link/power is lost, or a step fails."));
			}
			else if (!State.OwnsFlightControls())
			{
				Explain(TEXT("WHY: no active plan - manual flight."));
				Explain(TEXT("NEXT: select a target body (M) and open PLANNER [F3] to generate candidates, then START TRANSFER or [7]."));
				Explain(TEXT("CONSTRAINTS: changing the flight state version makes a plan stale; replan before starting."));
			}
		}
	}

	// ---------------------------------------------------------------- rendezvous
	{
		FCosmVizRendezvous& Rv = Out.Rendezvous;
		AVessel* Target = Controller.GetNavigationVesselTarget();
		if (IsValid(Target) && Target != Vessel)
		{
			FVector TP, TV;
			if (Target->GetVelocityReferenceBody() == Frame && Target->SampleFlightState(Frame, Now, TP, TV))
			{
				Rv.bHasTarget = true;
				Rv.TargetName = Target->GetName();
				Rv.TargetVessel = Target;
				Rv.TargetRelM = TP;
				const FVector RelPos = TP - P;
				const FVector RelVel = TV - V;
				Rv.RangeM = RelPos.Size();
				Rv.RelSpeedMps = RelVel.Size();
				Rv.ClosingRateMps = Rv.RangeM > 1.0 ? -(RelVel | (RelPos / Rv.RangeM)) : 0.0;

				auto TargetBasis = [](const FVector& TPos, const FVector& TVel, FVector& Vbar, FVector& Rbar, FVector& Nbar)
				{
					Rbar = TPos.GetSafeNormal();
					Vbar = TVel - (TVel | Rbar) * Rbar;
					if (!Vbar.Normalize())
					{
						Vbar = FVector::CrossProduct(Rbar, FVector::UpVector);
						if (!Vbar.Normalize()) { Vbar = FVector::CrossProduct(Rbar, FVector::ForwardVector).GetSafeNormal(); }
					}
					Nbar = FVector::CrossProduct(Rbar, Vbar).GetSafeNormal();
				};
				FVector Vbar, Rbar, Nbar;
				TargetBasis(TP, TV, Vbar, Rbar, Nbar);
				Rv.RelPosLvlhM = FVector(RelPos | Vbar, RelPos | Rbar, RelPos | Nbar);
				Rv.RelVelLvlhMps = FVector(RelVel | Vbar, RelVel | Rbar, RelVel | Nbar);
				const FVector H = FVector::CrossProduct(P, V).GetSafeNormal();
				if (!H.IsNearlyZero() && P.SizeSquared() > 1.0 && TP.SizeSquared() > 1.0)
				{
					Rv.PhaseDeg = FMath::RadiansToDegrees(FMath::Atan2(FVector::CrossProduct(P.GetSafeNormal(), TP.GetSafeNormal()) | H,
						P.GetSafeNormal() | TP.GetSafeNormal()));
				}

				// Relative motion trace: past (ring) + now + future.
				const FVesselState* RingState = VesselStates.Find(VesselId);
				if (RingState && !RingState->Ring.IsEmpty())
				{
					const int32 Count = RingState->Ring.Num();
					const int32 Start = FMath::Max(0, Count - 50);
					for (int32 Index = Start; Index < Count - 1; ++Index)
					{
						const FCosmTelemetrySample& S = RingState->Ring.At(Index);
						if (S.Body.Handle != Frame.Handle) { continue; }
						FVector TPt, TVt;
						if (!Target->SampleFlightState(Frame, S.EpochSec, TPt, TVt)) { continue; }
						FVector Bv, Br, Bn;
						TargetBasis(TPt, TVt, Bv, Br, Bn);
						const FVector Rel = TPt - S.PositionRelM;
						Rv.RelTrack.Add(FVector2D(Rel | Bv, Rel | Br));
					}
				}
				Rv.NowIndex = Rv.RelTrack.Num();
				Rv.RelTrack.Add(FVector2D(Rv.RelPosLvlhM.X, Rv.RelPosLvlhM.Y));

				FOrbitalElements VesselElem;
				FCosmBodyHandle VesselParent;
				const bool bVesselBound = Vessel->GetOrbitElements(VesselElem, VesselParent)
					&& VesselParent.Handle == Frame.Handle && VesselElem.SemiMajorAxisM > 0.0 && VesselElem.Eccentricity < 1.0;
				const double AheadSpan = bVesselBound
					? FMath::Clamp(2.0 * UE_DOUBLE_PI * FMath::Sqrt(FMath::Pow(VesselElem.SemiMajorAxisM, 3.0) / FMath::Max(GM, 1.0)), 120.0, 7200.0)
					: 600.0;
				for (int32 I = 1; I <= 48 && bVesselBound; ++I)
				{
					const double T = AheadSpan * I / 48.0;
					CosmKepler::FOrbitalState VState;
					FVector TPt, TVt;
					if (!CosmKepler::SolveState(VesselElem, GM, Now + T, VState)
						|| !Target->SampleFlightState(Frame, Now + T, TPt, TVt))
					{
						continue;
					}
					FVector Bv, Br, Bn;
					TargetBasis(TPt, TVt, Bv, Br, Bn);
					const FVector Rel = TPt - VState.PosM;
					Rv.RelTrack.Add(FVector2D(Rel | Bv, Rel | Br));
				}

				// TCA / minimum range within one orbit.
				if (bVesselBound)
				{
					double BestT = 1.0e18;
					double BestD = 1.0e30;
					const int32 Samples = 120;
					for (int32 I = 0; I <= Samples; ++I)
					{
						const double T = AheadSpan * I / Samples;
						CosmKepler::FOrbitalState VState;
						FVector TPt, TVt;
						if (!CosmKepler::SolveState(VesselElem, GM, Now + T, VState)
							|| !Target->SampleFlightState(Frame, Now + T, TPt, TVt))
						{
							continue;
						}
						const double D = (TPt - VState.PosM).Size();
						if (D < BestD)
						{
							BestD = D;
							BestT = T;
						}
					}
					if (BestD < 1.0e29)
					{
						double Lo = FMath::Max(0.0, BestT - AheadSpan / Samples);
						double Hi = FMath::Min(AheadSpan, BestT + AheadSpan / Samples);
						auto DistAt = [&](double T, FVector* OutV, FVector* OutT) -> double
						{
							CosmKepler::FOrbitalState VState;
							FVector TPt, TVt;
							if (!CosmKepler::SolveState(VesselElem, GM, Now + T, VState)
								|| !Target->SampleFlightState(Frame, Now + T, TPt, TVt))
							{
								return 1.0e30;
							}
							if (OutV) { *OutV = VState.PosM; }
							if (OutT) { *OutT = TPt; }
							return (TPt - VState.PosM).Size();
						};
						for (int32 Iter = 0; Iter < 28; ++Iter)
						{
							const double M1 = Lo + (Hi - Lo) / 3.0;
							const double M2 = Hi - (Hi - Lo) / 3.0;
							if (DistAt(M1, nullptr, nullptr) <= DistAt(M2, nullptr, nullptr)) { Hi = M2; }
							else { Lo = M1; }
						}
						FVector VAt, TAt;
						Rv.bHasTca = true;
						Rv.TcaSec = 0.5 * (Lo + Hi);
						Rv.TcaMinRangeM = DistAt(Rv.TcaSec, &VAt, &TAt);
						Rv.TcaVesselRelM = VAt;
						Rv.TcaTargetRelM = TAt;
					}
				}

				// Docking ports and alignment metrics.
				FCosmDockingPort ShipPort, TargetPort;
				const bool bGuided = State.Rendezvous && State.Rendezvous->IsRunning()
					&& State.Rendezvous->bDock && State.Rendezvous->Target.Get() == Target;
				Rv.bDocking = CosmDocking::SelectFreePair(*Vessel, *Target, TP - P, ShipPort, TargetPort,
					bGuided ? State.Rendezvous->Port : INDEX_NONE, bGuided ? State.Rendezvous->TargetPort : INDEX_NONE);
				if (Rv.bDocking)
				{
					Rv.bHasPortPair = true;
					const int32 ShipPortIndex = ShipPort.PartIndex;
					const int32 TargetPortIndex = TargetPort.PartIndex;
					const FQuat ShipQ = Vessel->GetPhysicsAttitude();
					const FQuat TargetQ = Target->GetPhysicsAttitude();
					Rv.ShipPortText = FString::Printf(TEXT("#%d %s"), ShipPortIndex, *ShipPort.Size.ToString());
					Rv.TargetPortText = FString::Printf(TEXT("#%d %s"), TargetPortIndex, *TargetPort.Size.ToString());
					const FVector ShipPortOffset = ShipQ.RotateVector(ShipPort.PositionLocalM);
					const FVector TargetPortOffset = TargetQ.RotateVector(TargetPort.PositionLocalM);
					const FVector ShipPortPos = P + ShipPortOffset;
					const FVector TargetPortPos = TP + TargetPortOffset;
					const FVector TargetNormal = TargetQ.RotateVector(TargetPort.NormalLocal).GetSafeNormal();
					const FVector ShipNormal = ShipQ.RotateVector(ShipPort.NormalLocal).GetSafeNormal();
					const FVector FromTarget = ShipPortPos - TargetPortPos;
					Rv.AxialGapM = FromTarget | TargetNormal;
					const FVector Lateral = FromTarget - TargetNormal * Rv.AxialGapM;
					Rv.LateralOffsetM = Lateral.Size();
					FVector TargetRefX = TargetQ.RotateVector(FVector::ForwardVector);
					TargetRefX = (TargetRefX - TargetNormal * (TargetRefX | TargetNormal)).GetSafeNormal();
					if (TargetRefX.IsNearlyZero()) { TargetRefX = FVector::VectorPlaneProject(FVector::RightVector, TargetNormal).GetSafeNormal(); }
					const FVector TargetRefY = FVector::CrossProduct(TargetNormal, TargetRefX).GetSafeNormal();
					Rv.LateralXM = Lateral | TargetRefX;
					Rv.LateralYM = Lateral | TargetRefY;
					Rv.AngleErrorDeg = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(ShipNormal | -TargetNormal, -1.0, 1.0)));
					{
						FVector ShipRefX = ShipQ.RotateVector(FVector::ForwardVector);
						ShipRefX = (ShipRefX - TargetNormal * (ShipRefX | TargetNormal)).GetSafeNormal();
						if (!ShipRefX.IsNearlyZero() && !TargetRefX.IsNearlyZero())
						{
							Rv.RollErrorDeg = FMath::RadiansToDegrees(FMath::Atan2(
								FVector::CrossProduct(TargetRefX, ShipRefX) | TargetNormal, TargetRefX | ShipRefX));
						}
					}
					{
						// Port closing velocity relative to the shared body frame.
						const FVector ShipAng = ShipQ.RotateVector(Vessel->GetAngularVelocityLocalRad());
						const FVector TargetAng = TargetQ.RotateVector(Target->GetAngularVelocityLocalRad());
						const FVector ShipPortVel = V + FVector::CrossProduct(ShipAng, ShipPortOffset);
						const FVector TargetPortVel = TV + FVector::CrossProduct(TargetAng, TargetPortOffset);
						Rv.ClosingSpeedMps = (TargetPortVel - ShipPortVel).Size();
					}
					Rv.bSizeMatch = ShipPort.Size == TargetPort.Size;
					Rv.bRangeOk = FVector::Dist(ShipPortPos, TargetPortPos) <= 0.4;
					Rv.bAlignOk = (ShipNormal | TargetNormal) <= -0.996;
					Rv.bClosingOk = Rv.ClosingSpeedMps <= 0.4;
					Rv.bTargetPassive = !Target->IsPlayerControlled()
						&& !(Control ? Control->ReadState(Target).OwnsFlightControls() : false);
					Rv.bPortFree = !Vessel->IsPortOccupied(ShipPortIndex) && !Target->IsPortOccupied(TargetPortIndex);
					Rv.CheckSizeText = FString::Printf(TEXT("%s / %s"), *ShipPort.Size.ToString(), *TargetPort.Size.ToString());
					Rv.CheckRangeText = FString::Printf(TEXT("%.2f m  (<= 0.40 m)"), FVector::Dist(ShipPortPos, TargetPortPos));
					Rv.CheckAlignText = FString::Printf(TEXT("%.1f deg  (~5 deg)"), Rv.AngleErrorDeg);
					Rv.CheckClosingText = FString::Printf(TEXT("%.2f m/s  (<= 0.40 m/s)"), Rv.ClosingSpeedMps);
					Rv.Checks.Emplace(TEXT("PORT SIZES MATCH"), Rv.bSizeMatch);
					Rv.Checks.Emplace(TEXT("RANGE <= 0.40 m"), Rv.bRangeOk);
					Rv.Checks.Emplace(TEXT("ALIGN ~5 deg"), Rv.bAlignOk);
					Rv.Checks.Emplace(TEXT("CLOSING <= 0.40 m/s"), Rv.bClosingOk);
					Rv.Checks.Emplace(TEXT("TARGET PASSIVE"), Rv.bTargetPassive);
					Rv.Checks.Emplace(TEXT("PORT FREE"), Rv.bPortFree);
				}
				Rv.bHasRcs = Vessel->HasRcs();
				Rv.RcsRemainingSec = Vessel->GetRcsRemainingSec();
				Rv.RcsAuthority = Vessel->GetRcsAuthority(Rv.RangeM > 1.0 ? (RelPos / Rv.RangeM) : FVector::UpVector);
			}
		}
		else
		{
			for (TActorIterator<AVessel> It(World); It; ++It)
			{
				AVessel* Other = *It;
				if (!IsValid(Other) || Other == Vessel || Other->IsDocked() || Other->GetVelocityReferenceBody() != Frame)
				{
					continue;
				}
				FVector OP, OV;
				if (!Other->SampleFlightState(Frame, Now, OP, OV)) { continue; }
				FCosmVizRendezvous::FTargetOption Option;
				Option.Name = Other->GetName();
				Option.DistanceM = (OP - P).Size();
				Option.State = Other->IsLandedSleeping() ? TEXT("LANDED") : (Other->IsOnRails() ? TEXT("RAILS") : TEXT("MANUAL"));
				Option.Vessel = Other;
				Rv.Options.Add(Option);
			}
			Rv.Options.Sort([](const FCosmVizRendezvous::FTargetOption& A, const FCosmVizRendezvous::FTargetOption& B)
			{
				return A.DistanceM < B.DistanceM;
			});
			if (Rv.Options.Num() > 4)
			{
				Rv.Options.SetNum(4);
			}
		}
	}

	// ---------------------------------------------------------------- autopilot
	{
		FCosmVizAutopilot& Ap = Out.Autopilot;
		Ap.bGuidanceTask = State.HasGuidanceTask();
		Ap.bScript = State.Mission && State.Mission->IsRunning();
		Ap.bNodeBurn = State.bNodeBurnActive || State.bNodeBurnWaiting;
		Ap.bAutoTransfer = State.bAutoTransferActive;
		Ap.bWarpToTarget = State.bWarpToTargetActive;
		Ap.bMoonMission = State.bMissionMoonEnroute;
		Ap.bReturnMission = State.bMissionReturnEnroute;
		Ap.bOwnsControls = State.OwnsFlightControls();
		Ap.bCanCommand = CosmCommandAuthority::CanCommand(*Vessel);
		Ap.CommandReason = Ap.bCanCommand ? FString() : FString(TEXT("NO COMMAND LINK"));
		Ap.MaxQLimitPa = 42000.0;
		Ap.MaxGLimit = 4.0;
		Ap.DynamicPressurePa = Vessel->IsOnRails() ? 0.0 : Vessel->LastAero.DynamicPressurePa;
		Ap.AccelMps2 = Out.Vessel.AccelMps2;
		Ap.ActualThrottle = Vessel->GetThrottle();
		Ap.WarpText = Out.Vessel.WarpText;
		Ap.SignalText = Out.Vessel.SignalText;
		Ap.bNodeBurnActive = State.bNodeBurnActive;
		Ap.NodeBurnProgress01 = State.NodeBurnTargetDv > 0.0
			? FMath::Clamp(Out.Maneuver.BurnProgressMps / State.NodeBurnTargetDv, 0.0, 1.2) : 0.0;

		const FCosmVesselAutomationCommand& Cmd = Vessel->GetAutomationCommand();
		Ap.CommandThrottle = Cmd.ThrottleTarget.IsSet() ? *Cmd.ThrottleTarget : -1.0;
		if (!Cmd.GuidanceDirection.IsNearlyZero())
		{
			const FVector Nose = Vessel->GetPhysicsUpVector().GetSafeNormal();
			Ap.bHasAttitude = true;
			Ap.AttitudeErrorDeg = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(
				Nose | Cmd.GuidanceDirection.GetSafeNormal(), -1.0, 1.0)));
		}

		// Program name and detail follow the active guidance task.
		if (State.Ascent && State.Ascent->IsRunning())
		{
			const FCosmAscentTask& Task = *State.Ascent;
			Ap.ProgramName = TEXT("ASCENT AUTOPILOT");
			Ap.PhaseText = GuidancePhaseName(GuideAscent, static_cast<uint8>(Task.Mode));
			Ap.ProgramDetail = FString::Printf(TEXT("target %.0f km  |  maxQ %.1f kPa  |  maxG %.2f"),
				Task.TargetAltitudeM / 1000.0, Task.MaxDynamicPressurePa / 1000.0, Task.MaxAccelerationG);
			Ap.ObservedMaxQPa = Task.MaxDynamicPressurePa;
			Ap.ObservedMaxG = Task.MaxAccelerationG;
			Ap.ElapsedSec = FMath::Max(0.0, Now - Task.StartTimeSec);
		}
		else if (State.Landing && State.Landing->IsRunning())
		{
			Ap.ProgramName = TEXT("LANDING AUTOPILOT");
			Ap.PhaseText = GuidancePhaseName(GuideLanding, static_cast<uint8>(State.Landing->Phase));
			Ap.ProgramDetail = FString::Printf(TEXT("site %.1f km  |  miss %.1f m"),
				State.Landing->SiteRadiusM / 1000.0, State.Landing->MissDistanceM);
			Ap.ElapsedSec = 0.0;
		}
		else if (State.Rendezvous && State.Rendezvous->IsRunning())
		{
			const FCosmRendezvousTask& Task = *State.Rendezvous;
			Ap.ProgramName = Task.bDock ? TEXT("DOCKING AUTOPILOT") : TEXT("RENDEZVOUS AUTOPILOT");
			Ap.PhaseText = GuidancePhaseName(GuideRendezvous, static_cast<uint8>(Task.Phase));
			Ap.ProgramDetail = FString::Printf(TEXT("target %s  |  %s"),
				Task.Target.IsValid() ? *Task.Target->GetName() : TEXT("?"), *Task.Status);
			Ap.ElapsedSec = 0.0;
		}
		else if (State.bAutoTransferActive)
		{
			Ap.ProgramName = TEXT("AUTO TRANSFER");
			Ap.PhaseText = GuidancePhaseName(GuideAutoTransfer, State.AutoTransferPhase);
			Ap.ProgramDetail = FString::Printf(TEXT("leg %d/%d  |  %s"),
				State.ActiveRouteStep + 1, FMath::Max(1, State.ActiveRoute.Num()), *Controller.GetRouteSummary());
			Ap.ElapsedSec = FMath::Max(0.0, Now - State.AutoTransferPhaseStartSec);
		}
		else if (State.Mission && State.Mission->IsRunning())
		{
			const FCosmMissionScript& Script = *State.Mission;
			Ap.ProgramName = TEXT("MISSION SCRIPT");
			Ap.PhaseText = Script.Describe();
			Ap.ProgramDetail = FString::Printf(TEXT("step %d/%d  |  %s"),
				Script.Index + 1, FMath::Max(1, Script.Steps.Num()), *Script.Reason);
			Ap.ElapsedSec = 0.0;
		}
		else if (State.bNodeBurnActive || State.bNodeBurnWaiting || State.bNodeBurnAligning)
		{
			Ap.ProgramName = TEXT("MANEUVER BURN");
			Ap.PhaseText = State.bNodeBurnActive ? TEXT("BURNING") : (State.bNodeBurnWaiting ? TEXT("WAITING") : TEXT("ALIGNING"));
			Ap.ProgramDetail = FString::Printf(TEXT("dV %.0f m/s  |  progress %.0f m/s  |  auto=%d"),
				State.NodeBurnTargetDv, Out.Maneuver.BurnProgressMps, State.bNodeBurnAuto ? 1 : 0);
			Ap.ElapsedSec = 0.0;
		}
		else
		{
			Ap.ProgramName = State.bWarpToTargetActive ? TEXT("WARP TO NODE") : TEXT("MANUAL CONTROL");
			Ap.PhaseText = Out.Vessel.ModeLabel;
			Ap.ProgramDetail = TEXT("No active guidance program.");
			Ap.ElapsedSec = 0.0;
		}

		// Next event for the autopilot card.
		if (State.bNodeBurnWaiting && State.NodeBurnIgnitionTime > Now)
		{
			Ap.NextEventSec = State.NodeBurnIgnitionTime;
		}
		else if (State.bNodeBurnActive && Ap.NodeBurnProgress01 > 0.0)
		{
			Ap.NextEventSec = Now + FMath::Max(0.0, Out.Maneuver.BurnRemainingSec);
		}
		else if (State.Rendezvous && State.Rendezvous->IsRunning() && State.Rendezvous->ArrivalSec > Now)
		{
			Ap.NextEventSec = State.Rendezvous->ArrivalSec;
		}
		else if (State.bAutoTransferActive && !Out.Orbit.Schedule.IsEmpty())
		{
			Ap.NextEventSec = Out.Orbit.Schedule[0].EpochSec;
		}
		else if (State.Mission && State.Mission->IsRunning() && State.Mission->ResumeTimeSec > Now)
		{
			Ap.NextEventSec = State.Mission->ResumeTimeSec;
		}
		if (Ap.NextEventSec > Now)
		{
			Ap.NextEventText = VizCountdown(Ap.NextEventSec - Now);
		}

		// Actuator authority.
		const FCosmActuatorAuthority Auth = Vessel->GetActuatorAuthority();
		Ap.GimbalTorqueNm = Auth.GimbalTorqueNm.GetAbsMax();
		Ap.RcsTorqueNm = Auth.RcsTorqueNm.GetAbsMax();
		Ap.WheelTorqueNm = Auth.WheelTorqueNm.GetAbsMax();
		Ap.MaxTorqueNm = Auth.MaxTorqueNm.GetAbsMax();
		Ap.WheelSaturation = Auth.WheelSaturation01.GetAbsMax();

		// Interlocks.
		Ap.Checks.Emplace(TEXT("COMMAND LINK"), Ap.bCanCommand);
		Ap.Checks.Emplace(TEXT("POWER"), Vessel->HasElectricalPower());
		Ap.Checks.Emplace(TEXT("FUEL"), Vessel->GetTotalActiveFuelKg() > 1.0);
		Ap.Checks.Emplace(TEXT("HULL INTACT"), Vessel->CanOperateAfterDamage() && !Vessel->bStructuralFailure);
		Ap.Checks.Emplace(TEXT("THERMAL"), Vessel->HeatTempK < Vessel->GetHullMaxTemperatureK());

		// Recent autopilot events.
		for (const FCosmTelemetryEvent& Ev : Events)
		{
			if (Ev.VesselId != VesselId || Ev.EpochSec > Now + 0.5)
			{
				continue;
			}
			FCosmVizEvent Item;
			Item.EpochSec = Ev.EpochSec;
			Item.Kind = Ev.KindText;
			Item.Text = Ev.Detail;
			Item.bWarning = Ev.bWarning;
			Ap.Recent.Add(Item);
		}
		const int32 RecentStart = FMath::Max(0, Ap.Recent.Num() - 10);
		if (RecentStart > 0)
		{
			Ap.Recent.RemoveAt(0, RecentStart);
		}
	}

	// ---------------------------------------------------------------- ascent performance
	{
		FCosmVizAscent& As = Out.Ascent;
		if (State.Ascent)
		{
			const FCosmAscentTask& Task = *State.Ascent;
			As.bHasData = true;
			As.bRunning = Task.IsRunning();
			As.bCompleted = Task.Phase == ECosmAscentPhase::Orbit;
			As.bFailed = Task.Phase == ECosmAscentPhase::Failed || Task.Phase == ECosmAscentPhase::Cancelled;
			static const TCHAR* AscentModeNames[] = { TEXT("VERTICAL"), TEXT("GRAVITY TURN"), TEXT("COAST"), TEXT("CIRCULARIZE") };
			As.ModeLabel = AscentModeNames[FMath::Clamp(static_cast<int32>(Task.Mode), 0, 3)];
			switch (Task.Phase)
			{
			case ECosmAscentPhase::Climb: As.PhaseLabel = TEXT("CLIMB"); break;
			case ECosmAscentPhase::Insertion: As.PhaseLabel = TEXT("INSERTION"); break;
			case ECosmAscentPhase::Orbit: As.PhaseLabel = TEXT("ORBIT"); break;
			case ECosmAscentPhase::Failed: As.PhaseLabel = TEXT("FAILED"); break;
			case ECosmAscentPhase::Cancelled: As.PhaseLabel = TEXT("CANCELLED"); break;
			default: As.PhaseLabel = TEXT("?"); break;
			}
			As.Reason = Task.Reason;
			As.TargetAltitudeM = Task.TargetAltitudeM;
			As.StartTimeSec = Task.StartTimeSec;
			As.ElapsedSec = FMath::Max(0.0, Now - Task.StartTimeSec);
			As.MaxQLimitPa = 42000.0;
			As.MaxGLimit = 4.0;
			As.IdealDeltaVMps = Task.IdealDeltaVMps;
			As.GravityLossMps = Task.GravityLossMps;
			As.DragLossMps = Task.DragLossMps;
			As.SteeringLossMps = Task.SteeringLossMps;
			As.MaxDynamicPressurePa = Task.MaxDynamicPressurePa;
			As.MaxDynamicPressureTimeSec = Task.MaxDynamicPressureTimeSec;
			As.MaxAccelerationG = Task.MaxAccelerationG;
			As.MaxAccelerationTimeSec = Task.MaxAccelerationTimeSec;
			As.MaxAngleOfAttackDeg = Task.MaxAngleOfAttackDeg;
			As.MaxAngleOfAttackTimeSec = Task.MaxAngleOfAttackTimeSec;
			As.MaxQAlphaPaDeg = Task.MaxQAlphaPaDeg;
			As.MaxQAlphaTimeSec = Task.MaxQAlphaTimeSec;
			As.bMaxQExceeded = Task.MaxDynamicPressurePa > As.MaxQLimitPa;
			As.bMaxGExceeded = Task.MaxAccelerationG > As.MaxGLimit + 1.0e-6;
			As.bHasFinalOrbit = Task.bHasFinalOrbit;
			As.FinalPeriapsisAltM = Task.FinalPeriapsisAltM;
			As.FinalApoapsisAltM = Task.FinalApoapsisAltM;
			As.FinalEccentricity = Task.FinalEccentricity;
			As.OrbitAltitudeErrorM = Task.OrbitAltitudeErrorM;
			As.AltitudeProfile = Task.AltitudeProfile;
			As.SpeedProfile = Task.SpeedProfile;
			for (const FCosmAscentModeChange& Ev : Task.ModeEvents)
			{
				FCosmVizEvent Item;
				Item.EpochSec = Ev.EpochSec;
				Item.Kind = TEXT("MODE");
				Item.Text = Ev.Reason;
				As.ModeEvents.Add(Item);
			}
			// Current solution: ballistic projection of the current osculating orbit.
			// It is labelled as a projection in the UI; a full powered re-plan is not
			// available in the current 1-D guidance implementation.
			if (Task.IsRunning() && bElements)
			{
				const double Horizon = FMath::Clamp(Out.Orbit.PeriodSec > 0.0 ? Out.Orbit.PeriodSec : 600.0, 60.0, 1800.0);
				for (int32 I = 0; I <= 24; ++I)
				{
					const double Dt = Horizon * I / 24.0;
					CosmKepler::FOrbitalState St;
					if (CosmKepler::SolveState(Elements, GM, Now + Dt, St))
					{
						As.CurrentProjectionAlt.Add(FVector2D(As.ElapsedSec + Dt, St.PosM.Size() - Body.SurfaceRadiusM));
					}
				}
			}
		}
	}

	Out.bValid = true;
	Out.Validity = ECosmDataValidity::Valid;
	Out.DataAgeSec = 0.0;
	if (const FVesselState* RingState = VesselStates.Find(VesselId))
	{
		if (!RingState->Ring.IsEmpty())
		{
			Out.DataAgeSec = FMath::Max(0.0, Now - RingState->Ring.Latest().EpochSec);
		}
	}
	LastSnapshotMs = (FPlatformTime::Seconds() - WallStart) * 1000.0;
	CosmPerf::SetGauge(TEXT("cosm.ui.viz_snapshot_ms"), LastSnapshotMs);
	return Out;
}
