#pragma once

#include "CoreMinimal.h"
#include "CosmTerrainSampler.h"
#include "CosmHexGrid.h"
#include "CosmTileRuleset.h"
#include "CosmEcologyField.h"
#include "UObject/StrongObjectPtr.h"

enum class ECosmLabPass : uint8 { Quick, Fine, Full };
enum class ECosmLabLayer : uint8 { Natural, Height, Slope, Structure, Heat, Water, Biome, Rainfall, Hydrology, Biomass };

struct FCosmLabStats
{
	double LowM = DBL_MAX, HighM = -DBL_MAX;
	double Ocean = 0.0;
	double SlopeBins[4] = {};
	double MaxSlopeDeg = 0.0;
	FVector Steepest = FVector::ForwardVector;
	FVector Launch = FVector::ZeroVector;
	int32 Sites = 0;
	double ForestFraction = 0.0;
	double WetlandFraction = 0.0;
	double RiverFraction = 0.0;
};

/** A job owns a separate immutable sampler, never a reference into the live world. */
struct FCosmPlanetPreview
{
	TStrongObjectPtr<UPlanetDefinition> Planet;
	TStrongObjectPtr<UCosmNoiseTerrainSampler> Sampler;
	TStrongObjectPtr<UCosmHexGrid> Grid;
	TStrongObjectPtr<UCosmTileRuleset> Rules;
	TSharedPtr<FCosmPlanetEcologyField> Ecology;
	ECosmLabPass Pass = ECosmLabPass::Quick;
	ECosmLabLayer Layer = ECosmLabLayer::Natural;
	FVector Anchor = FVector::ForwardVector;
	double HalfSpanM = 0.0;
	/** Vertical exaggeration for the preview mesh only (data/analysis stay 1:1). */
	double ReliefExaggeration = 1.0;
	FVector Sun = FVector(1, -0.6, 0.6).GetSafeNormal();
	FCosmLabStats Stats;
	TArray<FVector> Vertices;
	TArray<FLinearColor> Colors;
	TArray<int32> Triangles;
	double Started = 0;
	double ElapsedMs = 0;
	uint64 Revision = 0;
	bool bValid = false;
	bool bFlatLight = false;

	// Old buffers are retained by the owner until this worker finishes.
	void Prepare(UPlanetDefinition* Source, const FCosmPlanetRecipe& Recipe, const FCosmPlanetPreview* Prior = nullptr);
	void Generate();
	FString Probe(const FVector& Dir) const;
	static FVector Direction(double LatDeg, double LonDeg);

private:
	struct FSample
	{
		FVector Dir;
		FVector Normal;
		double AboveSeaM;
	};
	TSharedPtr<TArray<FSample>> Samples;
	bool bRecolor = false;
	bool SampleEcology(const FVector& Dir, FCosmEcologySample& Out) const;
	FLinearColor Shade(const FSample& Sample) const;
	void Analyze();
	bool District(const FVector& Dir, double& MeanSlopeDeg, double& AreaM2) const;
};
