// Recovery consumers (handoff 2026-12-13, S6a).
//
// Parachutes, landing legs and heat shields used to be catalog flags with no
// reader. This test pins the pure recovery math and that a vessel actually
// caches the canopy area, leg count and shield coverage from its active parts.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmRecovery.h"
#include "CosmThermalEnvironment.h"
#include "CosmVesselActor.h"
#include "CosmVesselPartCatalog.h"
#include "CosmVesselTypes.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"

namespace
{
	constexpr EAutomationTestFlags RecoveryTestFlags =
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmGearSurfaceTest, "CosmFoundry.Vessel.GearSurface", RecoveryTestFlags)
bool FCosmGearSurfaceTest::RunTest(const FString& Parameters)
{
	const TArray<FVector> Tips = {FVector(-1,0,-1), FVector(1,0,-1)};
	const FVector Slope = FVector(0.6,0,0.8);
	const FVector Spin(0,0,1);
	TArray<CosmRecovery::FGearSupport> Supports = {
		{Slope, FVector(0,1,0), 0.10}, {FVector::UpVector, FVector(0,-1,0), -0.1}};
	auto Solve = [&]()
	{
		return CosmRecovery::SolveGear(Tips, FVector::ZeroVector, FVector::UpVector, 0.0,
			FVector::ZeroVector, Spin, 1000.0, 1.0 / 120.0, Supports);
	};
	const auto Edge = Solve();
	TestEqual(TEXT("Only the uphill foot bears load"), Edge.Contacts, 1);
	TestTrue(TEXT("Outside foot unsupported"), Edge.Feet[1].ForceN.IsZero());
	TestTrue(TEXT("No friction when co-rotating"), Edge.ForceN.Equals(Slope * Edge.NormalForceN, 1e-6));
	TestTrue(TEXT("Moment uses the loaded tip"), Edge.TorqueNm.Equals(Tips[0] ^ Edge.ForceN, 1e-6));
	Supports[1].DepthM = 0.05;
	Supports[0].RelativeVelocityMps -= Slope * 2.0;
	Supports[1].RelativeVelocityMps += FVector(0,10,-1.8);
	const auto Both = Solve();
	TestEqual(TEXT("Second foot settles"), Both.Contacts, 2);
	TestEqual(TEXT("Closing speeds compared in each foot's normal"), Both.ImpactFoot, 0);
	TestTrue(TEXT("Slip opposed within friction cone"), Both.Feet[1].ForceN.Y < 0.0
		&& -Both.Feet[1].ForceN.Y <= 0.8 * Both.Feet[1].ForceN.Z + 1e-6);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmGearPerFootTest,
	"CosmFoundry.Vessel.GearPerFootLoads",
	RecoveryTestFlags)

