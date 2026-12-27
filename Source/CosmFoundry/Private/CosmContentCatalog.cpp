#include "CosmContentCatalog.h"

#include "Algo/AllOf.h"
#include "CosmBuildManager.h"
#include "CosmColonyTypes.h"
#include "CosmVesselPartCatalog.h"
#include "CosmVesselTypes.h"
#include "Dom/JsonObject.h"
#include "Engine/GameInstance.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

DEFINE_LOG_CATEGORY_STATIC(LogCosmContent, Log, All);

const FName UCosmContentCatalog::StockSystemId(TEXT("cosmfoundry.base:foundry"));
const FName UCosmContentCatalog::StockBuildingId(TEXT("Habitat"));

namespace
{
	const FName StockPackageId(TEXT("cosmfoundry.base"));
	const TCHAR* StockPrefix = TEXT("cosmfoundry.base:");

	bool ReadObject(const FString& Path, TSharedPtr<FJsonObject>& OutObject)
	{
		FString Json;
		return FFileHelper::LoadFileToString(Json, *Path)
			&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), OutObject)
			&& OutObject.IsValid();
	}

	bool IsId(const FString& Value, bool bAllowDots)
	{
		if (Value.IsEmpty() || Value.Len() > 100)
		{
			return false;
		}
		for (TCHAR Ch : Value)
		{
			if ((Ch < TEXT('a') || Ch > TEXT('z')) && (Ch < TEXT('0') || Ch > TEXT('9'))
				&& Ch != TEXT('_') && Ch != TEXT('-') && (!bAllowDots || Ch != TEXT('.')))
			{
				return false;
			}
		}
		return true;
	}

	bool IsVersion(const FString& Value)
	{
		TArray<FString> Sections;
		Value.ParseIntoArray(Sections, TEXT("."), false);
		return Sections.Num() == 3 && Algo::AllOf(Sections, [](const FString& Section)
		{
			return !Section.IsEmpty() && Algo::AllOf(Section, [](TCHAR Ch) { return Ch >= TEXT('0') && Ch <= TEXT('9'); });
		});
	}

	FName StockAlias(FName Id)
	{
		FString Name = Id.ToString();
		if (Name.RemoveFromStart(StockPrefix))
		{
			return FName(*Name);
		}
		return Id;
	}

	bool ReadOptionalNumber(const FJsonObject& Json, const TCHAR* Field, double Min, double Max, double& Out)
	{
		return !Json.HasField(Field) || (Json.TryGetNumberField(Field, Out) && FMath::IsFinite(Out) && Out >= Min && Out <= Max);
	}

	bool ReadRates(const FJsonObject& Json, const TCHAR* Field, TMap<FName, double>& Out)
	{
		if (!Json.HasField(Field))
		{
			return true;
		}
		const TSharedPtr<FJsonObject>* Map = nullptr;
		if (!Json.TryGetObjectField(Field, Map))
		{
			return false;
		}
		for (const auto& Entry : (*Map)->Values)
		{
			double Rate = 0.0;
			if (!Entry.Value->TryGetNumber(Rate) || !FMath::IsFinite(Rate) || Rate < 0.0)
			{
				return false;
			}
			Out.Add(FName(*Entry.Key), Rate);
		}
		return true;
	}

	bool ReadPartVector(const TArray<TSharedPtr<FJsonValue>>& Values, FVector& Out)
	{
		return Values.Num() == 3 && Values[0]->TryGetNumber(Out.X) && Values[1]->TryGetNumber(Out.Y)
			&& Values[2]->TryGetNumber(Out.Z) && !Out.ContainsNaN();
	}

	bool ReadFlightHardware(const FJsonObject& Json, UPartDefinition& Part)
	{
		if (!ReadOptionalNumber(Json, TEXT("rcs_thrust_n"), 0.0, 1.e10, Part.RcsThrustN)
			|| !ReadOptionalNumber(Json, TEXT("rcs_isp_s"), 1.0, 1.e6, Part.RcsIspSec)) { return false; }
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (Json.HasField(TEXT("rcs_jet_directions")))
		{
			if (!Json.TryGetArrayField(TEXT("rcs_jet_directions"), Values)) { return false; }
			Part.RcsJetDirections.Reset(Values->Num());
			for (const auto& Value : *Values)
			{
				const TArray<TSharedPtr<FJsonValue>>* Axis = nullptr;
				FVector Direction;
				if (!Value->TryGetArray(Axis) || !ReadPartVector(*Axis, Direction) || !Direction.Normalize()) { return false; }
				Part.RcsJetDirections.Add(Direction);
			}
		}
		if (Json.HasField(TEXT("docking_size")))
		{
			FString Size;
			if (!Json.TryGetStringField(TEXT("docking_size"), Size)) { return false; }
			Part.DockingSize = FName(*Size);
		}
		if (Json.HasField(TEXT("docking_offset_m")) && (!Json.TryGetArrayField(TEXT("docking_offset_m"), Values)
			|| !ReadPartVector(*Values, Part.DockingOffsetM))) { return false; }
		if (Json.HasField(TEXT("docking_normal")) && (!Json.TryGetArrayField(TEXT("docking_normal"), Values)
			|| !ReadPartVector(*Values, Part.DockingNormal) || !Part.DockingNormal.Normalize())) { return false; }
		return true;
	}

	bool ReadFootprint(const FJsonObject& Json, FVector& Out)
	{
		if (!Json.HasField(TEXT("footprint_m")))
		{
			return true;
		}
		const TArray<TSharedPtr<FJsonValue>>* Dimensions = nullptr;
		return Json.TryGetArrayField(TEXT("footprint_m"), Dimensions) && Dimensions->Num() == 3
			&& (*Dimensions)[0]->TryGetNumber(Out.X) && (*Dimensions)[1]->TryGetNumber(Out.Y)
			&& (*Dimensions)[2]->TryGetNumber(Out.Z) && !Out.ContainsNaN() && Out.GetMin() > 0.0;
	}
}

