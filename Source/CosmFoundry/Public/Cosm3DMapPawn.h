#pragma once

#include "CoreMinimal.h"
#include "CosmMapPick.h"
#include "GameFramework/Pawn.h"
#include "CosmOrbitalTypes.h"
#include "Cosm3DMapPawn.generated.h"

class UCosmMapLineComponent;
class FCosmMapOrbitCache;
class UCameraComponent;
class USceneComponent;
class UStaticMeshComponent;
class UDirectionalLightComponent;
class APlayerController;
class AVessel;
class ACosmPlanetActor;

/** What the map camera is currently centred on. */
enum class ECosmMapFocusKind : uint8
{
	Body,
	Vessel,
	SwarmRecord
};

struct FCosmMapVesselMarker
{
	FVector2D Screen = FVector2D::ZeroVector;
	TWeakObjectPtr<AVessel> Vessel;
	FName RecordId;
};

/** Screen-space geometry of the KSP-style six-handle maneuver gizmo. */
struct FCosmManeuverHandleScreen
{
	bool bValid = false;
	FVector NodeWorldCm = FVector::ZeroVector;
	FVector HandleWorldCm[6] = {};
	FVector2D Center = FVector2D::ZeroVector;
	FVector2D Handle[6] = {};
	/** Normalized screen direction pointing outward from the node along each handle. */
	FVector2D AxisDir[6] = {};
	double MpsPerPixel = 0.0;
	double HandleLengthM = 0.0;
};

/**
 * Interactive 3D orbital map (M).
 *
 * This pawn is possessed only in map mode. It is a free orbit camera around
 * the focused body in a scaled 3D replica of the system:
 *   - orbit outlines and signal routes with fixed screen-space widths
 *   - body markers, labels and foreground vessel markers
 *   - vessel trajectory + Pe/Ap markers
 *   - ecliptic reference grid at system scale
 *
 * Controls (handled by ACosmPlayerController):
 *   LMB/RMB drag  rotate camera (selected with [ / ] or the LOOK button)
 *   Wheel         zoom
 *   LMB click     vessel menu / body menu / orbit node (drag is ruled out first)
 *   TAB           cycle focus
 *   R             refit view
 *   M             close map
 *
 * Universe positions are scaled by MapScale (1e-5) into map space; the map is
 * anchored 50 km above the player's last world position. Simulation data comes
 * from UCosmOrbitSubsystem, so the map is purely a presentation layer.
 */
UCLASS()
class COSMFOUNDRY_API ACosm3DMapPawn : public APawn
{
	GENERATED_BODY()

public:
	ACosm3DMapPawn();
	friend class FCosmRenderedMapOrbitControlsTest;

	virtual void Tick(float DeltaSeconds) override;

	void OpenMap(APawn* InReturnPawn, const FVector& InAnchorWorldCm);
	void CloseMap();
	bool IsMapActive() const { return bMapActive; }

	/** Focus a registered body (transfer planner / external navigation). */
	void SetFocusBody(const FCosmBodyHandle& Handle);
	/** Focus the camera on a live vessel; the camera keeps following it. */
	void SetFocusVessel(AVessel* Vessel);
	bool IsFocusVessel() const
	{
		return FocusKind == ECosmMapFocusKind::Vessel || FocusKind == ECosmMapFocusKind::SwarmRecord;
	}
	ECosmMapFocusKind GetFocusKind() const { return FocusKind; }
	AVessel* GetFocusVessel() const;
	FString GetFocusLabel() const;
	FVector GetFocusMapPosCm() const { return FocusMapPos(); }
	double GetOrbitDistanceCm() const { return OrbitDistanceCm; }
	FName GetFocusSwarmRecordId() const { return FocusSwarmRecordId; }
	/** Adaptive orbit polyline segments for the current camera pose. */
	int32 GetAdaptiveOrbitSegments(const FOrbitalElements& Elements, double SurfaceRadiusM,
		int32 MinSegments = 48, int32 MaxSegments = 512,
		FCosmBodyHandle ParentHandle = FCosmBodyHandle()) const;
	/** True while a map-scale detailed planet shell is active for this body. */
	bool IsPlanetPreviewActive(const FCosmBodyHandle& Body) const;
	int32 GetPlanetPreviewCount() const { return MapPreviewPlanets.Num(); }
	void RotateBy(float DeltaX, float DeltaY);
	void ZoomBy(float Steps);
	void CycleFocus(int32 Direction);
	void PanPixels(FVector2D Delta);
	void SmoothFocus(TFunctionRef<void()> Change);
	bool PreviousFocus();
	void CenterOnMapPoint(FVector PositionCm);
	void CollectMapPicks(APlayerController& PC, FVector2D Mouse, TArray<FCosmMapPick>& Out) const;
	void RefitView();
	void SetSignalLinksVisible(bool bVisible) { bShowSignalLinks = bVisible; }
	bool AreSignalLinksVisible() const { return bShowSignalLinks; }
	/** Fit the camera to the controlled vessel's live orbit (node planning). */
	void FrameVesselOrbit();