bool FCosmGearPerFootTest::RunTest(const FString& Parameters)
{
	// Four symmetric feet on one plane must each carry a quarter of the load and
	// report their own contact point, so a load can be traced back to a part.
	const FVector Up(0.0, 0.0, 1.0);
	TArray<FVector> Tips;
	Tips.Add(FVector(1.0, 1.0, -0.2));
	Tips.Add(FVector(1.0, -1.0, -0.2));
	Tips.Add(FVector(-1.0, 1.0, -0.2));
	Tips.Add(FVector(-1.0, -1.0, -0.2));
	const CosmRecovery::FGearReaction Reaction = CosmRecovery::SolveGear(
		Tips, FVector::ZeroVector, Up, 0.0, FVector(0.0, 0.0, -2.0),
		FVector::ZeroVector, 4000.0, 1.0 / 120.0);

	TestEqual(TEXT("One entry per foot"), Reaction.Feet.Num(), Tips.Num());
	TestEqual(TEXT("All four feet contact"), Reaction.Contacts, 4);
	double SumZ = 0.0;
	for (const CosmRecovery::FGearFootContact& Foot : Reaction.Feet)
	{
		TestTrue(TEXT("Every foot reports contact"), Foot.bContact);
		TestTrue(TEXT("Every foot carries load"), Foot.ForceN.Z > 0.0);
		SumZ += Foot.ForceN.Z;
	}
	TestEqual(TEXT("Per-foot forces add up to the aggregate"), SumZ, Reaction.ForceN.Z, 1.e-6);
	const double ExpectedShare = Reaction.ForceN.Z / 4.0;
	for (const CosmRecovery::FGearFootContact& Foot : Reaction.Feet)
	{
		TestEqual(TEXT("Symmetric feet share the load equally"), Foot.ForceN.Z, ExpectedShare, 1.e-6);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmRecoveryMathTest,
	"CosmFoundry.Vessel.RecoveryMath",
	RecoveryTestFlags)

bool FCosmRecoveryMathTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	TestTrue(TEXT("A low fast descent opens the chute"),
		CosmRecovery::ShouldDeployParachutes(1000.0, -20.0, 10000.0));
	TestFalse(TEXT("A high descent keeps the chute packed"),
		CosmRecovery::ShouldDeployParachutes(5000.0, -20.0, 500.0));
	TestFalse(TEXT("Climbing never opens the chute"),
		CosmRecovery::ShouldDeployParachutes(1000.0, 20.0, 10000.0));
	TestFalse(TEXT("Excessive dynamic pressure tears the canopy"),
		CosmRecovery::ShouldDeployParachutes(1000.0, -20.0, 60000.0));

	const double DragN = CosmRecovery::ChuteDragN(1.225, 50.0, 250.0);
	AddInfo(FString::Printf(TEXT("Chute drag at 50 m/s, 250 m2: %.1f N"), DragN));
	TestTrue(TEXT("Chute drag matches 0.5 rho v^2 A Cd"),
		FMath::IsNearlyEqual(DragN, 0.5 * 1.225 * 2500.0 * 250.0 * 1.2, 1.0e-6));
	TestTrue(TEXT("A stationary canopy makes no force"),
		FMath::IsNearlyZero(CosmRecovery::ChuteDragN(1.225, 0.0, 250.0)));

	TestTrue(TEXT("A bare hull keeps the full heat load"), FMath::IsNearlyEqual(CosmRecovery::HeatFluxScale(0.0), 1.0));
	TestTrue(TEXT("A full shield removes 65 percent of the heat"),
		FMath::IsNearlyEqual(CosmRecovery::HeatFluxScale(1.0), 0.35));
	TestTrue(TEXT("Coverage clamps above one"), FMath::IsNearlyEqual(CosmRecovery::HeatFluxScale(2.0), 0.35));

	TestTrue(TEXT("Gear softens the spring and stiffens the damper"),
		FMath::IsNearlyEqual(CosmRecovery::LegSpringScale(true), 0.45)
		&& FMath::IsNearlyEqual(CosmRecovery::LegDampingScale(true), 1.35));
	TestTrue(TEXT("A hull without gear keeps the stock contact"),
		FMath::IsNearlyEqual(CosmRecovery::LegSpringScale(false), 1.0)
		&& FMath::IsNearlyEqual(CosmRecovery::LegDampingScale(false), 1.0));

	// Two-stage canopy: the drogue opens high and slow, the main waits for both
	// a lower altitude and the drogue to settle.
	using CosmRecovery::ECosmChutePhase;
	TestTrue(TEXT("High descent arms the drogue"),
		CosmRecovery::NextChutePhase(ECosmChutePhase::Stowed, 2500.0, -60.0, 5000.0, 0.0)
		== ECosmChutePhase::Drogue);
	TestTrue(TEXT("A drogue that just opened holds the main off"),
		CosmRecovery::NextChutePhase(ECosmChutePhase::Drogue, 600.0, -40.0, 5000.0, 0.3)
		== ECosmChutePhase::Drogue);
	TestTrue(TEXT("The main follows once the drogue settled and the hull is low"),
		CosmRecovery::NextChutePhase(ECosmChutePhase::Drogue, 600.0, -40.0, 5000.0, 1.0)
		== ECosmChutePhase::Main);
	TestTrue(TEXT("The main does not open above its gate"),
		CosmRecovery::NextChutePhase(ECosmChutePhase::Drogue, 1800.0, -40.0, 5000.0, 5.0)
		== ECosmChutePhase::Drogue);
	TestTrue(TEXT("Destructive pressure keeps the canopy packed"),
		CosmRecovery::NextChutePhase(ECosmChutePhase::Stowed, 1000.0, -60.0, 60000.0, 0.0)
		== ECosmChutePhase::Stowed);
	TestTrue(TEXT("The drogue holds 18 percent of the rated area"),
		FMath::IsNearlyEqual(CosmRecovery::ChuteAreaM2(ECosmChutePhase::Drogue, 250.0, 10.0), 45.0, 1.0e-6));
	TestTrue(TEXT("Inflation ramps the canopy in"),
		CosmRecovery::ChuteAreaM2(ECosmChutePhase::Drogue, 250.0, 0.0) < 1.0e-6
		&& CosmRecovery::ChuteAreaM2(ECosmChutePhase::Drogue, 250.0, 0.75) < 45.0);
	TestTrue(TEXT("The main adds to the drogue instead of replacing it"),
		FMath::IsNearlyEqual(CosmRecovery::ChuteAreaM2(ECosmChutePhase::Main, 250.0, 10.0), 250.0, 1.0e-6));
	TestTrue(TEXT("A stowed canopy has no area"),
		FMath::IsNearlyEqual(CosmRecovery::ChuteAreaM2(ECosmChutePhase::Stowed, 250.0, 10.0), 0.0));

	// Snapping open pulls harder than the settled canopy: the shock peaks
	// halfway through inflation and is gone once the canopy is full.
	TestTrue(TEXT("No shock before inflation starts"),
		FMath::IsNearlyEqual(CosmRecovery::ChuteOpeningFactor(0.0), 1.0));
	TestTrue(TEXT("The shock peaks mid-inflation"),
		FMath::IsNearlyEqual(CosmRecovery::ChuteOpeningFactor(0.5 * CosmRecovery::ChuteInflationSec),
			1.0 + CosmRecovery::ChuteOpeningPeakFraction, 1.0e-9));
	TestTrue(TEXT("The shock is gone once the canopy is full"),
		FMath::IsNearlyEqual(CosmRecovery::ChuteOpeningFactor(CosmRecovery::ChuteInflationSec), 1.0));
	TestTrue(TEXT("The shock decays symmetrically around the peak"),
		FMath::IsNearlyEqual(
			CosmRecovery::ChuteOpeningFactor(0.25 * CosmRecovery::ChuteInflationSec),
			CosmRecovery::ChuteOpeningFactor(0.75 * CosmRecovery::ChuteInflationSec), 1.0e-9));

	// One leg is a spring with a stroke: no force until it compresses, more
	// force as it does, a hard stop at the stroke, and never a pull.
	TestTrue(TEXT("An uncompressed leg carries nothing"),
		CosmRecovery::LegContactAccelMps2(0.0, 0.0, CosmRecovery::LegStrokeM, 60.0, 15.0) == 0.0);
	TestTrue(TEXT("Compression produces a push"),
		CosmRecovery::LegContactAccelMps2(0.1, 0.0, CosmRecovery::LegStrokeM, 60.0, 15.0) > 0.0);
	TestTrue(TEXT("Compression damping opposes inward motion"),
		CosmRecovery::LegContactAccelMps2(0.1, 2.0, CosmRecovery::LegStrokeM, 60.0, 15.0)
		> CosmRecovery::LegContactAccelMps2(0.1, 0.0, CosmRecovery::LegStrokeM, 60.0, 15.0));
	TestTrue(TEXT("The stop stiffens after the stroke"),
		CosmRecovery::LegContactAccelMps2(0.7, 0, 0.6, 60, 15)
		> CosmRecovery::LegContactAccelMps2(0.6, 0, 0.6, 60, 15) + 6.0);
	const TArray<FVector> Feet = {{1,1,-2},{1,-1,-2},{-1,1,-2},{-1,-1,-2}};
	auto Solve = [&](FVector Up, double Height, FVector Velocity, FVector Spin)
	{
		return CosmRecovery::SolveGear(Feet, FVector(0,0,1), Up, Height, Velocity, Spin, 1000.0, 1.0/120.0);
	};
	const auto Flat = Solve(FVector::UpVector, 1.8, FVector::ZeroVector, FVector::ZeroVector);
	TestEqual(TEXT("Four legs in contact"), Flat.Contacts, 4);
	TestTrue(TEXT("Symmetric support balances torque"), Flat.TorqueNm.IsNearlyZero());
	TestEqual(TEXT("Spring force uses only the actual compression"), Flat.ForceN.Z, 5400.0, 1.e-6);
	const auto Slope = Solve(FVector(0.2,0.2,1).GetSafeNormal(), 2.0, FVector::ZeroVector, FVector::ZeroVector);
	TestEqual(TEXT("Only the downhill corner touches"), Slope.Contacts, 1);
	TestTrue(TEXT("Offset reaction uses mass-centred lever"),
		Slope.TorqueNm.Equals(FVector::CrossProduct(FVector(-1,-1,-3), Slope.ForceN), 1.e-6));
	const auto Spin = Solve(FVector::UpVector, 1.8, FVector::ZeroVector, FVector(0,0.2,0));
	TestTrue(TEXT("Rotation is damped"), Spin.TorqueNm.Y < 0);
	const auto Sliding = Solve(FVector::UpVector, 1.8, FVector(30,0,0), FVector::ZeroVector);
	TestEqual(TEXT("Sliding reaction capped by normal force"), Sliding.ForceN.X, -0.8 * Sliding.ForceN.Z, 1.e-5);
	TestTrue(TEXT("Airborne feet do not react"), Solve(FVector::UpVector, 2.1, FVector(0,0,-1), FVector::ZeroVector).ForceN.IsZero());
	TestTrue(TEXT("A leg never pulls the hull down"),
		CosmRecovery::LegContactAccelMps2(0.1, -100.0, CosmRecovery::LegStrokeM, 60.0, 15.0) == 0.0);

	// Integrate the same drop at two solver rates and compare the impulse
	// and suspension travel, not just the final supported weight.
	auto Drop = [&Feet](int32 Hz)
	{
		const double Dt = 1.0 / Hz;
		double Height = 2.0, Speed = -1.0, PeakM = 0.0, ImpulseNs = 0.0;
		for (int32 Step = 0; Step < 4 * Hz; ++Step)
		{
			const auto Reaction = CosmRecovery::SolveGear(Feet, FVector::ZeroVector, FVector::UpVector,
				Height, FVector(0,0,Speed), FVector::ZeroVector, 1000.0, Dt);
			ImpulseNs += Reaction.ForceN.Z * Dt;
			Speed += (Reaction.ForceN.Z / 1000.0 - 9.81) * Dt;
			Height += Speed * Dt;
			PeakM = FMath::Max(PeakM, 2.0 - Height);
		}
		return FVector2D(PeakM, ImpulseNs);
	};
	const FVector2D Coarse = Drop(120), Fine = Drop(240);
	TestTrue(TEXT("Peak compression converges"), Fine.X > 0 && FMath::Abs(Coarse.X - Fine.X) < 0.02 * Fine.X);
	TestTrue(TEXT("Normal impulse converges"), FMath::Abs(Coarse.Y - Fine.Y) < 0.02 * Fine.Y);
	TestEqual(TEXT("Normal impulse balances weight plus initial descent momentum"), Fine.Y, 40240.0, 5.0);

	// Ablation only starts above the flux threshold, then scales with it.
	TestTrue(TEXT("A cold shield does not ablate"),
		CosmRecovery::AblationFractionPerSec(1.0e6) == 0.0);
	TestTrue(TEXT("Flux above the threshold erodes the shield"),
		CosmRecovery::AblationFractionPerSec(3.0e6) > 0.0);
	TestTrue(TEXT("Twice the excess flux burns twice as fast"),
		FMath::IsNearlyEqual(
			CosmRecovery::AblationFractionPerSec(6.0e6),
			2.0 * CosmRecovery::AblationFractionPerSec(4.0e6), 1.0e-12));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmRecoveryCatalogTest,
	"CosmFoundry.Part.W2Recovery",
	RecoveryTestFlags)

bool FCosmRecoveryCatalogTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	UObject* Outer = GetTransientPackage();
	struct FChuteExpect { const TCHAR* Id; double AreaM2; };
	const FChuteExpect Chutes[] = {
		{TEXT("parachute_s"), 250.0},
		{TEXT("parachute_l"), 3500.0},
		{TEXT("parachute_xl"), 6000.0}
	};
	for (const FChuteExpect& Expected : Chutes)
	{
		const UPartDefinition* Chute = CosmPartCatalog::CreatePart(Outer, FName(Expected.Id));
		TestTrue(*FString::Printf(TEXT("%s is a rated canopy"), Expected.Id),
			Chute && Chute->bParachute
			&& FMath::IsNearlyEqual(Chute->ParachuteDragAreaM2, Expected.AreaM2));
	}

	struct FLegExpect { const TCHAR* Id; double ToleranceMps; };
	const FLegExpect Legs[] = {
		{TEXT("landing_leg_m"), 18.0},
		{TEXT("landing_leg_xl"), 22.0}
	};
	for (const FLegExpect& Expected : Legs)
	{
		const UPartDefinition* Leg = CosmPartCatalog::CreatePart(Outer, FName(Expected.Id));
		TestTrue(*FString::Printf(TEXT("%s carries a landing tolerance"), Expected.Id),
			Leg && Leg->bLandingLeg
			&& FMath::IsNearlyEqual(Leg->CrashToleranceMps, Expected.ToleranceMps));
	}

	struct FShieldExpect { const TCHAR* Id; double DiameterM; };
	const FShieldExpect Shields[] = {
		{TEXT("heat_shield_s"), 1.25},
		{TEXT("heat_shield_m"), 2.5},
		{TEXT("heat_shield_xl"), 3.75}
	};
	for (const FShieldExpect& Expected : Shields)
	{
		const UPartDefinition* Shield = CosmPartCatalog::CreatePart(Outer, FName(Expected.Id));
		TestTrue(*FString::Printf(TEXT("%s is a 2200 K shield"), Expected.Id),
			Shield && Shield->bHeatShield
			&& FMath::IsNearlyEqual(Shield->MaxTemperatureK, 2200.0)
			&& FMath::IsNearlyEqual(Shield->Physics.SizeM.X, Expected.DiameterM));
		TestFalse(*FString::Printf(TEXT("%s does not pretend to be a chute"), Expected.Id),
			Shield && Shield->bParachute);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmShieldProjectionTest, "CosmFoundry.Vessel.ShieldProjection", RecoveryTestFlags)
