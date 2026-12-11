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
	return true;
}

#endif
