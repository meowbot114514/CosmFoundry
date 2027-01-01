#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "CosmVabGraph.h"
#include "CosmVesselAero.h"
#include "CosmOrbitalTypes.h"
#include "Widgets/SWidget.h"
#include "CosmVabSubsystem.generated.h"

class ACosmVabHangar;
class FCosmVabCatalogView;
class ACosmVabPawn;
class ACosmPlayerController;
class ACosmLocalMapActor;
class ADirectionalLight;
class AVessel;
class UPartDefinition;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UStaticMeshComponent;
class UInstancedStaticMeshComponent;
class USceneComponent;
class UVesselDefinition;
class SWidget;
namespace CosmAeroLab { struct FBaseline; }

/** One selectable instance per part, batched by visible mesh and colour. */
USTRUCT()
struct FCosmVabPreviewBatch
{
	GENERATED_BODY()

	UPROPERTY()
	TObjectPtr<UInstancedStaticMeshComponent> Mesh;

	/** Optional authored slot-0 material (multi-material hero meshes keep their other slots). */
	UPROPERTY()
	TObjectPtr<UMaterialInterface> MaterialOverride;

	FLinearColor Color;
	uint8 Style = 0;
	TArray<int32> PartIndices;
	TArray<FTransform> Transforms;
};

/** VAB transform-gizmo handle currently being dragged. */
enum class ECosmVabGizmoMode : uint8
{
	None,
	AxisX,
	AxisY,
	AxisZ,
	Yaw
};

/**
 * Runtime VAB. Owns the editable craft graph, the procedural hangar, the
 * orbit camera and the Slate screen. Entered from a possessed AVessel; the
 * vessel is hidden while the player edits a separate preview.
 */
