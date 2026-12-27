// P0 VAB visual composition: procedural identity details, style materials and
// pivot/base transforms shared by the hangar preview and flight visuals.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmVesselPartCatalog.h"
#include "CosmVesselTypes.h"
#include "CosmVesselVisuals.h"
#include "Engine/StaticMesh.h"
#include "PhysicsEngine/BodySetup.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeExit.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

namespace
{
	bool IsFiniteVector(const FVector& V)
	{
		return FMath::IsFinite(V.X) && FMath::IsFinite(V.Y) && FMath::IsFinite(V.Z);
	}

	bool IsFiniteQuat(const FQuat& Q)
	{
		return FMath::IsFinite(Q.X) && FMath::IsFinite(Q.Y)
			&& FMath::IsFinite(Q.Z) && FMath::IsFinite(Q.W);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmCF25ModelTest, "CosmFoundry.Part.CF25",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmCF25ModelTest::RunTest(const FString& Parameters)
{
	auto* Switch = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.Parts.CF25"));
	if (!TestNotNull(TEXT("CF25 switch"), Switch)) { return false; }
	const int32 Previous = Switch->GetInt();
	ON_SCOPE_EXIT { Switch->SetWithCurrentPriority(Previous); };
	double Height = 0;
	for (FName Id : {FName(TEXT("pod_mk2")), FName(TEXT("decoupler_m")), FName(TEXT("tank_m")), FName(TEXT("engine_forge"))})
	{
		Switch->SetWithCurrentPriority(0);
		const auto* Plain = CosmPartCatalog::CreatePart(GetTransientPackage(), Id);
		Switch->SetWithCurrentPriority(1);
		const auto* Part = CosmPartCatalog::CreatePart(GetTransientPackage(), Id);
		if (!Plain || !Part) { return false; }
		TestTrue(TEXT("Physical envelope unchanged"), Plain->Physics.SizeM.Equals(Part->Physics.SizeM));
		TestEqual(TEXT("Unchanged mass"), Plain->Physics.DryMassKg, Part->Physics.DryMassKg);
		TestEqual(TEXT("Unchanged thrust"), Plain->Engine.MaxThrustN, Part->Engine.MaxThrustN);
		auto* Mesh = Part->Visual.Mesh.LoadSynchronous();
		if (!TestNotNull(*Id.ToString(), Mesh)) { return false; }
		const auto Bounds = Mesh->GetBounds();
		TestTrue(TEXT("Centred normalized mesh"), Bounds.Origin.IsNearlyZero(0.25)
			&& Bounds.BoxExtent.X > 49.0 && Bounds.BoxExtent.X < 51.0
			&& Bounds.BoxExtent.Y > 49.0 && Bounds.BoxExtent.Y < 51.0
			&& Bounds.BoxExtent.Z > 49.0 && Bounds.BoxExtent.Z < 51.0);
		TestTrue(TEXT("VAB picking shape"), Mesh->GetBodySetup() && Mesh->GetBodySetup()->AggGeom.GetElementCount() > 0);
		TestTrue(TEXT("PBR slots"), Mesh->GetStaticMaterials().Num() >= 5 && Mesh->GetMaterial(0)
			&& Mesh->GetMaterial(0) == Part->Visual.Material.LoadSynchronous());
		TArray<CosmVesselVisuals::FLayer> Layers;
		CosmVesselVisuals::ComposePartLayers(*Part, FTransform(FQuat::Identity, FVector::ZeroVector, Part->GetVisualScaleM()), Layers);
		TestTrue(TEXT("Single authored mesh"), Layers.Num() == 1 && Layers[0].Mesh == Mesh);
		const double Span = Bounds.BoxExtent.Z * 0.02 * Part->GetVisualScaleM().Z;
		if (!TestEqual(TEXT("Two axial nodes"), Part->AttachNodes.Num(), 2)) { return false; }
		TestEqual(TEXT("Seat spacing"), Part->AttachNodes[0].RelativePosM.Z - Part->AttachNodes[1].RelativePosM.Z, Span, 0.001);
		Height += Span;
	}
	TestEqual(TEXT("Assembled height in metres"), Height, 12.25, 0.001);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmPartVisualComposerTest,
	"CosmFoundry.Part.VisualComposer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmPartVisualComposerTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UObject* Outer = GetTransientPackage();

	auto Compose = [&](const UPartDefinition& Part, TArray<CosmVesselVisuals::FLayer>& Out)
	{
		const FTransform Instance(
			FRotator(0.0, 35.0, 10.0),
			FVector(120.0, -40.0, 360.0),
			Part.GetVisualScaleM());
		CosmVesselVisuals::ComposePartLayers(Part, Instance, Out);
		return Instance;
	};

	const TArray<FName>& Ids = CosmPartCatalog::GetPartIds();
	TestTrue(TEXT("Catalog has part ids"), Ids.Num() > 0);
	int32 DetailLayersTotal = 0;
	TMap<FName, int32> LayerCountById;
	for (const FName& Id : Ids)
	{
		UPartDefinition* Part = CosmPartCatalog::CreatePart(Outer, Id);
		if (!TestNotNull(*FString::Printf(TEXT("Catalog part %s resolves"), *Id.ToString()), Part))
		{
			continue;
		}
		TArray<CosmVesselVisuals::FLayer> Layers;
		Compose(*Part, Layers);
		if (!TestTrue(*FString::Printf(TEXT("%s has at least a base visual layer"), *Id.ToString()),
			Layers.Num() >= 1))
		{
			continue;
		}
		LayerCountById.Add(Id, Layers.Num());
		TestTrue(*FString::Printf(TEXT("%s base layer is marked and has a mesh"), *Id.ToString()),
			Layers[0].bBase && Layers[0].Mesh != nullptr);
		for (int32 Index = 0; Index < Layers.Num(); ++Index)
		{
			const auto& Layer = Layers[Index];
			const FVector Scale = Layer.Transform.GetScale3D();
			TestTrue(*FString::Printf(TEXT("%s layer %d has a mesh"), *Id.ToString(), Index),
				Layer.Mesh != nullptr);
			TestTrue(*FString::Printf(TEXT("%s layer %d transform is finite"), *Id.ToString(), Index),
				IsFiniteVector(Layer.Transform.GetLocation())
				&& IsFiniteQuat(Layer.Transform.GetRotation())
				&& IsFiniteVector(Scale)
				&& Scale.X > 0.0 && Scale.Y > 0.0 && Scale.Z > 0.0);
			if (Index > 0)
			{
				TestFalse(*FString::Printf(TEXT("%s detail layer %d is not base"), *Id.ToString(), Index),
					Layer.bBase);
				++DetailLayersTotal;
			}
		}
	}
	TestTrue(TEXT("Catalog composition generates procedural detail layers"), DetailLayersTotal > 0);

	// Distinct identity detail counts for representative roles.
	auto CheckLayers = [&](const TCHAR* Id, int32 Expected)
	{
		const int32* Count = LayerCountById.Find(FName(Id));
		TestEqual(*FString::Printf(TEXT("%s composes %d visual layers"), Id, Expected),
			Count ? *Count : 0, Expected);
	};
	CheckLayers(TEXT("tank_l"), 3);          // base + two tank bands
	CheckLayers(TEXT("engine_mainsail"), 3); // base + nozzle skirt + mount ring
	CheckLayers(TEXT("pod_mk1"), 4);         // base + window + hatch + bottom ring
	CheckLayers(TEXT("decoupler_s"), 3);     // base + amber ring + dark stripe
	CheckLayers(TEXT("fairing_s"), 2);       // base + seam ring
	CheckLayers(TEXT("parachute"), 2);       // base + pack band
	CheckLayers(TEXT("solar_s"), 3);         // base + solar plate + spine
	CheckLayers(TEXT("battery_s"), 2);       // base + status strip
	// Imported fins include the tip stripe. Check the procedural fallback independently.
	{
		auto* Switch = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.Parts.CF25"));
		if (!TestNotNull(TEXT("Fin mesh switch"), Switch)) { return false; }
		const int32 Previous = Switch->GetInt();
		ON_SCOPE_EXIT { Switch->SetWithCurrentPriority(Previous); };
		CheckLayers(TEXT("fin_basic"), Previous ? 1 : 2);
		Switch->SetWithCurrentPriority(0);
		const auto* Primitive = CosmPartCatalog::CreatePart(Outer, TEXT("fin_basic"));
		if (!TestNotNull(TEXT("Procedural fin"), Primitive)) { return false; }
		TArray<CosmVesselVisuals::FLayer> Fallback;
		Compose(*Primitive, Fallback);
		TestEqual(TEXT("Procedural fin keeps its tip stripe"), Fallback.Num(), 2);
	}

	// Default catalog tint is replaced by a deterministic role palette.
	UPartDefinition* Tank = CosmPartCatalog::CreatePart(Outer, TEXT("tank_l"));
	if (TestNotNull(TEXT("Tank part exists"), Tank))
	{
		TestTrue(TEXT("Catalog default tint resolves to a non-default base colour"),
			!CosmVesselVisuals::IsDefaultTint(CosmVesselVisuals::ResolveBaseColor(*Tank)));
		Tank->Visual.Tint = FLinearColor(0.12f, 0.22f, 0.32f, 1.0f);
		TestTrue(TEXT("Explicit Visual.Tint overrides the category palette"),
			CosmVesselVisuals::ResolveBaseColor(*Tank).Equals(
				FLinearColor(0.12f, 0.22f, 0.32f, 1.0f), 0.001f));
	}

	// Pivot correction shifts the base mesh inside the part frame.
	if (TestNotNull(TEXT("Tank part exists for pivot test"), Tank))
	{
		const FVector SavedPivot = Tank->Visual.PivotOffsetM;
		Tank->Visual.PivotOffsetM = FVector(0.5, 0.0, 1.25);
		const FQuat Rotation = FRotator(0.0, 90.0, 0.0).Quaternion();
		const FTransform Instance(Rotation, FVector(10.0, 20.0, 30.0),
			Tank->GetVisualScaleM());
		const FTransform Base = CosmVesselVisuals::GetBaseTransform(*Tank, Instance);
		const FVector Expected = Instance.GetLocation()
			+ Rotation.RotateVector(Tank->GetVisualPivotCm());
		TestTrue(TEXT("GetBaseTransform applies the authored pivot offset"),
			Base.GetLocation().Equals(Expected, 0.001));
		const FQuat& KeptRotation = Base.GetRotation();
		TestTrue(TEXT("GetBaseTransform keeps rotation and scale"),
			KeptRotation.Equals(Rotation, 0.001) && Base.GetScale3D().Equals(Instance.GetScale3D(), 0.001));

		TArray<CosmVesselVisuals::FLayer> PivotLayers;
		CosmVesselVisuals::ComposePartLayers(*Tank, Instance, PivotLayers);
		TestTrue(TEXT("Composed base layer uses the pivot-corrected transform"),
			PivotLayers.Num() > 0
			&& PivotLayers[0].Transform.GetLocation().Equals(Expected, 0.001));
		Tank->Visual.PivotOffsetM = SavedPivot;
	}

	// Custom mesh parts keep only the authored base layer (no procedural overlay).
	UPartDefinition* Custom = CosmPartCatalog::CreatePart(Outer, TEXT("tank_l"));
	UStaticMesh* CustomMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (TestNotNull(TEXT("Custom mesh sample loads"), CustomMesh)
		&& TestNotNull(TEXT("Custom mesh part exists"), Custom))
	{
		Custom->Visual.Mesh = CustomMesh;
		TArray<CosmVesselVisuals::FLayer> Layers;
		Compose(*Custom, Layers);
		TestEqual(TEXT("Custom mesh part composes only its base layer"), Layers.Num(), 1);
		TestTrue(TEXT("Custom mesh layer references the authored mesh"),
			Layers.Num() == 1 && Layers[0].Mesh == CustomMesh && Layers[0].bBase);
	}

	// Material style templates: painted uses the lit shape material, glass/solar
	// and emissive use the unlit/additive emissive template.
	UMaterialInterface* Painted = CosmVesselVisuals::GetStyleTemplate(CosmVesselVisuals::EStyle::Painted);
	UMaterialInterface* Metal = CosmVesselVisuals::GetStyleTemplate(CosmVesselVisuals::EStyle::Metal);
	UMaterialInterface* Solar = CosmVesselVisuals::GetStyleTemplate(CosmVesselVisuals::EStyle::Solar);
	UMaterialInterface* Glass = CosmVesselVisuals::GetStyleTemplate(CosmVesselVisuals::EStyle::Glass);
	UMaterialInterface* Emissive = CosmVesselVisuals::GetStyleTemplate(CosmVesselVisuals::EStyle::Emissive);
	TestTrue(TEXT("Painted and metal share the lit base template"), Painted && Metal && Painted == Metal);
	TestTrue(TEXT("Solar, glass and emissive share the emissive template"),
		Solar && Glass && Emissive && Solar == Glass && Glass == Emissive);
	TestTrue(TEXT("Emissive and painted templates differ"), Painted && Solar && Painted != Solar);
	UMaterialInterface* SolarInstanced = CosmVesselVisuals::GetStyleTemplate(
		CosmVesselVisuals::EStyle::Solar, true);
	TestTrue(TEXT("Instanced emissive styles fall back to the lit shape material"),
		SolarInstanced && SolarInstanced == Painted && SolarInstanced != Solar);
	TestTrue(TEXT("Style labels are non-empty"),
		FCString::Strlen(CosmVesselVisuals::StyleLabel(CosmVesselVisuals::EStyle::Solar)) > 0);
	// EStyle -> ART_DIRECTION token / master material mapping and palette lookup.
	{
		const CosmVesselVisuals::FCosmStyleSpec PaintedSpec =
			CosmVesselVisuals::GetStyleSpec(CosmVesselVisuals::EStyle::Painted);
		TestEqual(TEXT("Painted maps to Cosm.Surface.Painted"),
			PaintedSpec.Token, FName(TEXT("Cosm.Surface.Painted")));
		TestEqual(TEXT("Painted maps to M_Cosm_Painted"),
			PaintedSpec.MaterialId, FName(TEXT("M_Cosm_Painted")));
		TestEqual(TEXT("Emissive maps to Cosm.Signal.Emissive"),
			CosmVesselVisuals::GetStyleSpec(CosmVesselVisuals::EStyle::Emissive).Token,
			FName(TEXT("Cosm.Signal.Emissive")));
		TestEqual(TEXT("EngineMetal maps to M_Cosm_EngineAlloy"),
			CosmVesselVisuals::GetStyleSpec(CosmVesselVisuals::EStyle::EngineMetal).MaterialId,
			FName(TEXT("M_Cosm_EngineAlloy")));
		const TCHAR* ExpectedTokens[9] = {
			TEXT("Cosm.Surface.Painted"), TEXT("Cosm.Surface.BareMetal"),
			TEXT("Cosm.Surface.EngineAlloy"), TEXT("Cosm.Surface.HeatShield"),
			TEXT("Cosm.Surface.Foil"), TEXT("Cosm.Surface.Glass"),
			TEXT("Cosm.Surface.Solar"), TEXT("Cosm.Surface.Accent"),
			TEXT("Cosm.Signal.Emissive")
		};
		for (int32 StyleIndex = 0; StyleIndex < 9; ++StyleIndex)
		{
			const CosmVesselVisuals::FCosmStyleSpec Spec =
				CosmVesselVisuals::GetStyleSpec(
					static_cast<CosmVesselVisuals::EStyle>(StyleIndex));
			TestEqual(*FString::Printf(TEXT("Style %d token"), StyleIndex),
				Spec.Token, FName(ExpectedTokens[StyleIndex]));
			TestTrue(*FString::Printf(TEXT("Style %d material id"), StyleIndex),
				!Spec.MaterialId.IsNone()
				&& Spec.MaterialId.ToString().StartsWith(TEXT("M_Cosm_")));
		}
		const FLinearColor Ceramic = CosmVesselVisuals::GetArtColorToken(
			TEXT("Hull.CeramicWhite"));
		TestTrue(TEXT("Art color token resolves to documented sRGB"),
			Ceramic.Equals(FLinearColor::FromSRGBColor(FColor(0xD8, 0xD5, 0xCA)), 0.0001f));
		TestTrue(TEXT("Signal tokens resolve"),
			!CosmVesselVisuals::GetArtColorToken(TEXT("Signal.Select")).Equals(
				CosmVesselVisuals::GetArtColorToken(TEXT("Hull.Silver")), 0.01f));
		const FLinearColor Fallback(0.1f, 0.2f, 0.3f, 1.0f);
		TestTrue(TEXT("Unknown token returns fallback"),
			CosmVesselVisuals::GetArtColorToken(TEXT("No.Such.Token"), Fallback).Equals(Fallback));
	}

	for (int32 StyleIndex = 0; StyleIndex <= static_cast<int32>(CosmVesselVisuals::EStyle::Emissive); ++StyleIndex)
	{
		const auto Style = static_cast<CosmVesselVisuals::EStyle>(StyleIndex);
		UMaterialInstanceDynamic* Material = CosmVesselVisuals::CreateStyleMaterial(
			Outer, Style, FLinearColor(0.3f, 0.5f, 0.7f, 1.0f));
		TestNotNull(*FString::Printf(TEXT("Style %d creates a dynamic material"),
			StyleIndex), Material);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
