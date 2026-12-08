#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "CosmTileRulesetRegistry.generated.h"

class UCosmTileRuleset;

/**
 * Runtime registry of colony tile rulesets.
 *
 * Resolution order:
 *   1. Content-pack assets found by the asset registry (or registered at runtime
 *      by a mod through UCosmColonySubsystem::RegisterRuleset).
 *   2. Built-in stock variants (default/earthlike/airless/frozen/volcanic).
 *
 * Ruleset ids are stable content ids; the registry never branches on a planet
 * name, so the same ruleset can be shared by any number of worlds.
 */
UCLASS(BlueprintType)
class COSMCOLONY_API UCosmTileRulesetRegistry : public UObject
{
	GENERATED_BODY()

public:
	/** Scan the asset registry for UCosmTileRuleset assets and register them by RulesetId. */
	int32 LoadContentRulesets();

	/**
	 * Register one ruleset. Returns false for a null/id-less ruleset or when the
	 * id already exists and bReplaceExisting is false.
	 */
	UFUNCTION(BlueprintCallable, Category = "Cosm|Colony|Ruleset")
	bool RegisterRuleset(UCosmTileRuleset* Ruleset, bool bReplaceExisting = false);

	UFUNCTION(BlueprintCallable, Category = "Cosm|Colony|Ruleset")
	bool UnregisterRuleset(FName RulesetId);

	UFUNCTION(BlueprintPure, Category = "Cosm|Colony|Ruleset")
	UCosmTileRuleset* FindRuleset(FName RulesetId) const;

	/** Find a ruleset or create the matching stock variant. Unknown ids return null. */
	UCosmTileRuleset* FindOrCreateStockRuleset(FName RulesetId);

	UFUNCTION(BlueprintPure, Category = "Cosm|Colony|Ruleset")
	TArray<FName> GetRulesetIds() const;

	UFUNCTION(BlueprintPure, Category = "Cosm|Colony|Ruleset")
	const TArray<FString>& GetDiagnostics() const { return Diagnostics; }

	void Reset();

	/** True for the five built-in archetypes. */
	static bool IsStockRulesetId(FName RulesetId);

private:
	void RecordDiagnostic(const FString& Message);

	UPROPERTY(Transient)
	TMap<FName, TObjectPtr<UCosmTileRuleset>> RulesetsById;

	TArray<FString> Diagnostics;

	/** Content scan is idempotent per registry; runtime registration may still add more. */
	bool bContentScanned = false;
};