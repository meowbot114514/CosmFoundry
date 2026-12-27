#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "CosmTileTypes.h"
#include "CosmOrbitalTypes.h"
#include "CosmColonyViewPawn.generated.h"

enum class ECosmColonyLayer : uint8 { Nature, Districts, Minerals, Supply, Logistics };

class ACosmPlanetActor;
class ACosmConstructionSite;
class UBuildingDefinition;
class UCameraComponent;
class UPointLightComponent;
class UProceduralMeshComponent;
class UCosmColonySubsystem;

/**
 * Dedicated 3D colony view. It owns its own orbit camera and a world-space
 * district overlay; normal flight never shows this overlay. The planet is the
 * real ACosmPlanetActor, viewed from a separate camera, so the colony screen
 * is an independent 3D scene rather than a 2D map.
 */
UCLASS()
class COSMFOUNDRY_API ACosmColonyViewPawn : public APawn
{
	GENERATED_BODY()

public:
	ACosmColonyViewPawn();

	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	void Setup(
		ACosmPlanetActor* InPlanet,
		UCosmColonySubsystem* InColony,
		const FCosmBodyHandle& InBody,
		const FVector& InFocusDir);

	void RotateBy(float DeltaX, float DeltaY);
	void ZoomBy(float Steps);
	/** Demo/navigation: point the orbit camera at a planet-local direction. */
	void SetViewDirection(const FVector& LocalDir);
	/** Demo/navigation: set camera altitude above the surface. */
	void SetViewDistance(double InDistanceM);
	/** True when the selected district belongs to a colony. */
	bool HasSelectedColony() const;
	/** Point the orbit camera at the selected colony's centroid. */
	bool FocusSelectedColony();
	/** Put the camera over a district at a controllable altitude. */
	bool FocusDistrict(const FCosmTileId& Tile, bool bInitialView = false);
	/** Return from district close-up to the whole-planet orbit. */
	void FocusPlanetOverview();
	bool IsDistrictFocus() const { return bDistrictFocus; }

	/** Planet-view building catalog placement. */
	bool BeginBuildingPlacement(FName BuildingId);
	void CancelBuildingPlacement();
	bool IsPlacingBuilding() const { return bPlacingBuilding; }
	FName GetPlacementBuildingId() const { return PlacementBuildingId; }
	/** Demo/QA: place a stock building inside the focused district without mouse. */
	bool PlaceBuildingInFocusedDistrict(
		FName BuildingId, float YawOffsetDeg = 0.0f,
		float RadiusFraction = 0.0f);
	bool SelectAtScreen(APlayerController* PC);
	void SetSelectedTile(const FCosmTileId& Tile);
	void SetRouteMode(bool bEnabled);
	void ClearRoutePath();
	bool ConfirmRoute(FString& OutError);
	void RebuildOverlay();
	ECosmColonyLayer GetLayer() const { return Layer; }
	void SetLayer(ECosmColonyLayer InLayer, FName ResourceId);

	ACosmPlanetActor* GetPlanet() const { return Planet.Get(); }
	UCosmColonySubsystem* GetColony() const { return Colony.Get(); }
	const FCosmBodyHandle& GetBodyHandle() const { return BodyHandle; }
	const FCosmTileId& GetSelectedTile() const { return SelectedTile; }
	bool IsRouteMode() const { return bRouteMode; }
	const TArray<FCosmTileId>& GetRoutePath() const { return RoutePath; }
	const FString& GetStatus() const { return Status; }
	void SetStatus(const FString& InStatus) { Status = InStatus; }
	double GetDistanceM() const
	{
		return bDistrictFocus ? DistrictDistanceM : DistanceM;
	}

private:
	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UCameraComponent> Camera;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UPointLightComponent> FillLight;

	/** Planet-wide district grid: one static mesh, one draw call. */
	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UProceduralMeshComponent> GridMesh;

