#if WITH_DEV_AUTOMATION_TESTS

#include "CosmColonyManagement.h"
#include "CosmCareerState.h"
#include "Misc/AutomationTest.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmColonyManagementReadoutTest,
	"CosmFoundry.Colony.ManagementReadout", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmColonyManagementReadoutTest::RunTest(const FString& Parameters)
{
	FCosmResourceFlowView Flow;
	Flow.ResourceId = TEXT("RareMinerals");
	Flow.OnHand = 80.;
	Flow.Held = 20.;
	Flow.Available = 60.;
	Flow.InTransit = 30.;
	Flow.DemandPerSec = 6.;
	Flow.ActualConsumptionPerSec = 4.;
	Flow.ActualOutputPerSec = 1.;

	const auto Draw = FCosmSupplyReadout::From(Flow, 0.);
	TestEqual(TEXT("Net rate uses actual consumption"), Draw.NetPerSec, -3.);
	TestEqual(TEXT("Unserved factories are visible"), Draw.UnmetPerSec, 2.);
	TestTrue(TEXT("Local shortage even with incoming cargo"), Draw.IsShort());
	TestEqual(TEXT("Runway only uses spendable stock"), Draw.RunwaySec, 20.);

	Flow.ActualOutputPerSec = Flow.ActualConsumptionPerSec;
	Flow.DemandPerSec = Flow.ActualConsumptionPerSec;
	const auto Project = FCosmSupplyReadout::From(Flow, 10.);
	TestTrue(TEXT("Missing project materials flag a shortage"), Project.IsShort());
	TestEqual(TEXT("A one-time project claim does not change consumption"), Project.UnmetPerSec, 0.);
	TestTrue(TEXT("No depletion estimate at steady stock"), Project.RunwaySec < 0.);

	Flow.ActualOutputPerSec = 9.;
	const auto Surplus = FCosmSupplyReadout::From(Flow, 0.);
	TestFalse(TEXT("Demand met and project funded"), Surplus.IsShort());
	TestTrue(TEXT("No depletion estimate with positive net"), Surplus.RunwaySec < 0.);
	FCosmCareerState State;
	TestEqual(TEXT("Missing notice preferences default to all categories"), State.IndustrialNoticeMask, uint8(7));
	State.IndustrialNoticeMask = 2;
	TArray<uint8> Bytes;
	{
		FMemoryWriter Writer(Bytes);
		FObjectAndNameAsStringProxyArchive Archive(Writer, false);
		FCosmCareerState::StaticStruct()->SerializeItem(Archive, &State, nullptr);
	}
	FCosmCareerState Reloaded;
	{
		FMemoryReader Reader(Bytes);
		FObjectAndNameAsStringProxyArchive Archive(Reader, false);
		FCosmCareerState::StaticStruct()->SerializeItem(Archive, &Reloaded, nullptr);
	}
	TestEqual(TEXT("Arrivals-only preference survives save and reload"), Reloaded.IndustrialNoticeMask, uint8(2));
	return true;
}
#endif
