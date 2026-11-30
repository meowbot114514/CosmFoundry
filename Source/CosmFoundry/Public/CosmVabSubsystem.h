#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "CosmVabTypes.h"
#include "CosmOrbitalTypes.h"
#include "Widgets/SWidget.h"
#include "CosmVabSubsystem.generated.h"

class ACosmVabHangar;
class ACosmVabPawn;
class ACosmPlayerController;
class ACosmLocalMapActor;
class ADirectionalLight;
class AVessel;
class UPartDefinition;
class UStaticMeshComponent;
class USceneComponent;
class UVesselDefinition;
class SWidget;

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
	void ExitVab(bool bApplyCraft);
	bool IsInVab() const { return bInVab; }
	bool IsLocalMapMode() const { return bLocalMapMode; }

	void BuildDefaultCraft();
	void NewEmptyCraft();

	// ---- catalog -------------------------------------------------------
	const TArray<TObjectPtr<UPartDefinition>>& GetCatalog() const { return Catalog; }
	void SetFilterText(const FString& Text) { FilterText = Text; }
	void SetCategoryFilter(int32 Category) { CategoryFilter = Category; }
	int32 GetCategoryFilter() const { return CategoryFilter; }
	bool IsCatalogPartVisible(const UPartDefinition* Part) const;
	FString GetPartLine(const UPartDefinition* Part) const;
	void SetPendingPart(FName PartId);
	FName GetPendingPartId() const { return PendingPartId; }

	// ---- selection / editing ------------------------------------------
	void SetSelectedIndex(int32 Index);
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
	void SetSymmetry(int32 Count) { SymmetryCount = FMath::Clamp(Count, 1, 8); }
	int32 GetSymmetry() const { return SymmetryCount; }
	void AutoStage();
	void CancelPending();

	// ---- undo / save ---------------------------------------------------
	void Undo();
	void Redo();
	bool CanUndo() const { return UndoStack.Num() > 0; }
	bool CanRedo() const { return RedoStack.Num() > 0; }
	void SaveCraft();
	void LoadCraft();
	FString GetCraftName() const { return CraftName; }
	void SetCraftName(const FString& Name);

	// ---- stats / validation -------------------------------------------
	const FCosmVesselStats& GetStats() const { return Stats; }
	int32 GetMaxStage() const { return MaxStage; }
	int32 GetStageCount() const { return StageInfos.Num(); }
	FString GetSummary() const;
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
	void StartLaunch();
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
	// ---- owned runtime objects ----------------------------------------
	UPROPERTY()
	TObjectPtr<ACosmPlayerController> PC;

	UPROPERTY()
	TObjectPtr<AVessel> SourceVessel;

	UPROPERTY()
	TObjectPtr<ACosmVabHangar> Hangar;

	UPROPERTY()
	TObjectPtr<ACosmVabPawn> VabPawn;

	UPROPERTY()
	TObjectPtr<ACosmLocalMapActor> LocalMap;

	TWeakObjectPtr<AActor> LocalMapPrevFocus;
	TWeakObjectPtr<ADirectionalLight> StarLight;
	TWeakObjectPtr<ADirectionalLight> StarFillLight;
	double LastStarLightingTime = -1.0;
	bool bLocalMapMode = false;
	bool bLocalMapTickWasEnabled = false;

	UPROPERTY()
	TArray<TObjectPtr<UPartDefinition>> Catalog;

	UPROPERTY()
	TArray<FCosmVabPart> Parts;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> PreviewMeshes;

	UPROPERTY()
	TObjectPtr<UVesselDefinition> PreviewDefinition;

	TArray<TArray<FCosmVabPart>> UndoStack;
	TArray<TArray<FCosmVabPart>> RedoStack;

	FCosmVesselStats Stats;
	TArray<FCosmVabStageInfo> StageInfos;
	TArray<FString> ValidationErrors;
	TArray<FString> ValidationWarnings;

	TSharedPtr<SWidget> ScreenWidget;

	int32 SelectedIndex = INDEX_NONE;
	int32 HoveredIndex = INDEX_NONE;
	int32 ActiveStage = 0;
	int32 SymmetryCount = 1;
	int32 NextSymmetryGroup = 0;
	int32 MaxStage = 0;
	int32 SelectedSite = 0;
	FName PendingPartId = NAME_None;
	FString CraftName = TEXT("Foundry Launch Vehicle");
	FString FilterText;
	int32 CategoryFilter = 0;
	FString StatusMessage;
	double StatusUntil = 0.0;
	bool bStatusError = false;
	bool bInVab = false;
	bool bLaunching = false;
	float LaunchTimer = 0.0f;
	bool bKeepHangarOnLaunch = false;
	FRotator LaunchViewRotation = FRotator::ZeroRotator;
	bool bHasLaunchView = false;

	void LoadCatalog();
	void UpdateStarLighting();
	void RebuildPreview();
	void RecomputeStats();
	void PushUndo();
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
		int32 SymmetryIndex, int32 InSymmetryCount);
	void FinishLaunch();
	FString CraftFilePath() const;
	void DrawVabDebug();
};