	/** Claimed/surveyed/selected cells and routes; rebuilt only on state changes. */
	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UProceduralMeshComponent> StateMesh;

	TWeakObjectPtr<ACosmPlanetActor> Planet;
	TWeakObjectPtr<UCosmColonySubsystem> Colony;
	FCosmBodyHandle BodyHandle;

	FVector FocusDir = FVector(0.0, 0.0, 1.0);
	double DistanceM = 350000.0;
	double YawDeg = 0.0;
	double PitchDeg = 20.0;

	/** District close-up mode: orbit a point above the selected block. */
	bool bDistrictFocus = false;
	FVector DistrictFocusWorldCm = FVector::ZeroVector;
	FVector DistrictFocusLocalDir = FVector(0.0, 0.0, 1.0);
	double DistrictDistanceM = 4000.0;
	double DistrictYawDeg = 0.0;
	double DistrictPitchDeg = 35.0;
	double DistrictReferenceDistanceM = 4000.0;

	ECosmColonyLayer Layer = ECosmColonyLayer::Districts;
	FName LayerResource = TEXT("Metal");
	FCosmTileId SelectedTile;
	bool bRouteMode = false;
	TArray<FCosmTileId> RoutePath;
	FString Status;

	void UpdateCamera();
	FVector GetBodyCenterWorldCm() const;
	FVector GetSurfaceWorldCm(const FVector& LocalDir, double OffsetM) const;
	void AlignCameraToLocalDirection(const FVector& LocalDir);
	FVector GetCameraDirectionLocal() const;
	double GetLodLineWidthM() const;

	void BuildGridMesh();
	void RebuildGridMesh(double LineWidthM);
	void RebuildStateMesh();
	void AddCellOutline(
		TArray<FVector>& Vertices,
		TArray<int32>& Triangles,
		TArray<FVector>& Normals,
		TArray<FLinearColor>& Colors,
		int32 CellIndex,
		const FLinearColor& Color,
		double WidthScale,
		bool bAddSpokes);
	void AddDirectionQuad(
		TArray<FVector>& Vertices,
		TArray<int32>& Triangles,
		TArray<FVector>& Normals,
		TArray<FLinearColor>& Colors,
		const FVector& A,
		const FVector& B,
		double WidthNorm,
		const FLinearColor& Color);

	void AppendRouteTile(const FCosmTileId& Tile);

	/** Per-cell radius multiplier (terrain height + overlay offset). */
	TArray<double> CellOverlayScale;
	double GridLineWidthM = 700.0;
	bool bGridMeshBuilt = false;
	float StateRefreshTimer = 5.0f;
	/** Full-planet altitude used to normalize zoom-dependent look speed. */
	double ReferenceDistanceM = 2500000.0;

	/** Building placement mode. */
	bool bPlacingBuilding = false;
	FName PlacementBuildingId;
	FCosmTileId PlacementTile;
	FCosmTileAttributes PlacementAttributes;
	FVector PlacementRelM = FVector::ZeroVector;
	bool bPlacementValid = false;
	FString PlacementError;
	UPROPERTY(Transient)
	TObjectPtr<UBuildingDefinition> PlacementDefinition;
	UPROPERTY(Transient)
	TObjectPtr<ACosmConstructionSite> PlacementGhost;

	/** Isolate industrial costs from the stock templates shared by sandbox and prefab kits. */
	UBuildingDefinition* ResolvePlacementDefinition(FName BuildingId);
	bool TracePlacement(
		APlayerController* PC, FCosmTileId& OutTile,
		FCosmTileAttributes& OutAttributes, FVector& OutRelM,
		FString& OutError);
	bool UpdateBuildingPreview();
	bool ConfirmBuildingPlacement(APlayerController* PC);
	bool CommitBuildingPlacement(
		UBuildingDefinition* Definition, const FCosmTileId& Tile,
		const FCosmTileAttributes& Attributes, const FVector& RelM);
};