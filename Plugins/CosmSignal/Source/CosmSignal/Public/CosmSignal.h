#pragma once

#include "CoreMinimal.h"
#include "CosmSignalTypes.h"

/**
 * Pure signal-solver API.
 *
 * The model is a game-scale link budget:
 *   EIRP = TxPower + TxGain
 *   Pr   = EIRP - FSPL(d, f) - atmospheric/plasma loss + RxGain
 *   N    = kTB + noise figure
 *   SNR  = Pr - N
 * A link is usable when SNR >= required SNR. Relay routes use the same links
 * and only allow intermediate nodes with a relay-capable antenna.
 */
namespace CosmSignal
{
	constexpr double SpeedOfLightMps = 299792458.0;
	constexpr double BoltzmannJPerK = 1.380649e-23;
	constexpr double ReferenceNoiseTempK = 290.0;
	constexpr double AstronomicalUnitM = 1.495978707e11;

	/** dB, 20 log10(4 pi d f / c). d and lambda in metres. */
	COSMSIGNAL_API double FreeSpacePathLossDb(
		double DistanceM, double FrequencyHz);

	/** dBW, 10 log10(k T B) + noise figure. */
	COSMSIGNAL_API double NoisePowerDbW(
		double BandwidthHz, double NoiseFigureDb,
		double TemperatureK = ReferenceNoiseTempK);

	/** Small interplanetary plasma term, dB. */
	COSMSIGNAL_API double DeepSpacePlasmaLossDb(double DistanceM);

	/**
	 * Ray/sphere test. Returns the entry/exit parameters along A->B.
	 * Endpoints sitting on a body's surface do not count as self-occlusion
	 * when the caller filters them.
	 */
	COSMSIGNAL_API bool SegmentSphereInterval(
		const FVector& A, const FVector& B, const FVector& Center,
		double RadiusM, double& OutEnterT, double& OutExitT);

	/** Length of the segment inside the body's atmosphere shell, metres. */
	COSMSIGNAL_API double AtmosphericPathLengthM(
		const FVector& A, const FVector& B, const FCosmSignalBody& Body);

	/** Best compatible antenna pair; occluded links report bOccluded. */
	COSMSIGNAL_API FCosmSignalLink EvaluateLink(
		const FCosmSignalTerminal& A, const FCosmSignalTerminal& B,
		const TArray<FCosmSignalBody>& Bodies);

	/** Route to a named terminal. Intermediate nodes must be relays. */
	COSMSIGNAL_API FCosmSignalRoute FindRoute(
		FName SourceId, FName DestinationId,
		const TArray<FCosmSignalTerminal>& Terminals,
		const TArray<FCosmSignalBody>& Bodies, int32 MaxHops = 8);

	/** Route to the best ground station (DSN / colony uplink). */
	COSMSIGNAL_API FCosmSignalRoute FindRouteToGround(
		FName SourceId, const TArray<FCosmSignalTerminal>& Terminals,
		const TArray<FCosmSignalBody>& Bodies, int32 MaxHops = 8);

	/** Verify the return direction of a telemetry path before accepting remote commands. */
	COSMSIGNAL_API bool HasCommandChannel(
		const FCosmSignalRoute& Route, const TArray<FCosmSignalTerminal>& Terminals,
		const TArray<FCosmSignalBody>& Bodies);

	/**
	 * Batch route variant: builds the N x N link matrix once and routes every
	 * source index.  Used by the swarm stress path so 96 sources do not each
	 * rebuild the same matrix.
	 */
	COSMSIGNAL_API void FindRoutesToGround(
		const TArray<int32>& SourceIndices,
		const TArray<FCosmSignalTerminal>& Terminals,
		const TArray<FCosmSignalBody>& Bodies, int32 MaxHops,
		TArray<FCosmSignalRoute>& OutRoutes);

	/**
	 * Index of the connected route hop with the lowest data rate (the
	 * bottleneck). Returns false for a disconnected/empty route.
	 */
	COSMSIGNAL_API bool FindBottleneckLink(
		const FCosmSignalRoute& Route, int32& OutLinkIndex);

	/**
	 * Allocate shared link capacity among concurrent data flows (SIG-T13).
	 *
	 * Every route hop consumes capacity of its directed terminal pair
	 * (Path[i] -> Path[i+1]) equal to Links[i].DataRateBps. Higher Priority
	 * classes are served first; within a class bandwidth is split as weighted
	 * max-min fair sharing, capped by DemandBps when positive. OutAllocations
	 * has one entry per input flow in the same order; invalid routes and
	 * zero-weight flows receive 0. The sum of grants on any directed hop never
	 * exceeds that hop's raw capacity.
	 */
	COSMSIGNAL_API void AllocateSharedBandwidth(
		const TArray<FCosmSignalFlow>& Flows,
		TArray<FCosmSignalAllocation>& OutAllocations);

	/**
	 * Deterministic game-scale rain rate (mm/h, 0..80) for automatic weather
	 * (SIG-T19). Bodies without an atmosphere are still ignored by the caller.
	 */
	COSMSIGNAL_API double WeatherRainRateMmPerHour(FName BodyName, double UniverseSec);

	/**
	 * Effective-rate multiplier for the optional high-fidelity model (SIG-T20):
	 * (1 - protocol overhead) × retransmission factor × 0.5 for relay routes
	 * when half-duplex relays are enabled. Defaults return 1.0.
	 */
	COSMSIGNAL_API double ModeledRateFactor(
		const FCosmSignalRoute& Route, const FCosmSignalModelOptions& Options);

	/** Scale a connected route's link and route data rates by ModeledRateFactor. */
	COSMSIGNAL_API void ApplyModelToRoute(
		FCosmSignalRoute& Route, const FCosmSignalModelOptions& Options);

	/** Human-readable one-line link description (diagnostics/HUD). */
	COSMSIGNAL_API FString DescribeLink(
		FName From, FName To, const FCosmSignalLink& Link);

	COSMSIGNAL_API FCosmAntennaSpec MakeAntenna(
		FName Band, double FrequencyHz, double TxPowerW,
		double TxGainDbi, double RxGainDbi, double BandwidthHz,
		double RequiredSnrDb, bool bCanRelay, double MaxRangeM);
}
