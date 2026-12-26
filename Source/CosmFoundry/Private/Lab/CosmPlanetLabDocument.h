#pragma once

#include "CoreMinimal.h"
#include "CosmPlanetTypes.h"
#include "UObject/StrongObjectPtr.h"

/** Only recipe snapshots enter history. Meshes, caches and other bodies never do. */
struct FCosmPlanetLabDocument
{
	TStrongObjectPtr<UPlanetDefinition> Source;
	FName Body;
	FString SystemPath;
	FString SourceText;
	FString LastBackup;
	FCosmPlanetRecipe Draft;
	TArray<FCosmPlanetRecipe> Undo, Redo;
	TSet<FString> Locks;

	bool Open(const FString& Path, FName InBody, FString& Error);
	void Commit(const FCosmPlanetRecipe& Before);
	bool Travel(bool bUndo);
	void Reroll(const FCosmPlanetParameter* Only = nullptr);
	bool SavePreset(const FString& Path) const;
	bool LoadPreset(const FString& Path, FString& Error);
	bool WriteSystem(const FString& ExportPath, bool bApply, FString& Error);
};
