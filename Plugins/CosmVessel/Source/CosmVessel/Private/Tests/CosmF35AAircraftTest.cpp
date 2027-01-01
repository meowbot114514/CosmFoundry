// Single-piece F-35A catalog part and its lumped aircraft aero model:
// iairforce/specification airframe and propulsion numbers, wing-body-tail
// loads, transonic drag rise, supersonic lift decay, static margins, damping,
// 12 g limiter and the air-breathing thrust lapse / performance envelope.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmVesselActor.h"
#include "CosmVesselAero.h"
#include "CosmVesselPartCatalog.h"
#include "CosmVesselTypes.h"

namespace
{
	constexpr double F35G0 = 9.80665;
	constexpr double F35WetMassKg = 9980.0 + 8390.0;
	constexpr double F35SeaLevelDensity = 1.41229;
	constexpr double F35ScaleHeightM = 8434.43;

	struct FF35Rig
	{
		FCosmBodyInfo Body;
		UVesselDefinition* Ship = nullptr;
		TArray<FCosmAeroPart> Parts;
		FVector CgM = FVector::ZeroVector;
		double AreaM2 = 0.0;
		double MacM = 0.0;

		bool Build(FAutomationTestBase& Test)
		{
			// Foundry-1 reference atmosphere (Config/CosmSystem.json).
			Body.AtmosphereTopM = 100000.0;
			Body.AtmosphereDensityKgM3 = 1.41229;
			Body.AtmosphereScaleHeightM = 8434.43;
			Body.SeaLevelM = 1200.0;
			Body.SeaTemperatureK = 288.15;
			Body.SurfaceRadiusM = 2000000.0;
			UPartDefinition* Part = CosmPartCatalog::CreatePart(GetTransientPackage(), TEXT("f35a"));
			if (!Test.TestNotNull(TEXT("f35a catalog part"), Part)) { return false; }
			Ship = NewObject<UVesselDefinition>();
			FCosmVesselPartInstance& Instance = Ship->Parts.AddDefaulted_GetRef();
			Instance.Part = Part;
			Instance.Stage = 0;
			Instance.RelTransform = FTransform::Identity;
			CosmVesselAero::BuildParts(*Ship, 0, Parts);
			CgM = Part->Physics.CenterOfMassM;
			AreaM2 = Part->Physics.WingAreaM2;
			MacM = Part->Physics.Aircraft.MACM;
			return Test.TestEqual(TEXT("one aircraft aero part"), Parts.Num(), 1) && Parts[0].bAircraft;
		}

		FCosmAeroResult Solve(double Rho, double Sound, double Mach, double AoADeg,
			double BetaDeg = 0.0, const FVector& Omega = FVector::ZeroVector, double MaxForceN = TNumericLimits<double>::Max()) const
		{
			const double A = FMath::DegreesToRadians(AoADeg);
			const double B = FMath::DegreesToRadians(BetaDeg);
			const FVector Dir(-FMath::Sin(A) * FMath::Cos(B), FMath::Sin(B), FMath::Cos(A) * FMath::Cos(B));
			FCosmAeroFlow Flow;
			Flow.CenterM = CgM;
			Flow.DensityKgM3 = Rho;
			Flow.SoundSpeedMps = Sound;
			Flow.VelocityMps = Dir * (Mach * Sound);
			Flow.AngularRadPerSec = Omega;
			Flow.MaxForceN = MaxForceN;
			return CosmVesselAero::SolveParts(Parts, Flow);
		}

		/** Lift projected on the real lift axis (Normal*cos + Up*sin), as AeroLab reports Cl. */
		static double LiftProjectedN(const FCosmAeroResult& R, double AoADeg)
		{
			const double A = FMath::DegreesToRadians(AoADeg);
			return R.LiftForceLocalN.X * FMath::Cos(A) + R.LiftForceLocalN.Z * FMath::Sin(A);
		}

