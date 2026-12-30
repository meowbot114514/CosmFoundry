#pragma once

#include "CoreMinimal.h"
#include "CosmPlanetGeography.h"
#include "CosmPlanetRecipe.h"
#include "UObject/StrongObjectPtr.h"

/** Painter fitting mode. Primary/secondary target labels differ per world type. */
enum class ECosmPainterKind : uint8
{
	Earth, // 1 = Land, 2 = Ocean
	Moon   // 1 = Maria, 2 = Highland
};

/**
 * Painted target map in equirectangular space. Labels are 0 (unpainted),
 * 1 (Earth: Land / Moon: Maria), 2 (Earth: Ocean / Moon: Highland) or
 * 3 (Earth: Mountain / Moon: Crater / basin relief target).
 */
struct FCosmPainterTarget
{
	static constexpr int32 DefaultWidth = 360;
	static constexpr int32 DefaultHeight = 180;

	int32 Width = DefaultWidth;
	int32 Height = DefaultHeight;
	TArray<uint8> Labels;

	void Reset(int32 InWidth = DefaultWidth, int32 InHeight = DefaultHeight);
	void Clear();
	uint8 LabelAt(const FVector& Dir) const;
	/** Stamps an angular cap around CenterDir. */
	void Paint(const FVector& CenterDir, double RadiusDeg, uint8 Label);
};

struct FCosmPainterTargetStats
{
	int32 Samples = 0;
	int32 Painted = 0;
	int32 Primary = 0;
	int32 Secondary = 0;
	int32 Relief = 0;
	double PrimaryFraction = 0.0;
	double SecondaryFraction = 0.0;
	double ReliefFraction = 0.0;
	double UnpaintedFraction = 1.0;
	double PrimaryShareOfPainted = 0.0;
	/** Earth: ocean cover from painted samples. Defaults to 0.7 / 0.32 definitions below. */
	double SuggestedOceanFraction = 0.7;
	double SuggestedMaria = 0.32;
	bool HasBothLabels() const { return Primary > 0 && Secondary > 0; }
};

/** Area-weighted (Fibonacci) target statistics. */
FCosmPainterTargetStats MeasurePainterTarget(const FCosmPainterTarget& Target, int32 SampleCount = 4096);

/**
 * Classifies one imported image pixel into a painter target label (0..3).
 * Unpainted (0): alpha < 128 or near-black. Earth: blue-dominant = Ocean (2);
 * warm orange/brown or light neutral gray = Mountain (3); other opaque colours
 * = Land (1). Moon: dark low-saturation or blue-dominant = Maria (1);
 * purple/red/orange = Crater (3); other opaque colours = Highland (2).
 */
uint8 ClassifyPainterPixel(const FColor& Pixel, ECosmPainterKind Kind);

/**
 * Resamples an equirectangular image (row 0 = +90 deg latitude, column 0 =
 * -180 deg longitude, any size, bilinear with alpha-weighted colour) into a
 * 360x180 painter target. Transparent or black source pixels stay unpainted.
 */
bool ImportPainterImagePixels(TArrayView64<const FColor> Pixels, int32 SrcWidth, int32 SrcHeight,
	ECosmPainterKind Kind, FCosmPainterTarget& OutTarget, FString* OutError = nullptr);

/** Decodes a PNG/JPG/BMP/TGA file with ImageWrapper and imports it as a target. */
bool ImportPainterImageFile(const FString& Path, ECosmPainterKind Kind,
	FCosmPainterTarget& OutTarget, FString& OutError);

struct FCosmPainterCandidate
{
	int32 LandSeed = 0;        // Earth only; Moon leaves it untouched.
	int32 CoastSeed = 0;       // Earth: Coast / Moon: Maria seed.
	double OceanFraction = 0.7; // Earth only.
	double Maria = 0.32;        // Moon only.
	double Score = 0.0;        // Balanced accuracy over painted samples, 0..1.
	double Accuracy = 0.0;     // Raw accuracy over painted samples, 0..1.
};

struct FCosmPainterFitOptions
{
	/** Number of seed candidates evaluated (plus one baseline). */
	int32 CandidateCount = 1500;
	/** Area-uniform directions used for scoring and quantiles. */
	int32 SampleCount = 4096;
	/** 0 derives a deterministic seed from the painted labels. */
	int32 SearchSeed = 0;
	int32 KeepTop = 8;
};

/**
 * Pre-created geography objects used by parallel workers. UObjects must be
 * created on the game thread, so the UI allocates these before launching a
 * background fit job. Each worker owns exactly one geography object.
 */
