#include "CosmFlightRecorderSubsystem.h"

#include "CosmOrbitSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselActor.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

const FCosmFlightSample& FCosmFlightLog::Sample(int32 Index) const
{
	check(Samples.IsValidIndex(Index));
	return Samples[(Oldest + Index) % Samples.Num()];
}

void FCosmFlightLog::Append(const FCosmFlightSample& Value)
{
	if (!FMath::IsFinite(Value.EpochSec) || Value.EpochSec < 0.0
		|| (!Samples.IsEmpty() && Value.EpochSec <= Sample(Samples.Num() - 1).EpochSec)) { return; }
	if (Samples.Num() < Capacity)
	{
		Samples.Add(Value);
	}
	else
	{
		Samples[Oldest] = Value;
		Oldest = (Oldest + 1) % Capacity;
	}
}

int32 FCosmFlightLog::FindSample(double EpochSec) const
{
	if (Samples.IsEmpty()) { return INDEX_NONE; }
	int32 First = 0, End = Samples.Num();
	while (First < End)
	{
		const int32 Mid = First + (End - First) / 2;
		if (Sample(Mid).EpochSec <= EpochSec) { First = Mid + 1; }
		else { End = Mid; }
	}
	return FMath::Max(0, First - 1);
}

void UCosmFlightRecorderSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Collection.InitializeDependency<UCosmOrbitSubsystem>();
	Collection.InitializeDependency<UCosmTimeSubsystem>()->OnStepAdvanced().AddUObject(this, &ThisClass::OnStep);
}

void UCosmFlightRecorderSubsystem::Deinitialize()
{
	if (UCosmTimeSubsystem* Time = GetWorld()->GetSubsystem<UCosmTimeSubsystem>())
	{
		Time->OnStepAdvanced().RemoveAll(this);
	}
	Super::Deinitialize();
}

bool UCosmFlightRecorderSubsystem::Measure(const AVessel& Vessel, FCosmFlightSample& Sample)
{
	const FCosmBodyHandle Frame = Vessel.GetVelocityReferenceBody();
	const double EpochSec = Vessel.GetStateUniverseTimeSec();
	const UCosmOrbitSubsystem* Orbit = Vessel.GetWorld()->GetSubsystem<UCosmOrbitSubsystem>();
	FCosmBodyInfo Body;
	FCosmFlightSample Reading;
	if (EpochSec < 0.0 || !Orbit || !Orbit->GetBodyInfoAtTime(Frame, EpochSec, Body)
		|| !Vessel.GetBodyRelativeState(Frame, Reading.PositionRelM, Reading.VelocityRelMps))
	{
		return false;
	}
	Reading.EpochSec = EpochSec;
	Reading.Body = Body.Name;
	Reading.bHasSurface = Body.bHasSurface;
	const double RadiusM = Reading.PositionRelM.Size();
	Reading.AltitudeM = RadiusM - Body.SurfaceRadiusM;
	FOrbitalElements Elements;
	FCosmBodyHandle Parent;
	Reading.bBoundOrbit = Vessel.GetOrbitElements(Elements, Parent) && Parent == Frame
		&& Elements.SemiMajorAxisM > 0.0 && Elements.Eccentricity < 1.0;
	if (Reading.bBoundOrbit)
	{
		Reading.ApoapsisM = Elements.SemiMajorAxisM * (1.0 + Elements.Eccentricity) - Body.SurfaceRadiusM;
		Reading.PeriapsisM = Elements.SemiMajorAxisM * (1.0 - Elements.Eccentricity) - Body.SurfaceRadiusM;
	}
	Reading.FuelKg = Vessel.GetFuelKg();
	Reading.Stage = Vessel.GetCurrentStage();
	Reading.Throttle = Vessel.GetThrottle();
	const double MassKg = Vessel.GetWetMassKg();
	if (Body.GM > 0.0 && MassKg > 0.0)
	{
		Reading.AvailableTwr = Vessel.MaxThrustN * FMath::Square(RadiusM) / (Body.GM * MassKg);
	}
	Reading.DynamicPressurePa = Vessel.IsOnRails() ? 0.0 : Vessel.LastAero.DynamicPressurePa;
	Sample = Reading;
	return true;
}

bool UCosmFlightRecorderSubsystem::SetRecording(AVessel& Vessel, bool bEnabled)
{
	const FGuid Id = Vessel.GetPersistentId();
	FCosmFlightSample Reading;
	if (bEnabled)
	{
		if (!Id.IsValid() || !Measure(Vessel, Reading)) { return false; }
		FCosmFlightLog& Log = Logs.FindOrAdd(Id);
		Log.VesselId = Id;
		Log.bRecording = true;
		Log.Append(Reading);
		RecordingVessels.Add(Id, &Vessel);
	}
	else if (FCosmFlightLog* Log = Logs.Find(Id))
	{
		if (Log->bRecording && Measure(Vessel, Reading)) { Log->Append(Reading); }
		Log->bRecording = false;
		RecordingVessels.Remove(Id);
	}
	return true;
}

void UCosmFlightRecorderSubsystem::OnStep(const FCosmSimulationStep& Step)
{
	for (auto It = RecordingVessels.CreateIterator(); It; ++It)
	{
		FCosmFlightLog& Log = Logs.FindChecked(It.Key());
		const AVessel* Vessel = It.Value().Get();
		if (!Vessel)
		{
			Log.bRecording = false;
			It.RemoveCurrent();
			continue;
		}
		if (!Log.Samples.IsEmpty() && Vessel->GetStateUniverseTimeSec() - Log.Sample(Log.Samples.Num() - 1).EpochSec < 1.0)
		{
			continue;
		}
		FCosmFlightSample Reading;
		if (Measure(*Vessel, Reading)) { Log.Append(Reading); }
	}
}

