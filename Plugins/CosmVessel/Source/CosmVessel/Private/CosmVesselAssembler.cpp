#include "CosmVesselAssembler.h"

#include "CosmStructure.h"
#include "CosmVesselPartCatalog.h"
#include "CosmVesselVisuals.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

namespace
{
	constexpr double G0 = 9.80665;

	/**
	 * A radially mounted decoupler pushes its hardware away from the stack
	 * axis; a stack decoupler keeps the historical along-axis (-Z) push.
	 */
	FVector SeparationImpulseFor(const FVector& OffsetM)
	{
		const FVector Radial(OffsetM.X, OffsetM.Y, 0.0);
		return Radial.SizeSquared() > FMath::Square(0.01)
			? Radial.GetSafeNormal() * 1.5
			: FVector(0.0, 0.0, -1.5);
	}

	UStaticMesh* LoadShapeMesh(ECosmPartShape Shape)
	{
		const TCHAR* Path = TEXT("/Engine/BasicShapes/Cylinder.Cylinder");
		switch (Shape)
		{
		case ECosmPartShape::Cone:
			Path = TEXT("/Engine/BasicShapes/Cone.Cone");
			break;
		case ECosmPartShape::Cube:
		case ECosmPartShape::Wing:
		case ECosmPartShape::Aircraft:
			Path = TEXT("/Engine/BasicShapes/Cube.Cube");
			break;
		case ECosmPartShape::Sphere:
			Path = TEXT("/Engine/BasicShapes/Sphere.Sphere");
			break;
		case ECosmPartShape::Cylinder:
		default:
			break;
		}
		return LoadObject<UStaticMesh>(nullptr, Path);
	}

	UPartDefinition* AddPart(
		UVesselDefinition* Definition,
		FName Id,
		EPartCategory Category,
		ECosmPartShape Shape,
		int32 Stage,
		const FVector& Position,
		const FVector& Scale,
		const FRotator& Rotation,
		double DryMassKg,
		double ThrustN,
		double IspSec,
		double FuelKg,
		double WingAreaM2 = 0.0,
		double LiftCoefficient = 1.0)
	{
		if (!Definition)
		{
			return nullptr;
		}

		UPartDefinition* Part = NewObject<UPartDefinition>(Definition);
		Part->PartId = Id;
		Part->DisplayName = FText::FromName(Id);
		Part->Category = Category;
		Part->Physics.AeroShape = Shape;
		Part->Physics.DryMassKg = DryMassKg;
		Part->Physics.SizeM = Scale;
		Part->Visual.Shape = Shape;
		Part->Visual.MeshScaleM = Scale;
		// Preserve the legacy save keys. The demo derives dimensions and
		// mass locally, so only borrow the catalog mesh and its palette.
		FName MeshId = Id;
		if (Id == TEXT("upper_tank")) { MeshId = TEXT("tank_m"); }
		else if (Id == TEXT("upper_engine")) { MeshId = TEXT("engine_terrier"); }
		else if (Id == TEXT("command_pod")) { MeshId = TEXT("pod_mk1"); }
		else if (Id == TEXT("booster_tank")) { MeshId = TEXT("tank_l"); }
		else if (Id.ToString().StartsWith(TEXT("booster_engine_"))) { MeshId = TEXT("engine_reliant"); }
		else if (Id.ToString().StartsWith(TEXT("fin_"))) { MeshId = TEXT("fin_basic"); }
		CosmPartCatalog::BindGeneratedVisual(*Part, MeshId);
		Part->bConfigMigrated = true;
		Part->Engine.MaxThrustN = ThrustN;
		Part->Engine.IspSec = IspSec;
		Part->Tank.CapacityKg = FuelKg;
		Part->Physics.WingAreaM2 = WingAreaM2;
		Part->Physics.LiftCoefficient = LiftCoefficient;
		Part->bIsCommand = Category == EPartCategory::Command;
		CosmPartCatalog::ConfigureThermalDefaults(*Part);
		// Actuators mirror the stock catalog so this hull behaves like a
		// VAB-built craft under strict authority: engines gimbal their thrust
		// vector and the command pod carries a three-axis reaction wheel. The
		// legacy synthetic path ignores both, so recorded flight handling is
		// unchanged.
		if (Category == EPartCategory::Engine)
		{
			Part->Engine.GimbalRangeDeg = 5.0;
			Part->Engine.GimbalRateDegPerSec = 8.0;
		}
		else if (Category == EPartCategory::Command)
		{
			const double WheelScale = FMath::Clamp(DryMassKg / 900.0, 0.4, 4.0);
			Part->ReactionWheelTorqueNm = 5000.0 * WheelScale;
			Part->ReactionWheelMomentumNms = 500.0 * WheelScale;
			Part->ReactionWheelECPerSec = 0.002 * WheelScale;
		}

		FCosmVesselPartInstance& Instance = Definition->Parts.AddDefaulted_GetRef();
		Instance.Part = Part;
		Instance.Stage = Stage;
		// The legacy cone primitive has its apex at +Z, so those callers pass a
		// 180 deg flip. An authored bell already points down. Aircraft run
		// along +X; their callers rotated the long axis with a yaw.
		FRotator Pose = Rotation;
		FVector SeatM = Position;
		if (!Part->Visual.Mesh.IsNull() && Category == EPartCategory::Engine
			&& Shape == ECosmPartShape::Cone)
		{
			Pose = FRotator::ZeroRotator;
		}
		if (MeshId == TEXT("fin_basic"))
		{
			const FVector Radial = FVector(Position.X, Position.Y, 0.).GetSafeNormal();
			Pose = FRotator(0., Radial.Rotation().Yaw - 90., 0.);
			SeatM = Radial * (1.40 + Scale.Y * .5) + FVector::UpVector * Position.Z;
		}
		Instance.RelTransform = FTransform(Pose, SeatM * 100.0, Scale);
		return Part;
	}
}