UCLASS()
class COSMFOUNDRY_API UCosmVabSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual void Deinitialize() override;
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

	bool EnterVab(ACosmPlayerController* PC);
	ACosmPlayerController* GetPlayerController() const { return PC.Get(); }
	FCosmBodyHandle GetHomeBodyHandle() const { return HomeBodyHandle; }
	bool GetSelectedSiteLocalDir(FVector& OutLocalDir) const;
	/** VAB orbit button: false = RMB (default), true = LMB. */
	void SetLeftMouseOrbit(bool bLeft) { bLeftMouseOrbit = bLeft; }
	bool IsLeftMouseOrbit() const { return bLeftMouseOrbit; }
	bool IsEditingPart() const { return Interaction != ECosmVabInteraction::Idle || !PendingPartId.IsNone(); }
	bool IsScreenInBuildArea(const FVector2D& ScreenPos) const;
	void ExitVab(bool bApplyCraft);
	bool OpenAeroLab();
	void CloseAeroLab();
	bool IsAeroLabOpen() const { return AeroLabWidget.IsValid(); }
	bool IsInVab() const { return bInVab; }
	AVessel* GetEditingVessel() const { return SourceVessel.Get(); }
	bool IsLocalMapMode() const { return false; }

	void BuildDefaultCraft();
	void NewEmptyCraft();

	// ---- catalog -------------------------------------------------------
	/** One preview scene per world. Only the visible screen ticks its cameras. */
	TSharedPtr<FCosmVabCatalogView> AcquireCatalogView();
	const TArray<TObjectPtr<UPartDefinition>>& GetCatalog() const { return Catalog; }
	void SetFilterText(const FString& Text) { FilterText = Text; }
	void SetCategoryFilter(int32 Category) { CategoryFilter = Category; }
	int32 GetCategoryFilter() const { return CategoryFilter; }
	bool IsCatalogPartVisible(const UPartDefinition* Part) const;
	FString GetPartLine(const UPartDefinition* Part) const;
	void SetPendingPart(FName PartId);
	FName GetPendingPartId() const { return PendingPartId; }

	// ---- drag and drop -------------------------------------------------
	/** Catalog row LMB down. Starts a press that can become a drag. */
	void NotifyCatalogPressed(FName PartId);
	/** True once per catalog click that must not select a pending part. */
	bool ConsumeCatalogClick();
	bool IsCatalogDragActive() const
	{
		return Interaction == ECosmVabInteraction::CatalogDrag;
	}
	/** Human-readable state for the viewport HUD. */
	FString GetInteractionHint() const;
	/** Still available for console/test callers: place by screen ray. */
	bool DropPartAtScreen(FName PartId, const FVector2D& ScreenPos);

	// ---- selection / editing ------------------------------------------
	void SetSelectedIndex(int32 Index);
	bool ToggleSelectedBrace(int32 TargetIndex);
	int32 GetSelectedIndex() const { return SelectedIndex; }
	int32 GetSelectedStage() const;
	void SelectStage(int32 Stage);
	int32 GetHoveredIndex() const { return HoveredIndex; }
	void AttachPending(ECosmVabAttach Side);
	void AttachToPart(int32 ParentIndex, ECosmVabAttach Side, const FVector& HitWorld);
	void DeleteSelected();
	void DuplicateSelected();
	void MoveSelectedStage(int32 Delta);
	void RotateSelected(bool bYaw);
	/** Upper bound of radial/axis symmetry copies accepted by the editor. */
	static constexpr int32 MaxAxisCount = 12;
	void SetSymmetry(int32 Count)
	{
		SymmetryCount = FMath::Clamp(Count, 1, MaxAxisCount);
		if (SymmetryCount > 1) { LastAxisCount = SymmetryCount; }
	}
	int32 GetSymmetry() const { return SymmetryCount; }
	void SetSymmetryMode(ECosmVabSymmetryMode Mode);
	ECosmVabSymmetryMode GetSymmetryMode() const { return SymmetryMode; }
	/**
	 * Axis edit: while enabled, attaching a part to a side socket places the
	 * configured number of symmetric copies around the parent's stack axis.
	 */
	void SetAxisEditEnabled(bool bEnabled);
	bool IsAxisEditEnabled() const { return SymmetryMode == ECosmVabSymmetryMode::Radial && SymmetryCount > 1; }
	/** Set and enable the axis-copy count (2..MaxAxisCount). */
	void SetAxisCount(int32 Count);
	int32 GetAxisCount() const { return SymmetryCount; }
	/** Last configured count, retained while axis edit is toggled off. */
	int32 GetAxisCountSetting() const { return LastAxisCount; }
	/** Pull the selected part onto the nearest free node / craft centerline. */
	void FitSelectedToNearest();
	void AutoStage();
	void CancelPending();
	bool CancelActiveEdit();

	// ---- numeric transform / linked symmetry ----------------------------
	double GetSelectedTransformField(ECosmVabTransformField Field) const;
	FString GetTransformFieldText(ECosmVabTransformField Field) const;
	bool SetSelectedTransformField(ECosmVabTransformField Field, double Value);
	bool ApplySelectedTransformDelta(
		const FVector& DeltaLocationCm, const FRotator& DeltaRotationDeg);
	void ToggleSymmetryLink() { bLinkSymmetryEdits = !bLinkSymmetryEdits; }
	bool IsSymmetryLinkEnabled() const { return bLinkSymmetryEdits; }
	FString GetTransformLinkSummary() const;

	// ---- fairing designer ------------------------------------------------
	/** True when the selected part belongs to the configurable fairing kit. */
	bool IsSelectedFairing() const;
	void OpenFairingDesignerForSelected();
	/** Open the petal designer for a ring/barrel/nose part (also called on viewport click). */
	void OpenFairingDesigner(int32 PartIndex);
	void CloseFairingDesigner();
	bool IsFairingDesignerOpen() const { return bFairingDesignerOpen; }
	int32 GetFairingDesignerPetals() const;
	/** Apply a petal count (2/3/4/6) to every part in the selected fairing stack. */
	bool SetFairingDesignerPetals(int32 Petals);
	FString GetFairingDesignerTitle() const;
	FString GetFairingDesignerSummary() const;

	/** 3D fairing drawing mode: the floating window button starts it, the mouse then shapes the shell in the viewport. */
	bool IsFairingDrawing() const { return bFairingDrawActive; }
	bool BeginFairingDrawing();
	void EndFairingDrawing();
	/** Confirm the current ring and add the next working ring above it (or finish if closed). */
	bool ConfirmFairingDrawingRing();
	/** Remove the working/top ring from the profile. */
	bool RemoveLastFairingProfileRing();
	FString GetFairingDrawingHint() const;
	/** Screen-space pointer test set by SCosmVabScreen so viewport drawing ignores clicks on the floating window. */
	void SetPointerOverFloatingPanel(bool bOver) { bPointerOverFloatingPanel = bOver; }

	// ---- per-part editable options / custom vertical fairing profile ------
	/** True when the selected part exposes the part-options editor (fairing, leg, engine). */
	bool SelectedHasPartOptions() const;
	FString GetPartOptionsSummary() const;
	bool SelectedIsLandingLeg() const;
	double GetSelectedLegAngleDeg() const;
	bool SetSelectedLegAngleDeg(double AngleDeg);
	bool SelectedIsEngine() const;
	bool GetSelectedClosureShroud() const;
	bool SetSelectedClosureShroud(bool bEnabled);
	double GetSelectedClosureShroudLengthM() const;
	bool SetSelectedClosureShroudLengthM(double LengthM);
	/** Slider upper bound for the closure shroud: the selected engine's height (m). */
	double GetSelectedClosureShroudMaxLengthM() const;

	/**
	 * Continuous slider/text-session edit: the first mutation pushes one undo
	 * entry, later mutations update in place until EndFineEdit().
	 */
	void BeginFineEdit();
	void EndFineEdit();
	bool IsFineEditActive() const { return bFineEditActive; }

	/** Ring part that owns the vertical fairing profile (designer part or selected ring stack). */
	int32 FairingProfilePartIndex() const;
	int32 GetFairingProfileCount() const;
	int32 GetFairingProfileCursor() const;
	bool IsFairingProfileClosed() const;
	double GetFairingProfileBaseRadiusM() const;
	double GetFairingProfileBaseHeightM() const;
	FString GetFairingProfileSummary() const;
	/** Move/add rings from the 2D profile editor; heights metres above ring bottom, radius metres. */
	bool SetFairingProfileNode(int32 NodeIndex, double HeightM, double RadiusM, bool bPushUndo = true);
	int32 AddFairingProfileNode(double HeightM, double RadiusM);
	bool CloseFairingProfile(bool bPushUndo = true);
	bool ClearFairingProfile();
	/** Rings currently owned by the fairing profile part (empty reference when unavailable). */
	const TArray<FCosmFairingProfileRing>& GetFairingProfileRings() const;
	/** Slider helpers: select a ring node and read the selected ring's values. */
	void SelectFairingProfileNode(int32 NodeIndex);
	void StepFairingProfileSelection(int32 Delta);
	double GetFairingProfileCursorHeightM() const;
	double GetFairingProfileCursorRadiusM() const;
	/** Display name of the selected part (empty when none). */
	FString GetSelectedPartName() const;

	// ---- release sequence ----------------------------------------------
	const TArray<FCosmVabReleaseEvent>& GetReleaseEvents() const { return ReleaseEvents; }
	/** Move a release event to a new slot, then rebuild stages. */
	bool MoveReleaseToIndex(int32 SourcePart, int32 TargetSlot);

	// ---- connectivity --------------------------------------------------
	bool IsPartConnected(int32 Index) const;
	int32 GetConnectedPartCount() const { return ConnectedPartCount; }

	// ---- visual feedback (P0) ------------------------------------------
	int32 GetDetailPreviewBatchCount() const { return DetailMeshComponents.Num(); }
	int32 GetDetailPreviewInstanceCount() const { return DetailPreviewInstanceCount; }
	bool IsSelectionHighlightVisible() const;
	bool IsHoverHighlightVisible() const;
	int32 GetNodeMarkerCount() const;
	bool IsGhostPreviewVisible() const;
	FLinearColor GetLastGhostColor() const { return LastGhostColor; }
	const FString& GetGhostStateText() const { return GhostState; }

	// ---- 3D gizmo / snapping ------------------------------------------
	void ToggleSnap();
	bool IsSnapEnabled() const { return bSnapEnabled; }
	bool IsGizmoDragging() const { return bGizmoDragging; }
	FString GetGizmoHint() const;

	// ---- undo / save ---------------------------------------------------
	void Undo();
	void Redo();
	bool CanUndo() const { return UndoStack.Num() > 0; }
	bool CanRedo() const { return RedoStack.Num() > 0; }
	void SaveCraft();
	void LoadCraft();
	bool LoadCatalogCraft(FName DefinitionId);
	FString GetCraftName() const { return CraftName; }
	void SetCraftName(const FString& Name);

	// ---- stats / validation -------------------------------------------
	const FCosmVesselStats& GetStats() const { return Stats; }
	/** True when the current design contains a single-piece Aircraft part (runway rollout). */
	bool IsAircraftCraft() const;
	int32 GetMaxStage() const { return MaxStage; }
	int32 GetStageCount() const { return StageInfos.Num(); }
	FString GetSummary() const;
	const FCosmStaticStability& GetAeroPreview() const { return AeroPreview; }
	/** Project either marker to normalized viewport coordinates. */
	bool ProjectAeroMarker(bool bPressure, FVector2D& UV) const;
	FString GetSelectedText() const;
	FString GetStageSummary(int32 Stage) const;
	FString GetValidation() const;
	bool HasErrors() const { return !ValidationErrors.IsEmpty(); }
	FString GetStatusMessage() const;

	// ---- launch --------------------------------------------------------
	int32 GetSiteCount() const;
	FString GetSiteName(int32 Index) const;
	FString GetSiteSummary(int32 Index) const;
	FString GetSelectedSiteText() const;
	int32 GetSelectedSite() const { return SelectedSite; }
	void SetLaunchSite(int32 Index);
	void SetLaunchSiteByName(const FString& SiteName);
	/** Spawn a persistent base hangar at a site without entering the editor. */
	bool PlaceBaseHangar(const FString& SiteName);
	/**
	 * Demo base: place the shed at the nearest equatorial land point under the
	 * star (subsolar longitude), so the first view is on the day side and not
	 * on an ocean tile. Cached after the first resolve.
	 */
	bool PlaceSunlitEquatorBase();
	/** Unit vector in the home planet's local frame. Zero denotes an unset site. */
	FVector CaptureSiteDirection() const;
	void RestoreSiteDirection(const FVector& Direction);
	bool GetBasePadWorld(
		FVector& OutLoc, FVector& OutUp, FVector& OutForward) const;
	bool HasHangar() const { return Hangar != nullptr; }
	ACosmVabHangar* GetHangar() const { return Hangar; }
	/** QA/diagnostics: number of base light components in the current hangar. */
	int32 GetHangarLightCount() const;
	/** Pin a persistent shed to the current SOI body frame. */
	void AnchorHangarToBody(ACosmVabHangar* InHangar);
	void StartLaunch();
	void SetEnforceColonyLaunchParts(bool bEnable) { bEnforceColonyLaunchParts = bEnable; }
	bool IsEnforceColonyLaunchPartsEnabled() const { return bEnforceColonyLaunchParts; }
	double ComputeLaunchPartsCost() const;
	void FundIndustrialProject();
	bool RestoreIndustrialProject();
	FString IndustrialBill() const;
	/** True when the pad district can supply the craft's Parts from unreserved stock. */
	bool GetLaunchPadPartsStatus(double& OutRequired, double& OutAvailable, FString& OutError) const;
	bool IsLaunching() const { return bLaunching; }
	FString GetLaunchStatus() const;
	void ToggleFreeCamera();
	bool IsFreeCamera() const;
	FString GetPerformanceText() const;

	// ---- input / UI ----------------------------------------------------
	void HandleClick();
	void Zoom(float Steps);
	void UpdateHover();
	void CreateUI();
	void RemoveUI();
	void Notify(const FString& Message, bool bError = false);

