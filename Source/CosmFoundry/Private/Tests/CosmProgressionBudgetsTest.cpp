// Progression budgets for the real-scale part roster (2026-12-22 redesign).
//
// The catalog was rebuilt around one physical rule: tanks carry the real
// propellant volume of their shell (0.93 fill x 930 kg/m3 kerolox, dry mass
// about 8% of propellant), engines have realistic thrust-to-weight and a
// compromise Isp ladder (liftoff 308-326 s, vacuum upper 368-384 s, deep-space
// Aether 432 s). These tests pin the mission budgets (T0 sounding through T4
// deep space), the new parts, and the VAB knob matrix so no future catalog edit
// can silently reintroduce a stage that cannot lift off or reach orbit.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmVesselAssembler.h"
#include "CosmVesselPartCatalog.h"
#include "CosmStructure.h"
#include "CosmVesselTypes.h"

namespace
{
	constexpr double G0 = 9.80665;

	/** Ignition TWR per stage, walking the stack from the pad upward. */
	TArray<double> StageIgnitionTwrs(const FCosmVesselStats& Stats)
	{
		TArray<double> Twrs;
		double MassKg = Stats.WetMassKg;
		for (int32 Stage = 0; Stage < Stats.StageCount; ++Stage)
		{
			const double ThrustN = Stats.StageThrustN.IsValidIndex(Stage) ? Stats.StageThrustN[Stage] : 0.0;
			Twrs.Add(MassKg > 0.0 ? ThrustN / (MassKg * G0) : 0.0);
			MassKg -= Stats.StageFuelCapacityKg.IsValidIndex(Stage) ? Stats.StageFuelCapacityKg[Stage] : 0.0;
			MassKg -= Stats.StageDryMassKg.IsValidIndex(Stage) ? Stats.StageDryMassKg[Stage] : 0.0;
		}
		return Twrs;
	}