UVesselDefinition* CosmVesselAssembler::CreateDemoRocket(UObject* Outer)
{
	if (!Outer)
	{
		return nullptr;
	}

	UVesselDefinition* Definition = NewObject<UVesselDefinition>(Outer);
	if (!Definition)
	{
		return nullptr;
	}

	// Upper stage (the part that stays to orbit).
	AddPart(Definition, TEXT("upper_tank"), EPartCategory::FuelTank,
		ECosmPartShape::Cylinder, 1, FVector(0.0, 0.0, 0.0),
		FVector(2.2, 2.2, 5.0), FRotator::ZeroRotator,
		400.0, 0.0, 340.0, 3200.0);
	AddPart(Definition, TEXT("upper_engine"), EPartCategory::Engine,
		ECosmPartShape::Cone, 1, FVector(0.0, 0.0, -3.2),
		FVector(1.2, 1.2, 1.6), FRotator(180.0, 0.0, 0.0),
		180.0, 90000.0, 340.0, 0.0);
	AddPart(Definition, TEXT("command_pod"), EPartCategory::Command,
		ECosmPartShape::Sphere, 1, FVector(0.0, 0.0, 3.4),
		FVector(1.7, 1.7, 1.7), FRotator::ZeroRotator,
		900.0, 0.0, 300.0, 0.0);
	AddPart(Definition, TEXT("nose_cone"), EPartCategory::Structure,
		ECosmPartShape::Cone, 1, FVector(0.0, 0.0, 5.8),
		FVector(1.5, 1.5, 3.0), FRotator::ZeroRotator,
		120.0, 0.0, 300.0, 0.0);

	// Booster stage (jettisoned first).
	AddPart(Definition, TEXT("booster_tank"), EPartCategory::FuelTank,
		ECosmPartShape::Cylinder, 0, FVector(0.0, 0.0, -8.0),
		FVector(2.8, 2.8, 7.0), FRotator::ZeroRotator,
		900.0, 0.0, 285.0, 11000.0);
	AddPart(Definition, TEXT("booster_engine_center"), EPartCategory::Engine,
		ECosmPartShape::Cone, 0, FVector(0.0, 0.0, -12.2),
		FVector(1.3, 1.3, 2.0), FRotator(180.0, 0.0, 0.0),
		450.0, 320000.0, 285.0, 0.0);
	AddPart(Definition, TEXT("booster_engine_left"), EPartCategory::Engine,
		ECosmPartShape::Cone, 0, FVector(1.45, 0.0, -12.2),
		FVector(1.3, 1.3, 2.0), FRotator(180.0, 0.0, 0.0),
		450.0, 320000.0, 285.0, 0.0);
	AddPart(Definition, TEXT("booster_engine_right"), EPartCategory::Engine,
		ECosmPartShape::Cone, 0, FVector(-1.45, 0.0, -12.2),
		FVector(1.3, 1.3, 2.0), FRotator(180.0, 0.0, 0.0),
		450.0, 320000.0, 285.0, 0.0);

	AddPart(Definition, TEXT("fin_x_pos"), EPartCategory::Structure,
		ECosmPartShape::Wing, 0, FVector(1.7, 0.0, -10.5),
		FVector(0.16, 2.2, 2.6), FRotator(0.0, 90.0, 0.0),
		60.0, 0.0, 300.0, 0.0, 2.5, 0.2);
	AddPart(Definition, TEXT("fin_x_neg"), EPartCategory::Structure,
		ECosmPartShape::Wing, 0, FVector(-1.7, 0.0, -10.5),
		FVector(0.16, 2.2, 2.6), FRotator(0.0, 90.0, 0.0),
		60.0, 0.0, 300.0, 0.0, 2.5, 0.2);
	AddPart(Definition, TEXT("fin_y_pos"), EPartCategory::Structure,
		ECosmPartShape::Wing, 0, FVector(0.0, 1.7, -10.5),
		FVector(0.16, 2.2, 2.6), FRotator::ZeroRotator,
		60.0, 0.0, 300.0, 0.0, 2.5, 0.2);
	AddPart(Definition, TEXT("fin_y_neg"), EPartCategory::Structure,
		ECosmPartShape::Wing, 0, FVector(0.0, -1.7, -10.5),
		FVector(0.16, 2.2, 2.6), FRotator::ZeroRotator,
		60.0, 0.0, 300.0, 0.0, 2.5, 0.2);

	// Four stock landing legs on the booster stage, mounted on the lower tank
	// diagonals between the fins and engines. The leg proxy bottom sits 2 cm
	// below the engines and the feet reach another 0.6 m below that, so the
	// extended legs carry the hull on soft landings before the engine bells
	// touch. The 1.44 m radial offset keeps the inferred structure graph
	// connected to the booster tank (interface tolerance).
	const double LegRadialM = 1.44;
	const double LegOffsetM = LegRadialM * 0.5 * FMath::Sqrt(2.0);
	const double LegMountZ = -12.62;
	for (const double SignX : { -1.0, 1.0 })
	{
		for (const double SignY : { -1.0, 1.0 })
		{
			UPartDefinition* Leg = CosmPartCatalog::CreatePart(Definition, FName(TEXT("landing_leg")));
			if (!Leg)
			{
				return Definition;
			}
			FCosmVesselPartInstance& Instance = Definition->Parts.AddDefaulted_GetRef();
			Instance.Part = Leg;
			Instance.Stage = 0;
			Instance.RelTransform = FTransform(
				FQuat::Identity,
				FVector(SignX * LegOffsetM, SignY * LegOffsetM, LegMountZ) * 100.0,
				Leg->GetVisualScaleM());
		}
	}

	return Definition;
}

