#pragma once

#include "CoreMinimal.h"
#include "CosmFlightContracts.h"
#include "CosmManeuverNode.h"

class AVessel;

/** Six independent information-visualization windows. */
enum class ECosmVizPanel : uint8
{
	Vessel = 0,
	Orbit,
	Maneuver,
	Nav,
	Rendezvous,
	Autopilot,
	Ascent,
	Count
};

inline const TCHAR* CosmVizPanelName(ECosmVizPanel Panel)
{
	switch (Panel)
	{
	case ECosmVizPanel::Vessel: return TEXT("VESSEL STATUS");
	case ECosmVizPanel::Orbit: return TEXT("ORBIT & TRAJECTORY");
	case ECosmVizPanel::Maneuver: return TEXT("MANEUVER PLANNER");
	case ECosmVizPanel::Nav: return TEXT("FLIGHT & NAVIGATION");
	case ECosmVizPanel::Rendezvous: return TEXT("RENDEZVOUS & DOCKING");
	case ECosmVizPanel::Autopilot: return TEXT("AUTOPILOT");
	case ECosmVizPanel::Ascent: return TEXT("ASCENT PERFORMANCE");
	default: return TEXT("VISUALIZATION");
	}
}

inline const TCHAR* CosmVizPanelShortName(ECosmVizPanel Panel)
{
	switch (Panel)
	{
	case ECosmVizPanel::Vessel: return TEXT("VESSEL");
	case ECosmVizPanel::Orbit: return TEXT("ORBIT");
	case ECosmVizPanel::Maneuver: return TEXT("MANEUVER");
	case ECosmVizPanel::Nav: return TEXT("NAV");
	case ECosmVizPanel::Rendezvous: return TEXT("RENDEZVOUS");
	case ECosmVizPanel::Autopilot: return TEXT("AUTOPILOT");
	case ECosmVizPanel::Ascent: return TEXT("ASCENT");
	default: return TEXT("VIZ");
	}
}

/** Display unit preference. Internal data always stays in SI units (m, m/s, kg). */
enum class ECosmDisplayUnitSystem : uint8
{
	/** Kilometres for lengths, m/s for speeds (default UI convention). */
	MetricKm = 0,
	/** Raw SI base units: metres for lengths, m/s for speeds. */
	SiBase = 1
};

namespace CosmDisplayUnits
{
	inline double LengthValue(double Meters, ECosmDisplayUnitSystem Units)
	{
		return Units == ECosmDisplayUnitSystem::SiBase ? Meters : Meters / 1000.0;
	}
	inline const TCHAR* LengthUnit(ECosmDisplayUnitSystem Units)
	{
		return Units == ECosmDisplayUnitSystem::SiBase ? TEXT("m") : TEXT("km");
	}
	inline const TCHAR* SystemLabel(ECosmDisplayUnitSystem Units)
	{
		return Units == ECosmDisplayUnitSystem::SiBase ? TEXT("SI m") : TEXT("KM");
	}
	/** Format a length for display; invalid/NaN values render as "--". */
	inline FString FormatLength(double Meters, ECosmDisplayUnitSystem Units, int32 Decimals = 1)
	{
		if (!FMath::IsFinite(Meters))
		{
			return FString(TEXT("--"));
		}
		const int32 SafeDecimals = FMath::Clamp(Decimals, 0, 6);
		return FString::Printf(TEXT("%.*f %s"), SafeDecimals, LengthValue(Meters, Units), LengthUnit(Units));
	}
	/** Speeds use m/s in both systems; kept here so UI code has one formatting entry. */
	inline FString FormatSpeed(double Mps, ECosmDisplayUnitSystem Units, int32 Decimals = 0)
	{
		(void)Units;
		if (!FMath::IsFinite(Mps))
		{
			return FString(TEXT("--"));
		}
		const int32 SafeDecimals = FMath::Clamp(Decimals, 0, 6);
		return FString::Printf(TEXT("%.*f m/s"), SafeDecimals, Mps);
	}
} // namespace CosmDisplayUnits

