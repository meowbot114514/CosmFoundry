#pragma once

#include "CoreMinimal.h"
#include "CosmColonyState.h"
#include "UObject/StrongObjectPtr.h"

class SCosmColonyScreen;
class ACosmColonyViewPawn;
class UCosmCareerSubsystem;
class UCosmColonySubsystem;
class SVerticalBox;
class SScrollBox;
class SWidget;

/** Stock and rates are district-local. A project is a one-time claim, never a rate. */
struct FCosmSupplyReadout
{
	double NetPerSec = 0.0;
	double UnmetPerSec = 0.0;
	double RunwaySec = -1.0;
	double ProjectGap = 0.0;

	static FCosmSupplyReadout From(const FCosmResourceFlowView& Flow, double Demand);
	bool IsShort() const { return UnmetPerSec > UE_SMALL_NUMBER || ProjectGap > UE_SMALL_NUMBER; }
};

/** Q presentation and selection state only. Commands go through the owning subsystems. */
class FCosmColonyManagement
{
public:
	explicit FCosmColonyManagement(SCosmColonyScreen& InScreen);
	TSharedRef<SWidget> MakeTabs();
	TSharedRef<SWidget> MakeContent();
	TSharedRef<SWidget> MakeLayerBar();
	bool IsCatalogVisible(FVector2D Cursor) const;
	void Tick(float DeltaSec);
	void Refresh();
	void Invalidate() { bDirty = true; }

private:
	enum class EPage : uint8 { Overview, Economy, Colony, Transport };
	struct FAction
	{
		FString Label;
		TFunction<void()> Run;
		bool bSelected = false;
	};
	struct FSite
	{
		FName Body;
		FCosmTileId Tile;
		FCosmBuildingStatusView Building;
	};

	SCosmColonyScreen& Screen;
	const FCosmColonyDashboardView& Dashboard;
	TSharedPtr<SScrollBox> Scroll;
	TSharedPtr<SVerticalBox> Content;
	TArray<FCosmColonyDashboardView> Districts;
	EPage Page = EPage::Overview;
	FName Resource = TEXT("Metal");
	FName Industry;
	TStrongObjectPtr<UBuildingDefinition> Quote;
	TStrongObjectPtr<UBuildingDefinition> SuggestedProducer;
	TSet<FGuid> Facilities;
	TArray<FString> Results;
	int32 LoadSize = 20;
	bool bDirty = true;
	bool bResetScroll = false;
	bool bExpanded = false;
	FGuid CancelPending;
	float RefreshAge = 0.0f;
	FName LastBody;
	FCosmTileId LastTile;

	ACosmColonyViewPawn* View() const;
	UCosmColonySubsystem* Economy() const;
	UCosmCareerSubsystem* Career() const;
	double NowSec() const;
	void Open(EPage Next);
	void ChooseDistrict(FName Body, FCosmTileId Tile);
	void SelectResource(FName Id);
	void Report(const FString& Error, const FString& Success);
	void Text(const FString& Value, bool bWarning = false);
	void Heading(const FString& Value);
	void Actions(TArray<FAction> Buttons, int32 Columns = 1);
	void Goods(bool bCargoOnly);
	void AddWait(double EpochSec, const FString& Label);
	void Overview();
	void Agenda(UCosmCareerSubsystem& Program);
	void EconomicReport();
	void FacilitiesPanel();
	void Apply(const TArray<FSite>& Targets, FName Method, bool bExpand, int32 Priority);
	void ColonyDetails();
	void Delegation();
	void Transport();
	void SpaceRoutes();
	void SetPolicy(const FCosmIndustrialPolicy& Policy);
};