UVesselDefinition* CosmVesselAssembler::CreateSignalSatellite(
	UObject* Outer, bool bOpticalTerminal)
{
	if (!Outer)
	{
		return nullptr;
	}
	UVesselDefinition* Definition = NewObject<UVesselDefinition>(Outer);
	if (!Definition)
	{
		return nullptr;
	}

	auto AddPartById = [Definition, Outer](
		const TCHAR* PartId, const FVector& LocationM,
		const FRotator& Rotation = FRotator::ZeroRotator)
	{
		UPartDefinition* Part = CosmPartCatalog::CreatePart(Outer, PartId);
		if (!Part)
		{
			return;
		}
		FCosmVesselPartInstance Instance;
		Instance.Part = Part;
		Instance.Stage = 0;
		Instance.RelTransform = FTransform(Rotation, LocationM * 100.0, Part->GetVisualScaleM());
		Definition->Parts.Add(Instance);
	};

	// Compact octo-bus satellite: probe core, two solar wings, battery, RCS
	// and a relay/optical terminal. All parts are one stage and never separate.
	AddPartById(TEXT("probe_octo"), FVector::ZeroVector);
	AddPartById(TEXT("battery_s"), FVector(0.0, 0.0, 1.2));
	AddPartById(TEXT("solar_s"), FVector(1.8, 0.0, 0.0),
		FRotator(0.0, 0.0, 90.0));
	AddPartById(TEXT("solar_s"), FVector(-1.8, 0.0, 0.0),
		FRotator(0.0, 0.0, 90.0));
	AddPartById(TEXT("rcs_tank"), FVector(0.0, 0.0, -1.1));
	AddPartById(TEXT("rcs_thruster"), FVector(0.0, 1.0, -1.1));
	AddPartById(TEXT("rcs_thruster"), FVector(0.0, -1.0, -1.1));
	AddPartById(TEXT("antenna_relay"), FVector(0.0, 0.0, -2.1));
	if (bOpticalTerminal)
	{
		AddPartById(TEXT("antenna_optical"), FVector(0.0, 0.0, -2.8));
	}
	return Definition;
}

UVesselDefinition* CosmVesselAssembler::CreateConfiguredRocket(
	UObject* Outer,
	const FCosmVabConfig& Config)
{
	// Single source of truth: every VAB configuration is assembled from the
	// catalog parts so the knobs (stages, tank length, engine count, boosters,
	// payload) use the same real-scale numbers as hand-built craft.
	return CreateCatalogRocket(Outer, Config);
}


UVesselDefinition* CosmVesselAssembler::CreateDemoAircraft(UObject* Outer)
{
	if (!Outer)
	{
		return nullptr;
	}

	UVesselDefinition* Definition = NewObject<UVesselDefinition>(Outer);
	if (!Definition)
	{
		return nullptr;
	}

	// Forward is +X. The demo uses the catalogue meshes when they exist.
	AddPart(Definition, TEXT("fuselage"), EPartCategory::FuelTank,
		ECosmPartShape::Cylinder, 0, FVector(0.0, 0.0, 0.0),
		FVector(7.0, 1.4, 1.4), FRotator::ZeroRotator,
		1800.0, 0.0, 300.0, 1200.0);
	AddPart(Definition, TEXT("cockpit"), EPartCategory::Command,
		ECosmPartShape::Sphere, 0, FVector(2.2, 0.0, 0.7),
		FVector(1.2, 1.0, 0.9), FRotator::ZeroRotator,
		400.0, 0.0, 300.0, 0.0);
	AddPart(Definition, TEXT("wing_left"), EPartCategory::Wing,
		ECosmPartShape::Wing, 0, FVector(0.0, 3.2, 0.1),
		FVector(2.5, 6.0, 0.22), FRotator::ZeroRotator,
		300.0, 0.0, 300.0, 0.0, 15.0, 1.1);
	AddPart(Definition, TEXT("wing_right"), EPartCategory::Wing,
		ECosmPartShape::Wing, 0, FVector(0.0, -3.2, 0.1),
		FVector(2.5, 6.0, 0.22), FRotator::ZeroRotator,
		300.0, 0.0, 300.0, 0.0, 15.0, 1.1);
	AddPart(Definition, TEXT("tail_fin"), EPartCategory::Wing,
		ECosmPartShape::Wing, 0, FVector(-3.0, 0.0, 1.2),
		FVector(1.5, 0.20, 2.0), FRotator::ZeroRotator,
		80.0, 0.0, 300.0, 0.0, 3.0, 0.6);
	AddPart(Definition, TEXT("stabilizer"), EPartCategory::Wing,
		ECosmPartShape::Wing, 0, FVector(-3.0, 0.0, 0.55),
		FVector(1.2, 3.0, 0.16), FRotator::ZeroRotator,
		80.0, 0.0, 300.0, 0.0, 3.6, 0.8);
	AddPart(Definition, TEXT("jet_left"), EPartCategory::Engine,
		ECosmPartShape::Cylinder, 0, FVector(-2.7, 1.6, 0.0),
		FVector(2.0, 0.8, 0.8), FRotator::ZeroRotator,
		250.0, 40000.0, 5000.0, 0.0);
	AddPart(Definition, TEXT("jet_right"), EPartCategory::Engine,
		ECosmPartShape::Cylinder, 0, FVector(-2.7, -1.6, 0.0),
		FVector(2.0, 0.8, 0.8), FRotator::ZeroRotator,
		250.0, 40000.0, 5000.0, 0.0);

	return Definition;
}