struct FCosmPainterFitWorkers
{
	TArray<TStrongObjectPtr<UCosmPlanetGeography>> Geos;
	/** Shared foundation for relief-only re-evaluations; allocated on the game thread. */
	TStrongObjectPtr<UCosmPlanetGeography> Foundation;
	int32 Num() const { return Geos.Num(); }
};

int32 DefaultPainterFitWorkerCount();
/** Call on the game thread only. */
void AllocatePainterFitWorkers(FCosmPainterFitWorkers& Workers, int32 Count);

struct FCosmPainterFitResult
{
	ECosmPainterKind Kind = ECosmPainterKind::Earth;
	TArray<FCosmPainterCandidate> Candidates;
	FString Error;
	int32 Evaluated = 0;
	int32 SampleCount = 0;
	int32 PaintedSampleCount = 0;
	double ElapsedMs = 0.0;
	double SuggestedOceanFraction = 0.7;
	double SuggestedMaria = 0.32;
	bool bValid = false;
};

/**
 * Fits v2 seeds to the painted target. For Earth the search alternates
 * LandSeed -> CoastSeed -> LandSeed while holding OceanFraction at the painted
 * cover. For Moon each CoastSeed picks the Maria threshold that matches the
 * painted primary share, then scores the spatial pattern.
 *
 * Progress(Done, Total) may be invoked from worker threads.
 */
FCosmPainterFitResult FitPainterSeeds(
	const FCosmPlanetRecipe& BaseRecipe,
	ECosmPainterKind Kind,
	const FCosmPainterTarget& Target,
	const FCosmPainterFitOptions& Options,
	FCosmPainterFitWorkers* Workers = nullptr,
	TFunction<void(int32, int32)> Progress = {});

/** Applies a candidate to a copy of Base. Other fields stay untouched. */
FCosmPlanetRecipe ApplyPainterCandidate(
	const FCosmPlanetRecipe& Base,
	ECosmPainterKind Kind,
	const FCosmPainterCandidate& Candidate);

/** Stage-2 relief candidate: seed offsets inside the land/highland painted by stage 1. */
struct FCosmPainterReliefCandidate
{
	int32 RangeSeed = 0;   // Earth ranges / Moon basins
	int32 HillSeed = 0;    // Earth hills / Moon medium craters
	int32 DetailSeed = 0;  // Moon small craters (Earth leaves DetailSeed untouched)
	double Score = 0.0;    // Balanced accuracy at the best separating elevation threshold.
	double Accuracy = 0.0;
};

struct FCosmPainterReliefOptions
{
	int32 CandidateCount = 750;
	int32 SampleCount = 4096;
	int32 SearchSeed = 0;
	int32 KeepTop = 8;
	/** Actual body radius/sea datum; lunar crater relief depends on RadiusMeters. */
	double RadiusMeters = 2000000.0;
	double SeaLevelMeters = 0.0;
	double BaseTemperatureC = 22.0;
};

struct FCosmPainterReliefResult
{
	ECosmPainterKind Kind = ECosmPainterKind::Earth;
	TArray<FCosmPainterReliefCandidate> Candidates;
	FString Error;
	int32 Evaluated = 0;
	int32 PositiveSamples = 0;
	int32 NegativeSamples = 0;
	double ElapsedMs = 0.0;
	/** True when the target contains label 3 (relief brush strokes). */
	bool bRequested = false;
	bool bValid = false;
};

/**
 * Fits relief seeds after a base candidate has been applied. Earth separates
 * painted Mountain (3) from land (1) by elevation; Moon separates painted
 * Crater (3, lower) from highland (2, higher). Scores are balanced accuracy
 * after picking the best elevation threshold for each candidate. Foundation
 * plates/sea threshold are reused through UCosmPlanetGeography::InitializeReliefFrom.
 */
FCosmPainterReliefResult FitPainterRelief(
	const FCosmPlanetRecipe& BaseRecipe,
	ECosmPainterKind Kind,
	const FCosmPainterTarget& Target,
	const FCosmPainterReliefOptions& Options,
	FCosmPainterFitWorkers* Workers = nullptr,
	TFunction<void(int32, int32)> Progress = {});

/** Applies relief seeds to a copy of Base; other fields stay untouched. */
FCosmPlanetRecipe ApplyPainterRelief(
	const FCosmPlanetRecipe& Base,
	ECosmPainterKind Kind,
	const FCosmPainterReliefCandidate& Candidate);
