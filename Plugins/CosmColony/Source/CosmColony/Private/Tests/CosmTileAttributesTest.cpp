#include "CosmTileAttributes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmColonySubsystem.h"
#include "CosmHexGrid.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetTypes.h"
#include "CosmTileRuleset.h"
#include "CosmTerrainSampler.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/Crc.h"
#include "Misc/ScopeExit.h"

namespace
{
	ACosmPlanetActor* SpawnTileAttributesTestPlanet(UWorld& World, UPlanetDefinition*& OutDefinition)
	{
		UPlanetDefinition* Definition = NewObject<UPlanetDefinition>(&World);
		Definition->DisplayName = FText::FromString(TEXT("TileTest"));
		Definition->RadiusMeters = 2000000.0;
		Definition->SeaLevelMeters = 0.0;
		Definition->bHasOcean = false;
		Definition->BaseTemperatureC = 20.0;
		Definition->ColonyTileSpanM = 38000.0;

		UBiomeDefinition* Biome = NewObject<UBiomeDefinition>(Definition);
		Biome->BiomeId = TEXT("test_biome");
		Biome->ClimateWindow.TempMinC = -1000.0;
		Biome->ClimateWindow.TempMaxC = 1000.0;
		Biome->ClimateWindow.MoistureMin = 0.0;
		Biome->ClimateWindow.MoistureMax = 1.0;
		Biome->ClimateWindow.AltitudeMinM = -1.0e7;
		Biome->ClimateWindow.AltitudeMaxM = 1.0e7;
		Definition->Biomes.Add(Biome);

		ACosmPlanetActor* Planet = World.SpawnActor<ACosmPlanetActor>();
		if (Planet)
		{
			Planet->FarShell = nullptr;
			Planet->InitWithDefinition(Definition);
		}
		OutDefinition = Definition;
		return Planet;
	}

	UWorld* CreateTestWorld()
	{
		return UWorld::CreateWorld(EWorldType::Game, false);
	}