UVesselDefinition* CosmVesselAssembler::CreateCatalogRocket(
	UObject* Outer,
	const FCosmVabConfig& Config)
{
	if (!Outer)
	{
		return nullptr;
	}
	UVesselDefinition* Definition = NewObject<UVesselDefinition>(Outer);
	if (!Definition)
	{
		return nullptr;
	}

	auto AddCatalog = [Definition](
		FName Id, int32 Stage, const FVector& PositionM,
		const FRotator& Rotation = FRotator::ZeroRotator, bool bAtWingRoot = false)
	{
		UPartDefinition* Part = CosmPartCatalog::CreatePart(Definition, Id);
		if (!Part)
		{
			return;
		}
		FCosmVesselPartInstance& Instance = Definition->Parts.AddDefaulted_GetRef();
		Instance.Part = Part;
		Instance.Stage = Stage;
		const FVector CenterM = bAtWingRoot
			? PositionM + Rotation.RotateVector(FVector::RightVector) * (Part->Physics.SizeM.Y * 0.5)
			: PositionM;
		Instance.RelTransform = FTransform(Rotation, CenterM * 100.0, Part->GetVisualScaleM());
	};

	const int32 Stages = FMath::Clamp(Config.StageCount, 1, 3);
	const int32 TankScale = FMath::Clamp(Config.TankScale, 1, 3);
	const int32 CoreEngines = FMath::Clamp(Config.CoreEngineCount, 1, 3);
	const int32 BoosterCount = FMath::Clamp(Config.BoosterCount, 0, 4);
	const double PayloadKg = FMath::Max(Config.PayloadMassKg, 0.0);

	struct FStageRecipe
	{
		const TCHAR* TankId;
		const TCHAR* EngineId;
		double TankDiameterM;
		double TankLengthM;
		double EngineLengthM;
	};
	FStageRecipe Recipes[3];
	if (Stages == 1)
	{
		Recipes[0] = { TEXT("tank_s_long"), TEXT("engine_terrier"), 1.25, 3.6, 1.6 };
	}
	else if (Stages == 2)
	{
		Recipes[0] = { TEXT("tank_m"), TEXT("engine_reliant"), 2.5, 6.0, 2.3 };
		Recipes[1] = { TEXT("tank_s_long"), TEXT("engine_terrier"), 1.25, 3.6, 1.6 };
	}
	else
	{
		Recipes[0] = { TEXT("tank_l"), TEXT("engine_mainsail"), 3.75, 9.0, 3.6 };
		Recipes[1] = { TEXT("tank_m"), TEXT("engine_kestrel"), 2.5, 6.0, 2.6 };
		Recipes[2] = { TEXT("tank_s_long"), TEXT("engine_terrier"), 1.25, 3.6, 1.6 };
	}

	double CursorZ = 0.0;
	double Stage0TankBottomZ = 0.0;
	double Stage0TankCenterZ = 0.0;
	const double Stage0RadiusM = Recipes[0].TankDiameterM * 0.5;

	for (int32 Stage = 0; Stage < Stages; ++Stage)
	{
		const FStageRecipe& Recipe = Recipes[Stage];
		const double TankRadiusM = Recipe.TankDiameterM * 0.5;
		if (Stage > 0)
		{
			const bool bWide = Recipe.TankDiameterM > 2.0;
			const TCHAR* DecouplerId = bWide ? TEXT("decoupler_m") : TEXT("decoupler_s");
			UPartDefinition* DecouplerPart = CosmPartCatalog::CreatePart(Definition, FName(DecouplerId));
			const double DecouplerLengthM = DecouplerPart
				? DecouplerPart->Physics.SizeM.Z : (bWide ? 0.45 : 0.5);
			if (DecouplerPart)
			{
				FCosmVesselPartInstance& Link = Definition->Parts.AddDefaulted_GetRef();
				Link.Part = DecouplerPart;
				Link.Stage = Stage - 1;
				Link.RelTransform = FTransform(
					FRotator::ZeroRotator,
					FVector(0.0, 0.0, CursorZ + DecouplerLengthM * 0.5) * 100.0,
					DecouplerPart->GetVisualScaleM());
			}
			CursorZ += DecouplerLengthM;
		}
		// Each upper engine needs its own axial bay, not the previous tank's volume.
		if (Stage > 0) { CursorZ += Recipe.EngineLengthM; }
		const double StageTankBottomZ = CursorZ;
		if (Stage == 0)
		{
			Stage0TankBottomZ = StageTankBottomZ;
		}
		for (int32 Copy = 0; Copy < TankScale; ++Copy)
		{
			const double CenterZ = CursorZ + Recipe.TankLengthM * 0.5;
			if (Stage == 0 && Copy == 0)
			{
				Stage0TankCenterZ = CenterZ;
			}
			AddCatalog(Recipe.TankId, Stage, FVector(0.0, 0.0, CenterZ));
			CursorZ += Recipe.TankLengthM;
		}

		const double EngineCenterZ = StageTankBottomZ - Recipe.EngineLengthM * 0.5;
		const int32 EngineCount = Stage == 0 ? CoreEngines : 1;
		const double EngineOffsetR = FMath::Max(0.25, TankRadiusM * 0.42);
		for (int32 EngineIndex = 0; EngineIndex < EngineCount; ++EngineIndex)
		{
			FVector Offset(0.0, 0.0, EngineCenterZ);
			if (EngineCount == 2)
			{
				Offset.X = (EngineIndex == 0 ? -1.0 : 1.0) * EngineOffsetR;
			}
			else if (EngineCount == 3)
			{
				const double Angle = 2.0 * UE_DOUBLE_PI * static_cast<double>(EngineIndex) / 3.0;
				Offset.X = FMath::Cos(Angle) * EngineOffsetR;
				Offset.Y = FMath::Sin(Angle) * EngineOffsetR;
			}
			// All catalog bells are modelled with the nozzle at -Z.
			AddCatalog(Recipe.EngineId, Stage, Offset);
		}

		if (Stage == 0)
		{
			// Same rule as VAB radial attachment: local +Y points outwards.
			const double FinZ = Stage0TankBottomZ + FMath::Min(1.6, Recipe.TankLengthM * 0.25);
			for (int32 Index = 0; Index < 4; ++Index)
			{
				const FRotator Rotation(0.0, 90.0 * Index - 90.0, 0.0);
				const FVector Outward = Rotation.RotateVector(FVector::RightVector);
				const FVector Shoe = Outward * Stage0RadiusM + FVector::UpVector * FinZ;
				AddCatalog(TEXT("fin_basic"), 0, Shoe, Rotation, true);
			}
		}
	}

	// Payload (optional, custom mass cube) and the Mk1 capsule stack on top.
	double PodBaseZ = CursorZ;
	if (PayloadKg > 1.0)
	{
		AddPart(Definition, TEXT("payload"), EPartCategory::Utility, ECosmPartShape::Cube,
			Stages - 1, FVector(0.0, 0.0, PodBaseZ + 0.9),
			FVector(1.6, 1.6, 1.8), FRotator::ZeroRotator,
			PayloadKg, 0.0, 300.0, 0.0);
		PodBaseZ += 1.8;
	}
	const double PodCenterZ = PodBaseZ + 0.85 - 0.02;
	AddCatalog(TEXT("pod_mk1"), Stages - 1, FVector(0.0, 0.0, PodCenterZ));
	const double PodTopZ = PodCenterZ + 0.85;
	const double NoseCenterZ = PodTopZ + 1.5 - 0.02;
	AddCatalog(TEXT("nose_cone"), Stages - 1, FVector(0.0, 0.0, NoseCenterZ));
	const double NoseTopZ = NoseCenterZ + 1.5;
	AddCatalog(TEXT("parachute"), Stages - 1, FVector(0.0, 0.0, NoseTopZ + 0.5 - 0.02));

	if (BoosterCount > 0)
	{
		constexpr double SrbRadiusM = 1.25;
		const double OrbitRadiusM = Stage0RadiusM + SrbRadiusM - 0.02;
		for (int32 Index = 0; Index < BoosterCount; ++Index)
		{
			const double Angle = 2.0 * UE_DOUBLE_PI * static_cast<double>(Index)
				/ static_cast<double>(BoosterCount);
			AddCatalog(TEXT("srb_kickback"), 0,
				FVector(FMath::Cos(Angle) * OrbitRadiusM, FMath::Sin(Angle) * OrbitRadiusM, Stage0TankCenterZ),
				FRotator::ZeroRotator);
		}
	}

	return Definition;
}


