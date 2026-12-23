#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "CosmPlanetTypes.h"
#include "CosmGlobalSurfaceMap.generated.h"

class ACosmPlanetActor;
class UCosmPlanetGeography;
class UCosmHexGrid;

/** One coarse hexagonal cell of the complete planet map. */
USTRUCT(BlueprintType)
struct FCosmHexCell
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Hex")
	FString Name;

	UPROPERTY(BlueprintReadOnly, Category = "Hex")
	FVector Center = FVector(0.0, 0.0, 1.0);

	UPROPERTY(BlueprintReadOnly, Category = "Hex")
	TArray<FVector> Corners;

	UPROPERTY(BlueprintReadOnly, Category = "Hex")
	bool bWater = false;

	UPROPERTY(BlueprintReadOnly, Category = "Hex")
	double HeightM = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Hex")
	FLinearColor Color = FLinearColor(0.5f, 0.5f, 0.5f, 1.0f);
};

/**
 * One named landmark on the complete planet surface map.
 * Tile coordinates use the same cube-sphere large-tile grid as the ground map
 * and the session handoff, so a landmark can be mapped back to a ground tile.
 */
USTRUCT(BlueprintType)
struct FCosmSurfaceLandmark
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Landmark")
	FString Name;

	/** Planet-local unit direction. */
	UPROPERTY(BlueprintReadOnly, Category = "Landmark")
	FVector Direction = FVector(0.0, 0.0, 1.0);

	UPROPERTY(BlueprintReadOnly, Category = "Landmark")
	int32 TileFace = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Landmark")
	int32 TileLevel = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Landmark")
	int32 TileX = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Landmark")
	int32 TileY = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Landmark")
	double ElevationM = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Landmark")
	FString TileName;

	/** Nearest hexagonal cell of the complete hex map. */
	UPROPERTY(BlueprintReadOnly, Category = "Landmark")
	int32 HexCellIndex = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "Landmark")
	FString HexCellName;
};

/**
 * Complete coarse surface map of one planet.
 *
 * The map is generated BEFORE the orbit-view exterior (the cube-sphere shell):
 * every shell vertex reads its height, land/water flag and biome color from
 * this map instead of sampling the geography independently. This guarantees
 * that the planet seen from orbit is the same map used for the ground tile
 * landmarks and the handoff records.
 *
 * Resolution matches the shell (512/face for the home world, 64/face for the
 * other bodies). The high-resolution ground tile remains a local overlay; this
 * map is the complete planet-scale source of truth.
 */
UCLASS()
class COSMPLANETARY_API UCosmGlobalSurfaceMap : public UObject
{
	GENERATED_BODY()

public:
	/** Build all six faces; returns false on missing planet/sampler. */
	bool Build(ACosmPlanetActor* InPlanet, int32 InFaceResolution);

	/**
	 * New pipeline: coarse hexagonal cells for the complete planet, then a
	 * detailed landform mesh inside each land cell, then the orbit shell reads
	 * the finished hex mesh. Returns false on missing planet/sampler.
	 */
	bool BuildHex(ACosmPlanetActor* InPlanet, int32 Frequency);

	/**
	 * Asset-backed variant: load a pre-baked planet asset from
	 * Content/CosmPlanetAssets (or Saved/CosmPlanetAssets) when present, and
	 * only generate+save it when missing. This removes the per-run procedural
	 * planet build from normal launches.
	 */
	bool BuildHexCached(ACosmPlanetActor* InPlanet, int32 Frequency);

	bool IsFromBakedAsset() const { return bLoadedFromBakedAsset; }
	const FString& GetBakeAssetPath() const { return BakeAssetPath; }

	bool IsReady() const { return bReady; }
	bool HasHexMesh() const { return HexMeshDirs.Num() > 0 && HexMeshTriangles.Num() > 0; }
	int32 GetHexFrequency() const { return HexFrequency; }
	int32 GetHexCellCount() const { return HexCells.Num(); }

	/** Nearest cell of the complete hex map. */
	FString FindHexCellNameAtDir(const FVector& Direction) const;
	int32 FindHexCellIndexAtDir(const FVector& Direction) const;

	/** Shared geometry for map cells and colony districts. */
	UCosmHexGrid* GetHexGrid() const { return HexGrid; }

	const TArray<FVector>& GetHexMeshDirs() const { return HexMeshDirs; }
	const TArray<float>& GetHexMeshHeightsM() const { return HexMeshHeightsM; }
	FLinearColor GetHexWeights(int32 I) const { return HexWeights[I].ReinterpretAsLinear(); }
	FLinearColor GetGridWeights(uint8 Face, int32 X, int32 Y) const { return GridWeights[IndexOf(Face, X, Y)].ReinterpretAsLinear(); }
	const TArray<FLinearColor>& GetHexMeshColors() const { return HexMeshColors; }
	const TArray<int32>& GetHexMeshTriangles() const { return HexMeshTriangles; }

	int32 GetFaceResolution() const { return FaceResolution; }
	int32 GetVertexCount() const { return HeightsM.Num(); }

	/** Render height in meters (water clamped to sea level) at a shell vertex. */
	float GetHeightMeters(uint8 Face, int32 IX, int32 IY) const;
	FLinearColor GetColor(uint8 Face, int32 IX, int32 IY) const;
	bool IsWaterVertex(uint8 Face, int32 IX, int32 IY) const;

	/** Map a direction to its complete-map landmark tile. */
	FCosmSurfaceLandmark MakeLandmark(const FString& Name, const FVector& Direction) const;

	/** Register a landmark (launch site, colony, etc.) on the complete map. */
	void AddLandmark(const FString& Name, const FVector& Direction);

	const TArray<FCosmSurfaceLandmark>& GetLandmarks() const { return Landmarks; }

private:
	int32 IndexOf(uint8 Face, int32 IX, int32 IY) const
	{
		const int32 VC = FaceResolution + 1;
		return (static_cast<int32>(Face) * VC + IY) * VC + IX;
	}

	UPROPERTY(Transient)
	TObjectPtr<ACosmPlanetActor> PlanetActor;

	UPROPERTY(Transient)
	TObjectPtr<UCosmHexGrid> HexGrid;

	int32 FaceResolution = 0;
	TArray<float> HeightsM;
	TArray<FLinearColor> Colors;
	TArray<FColor> GridWeights;
	TArray<uint8> WaterFlags;
	TArray<FCosmHexCell> HexCells;
	TArray<FVector> HexMeshDirs;
	TArray<float> HexMeshHeightsM;
	TArray<FLinearColor> HexMeshColors;
	TArray<FColor> HexWeights;
	TArray<int32> HexMeshTriangles;
	int32 HexFrequency = 0;
	TArray<FCosmSurfaceLandmark> Landmarks;
	bool bReady = false;
	bool bLoadedFromBakedAsset = false;
	FString BakeAssetPath;

	bool LoadHexAsset(ACosmPlanetActor* InPlanet, int32 Frequency);
	bool SaveHexAsset(ACosmPlanetActor* InPlanet, int32 Frequency);
};
