#if WITH_DEV_AUTOMATION_TESTS

#include "CosmGameplayScenario.h"
#include "CosmPlayMenuRules.h"
#include "CosmSaveSubsystem.h"
#include "CosmSessionStart.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/Reply.h"
#include "Misc/ScopeExit.h"
#include "Widgets/SViewport.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmTitleDispatchTest, "CosmFoundry.Menu.Startup",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmTitleDispatchTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Window size is not a scenario"), CosmPlayMenu::ShouldShowTitle(TEXT("-game -windowed -ResX=1280")));
	for (const TCHAR* Args : { TEXT("-unattended"), TEXT("-benchmark"), TEXT("-nullrhi"), TEXT("-RenderOffscreen"),
		TEXT("-ExecCmds=\"Automation RunTests CosmFoundry; Quit\""), TEXT("-CosmDemoBase"), TEXT("-CosmCareer"),
		TEXT("-CosmSurface"), TEXT("-CosmStartBody=Vesper"), TEXT("-CosmLoadSlot=quick"), TEXT("-CosmSaveAfter=8") })
	{
		TestFalse(Args, CosmPlayMenu::ShouldShowTitle(Args));
	}
	TestTrue(TEXT("Explicit base keeps the pause menu"), CosmPlayMenu::AllowInteraction(TEXT("-CosmDemoBase")));
	TestFalse(TEXT("QA cannot generate launch saves"), CosmPlayMenu::AllowInteraction(TEXT("-game -unattended")));
	const TCHAR* Surface = TEXT("-CosmSurface");
	TestTrue(TEXT("Initial standalone surface probe"), CosmSessionStart::ShouldOpenTestSurface(false, false, Surface));
	TestFalse(TEXT("New game overrides old surface flag"), CosmSessionStart::ShouldOpenTestSurface(true, false, Surface));
	TestFalse(TEXT("A real handoff retains its site"), CosmSessionStart::ShouldOpenTestSurface(false, true, Surface));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSaveRotationTest, "CosmFoundry.Menu.SaveRotation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSaveRotationTest::RunTest(const FString& Parameters)
{
	TArray<FCosmMenuSlot> Slots = {
		{TEXT("my-flight"), FDateTime(1)}, {TEXT("quick"), FDateTime(50)},
		{TEXT("Autosave-2"), FDateTime(10)}, {TEXT("Autosave-1"), FDateTime(20)}
	};
	TestEqual(TEXT("Fill vacant slot before rotating"), CosmPlayMenu::NextAutosave(Slots), FString(TEXT("Autosave-3")));
	Slots.Add(FCosmMenuSlot{TEXT("Autosave-3"), FDateTime(50)});
	CosmPlayMenu::SortSlots(Slots);
	TestEqual(TEXT("Continue chooses newest timestamp"), Slots[0].ModifiedUtc.GetTicks(), int64(50));
	TestEqual(TEXT("Sort ties by name"), Slots[0].Name, FString(TEXT("Autosave-3")));
	TestEqual(TEXT("Rotate only autosaves"), CosmPlayMenu::NextAutosave(Slots), FString(TEXT("Autosave-2")));
	TestTrue(TEXT("Launch checkpoint is reserved"), CosmPlayMenu::IsManagedSlot(CosmPlayMenu::LaunchSlot));
	TestFalse(TEXT("Manual saves are distinct"), CosmPlayMenu::IsManagedSlot(TEXT("my-flight")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmPauseMenuTest, "CosmFoundry.Baseline.PlayMenu", CosmGameplayTest::GameplayFlags)

bool FCosmPauseMenuTest::RunTest(const FString& Parameters)
{
	auto* Scenario = new CosmGameplayTest::FGameplayScenario(*this);
	Scenario->AddStep(TEXT("saving and reloading through the pause menu"), [this](ACosmPlayerController& Controller)
	{
		auto* Session = Controller.GetGameInstance()->GetSubsystem<UCosmPlayMenuSubsystem>();
		auto* Saves = Controller.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		const FString Slot = TEXT("MenuTest_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		const FGuid ShipId = CastChecked<AVessel>(Controller.GetPawn())->GetPersistentId();
		ON_SCOPE_EXIT
		{
			Session->Resume();
			Saves->DeleteSlot(Slot);
		};
		TestFalse(TEXT("Unattended startup bypasses the title"), Session->IsOpen());
		auto* Viewport = Controller.GetWorld()->GetGameViewport();
		if (!TestNotNull(TEXT("Game owns a viewport"), Viewport)) { return true; }
		if (!TestTrue(TEXT("Slate available in the game process"), FSlateApplication::IsInitialized())) { return true; }
		const bool bOriginalCursor = Controller.bShowMouseCursor;
		for (int32 Index = 0; Index < 2; ++Index)
		{
			Session->Pause();
			if (Viewport->GetGameViewportWidget())
			{
				TestTrue(TEXT("Menu blocks game input"), Viewport->IgnoreInput());
			}
			const auto Focus = FSlateApplication::Get().GetKeyboardFocusedWidget();
			if (Focus && Focus->GetTypeAsString() == TEXT("SCosmPlayMenu"))
			{
				const FKeyEvent Escape(EKeys::Escape, FModifierKeysState(), 0, false, 0, 0);
				const FReply Reply = Focus->OnPreviewKeyDown(Focus->GetCachedGeometry(), Escape);
				TestTrue(TEXT("Escape is consumed by the menu"), Reply.IsEventHandled());
				TestFalse(TEXT("Escape releases menu focus"), Focus->HasKeyboardFocus());
			}
			else
			{
				// A headless viewport can have no focusable window.
				Session->Resume();
			}
			TestFalse(TEXT("Each resume closes the modal"), Session->IsOpen());
			TestFalse(TEXT("Each resume releases the input lock"), Viewport->IgnoreInput());
			TestEqual(TEXT("Restore cursor on every close"), bool(Controller.bShowMouseCursor), bOriginalCursor);
		}
		Session->Pause();
		TestTrue(TEXT("Pause opens the modal"), Session->IsOpen());
		TestTrue(TEXT("Physics paused"), UGameplayStatics::IsGamePaused(&Controller));

		FString Error;
		TestFalse(TEXT("Missing world fails in place"), Session->Load(Slot, Error));
		TestTrue(TEXT("Menu remains active on failure"), Session->IsOpen() && !Error.IsEmpty());
		if (!TestTrue(TEXT("Write through the normal world save API"), Session->Save(Slot, Error))) { return true; }
		TestTrue(TEXT("The new slot appears after save"), Session->ListSlots().ContainsByPredicate(
			[&Slot](const FCosmMenuSlot& Item) { return Item.Name == Slot && Item.ModifiedUtc > FDateTime::MinValue(); }));
		TestTrue(TEXT("Load an existing world"), Session->Load(Slot, Error));
		TestFalse(TEXT("Successful load closes menu"), Session->IsOpen());
		TestFalse(TEXT("Successful load resumes flight"), UGameplayStatics::IsGamePaused(&Controller));
		const AVessel* Restored = Cast<AVessel>(Controller.GetPawn());
		TestTrue(TEXT("Same ship under control"), Restored && Restored->GetPersistentId() == ShipId);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

#endif