	/** Screen positions shared by the foreground marker pass and vessel picking. */
	void GetVesselMarkers(const APlayerController& PC, TArray<FCosmMapVesselMarker>& OutMarkers) const;
	void GetVesselMarkersAtCursor(APlayerController& PC, TArray<FCosmMapVesselMarker>& OutMarkers) const;
	void SelectVessel(AVessel* Vessel);
	bool IsVesselOrbitSelected(const AVessel& Vessel) const;
	/** Hit-test any data-only orbit polyline; returns the owning record. */
	FName HitTestSwarmOrbitAtScreen(APlayerController* PC) const;
	/** Select a data-only satellite and focus its current map position. */
	void FocusSwarmRecord(FName Id);
	void ClearSelectedSwarm();
	FName GetSelectedSwarmId() const { return SelectedSwarmId; }
	void SetShowAllSwarmOrbits(bool bShow) { bShowAllSwarmOrbits = bShow; }
	bool AreAllSwarmOrbitsShown() const { return bShowAllSwarmOrbits; }
	FCosmBodyHandle HitTestBodyAtScreen(APlayerController* PC);

	/** KSP-style node gizmo: screen projection + per-pixel sensitivity of the selected node's six handles. */
	bool GetManeuverHandleScreen(APlayerController* PC, FCosmManeuverHandleScreen& Out) const;
	bool HitTestManeuverHandleAtScreen(APlayerController* PC, int32& OutHandleIndex,
		FVector2D& OutHandleScreen, FVector2D& OutAxisScreenDir, double& OutMpsPerPixel) const;
	/** Hit-test the selected node's center hub; dragging it along the orbit scrubs T+/T-. */
	bool HitTestManeuverTimeHandleAtScreen(APlayerController* PC, FVector2D& OutCenter) const;
	/**
	 * Nearest time on a stage's base orbit to an arbitrary screen position.
	 * ReferenceTimeSec keeps the revolution continuous while scrubbing and
	 * the result is clamped to [MinTimeSec, MaxTimeSec].
	 */
	bool FindManeuverStageTimeAtScreen(
		APlayerController* PC, int32 StageIndex, const FVector2D& ScreenPos,
		double ReferenceTimeSec, double MinTimeSec, double MaxTimeSec,
		double& OutTimeSec, double* OutDistPx = nullptr) const;
	void SetHoveredManeuverHandle(int32 HandleIndex) { HoveredManeuverHandle = HandleIndex; }
	int32 GetHoveredManeuverHandle() const { return HoveredManeuverHandle; }
	void SetHoveredManeuverTimeHandle(bool bHovered) { bHoveredManeuverTimeHandle = bHovered; }
	bool IsManeuverTimeHandleHovered() const { return bHoveredManeuverTimeHandle; }

	FCosmBodyHandle GetFocusHandle() const { return FocusHandle; }
	APawn* GetReturnPawn() const { return ReturnPawn.Get(); }