/** Named indices into FCosmMapOverlayFlags for toggles and persistence. */
enum class ECosmMapOverlay : uint8
{
	VesselOrbits = 0,
	ManeuverPreview,
	TransferArcs,
	Trail,
	GroundTrack,
	SoiRings,
	TargetVectors,
	DockPorts,
	Count
};

/** 3D map overlay toggles, shared by the ORBIT/RENDEZVOUS windows and the map pawn. */
struct FCosmMapOverlayFlags
{
	/** Existing layers keep their historical default-on behaviour. */
	bool bVesselOrbits = true;
	bool bManeuverPreview = true;
	bool bTransferArcs = true;
	/** New layers default off so the stock map looks unchanged until requested. */
	bool bTrail = false;
	bool bGroundTrack = false;
	bool bSoiRings = false;
	bool bTargetVectors = false;
	bool bDockPorts = false;
};

inline bool CosmMapOverlayGet(const FCosmMapOverlayFlags& Flags, ECosmMapOverlay Overlay)
{
	switch (Overlay)
	{
	case ECosmMapOverlay::VesselOrbits: return Flags.bVesselOrbits;
	case ECosmMapOverlay::ManeuverPreview: return Flags.bManeuverPreview;
	case ECosmMapOverlay::TransferArcs: return Flags.bTransferArcs;
	case ECosmMapOverlay::Trail: return Flags.bTrail;
	case ECosmMapOverlay::GroundTrack: return Flags.bGroundTrack;
	case ECosmMapOverlay::SoiRings: return Flags.bSoiRings;
	case ECosmMapOverlay::TargetVectors: return Flags.bTargetVectors;
	case ECosmMapOverlay::DockPorts: return Flags.bDockPorts;
	default: return false;
	}
}

inline void CosmMapOverlaySet(FCosmMapOverlayFlags& Flags, ECosmMapOverlay Overlay, bool bValue)
{
	switch (Overlay)
	{
	case ECosmMapOverlay::VesselOrbits: Flags.bVesselOrbits = bValue; break;
	case ECosmMapOverlay::ManeuverPreview: Flags.bManeuverPreview = bValue; break;
	case ECosmMapOverlay::TransferArcs: Flags.bTransferArcs = bValue; break;
	case ECosmMapOverlay::Trail: Flags.bTrail = bValue; break;
	case ECosmMapOverlay::GroundTrack: Flags.bGroundTrack = bValue; break;
	case ECosmMapOverlay::SoiRings: Flags.bSoiRings = bValue; break;
	case ECosmMapOverlay::TargetVectors: Flags.bTargetVectors = bValue; break;
	case ECosmMapOverlay::DockPorts: Flags.bDockPorts = bValue; break;
	default: break;
	}
}

inline const TCHAR* CosmMapOverlayLabel(ECosmMapOverlay Overlay)
{
	switch (Overlay)
	{
	case ECosmMapOverlay::VesselOrbits: return TEXT("ORBITS");
	case ECosmMapOverlay::ManeuverPreview: return TEXT("NODE");
	case ECosmMapOverlay::TransferArcs: return TEXT("ARCS");
	case ECosmMapOverlay::Trail: return TEXT("TRAIL");
	case ECosmMapOverlay::GroundTrack: return TEXT("GROUND");
	case ECosmMapOverlay::SoiRings: return TEXT("SOI");
	case ECosmMapOverlay::TargetVectors: return TEXT("TARGET");
	case ECosmMapOverlay::DockPorts: return TEXT("PORTS");
	default: return TEXT("?");
	}
}

