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


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmSignalPointingSolarTest,
	"CosmFoundry.Signal.PointingAndSolar",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSignalPointingSolarTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	auto Directional = [](double GainDbi, double BeamwidthDeg, bool bBodyFixed)
	{
		FCosmAntennaSpec Spec = XBand(50.0, GainDbi, GainDbi, 10.0e6, false, 5.0e9);
		Spec.BeamwidthDeg = BeamwidthDeg;
		Spec.BoresightLocal = FVector(-1.0, 0.0, 0.0);
		Spec.bBodyFixed = bBodyFixed;
		return Spec;
	};
	const TArray<FCosmAntennaSpec> ProbeAntennas = { Directional(32.0, 10.0, true) };
	const TArray<FCosmAntennaSpec> GroundAntennas = { Directional(32.0, 10.0, false) };
	const TArray<FCosmSignalBody> NoBodies;
	FCosmSignalTerminal Probe = MakeSignalTerminal(
		TEXT("PROBE"), FVector(1.0e6, 0.0, 0.0), ProbeAntennas);
	FCosmSignalTerminal Ground = MakeSignalTerminal(
		TEXT("GROUND"), FVector::ZeroVector, GroundAntennas, true);

	const FCosmSignalLink Aligned = CosmSignal::EvaluateLink(Probe, Ground, NoBodies);
	TestTrue(TEXT("The aligned directional dish closes its link"), Aligned.bValid);
	TestEqual(TEXT("An aligned chassis antenna has no pointing loss"), Aligned.PointingLossDb, 0.0);

	Probe.Attitude = FQuat(FVector::UpVector, FMath::DegreesToRadians(15.0));
	const FCosmSignalLink Rotated = CosmSignal::EvaluateLink(Probe, Ground, NoBodies);
	const double ExpectedRotatedLoss = 12.0 * FMath::Square(15.0 / 10.0);
	TestTrue(TEXT("A 15 deg chassis error on a 10 deg beam costs about 27 dB"),
		FMath::IsNearlyEqual(Rotated.PointingLossDb, ExpectedRotatedLoss, 1.0e-3));
	TestTrue(TEXT("Pointing loss reduces margin one-for-one"),
		FMath::IsNearlyEqual(Aligned.MarginDb - Rotated.MarginDb, ExpectedRotatedLoss, 0.05));
	TestTrue(TEXT("A 27 dB loss still closes when the raw margin is large"), Rotated.bValid);

	Probe.Attitude = FQuat(FVector::UpVector, FMath::DegreesToRadians(30.0));
	const FCosmSignalLink Mispointed = CosmSignal::EvaluateLink(Probe, Ground, NoBodies);
	TestTrue(TEXT("Pointing loss is clamped to 60 dB far outside the main lobe"),
		FMath::IsNearlyEqual(Mispointed.PointingLossDb, 60.0, 1.0e-3));
	TestFalse(TEXT("A far mispointed link drops below the threshold"), Mispointed.bValid);

	Probe.Attitude = FQuat::Identity;
	Probe.AttitudeErrorDeg = 4.0;
	const FCosmSignalLink Uncertain = CosmSignal::EvaluateLink(Probe, Ground, NoBodies);
	const double ExpectedErrorLoss = 12.0 * FMath::Square(4.0 / 10.0);
	TestTrue(TEXT("Attitude error adds to the pointing offset"),
		FMath::IsNearlyEqual(Uncertain.PointingLossDb, ExpectedErrorLoss, 1.0e-3));
	Probe.AttitudeErrorDeg = 0.0;

	// Isotropic (BeamwidthDeg=0) antennas keep the legacy fixed-gain model.
	FCosmSignalTerminal IsotropicProbe = Probe;
	IsotropicProbe.Antennas[0].BeamwidthDeg = 0.0;
	IsotropicProbe.Attitude = FQuat(FVector::UpVector, FMath::DegreesToRadians(75.0));
	const FCosmSignalLink Isotropic =
		CosmSignal::EvaluateLink(IsotropicProbe, Ground, NoBodies);
	TestEqual(TEXT("An isotropic antenna ignores chassis attitude"),
		Isotropic.PointingLossDb, 0.0);
	TestEqual(TEXT("An isotropic link keeps the aligned margin"),
		Isotropic.MarginDb, Aligned.MarginDb, 1.0e-6);

	// Solar noise: the receiver main beam points at the transmitter; a star
	// behind the transmitter on the same line of sight raises the noise floor.
	FCosmSignalBody Star;
	Star.Name = TEXT("Star");
	Star.bOpaque = false;
	Star.bStar = true;
	Star.PositionM = FVector(1.0e12, 0.0, 0.0);
	const FCosmSignalLink SunInBeam =
		CosmSignal::EvaluateLink(Probe, Ground, { Star });
	const double ExpectedSunNoise = 10.0 * FMath::LogX(10.0, 1.0 + 50000.0 / 290.0);
	TestTrue(TEXT("A star in the receiver main lobe adds solar noise"),
		FMath::IsNearlyEqual(SunInBeam.SolarNoiseDb, ExpectedSunNoise, 1.0e-3));
	TestTrue(TEXT("Solar noise reduces the link margin"),
		Aligned.MarginDb - SunInBeam.MarginDb > 20.0);
	Star.PositionM = FVector(0.0, 1.0e12, 0.0);
	const FCosmSignalLink SunOffBeam =
		CosmSignal::EvaluateLink(Probe, Ground, { Star });
	TestEqual(TEXT("A star 90 deg off a 10 deg beam adds no noise"),
		SunOffBeam.SolarNoiseDb, 0.0);
	FCosmSignalTerminal IsotropicGround = Ground;
	IsotropicGround.Antennas[0].BeamwidthDeg = 0.0;
	const FCosmSignalLink IsotropicSun =
		CosmSignal::EvaluateLink(Probe, IsotropicGround, { Star });
	TestEqual(TEXT("Isotropic antennas have no modelled solar noise"),
		IsotropicSun.SolarNoiseDb, 0.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmSignalRainAttenuationTest,
	"CosmFoundry.Signal.RainAttenuation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSignalRainAttenuationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const double RadiusM = 6.371e6;
	FCosmSignalBody Wet;
	Wet.Name = TEXT("WetWorld");
	Wet.RadiusM = RadiusM;
	Wet.AtmosphereTopM = 100.0e3;
	Wet.RainRateMmPerHour = 25.0;
	const double AltitudeM = 1.0e6;
	const FVector GroundPos(RadiusM, 0.0, 0.0);
	const FVector OrbitPos(RadiusM + AltitudeM, 0.0, 0.0);
	auto AntennaAt = [](double FrequencyHz, FName Band)
	{
		return CosmSignal::MakeAntenna(
			Band, FrequencyHz, 1000.0, 60.0, 60.0, 5.0e6, 0.0, true, 5.0e9);
	};
	auto MakePair = [&](const FCosmAntennaSpec& Spec, FCosmSignalTerminal& OutGround, FCosmSignalTerminal& OutProbe)
	{
		const TArray<FCosmAntennaSpec> Antennas = { Spec };
		OutGround = MakeSignalTerminal(TEXT("GROUND"), GroundPos, Antennas, true, true);
		OutProbe = MakeSignalTerminal(TEXT("PROBE"), OrbitPos, Antennas, false, false);
	};

	FCosmSignalTerminal GroundX, ProbeX;
	MakePair(AntennaAt(8.4e9, TEXT("X")), GroundX, ProbeX);
	const FCosmSignalBody Dry = [&]() { FCosmSignalBody B = Wet; B.RainRateMmPerHour = 0.0; return B; }();
	const FCosmSignalLink DryLink = CosmSignal::EvaluateLink(GroundX, ProbeX, { Dry });
	const FCosmSignalLink WetLink = CosmSignal::EvaluateLink(GroundX, ProbeX, { Wet });
	TestEqual(TEXT("A dry body adds no rain loss"), DryLink.RainLossDb, 0.0);
	TestTrue(TEXT("A 25 mm/h X-band rain layer crossing costs measurable dB"),
		WetLink.RainLossDb > 0.5 && WetLink.RainLossDb < 10.0);
	TestTrue(TEXT("Rain loss reduces margin one-for-one"),
		FMath::IsNearlyEqual(DryLink.MarginDb - WetLink.MarginDb, WetLink.RainLossDb, 1.0e-3));
	TestTrue(TEXT("Rain loss is included in PathLossDb"),
		FMath::IsNearlyEqual(WetLink.PathLossDb - DryLink.PathLossDb, WetLink.RainLossDb, 1.0e-3));
	TestTrue(TEXT("The link remains diagnostic and reports its new margin"),
		WetLink.SnrDb < DryLink.SnrDb);

	FCosmSignalBody Heavy = Wet;
	Heavy.RainRateMmPerHour = 50.0;
	const FCosmSignalLink HeavyLink = CosmSignal::EvaluateLink(GroundX, ProbeX, { Heavy });
	TestTrue(TEXT("Heavier rain attenuates more"), HeavyLink.RainLossDb > WetLink.RainLossDb);

	// Frequency scaling: S < X < optical for the same rain layer geometry.
	FCosmSignalTerminal GroundS, ProbeS, GroundOpt, ProbeOpt;
	MakePair(AntennaAt(2.2e9, TEXT("S")), GroundS, ProbeS);
	MakePair(AntennaAt(1.934e14, TEXT("OPT")), GroundOpt, ProbeOpt);
	const FCosmSignalLink SLink = CosmSignal::EvaluateLink(GroundS, ProbeS, { Wet });
	const FCosmSignalLink OptLink = CosmSignal::EvaluateLink(GroundOpt, ProbeOpt, { Wet });
	TestTrue(TEXT("Rain attenuation increases from S to X to optical"),
		SLink.RainLossDb < WetLink.RainLossDb && WetLink.RainLossDb < OptLink.RainLossDb);
	TestTrue(TEXT("Optical rain crossing is severe"), OptLink.RainLossDb > 20.0);

	// A ray that stays in space never enters the lower rain layer.
	const TArray<FCosmAntennaSpec> HighAntennas = { AntennaAt(8.4e9, TEXT("X")) };
	const FCosmSignalTerminal HighA = MakeSignalTerminal(
		TEXT("HIGH_A"), FVector(RadiusM + 5.0e6, 0.0, 0.0), HighAntennas);
	const FCosmSignalTerminal HighB = MakeSignalTerminal(
		TEXT("HIGH_B"), FVector(RadiusM + 5.0e6, 1.0e6, 0.0), HighAntennas);
	const FCosmSignalLink HighLink = CosmSignal::EvaluateLink(HighA, HighB, { Wet });
	TestEqual(TEXT("A link that stays above the rain layer is not attenuated"),
		HighLink.RainLossDb, 0.0);
	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmSignalAutoWeatherTest,
	"CosmFoundry.Signal.AutoWeather",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSignalAutoWeatherTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const double First = CosmSignal::WeatherRainRateMmPerHour(TEXT("Foundry-1"), 12345.0);
	const double Again = CosmSignal::WeatherRainRateMmPerHour(TEXT("Foundry-1"), 12345.0);
	TestEqual(TEXT("Weather is deterministic for the same body and time"), Again, First);
	TestTrue(TEXT("Rain rate stays inside the game range"),
		First >= 0.0 && First <= 80.0);
	bool bSawDry = false;
	bool bSawWet = false;
	bool bDiffersFromOtherBody = false;
	double PreviousOther = CosmSignal::WeatherRainRateMmPerHour(TEXT("Dustmoon"), 0.0);
	for (int32 Step = 0; Step < 48; ++Step)
	{
		const double TimeSec = Step * 1800.0;
		const double Rain = CosmSignal::WeatherRainRateMmPerHour(TEXT("Foundry-1"), TimeSec);
		const double Other = CosmSignal::WeatherRainRateMmPerHour(TEXT("Dustmoon"), TimeSec);
		TestTrue(TEXT("Every sampled rain rate is finite and bounded"),
			FMath::IsFinite(Rain) && Rain >= 0.0 && Rain <= 80.0);
		bSawDry |= Rain <= 0.0;
		bSawWet |= Rain > 0.0;
		bDiffersFromOtherBody |= !FMath::IsNearlyEqual(Rain, Other, 1.0e-6)
			&& !FMath::IsNearlyEqual(Other, PreviousOther, 1.0e-6);
		PreviousOther = Other;
	}
	TestTrue(TEXT("A 24 h sample contains dry periods"), bSawDry);
	TestTrue(TEXT("A 24 h sample contains wet periods"), bSawWet);
	TestTrue(TEXT("Different bodies have independent weather phases"), bDiffersFromOtherBody);
	TestTrue(TEXT("Negative universe times are handled"),
		FMath::IsFinite(CosmSignal::WeatherRainRateMmPerHour(TEXT("Foundry-1"), -3600.0)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmSignalHalfDuplexModelTest,
	"CosmFoundry.Signal.HalfDuplexModel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSignalHalfDuplexModelTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	auto MakeRoute = [](int32 Hops, double MarginDb)
	{
		FCosmSignalRoute Route;
		Route.bConnected = true;
		Route.MinMarginDb = MarginDb;
		Route.Path = { TEXT("A"), TEXT("R"), TEXT("G") };
		if (Hops == 1)
		{
			Route.Path = { TEXT("A"), TEXT("G") };
		}
		for (int32 Index = 0; Index < Hops; ++Index)
		{
			FCosmSignalLink& Link = Route.Links.AddDefaulted_GetRef();
			Link.bValid = true;
			Link.DataRateBps = 1000.0;
		}
		Route.DataRateBps = 1000.0;
		return Route;
	};

	FCosmSignalModelOptions Defaults;
	const FCosmSignalRoute Relay = MakeRoute(2, 20.0);
	TestEqual(TEXT("Default model leaves the route factor at one"),
		CosmSignal::ModeledRateFactor(Relay, Defaults), 1.0);
	FCosmSignalRoute Untouched = Relay;
	CosmSignal::ApplyModelToRoute(Untouched, Defaults);
	TestEqual(TEXT("Default model leaves link and route rates untouched"),
		Untouched.Links[0].DataRateBps, 1000.0);
	TestEqual(TEXT("Default model leaves the route bottleneck untouched"),
		Untouched.DataRateBps, 1000.0);

	FCosmSignalModelOptions Protocol;
	Protocol.ProtocolOverhead = 0.1;
	FCosmSignalRoute ProtocolRoute = Relay;
	CosmSignal::ApplyModelToRoute(ProtocolRoute, Protocol);
	TestTrue(TEXT("Protocol overhead removes its fraction from every hop"),
		FMath::IsNearlyEqual(ProtocolRoute.Links[0].DataRateBps, 900.0, 1.0e-6)
		&& FMath::IsNearlyEqual(ProtocolRoute.Links[1].DataRateBps, 900.0, 1.0e-6)
		&& FMath::IsNearlyEqual(ProtocolRoute.DataRateBps, 900.0, 1.0e-6));
	Protocol.ProtocolOverhead = 5.0;
	FCosmSignalRoute Clamped = Relay;
	CosmSignal::ApplyModelToRoute(Clamped, Protocol);
	TestTrue(TEXT("Protocol overhead clamps to 90 percent"),
		FMath::IsNearlyEqual(Clamped.DataRateBps, 100.0, 1.0e-6));

	FCosmSignalModelOptions HalfDuplex;
	HalfDuplex.bHalfDuplexRelays = true;
	FCosmSignalRoute HalfRelay = Relay;
	CosmSignal::ApplyModelToRoute(HalfRelay, HalfDuplex);
	TestTrue(TEXT("A route with an intermediate relay runs at half rate"),
		FMath::IsNearlyEqual(HalfRelay.DataRateBps, 500.0, 1.0e-6));
	const FCosmSignalRoute Direct = MakeRoute(1, 20.0);
	TestEqual(TEXT("A direct route is unaffected by half-duplex relays"),
		CosmSignal::ModeledRateFactor(Direct, HalfDuplex), 1.0);

	FCosmSignalModelOptions Retransmit;
	Retransmit.bRetransmission = true;
	const double HighMarginFactor = CosmSignal::ModeledRateFactor(Relay, Retransmit);
	const double ExpectedHighMargin = 1.0 - 0.5 * FMath::Exp(-20.0 / 6.0);
	TestTrue(TEXT("Retransmission factor follows the margin formula"),
		FMath::IsNearlyEqual(HighMarginFactor, ExpectedHighMargin, 1.0e-9));
	TestEqual(TEXT("At the 0 dB threshold retransmission costs half the rate"),
		CosmSignal::ModeledRateFactor(MakeRoute(2, 0.0), Retransmit), 0.5);

	FCosmSignalModelOptions Combined;
	Combined.bHalfDuplexRelays = true;
	Combined.bRetransmission = true;
	Combined.ProtocolOverhead = 0.2;
	FCosmSignalRoute CombinedRoute = Relay;
	CosmSignal::ApplyModelToRoute(CombinedRoute, Combined);
	const double ExpectedCombined = 0.8 * 0.5 * ExpectedHighMargin;
	TestTrue(TEXT("Model factors multiply across overhead, half-duplex and retries"),
		FMath::IsNearlyEqual(CombinedRoute.Links[0].DataRateBps, 1000.0 * ExpectedCombined, 1.0e-6)
		&& FMath::IsNearlyEqual(CombinedRoute.Links[1].DataRateBps, 1000.0 * ExpectedCombined, 1.0e-6)
		&& FMath::IsNearlyEqual(CombinedRoute.DataRateBps, 1000.0 * ExpectedCombined, 1.0e-6));
	return true;
}

#endif