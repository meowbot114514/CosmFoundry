#pragma once

#include "CosmCommandAuthority.h"
#include "CosmFlightState.h"
#include "Subsystems/WorldSubsystem.h"
#include "CosmFlightControlSubsystem.generated.h"

class AVessel;
struct FCosmSimulationStep;
struct FCosmBodyInfo;
struct FCosmFlightCheckpoint;
struct FCosmTransferCandidate;
enum class ECosmOrbitOperation : uint8;
struct FCosmVesselSteeringState;

UCLASS()
class UCosmFlightControlSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	uint64 GetStateVersionFor(AVessel* Vessel) const;
	/** Bump the vessel's flight-state version after a plan/guidance/execution state change. */
	uint64 BumpStateVersion(AVessel* Vessel);

	FCosmVesselFlightState& EditState(AVessel* Vessel);
	const FCosmVesselFlightState& ReadState(AVessel* Vessel) const;
	static const FCosmVesselFlightState& EmptyState();
	bool CaptureProgram(AVessel& Vessel, TArray<FCosmFlightCheckpoint>& Programs, FString& Error) const;
	void RestoreProgram(AVessel& Vessel, FCosmVesselFlightState&& Program, const FCosmVesselSteeringState& Steering);
	void RestoreProgram(AVessel& Vessel, FCosmVesselFlightState&& Program, const FCosmVesselSteeringState& Steering,
		const TArray<double>& JointDamage, const TArray<double>& JointDamageEnvelope);
	static constexpr int32 MaxNodeWarpIndex = 6;
	static bool GetNodeBurnTiming(const AVessel& Vessel, const FCosmManeuverNode& Node, double& OutBurnSec, double& OutLeadSec);
	bool BeginNodeBurn(AVessel& Vessel, const FCosmManeuverNode& Node, bool bAutoThrottle, bool bAutoWarp,
		const TArray<FCosmManeuverNode>& FollowUpStages, double& OutBurnSec, FString& OutError,
		ECosmFlightCommandSource Source = ECosmFlightCommandSource::Pilot);
	void CancelNodeBurn(AVessel* Vessel, bool bCutThrottle);
	/** Append to this vessel's plan. Apsis targets are datum altitudes in m, inclination is in degrees. */
	bool QueueOrbitOperation(AVessel& Vessel, ECosmOrbitOperation Operation, double Target, FString& Result,
		ECosmFlightCommandSource Source = ECosmFlightCommandSource::Pilot);
	bool StartMissionScript(AVessel& Vessel, const FString& Text, FString& Error);
	void CancelMissionScript(AVessel& Vessel);
	bool StartAscent(AVessel& Ship, FString& Error);
	void CancelAscent(AVessel& Ship);
	bool StartDeorbit(AVessel& Ship, FString& Result);
	bool RecoverFlight(AVessel& Ship, FString& Result);
	/** Target is a planet-local unit direction in the vessel's current SOI. */
	bool StartLanding(AVessel& Vessel, const FVector& TargetDirection, FString& Error);
	void CancelLanding(AVessel& Vessel);
	bool StartRendezvous(AVessel& Ship, AVessel* Target, bool bDock, FString& Error);
	void CancelRendezvous(AVessel& Ship);
	void TakeOverGuidance(AVessel& Ship);

	void SetWarpVessel(AVessel* Vessel);
	void ResetProgramsForLoad();
	void RefreshWarpCap() { UpdateTransfers(false); }
	void StartAutoTransfer(AVessel& Vessel, FCosmBodyHandle Target, ECosmFlightCommandSource Source = ECosmFlightCommandSource::Pilot);
	/** Start the automatic transfer using an explicit planner-selected first leg. */
	void StartAutoTransferCandidate(AVessel& Vessel, FCosmBodyHandle Target, const FCosmTransferCandidate& Candidate,
		ECosmFlightCommandSource Source = ECosmFlightCommandSource::Pilot);
	void CancelAutoTransfer(AVessel& Vessel);
	bool DesignLunarDepartureNode(AVessel& Vessel, const FCosmTransferPlan& Plan,
		const FCosmBodyInfo& Moon, double TargetPeM, double& OutPeM);
	bool CreateLunarCaptureNode(AVessel& Vessel, const FCosmBodyInfo& Moon, FString& OutMessage);

private:
	bool ShouldRetainActor(AVessel& Vessel) const;
	void AdvanceFlight(const FCosmSimulationStep& Step);
	void AdvanceMission(AVessel& Vessel, FCosmVesselFlightState& State, double NowSec);
	void AdvanceAscent(AVessel& Ship, FCosmAscentTask& Task, double NowSec);
	void FinishAscent(AVessel& Ship, FCosmAscentTask& Task, ECosmAscentPhase Phase, const TCHAR* Reason);
	void AdvanceLanding(AVessel& Vessel, FCosmLandingTask& Task, double NowSec);
	void OnLandingContact(AVessel& Vessel, FCosmBodyHandle Body, const FVector& SiteRelM, const FVector& IncomingRelMps);
	void FinishLanding(AVessel& Vessel, FCosmLandingTask& Task, ECosmLandingPhase Phase, const TCHAR* Reason);
	void AdvanceRendezvous(AVessel& Ship, FCosmVesselFlightState& State);
	void FinishRendezvous(AVessel& Ship, FCosmVesselFlightState& State, ECosmRendezvousPhase Phase, const FString& Message);
	void EndMission(AVessel& Vessel, FCosmVesselFlightState& State, ECosmMissionPhase Phase, const FString& Reason);
	void AdvanceBurn(AVessel& Vessel, FCosmVesselFlightState& State, double NowSec);
	void UpdateTransfers(bool bAdvance);
	void ResetBurn(AVessel& Vessel, FCosmVesselFlightState& State, bool bCutThrottle);

	TMap<TWeakObjectPtr<AVessel>, FCosmVesselFlightState> States;
	FCosmVesselFlightState UnboundState;
	TWeakObjectPtr<AVessel> WarpVessel;
};