/** Pure screen-space math shared by the map gizmo and its tests. */
namespace CosmVisualizationMath
{
	/**
	 * KSP-style maneuver handle sensitivity: delta-v per screen pixel along a
	 * handle. Depends on the map zoom (camera distance) and the orbit size so
	 * that dragging makes the resulting orbit follow the cursor. Zooming in
	 * gives finer control, zooming out gives coarser control.
	 */
	inline double ManeuverHandleMpsPerPixel(
		double CameraDistanceCm, double ViewHeightPx, double FieldOfViewDeg,
		double MapScale, double OrbitRadiusM, double OrbitalSpeedMps)
	{
		if (!(CameraDistanceCm > 0.0) || !(ViewHeightPx > 0.0)
			|| !(FieldOfViewDeg > 0.0) || !(MapScale > 0.0))
		{
			return 0.0;
		}
		const double FovRad = FMath::DegreesToRadians(FMath::Clamp(FieldOfViewDeg, 5.0, 170.0));
		const double WorldCmPerPixel = 2.0 * CameraDistanceCm * FMath::Tan(FovRad * 0.5) / ViewHeightPx;
		const double MetersPerPixel = WorldCmPerPixel / (MapScale * 100.0);
		const double Radius = FMath::Max(OrbitRadiusM, 1.0);
		const double Speed = FMath::Max(OrbitalSpeedMps, 1.0);
		const double MpsPerPixel = 0.5 * Speed * (MetersPerPixel / Radius);
		return FMath::Clamp(MpsPerPixel, 0.01, 2000.0);
	}

	inline double HandleDragDeltaMps(double PixelsAlongAxis, double MpsPerPixel, double FineScale)
	{
		return PixelsAlongAxis * MpsPerPixel * FMath::Clamp(FineScale, 0.001, 100.0);
	}

	/** Constant on-screen handle length (px); zoom must not blow up the gizmo. */
	inline double ManeuverHandleScreenRadiusPx() { return 56.0; }

	/** Radius (px) of the node hub ring that drags T+/T- along the base orbit. */
	inline double ManeuverTimeHandleScreenRadiusPx() { return 14.0; }

	/** Hit radius (px) around the node hub for starting a T+/T- drag. */
	inline double ManeuverTimeHandleHitRadiusPx() { return 18.0; }

	/**
	 * World-space proxy length for the 3D hit/reference endpoints. It targets
	 * a constant screen size but is capped to a fraction of the camera distance
	 * so extreme map zooms never push handles through the near plane or across
	 * the solar system.
	 */
	inline double ManeuverHandleWorldLengthM(
		double CameraDistanceCm, double ViewHeightPx, double FieldOfViewDeg,
		double MapScale, double TargetScreenPx = 56.0, double MaxDistanceFraction = 0.22)
	{
		if (!(CameraDistanceCm > 0.0) || !(ViewHeightPx > 0.0)
			|| !(FieldOfViewDeg > 0.0) || !(MapScale > 0.0))
		{
			return 0.0;
		}
		const double FovRad = FMath::DegreesToRadians(FMath::Clamp(FieldOfViewDeg, 5.0, 170.0));
		const double WorldCmPerPixel = 2.0 * CameraDistanceCm * FMath::Tan(FovRad * 0.5) / ViewHeightPx;
		const double MetersPerPixel = WorldCmPerPixel / (MapScale * 100.0);
		const double MaxLengthM = CameraDistanceCm
			* FMath::Clamp(MaxDistanceFraction, 0.02, 0.5) / (MapScale * 100.0);
		return FMath::Clamp(MetersPerPixel * FMath::Max(TargetScreenPx, 1.0),
			0.25, FMath::Max(0.25, MaxLengthM));
	}

	/** Modifier scale for fine node tuning: Shift x0.1, Ctrl x0.01, both x0.001. */
	inline double FineModifierScale(bool bShift, bool bCtrl)
	{
		double Scale = 1.0;
		if (bShift) { Scale *= 0.1; }
		if (bCtrl) { Scale *= 0.01; }
		return Scale;
	}
}

