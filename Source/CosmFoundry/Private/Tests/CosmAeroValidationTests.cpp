#if WITH_DEV_AUTOMATION_TESTS

#include "CosmOrbitalTypes.h"
#include "CosmVesselAero.h"
#include "CosmVesselTypes.h"
#include "Lab/CosmPlanetLabDocument.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

// Validation of the shared aerodynamic solver against real atmosphere values and
// reference shape data. Scheme, tolerances and the known model gaps are recorded in
// Docs/Design/AERO_VALIDATION.md. The reference branch below only records the current
// baseline; the model is not changed by these tests.
namespace
{
	FCosmBodyInfo MakeValidationAirBody(double DensityKgM3, double ScaleHeightM, double SeaTemperatureK,
		double TopM, double SeaLevelM = 0.0)
	{
		FCosmBodyInfo Body;
		Body.AtmosphereDensityKgM3 = DensityKgM3;
		Body.AtmosphereScaleHeightM = ScaleHeightM;
		Body.SeaTemperatureK = SeaTemperatureK;
		Body.AtmosphereTopM = TopM;
		Body.SeaLevelM = SeaLevelM;
		return Body;
	}

	UPartDefinition* AddValidationPart(UVesselDefinition* Ship, const FVector& CenterM, const FVector& SizeM,
		ECosmPartShape Shape)
	{
		UPartDefinition* Part = NewObject<UPartDefinition>(Ship);
		Part->Physics.SizeM = SizeM;
		Part->Physics.DryMassKg = 100.0;
		Part->Physics.AeroShape = Shape;
		FCosmVesselPartInstance& Instance = Ship->Parts.AddDefaulted_GetRef();
		Instance.Part = Part;
		Instance.Stage = 0;
		Instance.RelTransform = FTransform(CenterM * 100.0);
		return Part;
	}

	// Representative stack: tank, nose cone, one fin and a heat shield.
	void BuildValidationStack(UVesselDefinition* Ship)
	{
		AddValidationPart(Ship, FVector(0.0, 0.0, 0.0), FVector(2.0, 2.0, 6.0), ECosmPartShape::Cylinder);
		AddValidationPart(Ship, FVector(0.0, 0.0, 4.0), FVector(1.0, 1.0, 2.0), ECosmPartShape::Cone);
		UPartDefinition* Fin = AddValidationPart(Ship, FVector(0.0, 1.3, -3.0), FVector(0.08, 1.2, 1.0),
			ECosmPartShape::Wing);
		Fin->Physics.WingAreaM2 = 1.2;
		Fin->Physics.LiftCoefficient = 0.6;
		UPartDefinition* Shield = AddValidationPart(Ship, FVector(0.0, 0.0, -3.3), FVector(1.8, 1.8, 0.5),
			ECosmPartShape::Cylinder);
		Shield->bHeatShield = true;
	}

	TArray<FCosmAeroPart> BuildSingleShapeParts(ECosmPartShape Shape, const FVector& SizeM, bool bHeatShield = false)
	{
		UVesselDefinition* Ship = NewObject<UVesselDefinition>();
		UPartDefinition* Part = AddValidationPart(Ship, FVector::ZeroVector, SizeM, Shape);
		Part->bHeatShield = bHeatShield;
		TArray<FCosmAeroPart> Parts;
		CosmVesselAero::BuildParts(*Ship, 0, Parts);
		return Parts;
	}

	struct FAxialCd
	{
		double Total = 0.0;
		double Forebody = 0.0;
		double Base = 0.0;
	};

