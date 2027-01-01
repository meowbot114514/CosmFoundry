#include "CosmVesselPartCatalog.h"

#include "CosmRecovery.h"
#include "CosmVesselTypes.h"
#include "HAL/IConsoleManager.h"
#include "Misc/PackageName.h"

#include "CosmF35ACollisionHulls.inl"
#include "CosmFA18DCollisionHulls.inl"
#include "CosmFA18DAirframe.inl"
#include "CosmWingCollisionHulls.inl"
#include "CosmPartMultiHulls.inl"

namespace
{
	TAutoConsoleVariable<int32> CVarCF25Parts(
		TEXT("cosm.Parts.CF25"), 1,
		TEXT("Use the imported CF25R hero meshes on newly created catalog parts."));

	/**
	 * Bind the realistic CF25R models imported to /Game/CF25. The staging FBX
	 * files are unit-cube mapped; the catalog MeshScaleM applies the authored
	 * real dimensions. Slot 0 is overridden by the component style unless
	 * Visual.Material names its authored material, so it is mapped here.
	 * Content/CF25 is also listed in DefaultGame.ini DirectoriesToAlwaysCook.
	 */
	void BindCF25Visual(UPartDefinition& Part, FName Id)
	{
		if (CVarCF25Parts.GetValueOnAnyThread() == 0 || Id.IsNone()
			|| Part.FairingRole != ECosmFairingPartRole::None) { return; }
		auto BindMaterial = [&Part](const TCHAR* MatName)
		{
			const FString MatPackage = FString(TEXT("/Game/CF25/")) + MatName;
			if (FPackageName::DoesPackageExist(MatPackage))
			{
				Part.Visual.Material = TSoftObjectPtr<UMaterialInterface>(
					FSoftObjectPath(MatPackage + TEXT(".") + MatName));
			}
		};
		// Fleet exports use the Al-Li mounting surface in slot zero. These
		// four earlier assets have their own authored slot-zero conventions.
		const TCHAR* Slot0Material = TEXT("M_MB_AlLithium2195");
		if (Id == TEXT("pod_mk2") || Id == TEXT("nose_cone_l"))
		{
			Slot0Material = TEXT("M_MB_CeramicWhite");
		}
		else if (Id == TEXT("engine_forge")) { Slot0Material = TEXT("M_MB_Inconel718"); }
		else if (Id == TEXT("cfp-000006")) { Slot0Material = TEXT("M_MB_Titanium6Al4V"); }

		const FString Name = TEXT("SM_") + Id.ToString().ToLower();
		const FString Package = TEXT("/Game/CF25/") + Name;
		if (!FPackageName::DoesPackageExist(Package)) { return; }
		Part.Visual.Mesh = TSoftObjectPtr<UStaticMesh>(
			FSoftObjectPath(Package + TEXT(".") + Name));
		BindMaterial(Slot0Material);
	}

	struct FPartSeed
	{
		const TCHAR* Id;
		const TCHAR* Name;
		EPartCategory Category;
		ECosmPartShape Shape;
		double DryMassKg;
		FVector DimsM;
		double FuelKg = 0.0;
		double ThrustN = 0.0;
		double IspSec = 300.0;
		double WingAreaM2 = 0.0;
		double LiftCoeff = 0.0;
		int32 Crew = 0;
		double Battery = 0.0;
		double Solar = 0.0;
		double Rcs = 0.0;
		double Science = 0.0;
		bool bParachute = false;
		bool bDecoupler = false;
		bool bStrut = false;
		bool bLeg = false;
		int32 Cost = 0;
		bool bFairing = false;
		double ParachuteAreaM2 = 0.0;
		double CrashToleranceMps = 8.0;
		bool bHeatShield = false;
	};