	UVesselDefinition* BuildStack(
		FAutomationTestBase& Test,
		UObject* Outer,
		std::initializer_list<TPair<const TCHAR*, int32>> Parts,
		double PayloadKg = 0.0)
	{
		UVesselDefinition* Craft = NewObject<UVesselDefinition>(Outer);
		for (const TPair<const TCHAR*, int32>& Entry : Parts)
		{
			UPartDefinition* Part = CosmPartCatalog::CreatePart(Craft, FName(Entry.Key));
			if (!Part)
			{
				Test.AddError(FString::Printf(TEXT("Catalog part '%s' does not exist"), Entry.Key));
				continue;
			}
			FCosmVesselPartInstance& Instance = Craft->Parts.AddDefaulted_GetRef();
			Instance.Part = Part;
			Instance.Stage = Entry.Value;
			Instance.RelTransform = FTransform(FQuat::Identity, FVector::ZeroVector, Part->GetVisualScaleM());
		}
		if (PayloadKg > 0.0)
		{
			// Payload belongs to the highest stage (it stays with the payload).
			int32 Highest = 0;
			for (const FCosmVesselPartInstance& Instance : Craft->Parts)
			{
				Highest = FMath::Max(Highest, Instance.Stage);
			}
			UPartDefinition* PayloadPart = CosmPartCatalog::CreatePart(Craft, TEXT("probe_mini"));
			if (Test.TestNotNull(TEXT("The payload slug resolves"), PayloadPart))
			{
				FCosmVesselPartInstance& Instance = Craft->Parts.AddDefaulted_GetRef();
				Instance.Part = PayloadPart;
				Instance.Stage = Highest;
				Instance.RelTransform = FTransform(FQuat::Identity, FVector::ZeroVector, FVector(1.0));
			}
		}
		return Craft;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmProgressionBudgetsTest,
	"CosmFoundry.Vab.ProgressionBudgets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmProgressionBudgetsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UObject* Outer = GetTransientPackage();

	// -------- new parts from the redesign --------
	{
		const UPartDefinition* Aether = CosmPartCatalog::CreatePart(Outer, TEXT("engine_aether"));
		TestTrue(TEXT("Aether engine is a 2.5 m deep-space engine with 432 s Isp"),
			Aether && Aether->Category == EPartCategory::Engine
			&& FMath::IsNearlyEqual(Aether->Engine.MaxThrustN, 320000.0)
			&& FMath::IsNearlyEqual(Aether->Engine.IspSec, 432.0)
			&& FMath::IsNearlyEqual(Aether->Physics.DryMassKg, 1800.0)
			&& FMath::IsNearlyEqual(Aether->Physics.SizeM.X, 2.5)
			&& Aether->Cost == 24000);
		TestTrue(TEXT("Aether uses the low-rate vacuum gimbal"),
			Aether && Aether->Engine.GimbalRangeDeg > 0.0 && Aether->Engine.GimbalRangeDeg <= 3.5);

		const UPartDefinition* BatteryXl = CosmPartCatalog::CreatePart(Outer, TEXT("battery_xl"));
		TestTrue(TEXT("Z-10000 battery stores 10000 EC for 2600"),
			BatteryXl && FMath::IsNearlyEqual(BatteryXl->BatteryEC, 10000.0)
			&& FMath::IsNearlyEqual(BatteryXl->Physics.DryMassKg, 200.0)
			&& BatteryXl->Cost == 2600);

		const UPartDefinition* SolarXl = CosmPartCatalog::CreatePart(Outer, TEXT("solar_xl"));
		TestTrue(TEXT("OX-8 solar wing generates 24 EC/s for 3600"),
			SolarXl && FMath::IsNearlyEqual(SolarXl->SolarECPerSec, 24.0)
			&& SolarXl->bSolar
			&& FMath::IsNearlyEqual(SolarXl->Physics.DryMassKg, 360.0)
			&& SolarXl->Cost == 3600);

		const UPartDefinition* BatteryS = CosmPartCatalog::CreatePart(Outer, TEXT("battery_l"));
		const UPartDefinition* SolarS = CosmPartCatalog::CreatePart(Outer, TEXT("solar_l"));
		TestTrue(TEXT("XL power parts are a clear step above the W3 set"),
			BatteryS && SolarS
			&& BatteryXl && SolarXl
			&& BatteryXl->BatteryEC > 2.0 * BatteryS->BatteryEC
			&& SolarXl->SolarECPerSec > 2.0 * SolarS->SolarECPerSec);
	}

	// -------- T0: 0.625 m micro probe (sounding rocket) --------
	{
		UVesselDefinition* Probe = BuildStack(*this, Outer, {
			{ TEXT("tank_tiny"), 0 }, { TEXT("engine_mite"), 0 },
			{ TEXT("decoupler_tiny"), 1 }, { TEXT("probe_mini"), 1 }, { TEXT("nose_cone_s"), 1 } });
		const FCosmVesselStats S = CosmVesselAssembler::ComputeStats(*Probe, 0);
		AddInfo(FString::Printf(TEXT("T0 micro probe: wet %.0f kg, TWR %.2f, dV %.0f m/s"),
			S.WetMassKg, S.LaunchTWR, S.DeltaVMps));
		TestTrue(TEXT("T0 micro probe lifts off and covers the 0.8-1.5 km/s sounding budget"),
			S.LaunchTWR > 2.5 && S.DeltaVMps > 2400.0 && S.DeltaVMps < 3300.0);
	}

	// -------- T1: Mk1 suborbital hop (above 100 km, recovered by chute) --------
	{
		UVesselDefinition* Hop = BuildStack(*this, Outer, {
			{ TEXT("tank_s_short"), 0 }, { TEXT("engine_reliant"), 0 }, { TEXT("heat_shield_s"), 0 },
			{ TEXT("pod_mk1"), 1 }, { TEXT("nose_cone"), 1 }, { TEXT("parachute"), 1 } });
		const FCosmVesselStats S = CosmVesselAssembler::ComputeStats(*Hop, 0);
		AddInfo(FString::Printf(TEXT("T1 Mk1 suborbital: wet %.0f kg, TWR %.2f, dV %.0f m/s"),
			S.WetMassKg, S.LaunchTWR, S.DeltaVMps));
		TestTrue(TEXT("T1 suborbital covers 1.9-2.3 km/s but cannot reach orbit"),
			S.LaunchTWR > 5.0 && S.DeltaVMps > 1900.0 && S.DeltaVMps < 2600.0);
	}

	// -------- T2: 1.25 m orbital stack is a step below the 2.5 m rocket --------
	{
		UVesselDefinition* Small = BuildStack(*this, Outer, {
			{ TEXT("tank_s_long"), 0 }, { TEXT("tank_s_short"), 0 }, { TEXT("engine_reliant"), 0 },
			{ TEXT("fin_basic"), 0 }, { TEXT("fin_basic"), 0 }, { TEXT("fin_basic"), 0 }, { TEXT("fin_basic"), 0 },
			{ TEXT("decoupler_s"), 1 }, { TEXT("tank_s_long"), 1 }, { TEXT("engine_terrier"), 1 },
			{ TEXT("pod_mk1"), 1 }, { TEXT("heat_shield_s"), 1 }, { TEXT("nose_cone"), 1 }, { TEXT("parachute"), 1 } });
		const FCosmVesselStats S = CosmVesselAssembler::ComputeStats(*Small, 0);
		AddInfo(FString::Printf(TEXT("T2 1.25 m two-stage: wet %.0f kg, TWR %.2f, dV %.0f m/s"),
			S.WetMassKg, S.LaunchTWR, S.DeltaVMps));
		TestTrue(TEXT("The 1.25 m two-stage has healthy liftoff TWR and upper-stage ignition"),
			S.LaunchTWR > 3.0 && StageIgnitionTwrs(S).Num() == 2 && StageIgnitionTwrs(S)[1] > 1.8);
		TestTrue(TEXT("The 1.25 m two-stage stays below the 6.6 km/s orbital entry budget"),
			S.DeltaVMps > 5500.0 && S.DeltaVMps < 6600.0);
	}

	// -------- T2: VAB 2-stage and 3-stage reference rockets --------
	{
		FCosmVabConfig Two;
		Two.StageCount = 2;
		const UVesselDefinition* Craft = CosmVesselAssembler::CreateCatalogRocket(Outer, Two);
		const FCosmVesselStats S = CosmVesselAssembler::ComputeStats(*Craft, 0);
		const TArray<double> Twrs = StageIgnitionTwrs(S);
		AddInfo(FString::Printf(TEXT("VAB two-stage: wet %.0f kg, TWR %.2f/%.2f, dV %.0f m/s"),
			S.WetMassKg, Twrs.IsValidIndex(0) ? Twrs[0] : 0.0, Twrs.IsValidIndex(1) ? Twrs[1] : 0.0, S.DeltaVMps));
		TestTrue(TEXT("VAB two-stage clears the 6.6 km/s orbital budget with margin"),
			S.LaunchTWR > 1.4 && S.DeltaVMps > 8500.0 && S.DeltaVMps < 9300.0);
		TestTrue(TEXT("VAB two-stage upper stage lights well above one g"),
			Twrs.Num() == 2 && Twrs[1] > 2.0);
	}
	{
		FCosmVabConfig Three;
		Three.StageCount = 3;
		const FCosmVesselStats S = CosmVesselAssembler::ComputeStats(
			*CosmVesselAssembler::CreateCatalogRocket(Outer, Three), 0);
		const TArray<double> Twrs = StageIgnitionTwrs(S);
		AddInfo(FString::Printf(TEXT("VAB three-stage: wet %.0f kg, TWR %.2f/%.2f/%.2f, dV %.0f m/s"),
			S.WetMassKg, Twrs[0], Twrs[1], Twrs[2], S.DeltaVMps));
		TestTrue(TEXT("VAB three-stage clears 12 km/s with every stage above one g"),
			S.DeltaVMps > 12000.0 && S.LaunchTWR > 1.5 && Twrs[0] > 1.5 && Twrs[1] > 1.5 && Twrs[2] > 2.0);

		FCosmVabConfig Boosted = Three;
		Boosted.BoosterCount = 4;
		const FCosmVesselStats B = CosmVesselAssembler::ComputeStats(
			*CosmVesselAssembler::CreateCatalogRocket(Outer, Boosted), 0);
		AddInfo(FString::Printf(TEXT("VAB three-stage + 4 SRB: wet %.0f kg, TWR %.2f, dV %.0f m/s"),
			B.WetMassKg, B.LaunchTWR, B.DeltaVMps));
		TestTrue(TEXT("Four Kickback boosters add range instead of only liftoff thrust"),
			B.LaunchTWR > 3.5 && B.DeltaVMps > S.DeltaVMps + 100.0);
	}

	// -------- T3: Dustmoon lander (descent + ascent = 2.2-2.3 km/s) --------
	{
		UVesselDefinition* Lander = BuildStack(*this, Outer, {
			{ TEXT("lander_can"), 0 }, { TEXT("tank_s_long"), 0 }, { TEXT("engine_spark"), 0 },
			{ TEXT("landing_leg"), 0 }, { TEXT("landing_leg"), 0 }, { TEXT("landing_leg"), 0 }, { TEXT("landing_leg"), 0 },
			{ TEXT("antenna"), 0 } });
		const FCosmVesselStats S = CosmVesselAssembler::ComputeStats(*Lander, 0);
		const double DustmoonSurfaceTWR = S.MaxThrustN / (S.WetMassKg * 1.6);
		AddInfo(FString::Printf(TEXT("Dustmoon lander: wet %.0f kg, dV %.0f m/s, Dustmoon TWR %.2f"),
			S.WetMassKg, S.DeltaVMps, DustmoonSurfaceTWR));
		TestTrue(TEXT("Dustmoon lander covers descent + ascent with margin"),
			S.DeltaVMps > 2400.0 && S.DeltaVMps < 3000.0);
		TestTrue(TEXT("Dustmoon lander has comfortable surface thrust (1.5-3.5 TWR)"),
			DustmoonSurfaceTWR > 1.5 && DustmoonSurfaceTWR < 3.5);
	}

	// -------- T3/T4: deep-space tugs, Aether versus Vesta on the same tank --------
	{
		UVesselDefinition* AetherTug = BuildStack(*this, Outer, {
			{ TEXT("tank_m_long"), 0 }, { TEXT("engine_aether"), 0 }, { TEXT("antenna"), 0 },
			{ TEXT("battery_xl"), 0 }, { TEXT("solar_xl"), 0 } });
		const FCosmVesselStats A = CosmVesselAssembler::ComputeStats(*AetherTug, 0);
		UVesselDefinition* VestaTug = BuildStack(*this, Outer, {
			{ TEXT("tank_m_long"), 0 }, { TEXT("engine_vac_m"), 0 }, { TEXT("antenna"), 0 },
			{ TEXT("battery_xl"), 0 }, { TEXT("solar_xl"), 0 } });
		const FCosmVesselStats V = CosmVesselAssembler::ComputeStats(*VestaTug, 0);
		AddInfo(FString::Printf(TEXT("M-9 tank tugs: Aether %.0f m/s (TWR %.2f at 1 g) vs Vesta %.0f m/s"),
			A.DeltaVMps, A.LaunchTWR, V.DeltaVMps));
		TestTrue(TEXT("Aether tug delivers over 8.5 km/s for Ceria/Vesper round trips"),
			A.DeltaVMps > 8500.0);
		TestTrue(TEXT("Aether is a vacuum engine: below one g at sea level but far ahead of Vesta in dV"),
			A.LaunchTWR < 1.0 && A.DeltaVMps > V.DeltaVMps + 900.0);
	}

	// -------- T3/T4: heavy 3.75 m stack (Jumbo/Anvil -> L-9/Void -> M-9/Vesta) --------
	{
		// payload == 0 builds the Mk3 crew stack; payload == 1 builds the lander
		// payload heavy (lander can + heat shield + four legs + antenna + 4 SRB).
		auto BuildHeavy = [this, Outer](bool bLanderPayload, bool bBoosters)
		{
			UVesselDefinition* Craft = NewObject<UVesselDefinition>(Outer);
			auto Add = [this, Craft](const TCHAR* Id, int32 Stage)
			{
				UPartDefinition* Part = CosmPartCatalog::CreatePart(Craft, FName(Id));
				if (!Part)
				{
					AddError(FString::Printf(TEXT("Catalog part '%s' does not exist"), Id));
					return;
				}
				FCosmVesselPartInstance& Instance = Craft->Parts.AddDefaulted_GetRef();
				Instance.Part = Part;
				Instance.Stage = Stage;
				Instance.RelTransform = FTransform(FQuat::Identity, FVector::ZeroVector, Part->GetVisualScaleM());
			};
			for (int32 I = 0; I < 4; ++I) { Add(TEXT("fin_basic"), 0); }
			Add(TEXT("tank_jumbo"), 0); Add(TEXT("engine_heavy"), 0);
			if (bBoosters) { for (int32 I = 0; I < 4; ++I) { Add(TEXT("srb_kickback"), 0); } }
			Add(TEXT("decoupler_xl"), 0);
			Add(TEXT("tank_l"), 1); Add(TEXT("engine_vac_xl"), 1); Add(TEXT("adapter_l"), 1); Add(TEXT("decoupler_m"), 1);
			Add(TEXT("tank_m_long"), 2); Add(TEXT("engine_vac_m"), 2);
			if (bLanderPayload)
			{
				Add(TEXT("lander_can"), 2); Add(TEXT("heat_shield_xl"), 2);
				for (int32 I = 0; I < 4; ++I) { Add(TEXT("landing_leg"), 2); }
				Add(TEXT("antenna"), 2);
			}
			else
			{
				Add(TEXT("pod_mk3"), 2); Add(TEXT("heat_shield_xl"), 2); Add(TEXT("fairing_xl"), 2);
			}
			return Craft;
		};

		const FCosmVesselStats C = CosmVesselAssembler::ComputeStats(*BuildHeavy(false, false), 0);
		const TArray<double> Twrs = StageIgnitionTwrs(C);
		AddInfo(FString::Printf(TEXT("Heavy crew stack: wet %.0f kg, TWR %.2f/%.2f/%.2f, dV %.0f m/s"),
			C.WetMassKg, Twrs[0], Twrs[1], Twrs[2], C.DeltaVMps));
		TestTrue(TEXT("Heavy crew stack lifts off and has no weak upper stage"),
			C.LaunchTWR > 1.5 && Twrs[1] > 2.0 && Twrs[2] > 2.5);
		TestTrue(TEXT("Heavy crew total dV covers ascent plus the 3.2-3.4 km/s Ceria one-way budget"),
			C.DeltaVMps > 6800.0 + 3400.0);

		const FCosmVesselStats H = CosmVesselAssembler::ComputeStats(*BuildHeavy(true, true), 0);
		AddInfo(FString::Printf(TEXT("Heavy lander payload + 4 SRB: wet %.0f kg, TWR %.2f, dV %.0f m/s"),
			H.WetMassKg, H.LaunchTWR, H.DeltaVMps));
		TestTrue(TEXT("Heavy lander stack with four boosters covers ascent plus a lunar round trip"),
			H.LaunchTWR > 2.8 && H.DeltaVMps > 11000.0 && H.DeltaVMps > C.DeltaVMps + 100.0);
	}

	// -------- VAB knob matrix: every configuration is one connected catalog stack --------
	{
		int32 FlyableChecked = 0;
		for (int32 Stages = 1; Stages <= 3; ++Stages)
		{
			for (int32 TankScale = 1; TankScale <= 3; ++TankScale)
			{
				for (int32 Engines = 1; Engines <= 3; ++Engines)
				{
					for (int32 Boosters = 0; Boosters <= 4; Boosters += 2)
					{
						for (double Payload : { 0.0, 2000.0, 8000.0 })
						{
							FCosmVabConfig Config;
							Config.StageCount = Stages;
							Config.TankScale = TankScale;
							Config.CoreEngineCount = Engines;
							Config.BoosterCount = Boosters;
							Config.PayloadMassKg = Payload;
							UVesselDefinition* Craft = CosmVesselAssembler::CreateCatalogRocket(Outer, Config);
							if (!Craft) { AddError(TEXT("Catalog rocket failed to build")); continue; }
							const int32 MaxStage = Stages - 1;
							const FCosmVesselStats S = CosmVesselAssembler::ComputeStats(*Craft, 0);
							const FCosmVesselStats C = CosmVesselAssembler::ComputeStats(
								*CosmVesselAssembler::CreateConfiguredRocket(Outer, Config), 0);
							const FString Label = FString::Printf(
								TEXT("stages=%d tank=%d eng=%d boost=%d payload=%.0f"),
								Stages, TankScale, Engines, Boosters, Payload);
							if (!TestTrue(*FString::Printf(TEXT("%s: configured path equals catalog path"), *Label),
								FMath::IsNearlyEqual(C.WetMassKg, S.WetMassKg, 0.01)
								&& FMath::IsNearlyEqual(C.DeltaVMps, S.DeltaVMps, 0.01)
								&& C.PartCount == S.PartCount))
							{
								continue;
							}
							if (!TestEqual(*FString::Printf(TEXT("%s: stage count"), *Label), S.StageCount, Stages))
							{
								continue;
							}
							const CosmStructure::FCosmGraph Graph = CosmStructure::BuildGraph(*Craft);
							if (!TestTrue(*FString::Printf(TEXT("%s: one connected stack"), *Label),
								Graph.IsForest() && Graph.Roots.Num() == 1))
							{
								continue;
							}
							if (TankScale == 1 && Payload <= 4000.0)
							{
								// 1-stage is a suborbital hop; 2-stage carries up to
								// 2 t into orbit; 3-stage up to 4 t with margin.
								++FlyableChecked;
								const TArray<double> Twrs = StageIgnitionTwrs(S);
								const bool bUpperOk = Twrs.Num() == Stages
									&& (Stages == 1 || Twrs[Stages - 1] > 1.3)
									&& (Stages < 3 || Twrs[Stages - 2] > 1.3);
								const double MinLaunchTwr = Payload > 0.0 && (Stages == 1 || Payload >= 4000.0) ? 1.3 : 1.4;
								TestTrue(*FString::Printf(TEXT("%s: lifts off above %.1f TWR and every stage above 1.3 TWR"), *Label, MinLaunchTwr),
									S.LaunchTWR > MinLaunchTwr && bUpperOk);
								if (Stages == 1)
								{
									// Single-stage Terrier stack: ~4.2 km/s clean, dropping
									// with extra engines (same Isp, more dry mass) or payload.
									TestTrue(*FString::Printf(TEXT("%s: suborbital hop dV"), *Label),
										S.DeltaVMps > (Payload > 0.0 ? 1700.0 : 3600.0));
								}
								else if (Stages == 2)
								{
									TestTrue(*FString::Printf(TEXT("%s: two-stage orbital budget"), *Label),
										Payload > 2000.0 ? S.DeltaVMps > 4200.0
										: (Payload > 0.0 ? S.DeltaVMps > 6300.0 : S.DeltaVMps > 8000.0));
								}
								else
								{
									TestTrue(*FString::Printf(TEXT("%s: three-stage orbital budget"), *Label),
										Payload > 2000.0 ? S.DeltaVMps > 8000.0 : S.DeltaVMps > 9000.0);
								}
							}
							// Over-tanked single-engine stacks may legitimately fail
							// the 1.05 liftoff gate; adding engines always fixes it.
							if (TankScale > 1 && Engines == 3 && Stages <= 2)
							{
								TestTrue(*FString::Printf(TEXT("%s: triple engines lift the stretched stack"), *Label),
									S.LaunchTWR > 1.05);
							}
						}
					}
				}
			}
		}
		AddInfo(FString::Printf(TEXT("VAB knob matrix: %d flyable configurations pinned"), FlyableChecked));
		TestTrue(TEXT("The knob matrix covered the default and stretched flyable family"),
			FlyableChecked >= 48);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
