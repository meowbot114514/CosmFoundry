#if WITH_DEV_AUTOMATION_TESTS

#include "../CosmMapSignalDisplay.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmMapSignalDisplayTest, "CosmFoundry.Map.SignalDisplay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmMapSignalDisplayTest::RunTest(const FString& Parameters)
{
	using namespace CosmMapSignalDisplay;
	const FColor Red = ColorForMargin(0.0);
	const FColor Yellow = ColorForMargin(10.0);
	const FColor Green = ColorForMargin(20.0);
	const FColor Low = ColorForMargin(5.0);
	const FColor High = ColorForMargin(15.0);
	TestEqual(TEXT("Marginal links are red"), Red, FColor(255, 65, 58));
	TestEqual(TEXT("Moderate links are yellow"), Yellow, FColor(255, 215, 57));
	TestEqual(TEXT("Strong links are green"), Green, FColor(52, 230, 112));
	TestEqual(TEXT("The gradient clamps above the legend"), ColorForMargin(35.0), Green);
	TestTrue(TEXT("The weak interval interpolates toward yellow"), Red.G < Low.G && Low.G < Yellow.G);
	TestTrue(TEXT("The strong interval interpolates toward green"), Green.R < High.R && High.R < Yellow.R);

	const FName A(TEXT("A"));
	const FName B(TEXT("B"));
	const FName C(TEXT("C"));
	const FName D(TEXT("D"));
	TArray<FCosmSignalStatus> Statuses;
	FCosmSignalStatus& Forward = Statuses.AddDefaulted_GetRef();
	Forward.bConnected = true;
	Forward.Route.Path = {A, B, C, D};
	Forward.Route.Links.SetNum(3);
	Forward.Route.Links[0].bValid = true;
	Forward.Route.Links[0].MarginDb = 18.0;
	Forward.Route.Links[1].bValid = true;
	Forward.Route.Links[1].MarginDb = 12.0;
	FCosmSignalStatus& Reverse = Statuses.AddDefaulted_GetRef();
	Reverse.bConnected = true;
	Reverse.Route.Path = {B, A};
	Reverse.Route.Links.AddDefaulted_GetRef().bValid = true;
	Reverse.Route.Links[0].MarginDb = 4.0;
	FCosmSignalStatus& Disconnected = Statuses.AddDefaulted_GetRef();
	Disconnected.Route.Path = {A, D};
	Disconnected.Route.Links.AddDefaulted_GetRef().bValid = true;

	const TMap<TPair<FName, FName>, double> Links = CollectActiveLinks(Statuses);
	TestEqual(TEXT("Only the two distinct valid route hops are drawn"), Links.Num(), 2);
	TestEqual(TEXT("Opposite directions share the weaker margin"), Links.FindRef({A, B}), 4.0);
	TestEqual(TEXT("Every valid relay hop retains its own margin"), Links.FindRef({B, C}), 12.0);

	FCosmSignalStatus RouteStatus;
	RouteStatus.bConnected = true;
	RouteStatus.Route.bConnected = true;
	RouteStatus.Route.Path = { A, B, C };
	RouteStatus.Route.MinMarginDb = 6.5;
	RouteStatus.Route.DataRateBps = 800.0;
	FCosmSignalLink FastHop;
	FastHop.bValid = true;
	FastHop.DataRateBps = 5000.0;
	FCosmSignalLink BottleneckHop;
	BottleneckHop.bValid = true;
	BottleneckHop.DataRateBps = 800.0;
	RouteStatus.Route.Links = { FastHop, BottleneckHop };
	const FCosmSignalRouteSummary Summary = SummarizeRoute(RouteStatus);
	TestTrue(TEXT("A connected route has a HUD summary"), Summary.bValid);
	TestEqual(TEXT("Summary records the relay path"), Summary.PathText, FString(TEXT("A > B > C")));
	TestEqual(TEXT("Summary counts the hops"), Summary.Hops, 2);
	TestTrue(TEXT("Summary names the lowest-rate hop as the bottleneck"),
		Summary.BottleneckFrom == B && Summary.BottleneckTo == C
		&& FMath::IsNearlyEqual(Summary.BottleneckRateBps, 800.0, 1.0e-6));
	const FString Line = FormatRouteSummary(Summary);
	TestTrue(TEXT("Formatted summary shows path, bottleneck and margin"),
		Line.Contains(TEXT("A > B > C")) && Line.Contains(TEXT("bottleneck B > C"))
		&& Line.Contains(TEXT("0.8 kbps")) && Line.Contains(TEXT("6.5 dB")));
	TestEqual(TEXT("A disconnected route formats as NO SIGNAL"),
		FormatRouteSummary(SummarizeRoute(FCosmSignalStatus())), FString(TEXT("NO SIGNAL")));

	FCosmSignalFlow Flow;
	Flow.Id = TEXT("CareerDownlink");
	Flow.Priority = 10;
	Flow.Weight = 2.0;
	FCosmSignalAllocation Allocation;
	Allocation.Id = Flow.Id;
	Allocation.GrantedBps = 12500.0;
	const FString GrantedLine = FormatFlowAllocation(Flow, Allocation);
	TestTrue(TEXT("A granted flow line shows id, priority, weight and kbps"),
		GrantedLine.Contains(TEXT("CareerDownlink")) && GrantedLine.Contains(TEXT("P10"))
		&& GrantedLine.Contains(TEXT("w2.0")) && GrantedLine.Contains(TEXT("GRANTED 12.5 kbps")));
	Allocation.GrantedBps = 0.0;
	TestTrue(TEXT("A zero allocation formats as QUEUED"),
		FormatFlowAllocation(Flow, Allocation).Contains(TEXT("QUEUED 0.0 kbps")));
	Allocation.GrantedBps = 500.0;
	Allocation.bDemandLimited = true;
	TestTrue(TEXT("A demand-capped flow is marked DEMAND"),
		FormatFlowAllocation(Flow, Allocation).Contains(TEXT("DEMAND 0.5 kbps")));
	return true;
}

#endif