	/** Project a universe position through this map's camera to screen space. */
	bool ProjectUniverseToScreen(
		const FVector& UniPosM, FVector2D& OutScreen) const;

	/** True when a body-local surface direction faces the map camera. */
	bool IsSurfaceDirectionVisible(
		const FCosmBodyInfo& Body, const FVector& Dir,
		double MinDot = 0.05) const;

	/** True when a solid body sphere blocks this universe point from the map camera. */
	bool IsUniversePointOccluded(const FVector& UniPosM) const;

	/** Uni meters -> map cm scale: 1e-5 means 1e8 m becomes 1e5 cm (1 km). */
	UPROPERTY(EditAnywhere, Category = "Map")
	double MapScale = 1.0e-5;

	UPROPERTY(EditAnywhere, Category = "Map")
	float RotateSensitivity = 0.65f;

	UPROPERTY(EditAnywhere, Category = "Map")
	float ZoomStepFactor = 1.35f;

	UPROPERTY(EditAnywhere, Category = "Map")
	double MinDistanceCm = 1000.0;

	UPROPERTY(EditAnywhere, Category = "Map")
	double MaxDistanceCm = 3.0e8;

	UPROPERTY(EditAnywhere, Category = "Map")
	int32 OrbitSegments = 160;

	/** Lifetime for transient debug primitives. Kept just over one frame so
	 *  the current frame is visible but old copies never echo after a camera
	 *  or floating-origin shift. Updated from Tick. */
	float MapDrawLifeTime = 0.02f;

protected:
	void RefreshBodies();
	void UpdateCamera();
	void DrawMap();

	void DrawBodies();
	float GetMapLineThickness() const;
	void DrawVesselOrbits();
	void DrawSwarmOrbits();
	void DrawSignalLinks();
	void DrawTransferCandidates();
	void DrawTransferPlan();
	void DrawManeuverNode();
	void DrawVizOverlays();
	/**
	 * Shared actual / predicted orbit decorations: apsides, post-escape
	 * resultant orbit, body encounters (flyby / capture) and closest approach
	 * to the navigation target.
	 */
	void DrawOrbitDetails(
		UWorld* World,
		const FOrbitalElements& Elements,
		bool bBound,
		const FVector& StateRelPosM,
		const FVector& StateRelVelMps,
		double StartTimeSec,
		const FCosmBodyInfo& Parent,
		const FColor& Color,
		float LabelScale,
		const FString& Prefix);

	/** Clone the real planet shell into map scale (no mesh duplication). */
	void UpdatePlanetPreviews();
	void RestorePlanetPreviews();

	/** Solid, true-scale body spheres (occlude orbit lines like real geometry). */
	void UpdateBodySpheres();
	double GetFocusRadiusCm() const;
	double GetMinCameraDistanceCm() const;

	/** Hide/show planet shells, the seamless surface patch and vessels while the
	 *  map overlay is open, leaving a clean starfield background. */
	void SetWorldVisualsHidden(bool bHideVisuals);

	FVector BodyMapPos(const FCosmBodyInfo& Body) const;
	FVector FocusMapPos() const;
	const FCosmBodyInfo* FindBody(const FCosmBodyHandle& Handle) const;
	FString FormatKm(double Meters) const;
	float GetMapPointSize() const;
	/** True when a solid body sphere covers this map-space segment. */
	bool IsMapSegmentOccluded(
		const FVector& StartWorldCm, const FVector& EndWorldCm) const;
	/** Draw a map line with a constant screen-space pixel width. */
	void DrawMapLine(
		UWorld* World,
		const FVector& Start,
		const FVector& End,
		const FColor& Color,
		float PixelWidth,
		bool bIgnoreOcclusion = false) const;
	/** Radius used by the solid body spheres / hit test, clamped so the star
	 *  or a focused planet cannot cover the entire map and hide the orbits. */
	double GetMapBodyRadiusCm(const FCosmBodyInfo& Body) const;

	UPROPERTY(VisibleAnywhere, Category = "Map")
	TObjectPtr<USceneComponent> SceneRoot;