FCosmVesselStats CosmVesselAssembler::ComputeStats(
	const UVesselDefinition& Definition,
	int32 MinStage)
{
	FCosmVesselStats Stats;

	struct FStageAcc
	{
		double DryMassKg = 0.0;
		double FuelKg = 0.0;
		double ThrustN = 0.0;
		double IspWeighted = 0.0;
	};
	TMap<int32, FStageAcc> Stages;
	int32 MaxStageNumber = INDEX_NONE;
	for (const FCosmVesselPartInstance& Instance : Definition.Parts)
	{
		const UPartDefinition* Part = Instance.Part;
		if (!Part)
		{
			continue;
		}
		MaxStageNumber = FMath::Max(MaxStageNumber, Instance.Stage);
		FStageAcc& Stage = Stages.FindOrAdd(Instance.Stage);
		Stage.DryMassKg += Part->Physics.DryMassKg;
		if (Part->Tank.CapacityKg > 0.0)
		{
			Stage.FuelKg += Part->Tank.CapacityKg;
		}
		if (Part->Engine.MaxThrustN > 0.0)
		{
			Stage.ThrustN += Part->Engine.MaxThrustN;
			Stage.IspWeighted += Part->Engine.MaxThrustN * Part->Engine.IspSec;
		}
	}

	const int32 ArraySize = FMath::Max(MaxStageNumber + 1, 1);
	Stats.StageFuelCapacityKg.Init(0.0, ArraySize);
	Stats.StageDryMassKg.Init(0.0, ArraySize);
	Stats.StageThrustN.Init(0.0, ArraySize);
	Stats.StageIspSec.Init(300.0, ArraySize);
	for (const TPair<int32, FStageAcc>& Pair : Stages)
	{
		if (!Stats.StageFuelCapacityKg.IsValidIndex(Pair.Key))
		{
			continue;
		}
		const FStageAcc& Stage = Pair.Value;
		const double StageIsp = Stage.ThrustN > 0.0
			? Stage.IspWeighted / Stage.ThrustN : 300.0;
		Stats.StageFuelCapacityKg[Pair.Key] = Stage.FuelKg;
		Stats.StageDryMassKg[Pair.Key] = Stage.DryMassKg;
		Stats.StageThrustN[Pair.Key] = Stage.ThrustN;
		Stats.StageIspSec[Pair.Key] = StageIsp;
	}

	TArray<int32> ActiveKeys;
	for (const TPair<int32, FStageAcc>& Pair : Stages)
	{
		if (Pair.Key >= MinStage)
		{
			ActiveKeys.Add(Pair.Key);
		}
	}
	ActiveKeys.Sort();

	for (const int32 Key : ActiveKeys)
	{
		const FStageAcc& Stage = Stages[Key];
		Stats.DryMassKg += Stage.DryMassKg;
		Stats.FuelCapacityKg += Stage.FuelKg;
	}

	// PartCount is the number of active part instances, not stage count.
	Stats.PartCount = 0;
	for (const FCosmVesselPartInstance& Instance : Definition.Parts)
	{
		if (Instance.Part && Instance.Stage >= MinStage)
		{
			Stats.PartCount++;
			if (Instance.Part->Physics.WingAreaM2 > 0.0)
			{
				Stats.WingAreaM2 += Instance.Part->Physics.WingAreaM2;
				Stats.LiftCoefficient +=
					Instance.Part->Physics.WingAreaM2 * Instance.Part->Physics.LiftCoefficient;
			}
		}
	}

	Stats.WetMassKg = Stats.DryMassKg + Stats.FuelCapacityKg;
	if (ActiveKeys.IsEmpty())
	{
		return Stats;
	}

	double RemainingMassKg = Stats.WetMassKg;
	bool bFirstStage = true;
	for (const int32 Key : ActiveKeys)
	{
		const FStageAcc& Stage = Stages[Key];
		const double StageIsp = Stats.StageIspSec.IsValidIndex(Key)
			? Stats.StageIspSec[Key] : 300.0;
		const double MassAfterBurn = FMath::Max(RemainingMassKg - Stage.FuelKg, 1.0);
		Stats.DeltaVMps += StageIsp * G0 * FMath::Loge(
			RemainingMassKg / MassAfterBurn);

		if (Stage.ThrustN > 0.0)
		{
			Stats.MaxThrustN = FMath::Max(Stats.MaxThrustN, Stage.ThrustN);
			const double Twr = Stage.ThrustN / (RemainingMassKg * G0);
			if (bFirstStage)
			{
				Stats.LaunchTWR = Twr;
				Stats.IspSec = StageIsp;
			}
		}

		bFirstStage = false;
		RemainingMassKg = FMath::Max(
			RemainingMassKg - Stage.FuelKg - Stage.DryMassKg, 1.0);
	}

	Stats.StageCount = ActiveKeys.Num();
	return Stats;
}

