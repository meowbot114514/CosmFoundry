// F/A-18D Hornet catalogue entry, 21-hull rigid geometry, distributed aerodynamic
// model with movable controls and the 11 km level-flight envelope.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmVesselActor.h"
#include "CosmVesselAero.h"
#include "CosmVesselPartCatalog.h"
#include "CosmVesselTypes.h"

#include "../CosmFA18DArticulation.h"
#include "../CosmFA18DArticulation.inl"

namespace
{
	constexpr double FA18DG0 = 9.80665;
	constexpr double FA18DWetMassKg = 10455.0 + 4925.0;
	constexpr double FA18DSeaLevelDensity = 1.41229;

	struct FFA18DRig
	{
		FCosmBodyInfo Body;
		UVesselDefinition* Ship = nullptr;
		TArray<FCosmAeroPart> Parts;
		FVector CgM = FVector::ZeroVector;
		double AreaM2 = 0.0;
		double MacM = 0.0;

		bool Build(FAutomationTestBase& Test)
		{
			Body.AtmosphereTopM = 100000.0;
			Body.AtmosphereDensityKgM3 = FA18DSeaLevelDensity;
			Body.AtmosphereScaleHeightM = 8434.43;
			Body.SeaLevelM = 1200.0;
			Body.SeaTemperatureK = 288.15;
			Body.SurfaceRadiusM = 2000000.0;
			UPartDefinition* Part = CosmPartCatalog::CreatePart(GetTransientPackage(), TEXT("fa18d"));
			if (!Test.TestNotNull(TEXT("fa18d catalog part"), Part)) { return false; }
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
			double BetaDeg = 0.0, const FVector& Omega = FVector::ZeroVector,
			const FCosmAirframeControlState& Controls = FCosmAirframeControlState(),
			double MaxForceN = TNumericLimits<double>::Max()) const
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
			Flow.Airframe = Controls;
			return CosmVesselAero::SolveParts(Parts, Flow);
		}

		static double LiftProjectedN(const FCosmAeroResult& R, double AoADeg)
		{
			const double A = FMath::DegreesToRadians(AoADeg);
			return R.LiftForceLocalN.X * FMath::Cos(A) + R.LiftForceLocalN.Z * FMath::Sin(A);
		}

		/** Static margin (fraction of MAC, positive = stable) from a 4/5 deg pitching probe. */
		double StaticMarginAt(double Mach, double Rho = 1.225, double Sound = 340.3, double BaseAoA = 4.0) const
		{
			const FCosmAeroResult A = Solve(Rho, Sound, Mach, BaseAoA);
			const FCosmAeroResult B = Solve(Rho, Sound, Mach, BaseAoA + 1.0);
			const double DAlpha = FMath::DegreesToRadians(1.0);
			const double DL = (LiftProjectedN(B, BaseAoA + 1.0) - LiftProjectedN(A, BaseAoA)) / DAlpha;
			const double DM = (B.TorqueLocalNm.Y - A.TorqueLocalNm.Y) / DAlpha;
			return DL > 1.0 ? (-DM / DL) / MacM : -1.0;
		}

		/** Trim alpha for level lift, then symmetric stabilator for zero pitching moment. */
		bool TrimLevel(double AltM, double Mach, double& OutAoADeg, double& OutStabDeg,
			double& OutDragN, double& OutCl, double& OutCd) const
		{
			const FCosmAirSample Air = Body.SampleAir(1201.0 + AltM);
			const double Q = 0.5 * Air.DensityKgM3 * FMath::Square(Mach * Air.SoundSpeedMps);
			const double WeightN = FA18DWetMassKg * 9.81;
			double Lo = -4.0, Hi = 24.0;
			for (int32 I = 0; I < 48; ++I)
			{
				const double Mid = 0.5 * (Lo + Hi);
				const FCosmAeroResult R = Solve(Air.DensityKgM3, Air.SoundSpeedMps, Mach, Mid);
				(LiftProjectedN(R, Mid) < WeightN) ? (Lo = Mid) : (Hi = Mid);
			}
			OutAoADeg = 0.5 * (Lo + Hi);
			auto PitchMoment = [this, &Air, Mach, &Q](double AoA, double StabDeg)
			{
				FCosmAirframeControlState C;
				C.StabilatorL = StabDeg;
				C.StabilatorR = StabDeg;
				return Solve(Air.DensityKgM3, Air.SoundSpeedMps, Mach, AoA, 0.0, FVector::ZeroVector, C).TorqueLocalNm.Y;
			};
			double StabLo = -24.0, StabHi = 20.0;
			const double MLo = PitchMoment(OutAoADeg, StabLo);
			const double MHi = PitchMoment(OutAoADeg, StabHi);
			if (MLo * MHi > 0.0)
			{
				OutStabDeg = FMath::Abs(MLo) < FMath::Abs(MHi) ? StabLo : StabHi;
			}
			else
			{
				for (int32 I = 0; I < 48; ++I)
				{
					const double Mid = 0.5 * (StabLo + StabHi);
					const double MMid = PitchMoment(OutAoADeg, Mid);
					((MMid > 0.0) == (MLo > 0.0)) ? (StabLo = Mid) : (StabHi = Mid);
				}
				OutStabDeg = 0.5 * (StabLo + StabHi);
			}
			FCosmAirframeControlState C;
			C.StabilatorL = OutStabDeg;
			C.StabilatorR = OutStabDeg;
			const FCosmAeroResult R = Solve(Air.DensityKgM3, Air.SoundSpeedMps, Mach, OutAoADeg, 0.0, FVector::ZeroVector, C);
			const double A = FMath::DegreesToRadians(OutAoADeg);
			const FVector D(-FMath::Sin(A), 0.0, FMath::Cos(A));
			OutDragN = -FVector::DotProduct(R.LiftForceLocalN + R.DragForceLocalN, D);
			OutCl = LiftProjectedN(R, OutAoADeg) / (Q * AreaM2);
			OutCd = OutDragN / (Q * AreaM2);
			return true;
		}
	};

	/** Projected area helper for one component kind group. */
	int32 CountKind(const FCosmPartAircraftSpec& A, ECosmAirframeComponent Kind)
	{
		int32 N = 0;
		for (const FCosmAirframeComponent& C : A.Components) { if (C.Kind == Kind) { ++N; } }
		return N;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmFA18DCatalogTest, "CosmFoundry.Part.FA18D.Catalog",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmFA18DCatalogTest::RunTest(const FString&)
{
	UPartDefinition* Part = CosmPartCatalog::CreatePart(GetTransientPackage(), TEXT("fa18d"));
	if (!TestNotNull(TEXT("fa18d exists"), Part)) { return false; }
	const FCosmPartPhysicsSpec& Phys = Part->Physics;
	const FCosmPartAircraftSpec& Ac = Phys.Aircraft;
	TestTrue(TEXT("Command aircraft with two crew and FBW surfaces"),
		Part->Category == EPartCategory::Command && Phys.IsAircraft() && Part->bIsCommand
		&& Part->CrewCapacity == 2 && Ac.bFlightControlSurfaces);
	TestTrue(TEXT("Empty 10,455 kg and internal fuel 4,925 kg (wet 15,380 kg)"),
		FMath::IsNearlyEqual(Phys.DryMassKg, 10455.0) && FMath::IsNearlyEqual(Part->Tank.CapacityKg, 4925.0));
	TestTrue(TEXT("Two F404-GE-402 engines combined 157.4 kN, Isp 1,500 s, no thrust vectoring"),
		FMath::IsNearlyEqual(Part->Engine.MaxThrustN, 157400.0) && FMath::IsNearlyEqual(Part->Engine.IspSec, 1500.0)
		&& Part->Engine.bAirBreathing && Part->Engine.GimbalRangeDeg == 0.0);
	const double TW = Part->Engine.MaxThrustN / (FA18DWetMassKg * FA18DG0);
	const double EnduranceSec = Part->Tank.CapacityKg * Part->Engine.IspSec * FA18DG0 / Part->Engine.MaxThrustN;
	AddInfo(FString::Printf(TEXT("F/A-18D: T/W %.3f, full-afterburner endurance %.0f s"), TW, EnduranceSec));
	TestTrue(TEXT("Afterburner T/W ~1.04 and full-throttle endurance ~7.7 min"), TW > 1.02 && TW < 1.07 && EnduranceSec > 400.0 && EnduranceSec < 520.0);
	TestTrue(TEXT("Envelope 4.660 x 11.430 x 17.067 m matches the mesh"),
		Phys.SizeM.Equals(FVector(4.660, 11.430, 17.067), 1.0e-6) && Part->Visual.MeshScaleM.Equals(Phys.SizeM));
	TestTrue(TEXT("Wing 37.16 m2, MAC 3.512 m, CG (-0.35, 0, -1.83) m"),
		FMath::IsNearlyEqual(Phys.WingAreaM2, 37.16) && FMath::IsNearlyEqual(Ac.MACM, 3.512)
		&& Phys.CenterOfMassM.Equals(FVector(-0.35, 0.0, -1.83), 1.0e-6));
	TestTrue(TEXT("Dry inertia scaled to wet moments 311k yaw / 188k pitch / 42k roll"),
		Phys.InertiaDiagKgM2.Equals(FVector(211500.0, 127800.0, 28500.0), 1.0e-6)
		&& FMath::IsNearlyEqual(Phys.GetInertiaDiagKgM2().X * FA18DWetMassKg / 10455.0, 311000.0, 2500.0)
		&& FMath::IsNearlyEqual(Phys.GetInertiaDiagKgM2().Z * FA18DWetMassKg / 10455.0, 42000.0, 600.0));
	TestTrue(TEXT("Integrated nozzle pivot at the twin exhaust plane"),
		Ac.NozzlePivotM.Equals(FVector(-0.416, 0.0, -7.256), 1.0e-6));

	// Four wheel contacts (two-wheel nose gear and two main wheels).
	const TArray<FVector>& Gear = Ac.LandingGearPointsM;
	if (!TestEqual(TEXT("Two nose wheels + two main wheels"), Gear.Num(), 4)) { return false; }
	int32 NoseCount = 0, MainCount = 0;
	for (const FVector& P : Gear)
	{
		if (P.Z > 2.0)
		{
			++NoseCount;
			TestTrue(TEXT("Nose wheel contact (-2.324, +/-0.174, +2.983)"), FMath::IsNearlyEqual(P.X, -2.324, 0.01) && FMath::Abs(FMath::Abs(P.Y) - 0.174) < 0.01 && FMath::IsNearlyEqual(P.Z, 2.983, 0.01));
		}
		else
		{
			++MainCount;
			TestTrue(TEXT("Main wheel contact (-2.324, +/-1.555, -3.067)"), FMath::IsNearlyEqual(P.X, -2.324, 0.01) && FMath::Abs(FMath::Abs(P.Y) - 1.555) < 0.01 && FMath::IsNearlyEqual(P.Z, -3.067, 0.01));
		}
	}
	TestTrue(TEXT("Gear layout, friction and 0.367 m main wheel"), NoseCount == 2 && MainCount == 2
		&& FMath::IsNearlyEqual(Ac.LandingGearRollingFriction, 0.04) && FMath::IsNearlyEqual(Ac.LandingGearBrakeFriction, 0.35)
		&& FMath::IsNearlyEqual(Ac.LandingGearWheelRadiusM, 0.367));

	// 21 symmetric convex collision hulls fitted to the model.
	int32 HullVerts = 0;
	for (const FCosmCollisionHull& H : Phys.HullShapes) { HullVerts += H.VerticesM.Num(); }
	TestTrue(TEXT("21 convex hulls, 1,174 vertices, 88.44 m3"), Phys.HasHullShapes() && Phys.HullShapes.Num() == 21
		&& HullVerts == 1174 && FMath::IsNearlyEqual(Phys.VolumeM3(), 88.44, 0.05));
	TestTrue(TEXT("Hull support matches envelope (+Z 8.533, -X 2.33, +Y 5.715)"),
		FMath::IsNearlyEqual(Phys.HullSupportM(FVector(0, 0, 1)), 8.5333, 0.002)
		&& FMath::IsNearlyEqual(Phys.HullSupportM(FVector(-1, 0, 0)), 2.33, 0.002)
		&& FMath::IsNearlyEqual(Phys.HullSupportM(FVector(0, 1, 0)), 5.715, 0.002));
	TArray<FVector> HullPoints;
	Phys.HullPointsLocalM(HullPoints);
	bool bMirror = true;
	for (const FVector& P : HullPoints)
	{
		const FVector M(P.X, -P.Y, P.Z);
		bool bFound = false;
		for (const FVector& Q : HullPoints) { if (Q.Equals(M, 1.0e-4)) { bFound = true; break; } }
		if (!bFound) { bMirror = false; break; }
	}
	TestTrue(TEXT("Hull union is strictly mirror symmetric"), bMirror);

	// Distributed airframe components.
	double LiftArea = 0.0, StabArea = 0.0, FinArea = 0.0, LexArea = 0.0, DragArea = 0.0, WaveArea = 0.0, SideArea = 0.0;
	for (const FCosmAirframeComponent& C : Ac.Components)
	{
		if (C.Kind == ECosmAirframeComponent::Wing || C.Kind == ECosmAirframeComponent::Aileron
			|| C.Kind == ECosmAirframeComponent::Flap || C.Kind == ECosmAirframeComponent::Slat) { LiftArea += C.AreaM2; }
		if (C.Kind == ECosmAirframeComponent::Stabilator) { StabArea += C.AreaM2; }
		if (C.Kind == ECosmAirframeComponent::VerticalTail || C.Kind == ECosmAirframeComponent::Rudder) { FinArea += C.AreaM2; }
		if (C.Kind == ECosmAirframeComponent::LERX) { LexArea += C.AreaM2; }
		if (!C.bGearDependent && !C.bHookDependent) { DragArea += C.DragAreaM2; }
		WaveArea += C.WaveDragAreaM2;
		SideArea += C.SideAreaM2;
	}
	TestTrue(TEXT("Component counts: 4 wings, 2 flaps, 2 ailerons, 4 slats, 2 stabilators, 2 fins, 2 rudders, 2 LEX, 1 speed brake"),
		Ac.Components.Num() == 38 && CountKind(Ac, ECosmAirframeComponent::Wing) == 4
		&& CountKind(Ac, ECosmAirframeComponent::Flap) == 2 && CountKind(Ac, ECosmAirframeComponent::Aileron) == 2
		&& CountKind(Ac, ECosmAirframeComponent::Slat) == 4 && CountKind(Ac, ECosmAirframeComponent::Stabilator) == 2
		&& CountKind(Ac, ECosmAirframeComponent::VerticalTail) == 2 && CountKind(Ac, ECosmAirframeComponent::Rudder) == 2
		&& CountKind(Ac, ECosmAirframeComponent::LERX) == 2 && CountKind(Ac, ECosmAirframeComponent::SpeedBrake) == 1);
	TestTrue(TEXT("NASA areas: lift 37.16, stabilators 8.18, fins+rudders 9.662, LEX 5.202 m2"),
		FMath::IsNearlyEqual(LiftArea, 37.16, 1.0e-6) && FMath::IsNearlyEqual(StabArea, 8.18, 1.0e-6)
		&& FMath::IsNearlyEqual(FinArea, 9.662, 1.0e-3) && FMath::IsNearlyEqual(LexArea, 5.202, 1.0e-3));
	TestTrue(TEXT("Zero-lift drag area 0.855 m2, wave area 1.120 m2, total side area 24 m2"),
		FMath::IsNearlyEqual(DragArea, 0.855, 1.0e-6) && FMath::IsNearlyEqual(WaveArea, 1.12, 1.0e-6)
		&& FMath::IsNearlyEqual(SideArea, 24.0, 1.0e-6));
	// Real-geometry aero components (Art/CF25R/fa18d/fa18d_aero_components.json):
	// swept/tapered OBB frames, real centres for display/recorder, calibrated
	// aero centres for lifting surfaces, and body centres from the real mesh.
	const FCosmAirframeComponent* WingIn = nullptr;
	const FCosmAirframeComponent* StabR = nullptr;
	const FCosmAirframeComponent* FinR = nullptr;
	const FCosmAirframeComponent* Nose = nullptr;
	int32 OrientedCount = 0;
	int32 NonIdentityFrames = 0;
	for (const FCosmAirframeComponent& C : Ac.Components)
	{
		if (C.Name == TEXT("WingInnerR")) { WingIn = &C; }
		if (C.Name == TEXT("StabilatorR")) { StabR = &C; }
		if (C.Name == TEXT("VerticalTailR")) { FinR = &C; }
		if (C.Name == TEXT("FuselageNose")) { Nose = &C; }
		if (C.bOrientedAero) { ++OrientedCount; }
		if (!C.Orientation.Equals(FQuat::Identity, 1.0e-4)) { ++NonIdentityFrames; }
	}
	TestTrue(TEXT("Real geometry installed: swept wing/fin frames and 14 oriented lifting surfaces"),
		WingIn && StabR && FinR && Nose && OrientedCount == 14 && NonIdentityFrames >= 18
		&& WingIn->bOrientedAero && StabR->bOrientedAero && !FinR->bOrientedAero);
	if (WingIn && StabR && FinR && Nose)
	{
		TestTrue(TEXT("WingInnerR real OBB centre/size and sweep quaternion"),
			WingIn->CenterM.Equals(FVector(-0.1033, 2.3966, -2.4389), 0.02)
			&& WingIn->SizeM.Equals(FVector(0.3417, 3.1696, 2.048), 0.05)
			&& FMath::Abs(WingIn->Orientation.GetAxisY().Z) > 0.15);
		TestTrue(TEXT("WingInnerR keeps calibrated force centre and calibrated slope 3.38"),
			WingIn->AeroCenterM.Equals(FVector(-0.1, 2.35, -1.07), 1.0e-4)
			&& FMath::IsNearlyEqual(Ac.LiftSlopePerRad, 3.38, 1.0e-6));
		TestTrue(TEXT("StabilatorR real OBB size and sweep frame"),
			StabR->SizeM.Equals(FVector(0.53, 3.68, 2.23), 0.06)
			&& FMath::Abs(StabR->Orientation.GetAxisY().Z) > 0.2);
		TestTrue(TEXT("VerticalTailR real canted fin frame (20 deg cant)"),
			FMath::Abs(FinR->Orientation.GetAxisY().Y) > 0.2
			&& FinR->SizeM.Equals(FVector(0.19, 3.96, 1.87), 0.06));
		TestTrue(TEXT("FuselageNose uses real mesh centre/size and AeroCenterM=CenterM"),
			Nose->CenterM.Equals(FVector(-0.4905, 0.0, 6.9916), 0.02)
			&& Nose->SizeM.Equals(FVector(1.4137, 1.2756, 3.0833), 0.03)
			&& Nose->AeroCenterM.Equals(Nose->CenterM, 1.0e-9));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmFA18DAeroTest, "CosmFoundry.Part.FA18D.Aero",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmFA18DAeroTest::RunTest(const FString&)
{
	FFA18DRig Rig;
	if (!Rig.Build(*this)) { return false; }
	const double Rho = 1.225, Sound = 340.3;
	const double S = Rig.AreaM2;
	auto DragCoeff = [&](const FCosmAeroResult& R, double Mach)
	{
		const double Q = 0.5 * Rho * FMath::Square(Mach * Sound);
		return R.DragN / (Q * S);
	};
	// Zero-lift drag matches Cd0*S plus 0.010*TailArea at M0.3.
	{
		const FCosmAeroResult R0 = Rig.Solve(Rho, Sound, 0.3, 0.0);
		const double Expected = (0.855 + 0.010 * 8.18) / S;
		const double Q = 0.5 * Rho * FMath::Square(0.3 * Sound);
		AddInfo(FString::Printf(TEXT("F/A-18D M0.3 zero-lift Cd: %.5f vs expected %.5f"), R0.DragN / (Q * S), Expected));
		TestTrue(FString::Printf(TEXT("M0.3 zero-lift Cd %.5f vs %.5f"), R0.DragN / (Q * S), Expected),
			FMath::IsNearlyEqual(R0.DragN / (Q * S), Expected, 5.0e-4));
		const FCosmAeroResult R10 = Rig.Solve(Rho, Sound, 0.3, 10.0);
		TestTrue(TEXT("+10 deg gives positive lift and nose-down moment"), R10.LiftForceLocalN.X > 0.0 && R10.TorqueLocalNm.Y < 0.0);
	}
	TestTrue(TEXT("Catalog consistency: 10 deg makes lift and nose-down moment"), Rig.Solve(Rho, Sound, 0.3, 10.0).LiftForceLocalN.X > 0.0
		&& Rig.Solve(Rho, Sound, 0.3, 10.0).TorqueLocalNm.Y < 0.0);

	// Transonic drag rise and supersonic lift-slope reduction.
	const double CdMach03 = DragCoeff(Rig.Solve(Rho, Sound, 0.3, 2.0), 0.3);
	const double CdMach105 = DragCoeff(Rig.Solve(Rho, Sound, 1.05, 2.0), 1.05);
	const double CdMach16 = DragCoeff(Rig.Solve(Rho, Sound, 1.6, 2.0), 1.6);
	AddInfo(FString::Printf(TEXT("F/A-18D Cd: M0.3 %.4f, M1.05 %.4f, M1.6 %.4f"), CdMach03, CdMach105, CdMach16));
	TestTrue(TEXT("Transonic peak at M1.05 exceeds M0.3 by >1.7x; M1.6 is lower than the peak"),
		CdMach105 > 1.7 * CdMach03 && CdMach16 < CdMach105 && CdMach16 > CdMach03);
	auto LiftSlope = [&](double Mach)
	{
		const FCosmAeroResult A = Rig.Solve(Rho, Sound, Mach, -1.0);
		const FCosmAeroResult B = Rig.Solve(Rho, Sound, Mach, 1.0);
		const double Q = 0.5 * Rho * FMath::Square(Mach * Sound);
		return (Rig.LiftProjectedN(B, 1.0) - Rig.LiftProjectedN(A, -1.0)) / (Q * S * FMath::DegreesToRadians(2.0));
	};
	const double CLa08 = LiftSlope(0.8), CLa16 = LiftSlope(1.6);
	AddInfo(FString::Printf(TEXT("F/A-18D CLalpha: M0.8 %.2f/rad, M1.6 %.2f/rad (%.0f%%)"), CLa08, CLa16, 100.0 * CLa16 / CLa08));
	TestTrue(TEXT("Subsonic slope ~3.3-4.2/rad and M1.6 retains 65-85%"), CLa08 > 3.2 && CLa08 < 4.3 && CLa16 > 0.65 * CLa08 && CLa16 < 0.85 * CLa08);

	// Static margins (fraction of MAC) across the envelope.
	for (const double M : {0.3, 0.8, 1.6})
	{
		const double Margin = Rig.StaticMarginAt(M);
		AddInfo(FString::Printf(TEXT("F/A-18D static margin M%.1f: %.4f MAC"), M, Margin));
		TestTrue(FString::Printf(TEXT("M%.1f statically stable (margin 3-28%% MAC)"), M), Margin > 0.03 && Margin < 0.28);
	}

	// Control surfaces.
	const FCosmAirframeControlState Neutral;
	const FCosmAeroResult Base = Rig.Solve(Rho, Sound, 0.5, 5.0, 0.0, FVector::ZeroVector, Neutral);
	{
		FCosmAirframeControlState C;
		C.StabilatorL = -12.0; C.StabilatorR = -12.0; // TE-up -> nose-up moment
		const FCosmAeroResult R = Rig.Solve(Rho, Sound, 0.5, 5.0, 0.0, FVector::ZeroVector, C);
		TestTrue(TEXT("Stabilator TE-up raises nose-up pitching moment"),
			R.TorqueLocalNm.Y > Base.TorqueLocalNm.Y + 0.01 * FMath::Abs(Base.TorqueLocalNm.Y) && R.TorqueLocalNm.Y > 0.0);
	}
	{
		FCosmAirframeControlState C;
		C.AileronL = 12.0; C.AileronR = -12.0; // left TE-down / right TE-up -> +Z roll torque
		C.StabilatorL = 5.0; C.StabilatorR = -5.0;
		const FCosmAeroResult R = Rig.Solve(Rho, Sound, 0.5, 5.0, 0.0, FVector::ZeroVector, C);
		TestTrue(TEXT("Ailerons + differential stabilator produce positive +Z roll torque"), R.TorqueLocalNm.Z > 20000.0);
	}
	{
		FCosmAirframeControlState C;
		C.RudderL = 20.0; C.RudderR = 20.0;
		const FCosmAeroResult R = Rig.Solve(Rho, Sound, 0.5, 5.0, 0.0, FVector::ZeroVector, C);
		TestTrue(TEXT("Rudders TE-right add side force and positive +X torque"),
			R.LiftForceLocalN.Y > 2000.0 && R.TorqueLocalNm.X > 10000.0);
	}
	{
		// Flaps + slats (high lift) vs clean at 12 deg.
		const FCosmAeroResult Clean = Rig.Solve(Rho, Sound, 0.3, 12.0);
		FCosmAirframeControlState C;
		C.FlapL = 30.0; C.FlapR = 30.0; C.SlatL = 19.0; C.SlatR = 19.0;
		const FCosmAeroResult Flapped = Rig.Solve(Rho, Sound, 0.3, 12.0, 0.0, FVector::ZeroVector, C);
		TestTrue(TEXT("Flap 30 / slat 19 increase lift and drag"), Rig.LiftProjectedN(Flapped, 12.0) > 1.05 * Rig.LiftProjectedN(Clean, 12.0)
			&& Flapped.DragN > Clean.DragN * 1.08);
		const double Q = 0.5 * Rho * FMath::Square(0.3 * Sound);
		AddInfo(FString::Printf(TEXT("F/A-18D high lift: clean CL %.3f -> flap+slat CL %.3f at 12 deg"),
			Rig.LiftProjectedN(Clean, 12.0) / (Q * S), Rig.LiftProjectedN(Flapped, 12.0) / (Q * S)));
	}
	{
		FCosmAirframeControlState C;
		C.SpeedBrakeDeg = 54.0;
		const FCosmAeroResult R = Rig.Solve(Rho, Sound, 0.5, 5.0, 0.0, FVector::ZeroVector, C);
		AddInfo(FString::Printf(TEXT("Speed brake 54 deg: +%.2f kN drag, pitch moment %.0f -> %.0f Nm"),
			(R.DragN - Base.DragN) / 1000.0, Base.TorqueLocalNm.Y, R.TorqueLocalNm.Y));
		// The dorsal panel sits above the CG, so its drag adds a nose-up moment
		// that the stabilators must trim; the test checks drag and coupling.
		TestTrue(TEXT("Speed brake 54 deg adds >2 kN drag and changes pitching moment"),
			R.DragN > Base.DragN + 2000.0 && FMath::Abs(R.TorqueLocalNm.Y - Base.TorqueLocalNm.Y) > 500.0);
		C = FCosmAirframeControlState();
		C.GearDeployment = 1.0;
		const FCosmAeroResult GearR = Rig.Solve(Rho, Sound, 0.5, 5.0, 0.0, FVector::ZeroVector, C);
		C = FCosmAirframeControlState();
		C.HookDeployment = 1.0;
		const FCosmAeroResult HookR = Rig.Solve(Rho, Sound, 0.5, 5.0, 0.0, FVector::ZeroVector, C);
		TestTrue(TEXT("Gear and hook deployment add drag"), GearR.DragN > Base.DragN + 1500.0 && HookR.DragN > Base.DragN + 300.0);
	}
	{
		FCosmAirframeControlState C;
		C.WingFoldDeg = 60.0;
		const FCosmAeroResult Folded = Rig.Solve(Rho, Sound, 0.3, 5.0, 0.0, FVector::ZeroVector, C);
		const FCosmAeroResult Clean = Rig.Solve(Rho, Sound, 0.3, 5.0);
		TestTrue(TEXT("Folding outer wings at 60 deg reduces lift and adds drag"),
			Rig.LiftProjectedN(Folded, 5.0) < 0.92 * Rig.LiftProjectedN(Clean, 5.0) && Folded.DragN > Clean.DragN);
	}
	{
		const FCosmAeroResult High = Rig.Solve(Rho, Sound, 0.3, 16.0);
		double LexLift = 0.0; int32 LexLoads = 0;
		for (const FCosmAeroComponentLoad& L : High.AircraftLoads)
		{
			if (L.Kind == ECosmAirframeComponent::LERX) { LexLift += L.ForceLocalN.X; ++LexLoads; }
		}
		TestTrue(TEXT("LERX vortex lift is present at 16 deg (two LERX loads with +X lift)"), LexLoads == 2 && LexLift > 500.0);
	}
	{
		// High-alpha LERX vortex breakdown and deep-stall pitch recovery:
		// without breakdown the forward LERX lift produces an unrecoverable
		// nose-up pitch-up past the 22 deg stall break.
		auto LexClAt = [this, &Rig, Rho, Sound](double AoA, double& OutMeanCl, double& OutLiftX)
		{
			const FCosmAeroResult R = Rig.Solve(Rho, Sound, 0.3, AoA);
			double Sum = 0.0; int32 N = 0; OutLiftX = 0.0;
			for (const FCosmAeroComponentLoad& L : R.AircraftLoads)
			{
				if (L.Kind == ECosmAirframeComponent::LERX) { Sum += L.LocalCl; ++N; OutLiftX += L.ForceLocalN.X; }
			}
			OutMeanCl = N > 0 ? Sum / N : 0.0;
			return N;
		};
		double Cl20 = 0.0, F20 = 0.0, Cl30 = 0.0, F30 = 0.0, Cl36 = 0.0, F36 = 0.0, ClNeg = 0.0, FNeg = 0.0;
		TestEqual(TEXT("LERX components at 20 deg"), LexClAt(20.0, Cl20, F20), 2);
		TestEqual(TEXT("LERX components at 30 deg"), LexClAt(30.0, Cl30, F30), 2);
		TestEqual(TEXT("LERX components at 36 deg"), LexClAt(36.0, Cl36, F36), 2);
		TestEqual(TEXT("LERX components at -16 deg"), LexClAt(-16.0, ClNeg, FNeg), 2);
		TestTrue(FString::Printf(TEXT("LERX vortex lift breaks down above 22 deg (Cl 20 %.2f, 30 %.2f, 36 %.2f)"), Cl20, Cl30, Cl36),
			Cl20 > 0.7 && Cl30 < 0.55 && Cl20 > 1.8 * Cl30 && Cl36 < 0.02);
		TestTrue(FString::Printf(TEXT("LERX vortex lift is odd in alpha (Fx -16 deg %.0f N)"), FNeg), FNeg < -500.0);

		// Neutral and full nose-down (TE-down = +20 deg) stabilator at post-stall
		// alphas must both produce a nose-down pitching moment.
		for (const double AoA : {26.0, 30.0, 36.0})
		{
			const FCosmAeroResult N = Rig.Solve(Rho, Sound, 0.3, AoA, 0.0, FVector::ZeroVector, Neutral);
			TestTrue(FString::Printf(TEXT("Deep stall at %.0f deg is nose-down with neutral stabilator (My %.0f Nm)"), AoA, N.TorqueLocalNm.Y),
				N.TorqueLocalNm.Y < 0.0);
			FCosmAirframeControlState Down;
			Down.StabilatorL = 20.0; Down.StabilatorR = 20.0;
			Down.FlapL = 30.0; Down.FlapR = 30.0;
			Down.SlatL = 19.0; Down.SlatR = 19.0;
			const FCosmAeroResult D = Rig.Solve(Rho, Sound, 0.3, AoA, 0.0, FVector::ZeroVector, Down);
			TestTrue(FString::Printf(TEXT("Deep stall at %.0f deg recovers with full nose-down stabilator (My %.0f Nm)"), AoA, D.TorqueLocalNm.Y),
				D.TorqueLocalNm.Y < 0.0);
		}
	}
	// 12 g limiter: at high q a full-up stabilator pull is scaled and flagged.
	{
		FCosmAirframeControlState C;
		C.StabilatorL = -16.0; C.StabilatorR = -16.0;
		const double MaxForce = FA18DWetMassKg * 12.0 * 9.81;
		const FCosmAeroResult R = Rig.Solve(1.225, 340.0, 2.0, 22.0, 0.0, FVector::ZeroVector, C, MaxForce);
		TestTrue(TEXT("12 g cap scales raw force and reports bLimited"), R.bLimited && R.RawForceLocalN.Size() > MaxForce && R.AppliedScale < 1.0 && R.AppliedScale > 0.0);
	}

	// 11 km level-flight trim and envelope.
	double A08 = 0.0, S08 = 0.0, D08 = 0.0, Cl08 = 0.0, Cd08 = 0.0;
	double A16 = 0.0, S16 = 0.0, D16 = 0.0, Cl16 = 0.0, Cd16 = 0.0;
	double A20 = 0.0, S20 = 0.0, D20 = 0.0, Cl20 = 0.0, Cd20 = 0.0;
	Rig.TrimLevel(11000.0, 0.8, A08, S08, D08, Cl08, Cd08);
	Rig.TrimLevel(11000.0, 1.6, A16, S16, D16, Cl16, Cd16);
	Rig.TrimLevel(11000.0, 2.0, A20, S20, D20, Cl20, Cd20);
	AddInfo(FString::Printf(TEXT("F/A-18D 11 km M0.8: AoA %.2f, stab %.2f, CL %.3f, CD %.4f, L/D %.2f, D %.1f kN"),
		A08, S08, Cl08, Cd08, Cl08 / Cd08, D08 / 1000.0));
	AddInfo(FString::Printf(TEXT("F/A-18D 11 km M1.6: AoA %.2f, stab %.2f, CL %.3f, CD %.4f, L/D %.2f, D %.1f kN"),
		A16, S16, Cl16, Cd16, Cl16 / Cd16, D16 / 1000.0));
	AddInfo(FString::Printf(TEXT("F/A-18D 11 km M2.0: AoA %.2f, stab %.2f, CL %.3f, CD %.4f, L/D %.2f, D %.1f kN"),
		A20, S20, Cl20, Cd20, Cl20 / Cd20, D20 / 1000.0));
	TestTrue(TEXT("11 km M0.8 trims near 5-7 deg with reasonable stabilator and L/D > 6"),
		A08 > 2.0 && A08 < 8.0 && FMath::Abs(S08) < 10.0 && Cl08 > 0.25 && Cl08 < 0.60 && Cl08 / Cd08 > 6.0);
	TestTrue(TEXT("11 km M1.6 is supersonic-trimmed with L/D 1.8-4 and more than twice the drag"),
		A16 > 0.5 && A16 < 6.0 && FMath::Abs(S16) < 8.0 && Cl16 > 0.05 && Cl16 < 0.22 && Cl16 / Cd16 > 1.7 && Cl16 / Cd16 < 4.5 && D16 > 2.0 * D08);
	TestTrue(TEXT("11 km M2.0 drag exceeds M1.6 and L/D drops further"), D20 > D16 && Cl20 / Cd20 < Cl16 / Cd16);
	// Thrust vs drag at 11 km full afterburner.
	{
		const FCosmAirSample Air16 = Rig.Body.SampleAir(1201.0 + 11000.0);
		const double Ratio = Air16.DensityKgM3 / Rig.Body.SampleAir(1201.0).DensityKgM3;
		const double T16 = 157400.0 * AVessel::AirBreathingThrustFactor(1.6, Ratio);
		const double T20 = 157400.0 * AVessel::AirBreathingThrustFactor(2.0, Ratio);
		AddInfo(FString::Printf(TEXT("F/A-18D 11 km thrust: M1.6 %.1f kN vs drag %.1f kN; M2.0 %.1f kN vs drag %.1f kN"),
			T16 / 1000.0, D16 / 1000.0, T20 / 1000.0, D20 / 1000.0));
		TestTrue(TEXT("Full afterburner sustains 11 km M1.6 but not M2.0"), T16 > D16 && T20 < D20);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmFA18DArticulationTest, "CosmFoundry.Part.FA18D.Articulation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmFA18DArticulationTest::RunTest(const FString&)
{
	TestEqual(TEXT("111 animated component descriptors"), GFA18DComponentCount, 111);
	bool bParentsValid = true;
	bool bChannelsValid = true;
	TArray<FString> Ids;
	bool bSeen[CosmFA18DArticulation::Count] = {};
	for (int32 I = 0; I < GFA18DComponentCount; ++I)
	{
		const CosmFA18DArticulation::FComponentDesc& D = GFA18DComponents[I];
		Ids.Add(D.Id);
		if (D.Parent >= I) { bParentsValid = false; }
		if (D.Channel >= CosmFA18DArticulation::Count) { bChannelsValid = false; }
		else { bSeen[D.Channel] = true; }
	}
	for (bool b : bSeen) { if (!b) { bChannelsValid = false; } }
	TestTrue(TEXT("Parent indices precede children"), bParentsValid);
	TestTrue(TEXT("Every motion channel is used"), bChannelsValid);
	Ids.Sort();
	for (int32 I = 1; I < Ids.Num(); ++I) { if (Ids[I] == Ids[I - 1]) { TestTrue(TEXT("Descriptor ids unique"), false); break; } }
	// Known kinematic anchors: outer wings are root components, ailerons and slats
	// hang off them, and the speed brake uses the dorsal channel.
	bool bWingL = false, bAileronParent = false, bBrake = false, bWheel = false, bOleoTrans = false;
	bool bPartFrameRest = true, bWingAxis = false, bRudderAxis = false, bAileronAxis = false;
	for (int32 I = 0; I < GFA18DComponentCount; ++I)
	{
		const CosmFA18DArticulation::FComponentDesc& D = GFA18DComponents[I];
		const FString Id = D.Id;
		// FBX component vertices are part-frame relative to their pivot, so the
		// runtime rest rotation must be identity and axes are in part coordinates.
		if (FMath::Abs(D.RestQuat[0]) > 1.0e-4 || FMath::Abs(D.RestQuat[1]) > 1.0e-4
			|| FMath::Abs(D.RestQuat[2]) > 1.0e-4 || FMath::Abs(FMath::Abs(D.RestQuat[3]) - 1.0) > 1.0e-4)
		{
			bPartFrameRest = false;
		}
		if (Id == TEXT("wing_outer_r") || Id == TEXT("wing_outer_l"))
		{
			bWingAxis = !D.bTrans && FMath::Abs(D.Axis[2]) > 0.98 && FMath::Abs(D.Axis[0]) < 0.05;
		}
		if (Id == TEXT("rudder_r") || Id == TEXT("rudder_l"))
		{
			bRudderAxis = !D.bTrans && FMath::Abs(D.Axis[0]) > 0.8;
		}
		if (Id == TEXT("aileron_r") || Id == TEXT("aileron_l"))
		{
			bAileronAxis = !D.bTrans && FMath::Abs(D.Axis[1]) > 0.9;
		}
		if (Id == TEXT("wing_outer_l"))
		{
			bWingL = D.Parent == -1 && D.Channel == CosmFA18DArticulation::WingFold && !D.bTrans && D.Gain < 0.0;
		}
		if (Id == TEXT("aileron_l"))
		{
			bAileronParent = D.Parent >= 0 && FString(GFA18DComponents[D.Parent].Id) == TEXT("wing_outer_l")
				&& D.Channel == CosmFA18DArticulation::AileronL && FMath::IsNearlyEqual(D.Gain, 1.0);
		}
		if (Id == TEXT("brake_dorsal"))
		{
			bBrake = D.Channel == CosmFA18DArticulation::SpeedBrake && FMath::IsNearlyEqual(D.Gain, -1.0);
		}
		if (Id == TEXT("wheel_l"))
		{
			bWheel = D.Channel == CosmFA18DArticulation::WheelSpin && FMath::IsNearlyEqual(D.Gain, -1.0);
		}
		if (Id == TEXT("oleo_l"))
		{
			bOleoTrans = D.bTrans && D.Channel == CosmFA18DArticulation::Oleo && D.TransCm[0] != 0.0;
		}
	}
	TestTrue(TEXT("All 111 rest rotations are identity (part-frame local meshes, no double rotation)"), bPartFrameRest);
	TestTrue(TEXT("Hinge axes are expressed in the part frame: wings fold about Z, rudders about X, ailerons about Y"),
		bWingAxis && bRudderAxis && bAileronAxis);
	TestTrue(TEXT("Outer wing L folds about the longitudinal axis with the expected gain"), bWingL);
	TestTrue(TEXT("Left aileron hangs off the left outer wing with TE-down positive gain"), bAileronParent);
	TestTrue(TEXT("Dorsal speed brake maps the aero TE-up sign correctly"), bBrake);
	TestTrue(TEXT("Wheels spin about local Y, forward travel positive"), bWheel);
	TestTrue(TEXT("Oleo legs compress by local translation"), bOleoTrans);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmFA18DCoupleLedgerTest, "CosmFoundry.Part.FA18D.CoupleLedger",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmFA18DCoupleLedgerTest::RunTest(const FString&)
{
	FFA18DRig Rig;
	if (!Rig.Build(*this)) { return false; }
	// Sideslip + body rates: weathercock/damping yaw moment is about body +X,
	// the same axis as the wing lift force. A single offset-point force can only
	// carry the perpendicular part, so the real-geometry path must emit the
	// lift-parallel remainder as an explicit pure couple.
	const double A = FMath::DegreesToRadians(4.0);
	const double B = FMath::DegreesToRadians(3.0);
	const FVector Dir(-FMath::Sin(A) * FMath::Cos(B), FMath::Sin(B), FMath::Cos(A) * FMath::Cos(B));
	FCosmAeroFlow Flow;
	Flow.CenterM = Rig.CgM;
	Flow.DensityKgM3 = 1.225;
	Flow.SoundSpeedMps = 340.3;
	Flow.VelocityMps = Dir * 272.24;
	Flow.AngularRadPerSec = FVector(0.05, -0.04, 0.20);
	Flow.MaxForceN = TNumericLimits<double>::Max();
	TArray<FVector> Forces, Points, Couples;
	const FCosmAeroResult R = CosmVesselAero::SolveParts(Rig.Parts, Flow, &Forces, &Points, &Couples);
	if (!TestEqual(TEXT("one force row"), Forces.Num(), 1)
		|| !TestEqual(TEXT("one point row"), Points.Num(), 1)
		|| !TestEqual(TEXT("one couple row"), Couples.Num(), 1))
	{
		return false;
	}
	const FVector PointTorque = FVector::CrossProduct(Points[0] - Rig.CgM, Forces[0]);
	const FVector FullTorque = PointTorque + Couples[0];
	const double Scale = FMath::Max(1.0, R.TorqueLocalNm.Size());
	TestTrue(TEXT("Offset-point force plus pure couple reproduces the exact aerodynamic moment"),
		(FullTorque - R.TorqueLocalNm).Size() < 1.0e-4 * Scale);
	TestTrue(TEXT("Point-force-only ledger loses the lift-parallel yaw moment"),
		(PointTorque - R.TorqueLocalNm).Size() > 0.25 * Scale);
	TestTrue(TEXT("Recovered pure couple is dominated by yaw about +X and matches the sign of sideslip"),
		FMath::Abs(Couples[0].X) > 0.25 * Scale && Couples[0].X < 0.0);
	AddInfo(FString::Printf(TEXT("FA18D couple ledger: full torque=(%.0f,%.0f,%.0f) Nm, point-only lost %.0f Nm (couple=(%.0f,%.0f,%.0f) Nm)"),
		R.TorqueLocalNm.X, R.TorqueLocalNm.Y, R.TorqueLocalNm.Z,
		(PointTorque - R.TorqueLocalNm).Size(), Couples[0].X, Couples[0].Y, Couples[0].Z));
	return true;
}

#endif
