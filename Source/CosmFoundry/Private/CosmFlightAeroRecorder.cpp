#include "CosmFlightAeroRecorder.h"
#include "CosmOrbitSubsystem.h"
#include "CosmPlayerController.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselActor.h"
#include "CosmVesselAero.h"
#include "CosmVesselTypes.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

static TAutoConsoleVariable<int32> CVarAeroRecord(
	TEXT("cosm.AeroRecord"), 1,
	TEXT("Record the controlled vessel's aerodynamic state to Saved/AeroLab/Flight/*.csv (0/1)."),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarAeroRecordHz(
	TEXT("cosm.AeroRecordHz"), 10,
	TEXT("Aerodynamic flight CSV sample rate in simulated hertz (1..120)."),
	ECVF_Default);

namespace
{
	FString QuoteField(const FString& In)
	{
		FString Out = In;
		Out.ReplaceInline(TEXT("\""), TEXT("\"\""));
		return FString::Printf(TEXT("\"%s\""), *Out);
	}
}

FString UCosmFlightAeroRecorder::CsvHeader()
{
	return TEXT("universe_s,body,vessel,vessel_guid,stage,alt_m,air_density_kg_m3,air_pressure_pa,air_temperature_k,")
		TEXT("sound_speed_mps,speed_mps,mach,q_pa,aoa_deg,slip_deg,mass_kg,fuel_kg,throttle,thrust_n,")
		TEXT("drag_n,lift_n,induced_drag_n,load_n,torque_x_nm,torque_y_nm,torque_z_nm,cp_x_m,cp_y_m,cp_z_m,")
		TEXT("cd,cl,cm,ref_area_m2,ref_diameter_m,limited\n");
}

FString UCosmFlightAeroRecorder::FormatCsvRow(const FCosmFlightAeroSample& S)
{
	return FString::Printf(
		TEXT("%.9f,%s,%s,%s,%d,%.6f,%.9g,%.9g,%.6f,%.6f,%.9g,%.9g,%.9g,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.9g,%.9g,%.9g,%.6f,%.6f,%d\n"),
		S.UniverseTimeSec, *QuoteField(S.Body), *QuoteField(S.VesselName), *QuoteField(S.VesselGuid), S.Stage,
		S.AltitudeM, S.DensityKgM3, S.PressurePa, S.TemperatureK, S.SoundSpeedMps, S.SpeedMps, S.Mach,
		S.DynamicPressurePa, S.AoaDeg, S.SlipDeg, S.MassKg, S.FuelKg, S.Throttle, S.ThrustN, S.DragN, S.LiftN,
		S.InducedDragN, S.LoadN, S.TorqueNm.X, S.TorqueNm.Y, S.TorqueNm.Z, S.CenterOfPressureM.X,
		S.CenterOfPressureM.Y, S.CenterOfPressureM.Z, S.Cd, S.Cl, S.Cm, S.RefAreaM2, S.RefDiameterM,
		S.bLimited ? 1 : 0);
}

FString UCosmFlightAeroRecorder::PartsCsvHeader()
{
	return TEXT("vessel_stage,com_x_m,com_y_m,com_z_m,name,part_stage,rel_x_m,rel_y_m,rel_z_m,")
		TEXT("dim_x_m,dim_y_m,dim_z_m,qx,qy,qz,qw,wing_area_m2,top_diameter_m,flags\n");
}

FString UCosmFlightAeroRecorder::FormatPartRow(int32 VesselStage, const FVector& ComM, const FCosmAeroPart& P, const FString& PartName)
{
	const int32 Flags = (P.bRound ? 1 : 0) | (P.bCone ? 2 : 0) | (P.bHeatShield ? 4 : 0)
		| (P.WingAreaM2 > 0.0 ? 8 : 0) | (P.ParachuteAreaM2 > 0.0 ? 16 : 0);
	return FString::Printf(
		TEXT("%d,%.6f,%.6f,%.6f,%s,%d,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.9g,%.9g,%.9g,%.9g,%.6f,%.6f,%d\n"),
		VesselStage, ComM.X, ComM.Y, ComM.Z, *QuoteField(PartName), P.Stage,
		P.RelPosM.X, P.RelPosM.Y, P.RelPosM.Z, P.DimsM.X, P.DimsM.Y, P.DimsM.Z,
		P.Orientation.X, P.Orientation.Y, P.Orientation.Z, P.Orientation.W,
		P.WingAreaM2, P.TopDiameterM, Flags);
}

FString UCosmFlightAeroRecorder::FormatPartsRows(const AVessel& Vessel, int32 VesselStage)
{
	const UVesselDefinition* Def = Vessel.GetVesselDefinition();
	const FVector Com = Vessel.GetCenterOfMassLocalM();
	FString Out;
	Out.Reserve(Vessel.AeroParts.Num() * 140);
	for (const FCosmAeroPart& P : Vessel.AeroParts)
	{
		FString Name;
		if (Def && Def->Parts.IsValidIndex(P.DefinitionIndex) && Def->Parts[P.DefinitionIndex].Part)
		{
			Name = Def->Parts[P.DefinitionIndex].Part->PartId.ToString();
		}
		if (Name.IsEmpty()) { Name = FString::Printf(TEXT("part_%d"), P.DefinitionIndex + 1); }
		Out += FormatPartRow(VesselStage, Com, P, Name);
	}
	return Out;
}

void UCosmFlightAeroRecorder::MeasureReference(const TArray<FCosmAeroPart>& Parts, double& OutAreaM2, double& OutDiameterM)
{
	OutAreaM2 = 0.0;
	OutDiameterM = 0.0;
	for (const FCosmAeroPart& P : Parts)
	{
		if (P.WingAreaM2 <= 0.0)
		{
			OutDiameterM = FMath::Max3(OutDiameterM, P.DimsM.X, P.DimsM.Y);
		}
	}
	if (OutDiameterM > 0.0)
	{
		OutAreaM2 = UE_DOUBLE_PI * OutDiameterM * OutDiameterM * 0.25;
		return;
	}
	for (const FCosmAeroPart& P : Parts) { OutAreaM2 += P.WingAreaM2; }
	OutDiameterM = FMath::Sqrt(4.0 * OutAreaM2 / UE_DOUBLE_PI);
}

bool UCosmFlightAeroRecorder::BuildSample(const AVessel& Vessel, FCosmFlightAeroSample& Out)
{
	const UWorld* World = Vessel.GetWorld();
	const UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!Orbit) { return false; }
	const FCosmBodyHandle Frame = Vessel.GetVelocityReferenceBody();
	const double Epoch = Vessel.GetStateUniverseTimeSec();
	FCosmBodyInfo Body;
	FVector PositionRelM, VelocityRelMps;
	if (Epoch < 0.0 || !Orbit->GetBodyInfoAtTime(Frame, Epoch, Body)
		|| !Vessel.GetBodyRelativeState(Frame, PositionRelM, VelocityRelMps))
	{
		return false;
	}
	Out = FCosmFlightAeroSample();
	Out.UniverseTimeSec = Epoch;
	Out.Body = Body.Name.ToString();
	Out.VesselName = Vessel.GetName();
	Out.VesselGuid = Vessel.GetPersistentId().ToString();
	Out.Stage = Vessel.GetCurrentStage();
	Out.AltitudeM = PositionRelM.Size() - Body.SurfaceRadiusM;
	const FCosmAirSample Air = Body.SampleAir(Out.AltitudeM);
	Out.DensityKgM3 = Air.DensityKgM3;
	Out.PressurePa = Air.PressurePa;
	Out.TemperatureK = Air.TemperatureK;
	Out.SoundSpeedMps = Air.SoundSpeedMps;
	const FCosmAeroResult& Aero = Vessel.LastAero;
	Out.SpeedMps = Aero.SpeedMps;
	Out.Mach = Aero.Mach;
	Out.DynamicPressurePa = Aero.DynamicPressurePa;
	Out.AoaDeg = Aero.AngleOfAttackDeg;
	Out.SlipDeg = Aero.SlipDeg;
	Out.MassKg = Vessel.GetWetMassKg();
	Out.FuelKg = Vessel.GetFuelKg();
	Out.Throttle = Vessel.GetThrottle();
	Out.ThrustN = Vessel.GetLastAppliedThrustN();
	Out.DragN = Aero.DragN;
	Out.LiftN = Aero.LiftN;
	Out.InducedDragN = Aero.InducedDragN;
	Out.LoadN = Aero.LoadN;
	Out.TorqueNm = Aero.TorqueLocalNm;
	Out.CenterOfPressureM = Aero.CenterOfPressureLocalM;
	Out.bLimited = Aero.bLimited;
	MeasureReference(Vessel.AeroParts, Out.RefAreaM2, Out.RefDiameterM);
	const double QA = Out.DynamicPressurePa * Out.RefAreaM2;
	if (QA > 0.0)
	{
		Out.Cd = Out.DragN / QA;
		Out.Cl = Out.LiftN / QA;
		Out.Cm = Out.RefDiameterM > 0.0 ? Out.TorqueNm.Y / (QA * Out.RefDiameterM) : 0.0;
	}
	return true;
}