struct UCosmContentCatalog::FPackage
{
	struct FDefinition
	{
		FName Id;
		FString Kind;
		FString Path;
	};

	FName Id;
	FString Version;
	TMap<FName, FString> Dependencies;
	TArray<FDefinition> Definitions;

	bool Read(const FString& Directory, FString& OutError)
	{
		TSharedPtr<FJsonObject> Manifest;
		double Schema = 0.0;
		FString Name;
		const TArray<TSharedPtr<FJsonValue>>* Contents = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Requires = nullptr;
		if (!ReadObject(Directory / TEXT("manifest.json"), Manifest)
			|| !Manifest->TryGetNumberField(TEXT("schema"), Schema) || Schema != 1.0
			|| !Manifest->TryGetStringField(TEXT("package_id"), Name) || !IsId(Name, true)
			|| !Manifest->TryGetStringField(TEXT("version"), Version) || !IsVersion(Version)
			|| !Manifest->TryGetArrayField(TEXT("definitions"), Contents)
			|| !Manifest->TryGetArrayField(TEXT("dependencies"), Requires))
		{
			OutError = TEXT("Invalid schema 1 manifest header");
			return false;
		}
		Id = FName(*Name);
		for (const TSharedPtr<FJsonValue>& Value : *Requires)
		{
			const TSharedPtr<FJsonObject>* Entry = nullptr;
			FString RequiredId, RequiredVersion;
			if (!Value->TryGetObject(Entry) || !(*Entry)->TryGetStringField(TEXT("package_id"), RequiredId)
				|| !IsId(RequiredId, true) || !(*Entry)->TryGetStringField(TEXT("version"), RequiredVersion)
				|| !IsVersion(RequiredVersion) || Dependencies.Contains(FName(*RequiredId)))
			{
				OutError = TEXT("Invalid or duplicate package dependency");
				return false;
			}
			Dependencies.Add(FName(*RequiredId), MoveTemp(RequiredVersion));
		}

		TSet<FName> Ids;
		for (const TSharedPtr<FJsonValue>& Value : *Contents)
		{
			const TSharedPtr<FJsonObject>* Entry = nullptr;
			FString IdText, Prefix, Key, Kind, RelativePath;
			if (!Value->TryGetObject(Entry) || !(*Entry)->TryGetStringField(TEXT("id"), IdText)
				|| !IdText.Split(TEXT(":"), &Prefix, &Key) || Prefix != Name || !IsId(Key, false)
				|| !(*Entry)->TryGetStringField(TEXT("kind"), Kind)
				|| !(*Entry)->TryGetStringField(TEXT("file"), RelativePath) || !FPaths::IsRelative(RelativePath))
			{
				OutError = FString::Printf(TEXT("Invalid definition entry '%s'"), *IdText);
				return false;
			}
			FString Path = FPaths::ConvertRelativePathToFull(Directory, RelativePath);
			const FName DefinitionId(*IdText);
			if (!FPaths::CollapseRelativeDirectories(Path) || !FPaths::IsUnderDirectory(Path, Directory)
				|| Ids.Contains(DefinitionId))
			{
				OutError = FString::Printf(TEXT("Duplicate definition or invalid path for '%s'"), *IdText);
				return false;
			}
			Ids.Add(DefinitionId);
			Definitions.Add({DefinitionId, MoveTemp(Kind), MoveTemp(Path)});
		}
		return true;
	}
};