/** One sample of the always-on in-memory flight telemetry ring. */
struct FCosmTelemetrySample
{
	double EpochSec = 0.0;
	FCosmBodyHandle Body;
	FString BodyName;
	FVector PositionRelM = FVector::ZeroVector;
	FVector VelocityRelMps = FVector::ZeroVector;
	bool bHasSurface = false;
	double AltitudeM = 0.0;
	double OrbitalSpeedMps = 0.0;
	double VerticalSpeedMps = 0.0;
	bool bBoundOrbit = false;
	double ApoapsisAltM = 0.0;
	double PeriapsisAltM = 0.0;
	double Eccentricity = 0.0;
	double InclinationDeg = 0.0;
	double MassKg = 0.0;
	double FuelKg = 0.0;
	int32 Stage = 0;
	double Throttle = 0.0;
	double ThrustN = 0.0;
	double AccelMps2 = 0.0;
	double DynamicPressurePa = 0.0;
	double ChargeEC = 0.0;
	double ChargeCapacityEC = 0.0;
	double HeatFluxWm2 = 0.0;
	double HeatTempK = 300.0;
	uint8 GuidanceKind = 0;
	uint8 GuidancePhase = 0;
	uint8 SasMode = 0;
	bool bOnRails = false;
	bool bLanded = false;
	bool bManual = false;
	double NodeDvMps = 0.0;
	/** Version of FCosmVesselFlightState this sample was taken with (0 = no plan/guidance state). */
	uint64 StateVersion = 0;
};

enum class ECosmTelemetryEventKind : uint8
{
	Stage,
	Ignition,
	Cutoff,
	SoiChange,
	Apoapsis,
	Periapsis,
	Contact,
	Dock,
	Ascent,
	Landing,
	Rendezvous,
	Transfer,
	Script,
	Node,
	Autopilot,
	Other
};

struct FCosmTelemetryEvent
{
	double EpochSec = 0.0;
	FGuid VesselId;
	FString VesselName;
	ECosmTelemetryEventKind Kind = ECosmTelemetryEventKind::Other;
	FString KindText;
	FString Detail;
	bool bWarning = false;
	/** Resource snapshot at the event (Phase 6: associate events with resource changes). */
	double MassKg = -1.0;
	double FuelKg = -1.0;
};

struct FCosmVizStageRow
{
	int32 Stage = 0;
	double DryMassKg = 0.0;
	double FuelKg = 0.0;
	double CapacityKg = 0.0;
	double ThrustN = 0.0;
	double IspSec = 0.0;
	double DeltaVMps = 0.0;
	int32 Engines = 0;
	bool bCurrent = false;
};

struct FCosmVizEvent
{
	double EpochSec = 0.0;
	FString Kind;
	FString Text;
	bool bFuture = false;
	bool bWarning = false;
};

struct FCosmVizAlarm
{
	uint8 Severity = 0; // 0 info, 1 warning, 2 critical
	FString Text;
};

