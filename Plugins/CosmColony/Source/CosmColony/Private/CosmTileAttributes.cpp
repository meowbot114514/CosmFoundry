#include "CosmTileAttributes.h"

#include "CosmHexGrid.h"
#include "CosmNoise.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetTypes.h"
#include "CosmTerrainSampler.h"
#include "CosmTileRuleset.h"
#include "Misc/Crc.h"

namespace
{
	constexpr int32 TileGeneratorVersion = 1;
}

int32 CosmGetPlanetSeed(const ACosmPlanetActor& Planet)
{
	const UPlanetDefinition* Definition = Planet.GetPlanetDefinition();
	if (!Definition)
	{
		return 0;
	}
	if (Definition->Shape)
	{
		return static_cast<int32>(Definition->Shape->BaseSeed & 0x7fffffff);
	}
	return static_cast<int32>(FCrc::StrCrc32(*Definition->DisplayName.ToString()) & 0x7fffffff);
}

bool CosmEvaluateTileAttributes(
	const ACosmPlanetActor& Planet,
	const UCosmHexGrid& Grid,
	int32 CellIndex,
	const UCosmTileRuleset& Ruleset,
	FCosmTileAttributes& Out)
{
	Out = FCosmTileAttributes();

	const UPlanetDefinition* Definition = Planet.GetPlanetDefinition();
	const UCosmTerrainSampler* Sampler = Planet.GetSampler();
	if (!Definition || !Sampler || !Grid.IsBuilt())
	{
		return false;
	}

	FCosmTileTerrainSample Terrain;
	if (!CosmSampleTileTerrain(
		*Definition, *Sampler, Planet.GetGeography(), Grid, CellIndex, Terrain))
	{
		return false;
	}

	Out.Id.Frequency = Grid.GetFrequency();
	Out.Id.CellIndex = CellIndex;
	Out.CenterDir = Terrain.CenterDir;
	Out.SpanM = Terrain.SpanM;
	Out.AreaM2 = Terrain.AreaM2;
	Out.MeanHeightM = Terrain.MeanHeightM;
	Out.MinHeightM = Terrain.MinHeightM;
	Out.MaxHeightM = Terrain.MaxHeightM;
	Out.MeanSlopeDeg = Terrain.MeanSlopeDeg;
	Out.TempC = Terrain.TempC;
	Out.Moisture = Terrain.Moisture;
	Out.BiomeId = Terrain.BiomeId;

	FCosmTileContext Context;
	Context.Planet = Definition;
	Context.Ruleset = &Ruleset;
	Context.Terrain = Terrain;
	Context.PlanetSeed = CosmGetPlanetSeed(Planet);

	Ruleset.Evaluate(Context, Out);
	Out.GeneratorVersion = TileGeneratorVersion;
	return true;
}