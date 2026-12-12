#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class UCosmPlayMenuSubsystem;
class SVerticalBox;
class STextBlock;
class SScrollBox;

class SCosmPlayMenu final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCosmPlayMenu) {}
	SLATE_END_ARGS()
	void Construct(const FArguments& Args, UCosmPlayMenuSubsystem& Owner);
	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FReply OnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;
	void RequestLoad(const FString& Slot);

private:
	void Home();
	void NewGame();
	void Slots(bool bSave);
	void Settings();
	void Guide();
	void Confirm(const FString& Question, TFunction<void()> Action);
	void Save(const FString& Slot);
	void ResetPage(const FString& Heading);
	void Note(const FString& Text);
	void Button(const FString& Label, TFunction<void()> Action, bool bPrimary = false);
	void Back();

	TWeakObjectPtr<UCosmPlayMenuSubsystem> Session;
	TSharedPtr<SVerticalBox> Body;
	TSharedPtr<SScrollBox> Scroll;
	TSharedPtr<STextBlock> Heading;
	TSharedPtr<STextBlock> Feedback;
	bool bHome = true;
};
