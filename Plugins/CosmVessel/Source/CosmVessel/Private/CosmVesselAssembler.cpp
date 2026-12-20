#include "CosmVesselAssembler.h"

#include "CosmStructure.h"
#include "CosmVesselPartCatalog.h"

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
		Part->bConfigMigrated = true;
		Part->Engine.MaxThrustN = ThrustN;
		Part->Engine.IspSec = IspSec;
		Part->Tank.CapacityKg = FuelKg;
		Part->Physics.WingAreaM2 = WingAreaM2;
		Part->Physics.LiftCoefficient = LiftCoefficient;
		Part->bIsCommand = Category == EPartCategory::Command;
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
		// Authoring is in meters; UE component transforms are centimeters.
		Instance.RelTransform = FTransform(
			Rotation, Position * 100.0, Scale);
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
	if (!Outer)
	{
		return nullptr;
	}

	UVesselDefinition* Definition = NewObject<UVesselDefinition>(Outer);
	if (!Definition)
	{
		return nullptr;
	}

	const int32 Stages = FMath::Clamp(Config.StageCount, 1, 3);
	const int32 BoosterCount = FMath::Clamp(Config.BoosterCount, 0, 4);
	const int32 TankScale = FMath::Clamp(Config.TankScale, 1, 3);
	const int32 CoreEngines = FMath::Clamp(Config.CoreEngineCount, 1, 3);
	const double PayloadKg = FMath::Max(Config.PayloadMassKg, 0.0);

	double BaseZ = -12.0;
	const double StackBottomZ = BaseZ;
	double TopZ = BaseZ;
	for (int32 Stage = 0; Stage < Stages; ++Stage)
	{
		const bool bBottom = Stage == 0;
		const double Radius = bBottom ? 2.8 : 2.2;
		const double TankH = (bBottom ? 7.0 : 5.0) * TankScale;
		const double CenterZ = BaseZ + TankH * 0.5;

		const FString TankId = FString::Printf(TEXT("stage%d_tank"), Stage);
		AddPart(Definition, FName(*TankId), EPartCategory::FuelTank,
			ECosmPartShape::Cylinder, Stage, FVector(0.0, 0.0, CenterZ),
			FVector(Radius, Radius, TankH), FRotator::ZeroRotator,
			bBottom ? 900.0 : 620.0, 0.0, 300.0,
			(bBottom ? 11000.0 : 5200.0) * TankScale);

		const FString EngineId = FString::Printf(TEXT("stage%d_engine"), Stage);
		AddPart(Definition, FName(*EngineId), EPartCategory::Engine,
			ECosmPartShape::Cone, Stage, FVector(0.0, 0.0, BaseZ - 1.1),
			FVector(1.3, 1.3, 2.3), FRotator(180.0, 0.0, 0.0),
			320.0, bBottom ? 240000.0 : 80000.0,
			bBottom ? 285.0 : 340.0, 0.0);

		// Adapter ring between stack sections.
		if (Stage + 1 < Stages)
		{
			const FString AdapterId = FString::Printf(TEXT("stage%d_adapter"), Stage);
			AddPart(Definition, FName(*AdapterId), EPartCategory::Structure,
				ECosmPartShape::Cone, Stage + 1,
				FVector(0.0, 0.0, BaseZ + TankH + 0.35),
				FVector(2.3, 2.3, 0.9), FRotator::ZeroRotator,
				120.0, 0.0, 300.0, 0.0);
		}

		TopZ = BaseZ + TankH;
		BaseZ = TopZ + 0.5;
	}

	// Core engine cluster on the first stage.
	for (int32 Index = 1; Index < CoreEngines; ++Index)
	{
		const double Angle = 2.0 * UE_DOUBLE_PI
			* static_cast<double>(Index - 1) / static_cast<double>(CoreEngines - 1);
		const FString EngineId = FString::Printf(TEXT("core_engine_%d"), Index);
		AddPart(Definition, FName(*EngineId), EPartCategory::Engine,
			ECosmPartShape::Cone, 0,
			FVector(FMath::Cos(Angle) * 1.55, FMath::Sin(Angle) * 1.55, -13.1),
			FVector(1.15, 1.15, 2.1), FRotator(180.0, 0.0, 0.0),
			260.0, 160000.0, 285.0, 0.0);
	}

	// Fins on the bottom stage.
	for (int32 Index = 0; Index < 4; ++Index)
	{
		const double Angle = UE_DOUBLE_PI * 0.5 * static_cast<double>(Index);
		const FString FinId = FString::Printf(TEXT("fin_%d"), Index);
		AddPart(Definition, FName(*FinId), EPartCategory::Structure,
			ECosmPartShape::Wing, 0,
			FVector(FMath::Cos(Angle) * 2.0, FMath::Sin(Angle) * 2.0, -9.2),
			FVector(0.16, 2.2, 2.8),
			FRotator(0.0, FMath::RadiansToDegrees(Angle), 0.0),
			70.0, 0.0, 300.0, 0.0, 2.5, 0.2);
	}

	// Radial boosters (0/2/4) around the first stage.
	for (int32 Index = 0; Index < BoosterCount; ++Index)
	{
		const double Angle = 2.0 * UE_DOUBLE_PI * static_cast<double>(Index)
			/ static_cast<double>(BoosterCount);
		const double Radius = 3.25;
		const double BoosterH = 6.0 * TankScale;
		const FString TankId = FString::Printf(TEXT("booster%d_tank"), Index);
		const FString EngineId = FString::Printf(TEXT("booster%d_engine"), Index);
		AddPart(Definition, FName(*TankId), EPartCategory::FuelTank,
			ECosmPartShape::Cylinder, 0,
			FVector(FMath::Cos(Angle) * Radius, FMath::Sin(Angle) * Radius,
				StackBottomZ + BoosterH * 0.5 - 0.5),
			FVector(1.35, 1.35, BoosterH), FRotator::ZeroRotator,
			480.0, 0.0, 285.0, 4200.0 * TankScale);
		AddPart(Definition, FName(*EngineId), EPartCategory::Engine,
			ECosmPartShape::Cone, 0,
			FVector(FMath::Cos(Angle) * Radius, FMath::Sin(Angle) * Radius,
				StackBottomZ - 1.5),
			FVector(1.0, 1.0, 2.0), FRotator(180.0, 0.0, 0.0),
			320.0, 210000.0, 285.0, 0.0);
	}

	// Payload stack and command pod.
	if (PayloadKg > 0.0)
	{
		AddPart(Definition, TEXT("payload"), EPartCategory::Utility,
			ECosmPartShape::Cube, Stages - 1,
			FVector(0.0, 0.0, BaseZ + 1.2),
			FVector(1.6, 1.6, 1.8), FRotator::ZeroRotator,
			PayloadKg, 0.0, 300.0, 0.0);
	}
	AddPart(Definition, TEXT("command_pod"), EPartCategory::Command,
		ECosmPartShape::Sphere, Stages - 1,
		FVector(0.0, 0.0, BaseZ + (PayloadKg > 0.0 ? 3.8 : 2.2)),
		FVector(1.7, 1.7, 1.7), FRotator::ZeroRotator,
		900.0, 0.0, 300.0, 0.0);
	AddPart(Definition, TEXT("nose_cone"), EPartCategory::Structure,
		ECosmPartShape::Cone, Stages - 1,
		FVector(0.0, 0.0, BaseZ + (PayloadKg > 0.0 ? 6.2 : 4.6)),
		FVector(1.5, 1.5, 3.0), FRotator::ZeroRotator,
		120.0, 0.0, 300.0, 0.0);

	return Definition;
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

	// Forward is +X. Parts are primitive shapes until a content pass.
	AddPart(Definition, TEXT("fuselage"), EPartCategory::FuelTank,
		ECosmPartShape::Cylinder, 0, FVector(0.0, 0.0, 0.0),
		FVector(1.4, 1.4, 7.0), FRotator(0.0, 90.0, 0.0),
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
		FVector(0.8, 0.8, 2.0), FRotator(0.0, 90.0, 0.0),
		250.0, 40000.0, 5000.0, 0.0);
	AddPart(Definition, TEXT("jet_right"), EPartCategory::Engine,
		ECosmPartShape::Cylinder, 0, FVector(-2.7, -1.6, 0.0),
		FVector(0.8, 0.8, 2.0), FRotator(0.0, 90.0, 0.0),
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
	// Catalog reference stacks: 2 or 3 stages. Configurations that exercise a
	// knob the catalog builder does not parameterise yet keep the older
	// procedural recipe so the VAB preview stays truthful.
	const int32 StageCount = FMath::Clamp(Config.StageCount, 1, 3);
	if ((StageCount != 2 && StageCount != 3)
		|| Config.TankScale != 1
		|| Config.CoreEngineCount != 1
		|| Config.PayloadMassKg > 1.0)
	{
		return CreateConfiguredRocket(Outer, Config);
	}

	UVesselDefinition* Definition = NewObject<UVesselDefinition>(Outer);
	if (!Definition)
	{
		return nullptr;
	}

	auto AddCatalog = [Definition](
		FName Id, int32 Stage, const FVector& PositionM, const FRotator& Rotation)
	{
		UPartDefinition* Part = CosmPartCatalog::CreatePart(Definition, Id);
		if (!Part)
		{
			return;
		}
		FCosmVesselPartInstance& Instance = Definition->Parts.AddDefaulted_GetRef();
		Instance.Part = Part;
		Instance.Stage = Stage;
		Instance.RelTransform = FTransform(
			Rotation, PositionM * 100.0, Part->GetVisualScaleM());
	};

	double FinRadiusM = 1.55;
	double SrbRadiusM = 3.25;

	if (StageCount == 3)
	{
		// Three-stage reference stack, bottom to top:
		//   L-9 + Mainsail  ->  M-6 + Kestrel  ->  FL-T800 + Terrier + pod.
		AddCatalog(TEXT("tank_l"), 0, FVector(0.0, 0.0, -7.5), FRotator::ZeroRotator);
		AddCatalog(TEXT("engine_mainsail"), 0, FVector(0.0, 0.0, -13.6),
			FRotator(180.0, 0.0, 0.0));
		AddCatalog(TEXT("decoupler_m"), 0, FVector(0.0, 0.0, -2.6), FRotator::ZeroRotator);

		AddCatalog(TEXT("tank_m"), 1, FVector(0.0, 0.0, 1.1), FRotator::ZeroRotator);
		AddCatalog(TEXT("engine_kestrel"), 1, FVector(0.0, 0.0, -3.0),
			FRotator(180.0, 0.0, 0.0));
		AddCatalog(TEXT("decoupler_s"), 1, FVector(0.0, 0.0, 4.35), FRotator::ZeroRotator);

		AddCatalog(TEXT("tank_s_long"), 2, FVector(0.0, 0.0, 6.7), FRotator::ZeroRotator);
		AddCatalog(TEXT("engine_terrier"), 2, FVector(0.0, 0.0, 4.3),
			FRotator(180.0, 0.0, 0.0));
		AddCatalog(TEXT("pod_mk1"), 2, FVector(0.0, 0.0, 9.35), FRotator::ZeroRotator);
		AddCatalog(TEXT("nose_cone"), 2, FVector(0.0, 0.0, 11.7), FRotator::ZeroRotator);
		AddCatalog(TEXT("parachute"), 2, FVector(0.0, 0.0, 12.8), FRotator::ZeroRotator);

		FinRadiusM = 2.1;
		SrbRadiusM = 3.55;
	}
	else
	{
		// Two-stage reference stack.
		AddCatalog(TEXT("tank_m"), 0, FVector(0.0, 0.0, -9.0), FRotator::ZeroRotator);
		AddCatalog(TEXT("engine_reliant"), 0, FVector(0.0, 0.0, -13.3),
			FRotator(180.0, 0.0, 0.0));
		AddCatalog(TEXT("decoupler_m"), 0, FVector(0.0, 0.0, -5.75), FRotator::ZeroRotator);
		AddCatalog(TEXT("tank_s_long"), 1, FVector(0.0, 0.0, -3.6), FRotator::ZeroRotator);
		AddCatalog(TEXT("engine_terrier"), 1, FVector(0.0, 0.0, -5.8),
			FRotator(180.0, 0.0, 0.0));
		AddCatalog(TEXT("pod_mk1"), 1, FVector(0.0, 0.0, -0.55), FRotator::ZeroRotator);
		AddCatalog(TEXT("nose_cone"), 1, FVector(0.0, 0.0, 1.95), FRotator::ZeroRotator);
		AddCatalog(TEXT("parachute"), 1, FVector(0.0, 0.0, 3.4), FRotator::ZeroRotator);
	}

	for (int32 Index = 0; Index < 4; ++Index)
	{
		const double Angle = UE_DOUBLE_PI * 0.5 * Index;
		const FString Id = TEXT("fin_basic");
		AddCatalog(*Id, 0,
			FVector(FMath::Cos(Angle) * FinRadiusM,
				FMath::Sin(Angle) * FinRadiusM, -10.6),
			FRotator(0.0, FMath::RadiansToDegrees(Angle), 0.0));
	}

	const int32 BoosterCount = FMath::Clamp(Config.BoosterCount, 0, 4);
	for (int32 Index = 0; Index < BoosterCount; ++Index)
	{
		const double Angle = 2.0 * UE_DOUBLE_PI
			* static_cast<double>(Index) / static_cast<double>(BoosterCount);
		AddCatalog(TEXT("srb_kickback"), 0,
			FVector(FMath::Cos(Angle) * SrbRadiusM,
				FMath::Sin(Angle) * SrbRadiusM, -8.5),
			FRotator::ZeroRotator);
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
		const double BottomM = Instance.RelTransform.GetLocation().Z / 100.0
			- Part->Physics.GetProxyExtentM().Z;
		LowestZ = FMath::Min(LowestZ, BottomM);
	}
	return LowestZ == TNumericLimits<double>::Max() ? 0.0 : LowestZ;
}