struct FCosmVizOrbit
{
	bool bValid = false;
	bool bBound = false;
	FString BodyName;
	double SurfaceRadiusM = 0.0;
	double AtmoTopM = 0.0;
	double SafeWarpM = 0.0;
	double SoiRadiusM = 0.0;
	double A = 0.0;
	double E = 0.0;
	double IncDeg = 0.0;
	double RaanDeg = 0.0;
	double ArgPeDeg = 0.0;
	double NuRad = 0.0;
	double PeriodSec = 0.0;
	double ApAltM = 0.0;
	double PeAltM = 0.0;
	double TimeToApSec = -1.0;
	double TimeToPeSec = -1.0;
	double CircularSpeedMps = 0.0;
	double EscapeDeltaVMps = 0.0;
	double SpecificEnergyJ = 0.0;
	double RadiusM = 0.0;
	double SpeedMps = 0.0;
	FVector PlaneP = FVector::ForwardVector;
	FVector PlaneQ = FVector::RightVector;
	FVector PlaneN = FVector::UpVector;
	/** Current orbit relative to the parent body centre, inertial axes. */
	TArray<FVector> CurrentPointsRelM;
	TArray<FVector> ResultPointsRelM;
	TArray<FVector> TargetPointsRelM;
	TArray<FVector> TrackPointsRelM;
	bool bHasNodeResult = false;
	bool bHasNodePos = false;
	FVector NodePosRelM = FVector::ZeroVector;
	bool bHasTarget = false;
	FVector TargetRelM = FVector::ZeroVector;
	/** Time-cursor position in the parent body inertial frame (BodyInertial, body-relative metres). */
	bool bHasCursorPos = false;
	FVector CursorPosRelM = FVector::ZeroVector;
	/** Past + future ground track: X = latitude deg, Y = longitude deg. */
	TArray<FVector2D> GroundLatLon;
	int32 GroundNowIndex = 0;
	/** Inertial surface positions (relative to the body centre, radius = surface)
	 *  at each ground-track epoch; used by the 3D map overlay. */
	TArray<FVector> GroundPointsRelM;
	TArray<double> GroundRelSec;
	double CurrentLatDeg = 0.0;
	double CurrentLonDeg = 0.0;
	bool bHasAtmosphere = false;
	FString ModeText;
	/** Upcoming events (apoapsis, periapsis, node, transfer legs, arrival). */
	TArray<FCosmVizEvent> Schedule;
};

struct FCosmVizSeries
{
	/** X = seconds relative to now (negative past, positive future). */
	TArray<FVector2D> AltitudeM;
	TArray<FVector2D> SpeedMps;
	TArray<FVector2D> Throttle01;
	TArray<FVector2D> DynamicPressurePa;
	TArray<FVector2D> AccelMps2;
	/** Time-cursor readout at Snapshot.CursorRelSec (ring sample for past, Kepler prediction for future). */
	bool bHasCursor = false;
	double CursorRelSec = 0.0;
	double CursorAltitudeM = 0.0;
	double CursorSpeedMps = 0.0;
};

struct FCosmVizVessel
{
	bool bValid = false;
	FString Name;
	FString SoiName;
	FString ModeLabel;
	FString SasLabel;
	FString SignalText;
	FString WarpText;
	FString ExportText;
	double EpochSec = 0.0;
	double AltitudeM = 0.0;
	double OrbitalSpeedMps = 0.0;
	double SurfaceSpeedMps = 0.0;
	double VerticalSpeedMps = 0.0;
	double HorizontalSpeedMps = 0.0;
	double DynamicPressurePa = 0.0;
	double MachNumber = 0.0;
	double AngleOfAttackDeg = 0.0;
	double AeroLiftN = 0.0;
	double AeroDragN = 0.0;
	double AeroTorqueNm = 0.0;
	double AccelMps2 = 0.0;
	double GForce = 0.0;
	double MassKg = 0.0;
	double DryMassKg = 0.0;
	double FuelKg = 0.0;
	double ThrustN = 0.0;
	double TWR = 0.0;
	double Throttle = 0.0;
	double IspSec = 0.0;
	double MassFlowKgSec = 0.0;
	double ChargeEC = 0.0;
	double ChargeCapacityEC = 0.0;
	double NetPowerECPerSec = 0.0;
	double HeatTempK = 300.0;
	double HeatLimitK = 1500.0;
	double HeatFluxWm2 = 0.0;
	/** Remaining shield area relative to the widest part, independent of airflow. */
	double HeatShieldCoverage = 0.0;
	/** Last step's upstream-shield heat reduction on CriticalPartId, in [0, 1]. */
	double CriticalShieldProtection01 = 0.0;
	FName CriticalPartId;
	double ShieldTemperatureK = 0.0;
	double AblatorRemaining01 = 0.0;
	double MaxJointUtilization = 0.0;
	double WorstLoadN = 0.0;
	int32 PartCount = 0;
	int32 CrewCount = 0;
	int32 CurrentStage = 0;
	int32 StageCount = 0;
	double TotalDeltaVMps = 0.0;
	double CurrentStageDeltaVMps = 0.0;
	bool bOnRails = false;
	bool bLanded = false;
	bool bManual = false;
	bool bDocked = false;
	TArray<FCosmVizStageRow> Stages;
	TArray<FCosmVizAlarm> Alarms;
};

