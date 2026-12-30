#pragma once
#include "CoreMinimal.h"

namespace CosmAeroLab
{
/** One wall point of an offline SU2 surface solution (normalized by body diameter). */
struct FCfdSurfaceSample
{
	double ThetaDeg = 0.0;
	double XOverD = 0.0, YOverD = 0.0;
	double Cp = 0.0, Mach = 0.0;
};

/** Regular Cartesian field grid (x/D, y/D) sampled from the SU2 volume mesh. NaN marks the body. */
struct FCfdFieldGrid
{
	int32 Nx = 0, Ny = 0;
	double XMin = -2.0, XMax = 2.5, YMin = -2.0, YMax = 2.0;
	TArray<double> Mach, Cp;
	bool IsValid() const { return Nx >= 2 && Ny >= 2 && Mach.Num() == Nx * Ny && Cp.Num() == Nx * Ny; }
};

struct FCfdContour
{
	double Level = 0.0;
	bool bMajor = false;
	TArray<TArray<FVector2D>> Polylines;
};

/** Compact offline CFD reference dataset loaded from *.cfd.json (visualization only). */
struct FCfdDataset
{
	bool bValid = false;
	FString Case, Title, Shape, Solver, Scheme, Provenance, Notes, SourceFile;
	double Mach = 0.0, AlphaDeg = 0.0, Reynolds = 0.0;
	double FinalCd = 0.0, FinalCl = 0.0;
	double CpMin = 0.0, CpMax = 0.0, FieldMachMin = 0.0, FieldMachMax = 0.0;
	double RefDiameterM = 1.0, RadiusM = 0.5;
	int32 MeshCells = 0, Iterations = 0;
	FCfdFieldGrid Field;
	TArray<FCfdContour> Contours;
	TArray<FCfdSurfaceSample> Surface;
	TArray<FVector2D> Cutline;      // x/D, Mach along horizontal cut
	TArray<FVector2D> Convergence;  // iteration, CD
	double BodyRadiusOverD() const { return RefDiameterM > 0.0 ? RadiusM / RefDiameterM : 0.5; }
};

/** Search order: Saved/AeroLab/Cfd, then Tools/AeroReferenceData/cfd. */
FString FindCfdDir();
/** Load all valid *.cfd.json datasets from OptionalDir (or FindCfdDir when empty), sorted by Mach. */
TArray<FCfdDataset> LoadCfdDatasets(const FString& OptionalDir = FString());
/** Index of the dataset whose Mach is closest to TargetMach, or INDEX_NONE when empty. */
int32 SelectCfdNearestMach(const TArray<FCfdDataset>& Sets, double TargetMach);
/** Parse one .cfd.json file; exposed for tests. */
bool LoadCfdDatasetFile(const FString& File, FCfdDataset& Out);
}