	const TArray<FPartSeed>& Seeds()
	{
		static const TArray<FPartSeed> Data = {
			// ---------------- command ----------------
			{ TEXT("pod_mk1"), TEXT("Mk1 Command Pod"), EPartCategory::Command,
				ECosmPartShape::Cylinder, 900.0, FVector(1.7, 1.7, 1.7),
				0.0, 0.0, 300.0, 0.0, 0.0, 1, 50.0, 0.0, 0.0, 0.0,
				false, false, false, false, 1600 },
			{ TEXT("pod_mk2"), TEXT("Mk2 Lander Can"), EPartCategory::Command,
				ECosmPartShape::Cylinder, 3200.0, FVector(2.5, 2.5, 2.6),
				0.0, 0.0, 300.0, 0.0, 0.0, 3, 200.0, 0.0, 0.0, 0.0,
				false, false, false, false, 4200 },
			{ TEXT("probe_octo"), TEXT("Octo Probe Core"), EPartCategory::Command,
				ECosmPartShape::Cube, 200.0, FVector(0.7, 0.7, 0.35),
				0.0, 0.0, 300.0, 0.0, 0.0, 0, 100.0, 0.0, 0.0, 0.0,
				false, false, false, false, 800 },
			{ TEXT("lander_can"), TEXT("Landing Can"), EPartCategory::Command,
				ECosmPartShape::Cylinder, 2400.0, FVector(2.5, 2.5, 2.2),
				0.0, 0.0, 300.0, 0.0, 0.0, 2, 150.0, 0.0, 0.0, 0.0,
				false, false, false, false, 3600, false, 0.0, 12.0 },

			// ---------------- fuel tanks ----------------
			// Real-scale capacities: cylinder volume x 0.93 fill x 930 kg/m3
			// (kerolox bulk density); dry mass stays about 8% of propellant mass.
			{ TEXT("tank_s_short"), TEXT("FL-T200 Tank"), EPartCategory::FuelTank,
				ECosmPartShape::Cylinder, 170.0, FVector(1.25, 1.25, 1.8),
				2054.0, 0.0, 300.0, 0.0, 0.0, 0, 0, 0, 0, 0, false, false, false, false, 300 },
			{ TEXT("tank_s_long"), TEXT("FL-T800 Tank"), EPartCategory::FuelTank,
				ECosmPartShape::Cylinder, 330.0, FVector(1.25, 1.25, 3.6),
				4109.0, 0.0, 300.0, 0.0, 0.0, 0, 0, 0, 0, 0, false, false, false, false, 520 },
			{ TEXT("tank_m"), TEXT("M-6 Tank"), EPartCategory::FuelTank,
				ECosmPartShape::Cylinder, 2250.0, FVector(2.5, 2.5, 6.0),
				27390.0, 0.0, 300.0, 0.0, 0.0, 0, 0, 0, 0, 0, false, false, false, false, 1800 },
			{ TEXT("tank_l"), TEXT("L-9 Tank"), EPartCategory::FuelTank,
				ECosmPartShape::Cylinder, 7600.0, FVector(3.75, 3.75, 9.0),
				92535.0, 0.0, 300.0, 0.0, 0.0, 0, 0, 0, 0, 0, false, false, false, false, 5400 },
			{ TEXT("tank_jumbo"), TEXT("Jumbo-15 Tank"), EPartCategory::FuelTank,
				ECosmPartShape::Cylinder, 12400.0, FVector(3.75, 3.75, 15.0),
				154101.0, 0.0, 300.0, 0.0, 0.0, 0, 0, 0, 0, 0, false, false, false, false, 9000 },
			{ TEXT("tank_mono"), TEXT("Service Tank"), EPartCategory::FuelTank,
				ECosmPartShape::Cylinder, 100.0, FVector(1.25, 1.25, 1.8),
				500.0, 0.0, 300.0, 0.0, 0.0, 0, 0, 0, 0, 0, false, false, false, false, 150 },

			// ---------------- engines ----------------
			// Compromise Isp ladder: liftoff 308-326 s, vacuum upper 368-384 s,
			// deep-space Aether 432 s. Thrust matches the real-scale stage masses.
			{ TEXT("engine_spark"), TEXT("Spark Engine"), EPartCategory::Engine,
				ECosmPartShape::Cone, 120.0, FVector(0.6, 0.6, 0.8),
				0.0, 32000.0, 340.0, 0.0, 0.0, 0, 0, 0, 0, 0,
				false, false, false, false, 700 },
			{ TEXT("engine_terrier"), TEXT("Terrier Engine"), EPartCategory::Engine,
				ECosmPartShape::Cone, 200.0, FVector(1.2, 1.2, 1.6),
				0.0, 130000.0, 372.0, 0.0, 0.0, 0, 0, 0, 0, 0,
				false, false, false, false, 1400 },
			{ TEXT("engine_reliant"), TEXT("Reliant Engine"), EPartCategory::Engine,
				ECosmPartShape::Cone, 380.0, FVector(1.3, 1.3, 2.3),
				0.0, 550000.0, 308.0, 0.0, 0.0, 0, 0, 0, 0, 0,
				false, false, false, false, 2200 },
			{ TEXT("engine_kestrel"), TEXT("Kestrel Engine"), EPartCategory::Engine,
				ECosmPartShape::Cone, 1200.0, FVector(1.5, 1.5, 2.6),
				0.0, 600000.0, 368.0, 0.0, 0.0, 0, 0, 0, 0, 0,
				false, false, false, false, 5200 },
			{ TEXT("engine_forge"), TEXT("Forge Engine"), EPartCategory::Engine,
				ECosmPartShape::Cone, 3000.0, FVector(2.5, 2.5, 3.2),
				0.0, 1300000.0, 322.0, 0.0, 0.0, 0, 0, 0, 0, 0,
				false, false, false, false, 8800 },
			{ TEXT("engine_mainsail"), TEXT("Mainsail Engine"), EPartCategory::Engine,
				ECosmPartShape::Cone, 6000.0, FVector(2.5, 2.5, 3.6),
				0.0, 2400000.0, 322.0, 0.0, 0.0, 0, 0, 0, 0, 0,
				false, false, false, false, 12500 },
			{ TEXT("srb_hammer"), TEXT("Hammer SRB"), EPartCategory::Engine,
				ECosmPartShape::Cylinder, 600.0, FVector(1.25, 1.25, 5.0),
				4500.0, 480000.0, 250.0, 0.0, 0.0, 0, 0, 0, 0, 0,
				false, false, false, false, 1800 },
			{ TEXT("srb_kickback"), TEXT("Kickback SRB"), EPartCategory::Engine,
				ECosmPartShape::Cylinder, 1800.0, FVector(2.5, 2.5, 8.0),
				16000.0, 1600000.0, 252.0, 0.0, 0.0, 0, 0, 0, 0, 0,
				false, false, false, false, 6200 },
			{ TEXT("engine_aether"), TEXT("Aether Deep-Space Engine"), EPartCategory::Engine,
				ECosmPartShape::Cone, 1800.0, FVector(2.5, 2.5, 3.4),
				0.0, 320000.0, 432.0, 0.0, 0.0, 0, 0, 0, 0, 0,
				false, false, false, false, 24000 },

			// ---------------- structural / aero ----------------
			{ TEXT("nose_cone"), TEXT("Aerodynamic Nose Cone"), EPartCategory::Structure,
				ECosmPartShape::Cone, 100.0, FVector(1.25, 1.25, 3.0) },
			{ TEXT("nose_cone_l"), TEXT("Large Nose Cone"), EPartCategory::Structure,
				ECosmPartShape::Cone, 400.0, FVector(2.5, 2.5, 4.0) },
			{ TEXT("adapter"), TEXT("2.5 to 1.25 Adapter"), EPartCategory::Structure,
				ECosmPartShape::Cone, 300.0, FVector(2.5, 2.5, 1.2) },
			{ TEXT("decoupler_s"), TEXT("TD-12 Decoupler"), EPartCategory::Structure,
				ECosmPartShape::Cylinder, 80.0, FVector(1.25, 1.25, 0.5),
				0.0, 0.0, 300.0, 0.0, 0.0, 0, 0, 0, 0, 0,
				false, true, false, false, 400 },
			{ TEXT("decoupler_m"), TEXT("TD-25 Decoupler"), EPartCategory::Structure,
				ECosmPartShape::Cylinder, 200.0, FVector(2.5, 2.5, 0.45),
				0.0, 0.0, 300.0, 0.0, 0.0, 0, 0, 0, 0, 0,
				false, true, false, false, 700 },
			// Legacy fairing IDs are interface rings of the in-game fairing kit:
			// stack Barrel/Nose parts above the ring along +Z and pick petals.
			{ TEXT("fairing_s"), TEXT("1.25 m Fairing Interface Ring"), EPartCategory::Structure,
				ECosmPartShape::Cylinder, 40.0, FVector(1.25, 1.25, 0.16),
				0.0, 0.0, 300.0, 0.0, 0.0, 0, 0, 0, 0, 0,
				false, false, false, false, 160, true },
			{ TEXT("fairing_m"), TEXT("2.5 m Fairing Interface Ring"), EPartCategory::Structure,
				ECosmPartShape::Cylinder, 110.0, FVector(2.5, 2.5, 0.20),
				0.0, 0.0, 300.0, 0.0, 0.0, 0, 0, 0, 0, 0,
				false, false, false, false, 340, true },
			// Fairing kit section parts (opaque permanent IDs; display sizes live here).
			{ TEXT("cfp-000042"), TEXT("1.25 m Fairing Barrel"), EPartCategory::Structure,
				ECosmPartShape::Cylinder, 45.0, FVector(1.25, 1.25, 0.95),
				0.0, 0.0, 300.0, 0.0, 0.0, 0, 0, 0, 0, 0,
				false, false, false, false, 170 },
			{ TEXT("cfp-000043"), TEXT("2.5 m Fairing Barrel"), EPartCategory::Structure,
				ECosmPartShape::Cylinder, 115.0, FVector(2.5, 2.5, 1.15),
				0.0, 0.0, 300.0, 0.0, 0.0, 0, 0, 0, 0, 0,
				false, false, false, false, 300 },
			{ TEXT("cfp-000044"), TEXT("3.75 m Fairing Barrel"), EPartCategory::Structure,
				ECosmPartShape::Cylinder, 300.0, FVector(3.75, 3.75, 1.70),
				0.0, 0.0, 300.0, 0.0, 0.0, 0, 0, 0, 0, 0,
				false, false, false, false, 900 },
			{ TEXT("cfp-000045"), TEXT("1.25 m Fairing Nose Cone"), EPartCategory::Structure,
				ECosmPartShape::Cone, 35.0, FVector(1.25, 1.25, 1.09),
				0.0, 0.0, 300.0, 0.0, 0.0, 0, 0, 0, 0, 0,
				false, false, false, false, 170 },
			{ TEXT("cfp-000046"), TEXT("2.5 m Fairing Nose Cone"), EPartCategory::Structure,
				ECosmPartShape::Cone, 95.0, FVector(2.5, 2.5, 2.05),
				0.0, 0.0, 300.0, 0.0, 0.0, 0, 0, 0, 0, 0,
				false, false, false, false, 260 },
			{ TEXT("cfp-000047"), TEXT("3.75 m Fairing Nose Cone"), EPartCategory::Structure,
				ECosmPartShape::Cone, 280.0, FVector(3.75, 3.75, 3.04),
				0.0, 0.0, 300.0, 0.0, 0.0, 0, 0, 0, 0, 0,
				false, false, false, false, 780 },
			{ TEXT("fin_basic"), TEXT("Basic Fin"), EPartCategory::Wing,
				ECosmPartShape::Wing, 60.0, FVector(0.16, 2.2, 2.6),
				0.0, 0.0, 300.0, 2.5, 0.2 },
			{ TEXT("fin_avionics"), TEXT("Avionics Fin"), EPartCategory::Wing,
				ECosmPartShape::Wing, 100.0, FVector(0.18, 2.8, 3.2),
				0.0, 0.0, 300.0, 3.0, 0.4 },
			{ TEXT("winglet"), TEXT("Winglet"), EPartCategory::Wing,
				ECosmPartShape::Wing, 40.0, FVector(0.12, 1.6, 1.8),
				0.0, 0.0, 300.0, 1.5, 0.6 },
			{ TEXT("strut"), TEXT("Strut Connector"), EPartCategory::Structure,
				ECosmPartShape::Cylinder, 10.0, FVector(0.1, 0.1, 1.0),
				0.0, 0.0, 300.0, 0.0, 0.0, 0, 0, 0, 0, 0,
				false, false, true, false, 50 },
			{ TEXT("parachute"), TEXT("Mk16 Parachute"), EPartCategory::Utility,
				ECosmPartShape::Cone, 100.0, FVector(1.25, 1.25, 1.0),
				0.0, 0.0, 300.0, 0.0, 0.0, 0, 0, 0, 0, 0,
				true, false, false, false, 500, false, 1200.0 },
			{ TEXT("parachute_drogue"), TEXT("Mk2-R Drogue Chute"), EPartCategory::Utility,
				ECosmPartShape::Cone, 40.0, FVector(0.8, 0.8, 0.8),
				0.0, 0.0, 300.0, 0.0, 0.0, 0, 0, 0, 0, 0,
				true, false, false, false, 300, false, 120.0 },
			{ TEXT("parachute_mk25"), TEXT("Mk25 Main Chute"), EPartCategory::Utility,
				ECosmPartShape::Cone, 180.0, FVector(1.6, 1.6, 1.2),
				0.0, 0.0, 300.0, 0.0, 0.0, 0, 0, 0, 0, 0,
				true, false, false, false, 800, false, 1800.0 },

			// ---------------- utility ----------------
			{ TEXT("battery_s"), TEXT("Z-400 Battery"), EPartCategory::Utility,
				ECosmPartShape::Cube, 10.0, FVector(0.5, 0.5, 0.3),
				0.0, 0.0, 300.0, 0.0, 0.0, 0, 400.0 },
			{ TEXT("solar_s"), TEXT("OX-1 Solar Panel"), EPartCategory::Utility,
				ECosmPartShape::Cube, 50.0, FVector(0.5, 0.5, 0.1),
				0.0, 0.0, 300.0, 0.0, 0.0, 0, 0.0, 1.5 },
			{ TEXT("rcs_tank"), TEXT("RCS Tank"), EPartCategory::Utility,
				ECosmPartShape::Cylinder, 200.0, FVector(1.25, 1.25, 1.8),
				500.0, 0.0, 300.0 },
			{ TEXT("rcs_thruster"), TEXT("RCS Thruster Block"), EPartCategory::Utility,
				ECosmPartShape::Cube, 20.0, FVector(0.3, 0.3, 0.2),
				0.0, 0.0, 300.0, 0.0, 0.0, 0, 0.0, 0.0, 1000.0 },
			{ TEXT("landing_leg"), TEXT("LT-1 Landing Leg"), EPartCategory::Utility,
				ECosmPartShape::Cylinder, 100.0, FVector(0.3, 0.3, 1.2),
				0.0, 0.0, 300.0, 0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0,
				false, false, false, true, 250 },
			{ TEXT("ladder"), TEXT("Pegasus Ladder"), EPartCategory::Utility,
				ECosmPartShape::Cube, 10.0, FVector(0.2, 0.2, 1.0) },
			{ TEXT("antenna"), TEXT("Communotron 16"), EPartCategory::Utility,
				ECosmPartShape::Cone, 20.0, FVector(0.2, 0.2, 0.8) },
			{ TEXT("antenna_omni"), TEXT("Omni UHF Antenna"), EPartCategory::Utility,
				ECosmPartShape::Cube, 25.0, FVector(0.25, 0.25, 0.9) },
			{ TEXT("antenna_dish"), TEXT("X-Band Dish"), EPartCategory::Utility,
				ECosmPartShape::Sphere, 120.0, FVector(1.2, 1.2, 0.5) },
			{ TEXT("antenna_relay"), TEXT("S-Band Relay Mast"), EPartCategory::Utility,
				ECosmPartShape::Cylinder, 180.0, FVector(1.0, 1.0, 1.4) },
			{ TEXT("antenna_optical"), TEXT("Optical Deep-Space Terminal"), EPartCategory::Utility,
				ECosmPartShape::Cylinder, 400.0, FVector(2.0, 2.0, 0.8) },
			{ TEXT("docking_s"), TEXT("Clamp-O-Tron Jr."), EPartCategory::Utility,
				ECosmPartShape::Cylinder, 50.0, FVector(0.8, 0.8, 0.3) },
			{ TEXT("docking_m"), TEXT("Clamp-O-Tron"), EPartCategory::Utility,
				ECosmPartShape::Cylinder, 100.0, FVector(1.6, 1.6, 0.4) },

			// ---------------- science ----------------
			{ TEXT("thermo"), TEXT("Thermometer"), EPartCategory::Science,
				ECosmPartShape::Cube, 5.0, FVector(0.2, 0.2, 0.1),
				0.0, 0.0, 300.0, 0.0, 0.0, 0, 0.0, 0.0, 0.0, 5.0 },
			{ TEXT("goo"), TEXT("Mystery Goo"), EPartCategory::Science,
				ECosmPartShape::Sphere, 50.0, FVector(0.6, 0.6, 0.6),
				0.0, 0.0, 300.0, 0.0, 0.0, 0, 0.0, 0.0, 0.0, 10.0 },
			{ TEXT("materials"), TEXT("Materials Bay"), EPartCategory::Science,
				ECosmPartShape::Cube, 200.0, FVector(1.0, 1.0, 0.8),
				0.0, 0.0, 300.0, 0.0, 0.0, 0, 0.0, 0.0, 0.0, 25.0 },

			// ---------------- W1 structure closure (ROSTER 4.2, 21 parts) ----------------
			// Command: micro probe and the 3.75 m crew pod.
			{ TEXT("probe_mini"), TEXT("Micro Probe Core"), EPartCategory::Command,
				ECosmPartShape::Cube, 80.0, FVector(0.625, 0.625, 0.35),
				0.0, 0.0, 300.0, 0.0, 0.0, 0, 60.0, 0.0, 0.0, 0.0,
				false, false, false, false, 600 },
			{ TEXT("pod_mk3"), TEXT("Mk3 Command Pod"), EPartCategory::Command,
				ECosmPartShape::Cylinder, 5200.0, FVector(3.75, 3.75, 1.5),
				0.0, 0.0, 300.0, 0.0, 0.0, 4, 300.0, 0.0, 0.0, 0.0,
				false, false, false, false, 12000 },
			// Fuel tanks: S 0.625, M short/long, XL short.
			{ TEXT("tank_tiny"), TEXT("FL-T100 Tank"), EPartCategory::FuelTank,
				ECosmPartShape::Cylinder, 34.0, FVector(0.625, 0.625, 1.2), 342.0, 0.0, 300.0,
				0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0, false, false, false, false, 200 },
			{ TEXT("tank_m_short"), TEXT("M-3 Tank"), EPartCategory::FuelTank,
				ECosmPartShape::Cylinder, 1100.0, FVector(2.5, 2.5, 3.0), 13695.0, 0.0, 300.0,
				0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0, false, false, false, false, 1300 },
			{ TEXT("tank_m_long"), TEXT("M-9 Tank"), EPartCategory::FuelTank,
				ECosmPartShape::Cylinder, 3400.0, FVector(2.5, 2.5, 9.0), 41086.0, 0.0, 300.0,
				0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0, false, false, false, false, 3600 },
			{ TEXT("tank_l_short"), TEXT("L-4 Tank"), EPartCategory::FuelTank,
				ECosmPartShape::Cylinder, 3800.0, FVector(3.75, 3.75, 4.5), 46221.0, 0.0, 300.0,
				0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0, false, false, false, false, 4000 },
			// Engines: small S, vacuum M, heavy XL, vacuum XL, deep-space Aether.
			{ TEXT("engine_mite"), TEXT("Mite Engine"), EPartCategory::Engine,
				ECosmPartShape::Cone, 50.0, FVector(0.625, 0.625, 0.6),
				0.0, 22000.0, 315.0, 0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0,
				false, false, false, false, 600 },
			{ TEXT("engine_vac_m"), TEXT("Vesta Vacuum Engine"), EPartCategory::Engine,
				ECosmPartShape::Cone, 1800.0, FVector(2.5, 2.5, 3.0),
				0.0, 1500000.0, 376.0, 0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0,
				false, false, false, false, 6500 },
			{ TEXT("engine_heavy"), TEXT("Anvil Engine"), EPartCategory::Engine,
				ECosmPartShape::Cone, 9000.0, FVector(3.75, 3.75, 4.0),
				0.0, 6000000.0, 326.0, 0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0,
				false, false, false, false, 18000 },
			{ TEXT("engine_vac_xl"), TEXT("Void Vacuum Engine"), EPartCategory::Engine,
				ECosmPartShape::Cone, 4800.0, FVector(3.75, 3.75, 3.6),
				0.0, 3600000.0, 384.0, 0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0,
				false, false, false, false, 14000 },
			// Structure: nose cones, adapters, decouplers, fairing, radial decoupler, heavy fin.
			{ TEXT("nose_cone_s"), TEXT("Small Nose Cone"), EPartCategory::Structure,
				ECosmPartShape::Cone, 40.0, FVector(0.625, 0.625, 1.6), 0.0, 0.0, 300.0,
				0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0, false, false, false, false, 200 },
			{ TEXT("nose_cone_xl"), TEXT("Extra-Large Nose Cone"), EPartCategory::Structure,
				ECosmPartShape::Cone, 700.0, FVector(3.75, 3.75, 6.0), 0.0, 0.0, 300.0,
				0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0, false, false, false, false, 1800 },
			{ TEXT("adapter_s"), TEXT("1.25 to 0.625 Adapter"), EPartCategory::Structure,
				ECosmPartShape::Cone, 60.0, FVector(1.25, 1.25, 1.4), 0.0, 0.0, 300.0,
				0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0, false, false, false, false, 300 },
			{ TEXT("adapter_l"), TEXT("3.75 to 2.5 Adapter"), EPartCategory::Structure,
				ECosmPartShape::Cone, 450.0, FVector(3.75, 3.75, 1.6), 0.0, 0.0, 300.0,
				0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0, false, false, false, false, 1200 },
			{ TEXT("decoupler_tiny"), TEXT("TD-06 Decoupler"), EPartCategory::Structure,
				ECosmPartShape::Cylinder, 30.0, FVector(0.625, 0.625, 0.4), 0.0, 0.0, 300.0,
				0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0, false, true, false, false, 300 },
			{ TEXT("decoupler_xl"), TEXT("TD-37 Decoupler"), EPartCategory::Structure,
				ECosmPartShape::Cylinder, 450.0, FVector(3.75, 3.75, 1.0), 0.0, 0.0, 300.0,
				0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0, false, true, false, false, 1600 },
			{ TEXT("fairing_xl"), TEXT("3.75 m Fairing Interface Ring"), EPartCategory::Structure,
				ECosmPartShape::Cylinder, 220.0, FVector(3.75, 3.75, 0.26), 0.0, 0.0, 300.0,
				0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0, false, false, false, false, 720, true },
			{ TEXT("radial_decoupler"), TEXT("Radial Decoupler"), EPartCategory::Structure,
				ECosmPartShape::Cylinder, 60.0, FVector(0.4, 0.4, 1.2), 0.0, 0.0, 300.0,
				0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0, false, true, false, false, 500 },
			{ TEXT("fin_large"), TEXT("Heavy Fin"), EPartCategory::Wing,
				ECosmPartShape::Wing, 200.0, FVector(0.25, 3.2, 4.0), 0.0, 0.0, 300.0,
				8.0, 0.25, 0, 0.0, 0.0, 0.0, 0.0, false, false, false, false, 600 },
			// Utility: large docking port and the XL RCS block.
			{ TEXT("docking_l"), TEXT("Clamp-O-Tron Sr."), EPartCategory::Utility,
				ECosmPartShape::Cylinder, 150.0, FVector(2.5, 2.5, 0.5), 0.0, 0.0, 300.0,
				0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0, false, false, false, false, 900 },
			{ TEXT("rcs_thruster_l"), TEXT("RCS Block XL"), EPartCategory::Utility,
				ECosmPartShape::Cube, 40.0, FVector(0.4, 0.4, 0.4), 0.0, 0.0, 300.0,
				0.0, 0.0, 0, 0.0, 0.0, 2000.0, 0.0, false, false, false, false, 700 },

			// ---------------- W2 recovery chain (ROSTER 4.2, 8 parts) ----------------
			// Heat shields: cut stagnation heat and survive a hot entry.
			{ TEXT("heat_shield_s"), TEXT("1.25 m Heat Shield"), EPartCategory::Structure,
				ECosmPartShape::Cylinder, 280.0, FVector(1.25, 1.25, 0.4), 0.0, 0.0, 300.0,
				0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0, false, false, false, false, 900,
				false, 0.0, 8.0, true },
			{ TEXT("heat_shield_m"), TEXT("2.5 m Heat Shield"), EPartCategory::Structure,
				ECosmPartShape::Cylinder, 1000.0, FVector(2.5, 2.5, 0.5), 0.0, 0.0, 300.0,
				0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0, false, false, false, false, 1600,
				false, 0.0, 8.0, true },
			{ TEXT("heat_shield_xl"), TEXT("3.75 m Heat Shield"), EPartCategory::Structure,
				ECosmPartShape::Cylinder, 2200.0, FVector(3.75, 3.75, 0.6), 0.0, 0.0, 300.0,
				0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0, false, false, false, false, 2800,
				false, 0.0, 8.0, true },
			// Parachutes: rated canopy area drives the drag term.
			{ TEXT("parachute_s"), TEXT("Mk10 Parachute"), EPartCategory::Utility,
				ECosmPartShape::Cylinder, 60.0, FVector(0.625, 0.625, 0.6), 0.0, 0.0, 300.0,
				0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0, true, false, false, false, 400, false, 250.0 },
			{ TEXT("parachute_l"), TEXT("Mk25-XL Chute"), EPartCategory::Utility,
				ECosmPartShape::Cylinder, 300.0, FVector(2.5, 2.5, 1.6), 0.0, 0.0, 300.0,
				0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0, true, false, false, false, 900, false, 3500.0 },
			{ TEXT("parachute_xl"), TEXT("Mk40 Heavy Chute"), EPartCategory::Utility,
				ECosmPartShape::Cylinder, 600.0, FVector(3.75, 3.75, 2.0), 0.0, 0.0, 300.0,
				0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0, true, false, false, false, 1500, false, 6000.0 },
			// Landing legs: taller tolerance plus a softer contact spring.
			{ TEXT("landing_leg_m"), TEXT("LT-2 Landing Leg"), EPartCategory::Utility,
				ECosmPartShape::Cylinder, 250.0, FVector(0.4, 0.4, 2.0), 0.0, 0.0, 300.0,
				0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0, false, false, false, true, 600,
				false, 0.0, 18.0 },
			{ TEXT("landing_leg_xl"), TEXT("LT-3 Heavy Leg"), EPartCategory::Utility,
				ECosmPartShape::Cylinder, 500.0, FVector(0.5, 0.5, 2.8), 0.0, 0.0, 300.0,
				0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0, false, false, false, true, 1100,
				false, 0.0, 22.0 },

			// ---------------- W3 power (ROSTER 4.2, 2 parts) + deep-space power ----------------
			{ TEXT("battery_l"), TEXT("Z-2000 Battery"), EPartCategory::Utility,
				ECosmPartShape::Cube, 40.0, FVector(0.8, 0.8, 0.5), 0.0, 0.0, 300.0,
				0.0, 0.0, 0, 2000.0, 0.0, 0.0, 0.0, false, false, false, false, 800 },
			{ TEXT("solar_l"), TEXT("OX-4 Solar Array"), EPartCategory::Utility,
				ECosmPartShape::Cube, 120.0, FVector(1.2, 1.2, 0.1), 0.0, 0.0, 300.0,
				0.0, 0.0, 0, 0.0, 6.0, 0.0, 0.0, false, false, false, false, 1200 },
			{ TEXT("battery_xl"), TEXT("Z-10000 Battery"), EPartCategory::Utility,
				ECosmPartShape::Cube, 200.0, FVector(2.0, 2.0, 0.8), 0.0, 0.0, 300.0,
				0.0, 0.0, 0, 10000.0, 0.0, 0.0, 0.0, false, false, false, false, 2600 },
			{ TEXT("solar_xl"), TEXT("OX-8 Solar Wing"), EPartCategory::Utility,
				ECosmPartShape::Cube, 360.0, FVector(2.4, 2.4, 0.12), 0.0, 0.0, 300.0,
				0.0, 0.0, 0, 0.0, 24.0, 0.0, 0.0, false, false, false, false, 3600 },

			// ---------------- CF25R batch-2 staging (M1 structure quartet + ATL-1 + quad RCS) ----------------
			{ TEXT("cfp-000002"), TEXT("2.5 m Payload Attach Fitting"), EPartCategory::Structure,
				ECosmPartShape::Cylinder, 180.0, FVector(2.5, 2.5, 0.45), 0.0, 0.0, 300.0,
				0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0, false, false, false, false, 900 },
			{ TEXT("cfp-000004"), TEXT("2.5 m Interstage Adapter"), EPartCategory::Structure,
				ECosmPartShape::Cylinder, 420.0, FVector(2.5, 2.5, 1.2), 0.0, 0.0, 300.0,
				0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0, false, false, false, false, 1600 },
			{ TEXT("cfp-000005"), TEXT("2.5 m Boattail"), EPartCategory::Structure,
				ECosmPartShape::Cylinder, 260.0, FVector(2.5, 2.5, 0.9), 0.0, 0.0, 300.0,
				0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0, false, false, false, false, 1100 },
			{ TEXT("cfp-000006"), TEXT("2.5 m Class Grid Fin"), EPartCategory::Wing,
				ECosmPartShape::Wing, 95.0, FVector(0.318, 1.5775, 1.115), 0.0, 0.0, 300.0,
				0.5, 0.15, 0, 0.0, 0.0, 0.0, 0.0, false, false, false, false, 650 },
			// cfp-000048: ATL-1 landing leg. The Chaos/analytic leg contact
			// reaches LegStrokeM below the leg proxy box; shift the authored
			// deployed mesh down the same stroke so the foot pad meets terrain.
			{ TEXT("cfp-000048"), TEXT("ATL-1 Telescopic Landing Leg"), EPartCategory::Utility,
				ECosmPartShape::Cylinder, 420.0, FVector(1.5982, 0.5, 2.8656), 0.0, 0.0, 300.0,
				0.0, 0.0, 0, 0.0, 0.0, 0.0, 0.0, false, false, false, true, 1500,
				false, 0.0, 22.0 },
			// cfp-000049: quad RCS block. RcsThrustN is per jet in
			// CosmRcs::BuildJets; the four nozzles fire +Z/-Z/+Y/-Y canted 35 deg
			// outboard (+X) as authored in Art/CF25R/cfp-000049/mechanisms.json.
			// Gameplay thrust is tuned to 3000 N/jet (model plate reads 4 x 220 N)
			// so a 38 t lander has usable translation authority (~0.10-0.26 m/s^2).
			{ TEXT("cfp-000049"), TEXT("Quad RCS Nozzle Block"), EPartCategory::Utility,
				ECosmPartShape::Cube, 38.0, FVector(0.3125, 0.5017, 0.5017), 0.0, 0.0, 300.0,
				0.0, 0.0, 0, 0.0, 0.0, 3000.0, 0.0, false, false, false, false, 850 },

			// ---------------- aircraft test article (first non-rocket vehicle) ----------------
			// Single-piece F-35A: iairforce.com/f-35/specification airframe (15.4 m class, 10.7 m span,
			// 42.7 m2 wing) with 8,390 kg internal fuel and a 191.3 kN F135-PW-100 class turbofan.
			{ TEXT("f35a"), TEXT("F-35A Lightning II"), EPartCategory::Command,
				ECosmPartShape::Aircraft, 9980.0, FVector(3.323, 10.722, 15.670),
				8390.0, 191300.0, 1200.0, 42.7, 1.0, 1, 100.0, 0.0, 0.0, 0.0,
				false, false, false, false, 90000 },
			// F/A-18D Hornet: NAVAIR / NASA TM 107601 envelope (4.66 m high, 11.43 m bare
			// span, 17.07 m long), 400 ft2 wing (37.16 m2), 23,050 lb empty, 10,860 lb
			// internal fuel, two F404-GE-402 engines (2 x 78.7 kN afterburner).
			{ TEXT("fa18d"), TEXT("F/A-18D Hornet"), EPartCategory::Command,
				ECosmPartShape::Aircraft, 10455.0, FVector(4.660, 11.430, 17.067),
				4925.0, 157400.0, 1500.0, 37.16, 1.0, 2, 120.0, 0.0, 0.0, 0.0,
				false, false, false, false, 72000 },
		};
		return Data;
	}
}

