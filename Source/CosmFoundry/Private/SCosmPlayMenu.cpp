#include "SCosmPlayMenu.h"

#include "CosmPlayMenuRules.h"
#include "Engine/Engine.h"
#include "GameFramework/GameUserSettings.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace CosmPlayMenu
{
	const FLinearColor Ink(0.84f, 0.92f, 0.98f);
	const FLinearColor Accent(0.26f, 0.85f, 0.82f);
	const FLinearColor Muted(0.55f, 0.70f, 0.80f);

	FText Text(const FString& Value)
	{
		return FText::FromString(Value);
	}

	FString Describe(const FCosmMenuSlot& Slot)
	{
		return Slot.Name + TEXT("     /     ") + Slot.ModifiedUtc.ToString(TEXT("%Y-%m-%d %H:%M UTC"));
	}

	void ApplyGraphics(UGameUserSettings& Settings)
	{
		Settings.ApplyNonResolutionSettings();
		Settings.SaveSettings();
	}
}

void SCosmPlayMenu::Construct(const FArguments& Args, UCosmPlayMenuSubsystem& Owner)
{
	Session = &Owner;
	const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
	ChildSlot
	[
		SNew(SBorder).BorderImage(White).BorderBackgroundColor(FLinearColor(0.004f, 0.010f, 0.023f, 0.82f))
		.HAlign(HAlign_Center).VAlign(VAlign_Center).Padding(16)
		[
			SNew(SBox).WidthOverride(534).MaxDesiredHeight(700)
			[
				SNew(SBorder).BorderImage(White).BorderBackgroundColor(FLinearColor(0.012f, 0.032f, 0.052f)).Padding(27)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)
					[
						SNew(STextBlock).Text(FText::FromString(TEXT("COSMFOUNDRY    /    FLIGHT OPERATIONS")))
						.ColorAndOpacity(CosmPlayMenu::Accent).Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 17)
					[
						SAssignNew(Heading, STextBlock).ColorAndOpacity(CosmPlayMenu::Ink)
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 24))
					]
					+ SVerticalBox::Slot().FillHeight(1)
					[
						SAssignNew(Scroll, SScrollBox)
						+ SScrollBox::Slot()[SAssignNew(Body, SVerticalBox)]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 14, 0, 0)
					[
						SAssignNew(Feedback, STextBlock).AutoWrapText(true)
						.ColorAndOpacity(FLinearColor(1.0f, 0.73f, 0.39f))
					]
				]
			]
		]
	];
	Home();
}

