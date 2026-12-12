#if WITH_DEV_AUTOMATION_TESTS

#include "CosmGameplayScenario.h"
#include "CosmCommandAuthority.h"
#include "CosmFlightControlSubsystem.h"
#include "CosmSignalSubsystem.h"
#include "CosmVesselAssembler.h"

using namespace CosmGameplayTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSignalCommandAuthority,
	"CosmFoundry.Baseline.SignalCommandAuthority", GameplayFlags)

bool FCosmSignalCommandAuthority::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("losing and reacquiring control of a real uncrewed satellite"),
		[this](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		UCosmSignalSubsystem* Signal = World.GetSubsystem<UCosmSignalSubsystem>();
		FCosmBodyInfo Home;
		if (!TestNotNull(TEXT("Signal graph"), Signal) || !GetHomeBody(*this, World, Home))
		{
			return true;
		}
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		Ship.ApplyCraftDefinition(CosmVesselAssembler::CreateSignalSatellite(&Ship, false));
		const double RadiusM = FMath::Max(Home.SurfaceRadiusM, Home.VisualRadiusM);
		const FVector NearSideM(RadiusM + 200000.0, 0.0, 0.0);
		Ship.SetBodyRelativeState(Home.Handle, NearSideM, FVector::ZeroVector);
		Signal->SetCareerMode(true);
		Signal->RegisterGroundStationOnBody(TEXT("TestBase"), Home.Handle, FVector(RadiusM + 50.0, 0.0, 0.0),
			UCosmSignalSubsystem::MakeDefaultGroundAntennas(true));
		TestTrue(TEXT("The powered relay has two-way coverage"), CosmCommandAuthority::CanCommand(Ship));
		TestTrue(TEXT("Telemetry identifies the actual actor"), Signal->GetVesselStatus(Ship.GetFName()).bConnected);

		const FCosmVesselSystemsState Charged = Ship.CaptureSystemsState();
		FCosmVesselSystemsState Empty = Charged;
		Empty.ChargeEC = 0.0;
		Empty.bPowerUnavailable = true;
		Ship.RestoreSystemsState(Empty);
		Signal->Recalculate();
		TestFalse(TEXT("An empty bus drops the probe uplink"), CosmCommandAuthority::CanCommand(Ship));
		TestFalse(TEXT("An empty bus also stops data return"), Signal->GetVesselStatus(Ship.GetFName()).bConnected);
		Ship.RestoreSystemsState(Charged);
		Signal->Recalculate();
		TestTrue(TEXT("Recharging restores commands"), CosmCommandAuthority::CanCommand(Ship));

		auto* Flight = World.GetSubsystem<UCosmFlightControlSubsystem>();
		FString Error;
		TestTrue(TEXT("Upload before loss of signal"),
			Flight->StartMissionScript(Ship, TEXT("WAIT 0.05\nRECORD ON\nRECORD OFF"), Error));
		Ship.SetBodyRelativeState(Home.Handle, -NearSideM, FVector::ZeroVector);
		Signal->Recalculate();
		TestFalse(TEXT("The planet blocks remote commands"), CosmCommandAuthority::CanCommand(Ship));
		TestTrue(TEXT("A local crew retains authority"), Signal->CanCommand(Ship, true));
		return true;
	});
	Scenario->AddStep(TEXT("finishing an uploaded program while no new orders can arrive"),
		[this](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		auto* Signal = World.GetSubsystem<UCosmSignalSubsystem>();
		auto* Flight = World.GetSubsystem<UCosmFlightControlSubsystem>();
		const auto& Mission = Flight->ReadState(&Ship).Mission;
		if (Mission && Mission->IsRunning()) { return false; }
		TestTrue(TEXT("The already uploaded script ran to completion"),
			Mission && Mission->Phase == ECosmMissionPhase::Complete);
		FString Error;
		TestFalse(TEXT("No new script may be uploaded offline"),
			Flight->StartMissionScript(Ship, TEXT("WAIT 1"), Error));
		Signal->SetCareerMode(false);
		TestTrue(TEXT("Sandbox remains controllable with no route"), CosmCommandAuthority::CanCommand(Ship));
		return true;
	});
	AddCommand(Scenario);
	return true;
}

#endif
