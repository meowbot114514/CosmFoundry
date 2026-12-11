#if WITH_DEV_AUTOMATION_TESTS

#include "CosmEncounterWindow.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmEncounterWindowTest, "CosmFoundry.Orbital.EncounterWindow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmEncounterWindowTest::RunTest(const FString& Parameters)
{
	constexpr double GM = 1.0e14;
	FOrbitalElements From, To;
	From.SemiMajorAxisM = 1.2e7;
	To.SemiMajorAxisM = 1.8e7;
	To.MeanAnomalyAtEpoch = 0.9;
	To.InclinationDeg = 4.0;
	const double TransferSec = UE_DOUBLE_PI * FMath::Sqrt(FMath::Pow(0.5 * (From.SemiMajorAxisM + To.SemiMajorAxisM), 3.0) / GM);
	CosmEncounterWindow::FSearch Range;
	Range.EarliestDepartureSec = Range.LatestDepartureSec = 100.0;
	Range.MinDurationSec = Range.MaxDurationSec = TransferSec * 0.65;
	Range.MinimumPeriapsisM = 2.0e6;
	Range.DepartureParkingMps = 1450.0;
	Range.ArrivalParkingMps = 900.0;
	CosmEncounterWindow::FWindow Fixed, Best;
	if (!TestTrue(TEXT("Solve one admissible departure and duration"), CosmEncounterWindow::Find(From, To, GM, Range, Fixed))) { return false; }
	Range.LatestDepartureSec += TransferSec;
	Range.MaxDurationSec = TransferSec * 1.45;
	if (!TestTrue(TEXT("Search both epochs across the same conics"), CosmEncounterWindow::Find(From, To, GM, Range, Best))) { return false; }
	TestTrue(TEXT("Chosen trajectory improves total departure and capture cost"), Best.TotalCostMps() < Fixed.TotalCostMps());
	TestTrue(TEXT("Arrival and departure remain within the requested domain"), Best.DepartureSec >= Range.EarliestDepartureSec
		&& Best.DepartureSec <= Range.LatestDepartureSec && Best.DurationSec >= Range.MinDurationSec && Best.DurationSec <= Range.MaxDurationSec);
	FOrbitalElements Transfer;
	CosmKepler::FOrbitalState Arrival;
	if (TestTrue(TEXT("Propagate selected launch velocity independently to encounter"),
		CosmKepler::StateToElements(Best.Origin.PosM, Best.DepartureVelocityMps, GM, Best.DepartureSec, Transfer)
		&& CosmKepler::SolveState(Transfer, GM, Best.DepartureSec + Best.DurationSec, Arrival)))
	{
		TestTrue(TEXT("Transfer intersects the destination at the selected time"), FVector::Dist(Arrival.PosM, Best.Destination.PosM) < 25.0);
		TestTrue(TEXT("Transfer stays above the exclusion radius"), Transfer.SemiMajorAxisM * (1.0 - Transfer.Eccentricity) >= Range.MinimumPeriapsisM);
	}
	Range.MinimumPeriapsisM = From.SemiMajorAxisM * 1.1;
	TestFalse(TEXT("Reject a search with the origin inside the exclusion radius"), CosmEncounterWindow::Find(From, To, GM, Range, Best));
	constexpr double ParkingR = 2.e6, LocalGM = 3.e12, ExcessSpeed = 1200.0;
	const CosmKepler::FOrbitalState Parking{FVector(ParkingR, 0, 0), FVector(0, FMath::Sqrt(LocalGM / ParkingR), 0)};
	const double E = 1.0 + ParkingR * FMath::Square(ExcessSpeed) / LocalGM;
	const FVector Asymptote(-1.0 / E, FMath::Sqrt(1.0 - 1.0 / (E * E)), 0.0);
	FVector Escape;
	if (TestTrue(TEXT("Departure from the safe periapsis of an escaping hyperbola"),
		CosmEncounterWindow::EscapeVelocity(Parking, LocalGM, Asymptote * ExcessSpeed, ParkingR - 1.0, Escape)))
	{
		TestTrue(TEXT("At periapsis the impulse is tangential"), FMath::Abs(Escape.X) < 1.e-6 && Escape.Y > Parking.VelMps.Y);
		TestEqual(TEXT("Hyperbolic excess energy"), Escape.SizeSquared() - 2.0 * LocalGM / ParkingR, FMath::Square(ExcessSpeed), 1.e-6);
		FOrbitalElements EscapeConic;
		CosmKepler::FOrbitalState Far;
		TestTrue(TEXT("Propagated departure approaches the requested outgoing velocity"),
			CosmKepler::StateToElements(Parking.PosM, Escape, LocalGM, 0.0, EscapeConic)
			&& CosmKepler::SolveState(EscapeConic, LocalGM, 5.e6, Far)
			&& FVector::Dist(Far.VelMps, Asymptote * ExcessSpeed) < 1.0);
	}
	return true;
}

#endif