	FAxialCd AxialEffectiveCd(const TArray<FCosmAeroPart>& Parts, double Mach, bool bReverse)
	{
		FCosmAeroFlow Flow;
		Flow.DensityKgM3 = 1.225;
		Flow.SoundSpeedMps = 340.0;
		Flow.VelocityMps = FVector(0.0, 0.0, (bReverse ? -1.0 : 1.0) * Mach * Flow.SoundSpeedMps);
		const FCosmAeroResult Result = CosmVesselAero::SolveParts(Parts, Flow);
		const double QA = Result.DynamicPressurePa * Parts[0].AxialAreaM2;
		FAxialCd Out;
		Out.Total = Result.DragN / QA;
		Out.Base = Result.BaseDragN / QA;
		Out.Forebody = (Result.DragN - Result.BaseDragN) / QA;
		return Out;
	}

	bool NearlyEqualScaled(const FVector& A, const FVector& B, double RelTol)
	{
		return A.Equals(B, RelTol * FMath::Max(1.0, FMath::Max(A.Size(), B.Size())));
	}
}

// Fixed Mach + fixed dynamic pressure must produce identical loads regardless of the
// atmosphere that supplied the speed of sound and density. Also checks density
// linearity, temperature/Mach coupling, vacuum/zero-speed boundaries, the 12 g cap and
// an Earth-like altitude sweep through the shared SampleAir path.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAeroValidationAcrossAtmospheresTest, "CosmFoundry.AeroValidation.AcrossAtmospheres",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmAeroValidationAcrossAtmospheresTest::RunTest(const FString&)
{
	UVesselDefinition* Ship = NewObject<UVesselDefinition>();
	BuildValidationStack(Ship);
	TArray<FCosmAeroPart> Parts;
	CosmVesselAero::BuildParts(*Ship, 0, Parts);
	if (!TestEqual(TEXT("Validation stack builds four parts"), Parts.Num(), 4))
	{
		return false;
	}

	struct FAirPreset
	{
		const TCHAR* Name;
		double DensityKgM3;
		double ScaleHeightM;
		double SeaTemperatureK;
		double TopM;
		double AltitudeM;
	};
	const FAirPreset Presets[] = {
		{TEXT("EarthLike sea level"), 1.225, 8434.425364, 288.15, 100000.0, 0.0},
		{TEXT("EarthLike 10 km"), 1.225, 8434.425364, 288.15, 100000.0, 10000.0},
		{TEXT("EarthLike 30 km"), 1.225, 8434.425364, 288.15, 100000.0, 30000.0},
		{TEXT("Foundry1 sea level"), 1.41229, 8434.43, 288.15, 100000.0, 1200.0},
		{TEXT("Ceria sea level"), 1.225, 8500.0, 243.15, 60000.0, 0.0},
		{TEXT("MarsLike sea level"), 0.020, 11100.0, 210.0, 80000.0, 0.0},
		{TEXT("VenusLike 50 km"), 65.0, 15900.0, 737.0, 200000.0, 50000.0},
		{TEXT("ColdDense sea level"), 2.5, 7600.0, 200.0, 90000.0, 0.0},
	};

	TArray<FCosmAirSample> Airs;
	for (const FAirPreset& Preset : Presets)
	{
		const FCosmBodyInfo Body = MakeValidationAirBody(Preset.DensityKgM3, Preset.ScaleHeightM,
			Preset.SeaTemperatureK, Preset.TopM);
		const FCosmAirSample Air = Body.SampleAir(Preset.AltitudeM);
		TestTrue(*FString::Printf(TEXT("%s: sample has air"), Preset.Name),
			Air.DensityKgM3 > 0.0 && Air.PressurePa > 0.0 && Air.SoundSpeedMps > 0.0);
		Airs.Add(Air);
	}

	const double AoARad = FMath::DegreesToRadians(12.0);
	const FVector Directions[2] = {
		FVector(FMath::Sin(AoARad), 0.0, FMath::Cos(AoARad)),
		FVector(-FMath::Sin(AoARad), 0.0, -FMath::Cos(AoARad)),
	};

	// A. Nondimensional collapse: same Mach and q in different atmospheres.
	for (int32 DirIndex = 0; DirIndex < 2; ++DirIndex)
	{
		for (const double TargetMach : {0.5, 1.05, 2.0})
		{
			for (const double TargetQ : {20000.0, 60000.0})
			{
				FCosmAeroResult Baseline;
				bool bHasBaseline = false;
				for (int32 Index = 0; Index < Airs.Num(); ++Index)
				{
					const FCosmAirSample& Air = Airs[Index];
					const double Speed = TargetMach * Air.SoundSpeedMps;
					const double Density = 2.0 * TargetQ / (Speed * Speed);
					FCosmAeroFlow Flow;
					Flow.DensityKgM3 = Density;
					Flow.SoundSpeedMps = Air.SoundSpeedMps;
					Flow.VelocityMps = Directions[DirIndex] * Speed;
					Flow.CenterM = FVector(0.0, 0.0, -0.5);
					const FCosmAeroResult Result = CosmVesselAero::SolveParts(Parts, Flow);
					const FString Context = FString::Printf(TEXT("%s dir=%d M=%.2f q=%.0f"),
						Presets[Index].Name, DirIndex, TargetMach, TargetQ);
					TestTrue(*FString::Printf(TEXT("%s: reports requested Mach and dynamic pressure"), *Context),
						FMath::IsNearlyEqual(Result.Mach, TargetMach, 1.0e-9)
						&& FMath::IsNearlyEqual(Result.DynamicPressurePa, TargetQ, 1.0e-9 * TargetQ));
					if (!bHasBaseline)
					{
						Baseline = Result;
						bHasBaseline = true;
						continue;
					}
					const double Tol = 1.0e-9;
					TestTrue(*FString::Printf(TEXT("%s: drag matches Earth baseline"), *Context),
						FMath::IsNearlyEqual(Result.DragN, Baseline.DragN, Tol * FMath::Max(1.0, FMath::Abs(Baseline.DragN))));
					TestTrue(*FString::Printf(TEXT("%s: lift matches Earth baseline"), *Context),
						FMath::IsNearlyEqual(Result.LiftN, Baseline.LiftN, Tol * FMath::Max(1.0, FMath::Abs(Baseline.LiftN)))
						&& FMath::IsNearlyEqual(Result.InducedDragN, Baseline.InducedDragN,
							Tol * FMath::Max(1.0, FMath::Abs(Baseline.InducedDragN))));
					TestTrue(*FString::Printf(TEXT("%s: torque and centre of pressure match Earth baseline"), *Context),
						NearlyEqualScaled(Result.TorqueLocalNm, Baseline.TorqueLocalNm, Tol)
						&& NearlyEqualScaled(Result.CenterOfPressureLocalM, Baseline.CenterOfPressureLocalM, Tol));
				}
			}
		}
	}

	// B. Density linearity at fixed temperature and velocity.
	{
		const FCosmBodyInfo Earth = MakeValidationAirBody(1.225, 8434.425364, 288.15, 100000.0);
		const FCosmAirSample Air = Earth.SampleAir(0.0);
		FCosmAeroFlow Flow;
		Flow.DensityKgM3 = Air.DensityKgM3;
		Flow.SoundSpeedMps = Air.SoundSpeedMps;
		Flow.VelocityMps = Directions[0] * 250.0;
		Flow.CenterM = FVector(0.0, 0.0, -0.5);
		const FCosmAeroResult Base = CosmVesselAero::SolveParts(Parts, Flow);
		Flow.DensityKgM3 *= 3.0;
		const FCosmAeroResult Triple = CosmVesselAero::SolveParts(Parts, Flow);
		TestTrue(TEXT("Tripling density triples loads, torque and dynamic pressure at fixed Mach"),
			FMath::IsNearlyEqual(Triple.DragN, 3.0 * Base.DragN, 1.0e-9 * Triple.DragN)
			&& FMath::IsNearlyEqual(Triple.LiftN, 3.0 * Base.LiftN, 1.0e-9 * Triple.LiftN)
			&& NearlyEqualScaled(Triple.TorqueLocalNm, Base.TorqueLocalNm * 3.0, 1.0e-9)
			&& FMath::IsNearlyEqual(Triple.DynamicPressurePa, 3.0 * Base.DynamicPressurePa, 1.0e-9)
			&& FMath::IsNearlyEqual(Triple.Mach, Base.Mach, 1.0e-12));
	}

	// C. Temperature changes sound speed and therefore Mach at fixed rho and V.
	{
		const FCosmBodyInfo Cold = MakeValidationAirBody(1.225, 8434.425364, 243.15, 100000.0);
		const FCosmBodyInfo Hot = MakeValidationAirBody(1.225, 8434.425364, 330.0, 100000.0);
		const double ColdSound = Cold.SampleAir(0.0).SoundSpeedMps;
		FCosmAeroFlow Flow;
		Flow.DensityKgM3 = 1.0;
		Flow.SoundSpeedMps = ColdSound;
		Flow.VelocityMps = FVector(0.0, 0.0, 1.05 * ColdSound); // Mach 1.05 in cold air
		const FCosmAeroResult ColdResult = CosmVesselAero::SolveParts(Parts, Flow);
		Flow.SoundSpeedMps = Hot.SampleAir(0.0).SoundSpeedMps;
		const FCosmAeroResult HotResult = CosmVesselAero::SolveParts(Parts, Flow);
		TestTrue(TEXT("Same rho and V: warmer air lowers Mach below the transonic peak"),
			HotResult.Mach < ColdResult.Mach && ColdResult.DragN > HotResult.DragN
			&& ColdResult.DynamicPressurePa == HotResult.DynamicPressurePa);
	}

	// D. Vacuum, above-top and zero-speed boundaries.
	{
		const FCosmBodyInfo Earth = MakeValidationAirBody(1.225, 8434.425364, 288.15, 100000.0);
		const FCosmAirSample VacuumAir = Earth.SampleAir(110000.0);
		FCosmAeroFlow Flow;
		Flow.DensityKgM3 = VacuumAir.DensityKgM3;
		Flow.SoundSpeedMps = VacuumAir.SoundSpeedMps;
		Flow.VelocityMps = FVector(0.0, 0.0, 1000.0);
		const FCosmAeroResult Vacuum = CosmVesselAero::SolveParts(Parts, Flow);
		TestTrue(TEXT("Above the atmosphere top produces no aero loads"),
			Vacuum.DragN == 0.0 && Vacuum.LiftN == 0.0 && Vacuum.TorqueLocalNm.IsZero() && Vacuum.LoadN == 0.0);
		Flow.DensityKgM3 = Earth.SampleAir(0.0).DensityKgM3;
		Flow.SoundSpeedMps = Earth.SampleAir(0.0).SoundSpeedMps;
		Flow.VelocityMps = FVector::ZeroVector;
		const FCosmAeroResult Zero = CosmVesselAero::SolveParts(Parts, Flow);
		TestTrue(TEXT("Zero airspeed produces no aero loads"),
			Zero.DragN == 0.0 && Zero.LiftN == 0.0 && Zero.TorqueLocalNm.IsZero());
	}

	// E. Earth-like altitude sweep: isothermal layer keeps normalized drag at fixed V
	// (same Mach), while sea-level temperature changes it (Mach changes).
	{
		const FCosmBodyInfo Earth = MakeValidationAirBody(1.225, 8434.425364, 288.15, 100000.0);
		const FCosmAirSample Low = Earth.SampleAir(12000.0);
		const FCosmAirSample High = Earth.SampleAir(16000.0);
		const FCosmAirSample Sea = Earth.SampleAir(0.0);
		TestTrue(TEXT("Earth-like 12-16 km sits in the isothermal layer"),
			FMath::IsNearlyEqual(Low.TemperatureK, High.TemperatureK, 1.0e-9));
		auto NormalizedDrag = [&](const FCosmAirSample& Air, FCosmAeroResult& Out)
		{
			FCosmAeroFlow Flow;
			Flow.DensityKgM3 = Air.DensityKgM3;
			Flow.SoundSpeedMps = Air.SoundSpeedMps;
			Flow.VelocityMps = FVector(0.0, 0.0, 500.0);
			Out = CosmVesselAero::SolveParts(Parts, Flow);
			return Out.DragN / Out.DynamicPressurePa;
		};
		FCosmAeroResult LowResult, HighResult, SeaResult;
		const double LowCd = NormalizedDrag(Low, LowResult);
		const double HighCd = NormalizedDrag(High, HighResult);
		const double SeaCd = NormalizedDrag(Sea, SeaResult);
		TestTrue(TEXT("Isothermal layer: normalized drag depends only on Mach"),
			FMath::IsNearlyEqual(LowCd, HighCd, 1.0e-9 * LowCd));
		TestTrue(TEXT("Isothermal layer: raw drag tracks density"),
			FMath::IsNearlyEqual(LowResult.DragN / HighResult.DragN, Low.DensityKgM3 / High.DensityKgM3, 1.0e-9));
		TestTrue(TEXT("Sea-level temperature changes normalized drag through Mach"),
			FMath::Abs(SeaCd - LowCd) > 0.01 * LowCd);
	}

	// F. Force cap scales all loads consistently for the same Mach and q in two atmospheres.
	{
		const double TargetMach = 2.0;
		const double TargetQ = 50000.0;
		const double CapN = 1000.0;
		FCosmAeroResult Capped[2];
		for (int32 Index = 0; Index < 2; ++Index)
		{
			const FCosmAirSample& Air = Airs[Index == 0 ? 0 : 5]; // Earth-like sea level vs Mars-like
			const double Speed = TargetMach * Air.SoundSpeedMps;
			FCosmAeroFlow Flow;
			Flow.DensityKgM3 = 2.0 * TargetQ / (Speed * Speed);
			Flow.SoundSpeedMps = Air.SoundSpeedMps;
			Flow.VelocityMps = Directions[0] * Speed;
			Flow.CenterM = FVector(0.0, 0.0, -0.5);
			Flow.MaxForceN = CapN;
			Capped[Index] = CosmVesselAero::SolveParts(Parts, Flow);
		}
		TestTrue(TEXT("12 g cap yields identical capped loads across atmospheres"),
			FMath::IsNearlyEqual(FMath::Sqrt(Capped[0].DragN * Capped[0].DragN + Capped[0].LiftN * Capped[0].LiftN),
				CapN, 1.0e-6)
			&& FMath::IsNearlyEqual(Capped[0].DragN, Capped[1].DragN, 1.0e-9 * FMath::Max(1.0, Capped[0].DragN))
			&& FMath::IsNearlyEqual(Capped[0].LiftN, Capped[1].LiftN, 1.0e-9 * FMath::Max(1.0, Capped[0].LiftN))
			&& NearlyEqualScaled(Capped[0].TorqueLocalNm, Capped[1].TorqueLocalNm, 1.0e-9));
	}
	return true;
}

