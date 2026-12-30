#include "CosmAeroCfd.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include <limits>

namespace CosmAeroLab
{
namespace
{
double GetNum(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, double Fallback = 0.0)
{
	double Value = Fallback;
	if (Obj.IsValid())
	{
		Obj->TryGetNumberField(Key, Value);
	}
	return Value;
}

FString GetString(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key)
{
	FString Value;
	if (Obj.IsValid())
	{
		Obj->TryGetStringField(Key, Value);
	}
	return Value;
}

bool GetArray(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Key, const TArray<TSharedPtr<FJsonValue>>*& Out)
{
	Out = nullptr;
	return Obj.IsValid() && Obj->TryGetArrayField(Key, Out) && Out != nullptr;
}

double JsonNumber(const TSharedPtr<FJsonValue>& Value, double Fallback)
{
	return Value.IsValid() && !Value->IsNull() ? Value->AsNumber() : Fallback;
}

FVector2D ReadPair(const TSharedPtr<FJsonValue>& Value)
{
	const TArray<TSharedPtr<FJsonValue>>* Pair = nullptr;
	if (Value.IsValid() && Value->TryGetArray(Pair) && Pair && Pair->Num() >= 2)
	{
		return FVector2D((*Pair)[0]->AsNumber(), (*Pair)[1]->AsNumber());
	}
	return FVector2D::ZeroVector;
}
}

bool LoadCfdDatasetFile(const FString& File, FCfdDataset& Out)
{
	Out = FCfdDataset{};
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *File) || Text.IsEmpty()) { return false; }
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid()) { return false; }
	if (GetString(Root, TEXT("format")) != TEXT("cosmfoundry.cfd.view.v1")) { return false; }

	FCfdDataset D;
	D.SourceFile = File;
	D.Case = GetString(Root, TEXT("case"));
	D.Title = GetString(Root, TEXT("title"));
	D.Shape = GetString(Root, TEXT("shape"));
	D.Solver = GetString(Root, TEXT("solver"));
	D.Scheme = GetString(Root, TEXT("scheme"));
	D.Provenance = GetString(Root, TEXT("provenance"));
	D.Notes = GetString(Root, TEXT("notes"));
	D.Mach = GetNum(Root, TEXT("mach"));
	D.AlphaDeg = GetNum(Root, TEXT("alpha_deg"));
	D.Reynolds = GetNum(Root, TEXT("reynolds"));
	D.FinalCd = GetNum(Root, TEXT("final_cd"));
	D.FinalCl = GetNum(Root, TEXT("final_cl"));
	D.CpMin = GetNum(Root, TEXT("cp_min"));
	D.CpMax = GetNum(Root, TEXT("cp_max"));
	D.FieldMachMin = GetNum(Root, TEXT("mach_min"));
	D.FieldMachMax = GetNum(Root, TEXT("mach_max"));
	D.RefDiameterM = GetNum(Root, TEXT("ref_diameter_m"), 1.0);
	D.RadiusM = GetNum(Root, TEXT("radius_m"), 0.5 * D.RefDiameterM);
	D.MeshCells = FMath::RoundToInt(GetNum(Root, TEXT("mesh_cells")));
	D.Iterations = FMath::RoundToInt(GetNum(Root, TEXT("iterations")));
	if (D.Case.IsEmpty()) { return false; }

	// Surface samples.
	const TArray<TSharedPtr<FJsonValue>>* SurfaceArr = nullptr;
	if (!GetArray(Root, TEXT("surface"), SurfaceArr)) { return false; }
	for (const TSharedPtr<FJsonValue>& Value : *SurfaceArr)
	{
		const TSharedPtr<FJsonObject>* Item = nullptr;
		if (!Value.IsValid() || !Value->TryGetObject(Item) || !Item || !Item->IsValid()) { continue; }
		FCfdSurfaceSample S;
		S.ThetaDeg = GetNum(*Item, TEXT("theta_deg"));
		S.XOverD = GetNum(*Item, TEXT("x_over_d"));
		S.YOverD = GetNum(*Item, TEXT("y_over_d"));
		S.Cp = GetNum(*Item, TEXT("cp"));
		S.Mach = GetNum(*Item, TEXT("mach"));
		D.Surface.Add(S);
	}
	if (D.Surface.Num() < 8) { return false; }

	// Field grid.
	const TSharedPtr<FJsonObject>* FieldObj = nullptr;
	if (!Root->TryGetObjectField(TEXT("field"), FieldObj) || !FieldObj || !FieldObj->IsValid()) { return false; }
	D.Field.Nx = FMath::RoundToInt(GetNum(*FieldObj, TEXT("nx")));
	D.Field.Ny = FMath::RoundToInt(GetNum(*FieldObj, TEXT("ny")));
	D.Field.XMin = GetNum(*FieldObj, TEXT("x_min"), -2.0);
	D.Field.XMax = GetNum(*FieldObj, TEXT("x_max"), 2.5);
	D.Field.YMin = GetNum(*FieldObj, TEXT("y_min"), -2.0);
	D.Field.YMax = GetNum(*FieldObj, TEXT("y_max"), 2.0);
	const TArray<TSharedPtr<FJsonValue>>* MachArr = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* CpArr = nullptr;
	if (!GetArray(*FieldObj, TEXT("mach"), MachArr) || !GetArray(*FieldObj, TEXT("cp"), CpArr)) { return false; }
	const double NaN = std::numeric_limits<double>::quiet_NaN();
	D.Field.Mach.Reserve(MachArr->Num());
	D.Field.Cp.Reserve(CpArr->Num());
	for (const TSharedPtr<FJsonValue>& Value : *MachArr) { D.Field.Mach.Add(JsonNumber(Value, NaN)); }
	for (const TSharedPtr<FJsonValue>& Value : *CpArr) { D.Field.Cp.Add(JsonNumber(Value, NaN)); }
	if (!D.Field.IsValid()) { return false; }

	// Contours (each contour holds one or more polyline point arrays).
	const TArray<TSharedPtr<FJsonValue>>* ContourArr = nullptr;
	if (GetArray(Root, TEXT("contours"), ContourArr))
	{
		for (const TSharedPtr<FJsonValue>& Value : *ContourArr)
		{
			const TSharedPtr<FJsonObject>* Item = nullptr;
			if (!Value.IsValid() || !Value->TryGetObject(Item) || !Item || !Item->IsValid()) { continue; }
			FCfdContour C;
			C.Level = GetNum(*Item, TEXT("level"));
			bool bMajor = false;
			(*Item)->TryGetBoolField(TEXT("major"), bMajor);
			C.bMajor = bMajor;
			const TArray<TSharedPtr<FJsonValue>>* Lines = nullptr;
			if (GetArray(*Item, TEXT("polylines"), Lines))
			{
				for (const TSharedPtr<FJsonValue>& LineValue : *Lines)
				{
					const TArray<TSharedPtr<FJsonValue>>* Flat = nullptr;
					if (!LineValue.IsValid() || !LineValue->TryGetArray(Flat) || !Flat) { continue; }
					TArray<FVector2D> Points;
					for (int32 I = 0; I + 1 < Flat->Num(); I += 2)
					{
						Points.Emplace((*Flat)[I]->AsNumber(), (*Flat)[I + 1]->AsNumber());
					}
					if (Points.Num() >= 2) { C.Polylines.Add(MoveTemp(Points)); }
				}
			}
			D.Contours.Add(MoveTemp(C));
		}
	}

	// Horizontal cut line.
	const TSharedPtr<FJsonObject>* CutObj = nullptr;
	if (Root->TryGetObjectField(TEXT("cutline"), CutObj) && CutObj && CutObj->IsValid())
	{
		const TArray<TSharedPtr<FJsonValue>>* XArr = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* MArr = nullptr;
		if (GetArray(*CutObj, TEXT("x_over_d"), XArr) && GetArray(*CutObj, TEXT("mach"), MArr))
		{
			for (int32 I = 0; I < FMath::Min(XArr->Num(), MArr->Num()); ++I)
			{
				D.Cutline.Emplace((*XArr)[I]->AsNumber(), (*MArr)[I]->AsNumber());
			}
		}
	}

	// Convergence history.
	const TArray<TSharedPtr<FJsonValue>>* ConvArr = nullptr;
	if (GetArray(Root, TEXT("convergence"), ConvArr))
	{
		for (const TSharedPtr<FJsonValue>& Value : *ConvArr)
		{
			if (!Value.IsValid()) { continue; }
			const TArray<TSharedPtr<FJsonValue>>* Pair = nullptr;
			if (Value->TryGetArray(Pair) && Pair && Pair->Num() >= 2)
			{
				D.Convergence.Emplace((*Pair)[0]->AsNumber(), (*Pair)[1]->AsNumber());
			}
		}
	}

	D.bValid = true;
	Out = MoveTemp(D);
	return true;
}

