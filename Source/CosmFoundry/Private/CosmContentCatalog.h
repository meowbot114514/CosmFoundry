#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "CosmContentCatalog.generated.h"

class UBuildingDefinition;
class UPartDefinition;

/** Session catalog built from the stock definitions and installed data packs. */
UCLASS()
class UCosmContentCatalog : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	static UCosmContentCatalog* Get(const UObject& WorldContext);

	static const FName StockSystemId;
	static const FName StockBuildingId;

	UPartDefinition* ResolvePart(FName Id) const;
	UBuildingDefinition* ResolveBuilding(FName Id) const;
	const FString* ResolveSystem(FName Id) const;
	const FString* ResolveCraft(FName Id) const;
	FName GetActiveSystemId() const { return ActiveSystemId; }
	void SetActiveSystemId(FName Id) { ActiveSystemId = Id; }
	const TArray<TObjectPtr<UPartDefinition>>& ListParts() const { return PartList; }
	const TArray<FString>& GetDiagnostics() const { return Diagnostics; }

	/** Collect the versions of the owner and its dependencies for a used definition. */
	void CollectPackagesFor(FName DefinitionId, TMap<FName, FString>& OutPackages) const;
	bool ValidatePackages(const TMap<FName, FString>& RequiredPackages, FString& OutError) const;

private:
	struct FPackage;
	struct FInstalledPackage
	{
		FString Version;
		TMap<FName, FString> Dependencies;
	};

	void RegisterStock();
	void RegisterPackageDirectories(const TArray<FString>& Directories);
	bool RegisterPackage(const FPackage& Package, FString& OutError);
	void CollectPackage(FName PackageId, TMap<FName, FString>& OutPackages) const;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UPartDefinition>> PartList;

	UPROPERTY(Transient)
	TMap<FName, TObjectPtr<UPartDefinition>> Parts;

	UPROPERTY(Transient)
	TMap<FName, TObjectPtr<UBuildingDefinition>> Buildings;

	TMap<FName, FString> Systems;
	TMap<FName, FString> Crafts;
	TMap<FName, FInstalledPackage> Packages;
	FName ActiveSystemId;
	TArray<FString> Diagnostics;
};