void UCosmContentCatalog::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	RegisterStock();

	FString Root = FPaths::ProjectDir() / TEXT("Mods");
	FParse::Value(FCommandLine::Get(), TEXT("CosmModsDir="), Root);
	Root = FPaths::ConvertRelativePathToFull(Root);
	TArray<FString> Names;
	IFileManager::Get().FindFiles(Names, *(Root / TEXT("*")), false, true);
	Names.Sort();
	TArray<FString> Directories;
	for (const FString& Name : Names)
	{
		const FString Directory = Root / Name;
		if (IFileManager::Get().FileExists(*(Directory / TEXT("manifest.json"))))
		{
			Directories.Add(Directory);
		}
	}
	RegisterPackageDirectories(Directories);
}

UCosmContentCatalog* UCosmContentCatalog::Get(const UObject& WorldContext)
{
	const UWorld* World = WorldContext.GetWorld();
	UGameInstance* Instance = World ? World->GetGameInstance() : nullptr;
	return Instance ? Instance->GetSubsystem<UCosmContentCatalog>() : nullptr;
}

void UCosmContentCatalog::RegisterStock()
{
	for (FName Id : CosmPartCatalog::GetPartIds())
	{
		if (UPartDefinition* Part = CosmPartCatalog::CreatePart(this, Id))
		{
			Parts.Add(Id, Part);
			PartList.Add(Part);
		}
	}
	for (const TCHAR* BuildingId : {
		TEXT("Habitat"), TEXT("Solar"), TEXT("WaterExtractor"),
		TEXT("MetalMine"), TEXT("ConcretePlant"),
		TEXT("Farm"), TEXT("RareMine"), TEXT("PrecisionFactory"), TEXT("PropellantPlant"),
		TEXT("ConsumerFactory"), TEXT("AirRecycler"),
		TEXT("CommandCenter"), TEXT("Mine"), TEXT("ResearchLab"),
		TEXT("ProductionZone"), TEXT("TransportLauncher"),
		TEXT("LaunchPad"), TEXT("Hangar"), TEXT("RadarStation") })
	{
		const FName Id(BuildingId);
		Buildings.Add(Id, UCosmBuildManager::CreateStockBuilding(this, Id));
	}
	Systems.Add(StockSystemId, FPaths::ProjectConfigDir() / TEXT("CosmSystem.json"));
	Crafts.Add(FName(TEXT("cosmfoundry.base:cf25_pathfinder")),
		FPaths::ProjectContentDir() / TEXT("StockCrafts/cf25_pathfinder.json"));
	Crafts.Add(FName(TEXT("cosmfoundry.base:d01_dock")),
		FPaths::ProjectContentDir() / TEXT("StockCrafts/d01_dock.json"));
	Packages.Add(StockPackageId, {TEXT("0.2.0"), {}});
}

