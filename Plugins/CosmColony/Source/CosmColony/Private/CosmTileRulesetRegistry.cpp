#include "CosmTileRulesetRegistry.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "CosmTileRuleset.h"

namespace
{
	void SortNames(TArray<FName>& Names)
	{
		Names.Sort([](const FName& A, const FName& B)
		{
			return A.ToString() < B.ToString();
		});
	}
}

bool UCosmTileRulesetRegistry::IsStockRulesetId(FName RulesetId)
{
	return RulesetId == TEXT("default") || RulesetId == TEXT("earthlike")
		|| RulesetId == TEXT("airless") || RulesetId == TEXT("frozen")
		|| RulesetId == TEXT("volcanic");
}

void UCosmTileRulesetRegistry::RecordDiagnostic(const FString& Message)
{
	Diagnostics.Add(Message);
	if (Diagnostics.Num() > 64)
	{
		Diagnostics.RemoveAt(0);
	}
	UE_LOG(LogTemp, Warning, TEXT("CosmColony ruleset: %s"), *Message);
}

bool UCosmTileRulesetRegistry::RegisterRuleset(
	UCosmTileRuleset* Ruleset, bool bReplaceExisting)
{
	if (!Ruleset)
	{
		RecordDiagnostic(TEXT("refused to register a null ruleset"));
		return false;
	}
	if (Ruleset->RulesetId.IsNone())
	{
		RecordDiagnostic(FString::Printf(
			TEXT("ruleset '%s' has no RulesetId"), *Ruleset->GetName()));
		return false;
	}

	if (const TObjectPtr<UCosmTileRuleset>* Existing = RulesetsById.Find(Ruleset->RulesetId))
	{
		if (*Existing == Ruleset)
		{
			return true;
		}
		if (*Existing && !bReplaceExisting)
		{
			RecordDiagnostic(FString::Printf(
				TEXT("ruleset '%s' is already registered by '%s'; keeping it"),
				*Ruleset->RulesetId.ToString(), *(*Existing)->GetName()));
			return false;
		}
	}

	RulesetsById.Add(Ruleset->RulesetId, Ruleset);
	return true;
}

bool UCosmTileRulesetRegistry::UnregisterRuleset(FName RulesetId)
{
	return RulesetsById.Remove(RulesetId) > 0;
}

UCosmTileRuleset* UCosmTileRulesetRegistry::FindRuleset(FName RulesetId) const
{
	if (RulesetId.IsNone())
	{
		return nullptr;
	}
	const TObjectPtr<UCosmTileRuleset>* Found = RulesetsById.Find(RulesetId);
	return Found ? Found->Get() : nullptr;
}

UCosmTileRuleset* UCosmTileRulesetRegistry::FindOrCreateStockRuleset(FName RulesetId)
{
	if (UCosmTileRuleset* Existing = FindRuleset(RulesetId))
	{
		return Existing;
	}
	if (!IsStockRulesetId(RulesetId))
	{
		return nullptr;
	}
	UCosmTileRuleset* Created = UCosmTileRuleset::CreateStockVariant(this, RulesetId);
	if (Created)
	{
		RulesetsById.Add(Created->RulesetId, Created);
	}
	return Created;
}

TArray<FName> UCosmTileRulesetRegistry::GetRulesetIds() const
{
	TArray<FName> Ids;
	RulesetsById.GetKeys(Ids);
	SortNames(Ids);
	return Ids;
}

void UCosmTileRulesetRegistry::Reset()
{
	RulesetsById.Reset();
	Diagnostics.Reset();
	bContentScanned = false;
}

int32 UCosmTileRulesetRegistry::LoadContentRulesets()
{
	if (bContentScanned)
	{
		return 0;
	}
	bContentScanned = true;

	FAssetRegistryModule& AssetRegistryModule =
		FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
	IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

	TArray<FAssetData> Assets;
	AssetRegistry.GetAssetsByClass(
		UCosmTileRuleset::StaticClass()->GetClassPathName(), Assets, true);
	// Deterministic first-wins order for content packs that accidentally ship
	// two assets with the same RulesetId.
	Assets.Sort([](const FAssetData& A, const FAssetData& B)
	{
		return A.GetObjectPathString() < B.GetObjectPathString();
	});

	int32 Registered = 0;
	for (const FAssetData& Asset : Assets)
	{
		UCosmTileRuleset* Ruleset = Cast<UCosmTileRuleset>(Asset.GetAsset());
		if (!Ruleset || Ruleset->RulesetId.IsNone())
		{
			continue;
		}
		if (RegisterRuleset(Ruleset, false))
		{
			++Registered;
		}
	}
	return Registered;
}