FString FindCfdDir()
{
	const FString Saved = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("AeroLab/Cfd"));
	const FString Fallback = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Tools/AeroReferenceData/cfd"));
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *(Saved / TEXT("*.cfd.json")), true, false);
	if (Files.Num() > 0) { return Saved; }
	return Fallback;
}

TArray<FCfdDataset> LoadCfdDatasets(const FString& OptionalDir)
{
	TArray<FCfdDataset> Result;
	TArray<FString> Dirs;
	if (!OptionalDir.IsEmpty())
	{
		Dirs.Add(OptionalDir);
	}
	else
	{
		Dirs.Add(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("AeroLab/Cfd")));
		Dirs.Add(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Tools/AeroReferenceData/cfd")));
	}
	for (const FString& Dir : Dirs)
	{
		TArray<FString> Files;
		IFileManager::Get().FindFiles(Files, *(Dir / TEXT("*.cfd.json")), true, false);
		Files.Sort();
		for (const FString& File : Files)
		{
			FCfdDataset Data;
			if (LoadCfdDatasetFile(Dir / File, Data)) { Result.Add(MoveTemp(Data)); }
		}
		if (Result.Num() > 0) { break; }
	}
	Result.Sort([](const FCfdDataset& A, const FCfdDataset& B)
	{
		return A.Mach == B.Mach ? A.Case < B.Case : A.Mach < B.Mach;
	});
	return Result;
}

int32 SelectCfdNearestMach(const TArray<FCfdDataset>& Sets, double TargetMach)
{
	int32 Best = INDEX_NONE;
	double BestDelta = TNumericLimits<double>::Max();
	for (int32 I = 0; I < Sets.Num(); ++I)
	{
		const double Delta = FMath::Abs(Sets[I].Mach - TargetMach);
		if (Delta < BestDelta) { BestDelta = Delta; Best = I; }
	}
	return Best;
}
}