	UPROPERTY(VisibleAnywhere, Category = "Map")
	TObjectPtr<UCameraComponent> Camera;

	/** Map-only key/fill lights for the solid body spheres (diffuse only, no camera light). */
	UPROPERTY(VisibleAnywhere, Category = "Map")
	TObjectPtr<UDirectionalLightComponent> KeyLight;

	UPROPERTY(VisibleAnywhere, Category = "Map")
	TObjectPtr<UDirectionalLightComponent> FillLight;

	UPROPERTY(VisibleAnywhere, Category = "Map")
	TObjectPtr<UCosmMapLineComponent> LiveOrbitLines;

	UPROPERTY(VisibleAnywhere, Category = "Map")
	TObjectPtr<UCosmMapLineComponent> SignalRouteLines;
	double LastSignalRouteRefreshSec = -1.0;

	/** Parent-local background orbits move with their body without rebuilding. */
	UPROPERTY(Transient)
	TMap<int32, TObjectPtr<UCosmMapLineComponent>> SwarmBodyOrbitLines;
	uint64 LastSwarmOrbitRevision = MAX_uint64;
	int32 LastSwarmOrbitZoomTier = MIN_int32;
	double LastSwarmOrbitScale = 0.0;
	FName SelectedSwarmId;
	TWeakObjectPtr<AVessel> SelectedVessel;
	bool bShowAllSwarmOrbits = true;

	TArray<FCosmBodyInfo> Bodies;

	UPROPERTY(Transient)
	TMap<int32, TObjectPtr<UStaticMeshComponent>> BodySphereComponents;

	FCosmBodyHandle FocusHandle;
	ECosmMapFocusKind FocusKind = ECosmMapFocusKind::Body;
	TWeakObjectPtr<AVessel> FocusVessel;
	FName FocusSwarmRecordId;
	TArray<TWeakObjectPtr<ACosmPlanetActor>> MapPreviewPlanets;
	TWeakObjectPtr<APawn> ReturnPawn;
	TArray<TWeakObjectPtr<AActor>> HiddenMapActors;

	FVector RootWorldCm = FVector::ZeroVector;
	FVector RootBodyUniM = FVector::ZeroVector;
	/** World origin at the time RootWorldCm was last shifted. Updates only on
	 *  an actual origin rebase; the frame-drag motion must not translate the
	 *  map, or every transient debug line leaves a visible echo. */
	FIntVector LastWorldOriginCm = FIntVector::ZeroValue;
	FRotator ViewRotation = FRotator(-55.0f, 0.0f, 0.0f);
	struct FViewBookmark
	{
		FCosmBodyHandle Body;
		TWeakObjectPtr<AVessel> Vessel;
		FName Record;
		FRotator Rotation;
		FVector Pan;
		double Distance;
	};
	TArray<FViewBookmark> FocusHistory;
	FVector PanCm = FVector::ZeroVector;
	FVector BlendFrom = FVector::ZeroVector;
	double BlendTime = 0.0;
	double ZoomTargetCm = 0.0;
	struct FPickOrbit
	{
		FOrbitalElements Elements;
		FCosmMapPick Source;
		double EarliestSec = 0.0;
	};
	// Lifetime is exactly one map visit, even when the pawn itself is reused.
	TSharedPtr<FCosmMapOrbitCache> OrbitCache;
	TArray<FPickOrbit> PickOrbits;
	TArray<FCosmMapPick> PickEvents;
	void RegisterOrbit(const FOrbitalElements& Elements, const FCosmBodyInfo& Parent, AVessel* Vessel,
		int32 Stage, double StartSec, FColor Color);
	void RegisterEvent(FVector Position, FString Name, double TimeSec, FColor Color, double AltitudeM, double WarpLeadSec = 0.0);
	double OrbitDistanceCm = 2.0e6;
	double SystemRadiusCm = 1.0e6;
	bool bMapActive = false;
	bool bShowSignalLinks = true;
	int32 HoveredManeuverHandle = -1;
	bool bHoveredManeuverTimeHandle = false;
};