bool UCosmFlightRecorderSubsystem::ExportCsv(const FGuid& Id, FString& FileOrError) const
{
	const FCosmFlightLog* Log = Logs.Find(Id);
	if (!Log || Log->Samples.IsEmpty()) { FileOrError = TEXT("No recorded samples"); return false; }
	const FString Directory = FPaths::ProjectSavedDir() / TEXT("FlightRecorder");
	const FString File = Directory / FString::Printf(TEXT("%s-%s.csv"), *Id.ToString(), *FGuid::NewGuid().ToString());
	FString Csv = TEXT("vessel_guid,universe_s,reference_body,x_m,y_m,z_m,vx_mps,vy_mps,vz_mps,altitude_m,apoapsis_m,periapsis_m,vertical_mps,stage,fuel_kg,throttle,available_twr,dynamic_pressure_pa\n");
	const FString VesselId = Id.ToString();
	for (int32 I = 0; I < Log->Samples.Num(); ++I)
	{
		const FCosmFlightSample& S = Log->Sample(I);
		const FString Body = S.Body.ToString().Replace(TEXT("\""), TEXT("\"\""));
		Csv += FString::Printf(TEXT("%s,%.9f,\"%s\",%.9f,%.9f,%.9f,%.9f,%.9f,%.9f,%s,%s,%s,%.6f,%d,%.6f,%.5f,%.6f,%.6f\n"),
			*VesselId, S.EpochSec, *Body, S.PositionRelM.X, S.PositionRelM.Y, S.PositionRelM.Z,
			S.VelocityRelMps.X, S.VelocityRelMps.Y, S.VelocityRelMps.Z,
			S.bHasSurface ? *FString::SanitizeFloat(S.AltitudeM) : TEXT(""),
			S.bBoundOrbit ? *FString::SanitizeFloat(S.ApoapsisM) : TEXT(""),
			S.bBoundOrbit ? *FString::SanitizeFloat(S.PeriapsisM) : TEXT(""),
			S.VerticalSpeedMps(), S.Stage, S.FuelKg, S.Throttle, S.AvailableTwr, S.DynamicPressurePa);
	}
	if (!IFileManager::Get().MakeDirectory(*Directory, true)
		|| !FFileHelper::SaveStringToFile(Csv, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		FileOrError = TEXT("Could not write flight recording");
		return false;
	}
	FileOrError = File;
	return true;
}

void UCosmFlightRecorderSubsystem::Capture(TArray<FCosmFlightLog>& Out) const
{
	Logs.GenerateValueArray(Out);
	for (FCosmFlightLog& Log : Out)
	{
		if (Log.bRecording) { Log.bRecording = RecordingVessels.FindRef(Log.VesselId).IsValid(); }
	}
}

bool UCosmFlightRecorderSubsystem::Validate(const TArray<FCosmFlightLog>& Saved, const TSet<FGuid>& VesselIds,
	const TMap<FName, FCosmBodyHandle>& Bodies, FString& Error)
{
	TSet<FGuid> Seen;
	for (const FCosmFlightLog& Log : Saved)
	{
		if (!Log.VesselId.IsValid() || Seen.Contains(Log.VesselId) || (Log.bRecording && !VesselIds.Contains(Log.VesselId))
			|| Log.Samples.IsEmpty() || Log.Samples.Num() > FCosmFlightLog::Capacity
			|| !Log.Samples.IsValidIndex(Log.Oldest) || (Log.Samples.Num() < FCosmFlightLog::Capacity && Log.Oldest != 0))
		{
			Error = TEXT("Invalid vessel or sample range in flight recording");
			return false;
		}
		Seen.Add(Log.VesselId);
		double PreviousSec = -1.0;
		for (int32 I = 0; I < Log.Samples.Num(); ++I)
		{
			const FCosmFlightSample& S = Log.Sample(I);
			if (!Bodies.Contains(S.Body) || !FMath::IsFinite(S.EpochSec) || S.EpochSec < 0.0 || S.EpochSec <= PreviousSec
				|| S.PositionRelM.ContainsNaN() || S.VelocityRelMps.ContainsNaN() || !FMath::IsFinite(S.AltitudeM)
				|| !FMath::IsFinite(S.ApoapsisM) || !FMath::IsFinite(S.PeriapsisM) || !FMath::IsFinite(S.FuelKg) || S.FuelKg < 0.0
				|| S.Stage < 0 || !FMath::IsFinite(S.Throttle) || S.Throttle < 0.0 || S.Throttle > 1.0
				|| !FMath::IsFinite(S.AvailableTwr) || !FMath::IsFinite(S.DynamicPressurePa))
			{
				Error = FString::Printf(TEXT("Invalid flight sample %d on vessel %s"), I, *Log.VesselId.ToString());
				return false;
			}
			PreviousSec = S.EpochSec;
		}
	}
	return true;
}

void UCosmFlightRecorderSubsystem::Restore(const TArray<FCosmFlightLog>& Saved, const TMap<FGuid, AVessel*>& Vessels)
{
	Logs.Reset();
	RecordingVessels.Reset();
	for (const FCosmFlightLog& Log : Saved)
	{
		Logs.Add(Log.VesselId, Log);
		if (Log.bRecording) { RecordingVessels.Add(Log.VesselId, Vessels.FindChecked(Log.VesselId)); }
	}
}