void UCosmContentCatalog::RegisterPackageDirectories(const TArray<FString>& Directories)
{
	const auto Report = [this](const FString& Error)
	{
		Diagnostics.Add(Error);
		UE_LOG(LogCosmContent, Warning, TEXT("%s"), *Error);
	};
	TArray<FPackage> Pending;
	TMap<FName, int32> Counts;
	for (const FString& Directory : Directories)
	{
		FPackage Package;
		FString Error;
		if (!Package.Read(Directory, Error))
		{
			Report(FString::Printf(TEXT("%s: %s"), *Directory, *Error));
			continue;
		}
		++Counts.FindOrAdd(Package.Id);
		Pending.Add(MoveTemp(Package));
	}
	Pending.RemoveAll([&](const FPackage& Package)
	{
		if (Counts.FindChecked(Package.Id) == 1 && !Packages.Contains(Package.Id))
		{
			return false;
		}
		Report(FString::Printf(TEXT("Duplicate package '%s'"), *Package.Id.ToString()));
		return true;
	});

	bool bProgress = true;
	while (!Pending.IsEmpty() && bProgress)
	{
		bProgress = false;
		for (int32 Index = 0; Index < Pending.Num();)
		{
			const FPackage& Package = Pending[Index];
			FString Error;
			if (!ValidatePackages(Package.Dependencies, Error))
			{
				++Index;
				continue;
			}
			if (!RegisterPackage(Package, Error))
			{
				Report(FString::Printf(TEXT("Package '%s': %s"), *Package.Id.ToString(), *Error));
			}
			Pending.RemoveAt(Index);
			bProgress = true;
		}
	}
	for (const FPackage& Package : Pending)
	{
		FString Error;
		ValidatePackages(Package.Dependencies, Error);
		Report(FString::Printf(TEXT("Package '%s' cannot be ordered: %s"), *Package.Id.ToString(), *Error));
	}
}

bool UCosmContentCatalog::RegisterPackage(const FPackage& Package, FString& OutError)
{
	TArray<UPartDefinition*> NewParts;
	TArray<UBuildingDefinition*> NewBuildings;
	TMap<FName, FString> NewSystems, NewCrafts;
	for (const FPackage::FDefinition& Entry : Package.Definitions)
	{
		TSharedPtr<FJsonObject> Json;
		bool bValid = ReadObject(Entry.Path, Json);
		if (bValid && Entry.Kind == TEXT("part"))
		{
			FString BaseId;
			const UPartDefinition* Base = Json->TryGetStringField(TEXT("base_part"), BaseId) ? ResolvePart(FName(*BaseId)) : nullptr;
			bValid = Base != nullptr;
			if (Base)
			{
				UPartDefinition* Part = DuplicateObject<UPartDefinition>(Base, this, MakeUniqueObjectName(this, UPartDefinition::StaticClass()));
				Part->PartId = Entry.Id;
				FString Label;
				Part->DisplayName = FText::FromString(Json->TryGetStringField(TEXT("display_name"), Label) ? Label : Entry.Id.ToString());
				bValid = ReadOptionalNumber(*Json, TEXT("dry_mass_kg"), 0.001, 1.0e9, Part->Physics.DryMassKg)
					&& ReadOptionalNumber(*Json, TEXT("max_thrust_n"), 0.0, 1.0e10, Part->Engine.MaxThrustN)
					&& ReadOptionalNumber(*Json, TEXT("isp_s"), 1.0, 1.0e6, Part->Engine.IspSec)
					&& ReadOptionalNumber(*Json, TEXT("fuel_capacity_kg"), 0.0, 1.0e9, Part->Tank.CapacityKg)
					&& ReadFlightHardware(*Json, *Part);
				NewParts.Add(Part);
			}
		}
		else if (bValid && Entry.Kind == TEXT("building"))
		{
			UBuildingDefinition* Building = NewObject<UBuildingDefinition>(this);
			Building->BuildingId = Entry.Id;
			FString Label;
			Building->DisplayName = FText::FromString(Json->TryGetStringField(TEXT("display_name"), Label) ? Label : Entry.Id.ToString());
			bValid = ReadFootprint(*Json, Building->FootprintM)
				&& ReadOptionalNumber(*Json, TEXT("max_slope_deg"), 0.0, 90.0, Building->MaxSlopeDeg)
				&& ReadOptionalNumber(*Json, TEXT("min_spacing_m"), 0.0, 1.0e6, Building->MinSpacingM)
				&& ReadOptionalNumber(*Json, TEXT("build_time_s"), 0.0, 1.0e9, Building->BuildTimeSec)
				&& ReadRates(*Json, TEXT("build_cost"), Building->BuildCost)
				&& ReadRates(*Json, TEXT("production_per_s"), Building->ProductionPerSec)
				&& ReadRates(*Json, TEXT("consumption_per_s"), Building->ConsumptionPerSec);
			NewBuildings.Add(Building);
		}
		else if (bValid && Entry.Kind == TEXT("system"))
		{
			const TArray<TSharedPtr<FJsonValue>>* Bodies = nullptr;
			bValid = Json->TryGetArrayField(TEXT("bodies"), Bodies) && !Bodies->IsEmpty();
			NewSystems.Add(Entry.Id, Entry.Path);
		}
		else if (bValid && Entry.Kind == TEXT("craft"))
		{
			const TArray<TSharedPtr<FJsonValue>>* CraftParts = nullptr;
			bValid = Json->TryGetArrayField(TEXT("parts"), CraftParts) && !CraftParts->IsEmpty();
			NewCrafts.Add(Entry.Id, Entry.Path);
		}
		else
		{
			bValid = false;
		}
		if (!bValid)
		{
			OutError = FString::Printf(TEXT("Invalid %s definition '%s' in '%s'"), *Entry.Kind, *Entry.Id.ToString(), *Entry.Path);
			return false;
		}
	}

	for (UPartDefinition* Part : NewParts)
	{
		Parts.Add(Part->PartId, Part);
		PartList.Add(Part);
	}
	for (UBuildingDefinition* Building : NewBuildings)
	{
		Buildings.Add(Building->BuildingId, Building);
	}
	Systems.Append(MoveTemp(NewSystems));
	Crafts.Append(MoveTemp(NewCrafts));
	Packages.Add(Package.Id, {Package.Version, Package.Dependencies});
	UE_LOG(LogCosmContent, Display, TEXT("Registered package %s %s (%d definitions)"),
		*Package.Id.ToString(), *Package.Version, Package.Definitions.Num());
	return true;
}

