#pragma once

#include "CosmFlightLog.h"
#include "CosmTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "CosmFlightRecorderSubsystem.generated.h"

class AVessel;
struct FCosmSimulationStep;

UCLASS()
class UCosmFlightRecorderSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	static bool Measure(const AVessel& Vessel, FCosmFlightSample& Sample);
	bool SetRecording(AVessel& Vessel, bool bEnabled);
	const FCosmFlightLog* Find(const FGuid& Id) const { return Logs.Find(Id); }
	bool ExportCsv(const FGuid& Id, FString& FileOrError) const;

	void Capture(TArray<FCosmFlightLog>& Out) const;
	static bool Validate(const TArray<FCosmFlightLog>& Saved, const TSet<FGuid>& VesselIds,
		const TMap<FName, FCosmBodyHandle>& Bodies, FString& Error);
	void Restore(const TArray<FCosmFlightLog>& Saved, const TMap<FGuid, AVessel*>& Vessels);

private:
	void OnStep(const FCosmSimulationStep& Step);
	TMap<FGuid, FCosmFlightLog> Logs;
	TMap<FGuid, TWeakObjectPtr<AVessel>> RecordingVessels;
};