namespace
{
	void ConfigureAntenna(UPartDefinition* Part, FName Id)
	{
		if (!Part)
		{
			return;
		}
		FCosmAntennaSpec Spec;
		if (Id == TEXT("antenna"))
		{
			Spec.Band = TEXT("UHF");
			Spec.FrequencyHz = 437.0e6;
			Spec.TxPowerW = 5.0;
			Spec.TxGainDbi = 2.0;
			Spec.RxGainDbi = 2.0;
			Spec.BandwidthHz = 50.0e3;
			Spec.RequiredSnrDb = 3.0;
			Spec.MaxRangeM = 5.0e6;
		}
		else if (Id == TEXT("antenna_omni"))
		{
			Spec.Band = TEXT("UHF");
			Spec.FrequencyHz = 437.0e6;
			Spec.TxPowerW = 5.0;
			Spec.TxGainDbi = 3.0;
			Spec.RxGainDbi = 3.0;
			Spec.BandwidthHz = 100.0e3;
			Spec.RequiredSnrDb = 3.0;
			Spec.MaxRangeM = 1.0e7;
		}
		else if (Id == TEXT("antenna_dish"))
		{
			Spec.Band = TEXT("X");
			Spec.FrequencyHz = 8.4e9;
			Spec.TxPowerW = 50.0;
			Spec.TxGainDbi = 32.0;
			Spec.RxGainDbi = 32.0;
			Spec.BandwidthHz = 10.0e6;
			Spec.RequiredSnrDb = 3.0;
			Spec.MaxRangeM = 5.0e9;
			// Directional X-band dish: roughly +X on the craft. Wide 60-degree
			// half-power beam keeps it forgiving; the other antenna parts stay
			// isotropic so existing relay/optical/stress paths are unchanged.
			Spec.BeamwidthDeg = 60.0;
			Spec.BoresightLocal = FVector(1.0, 0.0, 0.0);
			Spec.bBodyFixed = true;
		}
		else if (Id == TEXT("antenna_relay"))
		{
			Spec.Band = TEXT("S");
			Spec.FrequencyHz = 2.2e9;
			Spec.TxPowerW = 60.0;
			Spec.TxGainDbi = 30.0;
			Spec.RxGainDbi = 30.0;
			Spec.BandwidthHz = 5.0e6;
			Spec.RequiredSnrDb = 3.0;
			Spec.bCanRelay = true;
			Spec.MaxRangeM = 5.0e7;
		}
		else if (Id == TEXT("antenna_optical"))
		{
			Spec.Band = TEXT("OPT");
			Spec.FrequencyHz = 1.934e14; // 1550 nm
			Spec.TxPowerW = 1000.0;
			Spec.TxGainDbi = 95.0;
			Spec.RxGainDbi = 95.0;
			Spec.BandwidthHz = 1000.0;
			Spec.RequiredSnrDb = 0.0;
			Spec.bCanRelay = true;
			Spec.MaxRangeM = 1.0e13;
		}
		else
		{
			return;
		}
		Part->Antenna = Spec;
	}
}