void UCosmFlightAeroRecorder::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	if (UCosmTimeSubsystem* Time = Collection.InitializeDependency<UCosmTimeSubsystem>())
	{
		Time->OnStepAdvanced().AddUObject(this, &ThisClass::OnStep);
	}
}

void UCosmFlightAeroRecorder::Deinitialize()
{
	if (UWorld* World = GetWorld())
	{
		if (UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>())
		{
			Time->OnStepAdvanced().RemoveAll(this);
		}
	}
	Flush();
	Super::Deinitialize();
}

bool UCosmFlightAeroRecorder::EnsureFile()
{
	if (!OutputPath.IsEmpty()) { return true; }
	const FString Directory = FPaths::ProjectSavedDir() / TEXT("AeroLab/Flight");
	IFileManager::Get().MakeDirectory(*Directory, true);
	const FString Stamp = FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S-%s"));
	OutputPath = Directory / FString::Printf(TEXT("flight-aero-%s.csv"), *Stamp);
	const bool bOk = FFileHelper::SaveStringToFile(CsvHeader(), *OutputPath,
		FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	if (!bOk)
	{
		OutputPath.Reset();
		PartsPath.Reset();
		return false;
	}
	PartsPath = OutputPath.LeftChop(4) + TEXT(".parts.csv");
	GeometryVesselStage = INDEX_NONE;
	UE_LOG(LogTemp, Display, TEXT("AeroRecorder: recording aerodynamic data to %s"), *OutputPath);
	return true;
}

bool UCosmFlightAeroRecorder::WriteGeometry(const AVessel& Vessel, int32 Stage)
{
	if (PartsPath.IsEmpty()) { return false; }
	const bool bNew = !IFileManager::Get().FileExists(*PartsPath);
	FString Text = bNew ? PartsCsvHeader() : FString();
	Text += FormatPartsRows(Vessel, Stage);
	const bool bOk = FFileHelper::SaveStringToFile(Text, *PartsPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
		&IFileManager::Get(), bNew ? FILEWRITE_None : FILEWRITE_Append);
	if (bOk)
	{
		GeometryVesselStage = Stage;
		UE_LOG(LogTemp, Display, TEXT("AeroRecorder: vessel geometry stage %d (%d parts) written to %s"),
			Stage, Vessel.AeroParts.Num(), *PartsPath);
	}
	return bOk;
}

bool UCosmFlightAeroRecorder::Record(const AVessel& Vessel)
{
	FCosmFlightAeroSample Sample;
	if (!BuildSample(Vessel, Sample)) { return false; }
	if (!EnsureFile()) { return false; }
	const int32 Stage = Vessel.GetCurrentStage();
	if (Stage != GeometryVesselStage)
	{
		WriteGeometry(Vessel, Stage);
	}
	Pending += FormatCsvRow(Sample);
	RowsWritten++;
	LastSampleEpoch = Sample.UniverseTimeSec;
	const double Wall = FPlatformTime::Seconds();
	if (Pending.Len() > 8192 || Wall - LastFlushWall > 0.5) { Flush(); }
	return true;
}

void UCosmFlightAeroRecorder::Flush()
{
	if (Pending.IsEmpty() || OutputPath.IsEmpty()) { return; }
	if (FFileHelper::SaveStringToFile(Pending, *OutputPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
		&IFileManager::Get(), FILEWRITE_Append))
	{
		Pending.Reset();
		LastFlushWall = FPlatformTime::Seconds();
	}
}

void UCosmFlightAeroRecorder::OnStep(const FCosmSimulationStep& Step)
{
	if (CVarAeroRecord.GetValueOnGameThread() == 0) { return; }
	UWorld* World = GetWorld();
	ACosmPlayerController* PC = World ? Cast<ACosmPlayerController>(World->GetFirstPlayerController()) : nullptr;
	AVessel* Vessel = PC ? PC->GetVizVessel() : nullptr;
	if (!Vessel || Vessel->IsOnRails() || Vessel->AeroParts.IsEmpty()) { return; }
	const int32 Hz = FMath::Clamp(CVarAeroRecordHz.GetValueOnGameThread(), 1, 120);
	const double Epoch = Vessel->GetStateUniverseTimeSec();
	if (Epoch - LastSampleEpoch < 1.0 / static_cast<double>(Hz) - 1.0e-6) { return; }
	Record(*Vessel);
}