private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FCosmVabLargeCraftPreviewTest;
	friend class FCosmPerfSpecial;
	friend class FCosmVabTransformPanelTest;
	friend class FCosmVabEditorPlayTest;
	friend class FCosmAeroLabView;
	friend class FCosmVabFairingDesignerTest;
	friend class FCosmVabPartEditingTest;
	friend class FCosmVabFreeRadialAxisTest;
#endif
	// ---- owned runtime objects ----------------------------------------
	UPROPERTY()
	TObjectPtr<ACosmPlayerController> PC;

	UPROPERTY()
	TObjectPtr<AVessel> SourceVessel;

	/** New AVessel spawned on the pad by LAUNCH; the source vessel stays in
	 *  its previous orbit/position. */
	UPROPERTY()
	TObjectPtr<AVessel> LaunchVessel;

	UPROPERTY()
	TObjectPtr<ACosmVabHangar> Hangar;

	UPROPERTY()
	TObjectPtr<ACosmVabPawn> VabPawn;

	double LastStarLightingTime = -1.0;

	UPROPERTY()
	TArray<TObjectPtr<UPartDefinition>> Catalog;

	UPROPERTY()
	TArray<FCosmVabPart> Parts;

	UPROPERTY()
	TArray<FCosmVabPreviewBatch> PreviewBatches;

	struct FPreviewInstance
	{
		int32 Batch = INDEX_NONE;
		int32 Instance = INDEX_NONE;
	};
	TArray<FPreviewInstance> PartPreviewInstances;
	struct FDetailRef
	{
		int32 Batch;
		int32 Instance;
		FTransform Relative;
	};
	TMultiMap<int32, FDetailRef> PartDetails;
	int32 GetHitPartIndex(const FHitResult& Hit) const;
	void ClearPreview();
	void RefreshCraft();
	void RebuildDetailPreview();
	void EnsureHighlightComponents();
	UStaticMeshComponent* EnsureOverlayComponent(
		TArray<TObjectPtr<UStaticMeshComponent>>& Pool, int32 Index,
		const FLinearColor& Color);
	void DestroyHighlightComponents();
	void UpdateVisualHighlights();
	void UpdateNodeMarkers();
	void HideVisualHighlights();
	void CollectEditSubtree(int32 PrimaryIndex, TArray<int32>& OutIndices) const;
	void ApplyEditTransforms(
		int32 PrimaryIndex,
		const TArray<int32>& EditSet,
		const TArray<FTransform>& StartTransforms,
		const FVector& DeltaLocationCm,
		const FQuat& DeltaRotationCraft);
	FVector MapSymmetryDeltaLocation(
		int32 PrimaryIndex, int32 PeerIndex, const FVector& CraftDelta) const;
	FQuat MapSymmetryDeltaRotation(
		int32 PrimaryIndex, int32 PeerIndex, const FQuat& CraftDelta) const;

	UPROPERTY()
	TArray<TObjectPtr<UInstancedStaticMeshComponent>> DetailMeshComponents;
	int32 DetailPreviewInstanceCount = 0;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> SelectionHighlightMesh;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> HoverHighlightMesh;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> SymmetryHighlightMeshes;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> NodeMarkerMeshes;

	FLinearColor LastGhostColor = FLinearColor::Transparent;
	FString GhostState;

	UPROPERTY()
	TObjectPtr<UVesselDefinition> PreviewDefinition;

	TArray<TArray<FCosmVabPart>> UndoStack;
	TArray<TArray<FCosmVabPart>> RedoStack;
	bool bFineEditActive = false;
	bool bFineEditUndoPushed = false;

	FCosmVesselStats Stats;
	FCosmStaticStability AeroPreview;
	TArray<FCosmVabStageInfo> StageInfos;
	TArray<FString> ValidationErrors;
	TArray<FString> ValidationWarnings;

	TSharedPtr<SWidget> ScreenWidget;
	TSharedPtr<FCosmVabCatalogView> CachedCatalogView;
	FDelegateHandle CatalogTrimHandle;
	void TrimIdleCatalog();
	TSharedPtr<SWidget> AeroLabWidget;
	TSharedPtr<CosmAeroLab::FBaseline> AeroLabBaseline;
	bool bDebugBeforeLab = false;

	int32 SelectedIndex = INDEX_NONE;
	int32 HoveredIndex = INDEX_NONE;
	int32 ActiveStage = 0;
	int32 SymmetryCount = 1;
	/** Remembered axis-copy count so the floating panel slider keeps its value while axis edit is off. */
	int32 LastAxisCount = 4;
	ECosmVabSymmetryMode SymmetryMode = ECosmVabSymmetryMode::Radial;
	int32 NextSymmetryGroup = 0;
	int32 MaxStage = 0;
	int32 SelectedSite = 0;
	/** Demo base site resolved from the star direction, not a fixed pad. */
	bool bUseCustomSite = false;
	double CustomSiteLatDeg = 0.0;
	double CustomSiteLonDeg = 0.0;
	FName PendingPartId = NAME_None;
	ECosmVabInteraction Interaction = ECosmVabInteraction::Idle;
	FName PressPartId = NAME_None;
	int32 PressPartIndex = INDEX_NONE;
	FVector2D PressStartMouse = FVector2D::ZeroVector;
	FVector2D LastMouse = FVector2D::ZeroVector;
	bool bSuppressCatalogClick = false;
	FCosmVabDropTarget CurrentDropTarget;
	FString InteractionHint;

	UPROPERTY()
	TObjectPtr<UPartDefinition> DragPart;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> GhostMeshes;

	UPROPERTY()
	TArray<TObjectPtr<UMaterialInstanceDynamic>> GhostMaterials;

	TArray<FTransform> PartDragStartTransforms;
	FVector PartDragPlaneNormal = FVector::ZeroVector;
	FVector PartDragPlanePoint = FVector::ZeroVector;
	FVector PartDragStartWorld = FVector::ZeroVector;
	bool bPartDragMoved = false;
	bool bDragTransformCurrent = false;
	bool bDragSnapActive = false;
	FVector2D DragCursor = FVector2D::ZeroVector;
	FVector2D DragOffset = FVector2D::ZeroVector;
	FVector2D AccumulateDrag(const FVector2D& Cursor);
	bool WantSnap() const;
	void SaveDragUndo(const TArray<FTransform>& Original);
	void CommitMovedBranch(int32 ParentIndex, ECosmVabAttach Attach);
	FVector LastPartDragDelta = FVector::ZeroVector;
	bool bPartDragSnapped = false;
	int32 PartDragSnapParent = INDEX_NONE;
	ECosmVabAttach PartDragSnapAttach = ECosmVabAttach::Root;
	TArray<FCosmVabReleaseEvent> ReleaseEvents;
	bool bFairingDesignerOpen = false;
	bool bFairingDrawActive = false;
	bool bPrevDrawLmb = false;
	bool bPrevDrawRmb = false;
	bool bPointerOverFloatingPanel = false;
	FVector2D LastDrawCursor = FVector2D(-1.0e6, -1.0e6);
	int32 FairingDesignerPartIndex = INDEX_NONE;
	/** Frozen construction plane for fairing drawing; camera moves must not alter it. */
	bool bFairingDrawPlaneValid = false;
	/** Swallows the first pointer delta after camera orbit/pan so navigation never edits the shell. */
	bool bFairingNavAbsorb = false;
	FVector FairingDrawBottomWorld = FVector::ZeroVector;
	FVector FairingDrawAxisWorld = FVector::UpVector;
	FVector FairingDrawPlaneNormalWorld = FVector::ForwardVector;
	bool ComputeFairingDrawPoint(const FVector& RayOrigin, const FVector& RayDir,
		double& OutHeightM, double& OutRadiusM) const;
	void UpdateFairingDrawing(float DeltaTime);
	TArray<bool> PartConnected;
	TBitArray<> TopOccupied;
	TBitArray<> BottomOccupied;
	TMultiMap<int32, int32> RadialChildren;
	bool RadialSlotTaken(int32 ParentIndex, const FVector& Direction, int32 Ignore = INDEX_NONE) const;
	/** True when a radial child with this angular footprint would overlap an existing side child. */
	bool RadialDirectionFreeForChild(int32 ParentIndex, const FVector& Direction,
		const UPartDefinition* Child, int32 IgnoreGroup = INDEX_NONE,
		int32 IgnorePart = INDEX_NONE, bool bIncludeAxisCopies = false) const;
	/** Closest free angle around the parent axis to DesiredDir (craft-local, perpendicular to axis). */
	FVector ResolveFreeRadialDirection(int32 ParentIndex, const FVector& DesiredDir,
		const UPartDefinition* Child, int32 IgnoreGroup = INDEX_NONE,
		int32 IgnorePart = INDEX_NONE, bool bIncludeAxisCopies = false) const;
	CosmVabGraph::FPartGrid SnapGrid;
	struct FProjectedNode
	{
		FVector2D Screen;
		int32 PartIndex;
		int32 NodeIndex; // 0/1 axial, 2..5 radial
	};
	TMap<FIntPoint, TArray<FProjectedNode>> ProjectedNodes;
	FMatrix ProjectedView = FMatrix::Identity;
	FTransform ProjectedRoot = FTransform::Identity;
	FIntRect ProjectedViewRect = FIntRect(0, 0, 0, 0);
	bool bProjectedNodesValid = false;
	int32 ConnectedPartCount = 0;
	FString CraftName = TEXT("Foundry Launch Vehicle");
	FString FilterText;
	int32 CategoryFilter = 0;
	FString StatusMessage;
	double StatusUntil = 0.0;
	bool bStatusError = false;
	bool bInVab = false;
	bool bLaunching = false;
	bool bEnforceColonyLaunchParts = false;
	float LaunchTimer = 0.0f;
	bool bKeepHangarOnLaunch = false;
	FRotator LaunchViewRotation = FRotator::ZeroRotator;
	bool bHasLaunchView = false;

	void LoadCatalog();
	void UpdateStarLighting();
	bool ComputeSiteTransformFromDir(
		const FVector& LocalDir, FVector& OutWorldPos,
		FRotator& OutRot, FVector& OutWorldUp) const;
	bool PlaceBaseHangarAtSelectedSite();
	void ClearSiteHangars();
	bool FindSunlitEquatorSite(
		double& OutLatDeg, double& OutLonDeg, FString& OutLog) const;
	void RebuildPreview();
	void RecomputeStats();
	void PushUndo();
	/** Push undo once for a continuous edit session, or normally outside one. */
	void PushUndoForEdit();
	void UpdateConnectivity();
	void RefreshReleaseEvents();
	void CollectFairingAssembly(int32 StartIndex, TArray<int32>& OutIndices) const;
	/** Sync petals across each connected fairing stack; upgrade legacy rings. */
	void NormalizeFairingAssemblies();

	// ---- interaction state machine -------------------------------------
	void UpdateInteraction();
	void BeginCatalogDrag();
	void UpdateCatalogDrag();
	void CommitCatalogDrop();
	void CancelCatalogDrag();
	void BeginPartDrag();
	void UpdatePartDrag();
	void EndPartDrag();
	void DestroyGhostPreview();
	void UpdateGhostPreview(const FCosmVabDropTarget& Target);
	bool GetViewportCursorPosition(FVector2D& OutScreenPos) const;
	bool GetMouseRay(
		const FVector2D& ScreenPos, FVector& OutOrigin, FVector& OutDir) const;
	bool ComputeDropTarget(
		FName PartId, const FVector2D& ScreenPos,
		FCosmVabDropTarget& OutTarget);
	int32 FindNearestFreeNodeOnPart(
		int32 PartIndex, const FVector& ContactWorld, const UPartDefinition& Child,
		ECosmVabAttach& OutSide, FVector& OutRadialDir,
		FVector& OutNodeWorld, int32 IgnoreGroup = INDEX_NONE) const;
	void CommitDropTarget(const FCosmVabDropTarget& Target);

	// ---- symmetry / fitting -------------------------------------------
	TArray<FTransform> MakeSymmetryTransforms(
		int32 ParentIndex, ECosmVabAttach Side, const FVector& RadialDir,
		const UPartDefinition& Child) const;
	FTransform MirrorTransformAroundParent(
		const FTransform& ChildTransform, const FTransform& ParentTransform,
		bool bMirrorX, bool bMirrorY) const;
	FTransform RotateTransformAroundParent(
		const FTransform& ChildTransform, const FTransform& ParentTransform,
		double AngleRad) const;
	int32 AddSymmetricParts(
		UPartDefinition* Child, int32 ParentIndex, ECosmVabAttach Side,
		const FVector& RadialDir, int32 Stage);
	bool PlacePartFree(
		UPartDefinition* Child, const FVector& CraftLocalLocation);
	int32 FindDropPartIndex(const FVector2D& ScreenPos, FVector& OutHitWorld) const;
	bool FindNearestFreeNode(
		const FVector2D& ScreenPos, int32& OutParent, ECosmVabAttach& OutSide,
		FVector& OutRadialDir, double MaxPixels);
	bool FindNearestFreeNodeForChild(
		const FVector2D& ScreenPos, const UPartDefinition& Child,
		int32& OutParent, ECosmVabAttach& OutSide, FVector& OutRadialDir,
		double MaxPixels);
	bool FindNearestFreeNodeCore(
		const FVector2D& ScreenPos, const UPartDefinition* Child,
		int32& OutParent, ECosmVabAttach& OutSide, FVector& OutRadialDir,
		double MaxPixels);

	// ---- gizmo state --------------------------------------------------
	/** Screen-space pick test for the selected part's three move axes and yaw ring. */
	ECosmVabGizmoMode HitTestGizmo(const FVector2D& Mouse) const;
	bool TryBeginGizmoDrag();
	void UpdateGizmoDrag();
	void EndGizmoDrag();
	void DrawGizmo();
	void ApplyGizmoTranslation(double Cm);
	void ApplyGizmoYaw(double DeltaDeg);
	void UpdatePreviewTransforms();
	bool FindGizmoSnap(
		FVector& OutAdjustment, int32& OutParent,
		ECosmVabAttach& OutAttach, const TArray<int32>& Subtree, double MaxDistanceCm = 45.0) const;
	FVector GetPartNodeLocal(int32 Index, bool bTop) const;
	FVector GetPartCenterLocal(int32 Index) const;
	double GetPartRadiusCm(int32 Index) const;
	double GetGizmoAxisLengthCm() const;

	ECosmVabGizmoMode GizmoMode = ECosmVabGizmoMode::None;
	bool bGizmoDragging = false;
	bool bLeftMouseOrbit = false;
	bool bGizmoDetached = false;
	bool bSnapEnabled = true;
	bool bLinkSymmetryEdits = true;
	FVector GizmoStartCenter = FVector::ZeroVector;
	FVector GizmoAxisLocal = FVector::ZeroVector;
	double GizmoAppliedCm = 0.0;
	double GizmoAppliedYawDeg = 0.0;
	int32 GizmoSnapParent = INDEX_NONE;
	ECosmVabAttach GizmoSnapAttach = ECosmVabAttach::Root;
	bool bGizmoSnapped = false;
	FVector GizmoSnapPoint = FVector::ZeroVector;
	TArray<int32> GizmoSubtree;
	TArray<FTransform> GizmoStartTransforms;
	void LocateHomeBody();
	bool ComputeSiteTransform(
		int32 Index, FVector& OutWorldPos, FRotator& OutRot,
		FVector& OutWorldUp) const;
	FCosmBodyHandle HomeBodyHandle;
	TWeakObjectPtr<AActor> HomePlanetActor;
	void RebuildFromDefinition(const UVesselDefinition& Definition, bool bSitOnPad = false);
	UVesselDefinition* BuildDefinition(UObject* Outer) const;
	UPartDefinition* CreateCatalogPart(FName PartId);
	void ApplyCraftToVessel();
	AVessel* GetSourceVessel() const;
	FTransform MakeAttachTransform(
		int32 ParentIndex, ECosmVabAttach Side, const FVector& RadialDir,
		const UPartDefinition& Child) const;
	bool IsNodeOccupied(int32 ParentIndex, ECosmVabAttach Side) const;
	void AddPart(
		UPartDefinition* Part, const FTransform& Transform, int32 Stage,
		int32 Parent, ECosmVabAttach Attach, int32 SymmetryGroup,
		int32 SymmetryIndex, int32 InSymmetryCount,
		ECosmVabSymmetryMode InSymmetryMode = ECosmVabSymmetryMode::Radial);
	void FinishLaunch();
	FString CraftFilePath() const;
	bool EncodeCraft(FString& Json) const;
	bool DecodeCraft(const FString& Json, const FString& Path, bool bUseSavedName);
	TMap<FName,double> PreviewCost;
	FString PreviewDesign;
	bool LoadCraftFile(const FString& Path, bool bUseSavedName);
	void DrawVabDebug();

	// ---- body-fixed VAB frame ------------------------------------------
	// The workspace is pinned to the selected site's body-fixed anchor. The
	// planet keeps its universe position but its render spin is frozen while
	// in the VAB, so terrain/PQS under the hangar cannot slide away during a
	// long editing session or after a long flight. Launching resolves the pad
	// at the real current universe epoch so the spawned vessel lands on the
	// true body-fixed base location.
	bool ResolveVabPadAtEpoch(
		FCosmBodyInfo& OutInfo, FVector& OutPadRelM,
		FVector& OutPadUp, FVector& OutPadForward) const;
	void ClearVabBodyFramePin();
	FCosmBodyHandle VabPinBody;
	FVector VabSiteBodyFixedM = FVector::ZeroVector;
	FQuat VabSiteBodyFixedRot = FQuat::Identity;
	bool bVabBodyFramePinned = false;
};