bool FCosmShieldProjectionTest::RunTest(const FString& Parameters)
{
	auto* Design = NewObject<UVesselDefinition>();
	Design->Parts.SetNum(2);
	Design->Parts[0].Part = CosmPartCatalog::CreatePart(Design, TEXT("pod_mk1"));
	Design->Parts[1].Part = CosmPartCatalog::CreatePart(Design, TEXT("heat_shield_m"));
	Design->Parts[0].Links.InstanceId = FGuid::NewGuid();
	Design->Parts[1].Links.InstanceId = FGuid::NewGuid();
	Design->Parts[1].Links.ParentId = Design->Parts[0].Links.InstanceId;
	FCosmAirSample Air;
	Air.TemperatureK = 250.0;
	Air.DensityKgM3 = 0.005;
	auto Pulse = [&](double OffsetM, bool bReversed, double SpentKg, const FVector& Velocity)
	{
		Design->Parts[1].RelTransform = FTransform(bReversed ? FQuat(FVector::RightVector, UE_DOUBLE_PI) : FQuat::Identity,
			FVector(100.0 * OffsetM, 0.0, -110.0));
		TArray<FCosmAeroPart> Geometry;
		CosmVesselAero::BuildParts(*Design, 0, Geometry);
		const auto Graph = CosmStructure::BuildGraph(*Design);
		FCosmVesselThermal Model;
		Model.Configure(*Design, Geometry, {}, 300.0, SpentKg);
		for (int32 I = 0; I < 100; ++I) { Model.Step(Geometry, Graph, Air, Velocity, 0.1); }
		return Model;
	};
	const FVector Velocity(0, 0, -4000.0);
	const auto Protected = Pulse(0.0, false, 0.0, Velocity);
	const auto Exposed = Pulse(3.0, false, 0.0, Velocity);
	const auto Backwards = Pulse(0.0, true, 0.0, Velocity);
	const auto Spent = Pulse(0.0, false, 350.0, Velocity);
	const auto Trailing = Pulse(0.0, false, 0.0, -Velocity);
	TestTrue(TEXT("Aligned hot face intercepts the pulse"), Protected.TotalLossKg > 0.0
		&& Protected.TemperatureK(1) > Protected.TemperatureK(0));
	TestTrue(TEXT("Offset shield leaves pod exposed"), Exposed.TemperatureK(0) > Protected.TemperatureK(0) + 100.0);
	TestTrue(TEXT("Backwards installation cannot ablate or insulate"), Backwards.TotalLossKg == 0.0
		&& Backwards.TemperatureK(0) > Protected.TemperatureK(0) + 100.0);
	TestTrue(TEXT("Spent shield loses protection without negative mass"), Spent.TotalLossKg == 350.0
		&& Spent.AblatorFraction() == 0.0 && Spent.TemperatureK(0) > Protected.TemperatureK(0) + 100.0);
	TestTrue(TEXT("A trailing disk cannot protect the leading pod"), Trailing.TotalLossKg == 0.0
		&& Trailing.TemperatureK(0) > Protected.TemperatureK(0) + 100.0);

	TArray<FCosmAeroPart> Geometry;
	CosmVesselAero::BuildParts(*Design, 0, Geometry);
	const auto Graph = CosmStructure::BuildGraph(*Design);
	const double CoatingKg = Geometry[1].DryMassKg * Design->Parts[1].Part->AblatorFraction;
	auto BurnThrough = [&](TArray<FCosmAeroPart> Order)
	{
		FCosmVesselThermal Model;
		Model.Configure(*Design, Order, {}, 300.0, CoatingKg - 0.2);
		Model.Step(Order, Graph, Air, Velocity, 1.0);
		TestEqual(TEXT("Last pulse consumes the rest of the coating"), Model.TotalLossKg, CoatingKg, 1.e-8);
		return Model.TemperatureK(0);
	};
	const double PodFirstK = BurnThrough(Geometry);
	auto ShieldFirst = Geometry;
	ShieldFirst.Swap(0, 1);
	TestEqual(TEXT("Burn-through temperature is independent of mount order"), BurnThrough(ShieldFirst), PodFirstK, 1.e-8);

	auto Cooling = Protected;
	Cooling.Step(Geometry, Graph, FCosmAirSample(), Velocity, 1.0 / 120.0);
	TestEqual(TEXT("No stale heat flux after leaving the atmosphere"), Cooling.PeakFluxWm2, 0.0);
	TestTrue(TEXT("Hot shield radiates in vacuum"), Cooling.HottestShieldK < Protected.HottestShieldK);
	const double RemainingK = Cooling.HottestShieldK;
	Cooling.Step(Geometry, Graph, Air, FVector::ZeroVector, 10.0);
	TestTrue(TEXT("A stationary shield still cools"), Cooling.HottestShieldK < RemainingK && Cooling.PeakFluxWm2 == 0.0);
	TestEqual(TEXT("Passive intervals do not consume ablator"), Cooling.TotalLossKg, Protected.TotalLossKg);

	FCosmVesselSystemsState Background;
	Background.ThermalParts = Protected.Parts();
	Background.AblatedMassKg = Protected.TotalLossKg;
	FCosmVesselThermal::Coast(Background, *Design, 0, 600.0);
	TestTrue(TEXT("Background thermal state remains valid"), Background.IsValid());
	TestTrue(TEXT("Background coast loses heat without mass loss"),
		Background.ThermalParts[1].TemperatureK < Protected.HottestShieldK
			&& Background.ThermalParts[1].AblatedKg == Protected.TotalLossKg);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmRecoveryVesselTest,
	"CosmFoundry.Vessel.RecoveryCache",
	RecoveryTestFlags)

bool FCosmRecoveryVesselTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	AVessel* Vessel = World->SpawnActor<AVessel>();
	if (!TestNotNull(TEXT("Recovery vessel"), Vessel))
	{
		return false;
	}
	UVesselDefinition* Craft = NewObject<UVesselDefinition>(Vessel);
	auto Add = [Craft](const TCHAR* Id, int32 Stage, const FVector& OffsetM)
	{
		UPartDefinition* Part = CosmPartCatalog::CreatePart(Craft, FName(Id));
		if (!Part)
		{
			return false;
		}
		FCosmVesselPartInstance& Instance = Craft->Parts.AddDefaulted_GetRef();
		Instance.Part = Part;
		Instance.Stage = Stage;
		Instance.RelTransform = FTransform(FQuat::Identity, OffsetM * 100.0, Part->GetVisualScaleM());
		return true;
	};
	bool bBuilt = Add(TEXT("tank_m_short"), 0, FVector(0.0, 0.0, 0.0));
	bBuilt &= Add(TEXT("engine_terrier"), 0, FVector(0.0, 0.0, -1.6));
	bBuilt &= Add(TEXT("heat_shield_m"), 0, FVector(0.0, 0.0, -2.4));
	bBuilt &= Add(TEXT("landing_leg_m"), 0, FVector(1.2, 0.0, -2.2));
	bBuilt &= Add(TEXT("parachute_s"), 1, FVector(0.0, 0.0, 2.0));
	bBuilt &= Add(TEXT("pod_mk1"), 1, FVector(0.0, 0.0, 3.2));
	if (!TestTrue(TEXT("The recovery fixture builds"), bBuilt))
	{
		return false;
	}
	Vessel->ApplyCraftDefinition(Craft);

	AddInfo(FString::Printf(TEXT("Recovery cache: chute %.0f m2, legs %d, shield coverage %.2f"),
		Vessel->GetParachuteAreaM2(), Vessel->GetActiveLegCount(), Vessel->GetHeatShieldCoverage()));
	TestTrue(TEXT("The canopy area comes from the installed chute"),
		FMath::IsNearlyEqual(Vessel->GetParachuteAreaM2(), 250.0));
	TestEqual(TEXT("The leg count comes from the installed gear"), Vessel->GetActiveLegCount(), 1);
	TestEqual(TEXT("Each leg contributes a contact point"), Vessel->GetLegTipsLocalM().Num(), 1);
	TestTrue(TEXT("The heat shield covers the stack cross-section"),
		Vessel->GetHeatShieldCoverage() > 0.9);
	TestFalse(TEXT("Chutes start packed"), Vessel->AreParachutesDeployed());
	TestTrue(TEXT("The first pull opens the drogue"), Vessel->DeployParachutes());
	TestTrue(TEXT("The drogue counts as a deployed canopy"), Vessel->AreParachutesDeployed());
	TestTrue(TEXT("The drogue is a fraction of the rated area"),
		Vessel->GetChutePhase() == CosmRecovery::ECosmChutePhase::Drogue
		&& Vessel->GetEffectiveParachuteAreaM2() <= 250.0 * CosmRecovery::DrogueAreaFraction + 1.0e-6);
	TestTrue(TEXT("The second pull opens the main"), Vessel->DeployParachutes());
	TestTrue(TEXT("The main reaches the rated area"),
		Vessel->GetChutePhase() == CosmRecovery::ECosmChutePhase::Main);
	TestFalse(TEXT("A third deploy is a no-op"), Vessel->DeployParachutes());

	// A hot entry burns shield material away; a cold one does not.
	const double CoverageBefore = Vessel->GetHeatShieldCoverage();
	const double MassBefore = Vessel->GetWetMassKg();
	Vessel->ApplyAblation(5.0e7, 2.0);
	TestTrue(TEXT("Ablation eats shield coverage"),
		Vessel->GetHeatShieldCoverage() < CoverageBefore);
	TestTrue(TEXT("Ablated material leaves the vessel"),
		Vessel->GetAblatedMassKg() > 0.0 && Vessel->GetWetMassKg() < MassBefore);
	const double CoverageAfterPulse = Vessel->GetHeatShieldCoverage();
	Vessel->ApplyAblation(1.0e6, 10.0);
	TestTrue(TEXT("A shield below the flux threshold stops ablating"),
		FMath::IsNearlyEqual(Vessel->GetHeatShieldCoverage(), CoverageAfterPulse, 1.0e-12));

	// Deployment survives a save/load through the systems state.
	const FCosmVesselSystemsState SavedState = Vessel->CaptureSystemsState();
	TestTrue(TEXT("The systems state records the deployed canopy"), SavedState.bParachutesDeployed);
	AVessel* Restored = World->SpawnActor<AVessel>();
	if (!TestNotNull(TEXT("Restored vessel"), Restored))
	{
		return false;
	}
	Restored->ApplyCraftDefinition(Craft);
	Restored->RestoreSystemsState(SavedState);
	TestTrue(TEXT("Restoring the systems state reopens the canopy"), Restored->AreParachutesDeployed());
	TestTrue(TEXT("Restoring keeps the ablated shield mass"), Restored->GetAblatedMassKg() > 0.0);
	TestTrue(TEXT("Restored coverage reflects the burned shield"),
		Restored->GetHeatShieldCoverage() < CoverageBefore);

	TestEqual(TEXT("Ablation is restored exactly once"), Restored->GetWetMassKg(), Vessel->GetWetMassKg(), 1.e-6);
	const auto& Masses = Restored->GetPartMassStates();
	double TotalKg = 0.0;
	for (const auto& M : Masses) { TotalKg += M.MassKg; }
	TestEqual(TEXT("Part masses sum to live wet mass"), TotalKg, Restored->GetWetMassKg(), 1.e-6);
	auto Warm = Restored->CaptureSystemsState();
	if (!TestEqual(TEXT("One thermal record per mounted part"), Warm.ThermalParts.Num(), 6)) { return false; }
	Warm.ThermalParts[2].TemperatureK = 1400.0;
	Warm.ThermalParts[4].TemperatureK = 880.0;
	Warm.ThermalParts.Swap(2, 4);
	Restored->RestoreSystemsState(Warm);
	TestEqual(TEXT("Alarm uses highest fraction, not highest K"), Restored->HeatTempK, 880.0);
	TestEqual(TEXT("Chute limit accompanies its own temperature"), Restored->GetHullMaxTemperatureK(), 900.0);
	TestEqual(TEXT("Hot shield follows mount GUID"), Restored->GetThermal().TemperatureK(2), 1400.0);
	TestEqual(TEXT("Restore is idempotent"), Restored->GetWetMassKg(), Vessel->GetWetMassKg(), 1.e-6);
	Warm.ThermalParts[4].AblatedKg = -2.0;
	TestFalse(TEXT("Negative ablation rejected"), Warm.IsValid());
	const double Cooled = FCosmVesselThermal::CoastK(1400, 26000, 0.82, 14400);
	const double Half = FCosmVesselThermal::CoastK(1400, 26000, 0.82, 7200);
	TestTrue(TEXT("Orbit cools below the old artificial floor"), Cooled < 300.0 && Cooled > 3.0);
	TestEqual(TEXT("Time warp coast does not depend on step partition"),
		FCosmVesselThermal::CoastK(Half, 26000, 0.82, 7200), Cooled, 1.e-6);

	// A craft without a canopy has no recovery authority at all.
	AVessel* Bare = World->SpawnActor<AVessel>();
	if (!TestNotNull(TEXT("Bare recovery vessel"), Bare))
	{
		return false;
	}
	UVesselDefinition* BareCraft = NewObject<UVesselDefinition>(Bare);
	UPartDefinition* BarePart = CosmPartCatalog::CreatePart(BareCraft, TEXT("pod_mk1"));
	if (!TestNotNull(TEXT("Bare craft part"), BarePart))
	{
		return false;
	}
	FCosmVesselPartInstance& BareInstance = BareCraft->Parts.AddDefaulted_GetRef();
	BareInstance.Part = BarePart;
	BareInstance.Stage = 0;
	BareInstance.RelTransform = FTransform(FQuat::Identity, FVector::ZeroVector, BarePart->GetVisualScaleM());
	Bare->ApplyCraftDefinition(BareCraft);
	TestTrue(TEXT("A craft without a canopy has no chute area"), FMath::IsNearlyZero(Bare->GetParachuteAreaM2()));
	TestFalse(TEXT("A craft without a canopy cannot deploy"), Bare->DeployParachutes());
	TestEqual(TEXT("A plain pod has no landing gear"), Bare->GetActiveLegCount(), 0);
	TestTrue(TEXT("A plain pod has no shield coverage"), FMath::IsNearlyZero(Bare->GetHeatShieldCoverage()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmCoreHeatStateTest, "CosmFoundry.Vessel.CoreHeatState", RecoveryTestFlags)
bool FCosmCoreHeatStateTest::RunTest(const FString& Parameters)
{
	auto* Design = NewObject<UVesselDefinition>();
	for (const TCHAR* Id : {TEXT("pod_mk1"), TEXT("tank_s_short"), TEXT("engine_spark"), TEXT("heat_shield_m")})
	{
		auto& Mount = Design->Parts.AddDefaulted_GetRef();
		Mount.Links.InstanceId = FGuid::NewGuid();
		Mount.Part = CosmPartCatalog::CreatePart(Design, FName(Id));
		if (!TestNotNull(TEXT("Thermal catalogue part"), Mount.Part.Get())) { return false; }
	}
	TestTrue(TEXT("Command cabin has a continuous heat source"), Design->Parts[0].Part->InternalHeatW > 0.0);
	TestTrue(TEXT("Tank exchanges heat without generating it"), Design->Parts[1].Part->CoreConductanceWPerK > 0.0
		&& Design->Parts[1].Part->InternalHeatW == 0.0 && Design->Parts[1].Part->EngineHeatW == 0.0);
	TestTrue(TEXT("Engine has a thrust-dependent heat source"), Design->Parts[2].Part->EngineHeatW > 0.0);

	TArray<FCosmAeroPart> Geometry;
	CosmVesselAero::BuildParts(*Design, 0, Geometry);
	FCosmVesselThermal Heat;
	Heat.Configure(*Design, Geometry, {}, 347.0);
	if (!TestEqual(TEXT("All four thermal mounts"), Heat.Parts().Num(), 4)) { return false; }
	for (int32 I = 0; I < 3; ++I)
	{
		TestEqual(TEXT("Hull-only saves seed cores from the hull"), Heat.Parts()[I].CoreTemperatureK, 347.0);
	}
	TestEqual(TEXT("Shield keeps the skin-only model"), Heat.Parts()[3].CoreTemperatureK, -1.0);
	FCosmVesselSystemsState Saved;
	Saved.ThermalParts = Heat.Parts();
	Saved.ThermalParts[0].CoreTemperatureK = 312.0;
	Saved.ThermalParts[1].TemperatureK = 246.0;
	Saved.ThermalParts[1].CoreTemperatureK = -1.0;
	Saved.ThermalParts.Swap(0, 1);
	TestTrue(TEXT("Legacy core sentinel remains loadable"), Saved.IsValid());
	Heat.Configure(*Design, Geometry, Saved.ThermalParts);
	TestEqual(TEXT("Saved cabin core follows its mount GUID"), Heat.Parts()[0].CoreTemperatureK, 312.0);
	TestEqual(TEXT("Legacy tank core starts at its own skin temperature"), Heat.Parts()[1].CoreTemperatureK, 246.0);
	Saved.ThermalParts[0].CoreTemperatureK = -0.5;
	TestFalse(TEXT("Other negative core temperatures rejected"), Saved.IsValid());
	Saved.ThermalParts[0].CoreTemperatureK = 3001.0;
	TestFalse(TEXT("Out-of-range core temperature rejected"), Saved.IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmCoreHeatInputTest, "CosmFoundry.Vessel.CoreHeatInput", RecoveryTestFlags)
bool FCosmCoreHeatInputTest::RunTest(const FString& Parameters)
{
	// Insulate the cores so the exact one-second rise is input energy / heat capacity.
	auto* Design = NewObject<UVesselDefinition>();
	for (int32 I = 0; I < 4; ++I)
	{
		auto& Mount = Design->Parts.AddDefaulted_GetRef();
		Mount.Links.InstanceId = FGuid::NewGuid();
		Mount.RelTransform.SetTranslation(FVector(0, 0, 200.0 * I));
		Mount.Stage = I == 3 ? 1 : 0;
		Mount.Part = CosmPartCatalog::CreatePart(Design, I < 2 ? TEXT("tank_s_short") : TEXT("engine_spark"));
		if (!TestNotNull(TEXT("Core heat fixture part"), Mount.Part.Get())) { return false; }
		Mount.Part->CoreConductanceWPerK = 0.0;
		if (I < 2)
		{
			Mount.Part->Physics.DryMassKg = 100.0;
			Mount.Part->CoreSpecificHeatJPerKgK = 500.0;
			Mount.Part->Tank.CapacityKg = I == 0 ? 200.0 : 600.0;
			Mount.Part->InternalHeatW = 1000.0;
		}
	}
	TArray<FCosmAeroPart> Geometry;
	CosmVesselAero::BuildParts(*Design, 0, Geometry);
	const auto Graph = CosmStructure::BuildGraph(*Design);
	const auto& Engine = *Design->Parts[2].Part;
	auto Run = [&](double Throttle, double FuelKg)
	{
		FCosmVesselThermal Heat;
		Heat.Configure(*Design, Geometry, {});
		FCosmAeroFlow Flow;
		Flow.ThrustN = Throttle * Engine.Engine.MaxThrustN;
		const TArray<double> FuelByStage{FuelKg, 0.0};
		Heat.StepFlow(Geometry, Graph, {}, Flow, {}, 1.0, FuelByStage);
		return Heat;
	};
	const auto Idle = Run(0.0, 0.0);
	const auto Half = Run(0.5, 400.0);
	const auto Full = Run(1.0, 400.0);
	const double FullRiseK = Engine.EngineHeatW / (Engine.Physics.DryMassKg * Engine.CoreSpecificHeatJPerKgK);
	TestEqual(TEXT("No engine heat at idle"), Idle.Parts()[2].CoreTemperatureK, 300.0, 1.e-8);
	TestEqual(TEXT("Half thrust gives half waste heat"), Half.Parts()[2].CoreTemperatureK, 300.0 + 0.5 * FullRiseK, 1.e-8);
	TestEqual(TEXT("Full thrust heats the active engine"), Full.Parts()[2].CoreTemperatureK, 300.0 + FullRiseK, 1.e-8);
	TestEqual(TEXT("Unlit upper stage stays cold"), Full.Parts()[3].CoreTemperatureK, 300.0, 1.e-8);
	TestEqual(TEXT("Empty tank uses dry capacity"), Idle.Parts()[0].CoreTemperatureK, 300.0 + 1000.0 / 50000.0, 1.e-8);
	TestEqual(TEXT("Small tank receives 100 kg of fuel"), Half.Parts()[0].CoreTemperatureK,
		300.0 + 1000.0 / (50000.0 + 2000.0 * 100.0), 1.e-8);
	TestEqual(TEXT("Large tank receives 300 kg of fuel"), Half.Parts()[1].CoreTemperatureK,
		300.0 + 1000.0 / (50000.0 + 2000.0 * 300.0), 1.e-8);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmDockedAblationTest, "CosmFoundry.Vessel.DockedAblation", RecoveryTestFlags)
bool FCosmDockedAblationTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world"), World)) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto MakeHull = [World](bool bShield) -> AVessel*
	{
		AVessel* Hull = World->SpawnActor<AVessel>();
		if (!Hull) { return nullptr; }
		Hull->RestorePersistentId(FGuid::NewGuid());
		auto* Craft = NewObject<UVesselDefinition>(Hull);
		auto Add = [Craft](FName Id, FVector OffsetM)
		{
			auto& Mount = Craft->Parts.AddDefaulted_GetRef();
			Mount.Part = CosmPartCatalog::CreatePart(Craft, Id);
			Mount.RelTransform = FTransform(FQuat::Identity, OffsetM * 100.0, Mount.Part->GetVisualScaleM());
		};
		Add(TEXT("docking_s"), FVector(0, 0, 1.0));
		Add(TEXT("pod_mk1"), FVector::ZeroVector);
		if (bShield) { Add(TEXT("heat_shield_m"), FVector(0.3, 0, -1.2)); }
		Hull->ApplyCraftDefinition(Craft);
		return Hull;
	};
	AVessel* Host = MakeHull(false);
	AVessel* Guest = MakeHull(true);
	if (!TestNotNull(TEXT("Host"), Host) || !TestNotNull(TEXT("Guest"), Guest)) { return false; }
	const FCosmMassDistribution Standalone{Host->GetWetMassKg(), Host->GetCenterOfMassLocalM(), Host->GetInertiaTensorLocalKgM2()};
	FCosmDockingJoint Joint;
	Joint.HostId = Host->GetPersistentId();
	Joint.GuestId = Guest->GetPersistentId();
	Joint.HostPort = Joint.GuestPort = 0;
	Joint.GuestRotationLocal = FQuat(FVector::ForwardVector, UE_DOUBLE_PI);
	Joint.GuestOffsetLocalM = FVector(0, 0, 2.3);
	if (!TestTrue(TEXT("Two facing ports latch"), Host->RestoreDockingJoint(*Guest, Joint))) { return false; }

	const double InitialKg = Host->GetWetMassKg();
	const auto InitialGuest = Guest->CaptureSystemsState();
	auto CheckMoments = [&]()
	{
		auto Expected = Standalone;
		const FQuat& Q = Joint.GuestRotationLocal;
		Expected.Add(Guest->GetWetMassKg(), Joint.GuestOffsetLocalM + Q.RotateVector(Guest->GetCenterOfMassLocalM()),
			Guest->GetInertiaTensorLocalKgM2().RotatedBy(Q));
		TestEqual(TEXT("Guest ablator leaves the combined body once"), Host->GetWetMassKg(), InitialKg - Guest->GetAblatedMassKg(), 1.e-7);
		TestEqual(TEXT("Manual mass follows ablation"), Host->ManualBodyState.MassKg, Expected.MassKg, 1.e-7);
		TestTrue(TEXT("Host centre follows the guest shield"), Host->GetCenterOfMassLocalM().Equals(Expected.CenterM, 1.e-9));
		const auto& I = Host->GetInertiaTensorLocalKgM2();
		TestTrue(TEXT("Host inertia follows ablation"), I.GetDiagonal().Equals(Expected.InertiaKgM2.GetDiagonal(), 1.e-7));
		TestEqual(TEXT("Off-axis shield changes the product of inertia"), I.XZ, Expected.InertiaKgM2.XZ, 1.e-7);
	};

	// Only the guest burns. No host engine, fuel transfer or redocking refreshes the cache.
	FCosmAirSample Air;
	Air.DensityKgM3 = 0.005;
	Air.TemperatureK = 250.0;
	Guest->AdvanceThermal(Air, FVector(0, 0, -4000), 0.1);
	TestTrue(TEXT("Guest shield ablates in flight"), Guest->GetAblatedMassKg() > 0.0);
	CheckMoments();
	const double LostKg = Guest->GetAblatedMassKg();
	Guest->ApplyAblation(5.e7, 2.0);
	TestTrue(TEXT("Bench pulse consumes more material"), Guest->GetAblatedMassKg() > LostKg);
	CheckMoments();
	Guest->RestoreSystemsState(InitialGuest);
	TestEqual(TEXT("Restoring the guest restores the shield"), Guest->GetAblatedMassKg(), 0.0);
	CheckMoments();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS