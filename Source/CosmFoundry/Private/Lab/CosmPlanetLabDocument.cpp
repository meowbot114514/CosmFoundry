#include "CosmPlanetLabDocument.h"

#include "CosmSystemLoader.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	using FRecipe = FCosmPlanetRecipe;

	bool ReadObject(const FString& Text, TSharedPtr<FJsonObject>& Root)
	{
		return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) && Root.IsValid();
	}

	FString ToJson(const TSharedRef<FJsonObject>& Root)
	{
		FString Text;
		FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&Text));
		return Text;
	}

	bool WriteFile(const FString& Path, const FString& Text)
	{
		return IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true)
			&& FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}
}

bool FCosmPlanetLabDocument::Open(const FString& Path, FName InBody, FString& Error)
{
	TArray<FCosmSystemBodyDef> Bodies;
	TArray<TObjectPtr<UPlanetDefinition>> Planets;
	FName Home;
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *Path)
		|| !CosmSystemLoader::LoadSystem(GetTransientPackage(), Path, Bodies, Home, Planets, Error))
	{
		if (Error.IsEmpty()) { Error = TEXT("Cannot read system JSON"); }
		return false;
	}
	for (const auto& B : Bodies)
	{
		if (B.Name != InBody || !B.PlanetDefinition || !B.PlanetDefinition->Recipe.IsLayered()) { continue; }
		Source.Reset(B.PlanetDefinition);
		Body = InBody;
		SystemPath = Path;
		SourceText = MoveTemp(Text);
		Draft = Source->Recipe;
		Undo.Reset();
		Redo.Reset();
		Locks.Reset();
		return true;
	}
	Error = TEXT("No matching v2 body in this system");
	return false;
}

void FCosmPlanetLabDocument::Commit(const FRecipe& Before)
{
	if (Before.CacheKey() == Draft.CacheKey()) { return; }
	if (Undo.Num() == 40) { Undo.RemoveAt(0); }
	Undo.Add(Before);
	Redo.Reset();
}

bool FCosmPlanetLabDocument::Travel(bool bUndo)
{
	auto& From = bUndo ? Undo : Redo;
	if (From.IsEmpty()) { return false; }
	(bUndo ? Redo : Undo).Add(Draft);
	Draft = From.Pop();
	return true;
}

void FCosmPlanetLabDocument::Reroll(const FCosmPlanetParameter* Only)
{
	const FRecipe Before = Draft;
	const bool bAll = !Only || Only->Field == &FRecipe::NoiseSeed;
	if (bAll) { Draft.NoiseSeed = FMath::RandRange(1, 999999999); }
	for (const auto& P : FRecipe::Parameters())
	{
		if (P.Field == &FRecipe::NoiseSeed || !FString(P.Group).Equals(TEXT("Seeds"))) { continue; }
		if (bAll)
		{
			Draft.*P.Field = Locks.Contains(P.Key) ? Before.Resolve(Before.*P.Field) : 0;
		}
		else if (P.Field == Only->Field)
		{
			Draft.*P.Field = FMath::RandRange(1, 999999999);
		}
	}
	Commit(Before);
}

bool FCosmPlanetLabDocument::SavePreset(const FString& Path) const
{
	auto Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("format"), TEXT("CosmPlanetRecipe"));
	Root->SetNumberField(TEXT("version"), FRecipe::Version);
	Root->SetStringField(TEXT("style"), Source->SurfaceProfile.StyleId.ToString());
	for (const auto& P : FRecipe::Parameters())
	{
		if (P.Supports(Draft)) { Root->SetNumberField(P.Key, Draft.*P.Field); }
	}
	const FString Temp = Path + TEXT(".tmp");
	return WriteFile(Temp, ToJson(Root)) && IFileManager::Get().Move(*Path, *Temp);
}

