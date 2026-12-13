#if WITH_DEV_AUTOMATION_TESTS

#include "CosmVesselActor.h"
#include "CosmVesselAero.h"
#include "HAL/PlatformTime.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmDragCubeOcclusionTest, "CosmFoundry.Part.DragCubeOcclusion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmDragCubeOcclusionTest::RunTest(const FString& Parameters)
{
	FRandomStream Random(7147);
	TArray<FCosmAeroPart> Parts;
	for (int32 Index = 0; Index < 256; ++Index)
	{
		FCosmAeroPart& Part = Parts.AddDefaulted_GetRef();
		Part.RelPosM = FVector(Random.RandRange(-24, 24), Random.RandRange(-24, 24), Random.RandRange(-4, 4) * 0.05);
		Part.DimsM = FVector(Random.RandRange(1, 6), Random.RandRange(1, 6), 1.0);
		Part.AxialAreaM2 = Part.DimsM.X * Part.DimsM.Y;
		Part.SideAreaXM2 = Part.DimsM.Y;
		Part.SideAreaYM2 = Part.DimsM.X;
		Part.JointStrengthN = Index * 1000.0;
	}
	const FCosmDragCube Cube = CosmVesselAero::BuildDragCube(Parts);
	for (const FCosmAeroPart& A : Parts)
	{
		bool bTop = false, bBottom = false;
		for (const FCosmAeroPart& B : Parts)
		{
			if (FMath::Abs(A.RelPosM.X - B.RelPosM.X) < 0.5 * FMath::Max(A.DimsM.X, B.DimsM.X) &&
				FMath::Abs(A.RelPosM.Y - B.RelPosM.Y) < 0.5 * FMath::Max(A.DimsM.Y, B.DimsM.Y))
			{
				bTop |= B.RelPosM.Z > A.RelPosM.Z + 0.05;
				bBottom |= B.RelPosM.Z < A.RelPosM.Z - 0.05;
			}
		}
		if (!TestTrue(TEXT("Indexed face visibility agrees with pairwise overlap"),
			A.bTopOccluded == bTop && A.bBottomOccluded == bBottom))
		{
			return false;
		}
	}

	for (const FVector& Velocity : { FVector(2.0, -4.0, 9.0), FVector(-3.0, 5.0, -7.0), FVector(4.0, 1.0, 0.0) })
	{
		const FVector V = Velocity.GetSafeNormal();
		double AreaCd = 0.0;
		FVector Moment = FVector::ZeroVector;
		for (const FCosmAeroPart& Part : Parts)
		{
			const bool bBlocked = V.Z > 0.0 ? Part.bTopOccluded : Part.bBottomOccluded;
			const double Area = (bBlocked ? 0.0 : Part.AxialAreaM2 * Part.AxialCd * FMath::Abs(V.Z))
				+ Part.SideCd * (Part.SideAreaXM2 * FMath::Abs(V.X) + Part.SideAreaYM2 * FMath::Abs(V.Y));
			AreaCd += Area;
			Moment += Part.RelPosM * Area;
		}
		const FCosmAeroResult Result = CosmVesselAero::Solve(Cube, Velocity, FVector::UpVector,
			1.0, 340.0, 0.0, 0.0, 0.0, true);
		const double MachFactor = 1.0 + 0.95 * FMath::Exp(-FMath::Square((Result.Mach - 1.05) / 0.35));
		TestTrue(TEXT("Drag equals the sum of windward faces"),
			FMath::IsNearlyEqual(Result.DragN, Result.DynamicPressurePa * AreaCd * MachFactor, 1.0e-7));
		TestTrue(TEXT("Centre of pressure matches the per-part solve"),
			Result.CenterOfPressureLocalM.Equals(Moment / AreaCd, 1.0e-9));
		TestEqual(TEXT("Struts reinforce the weakest positive joint"), Result.MinJointStrengthN, 2600.0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmTenThousandPartPhysicsTest, "CosmFoundry.Part.TenThousandPartPhysics",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmTenThousandPartPhysicsTest::RunTest(const FString& Parameters)
{
	// 100 separate stacks with 100 parts per stack.
	TArray<FCosmAeroPart> Parts;
	Parts.SetNum(10000);
	FCosmMassDistribution Dry, Tank;
	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		FCosmAeroPart& Part = Parts[Index];
		Part.RelPosM = FVector(Index % 10 * 3.0, Index / 10 % 10 * 3.0, Index / 100);
		Part.AxialAreaM2 = Part.SideAreaXM2 = Part.SideAreaYM2 = 1.0;
		Dry.Add(2.0, Part.RelPosM, FCosmInertiaTensor::FromDiagonal(FVector(2.0 / 6.0)));
		if (Index % 2 == 0)
		{
			Tank.Add(4.0, Part.RelPosM, FCosmInertiaTensor::FromDiagonal(FVector(4.0 / 6.0)));
		}
	}
	const double Start = FPlatformTime::Seconds();
	const FCosmDragCube Cube = CosmVesselAero::BuildDragCube(Parts);
	AddInfo(FString::Printf(TEXT("10,000-part drag cube build %.3f ms"), (FPlatformTime::Seconds() - Start) * 1000.0));
	TestTrue(TEXT("Only 100 top and 100 bottom faces are exposed"),
		FMath::IsNearlyEqual(Cube.Top.AreaCd, 80.0) && FMath::IsNearlyEqual(Cube.Bottom.AreaCd, 80.0));
	TestTrue(TEXT("The lowest surface supplies reverse-flow drag"),
		FMath::IsNearlyZero(Cube.Bottom.FirstMoment.Z));
	TestTrue(TEXT("The pressure centre is at the last level for axial flight"),
		FMath::IsNearlyEqual(Cube.Top.FirstMoment.Z / Cube.Top.AreaCd, 99.0));
	TestTrue(TEXT("All radial faces contribute"), FMath::IsNearlyEqual(Cube.SideX.AreaCd, 4000.0));

	FCosmMassDistribution Wet = Dry;
	Wet.Add(Tank.MassKg * 0.25, Tank.CenterM, Tank.InertiaKgM2.Scaled(0.25));
	FVector ExpectedCenter = FVector::ZeroVector;
	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		ExpectedCenter += Parts[Index].RelPosM * (Index % 2 == 0 ? 3.0 : 2.0);
	}
	ExpectedCenter /= 25000.0;
	FVector ExpectedInertia = FVector::ZeroVector;
	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		const FVector D = Parts[Index].RelPosM - ExpectedCenter;
		const FVector PerKg = FVector(1.0 / 6.0 + D.SizeSquared()) - D * D;
		ExpectedInertia += PerKg * (Index % 2 == 0 ? 3.0 : 2.0);
	}
	TestEqual(TEXT("Wet mass includes one quarter of the fuel"), Wet.MassKg, 25000.0);
	TestTrue(TEXT("Wet centre agrees with the individual parts"), Wet.CenterM.Equals(ExpectedCenter, 1.0e-8));
	TestTrue(TEXT("Wet inertia agrees with the individual parts"), Wet.InertiaKgM2.GetDiagonal().Equals(ExpectedInertia, 1.0e-5));
	return true;
}

#endif