	bool AttributesEqual(const FCosmTileAttributes& A, const FCosmTileAttributes& B)
	{
		if (A.Id != B.Id
			|| A.BiomeId != B.BiomeId
			|| A.Terrain != B.Terrain
			|| A.GeneratorVersion != B.GeneratorVersion
			|| !A.CenterDir.Equals(B.CenterDir, 0.0)
			|| A.SpanM != B.SpanM
			|| A.AreaM2 != B.AreaM2
			|| A.MeanHeightM != B.MeanHeightM
			|| A.TempC != B.TempC
			|| A.Moisture != B.Moisture
			|| A.BuildableFraction != B.BuildableFraction
			|| A.Habitability != B.Habitability
			|| A.Deposits.Num() != B.Deposits.Num())
		{
			return false;
		}
		for (int32 Index = 0; Index < A.Deposits.Num(); ++Index)
		{
			if (A.Deposits[Index].ResourceId != B.Deposits[Index].ResourceId
				|| A.Deposits[Index].ReserveUnits != B.Deposits[Index].ReserveUnits
				|| A.Deposits[Index].Grade != B.Deposits[Index].Grade)
			{
				return false;
			}
		}
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmTileAttributesDeterministicTest,
	"CosmFoundry.Colony.TileAttributes.Deterministic",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmTileAttributesDeterministicTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	UWorld* World = CreateTestWorld();
	if (!TestNotNull(TEXT("Test world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	UPlanetDefinition* Definition = nullptr;
	ACosmPlanetActor* Planet = SpawnTileAttributesTestPlanet(*World, Definition);
	if (!TestNotNull(TEXT("Planet actor"), Planet) || !TestNotNull(TEXT("Sampler"), Planet->GetSampler()))
	{
		return false;
	}

	UCosmColonySubsystem* Colony = World->GetSubsystem<UCosmColonySubsystem>();
	UCosmHexGrid* Grid = Colony ? Colony->GetGrid(Planet) : nullptr;
	if (!TestNotNull(TEXT("Colony subsystem"), Colony)
		|| !TestNotNull(TEXT("Grid"), Grid) || !TestTrue(TEXT("Grid built"), Grid->IsBuilt()))
	{
		return false;
	}

	UCosmTileRuleset* Ruleset = UCosmTileRuleset::CreateStock(GetTransientPackage());
	const int32 SampleCells[] = { 0, 17, 123, 999, 4096, Grid->GetCellCount() - 1 };
	for (const int32 CellIndex : SampleCells)
	{
		if (CellIndex < 0 || CellIndex >= Grid->GetCellCount())
		{
			continue;
		}

		FCosmTileAttributes First;
		FCosmTileAttributes Second;
		if (!TestTrue(TEXT("First evaluation"), CosmEvaluateTileAttributes(*Planet, *Grid, CellIndex, *Ruleset, First))
			|| !TestTrue(TEXT("Second evaluation"), CosmEvaluateTileAttributes(*Planet, *Grid, CellIndex, *Ruleset, Second)))
		{
			continue;
		}
		TestTrue(TEXT("Attributes are deterministic"), AttributesEqual(First, Second));
		TestTrue(TEXT("Cell has area"), First.AreaM2 > 0.0);
		TestTrue(TEXT("Cell has span"), First.SpanM > 0.0);
		TestTrue(TEXT("Buildable in range"), First.BuildableFraction >= 0.0 && First.BuildableFraction <= 1.0);
		TestTrue(TEXT("Habitability in range"), First.Habitability >= 0.0 && First.Habitability <= 1.0);

		FCosmTileAttributes Cached;
		if (TestTrue(TEXT("Subsystem evaluation"), Colony->GetTileAttributes(Planet, CellIndex, Cached)))
		{
			TestTrue(TEXT("Subsystem matches direct evaluation"), AttributesEqual(First, Cached));
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmTileAttributesBiomeTest,
	"CosmFoundry.Colony.TileAttributes.Biome",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmTileAttributesBiomeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	UWorld* World = CreateTestWorld();
	if (!TestNotNull(TEXT("Test world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	UPlanetDefinition* Definition = nullptr;
	ACosmPlanetActor* Planet = SpawnTileAttributesTestPlanet(*World, Definition);
	if (!TestNotNull(TEXT("Planet actor"), Planet) || !TestNotNull(TEXT("Definition"), Definition))
	{
		return false;
	}

	UCosmColonySubsystem* Colony = World->GetSubsystem<UCosmColonySubsystem>();
	UCosmHexGrid* Grid = Colony ? Colony->GetGrid(Planet) : nullptr;
	UCosmTileRuleset* Ruleset = UCosmTileRuleset::CreateStock(GetTransientPackage());
	if (!TestNotNull(TEXT("Colony subsystem"), Colony)
		|| !TestNotNull(TEXT("Grid"), Grid) || !TestNotNull(TEXT("Ruleset"), Ruleset))
	{
		return false;
	}

	int32 Checked = 0;
	for (int32 CellIndex = 0; CellIndex < Grid->GetCellCount() && Checked < 8; CellIndex += 4093)
	{
		FCosmTileAttributes Attributes;
		if (!CosmEvaluateTileAttributes(*Planet, *Grid, CellIndex, *Ruleset, Attributes))
		{
			continue;
		}
		const UBiomeDefinition* Expected = Definition->SelectBiome(
			Attributes.TempC, Attributes.Moisture,
			Attributes.MeanHeightM - Definition->SeaLevelMeters);
		TestTrue(TEXT("Biome matches climate selection"),
			Expected && Expected->BiomeId == Attributes.BiomeId);
		++Checked;
	}
	TestTrue(TEXT("Checked at least one tile"), Checked > 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmTileTerrainReadOnlyTest,
	"CosmFoundry.Colony.TerrainReadOnly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmTileTerrainReadOnlyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	UWorld* World = CreateTestWorld();
	if (!TestNotNull(TEXT("Test world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	UPlanetDefinition* Definition = nullptr;
	ACosmPlanetActor* Planet = SpawnTileAttributesTestPlanet(*World, Definition);
	if (!TestNotNull(TEXT("Planet actor"), Planet) || !TestNotNull(TEXT("Sampler"), Planet->GetSampler()))
	{
		return false;
	}

	UCosmColonySubsystem* Colony = World->GetSubsystem<UCosmColonySubsystem>();
	UCosmHexGrid* Grid = Colony ? Colony->GetGrid(Planet) : nullptr;
	UCosmTileRuleset* Ruleset = UCosmTileRuleset::CreateStock(GetTransientPackage());
	if (!TestNotNull(TEXT("Colony subsystem"), Colony)
		|| !TestNotNull(TEXT("Grid"), Grid) || !TestNotNull(TEXT("Ruleset"), Ruleset))
	{
		return false;
	}

	auto SampleHeightCrc = [Planet]()
	{
		FRandomStream Stream(77123);
		TArray<double> Heights;
		Heights.Reserve(256);
		for (int32 Index = 0; Index < 256; ++Index)
		{
			const FVector Dir = FVector(
				Stream.FRandRange(-1.0, 1.0),
				Stream.FRandRange(-1.0, 1.0),
				Stream.FRandRange(-1.0, 1.0)).GetSafeNormal();
			Heights.Add(Planet->GetSampler()->GetHeightMeters(Dir));
		}
		return FCrc::MemCrc32(Heights.GetData(), Heights.Num() * sizeof(double));
	};

	const uint32 Before = SampleHeightCrc();
	for (int32 CellIndex = 0; CellIndex < 32; ++CellIndex)
	{
		FCosmTileAttributes Attributes;
		CosmEvaluateTileAttributes(*Planet, *Grid, CellIndex, *Ruleset, Attributes);
	}
	const uint32 After = SampleHeightCrc();

	TestEqual(TEXT("Terrain sampling unchanged by colony tile evaluation"), After, Before);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