// Records the current production coefficients against the experimental references
// collected in Docs/Design/AERO_VALIDATION.md. The assertions freeze today's baseline
// (the model is intentionally unchanged in this round); the logged gaps become the
// acceptance targets of the next model-change round.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAeroValidationReferenceBaselineTest,
	"CosmFoundry.AeroValidation.ReferenceBaseline",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmAeroValidationReferenceBaselineTest::RunTest(const FString&)
{
	const TArray<FCosmAeroPart> Sphere = BuildSingleShapeParts(ECosmPartShape::Sphere, FVector(1.0, 1.0, 1.0));
	const TArray<FCosmAeroPart> Cone = BuildSingleShapeParts(ECosmPartShape::Cone, FVector(1.0, 1.0, 2.0));
	const TArray<FCosmAeroPart> Cube = BuildSingleShapeParts(ECosmPartShape::Cube, FVector(1.0, 1.0, 1.0));
	const TArray<FCosmAeroPart> Shield = BuildSingleShapeParts(ECosmPartShape::Cylinder,
		FVector(1.8, 1.8, 0.5), true);
	if (!TestTrue(TEXT("Production shape parts build with calibrated coefficients"),
		Sphere.Num() == 1 && FMath::IsNearlyEqual(Sphere[0].AxialCd, 0.45, 1.0e-9)
		&& Cone.Num() == 1 && FMath::IsNearlyEqual(Cone[0].AxialCd, 0.24, 1.0e-9)
		&& FMath::IsNearlyEqual(Cone[0].ReverseCd, 0.92, 1.0e-9)
		&& Cube.Num() == 1 && FMath::IsNearlyEqual(Cube[0].AxialCd, 0.85, 1.0e-9)
		&& Shield.Num() == 1 && FMath::IsNearlyEqual(Shield[0].ReverseCd, 1.28, 1.0e-9)))
	{
		return false;
	}

	const double Machs[] = {0.3, 0.8, 1.05, 2.0, 3.0, 5.0};
	for (const double Mach : Machs)
	{
		const FAxialCd SphereCd = AxialEffectiveCd(Sphere, Mach, false);
		const FAxialCd ConeForward = AxialEffectiveCd(Cone, Mach, false);
		const FAxialCd ConeReverse = AxialEffectiveCd(Cone, Mach, true);
		const FAxialCd CubeCd = AxialEffectiveCd(Cube, Mach, false);
		const FAxialCd ShieldCd = AxialEffectiveCd(Shield, Mach, true);
		AddInfo(FString::Printf(
			TEXT("Baseline M=%.2f | Sphere=%.4f (TN D-8120 high-Re CD,C M0.1-2.0 + TN D-5600 Fig.6 M2.3-10.5)"),
			Mach, SphereCd.Total));
		AddInfo(FString::Printf(
			TEXT("Baseline M=%.2f | Cone fwd total=%.4f (forebody TN D-3088=%.4f + base=%.4f) rev=%.4f (single 1x1x2 cone half-angle 14.04 deg)"),
			Mach, ConeForward.Total, ConeForward.Forebody, ConeForward.Base, ConeReverse.Total));
		AddInfo(FString::Printf(
			TEXT("Baseline M=%.2f | Cube=%.4f (Holmes 2004 subsonic 1.16, IOP 2020 M0.8-3.8 face area, Rees 2021 M5 1.62) | Shield rev=%.4f (Apollo CM TN D-3890 + Table III)"),
			Mach, CubeCd.Total, ShieldCd.Total));
		// Current baseline snapshot: cone lookup + base-drag split, sphere/cube
		// published Cd(M) tables; shield/shape gaps remain documented in AERO_VALIDATION.md.
		if (FMath::IsNearlyEqual(Mach, 2.0, 1.0e-12))
		{
			TestTrue(TEXT("Baseline: sphere M=2 effective Cd is 0.94 (TN D-8120 continuum)"), FMath::IsNearlyEqual(SphereCd.Total, 0.94, 1.0e-3));
			TestTrue(TEXT("Baseline: 14.04 deg cone M=2 forebody Cd is 0.1936 and base 0.122 (total 0.3156)"),
				FMath::IsNearlyEqual(ConeForward.Forebody, 0.1936, 2.0e-3) && FMath::IsNearlyEqual(ConeForward.Base, 0.122, 1.0e-3)
				&& FMath::IsNearlyEqual(ConeForward.Total, 0.3156, 2.0e-3));
			TestTrue(TEXT("Baseline: cone reverse M=2 effective Cd is 0.9224"), FMath::IsNearlyEqual(ConeReverse.Total, 0.9224, 1.0e-3));
			TestTrue(TEXT("Baseline: cube M=2 effective Cd is 2.24 (IOP 2020 face-area peak)"), FMath::IsNearlyEqual(CubeCd.Total, 2.24, 1.0e-3));
			TestTrue(TEXT("Baseline: shield reverse M=2 effective Cd is 1.47 (Apollo CM Table III 1.466)"), FMath::IsNearlyEqual(ShieldCd.Total, 1.47, 2.0e-3));
		}
		if (FMath::IsNearlyEqual(Mach, 5.0, 1.0e-12))
		{
			TestTrue(TEXT("Baseline: sphere M=5 effective Cd is 0.8934 (TN D-5600 Fig.6)"), FMath::IsNearlyEqual(SphereCd.Total, 0.8934, 1.0e-3));
			TestTrue(TEXT("Baseline: cone M=5 forebody 0.1682 + base 0.041 = 0.2092"),
				FMath::IsNearlyEqual(ConeForward.Forebody, 0.1682, 2.0e-3) && FMath::IsNearlyEqual(ConeForward.Base, 0.041, 1.0e-3)
				&& FMath::IsNearlyEqual(ConeForward.Total, 0.2092, 2.0e-3));
			TestTrue(TEXT("Baseline: cube M=5 effective Cd is 1.62 (Rees 2021 CFD)"), FMath::IsNearlyEqual(CubeCd.Total, 1.62, 1.0e-3));
			TestTrue(TEXT("Baseline: shield reverse M=5 effective Cd is 1.46 (Apollo CM TN D-3890/Table III)"), FMath::IsNearlyEqual(ShieldCd.Total, 1.46, 2.0e-3));
		}
	}
	return true;
}

