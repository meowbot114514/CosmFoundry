#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "Async/Future.h"
#include "CosmTypes.h"
#include "CosmObjectives.h"
#include "Performance/CosmLive.h"
#include "CosmMonitorSubsystem.generated.h"

struct FCosmMonitorSample
{
	double Ms = 0, Gt = -1, Rt = -1, Gpu = -1, P95 = 0, P99 = 0, Low = 0;
	double Ram = -1, Peak = -1, Epoch = 0;
	double Modules[CosmLive::Count] = {};
	TMap<FString,double> Metrics;
	FString Career, Vessel;
};

UCLASS()
class UCosmMonitorSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()
public:
	virtual bool DoesSupportWorldType(EWorldType::Type Type) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual TStatId GetStatId() const override;
	void Toggle();
	void Record();
	void Reload();
	void Run(int32 Index);
	UFUNCTION() void Observe(const FCosmosEvent& Event);

	FCosmMonitorSample View;
	CosmObjectives::FRuntime Runtime;
	TArray<double> History;
	FString Message;
	FString CaptureId;
	int32 Selected = 0;
	bool bFrozen = false;
	bool IsRecording() const;
private:
	void Publish();
	void SetLive(bool bActive);
	TSharedPtr<SWidget> Panel;
	TArray<double> Frames;
	double LastWall = 0, NextPublish = 0, NextProbe = 0;
	double Previous[CosmLive::Count] = {};
	int32 BucketFrames = 0;
	bool bLive = false, bRemote = false, bInitial = true, bStream = false;
	FString Directory;
	TFuture<bool> Write;
};
