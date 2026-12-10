#if WITH_DEV_AUTOMATION_TESTS

#include "CosmKepler.h"
#include "Misc/AutomationTest.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmEllipseOutlineTest, "CosmFoundry.Orbital.EllipseOutline",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmEllipseOutlineTest::RunTest(const FString& Parameters)
{
	constexpr int32 Segments = 32;
	constexpr double GM = 3.986004418e14;
	constexpr double ToleranceM = 0.002;
	FOrbitalElements Elements;
	Elements.SemiMajorAxisM = 8.0e6;
	Elements.InclinationDeg = 114.0;
	Elements.AscendingNodeDeg = 73.0;
	Elements.ArgPeriapsisDeg = -41.0;
	Elements.MeanAnomalyAtEpoch = 2.3;
	Elements.EpochTimeSec = 12345.0;
	FVector Points[Segments + 1];
	for (const double Eccentricity : {0.0, 0.91})
	{
		Elements.Eccentricity = Eccentricity;
		if (!TestTrue(TEXT("A tilted bound orbit yields a closed outline"),
			CosmKepler::SampleEllipseOutline(Elements, MakeArrayView(Points))))
		{
			return false;
		}
		TestTrue(TEXT("Last vertex exactly repeats the first"), Points[Segments] == Points[0]);
		const double A = Elements.SemiMajorAxisM;
		TestTrue(TEXT("First vertex is at periapsis"),
			FMath::IsNearlyEqual(Points[0].Size(), A * (1.0 - Eccentricity), ToleranceM));
		TestTrue(TEXT("Opposite vertex is at apoapsis"),
			FMath::IsNearlyEqual(Points[Segments / 2].Size(), A * (1.0 + Eccentricity), ToleranceM));

		const double MeanMotion = FMath::Sqrt(GM / (A * A * A));
		for (int32 Index = 0; Index < Segments; ++Index)
		{
			const double E = 2.0 * UE_DOUBLE_PI * Index / Segments;
			const double M = E - Eccentricity * FMath::Sin(E);
			const double TimeSec = Elements.EpochTimeSec + (M - Elements.MeanAnomalyAtEpoch) / MeanMotion;
			CosmKepler::FOrbitalState State;
			if (!TestTrue(*FString::Printf(TEXT("Vertex %d at e=%.2f matches the propagated position"), Index, Eccentricity),
				CosmKepler::SolveState(Elements, GM, TimeSec, State) && FVector::Dist(Points[Index], State.PosM) < ToleranceM))
			{
				return false;
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmInvalidEllipseOutlineTest, "CosmFoundry.Orbital.InvalidEllipseOutline",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmInvalidEllipseOutlineTest::RunTest(const FString& Parameters)
{
	FOrbitalElements Elements;
	FVector Triangle[4];
	TestFalse(TEXT("Two segments cannot close a polygon"),
		CosmKepler::SampleEllipseOutline(Elements, MakeArrayView(Triangle, 3)));
	TestTrue(TEXT("Three segments suffice"),
		CosmKepler::SampleEllipseOutline(Elements, MakeArrayView(Triangle)));
	for (const double AxisM : {-1.0, 0.0, std::numeric_limits<double>::infinity()})
	{
		Elements.SemiMajorAxisM = AxisM;
		TestFalse(TEXT("Reject invalid semi-major axis"), CosmKepler::SampleEllipseOutline(Elements, MakeArrayView(Triangle)));
	}
	Elements.SemiMajorAxisM = 50000.0;
	for (const double E : {-0.01, 1.0, 1.2, std::numeric_limits<double>::quiet_NaN()})
	{
		Elements.Eccentricity = E;
		TestFalse(TEXT("Reject invalid or unbound eccentricity"), CosmKepler::SampleEllipseOutline(Elements, MakeArrayView(Triangle)));
	}
	Elements.Eccentricity = 0.5;
	for (auto Angle : {&FOrbitalElements::InclinationDeg, &FOrbitalElements::AscendingNodeDeg, &FOrbitalElements::ArgPeriapsisDeg})
	{
		Elements.*Angle = std::numeric_limits<double>::quiet_NaN();
		TestFalse(TEXT("Reject nonfinite rotation"), CosmKepler::SampleEllipseOutline(Elements, MakeArrayView(Triangle)));
		Elements.*Angle = 0.0;
	}
	return true;
}

#endif
