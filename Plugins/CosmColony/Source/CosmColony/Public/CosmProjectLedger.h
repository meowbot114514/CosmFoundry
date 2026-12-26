#pragma once

#include "CoreMinimal.h"
#include "CosmColonyState.h"

class UCosmColonySubsystem;

/** A project bin is separate from ordinary storage. Only this ledger transfers between them. */
struct COSMCOLONY_API FCosmProjectLedger
{
	static bool Plan(UCosmColonySubsystem& Colony, FName Body, const FCosmTileId& Pad, FGuid Id,
		const TMap<FName, double>& Required, FString& Error);
	static bool Cancel(UCosmColonySubsystem& Colony, FName Body, const FCosmTileId& Pad, FGuid Id, FString& Error);
	static bool Validate(const TArray<FCosmBodyColonyState>& Bodies, FGuid Id, const FCosmTileId& Pad,
		const TMap<FName, double>& Required, FString& Error);
	static double Missing(const FCosmTileState& Tile);

	/** Atomically turn a full bin plus any additional supplies into a normal rollout hold. */
	static bool Rollout(UCosmColonySubsystem& Colony, FName Body, const FCosmTileId& Pad, FGuid ProjectId,
		FGuid Request, const TMap<FName, double>& Supplies, FString& Error);
	static void Finish(UCosmColonySubsystem& Colony, FName Body, const FCosmTileId& Pad, FGuid ProjectId,
		FGuid Request, bool bCommitted);
};