double CosmVesselAssembler::ComputeLowestPartBottomM(
	const UVesselDefinition& Definition, int32 MinStage)
{
	double LowestZ = TNumericLimits<double>::Max();
	for (const FCosmVesselPartInstance& Instance : Definition.Parts)
	{
		const UPartDefinition* Part = Instance.Part;
		if (!Part || Instance.Stage < MinStage)
		{
			continue;
		}
		// Contact uses the physics collision proxy, never the rendered mesh.
		// The proxy support must follow the part's attitude: a rotated box
		// reaches below its mount by the projected half extents, not just Z.
		const FVector UpLocal = Instance.RelTransform.GetRotation().GetNormalized().UnrotateVector(FVector::UpVector);
		const double BottomM = Instance.RelTransform.GetLocation().Z / 100.0
			- (Part->Physics.IsHullShaped()
				? Part->Physics.HullSupportM(-UpLocal)
				: FVector::DotProduct(UpLocal.GetAbs(), Part->Physics.GetProxyExtentM()));
		LowestZ = FMath::Min(LowestZ, BottomM);
	}
	return LowestZ == TNumericLimits<double>::Max() ? 0.0 : LowestZ;
}

double CosmVesselAssembler::ComputeGroundContactClearanceM(
	const UVesselDefinition& Definition, int32 MinStage)
{
	// Distance from the vessel reference origin DOWN to the analytic contact
	// plane (plus the 0.5 m solver safety margin). A surviving staged hull keeps
	// the old stack origin below its active parts, so this offset is legitimately
	// negative there; clamping it to +0.5 moved the collision geometry metres
	// away from the visible parts and made Chaos handoff explode on contact.
	const double LowestBottomM = ComputeLowestPartBottomM(Definition, MinStage);
	return -LowestBottomM + 0.5;
}

TArray<FCosmDecouplerLink> CosmVesselAssembler::BuildDecouplerLinks(
	const UVesselDefinition& Definition)
{
	TArray<FCosmDecouplerLink> Links;
	TMap<int32, TArray<int32>> ReleasePartsByStage;
	for (int32 Index = 0; Index < Definition.Parts.Num(); ++Index)
	{
		const FCosmVesselPartInstance& Instance = Definition.Parts[Index];
		if (!Instance.Part || !Instance.Part->bDecoupler)
		{
			continue;
		}
		FCosmDecouplerLink& Link = Links.AddDefaulted_GetRef();
		Link.DecouplerPartId = Instance.Part->PartId;
		Link.DecouplerPartIndex = Index;
		Link.DecouplerStage = Instance.Stage;
		// The decoupler belongs to the stage that is jettisoned. Only that
		// stage's hardware leaves with it; lower stages were already released by
		// earlier staging and must not be cloned again into this child.
		Link.ParentStage = Instance.Stage + 1;
		Link.SeparationImpulseMps = SeparationImpulseFor(Instance.RelTransform.GetLocation() / 100.0);
		ReleasePartsByStage.FindOrAdd(Instance.Stage);
	}
	if (Links.IsEmpty())
	{
		return Links;
	}
	for (int32 Index = 0; Index < Definition.Parts.Num(); ++Index)
	{
		const FCosmVesselPartInstance& Instance = Definition.Parts[Index];
		if (TArray<int32>* Indices = ReleasePartsByStage.Find(Instance.Stage); Indices && Instance.Part)
		{
			Indices->Add(Index);
		}
	}
	const CosmStructure::FCosmGraph Graph = CosmStructure::BuildGraph(Definition);
	for (FCosmDecouplerLink& Link : Links)
	{
		// Release what is actually bolted to this decoupler at the same stage,
		// not every part that happens to share its stage number. A stage-N part
		// mounted on the surviving stack must stay behind.
		TArray<int32> Component;
		const int32 Count = CosmStructure::DecouplerReleaseSet(
			Graph, Definition.Parts, Link.DecouplerPartIndex, Link.DecouplerStage, Component);
		Link.ChildPartIndices = Count > 0
			? Component : ReleasePartsByStage.FindChecked(Link.DecouplerStage);
	}
	Links.Sort([](const FCosmDecouplerLink& A, const FCosmDecouplerLink& B)
	{
		if (A.DecouplerStage != B.DecouplerStage)
		{
			return A.DecouplerStage < B.DecouplerStage;
		}
		return A.DecouplerPartId == B.DecouplerPartId
			? A.DecouplerPartIndex < B.DecouplerPartIndex
			: A.DecouplerPartId.LexicalLess(B.DecouplerPartId);
	});
	return Links;
}

bool CosmVesselAssembler::FindStageDecouplerLink(
	const UVesselDefinition& Definition, int32 Stage, FCosmDecouplerLink& OutLink)
{
	OutLink = FCosmDecouplerLink();
	int32 DecouplerCount = 0;
	for (int32 Index = 0; Index < Definition.Parts.Num(); ++Index)
	{
		const FCosmVesselPartInstance& Instance = Definition.Parts[Index];
		if (Instance.Stage != Stage || !Instance.Part)
		{
			continue;
		}
		OutLink.ChildPartIndices.Add(Index);
		if (!Instance.Part->bDecoupler)
		{
			continue;
		}
		++DecouplerCount;
		if (OutLink.DecouplerPartIndex == INDEX_NONE
			|| Instance.Part->PartId.LexicalLess(OutLink.DecouplerPartId))
		{
			OutLink.DecouplerPartIndex = Index;
			OutLink.DecouplerPartId = Instance.Part->PartId;
		}
	}
	OutLink.DecouplerStage = Stage;
	OutLink.ParentStage = Stage + 1;
	if (OutLink.DecouplerPartIndex != INDEX_NONE)
	{
		OutLink.SeparationImpulseMps = SeparationImpulseFor(
			Definition.Parts[OutLink.DecouplerPartIndex].RelTransform.GetLocation() / 100.0);
		// The simultaneous release path creates one child for the whole stage.
		// A single ring's half-space cannot describe several different interfaces.
		// Keep the release set to the parts actually joined to this decoupler;
		// the plain stage list stays as the fallback when topology is unusable.
		TArray<int32> Component;
		if (DecouplerCount == 1 && CosmStructure::DecouplerReleaseSet(
			CosmStructure::BuildGraph(Definition), Definition.Parts,
			OutLink.DecouplerPartIndex, Stage, Component) > 0)
		{
			OutLink.ChildPartIndices = Component;
		}
	}
	return OutLink.DecouplerPartIndex != INDEX_NONE;
}

