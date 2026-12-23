#pragma once

#include "CoreMinimal.h"
#include "CosmTypes.h"

class AVessel;
class UCosmOrbitSubsystem;

/**
 * Porkchop plot: departure epoch x time-of-flight grid for two bodies orbiting
 * the same parent (Phase 7). The colour/optimization metric is ONE clearly
 * defined quantity: TotalDeltaVMps = departure escape burn from the vessel's
 * current parking orbit around the origin + tangential periapsis capture burn
 * at the target's stock parking orbit (two-body patched estimate).
 *
 * Compute() checks a cancel predicate and a wall-clock timeout between cells and
 * returns a partial grid with bCancelled=true when interrupted.
 */
namespace CosmPorkchop
{
	struct FOptions
	{
		/** Departure search window relative to now. */
		double StartOffsetSec = 0.0;
		double DepartureSpanSec = 360.0 * 86400.0;
		/** Time-of-flight range as a multiple of the Hohmann transfer time. */
		double TofMinFactor = 0.5;
		double TofMaxFactor = 2.0;
		int32 DepartureSamples = 32;
		int32 TofSamples = 14;
		bool bLongWay = false;
		/** Wall-clock budget; 0/negative = no timeout. Exceeding it cancels the grid. */
		double MaxComputeMs = 500.0;
	};

	struct FCell
	{
		int32 DepIndex = 0;
		int32 TofIndex = 0;
		double DepartureSec = 0.0;
		double ArrivalSec = 0.0;
		double TofSec = 0.0;
		double DepartureDeltaVMps = 0.0;
		double ArrivalDeltaVMps = 0.0;
		double TotalDeltaVMps = 0.0;
		double DepartureVInfMps = 0.0;
		double ArrivalVInfMps = 0.0;
		bool bValid = false;
	};

	struct FGrid
	{
		bool bValid = false;
		bool bCancelled = false;
		FString Error;
		FCosmBodyHandle CenterBody;
		FCosmBodyHandle OriginBody;
		FCosmBodyHandle TargetBody;
		double NowSec = 0.0;
		double RefTofSec = 0.0;
		double DepartureStartSec = 0.0;
		double DepartureEndSec = 0.0;
		double TofStartSec = 0.0;
		double TofEndSec = 0.0;
		int32 DepartureSamples = 0;
		int32 TofSamples = 0;
		int32 ComputedCells = 0;
		int32 ValidCells = 0;
		double ComputeMs = 0.0;
		double BestTotalDeltaVMps = 0.0;
		int32 BestDepIndex = -1;
		int32 BestTofIndex = -1;
		double BestDepartureSec = 0.0;
		double BestArrivalSec = 0.0;
		double BestTofSec = 0.0;
		/** Row-major: DepIndex * TofSamples + TofIndex. */
		TArray<FCell> Cells;
		FString ObjectiveLabel;
		FString ModelAssumption;

		const FCell* CellAt(int32 DepIndex, int32 TofIndex) const
		{
			if (DepIndex < 0 || TofIndex < 0 || DepIndex >= DepartureSamples || TofIndex >= TofSamples)
			{
				return nullptr;
			}
			const int32 Index = DepIndex * TofSamples + TofIndex;
			return Cells.IsValidIndex(Index) ? &Cells[Index] : nullptr;
		}
	};

	/**
	 * Compute the departure/TOF grid for a vessel in a parking orbit around the
	 * origin body targeting a sibling body. Returns bValid=false with Error for
	 * unsupported setups (local moon target, vessel not in origin parking orbit).
	 */
	FGrid Compute(const UCosmOrbitSubsystem& Orbit, const AVessel& Vessel, FCosmBodyHandle TargetHandle,
		const FOptions& Options = FOptions(), TFunction<bool()> ShouldCancel = TFunction<bool()>());

	inline FString DefaultObjectiveLabel()
	{
		return FString(TEXT("TOTAL dV (m/s) = departure escape burn + tangential capture burn at target parking orbit"));
	}
} // namespace CosmPorkchop