struct FCosmVizManeuver
{
	bool bHasNode = false;
	TArray<FCosmManeuverNode> Nodes;
	int32 SelectedStage = 0;
	double SelectedProgradeMps = 0.0;
	double SelectedNormalMps = 0.0;
	double SelectedRadialMps = 0.0;
	double SelectedTotalDvMps = 0.0;
	bool bResultBound = false;
	double ResultApAltM = 0.0;
	double ResultPeAltM = 0.0;
	double ResultEcc = 0.0;
	double ResultIncDeg = 0.0;
	double ResultPeriodSec = 0.0;
	bool bBurnActive = false;
	bool bBurnWaiting = false;
	bool bBurnAligning = false;
	bool bBurnAuto = false;
	bool bBurnForceWarp = false;
	double BurnTargetDvMps = 0.0;
	double BurnProgressMps = 0.0;
	double BurnIgnitionUT = 0.0;
	double BurnCountdownSec = 0.0;
	double BurnSec = 0.0;
	double BurnLeadSec = 0.0;
	double BurnRemainingSec = 0.0;
	double AvailableDvMps = 0.0;
	double CurrentStageDvMps = 0.0;
	double AttitudeErrorDeg = 0.0;
	bool bHasAttitudeError = false;
	double CommandThrottle = 0.0;
	double ActualThrottle = 0.0;
	bool bWarpToTargetActive = false;
	FString Summary;
	FString SelectedStatus;
	bool bHasCandidate = false;
	FString CandidateTitle;
	FString CandidateSummary;
	FString CandidateDetail;
	bool bCandidateExecutable = false;
	bool bHasTransferPlan = false;
	FString TransferPlanText;
};

struct FCosmVizPhaseStep
{
	FString Label;
	uint8 State = 0; // 0 pending, 1 active, 2 done, 3 failed
};

struct FCosmVizNav
{
	FString TaskKind;
	FString TaskDetail;
	TArray<FCosmVizPhaseStep> Steps;
	TArray<FCosmVizEvent> Recent;
	TArray<FCosmVizEvent> Upcoming;
	TArray<FCosmVizEvent> Timeline;
	double TimelineStartSec = 0.0;
	double TimelineEndSec = 1.0;
	double NowSec = 0.0;
	FString NavTargetText;
	FString PhaseText;
	FString SignalText;
	FString WarpText;
	FString RouteText;
	FString AutoStatus;
	bool bHasPhaseAngle = false;
	double PhaseAngleDeg = 0.0;
	double RequiredPhaseDeg = 0.0;
	double NextEventSec = -1.0;
	FString NextEventText;
	/** Decision explanation (Phase 6): why this task/plan, constraints, next step, abort conditions. */
	TArray<FString> Explanation;
};

