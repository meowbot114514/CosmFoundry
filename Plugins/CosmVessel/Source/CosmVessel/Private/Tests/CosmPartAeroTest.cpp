#if WITH_DEV_AUTOMATION_TESTS

#include "CosmVesselAero.h"
#include "CosmVesselTypes.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAeroFrameTest, "CosmFoundry.Part.Aero.FrameAndLimits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmAeroFrameTest::RunTest(const FString&)
{
	// Reconstruct the root velocity as SyncManualStateFromChaos does, then
	// remove surface motion at the root. COM must see the same air in both modes.
	const FVector Com(0, 0, 20), Spin(0, 0.001, 0), Omega(0, 1, 0);
	const FVector ComVelocity(100, 0, 0), RootAir(10, 0, 0);
	FCosmAeroFlow Flow;
	Flow.SetRootFlow(ComVelocity - FVector::CrossProduct(Omega, Com) - RootAir, Omega - Spin, Com);
	TestTrue(TEXT("COM velocity includes the offset and air spin exactly once"),
		Flow.VelocityMps.Equals(ComVelocity - RootAir - FVector::CrossProduct(Spin, Com), 1.e-9));
	TestTrue(TEXT("Root velocity survives conversion"), Flow.VelocityAtMps(FVector::ZeroVector).Equals(FVector(70,0,0), 1.e-9));

	// Opposite motions at the same mount: one from rotation, one from
	// translation. Different COM Mach numbers must not affect local drag.
	Flow.DensityKgM3 = 1.0;
	Flow.SoundSpeedMps = 100.0;
	Flow.SetRootFlow(FVector(0,0,65), FVector(0,-1,0), FVector::ZeroVector);
	TArray<FCosmAeroPart> Parts;
	auto& P = Parts.AddDefaulted_GetRef();
	P.AxialAreaM2 = 1.0;
	P.RelPosM = FVector(50,0,0);
	const auto Rotating = CosmVesselAero::SolveParts(Parts, Flow);
	auto Straight = Flow;
	Straight.SetRootFlow(FVector(0,0,115), FVector::ZeroVector, FVector::ZeroVector);
	const auto Linear = CosmVesselAero::SolveParts(Parts, Straight);
	TestEqual(TEXT("Local Mach 1.15 uses the same drag in rotation"), Rotating.DragN, Linear.DragN, 1.e-7);
	TestEqual(TEXT("Telemetry retains COM Mach"), Rotating.Mach, 0.65, 1.e-9);
	Flow.MaxForceN = Rotating.DragN * 0.25;
	TArray<FVector> Loads;
	const auto Capped = CosmVesselAero::SolveParts(Parts, Flow, &Loads);
	TestTrue(TEXT("Raw force and moment survive the cap"), Capped.bLimited
		&& Capped.RawForceLocalN.Equals(Rotating.DragForceLocalN, 1.e-7)
		&& Capped.RawTorqueLocalNm.Equals(Rotating.TorqueLocalNm, 1.e-7));
	TestEqual(TEXT("Capped scale"), Capped.AppliedScale, 0.25, 1.e-9);
	TestTrue(TEXT("The applied ledger is proportional to the physical loads"), Loads.Num() == 1
		&& Loads[0].Equals(Capped.RawForceLocalN * Capped.AppliedScale, 1.e-7)
		&& Capped.TorqueLocalNm.Equals(Capped.RawTorqueLocalNm * Capped.AppliedScale, 1.e-7));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAeroLoadsTest, "CosmFoundry.Part.Aero.Loads",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmAeroLoadsTest::RunTest(const FString& Parameters)
{
	FCosmAeroFlow Flow;
	Flow.DensityKgM3 = 1.0;
	Flow.VelocityMps = FVector(10.0, 0.0, 100.0);
	TArray<FCosmAeroPart> Parts;
	FCosmAeroPart& P = Parts.AddDefaulted_GetRef();
	P.AxialAreaM2 = 1.0;
	P.SideAreaXM2 = P.SideAreaYM2 = 4.0;
	P.AxialCd = 0.25;
	P.ReverseCd = 1.0;
	const FCosmAeroResult Bare = CosmVesselAero::SolveParts(Parts, Flow);
	TestEqual(TEXT("Wingless vehicles report nonzero incidence"), Bare.AngleOfAttackDeg,
		FMath::RadiansToDegrees(FMath::Atan(0.1)), 1.e-6);
	Flow.VelocityMps = FVector(0, 0, 100);
	const double ForwardN = CosmVesselAero::SolveParts(Parts, Flow).DragN;
	Flow.VelocityMps = FVector(0, 0, -100);
	TestEqual(TEXT("Blunt face is distinct from streamlined nose"),
		CosmVesselAero::SolveParts(Parts, Flow).DragN, ForwardN * 4.0, 1.e-7);
	Flow.VelocityMps = FVector(100, 0, 0);
	TestTrue(TEXT("Cross-flow drag exceeds nose-on drag"), CosmVesselAero::SolveParts(Parts, Flow).DragN > ForwardN);
	Flow.VelocityMps = FVector(0, 0, Flow.SoundSpeedMps * 1.05);
	const auto Peak = CosmVesselAero::SolveParts(Parts, Flow);
	TestTrue(TEXT("Transonic Cd exceeds subsonic Cd"), Peak.DragN / Peak.DynamicPressurePa > 1.8 * ForwardN / 5000.0);

	P.WingAreaM2 = 2.0;
	P.LiftCoeff = 0.65;
	P.DimsM = FVector(0.12, 2.2, 2.6);
	P.RelPosM.Z = -4.0;
	Flow.VelocityMps = FVector(10, 0, 100);
	const auto Tail = CosmVesselAero::SolveParts(Parts, Flow);
	TestTrue(TEXT("Tail pushes the nose into the wind"), Tail.TorqueLocalNm.Y > 0 && Tail.LiftForceLocalN.X < 0);
	TestTrue(TEXT("Induced drag is positive"), Tail.InducedDragN > 0.0);
	TestTrue(TEXT("Lift is perpendicular to velocity"),
		FMath::Abs(Tail.LiftForceLocalN | Flow.VelocityMps.GetSafeNormal()) < 1.e-7);
	P.RelPosM.Z = 4.0;
	const auto Canard = CosmVesselAero::SolveParts(Parts, Flow);
	TestEqual(TEXT("Moving fin forward reverses moment"), Canard.TorqueLocalNm.Y, -Tail.TorqueLocalNm.Y, 1.e-7);
	P.Orientation = FQuat(FVector::UpVector, UE_DOUBLE_PI / 2.0);
	TestTrue(TEXT("Rotating the mount puts the flow in the fin plane"), CosmVesselAero::SolveParts(Parts, Flow).LiftN < 1.e-7);
	P.Orientation = FQuat::Identity;
	Flow.VelocityMps = FVector(0, 0, 100);
	Flow.AngularRadPerSec.Y = 0.2;
	TestTrue(TEXT("Pitch rate induces an opposing moment"), CosmVesselAero::SolveParts(Parts, Flow).TorqueLocalNm.Y < 0);
	Flow.AngularRadPerSec = FVector::ZeroVector;
	auto AtAngle = [&](double AngleDeg)
	{
		const double Rad = FMath::DegreesToRadians(AngleDeg);
		Flow.VelocityMps = FVector(FMath::Sin(Rad), 0, FMath::Cos(Rad)) * 100.0;
		return CosmVesselAero::SolveParts(Parts, Flow);
	};
	const auto Attached = AtAngle(15);
	const auto Stalled = AtAngle(50);
	TestTrue(TEXT("Stall loses lift and gains drag"), Stalled.LiftN < Attached.LiftN && Stalled.DragN > Attached.DragN);
	const auto Mirrored = AtAngle(-50);
	TestEqual(TEXT("Mirrored incidence reverses lift"), Mirrored.LiftForceLocalN.X, -Stalled.LiftForceLocalN.X, 1.e-7);
	Flow.DensityKgM3 = 0;
	TArray<FVector> Loads {FVector(1)};
	const auto Vacuum = CosmVesselAero::SolveParts(Parts, Flow, &Loads);
	TestTrue(TEXT("Vacuum clears force history"), Loads.IsEmpty() && Vacuum.LoadN == 0 && Vacuum.TorqueLocalNm.IsZero());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAeroGeometryTest, "CosmFoundry.Part.Aero.Geometry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmAeroGeometryTest::RunTest(const FString& Parameters)
{
	UVesselDefinition* Ship = NewObject<UVesselDefinition>();
	auto Add = [&](const FVector& CenterM, const FVector& DimsM, int32 Stage)
	{
		UPartDefinition* Part = NewObject<UPartDefinition>(Ship);
		Part->Physics.SizeM = DimsM;
		Part->Physics.DryMassKg = 100;
		FCosmVesselPartInstance& I = Ship->Parts.AddDefaulted_GetRef();
		I.Part = Part;
		I.Stage = Stage;
		I.RelTransform = FTransform(CenterM * 100);
		return Part;
	};
	Add(FVector(0,0,-1), FVector(2,2,2), 0);
	Add(FVector(0,0,1), FVector(2,2,2), 1);
	UPartDefinition* Nose = Add(FVector(0,0,3), FVector(1,1,2), 1);
	Nose->Physics.DragCoefficient = 0.15;
	Ship->Parts.Last().RelTransform.SetRotation(FQuat(FVector::UpVector, UE_DOUBLE_PI / 4.0));
	UPartDefinition* Chute = Add(FVector(2,0,1), FVector(2,2,2), 1);
	Chute->bParachute = true;
	Chute->ParachuteDragAreaM2 = 100;
	TArray<FCosmAeroPart> Parts;
	CosmVesselAero::BuildParts(*Ship, 0, Parts);
	TestEqual(TEXT("Authored drag modifies shape calibration"), Parts[2].AxialCd, 0.5 * Parts[1].AxialCd, 1.e-7);
	TestEqual(TEXT("A thinner nose leaves a visible shoulder"), Parts[1].Exposure(FVector::UpVector), 0.75, 1.e-7);
	TestEqual(TEXT("Stack hides aft tank"), Parts[0].Exposure(FVector::UpVector), 0.0);
	TestEqual(TEXT("Sidecar blocks its neighbour"), Parts[1].Exposure(FVector::ForwardVector), 0.0);
	TestEqual(TEXT("Opposite side remains visible"), Parts[1].Exposure(-FVector::ForwardVector), 1.0);
	CosmVesselAero::BuildParts(*Ship, 1, Parts);
	TestEqual(TEXT("Stage changes preserve definition indices"), Parts[0].DefinitionIndex, 1);
	TestEqual(TEXT("Stage separation uncovers the base"), Parts[0].Exposure(-FVector::UpVector), 1.0);
	FCosmAeroFlow Flow;
	Flow.DensityKgM3 = 1;
	Flow.VelocityMps = FVector(0,0,-30);
	TArray<FVector> Loads;
	const auto Stowed = CosmVesselAero::SolveParts(Parts, Flow, &Loads);
	Flow.ChuteDragN = 12000;
	const auto Open = CosmVesselAero::SolveParts(Parts, Flow, &Loads);
	TestEqual(TEXT("Canopy acts at the chute mount"), Open.TorqueLocalNm.Y - Stowed.TorqueLocalNm.Y, -24000.0, 1.e-7);
	Flow.MaxForceN = 300;
	const auto Capped = CosmVesselAero::SolveParts(Parts, Flow, &Loads);
	FVector Sum = FVector::ZeroVector, Torque = FVector::ZeroVector;
	for (int32 I = 0; I < Loads.Num(); ++I)
	{
		Sum += Loads[I];
		Torque += FVector::CrossProduct(Parts[I].RelPosM - Flow.CenterM, Loads[I]);
	}
	TestEqual(TEXT("Applied force respects the acceleration limit"), Sum.Size(), 300.0, 1.e-6);
	TestTrue(TEXT("Ledger matches capped force"), Sum.Equals(Capped.DragForceLocalN + Capped.LiftForceLocalN, 1.e-6));
	TestTrue(TEXT("Ledger matches capped moment"), Torque.Equals(Capped.TorqueLocalNm, 1.e-6));

	Ship->Parts.Reset();
	Add(FVector::ZeroVector, FVector(1,1,12), 0)->Tank.CapacityKg = 9900;
	for (int32 I = 0; I < 4; ++I)
	{
		const FQuat Turn(FVector::UpVector, I * UE_DOUBLE_PI / 2.0);
		UPartDefinition* Fin = Add(Turn.RotateVector(FVector(0, 1.5, -5)), FVector(0.1, 2, 2), 0);
		Fin->Physics.AeroShape = ECosmPartShape::Wing;
		Fin->Physics.WingAreaM2 = 3;
		Fin->Physics.LiftCoefficient = 0.5;
		Ship->Parts.Last().RelTransform.SetRotation(Turn);
	}
	const auto Stable = CosmVesselAero::Preview(*Ship);
	TestTrue(TEXT("Symmetric four-fin stack has a positive margin"), Stable.bRocket && Stable.bHasPressure && Stable.Margin > 0.0);
	TestEqual(TEXT("VAB centre includes fuel"), Stable.CenterM.Z, -2000.0 / 10400.0, 1.e-7);
	for (int32 I = 1; I < 5; ++I) { Ship->Parts[I].RelTransform.AddToTranslation(FVector(0,0,1000)); }
	const auto Unstable = CosmVesselAero::Preview(*Ship);
	TestTrue(TEXT("Forward fins reverse the predicted margin"), Unstable.bHasPressure && Unstable.Margin < 0.0);

	Ship->Parts.Reset();
	Add(FVector(0,0,0), FVector(1.7), 0);
	Add(FVector(0,0,-1.1), FVector(2.5,2.5,0.5), 0)->bHeatShield = true;
	CosmVesselAero::BuildParts(*Ship, 0, Parts);
	Flow = FCosmAeroFlow();
	Flow.VelocityMps = FVector(80,0,-4000);
	Flow.DensityKgM3 = 0.002;
	Flow.CenterM.Z = -0.5;
	TArray<FVector> Points;
	const auto Capsule = CosmVesselAero::SolveParts(Parts, Flow, &Loads, &Points);
	TestTrue(TEXT("Windward shift of shield pressure restores a compact return pod"),
		Points[1].X > 0.0 && Points[1].X < 1.25 && Capsule.TorqueLocalNm.Y < 0.0);
	const FVector Ledger = FVector::CrossProduct(Points[0] - Flow.CenterM, Loads[0])
		+ FVector::CrossProduct(Points[1] - Flow.CenterM, Loads[1]);
	TestTrue(TEXT("Shifted shield lever reaches the ledger"), Ledger.Equals(Capsule.TorqueLocalNm, 1.e-6));
	Flow.CenterM.Z = 5.0;
	TestTrue(TEXT("Long stacks with COM beyond the centre of curvature remain unstable"),
		CosmVesselAero::SolveParts(Parts, Flow).TorqueLocalNm.Y > 0.0);
	Flow.VelocityMps.X = 0;
	Flow.CenterM.Z = -0.5;
	Flow.AngularRadPerSec.Y = 0.15;
	TestTrue(TEXT("Shield pressure gradient damps a pure rotation in axial entry"),
		CosmVesselAero::SolveParts(Parts, Flow).TorqueLocalNm.Y < 0.0);
	return true;
}

#endif