FReply SCosmPlayMenu::OnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event)
{
	if (Event.GetKey() == EKeys::Escape)
	{
		if (!Event.IsRepeat() && Session.IsValid()) { Back(); }
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

void SCosmPlayMenu::ResetPage(const FString& Title)
{
	bHome = false;
	Body->ClearChildren();
	Scroll->ScrollToStart();
	Heading->SetText(CosmPlayMenu::Text(Title));
	Feedback->SetText(FText::GetEmpty());
}

void SCosmPlayMenu::Back()
{
	if (!bHome) { Home(); }
	else if (!Session->IsTitle()) { Session->Resume(); }
}

void SCosmPlayMenu::Note(const FString& Value)
{
	Body->AddSlot().AutoHeight().Padding(0, 4, 0, 12)
	[
		SNew(STextBlock).Text(CosmPlayMenu::Text(Value)).ColorAndOpacity(CosmPlayMenu::Muted)
		.Font(FCoreStyle::GetDefaultFontStyle("Regular", 11)).AutoWrapText(true)
	];
}

void SCosmPlayMenu::Button(const FString& Label, TFunction<void()> Action, bool bPrimary)
{
	Body->AddSlot().AutoHeight().Padding(0, 2)
	[
		SNew(SButton).IsFocusable(false).ContentPadding(FMargin(14, 9))
		.ButtonColorAndOpacity(bPrimary ? CosmPlayMenu::Accent : FLinearColor(0.060f, 0.122f, 0.178f))
		.OnClicked_Lambda([Weak = TWeakPtr<SCosmPlayMenu>(SharedThis(this)), Action = MoveTemp(Action)]()
		{
			const TSharedPtr<SCosmPlayMenu> Self = Weak.Pin();
			if (Self && Self->Session.IsValid()) { Action(); }
			return FReply::Handled();
		})
		[
			SNew(STextBlock).Text(CosmPlayMenu::Text(Label)).AutoWrapText(true)
			.ColorAndOpacity(bPrimary ? FLinearColor(0.01f, 0.04f, 0.05f) : CosmPlayMenu::Ink)
			.Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
		]
	];
}

void SCosmPlayMenu::Home()
{
	const bool bTitle = Session->IsTitle();
	ResetPage(bTitle ? TEXT("Mission control") : TEXT("Flight paused"));
	bHome = true;
	const TArray<FCosmMenuSlot> Files = Session->ListSlots();
	if (!bTitle)
	{
		Button(TEXT("Resume flight    /    Esc"), [this]() { Session->Resume(); }, true);
		if (Session->CanSave())
		{
			Button(TEXT("Save world"), [this]() { Slots(true); });
			Button(TEXT("Quick save    /    F6"), [this]() { Save(CosmPlayMenu::QuickSlot); });
		}
		else { Note(TEXT("Return to your ship in the flight view to save this world.")); }
		if (Session->CanRetry())
		{
			Button(TEXT("Retry last launch"), [this]() { RequestLoad(CosmPlayMenu::LaunchSlot); });
		}
	}
	else if (!Files.IsEmpty())
	{
		Button(TEXT("Continue"), [this, Name = Files[0].Name]() { RequestLoad(Name); }, true);
		Note(CosmPlayMenu::Describe(Files[0]));
	}
	Button(TEXT("New game"), [this]() { NewGame(); }, bTitle && Files.IsEmpty());
	if (!Files.IsEmpty()) { Button(TEXT("Load world"), [this]() { Slots(false); }); }
	Button(TEXT("First flight guide"), [this]() { Guide(); });
	Button(TEXT("Settings"), [this]() { Settings(); });
	Button(TEXT("Quit to desktop"), [this]()
	{
		if (Session->IsTitle()) { Session->Quit(); }
		else { Confirm(TEXT("Quit now? Unsaved flight progress will be lost."), [this]() { Session->Quit(); }); }
	});
}

void SCosmPlayMenu::NewGame()
{
	ResetPage(TEXT("New game"));
	auto Start = [this](bool bCareer)
	{
		if (Session->IsTitle()) { Session->StartNewGame(bCareer); }
		else
		{
			Confirm(TEXT("Start a new world? Unsaved progress in this world will be lost."),
				[this, bCareer]() { Session->StartNewGame(bCareer); });
		}
	};
	Button(TEXT("Career"), [Start]() { Start(true); }, true);
	Note(TEXT("Start at Foundry-1. Gather flight data, develop your base and supply your next launch."));
	Button(TEXT("Sandbox"), [Start]() { Start(false); });
	Note(TEXT("Build and fly freely at the equatorial base. Launches have no parts cost by default."));
	Button(TEXT("Back"), [this]() { Home(); });
}

void SCosmPlayMenu::Confirm(const FString& Question, TFunction<void()> Action)
{
	ResetPage(TEXT("Confirm"));
	Note(Question);
	Button(TEXT("Cancel"), [this]() { Home(); });
	Button(TEXT("Confirm"), MoveTemp(Action), true);
}

void SCosmPlayMenu::Save(const FString& Slot)
{
	FString Error;
	const bool bSaved = Session->Save(Slot, Error);
	Home();
	Feedback->SetText(CosmPlayMenu::Text(bSaved ? TEXT("Saved world  /  ") + Slot : Error));
}

void SCosmPlayMenu::RequestLoad(const FString& Slot)
{
	auto Load = [this, Slot]()
	{
		FString Error;
		if (!Session->Load(Slot, Error))
		{
			Home();
			Feedback->SetText(CosmPlayMenu::Text(Error));
		}
	};
	if (Session->IsTitle()) { Load(); }
	else { Confirm(TEXT("Load ") + Slot + TEXT("? This replaces unsaved progress in the entire world."), Load); }
}

void SCosmPlayMenu::Slots(bool bSave)
{
	ResetPage(bSave ? TEXT("Save world") : TEXT("Load world"));
	Button(TEXT("Back"), [this]() { Home(); });
	if (bSave)
	{
		Button(TEXT("Create new save"), [this]()
		{
			Save(TEXT("Flight_") + FDateTime::Now().ToString(TEXT("%Y-%m-%d_%H%M%S_"))
				+ FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(6));
		}, true);
		Note(TEXT("Select a previous manual save below to replace it."));
	}
	for (const FCosmMenuSlot& File : Session->ListSlots())
	{
		if (bSave && CosmPlayMenu::IsManagedSlot(File.Name)) { continue; }
		Button(CosmPlayMenu::Describe(File), [this, Name = File.Name, bSave]()
		{
			if (bSave)
			{
				Confirm(TEXT("Replace the existing world save ") + Name + TEXT("?"), [this, Name]() { Save(Name); });
			}
			else { RequestLoad(Name); }
		});
	}
}

void SCosmPlayMenu::Settings()
{
	ResetPage(TEXT("Settings"));
	Note(TEXT("Select an option to cycle through its values. Changes apply immediately."));
	if (UGameUserSettings* User = GEngine->GetGameUserSettings())
	{
		const TCHAR* Levels[] = { TEXT("Low"), TEXT("Medium"), TEXT("High"), TEXT("Epic"), TEXT("Cinematic") };
		const int32 Level = User->GetOverallScalabilityLevel();
		const TCHAR* Quality = Level >= 0 && Level < int32(UE_ARRAY_COUNT(Levels)) ? Levels[Level] : TEXT("Custom");
		Button(FString::Printf(TEXT("Graphics    /    %s"), Quality), [this, User, Level]()
		{
			User->SetOverallScalabilityLevel((Level + 1) % 5);
			CosmPlayMenu::ApplyGraphics(*User);
			Settings();
		});
		Button(User->IsVSyncEnabled() ? TEXT("VSync    /    On") : TEXT("VSync    /    Off"), [this, User]()
		{
			User->SetVSyncEnabled(!User->IsVSyncEnabled());
			CosmPlayMenu::ApplyGraphics(*User);
			Settings();
		});
	}
	const int32 Percent = FMath::RoundToInt(Session->GetVolume() * 100.f);
	Button(FString::Printf(TEXT("Game audio    /    %d%%"), Percent), [this, Percent]()
	{
		Session->SetVolume(Percent >= 100 ? 0.f : (Percent + 10) / 100.f);
		Settings();
	});
	const int32 Minutes = Session->GetAutosaveMinutes();
	Button(Minutes ? FString::Printf(TEXT("Autosave    /    every %d min"), Minutes) : TEXT("Autosave    /    Off"),
		[this, Minutes]()
		{
			Session->SetAutosaveMinutes(Minutes == 0 ? 1 : Minutes == 1 ? 5 : Minutes == 5 ? 10 : 0);
			Settings();
		});
	Note(TEXT("Three autosaves rotate independently of manual saves. The clock stops while paused."));
	Button(TEXT("Back"), [this]() { Home(); });
}

void SCosmPlayMenu::Guide()
{
	ResetPage(TEXT("First flight"));
	Button(TEXT("Back"), [this]() { Home(); });
	Note(TEXT("01    BUILD AT FOUNDRY-1\nWait for the base to appear. Press B for the hangar. In Career, put a science instrument, antenna and power source on the upper stage. Check the connected stages and press LAUNCH. The ship waits on the pad."));
	Note(TEXT("02    LIFT OFF\nPress 0 and open ASCENT & LANDING. Select ASCEND TO ORBIT for guidance. For manual flight, press T for stability, W to throttle up, S to reduce thrust and X to cut it. Space stages the rocket. Pitch toward the horizon gradually with Up / Down."));
	Note(TEXT("03    CHECK YOUR ORBIT\nPress M. Both high and low points must clear the atmosphere. If flying manually, coast to the high point and use the flight panel to circularize. Monitor charge and signal to transmit observations."));
	Note(TEXT("04    SURVEY A SITE\nIn Career, use the mission panel to research an orbital survey after your first data return. Launch the instrument again. Once it finds a deposit, send a crewed flight to the reported coordinates."));
	Note(TEXT("05    LAND AND EXPLORE\nIn ASCENT & LANDING, enter the coordinates and select LAND AT SITE. Watch fuel and speed. After a soft landing press E to walk, then return to the hatch and press F to board."));
	Note(TEXT("06    SUPPLY THE NEXT LAUNCH\nIn Career, deploy the outpost and send the first cargo using the mission panel. Press Q to check workers, power and storage. After automatic deliveries and production, use locally made parts for the next launch."));
	Note(TEXT("OPTIONAL    REACH DUSTMOON\nSelect Dustmoon on the map. Use 6 to preview the transfer. Compare required and available delta-v before starting with 7. Check the capture orbit on arrival."));
	Note(TEXT("Esc pauses flight. F6 saves the world. Shift + F6 loads the quick save after confirmation. Retry last launch restores the world to its last launch checkpoint."));
}