double CosmVesselAssembler::ComputeGroundContactClearanceM(
	const UVesselDefinition& Definition, int32 MinStage)
{
	return FMath::Max(-ComputeLowestPartBottomM(Definition, MinStage) + 0.5, 0.5);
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
	for (int32 Index = 0; Index < Definition.Parts.Num(); ++Index)
	{
		const FCosmVesselPartInstance& Instance = Definition.Parts[Index];
		if (Instance.Stage != Stage || !Instance.Part)
		{
			continue;
		}
		OutLink.ChildPartIndices.Add(Index);
		if (Instance.Part->bDecoupler && (OutLink.DecouplerPartIndex == INDEX_NONE
			|| Instance.Part->PartId.LexicalLess(OutLink.DecouplerPartId)))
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
		// Keep the release set to the parts actually joined to this decoupler;
		// the plain stage list stays as the fallback when topology is unusable.
		TArray<int32> Component;
		if (CosmStructure::DecouplerReleaseSet(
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

void CosmVesselAssembler::RemoveReleasedVisuals(int32 MinStage,
	TArray<TObjectPtr<UStaticMeshComponent>>& Meshes, TArray<int32>& Stages)
{
	check(Meshes.Num() == Stages.Num());
	int32 Kept = 0;
	for (int32 Index = 0; Index < Meshes.Num(); ++Index)
	{
		if (!Meshes[Index])
		{
			continue;
		}
		if (Stages[Index] < MinStage)
		{
			Meshes[Index]->DestroyComponent();
			continue;
		}
		Meshes[Kept] = Meshes[Index];
		Stages[Kept++] = Stages[Index];
	}
	Meshes.SetNum(Kept, EAllowShrinking::No);
	Stages.SetNum(Kept, EAllowShrinking::No);
}

UStaticMesh* CosmVesselAssembler::GetPartMesh(const UPartDefinition& Part)
{
	if (UStaticMesh* Mesh = Part.Visual.Mesh.LoadSynchronous()) { return Mesh; }
	return LoadShapeMesh(Part.Shape);
}

void CosmVesselAssembler::BuildPartVisuals(
	AActor* Owner,
	USceneComponent* AttachRoot,
	const UVesselDefinition& Definition,
	int32 MinStage,
	TArray<UStaticMeshComponent*>& OutMeshes,
	TArray<int32>& OutStages)
{
	if (!Owner || !AttachRoot)
	{
		return;
	}

	static TWeakObjectPtr<UMaterialInterface> BaseMaterial;
	if (!BaseMaterial.IsValid())
	{
		BaseMaterial = LoadObject<UMaterialInterface>(
			nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	}

	// Keep small craft individually articulated. A large design carries at most
	// 128 like-shaped, like-coloured instances in each stage-local flex/debris batch.
	constexpr int32 InstanceThreshold = 256;
	constexpr int32 MaxBatchSize = 128;
	const bool bBatch = Definition.Parts.Num() >= InstanceThreshold;
	struct FBatch
	{
		UStaticMesh* Mesh = nullptr;
		UMaterialInterface* Material = nullptr;
		FLinearColor Tint;
		int32 Stage = 0;
		TArray<FTransform> Transforms;
	};
	TArray<FBatch> Batches;
	TMap<TTuple<int32, UStaticMesh*, FLinearColor>, int32> LastBatchByAppearance;
	TMap<ECosmPartShape, UStaticMesh*> ShapeMeshes;
	TMap<FLinearColor, UMaterialInstanceDynamic*> Tints;
	auto PrepareComponent = [&](UStaticMeshComponent& Component, UStaticMesh* Mesh,
		const FLinearColor& Tint, int32 Stage, UMaterialInterface* MaterialOverride)
	{
		Component.SetMobility(EComponentMobility::Movable);
		Component.SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Component.SetGenerateOverlapEvents(false);
		Component.SetCanEverAffectNavigation(false);
		Component.SetCastShadow(true);
		Component.SetStaticMesh(Mesh);
		Component.SetupAttachment(AttachRoot);
		if (MaterialOverride)
		{
			Component.SetMaterial(0, MaterialOverride);
		}
		else if (UMaterialInterface* Material = BaseMaterial.Get())
		{
			UMaterialInstanceDynamic*& Dynamic = Tints.FindOrAdd(Tint);
			if (!Dynamic)
			{
				Dynamic = UMaterialInstanceDynamic::Create(Material, Owner);
				if (Dynamic)
				{
					Dynamic->SetVectorParameterValue(TEXT("Color"), Tint);
				}
			}
			Component.SetMaterial(0, Dynamic);
		}
		OutMeshes.Add(&Component);
		OutStages.Add(Stage);
	};

	for (const FCosmVesselPartInstance& Instance : Definition.Parts)
	{
		const UPartDefinition* Part = Instance.Part;
		if (!Part || Instance.Stage < MinStage)
		{
			continue;
		}

		UStaticMesh* Mesh = Part->Visual.Mesh.LoadSynchronous();
		if (!Mesh)
		{
			UStaticMesh*& Primitive = ShapeMeshes.FindOrAdd(Part->Visual.Shape);
			if (!Primitive)
			{
				Primitive = LoadShapeMesh(Part->Visual.Shape);
			}
			Mesh = Primitive;
		}
		if (!Mesh)
		{
			continue;
		}
		UMaterialInterface* MaterialOverride = Part->Visual.Material.LoadSynchronous();
		// Pivot correction moves only the rendered mesh inside the part frame.
		FTransform VisualTransform = Instance.RelTransform;
		const FVector PivotCm = Part->GetVisualPivotCm();
		if (!PivotCm.IsNearlyZero())
		{
			VisualTransform.AddToTranslation(
				Instance.RelTransform.GetRotation().RotateVector(PivotCm));
		}
		if (!bBatch)
		{
			UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(Owner);
			PrepareComponent(*Component, Mesh, Part->Visual.Tint, Instance.Stage, MaterialOverride);
			Component->SetRelativeTransform(VisualTransform);
			Component->RegisterComponent();
			continue;
		}

		const auto Key = MakeTuple(Instance.Stage, Mesh, Part->Visual.Tint);
		int32& BatchIndex = LastBatchByAppearance.FindOrAdd(Key, INDEX_NONE);
		if (BatchIndex == INDEX_NONE || Batches[BatchIndex].Transforms.Num() == MaxBatchSize)
		{
			BatchIndex = Batches.AddDefaulted();
			Batches[BatchIndex].Mesh = Mesh;
			Batches[BatchIndex].Tint = Part->Visual.Tint;
			Batches[BatchIndex].Material = MaterialOverride;
			Batches[BatchIndex].Stage = Instance.Stage;
		}
		Batches[BatchIndex].Transforms.Add(VisualTransform);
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
		PrepareComponent(*Component, Batch.Mesh, Batch.Tint, Batch.Stage, Batch.Material);
		Component->SetRelativeLocation(CenterCm);
		Component->AddInstances(Batch.Transforms, false, false, false);
		Component->RegisterComponent();
	}
}