bool FCosmPlanetLabDocument::LoadPreset(const FString& Path, FString& Error)
{
	TSharedPtr<FJsonObject> Root;
	FString Text, Format, Style;
	double Version = 0;
	if (!FFileHelper::LoadFileToString(Text, *Path) || !ReadObject(Text, Root)
		|| !Root->TryGetStringField(TEXT("format"), Format) || Format != TEXT("CosmPlanetRecipe")
		|| !Root->TryGetNumberField(TEXT("version"), Version) || Version != FRecipe::Version
		|| !Root->TryGetStringField(TEXT("style"), Style) || Style != Source->SurfaceProfile.StyleId.ToString())
	{
		Error = TEXT("Preset missing, invalid or for another surface type");
		return false;
	}
	FRecipe Next = Draft;
	for (const auto& P : FRecipe::Parameters())
	{
		if (!P.Supports(Next)) { continue; }
		double& V = Next.*P.Field;
		if (!Root->HasField(P.Key))
		{
			if (P.bOptional) { V = P.Default; continue; }
			Error = FString(TEXT("Invalid preset field: ")) + P.Key;
			return false;
		}
		if (!Root->TryGetNumberField(P.Key, V) || !FMath::IsFinite(V) || V < P.Min || V > P.Max
			|| (P.Step >= 1 && FMath::FloorToDouble(V) != V))
		{
			Error = FString(TEXT("Invalid preset field: ")) + P.Key;
			return false;
		}
	}
	const auto Before = Draft;
	Draft = Next;
	Commit(Before);
	return true;
}

bool FCosmPlanetLabDocument::WriteSystem(const FString& ExportPath, bool bApply, FString& Error)
{
	// Never serialize the transient definition. Its legacy noise stack was converted to metres.
	TSharedPtr<FJsonObject> Root;
	FString Live;
	if (!FFileHelper::LoadFileToString(Live, *SystemPath) || !Live.Equals(SourceText, ESearchCase::CaseSensitive) || !ReadObject(Live, Root))
	{
		Error = TEXT("Source changed. Reopen the body before publishing.");
		return false;
	}
	bool bFound = false;
	for (const auto& Value : Root->GetArrayField(TEXT("bodies")))
	{
		const auto& Entry = Value->AsObject();
		if (FName(*Entry->GetStringField(TEXT("name"))) != Body) { continue; }
		const auto& Planet = Entry->GetObjectField(TEXT("planet"));
		const auto& Generation = Planet->GetObjectField(TEXT("generation"));
		for (const auto& P : FRecipe::Parameters())
		{
			if (P.Supports(Draft) && Draft.*P.Field != Source->Recipe.*P.Field)
			{
				(P.bPlanetField ? Planet : Generation)->SetNumberField(P.Key, Draft.*P.Field);
			}
		}
		bFound = true;
		break;
	}
	if (!bFound || (!bApply && FPaths::IsSamePath(ExportPath, SystemPath)))
	{
		Error = TEXT("Invalid export target");
		return false;
	}
	const FString Path = bApply ? SystemPath : ExportPath;
	const FString Temp = Path + TEXT(".") + FGuid::NewGuid().ToString() + TEXT(".tmp");
	const FString Text = ToJson(Root.ToSharedRef());
	FCosmPlanetLabDocument Verified;
	if (!WriteFile(Temp, Text) || !Verified.Open(Temp, Body, Error)
		|| Verified.Draft.CacheKey() != Draft.CacheKey())
	{
		IFileManager::Get().Delete(*Temp);
		Error = TEXT("Could not validate export. Source preserved.");
		return false;
	}
	auto& Files = IFileManager::Get();
	FString Backup;
	if (bApply)
	{
		Backup = FPaths::ProjectSavedDir() / TEXT("PlanetLab/Backups")
			/ (Body.ToString() + TEXT("-") + FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S"))
				+ TEXT("-") + FGuid::NewGuid().ToString() + TEXT(".json"));
		if (!Files.MakeDirectory(*FPaths::GetPath(Backup), true)
			|| Files.Copy(*Backup, *Path, false) != COPY_OK
			|| !FFileHelper::LoadFileToString(Live, *Backup) || !Live.Equals(SourceText, ESearchCase::CaseSensitive))
		{
			Files.Delete(*Temp);
			Error = TEXT("Backup or conflict check failed");
			return false;
		}
		UE_LOG(LogTemp, Display, TEXT("PlanetLab: source backup %s"), *Backup);
	}
	if (!Files.Move(*Path, *Temp))
	{
		if (bApply && !Files.FileExists(*Path)) { Files.Copy(*Path, *Backup, false); }
		Files.Delete(*Temp);
		Error = TEXT("Cannot replace target. Check file permissions.");
		return false;
	}
	if (bApply)
	{
		SourceText = Text;
		LastBackup = Backup;
		Source = MoveTemp(Verified.Source);
	}
	return true;
}
