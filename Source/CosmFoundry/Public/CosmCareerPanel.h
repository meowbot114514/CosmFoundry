#pragma once

#include "CoreMinimal.h"

class UGameInstance;
class SWidget;

/** Self-collapsing mission panel; safe to install before choosing a mode. */
TSharedRef<SWidget> MakeCosmCareerPanel(UGameInstance& Instance);
