#pragma once

#include "CoreMinimal.h"
#include "CosmColonyState.h"
#include "CosmOrbitalTypes.h"
#include "Widgets/SCompoundWidget.h"

class ACosmPlayerController;
class ACosmColonyViewPawn;
class ACosmPlanetActor;
class UCosmColonySubsystem;
class STextBlock;
class SButton;
struct FCosmBodyInfo;

/**
 * Side panel for the dedicated 3D colony view. The planet and district overlay
 * are rendered by ACosmColonyViewPawn; this widget only paints UI chrome and
 * leaves the rest of the viewport transparent so the 3D view stays visible.
 */
class SCosmColonyScreen : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCosmColonyScreen) {}
		SLATE_ARGUMENT(TWeakObjectPtr<ACosmPlayerController>, Controller)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	virtual FReply OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;

	/** Controller-level fallback for the left planet list (viewport coords). */
	bool TrySelectPlanetAtScreen(const FVector2D& ScreenPos);
	/** Controller fallback when the viewport swallows panel clicks. */
	bool TryHandlePanelClickAtScreen(const FVector2D& LocalMouse);

private:
	TWeakObjectPtr<ACosmPlayerController> Controller;
	ACosmColonyViewPawn* GetViewPawn() const;

	TSharedPtr<STextBlock> PlanetText;
	TSharedPtr<STextBlock> TileText;
	TSharedPtr<STextBlock> ColonyText;
	TSharedPtr<STextBlock> RouteText;
	TSharedPtr<STextBlock> StatusText;
	TSharedPtr<STextBlock> AutoBuildText;
	TSharedPtr<STextBlock> AutoJobsText;
	TSharedPtr<STextBlock> AutoFreightText;

	/** Bodies shown in the left list, in the same order as the buttons. */
	TArray<FCosmBodyInfo> PlanetChoices;
	TArray<TSharedPtr<STextBlock>> PlanetLabels;

	FCosmColonyDashboardView CachedView;
	TWeakObjectPtr<ACosmPlanetActor> LastObservedPlanet;
	uint64 LastObservedRevision = MAX_uint64;
	FName LastObservedBodyName = NAME_None;
	FCosmTileId LastObservedTile;
	double LastObservedDistanceM = -1.0;
	bool LastRouteMode = false;
	int32 LastRoutePathCount = -1;
	FString LastStatusText;
	bool LastDistrictFocus = false;

	void RefreshPanel();
	void RefreshDashboardText(UCosmColonySubsystem& Colony, const ACosmPlanetActor& Planet);
	void RefreshRouteText(const UCosmColonySubsystem& Colony);
	void OnSelectPlanet(FCosmBodyHandle Body);
	void OnClaim();
	void OnRouteToggle();
	void OnRouteConfirm();
	void OnRouteClear();
	void OnCycleDesignation();
	void OnCycleSpecialization();
	void OnToggleDelegation(ECosmDelegationDomain Domain, bool FCosmColonyDashboardView::* Delegated);
	void OnCycleMethod();
	void OnToggleJobLock();
	void OnCreateFreightLane();
	void OnDispatchFreight();
	void OnToggleFreightLaneAuto();
	const FCosmFreightLaneView* FindSelectedFreightLane() const;
	void OnFocusSelectedColony();
	void OnPlanetView();
	void OnBeginBuildingPlacement(FName BuildingId);
	TSharedRef<SWidget> MakeBuildingCatalog();
	void OnClose();

	TMap<FName, TSharedPtr<SButton>> BuildingButtons;
	TSharedPtr<SButton> AimButton;
	TSharedPtr<SButton> BackButton;
	bool TryBeginBuildingAtPanelPos(const FVector2D& ScreenPos);
};