UPartDefinition* UCosmContentCatalog::ResolvePart(FName Id) const
{
	return Parts.FindRef(StockAlias(Id));
}

UBuildingDefinition* UCosmContentCatalog::ResolveBuilding(FName Id) const
{
	return Buildings.FindRef(StockAlias(Id));
}

const FString* UCosmContentCatalog::ResolveSystem(FName Id) const
{
	return Systems.Find(Id);
}

const FString* UCosmContentCatalog::ResolveCraft(FName Id) const
{
	return Crafts.Find(Id);
}

void UCosmContentCatalog::CollectPackagesFor(FName DefinitionId, TMap<FName, FString>& OutPackages) const
{
	FString Package, Key;
	if (DefinitionId.ToString().Split(TEXT(":"), &Package, &Key))
	{
		CollectPackage(FName(*Package), OutPackages);
	}
}

void UCosmContentCatalog::CollectPackage(FName PackageId, TMap<FName, FString>& OutPackages) const
{
	const FInstalledPackage* Package = Packages.Find(PackageId);
	if (!Package || PackageId == StockPackageId || OutPackages.Contains(PackageId))
	{
		return;
	}
	OutPackages.Add(PackageId, Package->Version);
	for (const auto& Dependency : Package->Dependencies)
	{
		CollectPackage(Dependency.Key, OutPackages);
	}
}

bool UCosmContentCatalog::ValidatePackages(const TMap<FName, FString>& RequiredPackages, FString& OutError) const
{
	OutError.Reset();
	for (const auto& Required : RequiredPackages)
	{
		const FInstalledPackage* Installed = Packages.Find(Required.Key);
		if (!Installed || Installed->Version != Required.Value)
		{
			OutError = FString::Printf(TEXT("Requires package '%s' version %s (installed: %s)"),
				*Required.Key.ToString(), *Required.Value, Installed ? *Installed->Version : TEXT("missing"));
			return false;
		}
	}
	return true;
}