namespace
{
	void ConfigureFairingPart(UPartDefinition* Part, FName Id)
	{
		if (!Part)
		{
			return;
		}
		auto Ring = [Part](float LegacyHeightM, float LegacyMassKg)
		{
			Part->FairingRole = ECosmFairingPartRole::InterfaceRing;
			Part->bFairing = true;
			Part->FairingLegacyHeightM = LegacyHeightM;
			Part->FairingLegacyMassKg = LegacyMassKg;
		};
		auto Section = [Part](ECosmFairingPartRole Role)
		{
			Part->FairingRole = Role;
			Part->bFairing = false;
		};
		if (Id == TEXT("fairing_s")) { Ring(2.2f, 120.0f); }
		else if (Id == TEXT("fairing_m")) { Ring(3.4f, 320.0f); }
		else if (Id == TEXT("fairing_xl")) { Ring(5.0f, 800.0f); }
		else if (Id == TEXT("cfp-000042") || Id == TEXT("cfp-000043") || Id == TEXT("cfp-000044"))
		{
			Section(ECosmFairingPartRole::Barrel);
		}
		else if (Id == TEXT("cfp-000045") || Id == TEXT("cfp-000046") || Id == TEXT("cfp-000047"))
		{
			Section(ECosmFairingPartRole::Nose);
		}
	}
}

namespace
{
	// Actual-model triangle silhouette reference areas (generated by
	// Tools/PartStudio/model_consistency.py into CosmModelAeroAreas.inl).
	#include "CosmModelAeroAreas.inl"

	// Modelled top diameter of each tapered/cone part (from the GLB radial profile;
	// procedural fairing nose cones use a small tip diameter).  Drives the round
	// rigid-body hull (COM/inertia/contact/Chaos) without changing the AeroShape branch.
	struct FCosmModelConeHull { const TCHAR* Id; double TopDiameterM; };
	const FCosmModelConeHull GCosmModelConeHulls[] = {
		{ TEXT("antenna"), 0.0146 },
		{ TEXT("cfp-000045"), 0.0500 },
		{ TEXT("cfp-000046"), 0.1000 },
		{ TEXT("cfp-000047"), 0.1500 },
		{ TEXT("engine_aether"), 2.4676 },
		{ TEXT("engine_forge"), 2.4840 },
		{ TEXT("engine_heavy"), 3.5550 },
		{ TEXT("engine_kestrel"), 1.0590 },
		{ TEXT("engine_mainsail"), 1.6026 },
		{ TEXT("engine_mite"), 0.6168 },
		{ TEXT("engine_reliant"), 1.2832 },
		{ TEXT("engine_spark"), 0.5922 },
		{ TEXT("engine_terrier"), 0.8472 },
		{ TEXT("engine_vac_m"), 1.9550 },
		{ TEXT("engine_vac_xl"), 2.9326 },
		{ TEXT("nose_cone"), 0.3870 },
		{ TEXT("nose_cone_l"), 0.7448 },
		{ TEXT("nose_cone_s"), 0.1550 },
		{ TEXT("nose_cone_xl"), 1.1610 },
		{ TEXT("parachute"), 0.7390 },
		{ TEXT("parachute_drogue"), 0.3024 },
		{ TEXT("parachute_mk25"), 1.0420 },
	};

	/** Align rigid-body and aero reference geometry with the modeled CF25R mesh. */
	void ConfigureModelGeometry(UPartDefinition* Part, FName PartId)
	{
		if (!Part) { return; }
		FCosmPartPhysicsSpec& P = Part->Physics;
		if (PartId == TEXT("f35a"))
		{
			// Symmetric 15-hull airframe from Art/CF25R/f35a/f35a_collision_hulls.json
			// (embedded in CosmF35ACollisionHulls.inl). Authored CG/inertia stay
			// untouched; the hulls drive contact corners, support queries and the
			// Chaos compound instead of the old 3.32 x 10.72 x 15.67 m box.
			P.HullShapes.Reset();
			for (const CosmF35ACollisionHulls::FHullRange& Range : CosmF35ACollisionHulls::GHulls)
			{
				FCosmCollisionHull& Hull = P.HullShapes.AddDefaulted_GetRef();
				Hull.VolumeM3 = Range.VolumeM3;
				Hull.VerticesM.Reserve(Range.Count);
				for (int32 I = 0; I < Range.Count; ++I)
				{
					const double* V = CosmF35ACollisionHulls::GPoints[Range.First + I];
					Hull.VerticesM.Add(FVector(V[0], V[1], V[2]));
				}
			}
		}
		if (PartId == TEXT("fa18d"))
		{
			// Symmetric 21-hull airframe from Art/CF25R/fa18d/fa18d_collision_hulls.json
			// (embedded in CosmFA18DCollisionHulls.inl): fuselage stations, intakes,
			// LEX, inner/outer wings, stabilators, fins, two nozzles and three gear groups.
			P.HullShapes.Reset();
			for (const CosmFA18DCollisionHulls::FHullRange& Range : CosmFA18DCollisionHulls::GHulls)
			{
				FCosmCollisionHull& Hull = P.HullShapes.AddDefaulted_GetRef();
				Hull.VolumeM3 = Range.VolumeM3;
				Hull.VerticesM.Reserve(Range.Count);
				for (int32 I = 0; I < Range.Count; ++I)
				{
					const double* V = CosmFA18DCollisionHulls::GPoints[Range.First + I];
					Hull.VerticesM.Add(FVector(V[0], V[1], V[2]));
				}
			}
		}
		if (P.AeroShape == ECosmPartShape::Sphere && P.CollisionProxy == ECosmCollisionProxy::Box)
		{
			// Remaining Sphere parts (X-Band dish, Mystery Goo) are solid ellipsoids
			// matching SizeM; aero keeps the Sphere branch.
			P.ConfigureEllipsoid();
		}
		for (const CosmWingCollisionHulls::FHull& WingHull : CosmWingCollisionHulls::GHulls)
		{
			if (PartId != FName(WingHull.Id)) { continue; }
			// Wing/fin/grid-fin rigid proxy follows the modeled GLB convex hull
			// (volumes and COM/inertia integrated from the same hull).
			FCosmCollisionHull& Hull = P.HullShapes.AddDefaulted_GetRef();
			Hull.VolumeM3 = WingHull.VolumeM3;
			Hull.VerticesM.Reserve(WingHull.Count);
			for (int32 I = 0; I < WingHull.Count; ++I)
			{
				const double* V = CosmWingCollisionHulls::GPoints[WingHull.First + I];
				Hull.VerticesM.Add(FVector(V[0], V[1], V[2]));
			}
			P.CenterOfMassM = FVector(WingHull.ComX, WingHull.ComY, WingHull.ComZ);
			P.InertiaDiagKgM2 = FVector(WingHull.IxxPerKg, WingHull.IyyPerKg, WingHull.IzzPerKg) * P.DryMassKg;
			break;
		}
		for (const FCosmModelConeHull& C : GCosmModelConeHulls)
		{
			if (PartId == FName(C.Id)) { P.ConfigureRoundHull(C.TopDiameterM); break; }
		}
		if (P.AeroShape == ECosmPartShape::Cylinder && P.CollisionProxy == ECosmCollisionProxy::Box
			&& FMath::IsNearlyEqual(P.SizeM.X, P.SizeM.Y, 1.0e-3 * P.SizeM.X) && P.SizeM.Z > 0.0)
		{
			P.ConfigureRoundHull(P.SizeM.X);
		}
		// Parts whose single analytic proxy overestimated the GLB convex hull
		// by >25% switch to the generated two-band convex decomposition
		// (pods, engines, heat shields, hollow/stepped hardware).
		for (const CosmPartMultiHulls::FPartRange& Multi : CosmPartMultiHulls::GParts)
		{
			if (PartId != FName(Multi.Id)) { continue; }
			P.HullShapes.Reset();
			for (int32 H = 0; H < Multi.HullCount; ++H)
			{
				const CosmPartMultiHulls::FHullRange& Range = CosmPartMultiHulls::GHulls[Multi.FirstHull + H];
				FCosmCollisionHull& Hull = P.HullShapes.AddDefaulted_GetRef();
				Hull.VolumeM3 = Range.VolumeM3;
				Hull.VerticesM.Reserve(Range.Count);
				for (int32 I = 0; I < Range.Count; ++I)
				{
					const double* V = CosmPartMultiHulls::GPoints[Range.First + I];
					Hull.VerticesM.Add(FVector(V[0], V[1], V[2]));
				}
			}
			P.CenterOfMassM = FVector(Multi.ComX, Multi.ComY, Multi.ComZ);
			P.InertiaDiagKgM2 = FVector(Multi.IxxPerKg, Multi.IyyPerKg, Multi.IzzPerKg) * P.DryMassKg;
			break;
		}
		for (const FCosmModelAeroArea& A : GCosmModelAeroAreas)
		{
			if (PartId == FName(A.Id))
			{
				P.AeroAxialAreaM2 = A.Axial;
				P.AeroSideAreaXM2 = A.SideX;
				P.AeroSideAreaYM2 = A.SideY;
				break;
			}
		}
	}
}
void CosmPartCatalog::BindGeneratedVisual(UPartDefinition& Part, FName MeshId)
{
	BindCF25Visual(Part, MeshId);
}

void CosmPartCatalog::ConfigureThermalDefaults(UPartDefinition& Part)
{
	if (!Part.HasTank() && !Part.HasEngine() && !Part.bIsCommand) { return; }
	// Keep an authored model intact, including zero coupling or a disabled heat source.
	if (Part.CoreSpecificHeatJPerKgK != 0.0 || Part.CoreConductanceWPerK != 0.0
		|| Part.InternalHeatW != 0.0 || Part.EngineHeatW != 0.0) { return; }
	// Gameplay calibration. Scale the weak skin-to-core link with the footprint.
	const double FootprintM2 = FMath::Max(1.0, Part.Physics.SizeM.X * Part.Physics.SizeM.Y);
	Part.CoreSpecificHeatJPerKgK = Part.HasEngine() ? 500.0 : 900.0;
	Part.CoreConductanceWPerK = FootprintM2 * (Part.HasEngine() ? 4.0 : 1.0);
	Part.InternalHeatW = Part.bIsCommand ? 20.0 + 60.0 * Part.CrewCapacity : 0.0;
	Part.EngineHeatW = Part.HasEngine() ? 0.02 * Part.Engine.MaxThrustN : 0.0;
}

const TArray<FName>& CosmPartCatalog::GetPartIds()
{
	static TArray<FName> Ids;
	if (Ids.Num() != Seeds().Num())
	{
		Ids.Reset();
		for (const FPartSeed& Seed : Seeds())
		{
			Ids.Add(FName(Seed.Id));
		}
	}
	return Ids;
}

