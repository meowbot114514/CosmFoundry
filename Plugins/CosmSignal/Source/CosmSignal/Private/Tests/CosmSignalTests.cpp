#include "Misc/AutomationTest.h"

#include "CosmSignal.h"
#include "CosmSignalTypes.h"
#include "CosmVesselPartCatalog.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	FCosmSignalTerminal MakeSignalTerminal(
		FName Id, const FVector& PositionM,
		const TArray<FCosmAntennaSpec>& Antennas,
		bool bGroundStation = false, bool bRelay = false)
	{
		FCosmSignalTerminal Terminal;
		Terminal.Id = Id;
		Terminal.PositionM = PositionM;
		Terminal.Antennas = Antennas;
		Terminal.bGroundStation = bGroundStation;
		Terminal.bRelay = bRelay;
		return Terminal;
	}

	FCosmAntennaSpec XBand(
		double TxPowerW, double TxGainDbi, double RxGainDbi,
		double BandwidthHz, bool bRelay, double MaxRangeM,
		double RequiredSnrDb = 3.0)
	{
		return CosmSignal::MakeAntenna(
			TEXT("X"), 8.4e9, TxPowerW, TxGainDbi, RxGainDbi,
			BandwidthHz, RequiredSnrDb, bRelay, MaxRangeM);
	}

	FCosmAntennaSpec OpticalBand(
		double TxPowerW, double TxGainDbi, double RxGainDbi,
		double BandwidthHz, bool bRelay, double MaxRangeM)
	{
		return CosmSignal::MakeAntenna(
			TEXT("OPT"), 1.934e14, TxPowerW, TxGainDbi, RxGainDbi,
			BandwidthHz, 0.0, bRelay, MaxRangeM);
	}

	void RunOrbitRelayScenario(
		FAutomationTestBase& Test, const TCHAR* Label,
		double RadiusM, double RelayAltitudeM, double AtmosphereTopM)
	{
		const double RelayRadiusM = RadiusM + RelayAltitudeM;
		const double Angle1 = FMath::DegreesToRadians(30.0);
		const double Angle2 = FMath::DegreesToRadians(90.0);
		const double Angle3 = FMath::DegreesToRadians(150.0);
		const FVector GroundPos(RadiusM, 0.0, 0.0);
		const FVector TargetPos(-RadiusM, 0.0, 0.0);
		const FVector Relay1Pos(
			FMath::Cos(Angle1) * RelayRadiusM,
			FMath::Sin(Angle1) * RelayRadiusM, 0.0);
		const FVector Relay2Pos(
			FMath::Cos(Angle2) * RelayRadiusM,
			FMath::Sin(Angle2) * RelayRadiusM, 0.0);
		const FVector Relay3Pos(
			FMath::Cos(Angle3) * RelayRadiusM,
			FMath::Sin(Angle3) * RelayRadiusM, 0.0);

		const TArray<FCosmAntennaSpec> GroundAntennas = {
			XBand(1000.0, 60.0, 60.0, 5.0e6, true, 5.0e9)
		};
		const TArray<FCosmAntennaSpec> RelayAntennas = {
			XBand(50.0, 30.0, 30.0, 5.0e6, true, 5.0e7)
		};
		const TArray<FCosmAntennaSpec> TargetAntennas = {
			XBand(10.0, 20.0, 20.0, 100.0e3, false, 1.0e8)
		};

		TArray<FCosmSignalTerminal> Terminals;
		Terminals.Add(MakeSignalTerminal(
			TEXT("GROUND"), GroundPos, GroundAntennas, true, true));
		Terminals.Add(MakeSignalTerminal(
			TEXT("RELAY_1"), Relay1Pos, RelayAntennas, false, true));
		Terminals.Add(MakeSignalTerminal(
			TEXT("RELAY_2"), Relay2Pos, RelayAntennas, false, true));
		Terminals.Add(MakeSignalTerminal(
			TEXT("RELAY_3"), Relay3Pos, RelayAntennas, false, true));
		Terminals.Add(MakeSignalTerminal(
			TEXT("TARGET"), TargetPos, TargetAntennas, false, false));

		TArray<FCosmSignalBody> Bodies;
		FCosmSignalBody Body;
		Body.Name = FName(Label);
		Body.PositionM = FVector::ZeroVector;
		Body.RadiusM = RadiusM;
		Body.AtmosphereTopM = AtmosphereTopM;
		Body.bOpaque = true;
		Bodies.Add(Body);

		const FCosmSignalLink Direct = CosmSignal::EvaluateLink(
			Terminals[0], Terminals[3], Bodies);
		Test.TestFalse(
			FString::Printf(TEXT("%s: direct ground-target link is blocked"), Label),
			Direct.bValid);
		Test.TestTrue(
			FString::Printf(TEXT("%s: blocker names the body"), Label),
			Direct.bOccluded && Direct.Blocker == FName(Label));

		const FCosmSignalRoute Route = CosmSignal::FindRoute(
			TEXT("TARGET"), TEXT("GROUND"), Terminals, Bodies, 6);
		Test.TestTrue(
			FString::Printf(TEXT("%s: relay route reaches the ground station"), Label),
			Route.bConnected);
		Test.TestEqual(
			FString::Printf(TEXT("%s: route uses three relay hops"), Label),
			Route.Path.Num(), 5);
		Test.TestTrue(
			FString::Printf(TEXT("%s: route has positive margin"), Label),
			Route.MinMarginDb > 0.0);
		Test.TestTrue(
			FString::Printf(TEXT("%s: route uses relay 1"), Label),
			Route.Path.Contains(FName(TEXT("RELAY_1"))));
		Test.TestTrue(
			FString::Printf(TEXT("%s: route uses relay 2"), Label),
			Route.Path.Contains(FName(TEXT("RELAY_2"))));
		Test.TestTrue(
			FString::Printf(TEXT("%s: route uses relay 3"), Label),
			Route.Path.Contains(FName(TEXT("RELAY_3"))));
		Test.TestTrue(
			FString::Printf(TEXT("%s: route reports data rate"), Label),
			Route.DataRateBps > 0.0);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmSignalPathLossTest,
	"CosmFoundry.Signal.PathLoss",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSignalPathLossTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const double DistanceM = 1.0e6;
	const double FrequencyHz = 8.4e9;
	const double ExpectedDb = 20.0 * FMath::LogX(
		10.0, 4.0 * UE_DOUBLE_PI * DistanceM * FrequencyHz
			/ CosmSignal::SpeedOfLightMps);
	const double ActualDb = CosmSignal::FreeSpacePathLossDb(
		DistanceM, FrequencyHz);
	TestTrue(TEXT("FSPL matches the closed form"),
		FMath::IsNearlyEqual(ActualDb, ExpectedDb, 1.0e-9));
	TestTrue(TEXT("FSPL grows by 20 dB for a 10x range"),
		FMath::IsNearlyEqual(
			CosmSignal::FreeSpacePathLossDb(DistanceM * 10.0, FrequencyHz),
			ActualDb + 20.0, 1.0e-6));
	TestTrue(TEXT("1 AU adds the documented plasma term"),
		FMath::IsNearlyEqual(
			CosmSignal::DeepSpacePlasmaLossDb(CosmSignal::AstronomicalUnitM),
			0.02, 1.0e-9));
	const double NoiseDbW = CosmSignal::NoisePowerDbW(1.0e6, 2.0);
	TestTrue(TEXT("Noise floor is finite and negative"), NoiseDbW < -100.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmSignalOcclusionTest,
	"CosmFoundry.Signal.Occlusion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSignalOcclusionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const double RadiusM = 6.371e6;
	FCosmSignalBody Earth;
	Earth.Name = TEXT("Earth");
	Earth.RadiusM = RadiusM;
	Earth.AtmosphereTopM = 100.0e3;
	TArray<FCosmSignalBody> Bodies = { Earth };
	const TArray<FCosmAntennaSpec> Antennas = {
		XBand(1000.0, 60.0, 60.0, 1.0e6, true, 5.0e9)
	};
	const FCosmSignalTerminal A = MakeSignalTerminal(
		TEXT("A"), FVector(RadiusM, 0, 0), Antennas, true, true);
	const FCosmSignalTerminal B = MakeSignalTerminal(
		TEXT("B"), FVector(-RadiusM, 0, 0), Antennas, true, true);
	const FCosmSignalLink Blocked = CosmSignal::EvaluateLink(A, B, Bodies);
	TestTrue(TEXT("Opposite sides of a planet are occluded"), Blocked.bOccluded);
	TestTrue(TEXT("The blocker is the planet"),
		Blocked.Blocker == FName(TEXT("Earth")));

	const FCosmSignalTerminal C = MakeSignalTerminal(
		TEXT("C"), FVector(RadiusM + 1.0e6, 0, 0), Antennas, false, false);
	const FCosmSignalLink Clear = CosmSignal::EvaluateLink(A, C, Bodies);
	TestTrue(TEXT("A surface station can see a satellite overhead"),
		Clear.bValid && !Clear.bOccluded);
	TestTrue(TEXT("Overhead path sees some atmosphere"),
		Clear.AtmosphericLossDb > 0.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmSignalEarthRelayTest,
	"CosmFoundry.Signal.EarthOrbitRelay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSignalEarthRelayTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	RunOrbitRelayScenario(*this, TEXT("Earth"), 6.371e6, 1.5e6, 100.0e3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmSignalMoonRelayTest,
	"CosmFoundry.Signal.MoonOrbitRelay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSignalMoonRelayTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	RunOrbitRelayScenario(*this, TEXT("Moon"), 1.737e6, 0.8e6, 0.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmSignalFoundryRelayTest,
	"CosmFoundry.Signal.FoundryOrbitRelay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSignalFoundryRelayTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	RunOrbitRelayScenario(*this, TEXT("Foundry-1"), 2.0e6, 1.0e6, 80.0e3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmSignalDeepSpaceTest,
	"CosmFoundry.Signal.DeepSpaceLink",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSignalDeepSpaceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TArray<FCosmSignalBody> Bodies;
	FCosmSignalBody Star;
	Star.Name = TEXT("Star");
	Star.RadiusM = 7.0e8;
	Star.bOpaque = true;
	Bodies.Add(Star);

	const TArray<FCosmAntennaSpec> Optical = {
		OpticalBand(1000.0, 95.0, 95.0, 1000.0, true, 1.0e13)
	};
	const FCosmSignalTerminal Ground = MakeSignalTerminal(
		TEXT("DSN"), FVector(CosmSignal::AstronomicalUnitM, 0, 0),
		Optical, true, true);
	const FCosmSignalTerminal Near = MakeSignalTerminal(
		TEXT("PROBE_1AU"),
		FVector(CosmSignal::AstronomicalUnitM * 2.0, 0, 0),
		Optical, false, false);
	const FCosmSignalTerminal Far = MakeSignalTerminal(
		TEXT("PROBE_10AU"),
		FVector(CosmSignal::AstronomicalUnitM * 11.0, 0, 0),
		Optical, false, false);
	const FCosmSignalTerminal TooFar = MakeSignalTerminal(
		TEXT("PROBE_40AU"),
		FVector(CosmSignal::AstronomicalUnitM * 41.0, 0, 0),
		Optical, false, false);

	const FCosmSignalLink NearLink =
		CosmSignal::EvaluateLink(Ground, Near, Bodies);
	const FCosmSignalLink FarLink =
		CosmSignal::EvaluateLink(Ground, Far, Bodies);
	const FCosmSignalLink TooFarLink =
		CosmSignal::EvaluateLink(Ground, TooFar, Bodies);

	TestTrue(TEXT("Optical link closes at 1 AU"), NearLink.bValid);
	TestTrue(TEXT("Deep-space link has positive margin"), NearLink.MarginDb > 0.0);
	TestTrue(TEXT("Deep-space link carries data"), NearLink.DataRateBps > 0.0);
	TestTrue(TEXT("10 AU link still closes"), FarLink.bValid);
	TestTrue(TEXT("10x distance costs about 20 dB"),
		NearLink.MarginDb - FarLink.MarginDb > 18.0);
	TestFalse(TEXT("40 AU exceeds the link/range budget"), TooFarLink.bValid);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmSignalAntennaCatalogTest,
	"CosmFoundry.Signal.AntennaCatalog",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmSignalDistanceSweepTest,
	"CosmFoundry.Signal.DistanceSweep",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSignalDistanceSweepTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	// Same terminal on both ends, no atmosphere/occluders: only distance may
	// change the link budget. 20 W, 30 dBi at both ends, 1 MHz X-band.
	const TArray<FCosmAntennaSpec> Antennas = {
		CosmSignal::MakeAntenna(
			TEXT("X"), 8.4e9, 20.0, 30.0, 30.0,
			1.0e6, 3.0, false, 1.0e9)
	};
	const FCosmSignalTerminal Source = MakeSignalTerminal(
		TEXT("SOURCE"), FVector::ZeroVector, Antennas, false, false);
	const TArray<FCosmSignalBody> NoBodies;
	const TArray<double> Distances = {
		1.0e6, 2.0e6, 5.0e6, 1.0e7, 2.0e7,
		5.0e7, 1.0e8, 1.5e8, 2.0e8, 5.0e8
	};

	TArray<FCosmSignalLink> Links;
	FCosmSignalLink Previous;
	for (int32 Index = 0; Index < Distances.Num(); ++Index)
	{
		const double DistanceM = Distances[Index];
		const FCosmSignalTerminal Probe = MakeSignalTerminal(
			TEXT("PROBE"), FVector(DistanceM, 0.0, 0.0), Antennas, false, false);
		const FCosmSignalLink Link =
			CosmSignal::EvaluateLink(Source, Probe, NoBodies);
		Links.Add(Link);

		TestTrue(
			*FString::Printf(TEXT("distance %d is measured"), Index),
			FMath::IsNearlyEqual(Link.DistanceM, DistanceM, 1.0e-3));
		TestFalse(
			*FString::Printf(TEXT("distance %d is not occluded"), Index),
			Link.bOccluded);
		TestTrue(
			*FString::Printf(TEXT("distance %d reports no blocker"), Index),
			Link.Blocker.IsNone());
		TestTrue(
			*FString::Printf(TEXT("distance %d validity follows margin"), Index),
			Link.bValid == (Link.MarginDb >= 0.0));
		TestTrue(
			*FString::Printf(TEXT("distance %d latency is d/c"), Index),
			FMath::IsNearlyEqual(
				Link.LatencySec,
				DistanceM / CosmSignal::SpeedOfLightMps, 1.0e-9));

		if (Index > 0)
		{
			TestTrue(
				*FString::Printf(TEXT("distance %d path loss increases"), Index),
				Link.PathLossDb > Previous.PathLossDb);
			TestTrue(
				*FString::Printf(TEXT("distance %d received power falls"), Index),
				Link.ReceivedPowerDbW < Previous.ReceivedPowerDbW);
			TestTrue(
				*FString::Printf(TEXT("distance %d SNR falls"), Index),
				Link.SnrDb < Previous.SnrDb);
			TestTrue(
				*FString::Printf(TEXT("distance %d margin falls"), Index),
				Link.MarginDb < Previous.MarginDb);
			TestTrue(
				*FString::Printf(TEXT("distance %d data rate is non-increasing"), Index),
				Link.DataRateBps <= Previous.DataRateBps + 1.0e-6);

			const double StepRatio = DistanceM / Distances[Index - 1];
			if (StepRatio > 9.99 && StepRatio < 10.01)
			{
				const double LossStep = Link.PathLossDb - Previous.PathLossDb;
				TestTrue(
					*FString::Printf(TEXT("distance %d costs 20 dB per decade"), Index),
					FMath::IsNearlyEqual(LossStep, 20.0, 0.02));
			}
		}

		AddInfo(FString::Printf(
			TEXT("%7.1f Mm  FSPL %6.2f dB  SNR %7.2f dB  margin %7.2f dB  %s"),
			DistanceM / 1.0e6, Link.PathLossDb, Link.SnrDb, Link.MarginDb,
			Link.bValid ? TEXT("LINK") : TEXT("NO LINK")));
		Previous = Link;
	}

	TestTrue(TEXT("The 100 Mm link still closes"), Links[6].bValid);
	TestTrue(TEXT("The 100 Mm link carries data"), Links[6].DataRateBps > 0.0);
	TestFalse(TEXT("The 150 Mm link exceeds the budget"), Links[7].bValid);
	TestEqual(TEXT("The failed link reports no data rate"), Links[7].DataRateBps, 0.0);

	// Route layer: the same distance behavior must be visible through
	// FindRouteToGround(), not just the raw link helper.
	const FCosmSignalTerminal Ground = MakeSignalTerminal(
		TEXT("DSN"), FVector::ZeroVector, Antennas, true, true);
	const FCosmSignalTerminal NearProbe = MakeSignalTerminal(
		TEXT("PROBE"), FVector(1.0e8, 0.0, 0.0), Antennas, false, false);
	const FCosmSignalTerminal FarProbe = MakeSignalTerminal(
		TEXT("PROBE"), FVector(1.5e8, 0.0, 0.0), Antennas, false, false);

	const FCosmSignalRoute NearRoute = CosmSignal::FindRouteToGround(
		TEXT("PROBE"), {Ground, NearProbe}, NoBodies, 4);
	const FCosmSignalRoute FarRoute = CosmSignal::FindRouteToGround(
		TEXT("PROBE"), {Ground, FarProbe}, NoBodies, 4);
	TestTrue(TEXT("Near probe routes to the ground station"), NearRoute.bConnected);
	TestTrue(TEXT("Near route has a positive bottleneck"), NearRoute.MinMarginDb > 0.0);
	TestTrue(TEXT("Near route carries data"), NearRoute.DataRateBps > 0.0);
	TestFalse(TEXT("Far probe routes to the ground station"), FarRoute.bConnected);
	return true;
}

bool FCosmSignalAntennaCatalogTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UPartDefinition* Omni = CosmPartCatalog::CreatePart(
		GetTransientPackage(), TEXT("antenna_omni"));
	UPartDefinition* Dish = CosmPartCatalog::CreatePart(
		GetTransientPackage(), TEXT("antenna_dish"));
	UPartDefinition* Relay = CosmPartCatalog::CreatePart(
		GetTransientPackage(), TEXT("antenna_relay"));
	UPartDefinition* Optical = CosmPartCatalog::CreatePart(
		GetTransientPackage(), TEXT("antenna_optical"));

	TestTrue(TEXT("Omni antenna exists and is valid"),
		Omni && Omni->HasAntenna());
	TestTrue(TEXT("Dish antenna exists and is valid"),
		Dish && Dish->HasAntenna());
	TestTrue(TEXT("Relay antenna exists and can relay"),
		Relay && Relay->HasAntenna() && Relay->Antenna.bCanRelay);
	TestTrue(TEXT("Optical antenna exists and can relay"),
		Optical && Optical->HasAntenna() && Optical->Antenna.bCanRelay);
	if (Omni && Dish && Relay && Optical)
	{
		TestTrue(TEXT("Antenna bands are distinct"),
			Omni->Antenna.Band != Dish->Antenna.Band
			&& Relay->Antenna.Band != Optical->Antenna.Band);
		TestTrue(TEXT("Optical antenna uses a THz carrier"),
			Optical->Antenna.FrequencyHz > 1.0e12);
		TestTrue(TEXT("Relay antenna has a finite relay range"),
			Relay->Antenna.MaxRangeM > 0.0);
	}
	return true;
}

#endif