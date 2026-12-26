#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "CosmGameplayScenario.h"
#include "CosmCareerSubsystem.h"
#include "CosmColonyScreen.h"
#include "CosmColonySubsystem.h"
#include "CosmColonyViewPawn.h"
#include "CosmVabScreen.h"
#include "CosmVabSubsystem.h"
#include "Engine/GameViewportClient.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace CosmManagementTests
{
	TSharedPtr<SWidget> Find(const TSharedRef<SWidget>& Root, TFunctionRef<bool(const TSharedRef<SWidget>&)> Matches)
	{
		if (Matches(Root)) { return Root; }
		FChildren* Children = Root->GetChildren();
		for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
		{
			if (auto Child = Find(Children->GetChildAt(Index), Matches)) { return Child; }
		}
		return nullptr;
	}

	template<typename T>
	TSharedPtr<T> Screen(FName Type)
	{
		const auto Window = GEngine->GameViewport->GetWindow();
		if (!Window) { return nullptr; }
		return StaticCastSharedPtr<T>(Find(Window->GetContent(), [Type](const auto& Widget)
		{
			return Widget->GetType() == Type;
		}));
	}

	bool Click(FAutomationTestBase& Test, const TSharedRef<SWidget>& Root, const TCHAR* Prefix)
	{
		const auto Button = StaticCastSharedPtr<SButton>(Find(Root, [Prefix](const auto& Widget)
		{
			if (Widget->GetType() != TEXT("SButton")) { return false; }
			const auto Label = StaticCastSharedRef<SButton>(Widget)->GetContent();
			return Label->GetType() == TEXT("STextBlock")
				&& StaticCastSharedRef<STextBlock>(Label)->GetText().ToString().StartsWith(Prefix);
		}));
		if (!Test.TestTrue(FString(TEXT("Operable control  ")) + Prefix, Button.IsValid() && Button->IsEnabled()))
		{
			return false;
		}
		Button->SimulateClick();
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmColonyManagementFlowTest,
	"CosmFoundry.Baseline.ColonyManagementFlow", CosmGameplayTest::GameplayFlags)

bool FCosmColonyManagementFlowTest::RunTest(const FString& Parameters)
{
	using namespace CosmGameplayTest;
	using namespace CosmManagementTests;
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->SetCleanup([]()
	{
		if (auto* World = FindGameWorld())
		{
			if (auto* PC = Cast<ACosmPlayerController>(World->GetFirstPlayerController()))
			{
				PC->CloseColonyScreen();
				if (PC->IsVabMode()) { PC->CosmVabEditor(); }
			}
			World->GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>()->Restore({});
		}
	});
	Scenario->AddStep(TEXT("starting a career"), [](ACosmPlayerController& PC)
	{
		UGameplayStatics::OpenLevel(&PC, TEXT("/Engine/Maps/Entry"), true, TEXT("CosmCareer"));
		return true;
	});
	Scenario->AddStep(TEXT("inspecting a project shortage through the VAB and Q controls"), [this](ACosmPlayerController& PC)
	{
		auto* World = PC.GetWorld();
		auto* Program = PC.GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>();
		if (!World->URL.HasOption(TEXT("CosmCareer")) || !Program->IsIndustrial()) { return false; }

		// Isolate the post-rollout UI with the actual starter assembly and a missing input.
		auto Fixture = Program->GetState();
		Fixture.Stage = ECosmCareerStage::Complete;
		Fixture.RolloutParts = 10.0;
		Program->Restore(Fixture);
		auto* Colony = World->GetSubsystem<UCosmColonySubsystem>();
		auto* Vab = World->GetSubsystem<UCosmVabSubsystem>();
		auto* Pad = Colony->GetTileState(Colony->FindPlanetByName(HomeBodyName), Fixture.Home.CellIndex);
		if (!TestNotNull(TEXT("Career launch district"), Pad) || !TestTrue(TEXT("Open VAB"), Vab->EnterVab(&PC))) { return true; }
		Pad->Inventory.Add(TEXT("PrecisionParts"), 0.0);
		// NullRHI may have no native window. Mount the same Slate controls on
		// the running controller and drive them without moving the OS cursor.
		auto Hangar = Screen<SCosmVabScreen>(TEXT("SCosmVabScreen"));
		if (!Hangar) { Hangar = SNew(SCosmVabScreen).Subsystem(Vab); }
		if (!Click(*this, Hangar.ToSharedRef(), TEXT("SET / UPDATE"))) { return true; }
		const auto Project = Program->GetState().Project;
		if (!TestTrue(TEXT("Project created"), Project.Id.IsValid())) { return true; }
		const auto Stock = Pad->ProjectStock;
		if (!Click(*this, Hangar.ToSharedRef(), TEXT("Q  SUPPLY"))
			|| !TestTrue(TEXT("Q leaves VAB"), PC.IsColonyScreenOpen() && !PC.IsVabMode())) { return true; }
		Hangar.Reset();
		auto Panel = Screen<SCosmColonyScreen>(TEXT("SCosmColonyScreen"));
		if (!Panel) { Panel = SNew(SCosmColonyScreen).Controller(&PC); }
		auto Press = [this, &Panel](const TCHAR* Prefix)
		{
			if (!Click(*this, Panel.ToSharedRef(), Prefix)) { return false; }
			Panel->Tick(FGeometry(), FPlatformTime::Seconds(), 1.f);
			return true;
		};
		if (!Press(TEXT("Trace PrecisionParts")) || !Press(TEXT("Trace RareMinerals"))
			|| !Press(TEXT("Flow"))) { return true; }
		auto* Camera = PC.GetColonyViewPawn();
		TestTrue(TEXT("Focused the project district on its supply layer"), Camera && Camera->GetSelectedTile() == Project.Pad
			&& Camera->GetLayer() == ECosmColonyLayer::Supply && !Camera->IsDistrictFocus());
		if (!Press(TEXT("View transport")) || !Press(TEXT("Colony")) || !Press(TEXT("AIM AT COLONY"))) { return true; }
		TestTrue(TEXT("Explicit focus enters 3D"), Camera && Camera->IsDistrictFocus());
		PC.ToggleColonyScreen();
		TestTrue(TEXT("Q backs out of close-up"), PC.IsColonyScreenOpen() && Camera && !Camera->IsDistrictFocus());
		if (!Press(TEXT("Dustmoon")) || !Press(TEXT("Foundry-1")) || !Press(TEXT("Overview"))
			|| !Click(*this, Panel.ToSharedRef(), TEXT("Open VAB"))) { return true; }
		TestTrue(TEXT("Q returns to VAB"), PC.IsVabMode() && !PC.IsColonyScreenOpen());
		TestTrue(TEXT("Project intact"), Program->GetState().Project.Id == Project.Id);
		TestTrue(TEXT("Inspection never consumes the project bin"), Pad->ProjectStock.OrderIndependentCompareEqual(Stock));
		TestTrue(TEXT("The funded design can be restored"), Vab->RestoreIndustrialProject());
		return true;
	}, 20.0);
	AddCommand(Scenario);
	return true;
}

#endif
