#pragma once

#include "Components/ActorComponent.h"
#include "TimerManager.h"
#include "CosmDevCommands.generated.h"

class ACosmPlayerController;

/** Runs the player's QA commands while legacy Exec entry points remain on the controller. */
UCLASS()
class UCosmDevCommands : public UActorComponent
{
	GENERATED_BODY()

public:
	void CosmArchFreeze();
	void CosmArchDump();
	void CosmReentryTest(float AltitudeKm);
	void CosmTravel1km();
	void CosmTravel10km();
	void CosmFlyerHigh();
	void CosmDemoExperience();
	void CosmColonyDemo(int32 Radius);
	void CosmColonyShowcase();
	void CosmSignalRadarDemo();
	void CosmSignalSatelliteStress(int32 Count);
	void CosmSignalSatelliteClear();
	void CosmSwarmOrbits(int32 bEnable);
	void CosmSwarmWarpTest();
	void CosmSwarmSwitchTest();
	void CosmSwarmDebug();
	void CosmSwarmFocus(FName Id);
	void CosmSwarmNear();
	void CosmPerfStats();

protected:
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	ACosmPlayerController& GetController() const;
	void WriteArchitectureDump() const;
	void RunDemoExperienceStep();
	void RunSwarmWarpTestStep();
	void RunSwarmSwitchTestStep();

	FTimerHandle DemoExperienceTimer;
	int32 DemoExperienceStep = 0;
	int32 DemoExperienceFailures = 0;
	FTimerHandle SwarmSwitchTestTimer;
	int32 SwarmSwitchTestStep = 0;
	FTimerHandle SwarmWarpTestTimer;
	int32 SwarmWarpTestStep = 0;
};
