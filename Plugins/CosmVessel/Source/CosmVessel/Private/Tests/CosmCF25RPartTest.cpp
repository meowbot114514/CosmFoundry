#if WITH_DEV_AUTOMATION_TESTS

#include "CosmRcs.h"
#include "CosmVesselPartCatalog.h"
#include "CosmVesselTypes.h"
#include "CosmVesselVisuals.h"
#include "Engine/StaticMesh.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "MeshDescription.h"
#include "PhysicsEngine/BodySetup.h"

namespace
{
	FVector RotateYaw(const FVector& V, double YawDeg)
	{
		const double Rad = FMath::DegreesToRadians(YawDeg);
		const double C = FMath::Cos(Rad);
		const double S = FMath::Sin(Rad);
		return FVector(V.X * C - V.Y * S, V.X * S + V.Y * C, V.Z);
	}

	double Determinant3(const FVector& C0, const FVector& C1, const FVector& C2)
	{
		return FVector::DotProduct(C0, FVector::CrossProduct(C1, C2));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmCF25RModelsTest, "CosmFoundry.Part.CF25R",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmCF25RModelsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	auto* Switch = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.Parts.CF25"));
	if (!TestNotNull(TEXT("CF25 switch"), Switch)) { return false; }
	const int32 Previous = Switch->GetInt();
	ON_SCOPE_EXIT { Switch->SetWithCurrentPriority(Previous); };

	int32 Authored = 0;
	int32 Procedural = 0;
	for (const FName Id : CosmPartCatalog::GetPartIds())
	{
		Switch->SetWithCurrentPriority(0);
		const UPartDefinition* Plain = CosmPartCatalog::CreatePart(GetTransientPackage(), Id);
		Switch->SetWithCurrentPriority(1);
		const UPartDefinition* Part = CosmPartCatalog::CreatePart(GetTransientPackage(), Id);
		if (!TestNotNull(TEXT("Plain definition"), Plain)
			|| !TestNotNull(TEXT("CF25R definition"), Part))
		{
			return false;
		}
		const FString Label = Id.ToString();
		TestTrue(*FString::Printf(TEXT("%s physical envelope is unchanged by the mesh"), *Label),
			Plain->Physics.SizeM.Equals(Part->Physics.SizeM)
			&& Plain->Physics.GetProxyExtentM().Equals(Part->Physics.GetProxyExtentM()));
		TestEqual(*FString::Printf(TEXT("%s mass is unchanged"), *Label),
			Part->Physics.DryMassKg, Plain->Physics.DryMassKg);
		TestEqual(*FString::Printf(TEXT("%s thrust is unchanged"), *Label),
			Part->Engine.MaxThrustN, Plain->Engine.MaxThrustN);
		TestTrue(*FString::Printf(TEXT("%s respects the off switch"), *Label), Plain->Visual.Mesh.IsNull());
		if (Part->FairingRole != ECosmFairingPartRole::None)
		{
			++Procedural;
			TestTrue(*FString::Printf(TEXT("%s stays procedural"), *Label), Part->Visual.Mesh.IsNull());
			TestNotNull(*FString::Printf(TEXT("%s builds a kit mesh"), *Label), CosmVesselVisuals::GetPartBaseMesh(*Part));
			continue;
		}
		++Authored;
		const FString AssetName = TEXT("SM_") + Label.ToLower();
		TestEqual(*FString::Printf(TEXT("%s binds its own mesh"), *Label),
			Part->Visual.Mesh.ToString(), TEXT("/Game/CF25/") + AssetName + TEXT(".") + AssetName);
		UStaticMesh* Mesh = Part->Visual.Mesh.LoadSynchronous();
		if (!TestNotNull(*FString::Printf(TEXT("%s mesh asset"), *Label), Mesh))
		{
			continue;
		}
		#if WITH_EDITOR
		if (Part->Category == EPartCategory::Wing && Id != TEXT("cfp-000006"))
		{
			TestEqual(TEXT("Fixed fin area retained"), Part->Physics.WingAreaM2, Plain->Physics.WingAreaM2);
			TestEqual(TEXT("Fixed fin lift retained"), Part->Physics.LiftCoefficient, Plain->Physics.LiftCoefficient);
			const FMeshDescription* Description = Mesh->GetMeshDescription(0);
			if (!TestNotNull(TEXT("Fin LOD0"), Description)) { continue; }
			// The root shoe spans the full thickness. Guard against FBX axis flips.
			const auto Positions = Description->GetVertexPositions();
			int32 Root = 0, Tip = 0;
			for (FVertexID Vertex : Description->Vertices().GetElementIDs())
			{
				const FVector3f V = Positions[Vertex];
				if (FMath::Abs(V.X) > 48.f)
				{
					Root += V.Y < -44.f;
					Tip += V.Y > 44.f;
				}
			}
			TestTrue(*FString::Printf(TEXT("%s shoe on -Y (root %d, tip %d)"), *Label, Root, Tip), Root > 0 && Tip == 0);
		}
#endif
		const FBoxSphereBounds Bounds = Mesh->GetBounds();
		TestTrue(*FString::Printf(TEXT("%s unit-cube bounds"), *Label),
			Bounds.Origin.IsNearlyZero(0.25)
			&& Bounds.BoxExtent.X > 49.0 && Bounds.BoxExtent.X < 51.0
			&& Bounds.BoxExtent.Y > 49.0 && Bounds.BoxExtent.Y < 51.0
			&& Bounds.BoxExtent.Z > 49.0 && Bounds.BoxExtent.Z < 51.0);
		TestTrue(*FString::Printf(TEXT("%s PBR slots and authored slot-0 material"), *Label),
			Mesh->GetStaticMaterials().Num() >= 5
			&& Mesh->GetMaterial(0)
			&& Mesh->GetMaterial(0) == Part->Visual.Material.LoadSynchronous());
		TestTrue(*FString::Printf(TEXT("%s VAB picking collision"), *Label),
			Mesh->GetBodySetup() && Mesh->GetBodySetup()->AggGeom.GetElementCount() > 0);
		TArray<CosmVesselVisuals::FLayer> Layers;
		CosmVesselVisuals::ComposePartLayers(*Part,
			FTransform(FQuat::Identity, FVector::ZeroVector, Part->GetVisualScaleM()), Layers);
		TestTrue(*FString::Printf(TEXT("%s renders as one authored mesh"), *Label),
			Layers.Num() == 1 && Layers[0].Mesh == Mesh);
	}
	TestEqual(TEXT("Entire authored catalog"), Authored, 87);
	TestEqual(TEXT("Three rings and six stackable sections"), Procedural, 9);

	Switch->SetWithCurrentPriority(1);
	const UPartDefinition* Leg = CosmPartCatalog::CreatePart(GetTransientPackage(), TEXT("cfp-000048"));
	if (TestNotNull(TEXT("ATL-1 landing leg"), Leg))
	{
		TestTrue(TEXT("ATL-1 is a landing leg with its rated crash tolerance"),
			Leg->bLandingLeg && FMath::IsNearlyEqual(Leg->CrashToleranceMps, 22.0));
		TestTrue(TEXT("ATL-1 mesh sits one leg stroke below the proxy centre"),
			Leg->Visual.PivotOffsetM.Equals(FVector(0.0, 0.0, -0.6), 1.0e-9));
		TestTrue(TEXT("ATL-1 keeps the authored deployed envelope"),
			Leg->Physics.SizeM.Equals(FVector(1.5982, 0.5, 2.8656), 1.0e-6));
	}
	const UPartDefinition* Block = CosmPartCatalog::CreatePart(GetTransientPackage(), TEXT("cfp-000049"));
	if (TestNotNull(TEXT("Quad RCS block"), Block))
	{
		TestTrue(TEXT("Quad RCS block rates 3000 N per nozzle and 12000 N total"),
			FMath::IsNearlyEqual(Block->RcsThrustN, 3000.0)
			&& FMath::IsNearlyEqual(Block->RcsThrustN * Block->RcsJetDirections.Num(), 12000.0));
		TestEqual(TEXT("Quad RCS block has four nozzles"), Block->RcsJetDirections.Num(), 4);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmCF25RQuadRcsTest, "CosmFoundry.Vessel.CF25RQuadRcs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmCF25RQuadRcsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UPartDefinition* Block = CosmPartCatalog::CreatePart(GetTransientPackage(), TEXT("cfp-000049"));
	if (!TestNotNull(TEXT("Quad RCS catalog part"), Block)) { return false; }
	const double Sin35 = FMath::Sin(FMath::DegreesToRadians(35.0));
	const double Cos35 = FMath::Cos(FMath::DegreesToRadians(35.0));
	bool bPosZ = false, bNegZ = false, bPosY = false, bNegY = false;
	for (const FVector& Dir : Block->RcsJetDirections)
	{
		TestTrue(TEXT("Nozzle direction is unit length and canted 35 degrees outboard (+X)"),
			FMath::IsNearlyEqual(Dir.Size(), 1.0, 1.0e-6)
			&& FMath::IsNearlyEqual(Dir.X, Sin35, 1.0e-5));
		if (FMath::IsNearlyEqual(Dir.Z, Cos35, 1.0e-5)) { bPosZ = true; }
		if (FMath::IsNearlyEqual(Dir.Z, -Cos35, 1.0e-5)) { bNegZ = true; }
		if (FMath::IsNearlyEqual(Dir.Y, Cos35, 1.0e-5)) { bPosY = true; }
		if (FMath::IsNearlyEqual(Dir.Y, -Cos35, 1.0e-5)) { bNegY = true; }
	}
	TestTrue(TEXT("Four nozzles cover +Z, -Z, +Y and -Y"), bPosZ && bNegZ && bPosY && bNegY);

	UVesselDefinition* Design = NewObject<UVesselDefinition>();
	const FVector Offsets[4] = {
		FVector(1.386, 0.0, 2.0), FVector(0.0, 1.386, 2.0),
		FVector(-1.386, 0.0, 2.0), FVector(0.0, -1.386, 2.0)
	};
	const double Yaws[4] = {0.0, 90.0, 180.0, -90.0};
	for (int32 I = 0; I < 4; ++I)
	{
		FCosmVesselPartInstance& Mount = Design->Parts.AddDefaulted_GetRef();
		Mount.Part = Block;
		Mount.Stage = 0;
		Mount.RelTransform = FTransform(FRotator(0.0, Yaws[I], 0.0), Offsets[I] * 100.0,
			Block->GetVisualScaleM());
	}
	TArray<FCosmRcsJet> Jets;
	CosmRcs::BuildJets(*Design, 0, Jets);
	if (!TestEqual(TEXT("Four quad blocks expose sixteen physical jets"), Jets.Num(), 16))
	{
		return false;
	}
	for (const FCosmRcsJet& Jet : Jets)
	{
		TestTrue(TEXT("Each jet carries the tuned 3000 N nozzle rating"),
			FMath::IsNearlyEqual(Jet.ForceN.Size(), 3000.0, 1.0e-6));
	}
	const TArray<double> Fuel{1000.0};
	const FVector Commands[] = {
		FVector::ForwardVector, -FVector::ForwardVector,
		FVector::RightVector, -FVector::RightVector,
		FVector::UpVector, -FVector::UpVector
	};
	const TCHAR* Labels[] = {TEXT("+X"), TEXT("-X"), TEXT("+Y"), TEXT("-Y"), TEXT("+Z"), TEXT("-Z")};
	for (int32 I = 0; I < UE_ARRAY_COUNT(Commands); ++I)
	{
		const FCosmRcsSolution Solution = CosmRcs::Allocate(Jets, FVector::ZeroVector, Commands[I], Fuel, true);
		const double Along = FVector::DotProduct(Solution.ForceLocalN, Commands[I]);
		TestTrue(*FString::Printf(TEXT("Quad blocks translate toward %s with balanced torque"), Labels[I]),
			Along > 200.0 && Solution.TorqueLocalNm.Size() < 0.05 * Along * 2.0);
	}

	// Torque controllability about all three axes from the same sixteen jets.
	FVector C0 = FVector::ZeroVector, C1 = FVector::ZeroVector, C2 = FVector::ZeroVector;
	for (const FCosmRcsJet& Jet : Jets)
	{
		const FVector Torque = FVector::CrossProduct(Jet.PositionM, Jet.ForceN);
		C0 += FVector(Torque.X * Torque.X, Torque.X * Torque.Y, Torque.X * Torque.Z);
		C1 += FVector(Torque.Y * Torque.X, Torque.Y * Torque.Y, Torque.Y * Torque.Z);
		C2 += FVector(Torque.Z * Torque.X, Torque.Z * Torque.Y, Torque.Z * Torque.Z);
	}
	TestTrue(TEXT("Quad blocks produce three-axis torque authority"),
		C0.X > 1.0e3 && C1.Y > 1.0e3 && C2.Z > 1.0e3 && Determinant3(C0, C1, C2) > 1.0e6);
	return true;
}

#endif
