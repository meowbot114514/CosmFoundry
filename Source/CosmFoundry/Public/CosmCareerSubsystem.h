#pragma once

#include "CoreMinimal.h"
#include "CosmCareerState.h"
#include "CosmTypes.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Tickable.h"
#include "CosmCareerSubsystem.generated.h"

class AVessel;
class UVesselDefinition;
class UCosmColonySubsystem;
struct FCosmBodyInfo;

struct FCosmCareerLaunch
{
	int32 Crew = 0;
	double Parts = 0.0;
	TMap<FName, double> Supplies;
};

/** Session-level flight program. Never advances a ship or a colony clock itself. */
UCLASS()
class COSMFOUNDRY_API UCosmCareerSubsystem : public UGameInstanceSubsystem, public FTickableGameObject
{
	GENERATED_BODY()

public:
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual UWorld* GetTickableGameObjectWorld() const override { return GetWorld(); }
	virtual bool IsTickable() const override { return !IsTemplate() && State.bEnabled; }

	bool BeginCareer(AVessel& BaseVessel);
	static bool Validate(const FCosmCareerState& Candidate, FString& OutError);
	void Restore(const FCosmCareerState& Saved);
	bool AwardMission(const FString& Id, int32 Credit);
	bool IsEnabled() const { return State.bEnabled; }
	const FCosmCareerState& GetState() const { return State; }
	bool HasCrew(const AVessel& Ship) const;
	bool RecoverFlight(AVessel& Ship);
	bool IsSurveyed(FName Body, const FCosmTileId& District) const;

	/** Prepare the costs before spawning. Commit to the roster only after the pad reservation succeeds. */
	bool PrepareLaunch(const UVesselDefinition& Craft, const FCosmTileId& Pad, double PartsCost,
		FCosmCareerLaunch& OutLaunch, FString& Error) const;
	void RecordLaunch(AVessel& Ship, const FCosmCareerLaunch& Launch);
	bool RequiresParts() const { return State.Stage >= ECosmCareerStage::Relaunch; }
	FString GetObjective() const;
	FString GetActionLabel() const;
	void TakeAction();
	const FString& GetStatus() const { return Status; }

private:
	UPROPERTY() FCosmCareerState State;
	TWeakObjectPtr<UWorld> StationWorld;
	FCosmBodyHandle HomeBody;
	TWeakObjectPtr<AVessel> TrackedShip;
	double PreviousEpochSec = -1.0;
	FString Status;
	bool bReadyToDeploy = false;

	AVessel* FindFlight();
	void BindCareerWorld(const FCosmBodyInfo& Body);
	bool DeployOutpost(AVessel& Ship, FString& Error);
	void Observe(AVessel& Ship, const FCosmBodyInfo& Body, const FVector& PositionM,
		double BeginSec, double EndSec);
	void UpdateFreight(UCosmColonySubsystem& Colony);
	bool SpendResearch(double Cost, FString& Error);
	bool DispatchFirstBatch(UCosmColonySubsystem& Colony, FString& Error);
	void Receive(FCosmCareerObservation& Data);
};
