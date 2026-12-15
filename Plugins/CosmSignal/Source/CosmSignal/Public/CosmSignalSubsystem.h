#pragma once

#include "CoreMinimal.h"
#include "CosmTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "Async/Future.h"
#include "CosmSignalTypes.h"
#include "CosmSignalSubsystem.generated.h"

class AVessel;

/**
 * Runtime signal graph.
 *
 * Every refresh it snapshots celestial bodies, vessels with active antennas and
 * registered ground stations, then solves the best relay route from each
 * vessel to a ground station. Gameplay/HUD code reads FCosmSignalStatus; the
 * expensive geometry stays in the pure CosmSignal solver.
 */
UCLASS()
class COSMSIGNAL_API UCosmSignalSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual void Deinitialize() override;
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

	/** Register a fixed ground station / DSN terminal. */
	void RegisterGroundStation(
		FName Id, const FVector& UniversePosM,
		const TArray<FCosmAntennaSpec>& Antennas);
	/** Station fixed to a body: position is recomputed every graph refresh. */
	void RegisterGroundStationOnBody(
		FName Id, FCosmBodyHandle Body, const FVector& BodyLocalOffsetM,
		const TArray<FCosmAntennaSpec>& Antennas);
	void ClearGroundStations();
	void SetAutoGroundStations(bool bEnable) { bAutoGroundStations = bEnable; }
	bool IsAutoGroundStations() const { return bAutoGroundStations; }

	/** Select explicit stations and hardware-dependent links for the progression scenario. */
	void SetCareerMode(bool bEnable);
	bool IsCareerMode() const { return bCareerMode; }
	/** Gate only newly issued controls. Uploaded programs run on the vessel. */
	bool CanCommand(const AVessel& Vessel, bool bHasCrew) const;
	FString DescribeConnection(const AVessel& Vessel) const;

	/** Force a recalculation; call after spawning/landing a vessel. */
	void Recalculate();
	/** Update cached terminal positions without rebuilding routes. */
	void SyncTerminalPositions();
	void InvalidateRouteCache()
	{
		// An in-flight solve owns copies of the old terminals. Discard its result
		// when a stress network is replaced, even if the new count is identical.
		DiscardTrace();
		SparseFuture = TFuture<TArray<FCosmSignalStatus>>();
		Statuses.Reset();
		LastSparseBuildRealSec = -1.0;
		LastSparseTerminalCount = -1;
	}
	/** Blocking wait used once by the stress command after spawning. */
	void WaitForSparseRoutes();

	/** Interval between automatic graph refreshes, seconds. */
	void SetRefreshInterval(float Seconds)
	{
		RefreshIntervalSec = FMath::Clamp(Seconds, 0.0f, 30.0f);
	}

	const TArray<FCosmSignalStatus>& GetStatuses() const { return Statuses; }
	FCosmSignalStatus GetVesselStatus(FName VesselId) const;
	const TArray<FCosmSignalTerminal>& GetTerminals() const { return Terminals; }
	/** Ground stations plus the capped set used for route solving. */
	const TArray<FCosmSignalTerminal>& GetRoutedTerminals() const { return RoutedTerminals; }
	const TArray<FCosmSignalBody>& GetBodies() const { return LastBodies; }
	FString GetStatusText() const;

	/** Default multi-band DSN antenna set used by auto ground stations. */
	static TArray<FCosmAntennaSpec> MakeDefaultGroundAntennas(bool bIncludeUhf = false);

private:
	UPROPERTY()
	TArray<FCosmSignalTerminal> GroundStations;

	/** Per-station body anchor; invalid = fixed UniversePosM. */
	TArray<FCosmBodyHandle> GroundStationBodies;
	TArray<FVector> GroundStationLocalOffsets;

	TArray<FCosmSignalTerminal> Terminals;
	TArray<FCosmSignalTerminal> RoutedTerminals;
	/** Sparse 10k routing is cached; endpoint positions still sync each frame. */
	double LastSparseBuildRealSec = -1.0;
	int32 LastSparseTerminalCount = -1;
	void DiscardTrace();
	uint64 SparseTrace = 0;
	TFuture<TArray<FCosmSignalStatus>> SparseFuture;
	TArray<FCosmSignalStatus> Statuses;
	TArray<FCosmSignalBody> LastBodies;
	float RefreshTimer = 0.0f;
	float RefreshIntervalSec = 0.0f;
	bool bAutoGroundStations = true;
	bool bAutoStationsInitialized = false;
	bool bCareerMode = false;

	const FCosmSignalStatus* FindVesselStatus(FName VesselId) const;
	void AddAutoGroundStations();
	void CollectVessels(TArray<FCosmSignalTerminal>& OutTerminals) const;
	void UpdateGroundStationPositions();
};