// Locks the shipped Foundry-1 atmosphere to the Earth-like USSA76 calibration:
// climate base temperature 22 C stays untouched, atmosphereTemperature 15 C overrides
// the sea-level air temperature (288.15 K), sea level 1200 m, datum anchor density
// compensated for the 1200 m sea-level offset, H = R*T0/g0 = 8434.43 m. Verifies the
// loaded stock config through the real system loader and SampleAir.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAeroValidationFoundryAtmosphereConfigTest,
	"CosmFoundry.AeroValidation.FoundryAtmosphereConfig",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmAeroValidationFoundryAtmosphereConfigTest::RunTest(const FString&)
{
	FCosmPlanetLabDocument Doc;
	FString Error;
	const FString Path = FPaths::ProjectConfigDir() / TEXT("CosmSystem.json");
	if (!TestTrue(TEXT("Stock system opens for Foundry-1"), Doc.Open(Path, TEXT("Foundry-1"), Error)))
	{
		return false;
	}
	const UPlanetDefinition* Source = Doc.Source.Get();
	if (!TestTrue(TEXT("Foundry-1 planet definition loaded"), Source != nullptr))
	{
		return false;
	}
	const FCosmAtmosphereParams& Atmo = Source->Atmosphere;
	TestTrue(TEXT("Foundry-1 has an atmosphere"), Atmo.bHasAtmosphere);
	TestTrue(TEXT("Foundry-1 climate base temperature preserved (22 C)"),
		FMath::IsNearlyEqual(Source->BaseTemperatureC, 22.0, 1.0e-9));
	TestTrue(TEXT("Foundry-1 atmosphere sea-level temperature override is 15 C"),
		Atmo.bOverrideSeaLevelTemperature && FMath::IsNearlyEqual(Atmo.SeaLevelTemperatureC, 15.0, 1.0e-9));
	TestTrue(TEXT("Foundry-1 sea level 1200 m preserved"),
		FMath::IsNearlyEqual(Source->SeaLevelMeters, 1200.0, 1.0e-9));
	TestTrue(TEXT("Foundry-1 atmosphere top 100 km preserved"),
		FMath::IsNearlyEqual(Atmo.TopAltitudeMeters, 100000.0, 1.0e-9));
	TestTrue(TEXT("Foundry-1 Earth-like scale height R*T0/g0"),
		FMath::IsNearlyEqual(Atmo.ScaleHeightMeters, 8434.43, 1.0e-6));
	TestTrue(TEXT("Foundry-1 datum density compensated for the 1200 m sea-level offset"),
		FMath::IsNearlyEqual(Atmo.SeaLevelDensity, 1.41229, 1.0e-5));

	FCosmBodyInfo Body;
	Body.AtmosphereTopM = Atmo.TopAltitudeMeters;
	Body.AtmosphereDensityKgM3 = Atmo.SeaLevelDensity;
	Body.AtmosphereScaleHeightM = Atmo.ScaleHeightMeters;
	Body.SeaLevelM = Source->SeaLevelMeters;
	Body.SeaTemperatureK = (Atmo.bOverrideSeaLevelTemperature ? Atmo.SeaLevelTemperatureC : Source->BaseTemperatureC) + 273.15;

	const double SeaM = Source->SeaLevelMeters;
	const FCosmAirSample Sea = Body.SampleAir(SeaM);
	TestTrue(TEXT("Foundry-1 sea-level density is Earth-like 1.225 kg/m3"),
		FMath::IsNearlyEqual(Sea.DensityKgM3, 1.225, 2.0e-5));
	TestTrue(TEXT("Foundry-1 sea-level pressure is ~101.3 kPa"),
		FMath::IsNearlyEqual(Sea.PressurePa, 101324.0, 100.0));
	TestTrue(TEXT("Foundry-1 sea-level temperature is 288.15 K"),
		FMath::IsNearlyEqual(Sea.TemperatureK, 288.15, 1.0e-9));
	TestTrue(TEXT("Foundry-1 sea-level sound speed is ~340.29 m/s"),
		FMath::IsNearlyEqual(Sea.SoundSpeedMps, 340.294, 0.05));

	// Same calibration the USSA76 test validates for an Earth-like body at sea level 0.
	FCosmBodyInfo EarthLike;
	EarthLike.AtmosphereTopM = 100000.0;
	EarthLike.AtmosphereDensityKgM3 = 1.225;
	EarthLike.AtmosphereScaleHeightM = 8434.425364;
	EarthLike.SeaLevelM = 0.0;
	EarthLike.SeaTemperatureK = 288.15;
	for (const double HeightAglM : {0.0, 5000.0, 10000.0, 11000.0, 20000.0, 30000.0, 50000.0, 70000.0, 80000.0})
	{
		const FCosmAirSample ConfigAir = Body.SampleAir(SeaM + HeightAglM);
		const FCosmAirSample EarthAir = EarthLike.SampleAir(HeightAglM);
		const FString Context = FString::Printf(TEXT("Foundry-1 %.0f m above sea level"), HeightAglM);
		TestTrue(*FString::Printf(TEXT("%s: temperature matches Earth-like calibration"), *Context),
			FMath::IsNearlyEqual(ConfigAir.TemperatureK, EarthAir.TemperatureK, 2.0e-5 * EarthAir.TemperatureK));
		TestTrue(*FString::Printf(TEXT("%s: density matches Earth-like calibration"), *Context),
			FMath::IsNearlyEqual(ConfigAir.DensityKgM3, EarthAir.DensityKgM3, 2.0e-5 * EarthAir.DensityKgM3));
		TestTrue(*FString::Printf(TEXT("%s: pressure matches Earth-like calibration"), *Context),
			FMath::IsNearlyEqual(ConfigAir.PressurePa, EarthAir.PressurePa, 2.0e-5 * EarthAir.PressurePa));
		TestTrue(*FString::Printf(TEXT("%s: sound speed matches Earth-like calibration"), *Context),
			FMath::IsNearlyEqual(ConfigAir.SoundSpeedMps, EarthAir.SoundSpeedMps, 1.0e-5 * EarthAir.SoundSpeedMps));
	}
	return true;
}

#endif
