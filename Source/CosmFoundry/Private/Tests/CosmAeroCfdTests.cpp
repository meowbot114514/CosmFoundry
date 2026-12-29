#include "CosmAeroCfd.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAeroCfdReferenceTest, "CosmFoundry.AeroLab.CfdReference",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmAeroCfdReferenceTest::RunTest(const FString&)
{
	using namespace CosmAeroLab;
	const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Tools/AeroReferenceData/cfd"));
	const TArray<FCfdDataset> Sets = LoadCfdDatasets(Dir);
	if (!TestTrue(TEXT("Loaded at least two CFD reference datasets"), Sets.Num() >= 2)) { return false; }

	int32 M2Index = INDEX_NONE, M03Index = INDEX_NONE;
	for (int32 I = 0; I < Sets.Num(); ++I)
	{
		const FCfdDataset& D = Sets[I];
		if (!TestTrue(FString::Printf(TEXT("Dataset %s valid"), *D.Case), D.bValid && !D.Case.IsEmpty())) { continue; }
		TestEqual(TEXT("Shape cylinder2d"), D.Shape, FString(TEXT("cylinder2d")));
		TestTrue(TEXT("Field grid valid"), D.Field.IsValid());
		TestTrue(TEXT("Surface samples >= 64"), D.Surface.Num() >= 64);
		TestTrue(TEXT("Contours present"), D.Contours.Num() >= 3);
		for (const FCfdContour& C : D.Contours)
		{
			TestTrue(TEXT("Contour has polyline"), C.Polylines.Num() >= 1);
			for (const TArray<FVector2D>& Poly : C.Polylines)
			{
				for (const FVector2D& P : Poly)
				{
					if (!TestTrue(TEXT("Contour point inside field bounds"),
						P.X >= D.Field.XMin - 0.1 && P.X <= D.Field.XMax + 0.1 && P.Y >= D.Field.YMin - 0.1 && P.Y <= D.Field.YMax + 0.1))
					{
						return false;
					}
				}
			}
		}
		TestTrue(TEXT("Cutline samples"), D.Cutline.Num() >= 16);
		TestTrue(TEXT("Convergence samples"), D.Convergence.Num() >= 2);
		TestTrue(TEXT("Finite field samples"), [&D]()
		{
			int32 Finite = 0;
			for (double V : D.Field.Mach) { Finite += FMath::IsFinite(V) ? 1 : 0; }
			return Finite > D.Field.Nx * D.Field.Ny / 2;
		}());
		TestTrue(TEXT("Body cells masked as NaN"), [&D]()
		{
			int32 Masked = 0;
			for (double V : D.Field.Mach) { Masked += FMath::IsFinite(V) ? 0 : 1; }
			return Masked > 0;
		}());
		if (D.Case == TEXT("cylinder_m2")) { M2Index = I; }
		if (D.Case == TEXT("cylinder_m03")) { M03Index = I; }
	}
	if (!TestTrue(TEXT("Contains cylinder_m2 and cylinder_m03"), M2Index != INDEX_NONE && M03Index != INDEX_NONE)) { return false; }
	TestTrue(TEXT("M2 dataset Mach"), FMath::IsNearlyEqual(Sets[M2Index].Mach, 2.0, 1.e-6));
	TestTrue(TEXT("M2 Cp max > 1.0"), Sets[M2Index].CpMax > 1.0);
	TestTrue(TEXT("M2 Cp min < 0"), Sets[M2Index].CpMin < 0.0);
	TestTrue(TEXT("M2 field Mach exceeds freestream"), Sets[M2Index].FieldMachMax > 2.0);
	TestTrue(TEXT("M2 CD finite positive"), Sets[M2Index].FinalCd > 0.5 && Sets[M2Index].FinalCd < 3.0);
	TestTrue(TEXT("M2 iterations"), Sets[M2Index].Iterations >= 1000);
	TestTrue(TEXT("M03 dataset Mach"), FMath::IsNearlyEqual(Sets[M03Index].Mach, 0.3, 1.e-6));
	TestTrue(TEXT("M03 Cp min < -0.5"), Sets[M03Index].CpMin < -0.5);
	TestTrue(TEXT("M03 field Mach max < 1"), Sets[M03Index].FieldMachMax < 1.0);

	// Nearest-Mach selection and sorted output.
	TestEqual(TEXT("Nearest Mach 1.9 -> M2"), SelectCfdNearestMach(Sets, 1.9), M2Index);
	TestEqual(TEXT("Nearest Mach 0.4 -> M03"), SelectCfdNearestMach(Sets, 0.4), M03Index);
	TestTrue(TEXT("Sorted by Mach ascending"), Sets[0].Mach <= Sets[1].Mach);
	const TArray<FCfdDataset> Empty = LoadCfdDatasets(Dir / TEXT("__missing_dir__"));
	TestEqual(TEXT("Missing dir yields no datasets"), Empty.Num(), 0);
	TestEqual(TEXT("Nearest of empty set"), SelectCfdNearestMach(Empty, 1.0), INDEX_NONE);
	FCfdDataset Bad;
	TestFalse(TEXT("Missing file rejected"), LoadCfdDatasetFile(Dir / TEXT("__missing__.cfd.json"), Bad));
	TestTrue(TEXT("Fallback directory exists"), FPaths::DirectoryExists(FindCfdDir()));
	return true;
}