UVesselDefinition* CosmVesselAssembler::BuildSubVesselDefinition(
	const UVesselDefinition& Source,
	const TArray<int32>& PartIndices,
	UObject* Outer,
	int32& OutMinStage)
{
	OutMinStage = INDEX_NONE;
	for (const int32 Index : PartIndices)
	{
		if (Source.Parts.IsValidIndex(Index)
			&& Source.Parts[Index].Part)
		{
			OutMinStage = OutMinStage == INDEX_NONE
				? Source.Parts[Index].Stage
				: FMath::Min(OutMinStage, Source.Parts[Index].Stage);
		}
	}
	if (OutMinStage == INDEX_NONE)
	{
		return nullptr;
	}

	UVesselDefinition* Child = NewObject<UVesselDefinition>(
		Outer ? Outer : GetTransientPackage());
	if (!Child)
	{
		return nullptr;
	}
	Child->Parts.Reserve(PartIndices.Num());
	for (const int32 Index : PartIndices)
	{
		if (!Source.Parts.IsValidIndex(Index))
		{
			continue;
		}
		FCosmVesselPartInstance Instance = Source.Parts[Index];
		if (!Instance.Part)
		{
			continue;
		}
		Instance.Stage = FMath::Max(Instance.Stage - OutMinStage, 0);
		Child->Parts.Add(Instance);
	}
	CosmStructure::PruneLinks(*Child);
	return Child->Parts.Num() > 0 ? Child : nullptr;
}

void CosmVesselAssembler::DestroyPartVisualTree(UStaticMeshComponent* Root)
{
	if (!Root)
	{
		return;
	}
	TArray<USceneComponent*> Children;
	Root->GetChildrenComponents(true, Children);
	for (USceneComponent* Child : Children)
	{
		if (UStaticMeshComponent* ChildMesh = Cast<UStaticMeshComponent>(Child))
		{
			ChildMesh->DestroyComponent();
		}
	}
	Root->DestroyComponent();
}

void CosmVesselAssembler::RemoveReleasedVisuals(int32 MinStage,
	TArray<TObjectPtr<UStaticMeshComponent>>& Meshes, TArray<int32>& Stages,
	TArray<int32>* PartIndices)
{
	check(Meshes.Num() == Stages.Num());
	check(!PartIndices || PartIndices->Num() == Stages.Num());
	int32 Kept = 0;
	for (int32 Index = 0; Index < Meshes.Num(); ++Index)
	{
		if (!Meshes[Index])
		{
			continue;
		}
		if (Stages[Index] < MinStage)
		{
			DestroyPartVisualTree(Meshes[Index]);
			continue;
		}
		Meshes[Kept] = Meshes[Index];
		Stages[Kept] = Stages[Index];
		if (PartIndices)
		{
			(*PartIndices)[Kept] = (*PartIndices)[Index];
		}
		++Kept;
	}
	Meshes.SetNum(Kept, EAllowShrinking::No);
	Stages.SetNum(Kept, EAllowShrinking::No);
	if (PartIndices)
	{
		PartIndices->SetNum(Kept, EAllowShrinking::No);
	}
}

UStaticMesh* CosmVesselAssembler::GetPartMesh(const UPartDefinition& Part)
{
	return CosmVesselVisuals::GetPartBaseMesh(Part, nullptr);
}

