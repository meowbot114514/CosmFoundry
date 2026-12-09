#include "CosmHexGrid.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

namespace
{
	constexpr int32 TestFrequency = 16;
	constexpr double TestRadiusM = 2000000.0;

	int32 CountPentagons(const UCosmHexGrid& Grid)
	{
		int32 Count = 0;
		for (int32 CellIndex = 0; CellIndex < Grid.GetCellCount(); ++CellIndex)
		{
			if (Grid.GetCornerCount(CellIndex) == 5)
			{
				++Count;
			}
		}
		return Count;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmHexGridStabilityTest,
	"CosmFoundry.Colony.HexGrid.Stability",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmHexGridStabilityTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	UCosmHexGrid* A = NewObject<UCosmHexGrid>();
	A->Build(TestFrequency);
	UCosmHexGrid* B = NewObject<UCosmHexGrid>();
	B->Build(TestFrequency);

	if (!TestTrue(TEXT("Grid built"), A->IsBuilt() && B->IsBuilt()))
	{
		return false;
	}

	const int32 ExpectedCells = 10 * TestFrequency * TestFrequency + 2;
	TestEqual(TEXT("Cell count"), A->GetCellCount(), ExpectedCells);
	TestEqual(TEXT("Same cell count"), B->GetCellCount(), ExpectedCells);
	TestEqual(TEXT("Frequency stored"), A->GetFrequency(), TestFrequency);

	int32 Mismatches = 0;
	for (int32 CellIndex = 0; CellIndex < A->GetCellCount(); ++CellIndex)
	{
		if (!A->GetCenterDir(CellIndex).Equals(B->GetCenterDir(CellIndex), 1.0e-12))
		{
			++Mismatches;
			continue;
		}
		if (A->GetCornerCount(CellIndex) != B->GetCornerCount(CellIndex))
		{
			++Mismatches;
			continue;
		}
		for (int32 Slot = 0; Slot < A->GetNeighborCount(CellIndex); ++Slot)
		{
			if (A->GetNeighbor(CellIndex, Slot) != B->GetNeighbor(CellIndex, Slot))
			{
				++Mismatches;
				break;
			}
		}
	}
	TestEqual(TEXT("Rebuild is deterministic"), Mismatches, 0);

	TestEqual(TEXT("Pentagon count"), CountPentagons(*A), 12);

	TestEqual(TEXT("Foundry-1 frequency"), UCosmHexGrid::ComputeFrequency(2000000.0, 38000.0), 64);
	TestEqual(TEXT("Ceria frequency"), UCosmHexGrid::ComputeFrequency(1300000.0, 38000.0), 42);
	TestEqual(TEXT("Ember frequency"), UCosmHexGrid::ComputeFrequency(900000.0, 38000.0), 29);
	TestEqual(TEXT("Dustmoon frequency"), UCosmHexGrid::ComputeFrequency(600000.0, 38000.0), 19);
	TestEqual(TEXT("Vesper frequency"), UCosmHexGrid::ComputeFrequency(350000.0, 38000.0), 11);

	double AreaSum = 0.0;
	for (int32 CellIndex = 0; CellIndex < A->GetCellCount(); ++CellIndex)
	{
		AreaSum += A->GetAreaM2(CellIndex, TestRadiusM);
	}
	const double SphereArea = 4.0 * PI * TestRadiusM * TestRadiusM;
	TestTrue(TEXT("Cell areas cover the sphere"),
		FMath::Abs(AreaSum - SphereArea) / SphereArea < 0.005);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmHexGridNeighborsTest,
	"CosmFoundry.Colony.HexGrid.Neighbors",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmHexGridNeighborsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	UCosmHexGrid* Grid = NewObject<UCosmHexGrid>();
	Grid->Build(TestFrequency);
	if (!TestTrue(TEXT("Grid built"), Grid->IsBuilt()))
	{
		return false;
	}

	int32 BadCounts = 0;
	int32 Asymmetric = 0;
	int32 SelfLinks = 0;
	for (int32 CellIndex = 0; CellIndex < Grid->GetCellCount(); ++CellIndex)
	{
		const int32 CornerCount = Grid->GetCornerCount(CellIndex);
		const int32 NeighborCount = Grid->GetNeighborCount(CellIndex);
		if (CornerCount != NeighborCount || (CornerCount != 5 && CornerCount != 6))
		{
			++BadCounts;
		}
		for (int32 Slot = 0; Slot < NeighborCount; ++Slot)
		{
			const int32 Neighbor = Grid->GetNeighbor(CellIndex, Slot);
			if (Neighbor == CellIndex || Neighbor == INDEX_NONE)
			{
				++SelfLinks;
				continue;
			}
			bool bBackLink = false;
			for (int32 BackSlot = 0; BackSlot < Grid->GetNeighborCount(Neighbor); ++BackSlot)
			{
				if (Grid->GetNeighbor(Neighbor, BackSlot) == CellIndex)
				{
					bBackLink = true;
					break;
				}
			}
			Asymmetric += bBackLink ? 0 : 1;
		}
	}

	TestEqual(TEXT("Neighbor count matches polygon edges"), BadCounts, 0);
	TestEqual(TEXT("Neighbors are symmetric"), Asymmetric, 0);
	TestEqual(TEXT("No self links"), SelfLinks, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmHexGridLookupTest,
	"CosmFoundry.Colony.HexGrid.Lookup",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmHexGridLookupTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	UCosmHexGrid* Grid = NewObject<UCosmHexGrid>();
	Grid->Build(TestFrequency);
	if (!TestTrue(TEXT("Grid built"), Grid->IsBuilt()))
	{
		return false;
	}

	int32 CenterMismatches = 0;
	for (int32 CellIndex = 0; CellIndex < Grid->GetCellCount(); ++CellIndex)
	{
		if (Grid->FindCellAtDir(Grid->GetCenterDir(CellIndex)) != CellIndex)
		{
			++CenterMismatches;
		}
	}
	TestEqual(TEXT("Center lookup returns its own cell"), CenterMismatches, 0);

	FRandomStream Stream(20261207);
	int32 RandomMismatches = 0;
	for (int32 Sample = 0; Sample < 512; ++Sample)
	{
		const FVector Dir = FVector(
			Stream.FRandRange(-1.0, 1.0),
			Stream.FRandRange(-1.0, 1.0),
			Stream.FRandRange(-1.0, 1.0)).GetSafeNormal();
		if (Dir.IsNearlyZero())
		{
			continue;
		}

		int32 BruteForce = INDEX_NONE;
		double BestDot = -2.0;
		for (int32 CellIndex = 0; CellIndex < Grid->GetCellCount(); ++CellIndex)
		{
			const double Dot = FVector::DotProduct(Grid->GetCenterDir(CellIndex), Dir);
			if (Dot > BestDot)
			{
				BestDot = Dot;
				BruteForce = CellIndex;
			}
		}
		if (Grid->FindCellAtDir(Dir) != BruteForce)
		{
			++RandomMismatches;
		}
	}
	TestEqual(TEXT("Bucket lookup matches brute force"), RandomMismatches, 0);

	int32 CornerMismatches = 0;
	for (int32 CellIndex = 0; CellIndex < Grid->GetCellCount(); ++CellIndex)
	{
		TArray<FVector> Corners;
		Grid->CopyCorners(CellIndex, Corners);
		for (const FVector& Corner : Corners)
		{
			const int32 Found = Grid->FindCellAtDir(Corner);
			bool bSelfOrNeighbor = Found == CellIndex;
			for (int32 Slot = 0; !bSelfOrNeighbor && Slot < Grid->GetNeighborCount(CellIndex); ++Slot)
			{
				bSelfOrNeighbor = Grid->GetNeighbor(CellIndex, Slot) == Found;
			}
			if (!bSelfOrNeighbor)
			{
				++CornerMismatches;
			}
		}
	}
	TestEqual(TEXT("Corner lookup hits self or neighbor"), CornerMismatches, 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS