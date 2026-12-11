#if WITH_DEV_AUTOMATION_TESTS

#include "CosmFlightCheckpoint.h"
#include "CosmFlightLog.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmRecorderBuffer, "CosmFoundry.FlightData.RecorderBuffer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmRecorderBuffer::RunTest(const FString& Parameters)
{
	FCosmFlightLog Log;
	TestEqual(TEXT("No history to browse before first measurement"), Log.FindSample(10), INDEX_NONE);
	FCosmFlightSample Value;
	for (int32 I = 0; I < FCosmFlightLog::Capacity + 17; ++I)
	{
		Value.EpochSec = 2.0 * I;
		Log.Append(Value);
	}
	const double Last = Value.EpochSec;
	Log.Append(Value);
	Value.EpochSec -= 1.0;
	Log.Append(Value);
	TestEqual(TEXT("Fixed retention after wrap"), Log.Samples.Num(), FCosmFlightLog::Capacity);
	TestEqual(TEXT("Oldest retained epoch"), Log.Sample(0).EpochSec, 34.0);
	TestEqual(TEXT("Duplicate and past epochs leave last sample intact"), Log.Sample(Log.Samples.Num() - 1).EpochSec, Last);
	TestEqual(TEXT("Expired history clamps to the oldest sample"), Log.FindSample(0.0), 0);
	TestEqual(TEXT("Fractional history near the middle"), Log.Sample(Log.FindSample(4111.5)).EpochSec, 4110.0);
	TestEqual(TEXT("Future history clamps to last recorded entry"), Log.Sample(Log.FindSample(Last + 1.0)).EpochSec, Last);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmProgramReferences, "CosmFoundry.FlightData.ProgramReferences",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmProgramReferences::RunTest(const FString& Parameters)
{
	FCosmFlightCheckpoint Save;
	Save.VesselId = FGuid::NewGuid();
	Save.BodyNames = {TEXT("Moon"), TEXT("Home")};
	auto& Program = Save.Program;
	Program.bAutoTransferActive = true;
	Program.AutoTransferTarget.Handle = 1;
	FCosmTransferRouteStep& Leg = Program.ActiveRoute.AddDefaulted_GetRef();
	Leg.CenterBody.Handle = Leg.OriginBody.Handle = 2;
	Leg.TargetBody.Handle = 1;
	TMap<FName, FCosmBodyHandle> Bodies;
	Bodies.FindOrAdd(TEXT("Moon")).Handle = 42;
	Bodies.FindOrAdd(TEXT("Home")).Handle = 19;
	FString Error;
	FCosmVesselFlightState Resolved;
	if (TestTrue(TEXT("Resolve after a different body registration order"), Save.Resolve(Bodies, Resolved, Error)))
	{
		TestEqual(TEXT("Destination follows its name"), Resolved.AutoTransferTarget.Handle, 42);
		TestEqual(TEXT("Route center follows its name"), Resolved.ActiveRoute[0].CenterBody.Handle, 19);
		TestEqual(TEXT("Shared stable reference is resolved in every field"), Resolved.ActiveRoute[0].TargetBody.Handle, 42);
	}
	Leg.Kind = static_cast<ECosmTransferLegKind>(200);
	TestFalse(TEXT("Unknown route action is rejected before execution"), Save.Resolve(Bodies, Resolved, Error));
	return true;
}

#endif