void CosmVesselAssembler::BuildPartVisuals(
	AActor* Owner,
	USceneComponent* AttachRoot,
	const UVesselDefinition& Definition,
	int32 MinStage,
	TArray<UStaticMeshComponent*>& OutMeshes,
	TArray<int32>& OutStages,
	TArray<int32>* OutPartIndices,
	TMap<int32, FEngineVisual>* OutEngineVisuals)
{
	if (OutEngineVisuals)
	{
		OutEngineVisuals->Reset();
	}
	if (OutPartIndices)
	{
		OutPartIndices->Reset();
	}
	if (!Owner || !AttachRoot)
	{
		return;
	}

	// Keep small craft individually articulated. A large design carries at most
	// 128 like-shaped, like-coloured instances in each stage-local flex/debris batch.
	// Small craft also get detached visual detail children under their base mesh;
	// batched large craft stay base-only so the 10k regression remains bounded.
	constexpr int32 InstanceThreshold = 256;
	constexpr int32 MaxBatchSize = 128;
	const bool bBatch = Definition.Parts.Num() >= InstanceThreshold;
	struct FBatch
	{
		UStaticMesh* Mesh = nullptr;
		UMaterialInterface* Material = nullptr;
		FLinearColor Tint = FLinearColor::White;
		CosmVesselVisuals::EStyle Style = CosmVesselVisuals::EStyle::Painted;
		int32 Stage = 0;
		TArray<FTransform> Transforms;
		TArray<TPair<int32, int32>> EngineInstances;
	};
	TArray<FBatch> Batches;
	TMap<TTuple<int32, UStaticMesh*, uint8, FLinearColor, UMaterialInterface*>, int32> LastBatchByAppearance;
	TMap<TTuple<uint8, FLinearColor>, UMaterialInstanceDynamic*> StyleMaterials;

	auto ApplyMaterial = [&](UStaticMeshComponent& Component,
		CosmVesselVisuals::EStyle Style, const FLinearColor& Tint,
		UMaterialInterface* MaterialOverride, bool bForInstancing)
	{
		if (MaterialOverride)
		{
			Component.SetMaterial(0, MaterialOverride);
			return;
		}
		const TTuple<uint8, FLinearColor> Key(static_cast<uint8>(Style), Tint);
		UMaterialInstanceDynamic* Dynamic = nullptr;
		if (UMaterialInstanceDynamic** Found = StyleMaterials.Find(Key))
		{
			Dynamic = *Found;
		}
		if (!Dynamic)
		{
			Dynamic = CosmVesselVisuals::CreateStyleMaterial(
				Owner, Style, Tint, bForInstancing);
			if (Dynamic)
			{
				StyleMaterials.Add(Key, Dynamic);
			}
		}
		if (Dynamic)
		{
			Component.SetMaterial(0, Dynamic);
		}
	};
	auto ConfigureComponent = [&](UStaticMeshComponent& Component, UStaticMesh* Mesh,
		CosmVesselVisuals::EStyle Style, const FLinearColor& Tint,
		UMaterialInterface* MaterialOverride, bool bCastShadow, bool bForInstancing)
	{
		Component.SetMobility(EComponentMobility::Movable);
		Component.SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Component.SetGenerateOverlapEvents(false);
		Component.SetCanEverAffectNavigation(false);
		Component.SetCastShadow(bCastShadow);
		Component.SetStaticMesh(Mesh);
		ApplyMaterial(Component, Style, Tint, MaterialOverride, bForInstancing);
	};

	for (int32 PartIndex = 0; PartIndex < Definition.Parts.Num(); ++PartIndex)
	{
		const FCosmVesselPartInstance& Instance = Definition.Parts[PartIndex];
		const UPartDefinition* Part = Instance.Part;
		if (!Part || Instance.Stage < MinStage)
		{
			continue;
		}

		if (!bBatch)
		{
			TArray<CosmVesselVisuals::FLayer> Layers;
			CosmVesselVisuals::ComposePartLayers(
				*Part, Instance.RelTransform, Layers, &Instance.Fairing, &Instance.Customization);
			if (Layers.IsEmpty() || !Layers[0].Mesh)
			{
				continue;
			}
			UMaterialInterface* MaterialOverride = Part->Visual.Material.LoadSynchronous();
			UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(Owner);
			ConfigureComponent(*Component, Layers[0].Mesh, Layers[0].Style,
				Layers[0].Color, MaterialOverride, true, false);
			Component->SetupAttachment(AttachRoot);
			Component->SetRelativeTransform(Layers[0].Transform);
			Component->RegisterComponent();
			OutMeshes.Add(Component);
			OutStages.Add(Instance.Stage);
			if (OutPartIndices)
			{
				OutPartIndices->Add(PartIndex);
			}
			if (OutEngineVisuals && Part->HasEngine())
			{
				OutEngineVisuals->Add(PartIndex).Mesh = Component;
			}
			for (int32 LayerIndex = 1; LayerIndex < Layers.Num(); ++LayerIndex)
			{
				const CosmVesselVisuals::FLayer& Layer = Layers[LayerIndex];
				if (!Layer.Mesh)
				{
					continue;
				}
				UStaticMeshComponent* Detail = NewObject<UStaticMeshComponent>(Owner);
				ConfigureComponent(*Detail, Layer.Mesh, Layer.Style, Layer.Color, nullptr, false, false);
				Detail->SetupAttachment(Component);
				Detail->SetRelativeTransform(
					Layer.Transform.GetRelativeTransform(Layers[0].Transform));
				Detail->RegisterComponent();
			}
			continue;
		}

		UStaticMesh* Mesh = CosmVesselVisuals::GetPartBaseMesh(*Part, &Instance.Fairing);
		if (!Mesh)
		{
			continue;
		}
		const FLinearColor Tint = CosmVesselVisuals::ResolveBaseColor(*Part);
		const CosmVesselVisuals::EStyle Style = CosmVesselVisuals::ResolveBaseStyle(*Part);
		const FTransform VisualTransform =
			CosmVesselVisuals::GetCustomizedBaseTransform(*Part, Instance.RelTransform, &Instance.Customization);
		UMaterialInterface* MaterialOverride = Part->Visual.Material.LoadSynchronous();

		const auto Key = MakeTuple(Instance.Stage, Mesh,
			static_cast<uint8>(Style), Tint, MaterialOverride);
		int32& BatchIndex = LastBatchByAppearance.FindOrAdd(Key, INDEX_NONE);
		if (BatchIndex == INDEX_NONE || Batches[BatchIndex].Transforms.Num() == MaxBatchSize)
		{
			BatchIndex = Batches.AddDefaulted();
			Batches[BatchIndex].Mesh = Mesh;
			Batches[BatchIndex].Tint = Tint;
			Batches[BatchIndex].Style = Style;
			Batches[BatchIndex].Material = MaterialOverride;
			Batches[BatchIndex].Stage = Instance.Stage;
		}
		const int32 InstanceIndex = Batches[BatchIndex].Transforms.Add(VisualTransform);
		if (OutEngineVisuals && Part->HasEngine())
		{
			Batches[BatchIndex].EngineInstances.Emplace(PartIndex, InstanceIndex);
		}
	}
	for (FBatch& Batch : Batches)
	{
		FVector CenterCm = FVector::ZeroVector;
		for (const FTransform& Transform : Batch.Transforms)
		{
			CenterCm += Transform.GetLocation();
		}
		CenterCm /= Batch.Transforms.Num();
		for (FTransform& Transform : Batch.Transforms)
		{
			Transform.AddToTranslation(-CenterCm);
		}
		UInstancedStaticMeshComponent* Component = NewObject<UInstancedStaticMeshComponent>(Owner);
		ConfigureComponent(*Component, Batch.Mesh, Batch.Style, Batch.Tint,
			Batch.Material, true, true);
		Component->SetupAttachment(AttachRoot);
		Component->SetRelativeLocation(CenterCm);
		Component->AddInstances(Batch.Transforms, false, false, false);
		Component->RegisterComponent();
		OutMeshes.Add(Component);
		OutStages.Add(Batch.Stage);
		if (OutPartIndices)
		{
			OutPartIndices->Add(INDEX_NONE);
		}
		if (OutEngineVisuals)
		{
			for (const auto& Entry : Batch.EngineInstances)
			{
				FEngineVisual& Visual = OutEngineVisuals->Add(Entry.Key);
				Visual.Mesh = Component;
				Visual.InstanceIndex = Entry.Value;
			}
		}
	}
}