UPartDefinition* CosmPartCatalog::CreatePart(UObject* Outer, FName PartId)
{
	if (!Outer)
	{
		return nullptr;
	}
	for (const FPartSeed& Seed : Seeds())
	{
		if (PartId != FName(Seed.Id))
		{
			continue;
		}

		UPartDefinition* Part = NewObject<UPartDefinition>(Outer);
		Part->PartId = PartId;
		Part->DisplayName = FText::FromString(Seed.Name);
		Part->Category = Seed.Category;
		Part->Physics.AeroShape = Seed.Shape;
		Part->Physics.DryMassKg = Seed.DryMassKg;
		Part->Physics.SizeM = Seed.DimsM;
		Part->Physics.CenterOfMassM = FVector::ZeroVector;
		if (PartId == TEXT("f35a"))
		{
			// Single-piece F-35A Lightning II: all values are calibrated in
			// Docs/Verification/F35A_AIRCRAFT_2026-12-29.md. The mesh envelope is
			// 3.323 m (gear-up) x 10.722 m span x 15.670 m long; the aerodynamic
			// reference stays the iairforce wing area 42.7 m2 / 4.17 m MAC.
			// CG sits at 35% MAC, 0.735 m aft of the bounding-box centre.
			Part->Physics.CenterOfMassM = FVector(0.0, 0.0, -0.735);
			// Authored about dry mass; wet (100% fuel) moments become 330k yaw /
			// 175k pitch / 80k roll kg*m2 at the 18,370 kg loaded mass.
			// k ≈ 4.2 m yaw, 3.1 m pitch, 2.1 m roll about the loaded CG.
			Part->Physics.InertiaDiagKgM2 = FVector(179300.0, 95080.0, 43460.0);
			FCosmPartAircraftSpec& Ac = Part->Physics.Aircraft;
			Ac.MACM = 4.17;
			Ac.ZeroLiftDragAreaM2 = 0.9394;   // Cd0 0.022 x 42.7 m2
			Ac.WaveDragAreaM2 = 1.281;        // +0.030 Cd transonic hump near M 1.05
			Ac.LiftSlopePerRad = 3.6;
			Ac.StallAoADeg = 20.0;
			Ac.MaxLiftCoeff = 1.25;
			Ac.InducedDragFactor = 1.0;
			Ac.WingACOffsetM = 0.417;         // 10% MAC ahead of the 35% MAC CG
			Ac.TailAreaM2 = 10.5;
			Ac.TailArmM = 5.0;
			Ac.TailLiftSlopePerRad = 3.6;
			Ac.DownwashGradient = 0.30;
			Ac.SideAreaM2 = 23.0;
			Ac.VertTailAreaM2 = 6.0;
			Ac.VertTailLiftSlopePerRad = 2.8;
			Ac.RollDampingCoeff = 0.35;
			Ac.PitchDampingCoeff = 5.0;
			// Tricycle landing gear contact points in part metres (+X up, +Y span,
			// +Z nose): nose wheel and two main wheels. Main wheels are 0.30 m
			// lower in the part frame than the nose wheel, giving a 2.6 deg
			// nose-up stance on flat ground for runway rollout.
			Ac.LandingGearPointsM = {
				FVector(-2.56, 0.0, 4.60),
				FVector(-2.26, 1.20, -2.10),
				FVector(-2.26, -1.20, -2.10)
			};
			Ac.LandingGearRollingFriction = 0.04;
			Ac.LandingGearBrakeFriction = 0.35;
			Ac.LandingGearWheelRadiusM = 0.28;
			// Distributed airframe components (part metres: +X up, +Y right span,
			// +Z nose). Geometry follows the modeled F-35A envelope (15.67 m long,
			// 10.72 m span, 3.32 m gear-up height) and the calibrated totals above:
			// wing 42.7 m2 with the area-weighted AC 0.417 m ahead of CG, tail
			// 10.5 m2 at 5.0 m arm, twin canted fins 6.0 m2, side area 23.0 m2,
			// Cd0*S 0.9394 m2 and wave-drag area 1.281 m2.
			const auto RotX = [](double Deg) { return FQuat(FVector(1.0, 0.0, 0.0), FMath::DegreesToRadians(Deg)); };
			const auto RotZ = [](double Deg) { return FQuat(FVector(0.0, 0.0, 1.0), FMath::DegreesToRadians(Deg)); };
			const auto AddComp = [&Ac](const TCHAR* Name, ECosmAirframeComponent Kind, const FVector& Center,
				const FVector& Size, const FQuat& Orientation, double Area, double Side, double Drag, double Wave)
			{
				FCosmAirframeComponent& C = Ac.Components.AddDefaulted_GetRef();
				C.Name = FName(Name);
				C.Kind = Kind;
				C.CenterM = Center;
				C.AeroCenterM = Center;
				C.SizeM = Size;
				C.Orientation = Orientation;
				C.AreaM2 = Area;
				C.SideAreaM2 = Side;
				C.DragAreaM2 = Drag;
				C.WaveDragAreaM2 = Wave;
			};
			// Wave-drag area 1.281 m2: fuselage/nozzle 0.441, wings 0.560, tail
			// surfaces 0.280 (stabilators 0.08 each, fins 0.06 each). Total is
			// unchanged from the single-piece calibrations; distributing part of it
			// to the tail makes their transonic/supersonic wave drag and trim drag
			// explicit (SU2 validation 2026-12-30 flagged the missing tail drag).
			AddComp(TEXT("FuselageNose"), ECosmAirframeComponent::Fuselage, FVector(0.0, 0.0, 5.55), FVector(1.10, 1.30, 4.10), FQuat::Identity, 0.0, 5.0, 0.10, 0.08);
			AddComp(TEXT("FuselageCockpit"), ECosmAirframeComponent::Fuselage, FVector(0.20, 0.0, 3.00), FVector(1.72, 2.35, 2.90), FQuat::Identity, 0.0, 4.0, 0.12, 0.08);
			AddComp(TEXT("FuselageCenter"), ECosmAirframeComponent::Fuselage, FVector(0.0, 0.0, -0.50), FVector(1.85, 2.15, 3.90), FQuat::Identity, 0.0, 9.0, 0.24, 0.12);
			AddComp(TEXT("FuselageAft"), ECosmAirframeComponent::Fuselage, FVector(-0.05, 0.0, -4.20), FVector(1.55, 1.85, 3.90), FQuat::Identity, 0.0, 4.0, 0.20, 0.10);
			AddComp(TEXT("Nozzle"), ECosmAirframeComponent::Nozzle, FVector(0.0, 0.0, -6.95), FVector(1.05, 1.05, 1.80), FQuat::Identity, 0.0, 1.0, 0.08, 0.061);
			AddComp(TEXT("IntakeR"), ECosmAirframeComponent::Intake, FVector(-0.02, 1.42, 2.35), FVector(0.92, 0.72, 2.70), FQuat::Identity, 0.0, 0.0, 0.0, 0.0);
			AddComp(TEXT("IntakeL"), ECosmAirframeComponent::Intake, FVector(-0.02, -1.42, 2.35), FVector(0.92, 0.72, 2.70), FQuat::Identity, 0.0, 0.0, 0.0, 0.0);
			AddComp(TEXT("LERXR"), ECosmAirframeComponent::LERX, FVector(0.0, 1.35, 2.60), FVector(0.14, 0.72, 3.40), RotX(-35.0), 0.0, 0.0, 0.0, 0.0);
			AddComp(TEXT("LERXL"), ECosmAirframeComponent::LERX, FVector(0.0, -1.35, 2.60), FVector(0.14, 0.72, 3.40), RotX(35.0), 0.0, 0.0, 0.0, 0.0);
			AddComp(TEXT("WingInnerR"), ECosmAirframeComponent::Wing, FVector(-0.32, 1.86, 0.05), FVector(0.24, 2.78, 4.40), RotX(-4.0), 12.5, 0.0, 0.06, 0.15);
			AddComp(TEXT("WingInnerL"), ECosmAirframeComponent::Wing, FVector(-0.32, -1.86, 0.05), FVector(0.24, 2.78, 4.40), RotX(4.0), 12.5, 0.0, 0.06, 0.15);
			AddComp(TEXT("WingOuterR"), ECosmAirframeComponent::Wing, FVector(-0.36, 3.90, -0.84), FVector(0.16, 2.20, 2.90), RotX(-15.0), 8.85, 0.0, 0.0397, 0.13);
			AddComp(TEXT("WingOuterL"), ECosmAirframeComponent::Wing, FVector(-0.36, -3.90, -0.84), FVector(0.16, 2.20, 2.90), RotX(15.0), 8.85, 0.0, 0.0397, 0.13);
			AddComp(TEXT("StabilatorR"), ECosmAirframeComponent::Stabilator, FVector(-0.12, 1.95, -5.735), FVector(0.18, 2.70, 2.40), RotX(-10.0), 5.25, 0.0, 0.0, 0.08);
			AddComp(TEXT("StabilatorL"), ECosmAirframeComponent::Stabilator, FVector(-0.12, -1.95, -5.735), FVector(0.18, 2.70, 2.40), RotX(10.0), 5.25, 0.0, 0.0, 0.08);
			AddComp(TEXT("VerticalTailR"), ECosmAirframeComponent::VerticalTail, FVector(0.50, 1.42, -5.735), FVector(2.45, 0.16, 2.10), RotZ(25.0), 3.00, 0.0, 0.0, 0.06);
			AddComp(TEXT("VerticalTailL"), ECosmAirframeComponent::VerticalTail, FVector(0.50, -1.42, -5.735), FVector(2.45, 0.16, 2.10), RotZ(-25.0), 3.00, 0.0, 0.0, 0.06);
			// 191.3 kN is the sea-level static F135-PW-100 afterburner rating;
			// thrust lapses with flight Mach and density in AVessel.
			Part->Engine.bAirBreathing = true;
			// Thrust-vectoring nozzle: +/-20 deg pitch/yaw at 60 deg/s. The
			// force is applied at the modeled nozzle pivot (Nozzle component at
			// z = -6.95 m), giving the real vectoring moment arm about the CG.
			Part->Engine.GimbalRangeDeg = 20.0;
			Part->Engine.GimbalRateDegPerSec = 60.0;
			Ac.NozzlePivotM = FVector(0.0, 0.0, -6.95);
		}
		if (PartId == TEXT("fa18d"))
		{
			// Single-piece F/A-18D Hornet. Sources and calibrations are recorded in
			// Docs/Verification/FA18D_AIRCRAFT_2026-12-31.md.  The 4.660 x 11.430 x
			// 17.067 m envelope is the rest-pose mesh (gear down, wings spread);
			// 37.16 m2 wing and 3.512 m MAC are NASA TM 107601 F/A-18 reference values.
			// CG sits 1% MAC aft of the 25% MAC wing aerodynamic centre (z = -1.794 m),
			// giving about 14% static margin with the 8.18 m2 stabilators.
			Part->Physics.CenterOfMassM = FVector(-0.35, 0.0, -1.83);
			// Authored about dry mass (10,455 kg); wet (15,380 kg) moments become
			// 311k yaw / 188k pitch / 41.9k roll kg*m2 (radii ~4.5 / 3.5 / 1.65 m).
			Part->Physics.InertiaDiagKgM2 = FVector(211500.0, 127800.0, 28500.0);
			FCosmPartAircraftSpec& Ac = Part->Physics.Aircraft;
			Ac.MACM = 3.512;
			Ac.ZeroLiftDragAreaM2 = 0.855;
			Ac.WaveDragAreaM2 = 1.120;
			// 3.38 (was 3.3) compensates the ~1/cos(sweep) local-frame reduction of the
			// real-geometry swept panels so the clean CL(6 deg)/CLmax stay on the
			// calibrated F/A-18D curve (see FA18D_REAL_AERO_OPTIMIZATION_2026-12-31.md).
			Ac.LiftSlopePerRad = 3.38;
			Ac.StallAoADeg = 22.0;
			Ac.MaxLiftCoeff = 1.35;
			Ac.InducedDragFactor = 1.0;
			Ac.WingACOffsetM = 0.036;          // area-weighted wing AC ahead of CG
			Ac.TailAreaM2 = 8.18;
			Ac.TailArmM = 4.95;
			Ac.TailLiftSlopePerRad = 2.6;
			Ac.DownwashGradient = 0.32;
			Ac.SideAreaM2 = 24.0;
			Ac.VertTailAreaM2 = 9.662;
			Ac.VertTailLiftSlopePerRad = 2.4;
			Ac.RollDampingCoeff = 0.45;
			Ac.PitchDampingCoeff = 2.0;
			Ac.bFlightControlSurfaces = true;
			// Tricycle gear measured from the model wheel bottoms: nose pair at
			// Z=+2.983 m (Y=+-0.174) and main pair at Z=-3.067 m (Y=+-1.555), all
			// touching X=-2.324 m in the rest pose.  Wheelbase 6.05 m, track 3.11 m.
			Ac.LandingGearPointsM = {
				FVector(-2.324, 0.174, 2.983),
				FVector(-2.324, -0.174, 2.983),
				FVector(-2.324, 1.555, -3.067),
				FVector(-2.324, -1.555, -3.067)
			};
			Ac.LandingGearRollingFriction = 0.04;
			Ac.LandingGearBrakeFriction = 0.35;
			Ac.LandingGearWheelRadiusM = 0.367;
			Ac.NozzlePivotM = FVector(-0.416, 0.0, -7.256);
			for (int32 I = 0; I < CosmFA18DAirframe::GComponentCount; ++I)
			{
				const CosmFA18DAirframe::FCompSeed& CompSeed = CosmFA18DAirframe::GComponents[I];
				FCosmAirframeComponent& C = Ac.Components.AddDefaulted_GetRef();
				C.Name = FName(CompSeed.Name);
				C.Kind = CompSeed.Kind;
				C.CenterM = CompSeed.CenterM;
				C.AeroCenterM = CompSeed.AeroCenterM;
				C.SizeM = CompSeed.SizeM;
				C.Orientation = CompSeed.Orientation.GetNormalized();
				C.bOrientedAero = CompSeed.bOrientedAero;
				C.AreaM2 = CompSeed.AreaM2;
				C.SideAreaM2 = CompSeed.SideAreaM2;
				C.DragAreaM2 = CompSeed.DragAreaM2;
				C.WaveDragAreaM2 = CompSeed.WaveDragAreaM2;
				C.VortexLiftCoeff = CompSeed.VortexLiftCoeff;
				C.ControlEffectiveness = CompSeed.ControlEffectiveness;
				C.bFoldDependent = CompSeed.bFoldDependent;
				C.bGearDependent = CompSeed.bGearDependent;
				C.bHookDependent = CompSeed.bHookDependent;
			}
			// Two GE F404-GE-402 afterburning turbofans (2 x 78.7 kN combined
			// 157.4 kN); fixed convergent-divergent nozzles, no thrust vectoring.
			Part->Engine.bAirBreathing = true;
			Part->Engine.GimbalRangeDeg = 0.0;
			Part->Engine.GimbalRateDegPerSec = 0.0;
		}
		ConfigureModelGeometry(Part, PartId);
		if (PartId == TEXT("adapter_s")) { Part->Physics.ConfigureFrustum(.625); }
		else if (PartId == TEXT("adapter")) { Part->Physics.ConfigureFrustum(1.25); }
		else if (PartId == TEXT("adapter_l")) { Part->Physics.ConfigureFrustum(2.5); }
		Part->Visual.Shape = Seed.Shape;
		Part->Visual.MeshScaleM = Seed.DimsM;
		Part->bConfigMigrated = true;
		Part->Engine.MaxThrustN = Seed.ThrustN;
		Part->Engine.IspSec = Seed.IspSec;
		// A running engine drives an alternator, so a stage that is thrusting pays for its
		// own avionics. Rated by thrust class: a small engine tops up, a heavy one charges.
		Part->Engine.GeneratorECPerSec = Seed.ThrustN > 0.0
			? FMath::Clamp(Seed.ThrustN / 400000.0, 0.2, 4.0) : 0.0;
		Part->Tank.CapacityKg = Seed.FuelKg;
		Part->Physics.WingAreaM2 = Seed.WingAreaM2;
		Part->Physics.LiftCoefficient = Seed.LiftCoeff;
		Part->bIsCommand = Seed.Category == EPartCategory::Command;
		Part->CrewCapacity = Seed.Crew;
		Part->BatteryEC = Seed.Battery;
		Part->SolarECPerSec = Seed.Solar;
		Part->RcsThrustN = Seed.Rcs;
		if (PartId.ToString().StartsWith(TEXT("docking_")))
		{
			Part->DockingSize = PartId;
			Part->DockingOffsetM = FVector::UpVector * (Seed.DimsM.Z * 0.5);
		}
		Part->ScienceValue = Seed.Science;
		Part->bParachute = Seed.bParachute;
		Part->ParachuteDragAreaM2 = Seed.bParachute
			? (Seed.ParachuteAreaM2 > 0.0 ? Seed.ParachuteAreaM2 : 50.0) : 0.0;
		Part->bHeatShield = Seed.bHeatShield;
		Part->bDecoupler = Seed.bDecoupler;
		Part->bFairing = Seed.bFairing;
		ConfigureFairingPart(Part, PartId);
		Part->bStrut = Seed.bStrut;
		Part->bLandingLeg = Seed.bLeg;
		Part->bSolar = Seed.Solar > 0.0;
		Part->Cost = Seed.Cost;
		Part->CrashToleranceMps = Seed.bLeg
			? FMath::Max(Seed.CrashToleranceMps, 15.0) : Seed.CrashToleranceMps;
		Part->MaxTemperatureK = Seed.bHeatShield ? 2200.0 : (Seed.bParachute ? 900.0 : 1200.0);
		ConfigureThermalDefaults(*Part);
		// Actuators: stock engines gimbal their thrust vector, command parts
		// carry a three-axis reaction wheel sized by dry mass.
		if (Seed.Category == EPartCategory::Engine)
		{
			const bool bVacuum = PartId.ToString().Contains(TEXT("vac"))
				|| PartId.ToString().Contains(TEXT("aether"));
			Part->Engine.GimbalRangeDeg = bVacuum ? 3.0 : 5.0;
			Part->Engine.GimbalRateDegPerSec = bVacuum ? 5.0 : 8.0;
		}
		else if (Seed.Category == EPartCategory::Command)
		{
			const double WheelScale = FMath::Clamp(Seed.DryMassKg / 900.0, 0.4, 4.0);
			Part->ReactionWheelTorqueNm = 5000.0 * WheelScale;
			Part->ReactionWheelMomentumNms = 500.0 * WheelScale;
			Part->ReactionWheelECPerSec = 0.002 * WheelScale;
		}
		ConfigureAntenna(Part, PartId);
		BindCF25Visual(*Part, PartId);
		if (PartId == TEXT("cfp-000048") || (Part->bLandingLeg && !Part->Visual.Mesh.IsNull()))
		{
			Part->Visual.PivotOffsetM = FVector(0.0, 0.0, -CosmRecovery::LegStrokeM);
		}
		else if (PartId == TEXT("cfp-000049"))
		{
			const double S = FMath::Sin(FMath::DegreesToRadians(35.0));
			const double C = FMath::Cos(FMath::DegreesToRadians(35.0));
			Part->RcsIspSec = 220.0;
			Part->RcsJetDirections = {
				FVector(S, 0.0, C), FVector(S, 0.0, -C),
				FVector(S, C, 0.0), FVector(S, -C, 0.0)};
		}

		const double HalfZ = Seed.DimsM.Z * 0.5;
		FCosmAttachNode Top;
		Top.NodeId = TEXT("top");
		Top.DiameterM = Part->Physics.TopDiameterM;
		Top.RelativePosM = FVector(0.0, 0.0, HalfZ);
		Top.Direction = FVector(0.0, 0.0, 1.0);
		Part->AttachNodes.Add(Top);
		FCosmAttachNode Bottom;
		Bottom.NodeId = TEXT("bottom");
		if (Part->Physics.IsFrustum()) { Bottom.DiameterM = Seed.DimsM.X; }
		Bottom.RelativePosM = FVector(0.0, 0.0, -HalfZ);
		Bottom.Direction = FVector(0.0, 0.0, -1.0);
		Part->AttachNodes.Add(Bottom);
		if (Seed.bLeg)
		{
			FCosmAttachNode Side;
			Side.NodeId = TEXT("radial");
			Side.RelativePosM = FVector(0.0, Seed.DimsM.Y * 0.5, 0.0);
			Side.Direction = FVector(0.0, 1.0, 0.0);
			Part->AttachNodes.Add(Side);
		}
		return Part;
	}
	return nullptr;
}

FString CosmPartCatalog::Describe(const UPartDefinition& Part)
{
	FString Text = FString::Printf(TEXT("%-16s cat=%d m=%.0fkg"),
		*Part.PartId.ToString(), static_cast<int32>(Part.Category),
		Part.Physics.DryMassKg);
	if (Part.Tank.CapacityKg > 0.0)
	{
		Text += FString::Printf(TEXT(" fuel=%.0fkg"), Part.Tank.CapacityKg);
	}
	if (Part.Engine.MaxThrustN > 0.0)
	{
		Text += FString::Printf(TEXT(" thrust=%.0fkN isp=%.0fs"),
			Part.Engine.MaxThrustN / 1000.0, Part.Engine.IspSec);
	}
	if (Part.WingAreaM2 > 0.0)
	{
		Text += FString::Printf(TEXT(" wing=%.1fm2 cl=%.2f"),
			Part.WingAreaM2, Part.LiftCoefficient);
	}
	if (Part.CrewCapacity > 0)
	{
		Text += FString::Printf(TEXT(" crew=%d"), Part.CrewCapacity);
	}
	return Text;
}