struct FCosmVizRendezvous
{
	bool bHasTarget = false;
	FString TargetName;
	TWeakObjectPtr<AVessel> TargetVessel;
	double RangeM = 0.0;
	double ClosingRateMps = 0.0;
	double RelSpeedMps = 0.0;
	/** X = along-track (V-bar), Y = radial (R-bar), Z = cross-track (N-bar). */
	FVector RelPosLvlhM = FVector::ZeroVector;
	FVector RelVelLvlhMps = FVector::ZeroVector;
	double PhaseDeg = 0.0;
	bool bHasTca = false;
	double TcaSec = 0.0;
	double TcaMinRangeM = 0.0;
	FVector TargetRelM = FVector::ZeroVector;
	FVector TcaVesselRelM = FVector::ZeroVector;
	FVector TcaTargetRelM = FVector::ZeroVector;
	/** Relative motion trace in LVLH: X = along-track m, Y = radial m. */
	TArray<FVector2D> RelTrack;
	int32 NowIndex = 0;
	bool bDocking = false;
	bool bHasPortPair = false;
	FString ShipPortText;
	FString TargetPortText;
	double AxialGapM = 0.0;
	double LateralOffsetM = 0.0;
	double LateralXM = 0.0;
	double LateralYM = 0.0;
	double ClosingSpeedMps = 0.0;
	double AngleErrorDeg = 0.0;
	double RollErrorDeg = 0.0;
	bool bSizeMatch = false;
	bool bRangeOk = false;
	bool bAlignOk = false;
	bool bClosingOk = false;
	bool bTargetPassive = false;
	bool bPortFree = false;
	FString CheckRangeText;
	FString CheckAlignText;
	FString CheckClosingText;
	FString CheckSizeText;
	bool bHasRcs = false;
	double RcsRemainingSec = 0.0;
	double RcsAuthority = 0.0;
	TArray<TPair<FString, bool>> Checks;
	struct FTargetOption
	{
		FString Name;
		double DistanceM = 0.0;
		FString State;
		TWeakObjectPtr<AVessel> Vessel;
	};
	TArray<FTargetOption> Options;
};

struct FCosmVizAutopilot
{
	bool bOwnsControls = false;
	bool bGuidanceTask = false;
	bool bScript = false;
	bool bNodeBurn = false;
	bool bAutoTransfer = false;
	bool bWarpToTarget = false;
	bool bMoonMission = false;
	bool bReturnMission = false;
	FString ProgramName;
	FString ProgramDetail;
	FString PhaseText;
	FString NextEventText;
	double ElapsedSec = 0.0;
	double NextEventSec = -1.0;
	double AttitudeErrorDeg = 0.0;
	bool bHasAttitude = false;
	double CommandThrottle = 0.0;
	double ActualThrottle = 0.0;
	double DynamicPressurePa = 0.0;
	double AccelMps2 = 0.0;
	double MaxQLimitPa = 42000.0;
	double MaxGLimit = 4.0;
	double ObservedMaxQPa = 0.0;
	double ObservedMaxG = 0.0;
	double GimbalTorqueNm = 0.0;
	double RcsTorqueNm = 0.0;
	double WheelTorqueNm = 0.0;
	double MaxTorqueNm = 0.0;
	double WheelSaturation = 0.0;
	bool bCanCommand = false;
	FString CommandReason;
	FString WarpText;
	FString SignalText;
	bool bNodeBurnActive = false;
	double NodeBurnProgress01 = 0.0;
	TArray<FCosmVizEvent> Recent;
	TArray<TPair<FString, bool>> Checks;
};

/** Phase 6 uncertainty visualization: Monte Carlo dispersion with explicit statistics. */
struct FCosmVizUncertainty
{
	bool bEnabled = false;
	int32 SampleCount = 0;
	double ConfidenceLevel = 0.0;
	int32 Seed = 0;
	FString Method;
	FString ModelAssumption;
	double HorizonSec = 0.0;
	double PositionSigmaM = 0.0;
	double VelocitySigmaMps = 0.0;
	/** X = seconds from now, Y = confidence-level envelope radius (m). */
	TArray<FVector2D> EnvelopeRadiusM;
	/** X = seconds from now, Y = RMS position sigma (m). */
	TArray<FVector2D> PositionSigmaMByTime;
};