		/** Solve level-flight AoA where projected lift equals weight at (AltM, Mach). */
		double TrimAoADeg(double AltM, double Mach, double& OutDragN, double& OutCl, double& OutCd) const
		{
			// Pad ground sits at surface radius + 1,201 m (SeaLevelM 1,200 + 1 m).
			const FCosmAirSample Air = Body.SampleAir(1201.0 + AltM);
			const double Q = 0.5 * Air.DensityKgM3 * FMath::Square(Mach * Air.SoundSpeedMps);
			const double WeightN = F35WetMassKg * 9.81;
			double Lo = -2.0, Hi = 20.0;
			for (int32 I = 0; I < 40; ++I)
			{
				const double Mid = 0.5 * (Lo + Hi);
				const FCosmAeroResult R = Solve(Air.DensityKgM3, Air.SoundSpeedMps, Mach, Mid);
				(LiftProjectedN(R, Mid) < WeightN) ? (Lo = Mid) : (Hi = Mid);
			}
			const double AoA = 0.5 * (Lo + Hi);
			const FCosmAeroResult R = Solve(Air.DensityKgM3, Air.SoundSpeedMps, Mach, AoA);
			OutDragN = R.DragN;
			OutCl = LiftProjectedN(R, AoA) / (Q * AreaM2);
			OutCd = R.DragN / (Q * AreaM2);
			return AoA;
		}
};

double LevelDragN(const FF35Rig& Rig, double Mach, double AltM)
{
	double Drag = 0.0, Cl = 0.0, Cd = 0.0;
	Rig.TrimAoADeg(AltM, Mach, Drag, Cl, Cd);
	return Drag;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmF35ACatalogTest, "CosmFoundry.Part.F35A.Catalog",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmF35ACatalogTest::RunTest(const FString&)
{
	UPartDefinition* Part = CosmPartCatalog::CreatePart(GetTransientPackage(), TEXT("f35a"));
	if (!TestNotNull(TEXT("f35a exists"), Part)) { return false; }
	const FCosmPartPhysicsSpec& Phys = Part->Physics;
	TestEqual(TEXT("Category Command (command + propulsion + fuel)"), static_cast<int32>(Part->Category), static_cast<int32>(EPartCategory::Command));
	TestTrue(TEXT("Is command, aircraft shape, single lifting aircraft"), Part->bIsCommand && Phys.AeroShape == ECosmPartShape::Aircraft && Phys.IsAircraft());
	TestTrue(TEXT("iairforce empty mass 9,980 kg and internal fuel 8,390 kg"), FMath::IsNearlyEqual(Phys.DryMassKg, 9980.0) && FMath::IsNearlyEqual(Part->Tank.CapacityKg, 8390.0));
	TestTrue(TEXT("F135-PW-100 class thrust 191.3 kN afterburner, Isp 1200 s"), FMath::IsNearlyEqual(Part->Engine.MaxThrustN, 191300.0) && FMath::IsNearlyEqual(Part->Engine.IspSec, 1200.0));
	TestTrue(TEXT("air-breathing turbofan with a 20 deg / 60 deg/s thrust-vectoring nozzle"),
		Part->Engine.bAirBreathing && FMath::IsNearlyEqual(Part->Engine.GimbalRangeDeg, 20.0)
		&& FMath::IsNearlyEqual(Part->Engine.GimbalRateDegPerSec, 60.0));
	TestTrue(TEXT("integrated nozzle pivot sits at the modeled tail nozzle (z=-6.95 m) with a >6 m vectoring arm"),
		Phys.Aircraft.NozzlePivotM.Equals(FVector(0.0, 0.0, -6.95), 1.0e-6)
		&& FMath::Abs(Phys.Aircraft.NozzlePivotM.Z - Phys.CenterOfMassM.Z) > 6.0);
	TestTrue(TEXT("wing area 42.7 m2, span 10.7 m, MAC 4.17 m"), FMath::IsNearlyEqual(Phys.WingAreaM2, 42.7) && FMath::IsNearlyEqual(Phys.SizeM.Y, 10.722) && FMath::IsNearlyEqual(Phys.Aircraft.MACM, 4.17));
	TestTrue(TEXT("mesh envelope 3.323 x 10.722 x 15.670 m"), Phys.SizeM.Equals(FVector(3.323, 10.722, 15.670), 1.0e-6) && Part->Visual.MeshScaleM.Equals(Phys.SizeM));
	TestTrue(TEXT("CG 0.735 m aft of bbox centre (35% MAC) and wet inertia authored"),
		FMath::IsNearlyEqual(Phys.CenterOfMassM.X, 0.0) && FMath::IsNearlyEqual(Phys.CenterOfMassM.Y, 0.0)
		&& FMath::IsNearlyEqual(Phys.CenterOfMassM.Z, -0.735) && Phys.InertiaDiagKgM2.X > Phys.InertiaDiagKgM2.Y
		&& Phys.InertiaDiagKgM2.Y > Phys.InertiaDiagKgM2.Z);
	const double StaticTW = Part->Engine.MaxThrustN / (F35WetMassKg * F35G0);
	TestTrue(TEXT("static afterburner T/W clears the 1.02x vertical pad clamp (~1.06)"),
		FMath::IsNearlyEqual(StaticTW, 1.0618, 2.0e-3) && StaticTW > 1.02);
	const double StaticFlow = Part->Engine.MaxThrustN / (Part->Engine.IspSec * F35G0);
	TestTrue(TEXT("full-afterburner fuel flow gives a realistic ~8.6 minute endurance on internal fuel"),
		FMath::IsNearlyEqual(StaticFlow, 16.26, 0.05) && 450.0 < Part->Tank.CapacityKg / StaticFlow && Part->Tank.CapacityKg / StaticFlow < 600.0);
	const TArray<FVector>& Gear = Phys.Aircraft.LandingGearPointsM;
	TestEqual(TEXT("tricycle landing gear: nose wheel plus two main wheels"), Gear.Num(), 3);
	if (Gear.Num() == 3)
	{
		int32 NoseIndex = 0;
		for (int32 Index = 1; Index < Gear.Num(); ++Index)
		{
			if (Gear[Index].Z > Gear[NoseIndex].Z) { NoseIndex = Index; }
		}
		FVector MainSum = FVector::ZeroVector;
		double TrackHalfM = 0.0;
		bool bMainSymmetric = true;
		int32 MainCount = 0;
		for (int32 Index = 0; Index < Gear.Num(); ++Index)
		{
			if (Index == NoseIndex) { continue; }
			MainSum += Gear[Index];
			TrackHalfM = FMath::Max(TrackHalfM, FMath::Abs(Gear[Index].Y));
			++MainCount;
		}
		const FVector Main = MainCount > 0 ? MainSum / static_cast<double>(MainCount) : FVector::ZeroVector;
		for (int32 Index = 0; Index < Gear.Num(); ++Index)
		{
			if (Index == NoseIndex) { continue; }
			if (Gear[Index].Z >= Gear[NoseIndex].Z || !FMath::IsNearlyEqual(FMath::Abs(Gear[Index].Y), TrackHalfM, 1.0e-6))
			{
				bMainSymmetric = false;
			}
		}
		const double StanceDeg = FMath::RadiansToDegrees(
			FMath::Atan2(Main.X - Gear[NoseIndex].X, Gear[NoseIndex].Z - Main.Z));
		AddInfo(FString::Printf(TEXT("F-35A gear: nose (%.2f, %.2f, %.2f), main (%.2f, +/-%.2f, %.2f), stance %.2f deg"),
			Gear[NoseIndex].X, Gear[NoseIndex].Y, Gear[NoseIndex].Z, Main.X, TrackHalfM, Main.Z, StanceDeg));
		TestTrue(TEXT("nose wheel sits on the centreline forward of the main gear"),
			FMath::IsNearlyEqual(Gear[NoseIndex].Y, 0.0) && Gear[NoseIndex].Z > 3.0);
		TestTrue(TEXT("main wheels are symmetric aft of the wing and above the lowered nose wheel"),
			bMainSymmetric && TrackHalfM > 0.5 && Main.X > Gear[NoseIndex].X);
		TestTrue(TEXT("gear stance is a small nose-up angle (2-4 deg)"), StanceDeg > 2.0 && StanceDeg < 4.0);
	}
	TestTrue(TEXT("rolling friction is low and wheel brakes are stronger"),
		Phys.Aircraft.LandingGearRollingFriction > 0.0 && Phys.Aircraft.LandingGearRollingFriction < 0.1
		&& Phys.Aircraft.LandingGearBrakeFriction > Phys.Aircraft.LandingGearRollingFriction * 2.0);

	// Symmetric 15-hull airframe (Art/CF25R/f35a/f35a_collision_hulls.json):
	// replaces the coarse 3.32 x 10.72 x 15.67 m box proxy for contact/Chaos.
	int32 TotalHullVertices = 0;
	for (const FCosmCollisionHull& Hull : Phys.HullShapes)
	{
		TotalHullVertices += Hull.VerticesM.Num();
	}
	TestTrue(TEXT("F-35A carries the 15 symmetric convex hulls (772 vertices, ~89.9 m3)"),
		Phys.HasHullShapes() && Phys.HullShapes.Num() == 15 && TotalHullVertices == 772
		&& FMath::IsNearlyEqual(Phys.VolumeM3(), 89.93, 0.05));
	TestTrue(TEXT("hull support matches the modeled F-35A envelope (+Z nose 7.835, -X 1.6612, +Y 5.361 m)"),
		FMath::IsNearlyEqual(Phys.HullSupportM(FVector(0.0, 0.0, 1.0)), 7.835, 0.002)
		&& FMath::IsNearlyEqual(Phys.HullSupportM(FVector(-1.0, 0.0, 0.0)), 1.6612, 0.002)
		&& FMath::IsNearlyEqual(Phys.HullSupportM(FVector(0.0, 1.0, 0.0)), 5.361, 0.002));
	bool bMirrorClosed = true;
	TArray<FVector> AllPoints;
	Phys.HullPointsLocalM(AllPoints);
	for (const FVector& P : AllPoints)
	{
		const FVector Mirror(P.X, -P.Y, P.Z);
		bool bFound = false;
		for (const FVector& Q : AllPoints)
		{
			if (Q.Equals(Mirror, 1.0e-4)) { bFound = true; break; }
		}
		if (!bFound) { bMirrorClosed = false; break; }
	}
	TestTrue(TEXT("F-35A hull union is strictly mirror-symmetric across Y"), bMirrorClosed);
	return true;
}

// Modeled airframe components: totals stay on the calibrated reference numbers
// while the solver distributes loads over wings, tails, fins and fuselage.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmF35AComponentsTest, "CosmFoundry.Part.F35A.Components",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmF35AComponentsTest::RunTest(const FString&)
{
	UPartDefinition* Part = CosmPartCatalog::CreatePart(GetTransientPackage(), TEXT("f35a"));
	if (!TestNotNull(TEXT("f35a part"), Part)) { return false; }
	const FCosmPartAircraftSpec& A = Part->Physics.Aircraft;
	const double CgZ = Part->Physics.CenterOfMassM.Z;
	double WingArea = 0.0, WingMoment = 0.0, StabArea = 0.0, FinArea = 0.0, SideArea = 0.0, DragArea = 0.0, WaveArea = 0.0;
	int32 Wings = 0, Stabs = 0, Fins = 0, Fuselage = 0;
	for (const FCosmAirframeComponent& C : A.Components)
	{
		switch (C.Kind)
		{
		case ECosmAirframeComponent::Wing:
			++Wings; WingArea += C.AreaM2; WingMoment += C.AreaM2 * C.CenterM.Z; break;
		case ECosmAirframeComponent::Stabilator:
			++Stabs; StabArea += C.AreaM2;
			TestTrue(TEXT("stabilator sits at the calibrated tail arm"), FMath::IsNearlyEqual(CgZ - C.CenterM.Z, A.TailArmM, 1.0e-6));
			break;
		case ECosmAirframeComponent::VerticalTail:
			++Fins; FinArea += C.AreaM2; break;
		default:
			if (C.Kind == ECosmAirframeComponent::Fuselage) { ++Fuselage; }
			break;
		}
		SideArea += C.SideAreaM2;
		DragArea += C.DragAreaM2;
		WaveArea += C.WaveDragAreaM2;
		TestTrue(FString::Printf(TEXT("component %s keeps a positive box"), *C.Name.ToString()),
			C.SizeM.X > 0.0 && C.SizeM.Y > 0.0 && C.SizeM.Z > 0.0);
		bool bInside = true;
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			const FVector Local(
				((Corner & 1) ? 0.5 : -0.5) * C.SizeM.X,
				((Corner & 2) ? 0.5 : -0.5) * C.SizeM.Y,
				((Corner & 4) ? 0.5 : -0.5) * C.SizeM.Z);
			const FVector P = C.CenterM + C.Orientation.RotateVector(Local);
			bInside &= FMath::Abs(P.X) <= 1.67 && FMath::Abs(P.Y) <= 5.38 && FMath::Abs(P.Z) <= 7.86;
		}
		TestTrue(FString::Printf(TEXT("component %s stays inside the 3.323 x 10.722 x 15.670 m envelope"), *C.Name.ToString()), bInside);
	}
	const double WingACOffset = WingArea > 0.0 ? WingMoment / WingArea - CgZ : 0.0;
	TestTrue(FString::Printf(TEXT("4 wing panels sum to %.3f m2 with AC %.3f m ahead of CG (calibrated 0.417)"), WingArea, WingACOffset),
		Wings == 4 && FMath::IsNearlyEqual(WingArea, Part->Physics.WingAreaM2, 1.0e-6) && FMath::IsNearlyEqual(WingACOffset, A.WingACOffsetM, 2.0e-3));
	TestTrue(TEXT("2 stabilators sum to the 10.5 m2 tail area"), Stabs == 2 && FMath::IsNearlyEqual(StabArea, A.TailAreaM2, 1.0e-6));
	TestTrue(TEXT("2 canted fins sum to the 6.0 m2 vertical-tail area"), Fins == 2 && FMath::IsNearlyEqual(FinArea, A.VertTailAreaM2, 1.0e-6));
	TestTrue(TEXT("fuselage sections sum to the 23.0 m2 side area"), Fuselage >= 3 && FMath::IsNearlyEqual(SideArea, A.SideAreaM2, 1.0e-6));
	TestTrue(TEXT("component drag areas sum to Cd0*S 0.9394 and wave area 1.281"),
		FMath::IsNearlyEqual(DragArea, A.ZeroLiftDragAreaM2, 1.0e-6) && FMath::IsNearlyEqual(WaveArea, A.WaveDragAreaM2, 1.0e-6));

	FF35Rig Rig;
	if (!Rig.Build(*this)) { return false; }
	const double Rho = 1.225, Sound = 340.0;
	const FCosmAeroResult R = Rig.Solve(Rho, Sound, 0.4, 4.0);
	if (!TestEqual(TEXT("solver reports every modeled airframe component"), R.AircraftLoads.Num(), A.Components.Num())) { return false; }
	FVector SumF = FVector::ZeroVector;
	double WingLiftLeft = 0.0, WingLiftRight = 0.0, FuselageSide = 0.0;
	for (const FCosmAeroComponentLoad& L : R.AircraftLoads)
	{
		SumF += L.ForceLocalN;
		if (L.Name == TEXT("WingInnerL") || L.Name == TEXT("WingOuterL")) { WingLiftLeft += L.ForceLocalN.X; }
		if (L.Name == TEXT("WingInnerR") || L.Name == TEXT("WingOuterR")) { WingLiftRight += L.ForceLocalN.X; }
		if (L.Kind == ECosmAirframeComponent::Fuselage) { FuselageSide += L.ForceLocalN.Y; }
	}
	TestTrue(TEXT("component forces sum to the raw vessel force"), (SumF - R.RawForceLocalN).Size() < 1.0e-6 * FMath::Max(1.0, R.RawForceLocalN.Size()));
	TestTrue(TEXT("symmetric flow gives equal left/right wing lift"), FMath::IsNearlyEqual(WingLiftLeft, WingLiftRight, 1.0e-6) && WingLiftLeft > 0.0);
	TestTrue(TEXT("fuselage carries no side force in symmetric flow"), FMath::IsNearlyEqual(FuselageSide, 0.0, 1.0e-6));

	// Sideslip and pitch rate act locally on the modeled surfaces.
	const FCosmAeroResult RBeta = Rig.Solve(Rho, Sound, 0.4, 0.0, 5.0);
	double FinSide = 0.0, FinRoll = 0.0;
	for (const FCosmAeroComponentLoad& L : RBeta.AircraftLoads)
	{
		if (L.Kind == ECosmAirframeComponent::VerticalTail)
		{
			FinSide += L.ForceLocalN.Y;
			const FVector Rr = L.PointLocalM - Rig.CgM;
			FinRoll += FVector::CrossProduct(Rr, L.ForceLocalN).Z; // roll about +Z (body axis naming: X pitch, Y yaw, Z roll in part axes)
		}
	}
	TestTrue(TEXT("sideslip loads both canted fins in the opposing direction"), FinSide < 0.0 && FinRoll < 0.0);
	const FCosmAeroResult RPitch = Rig.Solve(Rho, Sound, 0.6, 4.0, 0.0, FVector(0.0, 1.0, 0.0));
	double StabLift = 0.0;
	for (const FCosmAeroComponentLoad& L : RPitch.AircraftLoads)
	{
		if (L.Kind == ECosmAirframeComponent::Stabilator) { StabLift += L.LocalCl; }
	}
	TestTrue(TEXT("pitch rate changes the local stabilator angle of attack"), FMath::Abs(StabLift) > 1.0e-6);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmF35AAeroTest, "CosmFoundry.Part.F35A.Aero",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmF35AAeroTest::RunTest(const FString&)
{
	FF35Rig Rig;
	if (!Rig.Build(*this)) { return false; }
	const double Rho = 1.225, Sound = 340.0;
	auto Cl = [&](const FCosmAeroResult& R, double Mach) { return R.LiftForceLocalN.X / (R.DynamicPressurePa * Rig.AreaM2); };
	auto Cd = [&](const FCosmAeroResult& R) { return R.DragN / (R.DynamicPressurePa * Rig.AreaM2); };

	// 1. Zero-lift drag at low Mach and the transonic hump.
	const FCosmAeroResult R03 = Rig.Solve(Rho, Sound, 0.3, 0.0);
	const FCosmAeroResult R105 = Rig.Solve(Rho, Sound, 1.05, 0.0);
	const FCosmAeroResult R16 = Rig.Solve(Rho, Sound, 1.6, 0.0);
	// Wing-body Cd0 0.022 plus the stabilator profile drag 0.010*10.5/42.7 = 0.00246.
	TestTrue(FString::Printf(TEXT("subsonic zero-lift Cd %.5f ~0.0245 (body 0.022 + tail)"), Cd(R03)),
		FMath::IsNearlyEqual(Cd(R03), 0.02446, 6.0e-4));
	TestTrue(FString::Printf(TEXT("transonic Cd peak %.5f ~0.0545 near M1.05"), Cd(R105)),
		FMath::IsNearlyEqual(Cd(R105), 0.05446, 1.5e-3));
	TestTrue(FString::Printf(TEXT("supersonic Cd decays to %.5f ~0.036 at M1.6"), Cd(R16)),
		Cd(R16) > 0.033 && Cd(R16) < 0.040 && Cd(R16) < Cd(R105));
	TestTrue(TEXT("transonic drag rise exceeds 2x subsonic"), Cd(R105) > 2.0 * Cd(R03));

	// 2. Lift slope, stall break and post-stall drag.
	const FCosmAeroResult R2 = Rig.Solve(Rho, Sound, 0.3, 2.0);
	TestTrue(TEXT("positive 2 deg AoA gives +X lift"), R2.LiftForceLocalN.X > 0.0);
	// Wing-body slope 3.6/rad plus the stabilator trims the aircraft up to ~4.3/rad.
	TestTrue(TEXT("low-speed normal-force slope near 4.3 per rad (wing + tail)"), FMath::IsNearlyEqual(Cl(R2, 0.3) / FMath::DegreesToRadians(2.0), 4.28, 0.25));
	double ClPeak = 0.0, ClAtPeakAlpha = 0.0;
	for (double A = 0.0; A <= 30.0; A += 1.0)
	{
		const FCosmAeroResult R = Rig.Solve(Rho, Sound, 0.3, A);
		if (Cl(R, 0.3) > ClPeak) { ClPeak = Cl(R, 0.3); ClAtPeakAlpha = A; }
	}
	const FCosmAeroResult R30 = Rig.Solve(Rho, Sound, 0.3, 30.0);
	TestTrue(FString::Printf(TEXT("stall break near 20 deg with normal CL peak ~1.33 (%.2f at %.0f deg)"), ClPeak, ClAtPeakAlpha),
		ClPeak > 1.27 && ClPeak < 1.40 && ClAtPeakAlpha >= 18.0 && ClAtPeakAlpha <= 21.0);
	TestTrue(TEXT("30 deg is post-stall (lower lift, high drag)"), Cl(R30, 0.3) < ClPeak * 0.92 && Cd(R30) > 0.20);

	// 3. Supersonic lift-slope decay. Both wings and tails use the same Mach
	//    factor now, so the total slope ratio equals AircraftLiftMachFactor(1.6)=0.72.
	const double Slope03 = Cl(R2, 0.3) / FMath::DegreesToRadians(2.0);
	const double Slope16 = Cl(Rig.Solve(Rho, Sound, 1.6, 2.0), 1.6) / FMath::DegreesToRadians(2.0);
	TestTrue(FString::Printf(TEXT("supersonic lift slope at M1.6 is ~72%% of subsonic (%.3f)"), Slope16 / Slope03),
		FMath::IsNearlyEqual(Slope16 / Slope03, 0.72, 0.03));

	// 4. Static margins (pitch in MAC, yaw) from the same small-perturbation probe as AeroLab.
	FCosmAeroFlow ProbeFlow;
	ProbeFlow.CenterM = Rig.CgM;
	ProbeFlow.DensityKgM3 = Rho;
	ProbeFlow.SoundSpeedMps = Sound;
	const auto PitchMargin = CosmVesselAero::StaticMargin(Rig.Parts, ProbeFlow, FVector::ForwardVector, 0.6, Rig.MacM);
	const auto YawMargin = CosmVesselAero::StaticMargin(Rig.Parts, ProbeFlow, FVector::RightVector, 0.6, Rig.MacM);
	TestTrue(TEXT("aircraft is statically stable in pitch"), PitchMargin.IsSet() && PitchMargin.GetValue() > 0.05 && PitchMargin.GetValue() < 0.14);
	TestTrue(TEXT("aircraft is statically stable in yaw"), YawMargin.IsSet() && YawMargin.GetValue() > 0.01);
	AddInfo(FString::Printf(TEXT("F-35A static margins: pitch %.4f MAC, yaw %.4f MAC"), PitchMargin.GetValue(), YawMargin.GetValue()));

	// 5. Damping: pitch rate and roll rate produce restoring moments.
	const FCosmAeroResult RNoRate = Rig.Solve(Rho, Sound, 0.6, 6.0);
	const FCosmAeroResult RPitchUp = Rig.Solve(Rho, Sound, 0.6, 6.0, 0.0, FVector(0.0, 1.0, 0.0));
	const FCosmAeroResult RRoll = Rig.Solve(Rho, Sound, 0.6, 6.0, 0.0, FVector(0.0, 0.0, 1.0));
	TestTrue(TEXT("nose-up pitch rate adds nose-down damping"), RPitchUp.TorqueLocalNm.Y < RNoRate.TorqueLocalNm.Y - 1000.0);
	TestTrue(TEXT("positive roll rate adds negative roll damping"), RRoll.TorqueLocalNm.Z < RNoRate.TorqueLocalNm.Z - 1000.0);

	// 6. Sideslip: side force opposes the flow and restores the nose.
	const FCosmAeroResult RBeta = Rig.Solve(Rho, Sound, 0.4, 0.0, 5.0);
	TestTrue(TEXT("sideslip produces opposing side force and restoring yaw"), RBeta.RawForceLocalN.Y < 0.0 && RBeta.TorqueLocalNm.X < 0.0);

	// 7. 12 g limiter scales raw aircraft loads.
	const double Cap = F35WetMassKg * 12.0 * F35G0;
	const FCosmAeroResult RLimited = Rig.Solve(Rho, Sound, 0.8, 18.0, 0.0, FVector::ZeroVector, Cap);
	TestTrue(TEXT("12 g cap scales the aircraft raw force"), RLimited.bLimited && FMath::IsNearlyEqual(RLimited.RawForceLocalN.Size(), Cap / RLimited.AppliedScale, 0.01 * Cap) && RLimited.AppliedScale < 1.0);

	// 8. Level-flight trim and L/D at 11 km M0.8: bracket the AoA whose projected
	//    lift equals the 18,370 kg weight, then check the trimmed polar.
	double TrimDrag = 0.0, TrimCl = 0.0, TrimCd = 0.0;
	const double TrimAoA = Rig.TrimAoADeg(11000.0, 0.8, TrimDrag, TrimCl, TrimCd);
	TestTrue(FString::Printf(TEXT("11 km M0.8 level trim: AoA %.2f deg, CL %.3f, Cd %.4f, L/D %.2f"),
		TrimAoA, TrimCl, TrimCd, TrimCl / TrimCd),
		TrimAoA > 4.0 && TrimAoA < 7.0 && TrimCl > 0.36 && TrimCl < 0.44 && TrimCl / TrimCd > 7.0 && TrimCl / TrimCd < 10.0);
	AddInfo(FString::Printf(TEXT("F-35A wet 11 km M0.8: trim AoA %.2f deg, CL %.3f, Cd %.4f, L/D %.2f, drag %.1f kN"),
		TrimAoA, TrimCl, TrimCd, TrimCl / TrimCd, TrimDrag / 1000.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmF35ASupersonicTest, "CosmFoundry.Part.F35A.Supersonic",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmF35ASupersonicTest::RunTest(const FString&)
{
	FF35Rig Rig;
	if (!Rig.Build(*this)) { return false; }
	// F-35A public envelope anchors (Lockheed Martin F-35A spec sheet / DOT&E FY2012):
	// Mach 1.6 maximum speed, 50,000 ft ceiling, 42.7 m2 wing, 10.722 m span. The checks
	// below are relative to the calibrated wet aircraft at 11 km (the supersonic test band).
	const double Rho = 1.225, Sound = 340.0;
	const double QRef = 0.5 * Rho * FMath::Square(1.6 * Sound);
	auto Slat = [&](double Mach, double AlphaDeg)
	{
		const FCosmAeroResult R = Rig.Solve(Rho, Sound, Mach, AlphaDeg);
		double Sum = 0.0;
		int32 Count = 0;
		for (const FCosmAeroComponentLoad& L : R.AircraftLoads)
		{
			if (L.Kind == ECosmAirframeComponent::Stabilator)
			{
				Sum += FMath::Abs(L.LocalCl);
				++Count;
			}
		}
		return Count > 0 ? Sum / Count : 0.0;
	};
	// 1. Horizontal-tail lift now decays with Mach like the wing (old model left the
	// stabilator slope frozen at its M0.3 value). Compare local stabilator CL at 2 deg.
	const double Stab03 = Slat(0.3, 2.0);
	const double Stab16 = Slat(1.6, 2.0);
	TestTrue(FString::Printf(TEXT("stabilator local CL decays with Mach: M1.6/M0.3 = %.3f (~0.72)"), Stab16 / Stab03),
		Stab03 > 1.0e-4 && Stab16 / Stab03 > 0.64 && Stab16 / Stab03 < 0.79);

	// 2. Supersonic lift-slope decay of the whole aircraft at 11 km.
	auto SlopeAt = [&](double Mach, double AltM)
	{
		const FCosmAirSample Air = Rig.Body.SampleAir(1201.0 + AltM);
		const double A = FMath::DegreesToRadians(0.5);
		const FCosmAeroResult R = Rig.Solve(Air.DensityKgM3, Air.SoundSpeedMps, Mach, 0.5);
		const double Q = 0.5 * Air.DensityKgM3 * FMath::Square(Mach * Air.SoundSpeedMps);
		return (R.LiftForceLocalN.X * FMath::Cos(A) + R.LiftForceLocalN.Z * FMath::Sin(A))
			/ (Q * Rig.AreaM2 * FMath::Sin(A));
	};
	const double Slope08 = SlopeAt(0.8, 11000.0);
	const double Slope16 = SlopeAt(1.6, 11000.0);
	const double Slope24 = SlopeAt(2.4, 11000.0);
	TestTrue(FString::Printf(TEXT("supersonic lift slope M1.6=%.3f M2.4=%.3f per rad; ratios %.3f/%.3f"),
		Slope16, Slope24, Slope16 / Slope08, Slope24 / Slope08),
		FMath::IsNearlyEqual(Slope16 / Slope08, 0.68, 0.06) && FMath::IsNearlyEqual(Slope24 / Slope08, 0.40, 0.05));

	// 3. Static margin must stay bounded across the supersonic band. With the old
	//    frozen stabilator slope it ballooned from 0.088 MAC at M0.6 to 0.22 MAC at M2.0.
	auto MarginAt = [&](double Mach, double AltM)
	{
		const FCosmAirSample Air = Rig.Body.SampleAir(1201.0 + AltM);
		const double Q = 0.5 * Air.DensityKgM3 * FMath::Square(Mach * Air.SoundSpeedMps);
		auto Coeff = [&](double A)
		{
			const FCosmAeroResult R = Rig.Solve(Air.DensityKgM3, Air.SoundSpeedMps, Mach, A);
			const double Ar = FMath::DegreesToRadians(A);
			const double CL = (R.LiftForceLocalN.X * FMath::Cos(Ar) + R.LiftForceLocalN.Z * FMath::Sin(Ar)) / (Q * Rig.AreaM2);
			const double Cm = R.TorqueLocalNm.Y / (Q * Rig.AreaM2 * Rig.MacM);
			return FVector2D(CL, Cm);
		};
		const FVector2D P = Coeff(2.0), M = Coeff(-2.0);
		return -(P.Y - M.Y) / FMath::Max(P.X - M.X, 1.0e-9);
	};
	const double Margin16 = MarginAt(1.6, 11000.0);
	const double Margin20 = MarginAt(2.0, 11000.0);
	const double Margin24 = MarginAt(2.4, 11000.0);
	TestTrue(FString::Printf(TEXT("supersonic static margin stays bounded: M1.6 %.4f, M2.0 %.4f, M2.4 %.4f MAC"),
		Margin16, Margin20, Margin24),
		Margin16 > 0.06 && Margin16 < 0.13 && Margin20 > 0.06 && Margin20 < 0.13
		&& Margin24 > 0.06 && Margin24 < 0.13
		&& FMath::Max3(Margin16, Margin20, Margin24) - FMath::Min3(Margin16, Margin20, Margin24) < 0.02);

	// 4. Supersonic lift-dependent drag (Ackeret floor) and trimmed polar at 11 km.
	auto PolarAt = [&](double Mach, double AlphaDeg, double& OutCL, double& OutCD)
	{
		const FCosmAirSample Air = Rig.Body.SampleAir(1201.0 + 11000.0);
		const double Q = 0.5 * Air.DensityKgM3 * FMath::Square(Mach * Air.SoundSpeedMps);
		const FCosmAeroResult R = Rig.Solve(Air.DensityKgM3, Air.SoundSpeedMps, Mach, AlphaDeg);
		const double Ar = FMath::DegreesToRadians(AlphaDeg);
		OutCL = (R.LiftForceLocalN.X * FMath::Cos(Ar) + R.LiftForceLocalN.Z * FMath::Sin(Ar)) / (Q * Rig.AreaM2);
		OutCD = R.DragN / (Q * Rig.AreaM2);
	};
	auto EffectiveK = [&](double Mach)
	{
		double CL0 = 0.0, CD0 = 0.0, CL6 = 0.0, CD6 = 0.0;
		PolarAt(Mach, 0.0, CL0, CD0);
		PolarAt(Mach, 6.0, CL6, CD6);
		return (CD6 - CD0) / FMath::Max(CL6 * CL6, 1.0e-9);
	};
	const double K08 = EffectiveK(0.8);
	const double K16 = EffectiveK(1.6);
	const double K24 = EffectiveK(2.4);
	TestTrue(FString::Printf(TEXT("supersonic drag due to lift K_eff: M0.8 %.4f, M1.6 %.4f, M2.4 %.4f"), K08, K16, K24),
		FMath::IsNearlyEqual(K08, 0.110, 0.02) && K16 > 2.0 * K08 && K16 < 3.0 * K08
		&& K24 > 3.5 * K08 && K24 < 5.0 * K08 && K24 > 1.5 * K16);

	double BestLD16 = 0.0, BestLD24 = 0.0;
	for (int32 I = 0; I <= 56; ++I)
	{
		const double A = 0.25 * I;
		double CL = 0.0, CD = 0.0;
		PolarAt(1.6, A, CL, CD);
		if (CL > 0.02) { BestLD16 = FMath::Max(BestLD16, CL / FMath::Max(CD, 1.0e-9)); }
		PolarAt(2.4, A, CL, CD);
		if (CL > 0.02) { BestLD24 = FMath::Max(BestLD24, CL / FMath::Max(CD, 1.0e-9)); }
	}
	TestTrue(FString::Printf(TEXT("supersonic best L/D: M1.6 %.2f (~5.1), M2.4 %.2f (~4.2)"), BestLD16, BestLD24),
		BestLD16 > 4.6 && BestLD16 < 5.6 && BestLD24 > 3.7 && BestLD24 < 4.7 && BestLD16 > BestLD24);

	double Drag16 = 0.0, Cl16 = 0.0, Cd16 = 0.0;
	const double TrimAoA16 = Rig.TrimAoADeg(11000.0, 1.6, Drag16, Cl16, Cd16);
	double Drag20 = 0.0, Cl20 = 0.0, Cd20 = 0.0;
	const double TrimAoA20 = Rig.TrimAoADeg(11000.0, 2.0, Drag20, Cl20, Cd20);
	TestTrue(FString::Printf(TEXT("11 km wet trim M1.6: AoA %.2f, CL %.3f, CD %.4f, L/D %.2f, D %.1f kN; M2.0 D %.1f kN"),
		TrimAoA16, Cl16, Cd16, Cl16 / Cd16, Drag16 / 1000.0, Drag20 / 1000.0),
		TrimAoA16 > 1.5 && TrimAoA16 < 2.5 && Cl16 > 0.09 && Cl16 < 0.12
		&& Cd16 > 0.037 && Cd16 < 0.045 && Cl16 / Cd16 > 2.3 && Cl16 / Cd16 < 2.9
		&& Drag16 > 64000.0 && Drag16 < 77000.0
		&& TrimAoA20 > 1.2 && TrimAoA20 < 2.2 && Drag20 > 78000.0 && Drag20 < 96000.0);
	AddInfo(FString::Printf(TEXT("F-35A supersonic: slope M0.8/1.6/2.4 %.2f/%.2f/%.2f per rad; margins %.4f/%.4f/%.4f MAC"),
		Slope08, Slope16, Slope24, Margin16, Margin20, Margin24));
	AddInfo(FString::Printf(TEXT("F-35A supersonic: K_eff M0.8/1.6/2.4 %.4f/%.4f/%.4f; L/Dmax M1.6 %.2f M2.4 %.2f; M1.6 trim D %.1f kN"),
		K08, K16, K24, BestLD16, BestLD24, Drag16 / 1000.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmF35APerformanceTest, "CosmFoundry.Part.F35A.Performance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmF35APerformanceTest::RunTest(const FString&)
{
	FF35Rig Rig;
	if (!Rig.Build(*this)) { return false; }
	UPartDefinition* Part = CosmPartCatalog::CreatePart(GetTransientPackage(), TEXT("f35a"));
	const double T0 = Part->Engine.MaxThrustN;

	// Thrust lapse table: static sea level is the rated 191.3 kN; vacuum is zero.
	TestTrue(TEXT("static sea-level factor is 1.0"), FMath::IsNearlyEqual(AVessel::AirBreathingThrustFactor(0.0, 1.0), 1.0, 1.0e-9));
	TestTrue(TEXT("vacuum factor is zero"), AVessel::AirBreathingThrustFactor(1.0, 0.0) == 0.0);
	const double RefRho = Rig.Body.SampleAir(Rig.Body.SeaLevelM).DensityKgM3;
	auto DensityRatioAt = [&](double AltM) { return Rig.Body.SampleAir(1201.0 + AltM).DensityKgM3 / RefRho; };
	TestTrue(TEXT("sea-level reference density is 1.225 kg/m3 (not the r=0 datum 1.41229)"), FMath::IsNearlyEqual(RefRho, 1.225, 0.002));
	const double Ratio11 = DensityRatioAt(11000.0);
	const double Await16_11 = T0 * AVessel::AirBreathingThrustFactor(1.6, Ratio11);
	const double Drag16_11 = LevelDragN(Rig, 1.6, 11000.0);
	TestTrue(FString::Printf(TEXT("M1.6 at 11 km: thrust %.1f kN exceeds level drag %.1f kN"), Await16_11 / 1000.0, Drag16_11 / 1000.0),
		Await16_11 > Drag16_11);
	const double Ratio15 = DensityRatioAt(15000.0);
	const double Await08_15 = T0 * AVessel::AirBreathingThrustFactor(0.8, Ratio15);
	const double Drag08_15 = LevelDragN(Rig, 0.8, 15000.0);
	TestTrue(FString::Printf(TEXT("M0.8 at 15 km: thrust %.1f kN still exceeds level drag %.1f kN (ceiling above 15 km)"), Await08_15 / 1000.0, Drag08_15 / 1000.0),
		Await08_15 > Drag08_15);
	const double Ratio17 = DensityRatioAt(17000.0);
	const double Await08_17 = T0 * AVessel::AirBreathingThrustFactor(0.8, Ratio17);
	const double Drag08_17 = LevelDragN(Rig, 0.8, 17000.0);
	TestTrue(FString::Printf(TEXT("M0.8 at 17 km: thrust %.1f kN below level drag %.1f kN (practical ceiling 15-17 km)"), Await08_17 / 1000.0, Drag08_17 / 1000.0),
		Await08_17 < Drag08_17);
	AddInfo(FString::Printf(TEXT("F-35A envelope: 11 km M1.6 T %.1f / D %.1f kN; 15 km M0.8 T %.1f / D %.1f kN; 17 km M0.8 T %.1f / D %.1f kN"),
		Await16_11 / 1000.0, Drag16_11 / 1000.0, Await08_15 / 1000.0, Drag08_15 / 1000.0, Await08_17 / 1000.0, Drag08_17 / 1000.0));

	// Max-level-Mach bracket: supersonic thrust collapses at M2.0-2.2 and below drag.
	const double Ratio11Mach = DensityRatioAt(11000.0);
	const double Await20_11 = T0 * AVessel::AirBreathingThrustFactor(2.0, Ratio11Mach);
	const double Drag20_11 = LevelDragN(Rig, 2.0, 11000.0);
	TestTrue(TEXT("M2.0 at 11 km cannot be sustained (thrust below drag), so top speed stays near M1.6"),
		Await20_11 < Drag20_11);
	return true;
}

#endif
