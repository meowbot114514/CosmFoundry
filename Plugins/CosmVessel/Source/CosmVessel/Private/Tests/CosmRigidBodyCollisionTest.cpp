#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmRigidBodyCollision.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmDebrisCollisionCapsuleTest,
	"CosmFoundry.Vessel.DebrisCollisionCapsule",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmDebrisCollisionCapsuleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// Overlapping coaxial capsules: penetration = R1 + R2 - distance.
	FCosmCollisionCapsule A;
	A.A = FVector(0.0, 0.0, -2.0);
	A.B = FVector(0.0, 0.0, 2.0);
	A.RadiusM = 1.0;
	FCosmCollisionCapsule B;
	B.A = FVector(0.6, 0.0, -1.0);
	B.B = FVector(0.6, 0.0, 1.0);
	B.RadiusM = 0.8;
	const FCosmCollisionContact Hit = CosmCollideCapsules(A, B);
	TestTrue(TEXT("Overlapping capsules hit"), Hit.bHit);
	TestTrue(TEXT("Penetration is skin overlap"), FMath::IsNearlyEqual(Hit.PenetrationM, 1.2, 1.0e-6));
	TestTrue(TEXT("Normal points from B to A"), Hit.Normal.X < -0.999 && FMath::Abs(Hit.Normal.Y) < 1.0e-6);

	// Separated parallel capsules miss.
	B.A.X = 2.0;
	B.B.X = 2.0;
	const FCosmCollisionContact Miss = CosmCollideCapsules(A, B);
	TestFalse(TEXT("Separated capsules miss"), Miss.bHit);
	TestTrue(TEXT("Separation distance reported"), FMath::IsNearlyEqual(Miss.DistanceM, 2.0, 1.0e-6));

	// Perpendicular capsule crosses the axis.
	FCosmCollisionCapsule Side;
	Side.A = FVector(-2.0, 0.5, 0.0);
	Side.B = FVector(2.0, 0.5, 0.0);
	Side.RadiusM = 0.6;
	const FCosmCollisionContact Cross = CosmCollideCapsules(A, Side);
	TestTrue(TEXT("Crossing capsule hits"), Cross.bHit);
	TestTrue(TEXT("Crossing penetration"), FMath::IsNearlyEqual(Cross.PenetrationM, 1.1, 1.0e-6));

	// Degenerate point capsules behave as spheres.
	FCosmCollisionCapsule P1, P2;
	P1.A = P1.B = FVector::ZeroVector;
	P1.RadiusM = 1.0;
	P2.A = P2.B = FVector(1.5, 0.0, 0.0);
	P2.RadiusM = 1.0;
	const FCosmCollisionContact Spheres = CosmCollideCapsules(P1, P2);
	TestTrue(TEXT("Point capsules overlap"), Spheres.bHit);
	TestTrue(TEXT("Sphere penetration"), FMath::IsNearlyEqual(Spheres.PenetrationM, 0.5, 1.0e-6));
	return true;
}

#endif