struct FCosmVizAscent
{
	bool bHasData = false;
	bool bRunning = false;
	bool bCompleted = false;
	bool bFailed = false;
	FString ModeLabel;
	FString PhaseLabel;
	FString Reason;
	double TargetAltitudeM = 0.0;
	double ElapsedSec = 0.0;
	double StartTimeSec = 0.0;
	double MaxQLimitPa = 42000.0;
	double MaxGLimit = 4.0;
	// Loss decomposition (m/s), integrated along the flight path.
	double IdealDeltaVMps = 0.0;
	double GravityLossMps = 0.0;
	double DragLossMps = 0.0;
	double SteeringLossMps = 0.0;
	// Constraint peaks and times (universe seconds).
	double MaxDynamicPressurePa = 0.0;
	double MaxDynamicPressureTimeSec = 0.0;
	double MaxAccelerationG = 0.0;
	double MaxAccelerationTimeSec = 0.0;
	double MaxAngleOfAttackDeg = 0.0;
	double MaxAngleOfAttackTimeSec = 0.0;
	double MaxQAlphaPaDeg = 0.0;
	double MaxQAlphaTimeSec = 0.0;
	bool bMaxQExceeded = false;
	bool bMaxGExceeded = false;
	// Final orbit vs target.
	bool bHasFinalOrbit = false;
	double FinalPeriapsisAltM = 0.0;
	double FinalApoapsisAltM = 0.0;
	double FinalEccentricity = 0.0;
	double OrbitAltitudeErrorM = 0.0;
	// X = elapsed seconds since start, Y = altitude m / speed m/s.
	TArray<FVector2D> AltitudeProfile;
	TArray<FVector2D> SpeedProfile;
	/** Flown and current-solution (ballistic orbit projection) profiles use elapsed seconds. */
	TArray<FVector2D> CurrentProjectionAlt;
	TArray<FCosmVizEvent> ModeEvents;
};

struct FCosmVisualizationSnapshot
{
	bool bValid = false;
	double BuildWallSec = 0.0;
	/** Flight contract linkage: state version + model version + validity of this snapshot. */
	uint64 SourceStateVersion = 0;
	FString ModelVersion;
	ECosmDataValidity Validity = ECosmDataValidity::Missing;
	double DataAgeSec = 0.0;
	/** Shared time cursor offset from now in seconds (negative past, positive future). */
	double CursorRelSec = 0.0;
	/** Display unit preference captured with the snapshot (internal values stay SI). */
	ECosmDisplayUnitSystem DisplayUnits = ECosmDisplayUnitSystem::MetricKm;
	FCosmVizVessel Vessel;
	FCosmVizOrbit Orbit;
	FCosmVizSeries Series;
	FCosmVizManeuver Maneuver;
	FCosmVizNav Nav;
	FCosmVizRendezvous Rendezvous;
	FCosmVizAutopilot Autopilot;
	FCosmVizAscent Ascent;
	FCosmVizUncertainty Uncertainty;
	/** Latest plan-vs-actual execution report (Phase 6) from the vessel's flight state. */
	bool bHasExecution = false;
	FCosmExecutionReport Execution;
	FCosmMapOverlayFlags Overlays;
	FString TelemetryExportText;
	int32 TelemetrySampleCount = 0;
	int32 TelemetryEventCount = 0;
};

/** Fixed-capacity per-vessel telemetry ring; chronological access, newest at the end. */
struct FCosmVizSampleRing
{
	static constexpr int32 Capacity = 1024;
	TArray<FCosmTelemetrySample> Samples;
	int32 Start = 0;

	int32 Num() const { return Samples.Num(); }
	bool IsEmpty() const { return Samples.IsEmpty(); }
	const FCosmTelemetrySample& At(int32 Index) const { return Samples[(Start + Index) % Samples.Num()]; }
	const FCosmTelemetrySample& Latest(int32 Back = 0) const { return At(Samples.Num() - 1 - Back); }
	void Reset() { Samples.Reset(); Start = 0; }
	void Add(const FCosmTelemetrySample& Sample)
	{
		if (Samples.Num() < Capacity)
		{
			Samples.Add(Sample);
		}
		else
		{
			Samples[Start] = Sample;
			Start = (Start + 1) % Capacity;
		}
	}
};
