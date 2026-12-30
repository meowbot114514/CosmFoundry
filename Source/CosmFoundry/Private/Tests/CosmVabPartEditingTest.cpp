// VAB in-game part editing: editable landing-leg deploy angle, engine closure
// shroud, and the custom vertical fairing profile (ring list + closure).

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmFairing.h"
#include "CosmRecovery.h"
#include "CosmVabSubsystem.h"
#include "CosmVabTypes.h"
#include "CosmVesselPartCatalog.h"
#include "CosmVesselTypes.h"
#include "CosmVesselVisuals.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

namespace
{
	constexpr EAutomationTestFlags VabPartEditingFlags =
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmVabPartEditingTest,
	"CosmFoundry.Vab.PartEditing",
	VabPartEditingFlags)

bool FCosmVabPartEditingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	// ---- Pure vertical-profile rules -------------------------------------
	{
		FCosmFairingConfig Config;
		Config.Version = 1;
		CosmFairing::StartProfile(Config, 0.20, 1.25);
		TestEqual(TEXT("StartProfile seeds one base ring"), Config.Profile.Num(), 1);
		TestFalse(TEXT("One ring is not yet a loftable profile"), CosmFairing::HasCustomProfile(Config));
		FCosmFairingProfileRing Mid;
		Mid.HeightM = 1.60;
		Mid.RadiusM = 1.30;
		FCosmFairingProfileRing Leaf;
		Leaf.HeightM = 0.80;
		Leaf.RadiusM = 1.10;
		Config.Profile.Add(Mid);
		Config.Profile.Add(Leaf);
		CosmFairing::NormalizeProfile(Config, 0.20, 1.25);
		TestTrue(TEXT("Two or more rings form a custom profile"), CosmFairing::HasCustomProfile(Config));
		TestEqual(TEXT("Normalize keeps all three rings"), Config.Profile.Num(), 3);
		TestTrue(TEXT("Normalize sorts rings by height"),
			Config.Profile[0].HeightM < Config.Profile[1].HeightM
				&& Config.Profile[1].HeightM < Config.Profile[2].HeightM);
		TestTrue(TEXT("First ring sits above the ring bottom"),
			Config.Profile[0].HeightM >= 0.20 + 0.02 - 1.0e-6);
		TestTrue(TEXT("Top height follows the highest ring"),
			FMath::IsNearlyEqual(CosmFairing::ProfileTopHeightM(Config), 1.60, 1.0e-4));
		TestTrue(TEXT("Profile encloses a positive volume"), CosmFairing::ProfileVolumeM3(Config) > 0.5);

		Config.bProfileClosed = true;
		Config.Profile.Last().RadiusM = 0.8;
		CosmFairing::NormalizeProfile(Config, 0.20, 1.25);
		TestTrue(TEXT("Closed profile ends on the vertical axis"), Config.Profile.Last().RadiusM == 0.0);

		// Clamping of out-of-range edits.
		Config.Profile[1].RadiusM = 99.0;
		Config.Profile[1].HeightM = 0.0;
		CosmFairing::NormalizeProfile(Config, 0.20, 1.25);
		TestTrue(TEXT("Radius clamps to four base radii"), Config.Profile[1].RadiusM <= 5.0 + 1.0e-6);
		TestTrue(TEXT("Heights stay ordered near the base"),
			Config.Profile[1].HeightM >= Config.Profile[0].HeightM + 0.02 - 1.0e-6);
	}

	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("VAB part editing test world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UCosmVabSubsystem* Vab = World->GetSubsystem<UCosmVabSubsystem>();
	if (!TestNotNull(TEXT("VAB subsystem"), Vab))
	{
		return false;
	}
	Vab->NewEmptyCraft();
	Vab->SetCraftName(TEXT("PartEditingTest"));

	// The test class is a friend of the subsystem; this lambda lives in RunTest
	// so it can seed VAB parts directly with well-formed links.
	auto AddRootPart = [Vab](UPartDefinition* Part, const FVector& LocationCm) -> FCosmVabPart&
	{
		FCosmVabPart& P = Vab->Parts.AddDefaulted_GetRef();
		P.Links.InstanceId = FGuid::NewGuid();
		P.PartId = Part->PartId;
		P.Part = Part;
		P.Transform = FTransform(FRotator::ZeroRotator, LocationCm, Part->GetVisualScaleM());
		P.Stage = 0;
		P.Parent = INDEX_NONE;
		P.ParentAttach = ECosmVabAttach::Root;
		P.Fairing = CosmFairing::DefaultConfigForPart(*Part, nullptr);
		return P;
	};

	// ---- Fairing: custom vertical profile through the VAB API -------------
	UPartDefinition* RingPart = CosmPartCatalog::CreatePart(Vab, TEXT("fairing_m"));
	if (!TestNotNull(TEXT("fairing_m part"), RingPart))
	{
		return false;
	}
	AddRootPart(RingPart, FVector(0.0, 0.0, 0.0));
	Vab->SelectedIndex = 0;
	Vab->RefreshCraft();
	TestTrue(TEXT("Selected fairing exposes part options"), Vab->SelectedHasPartOptions());
	TestTrue(TEXT("Selected fairing is a fairing part"), Vab->IsSelectedFairing());
	TestFalse(TEXT("Fairing is not a landing leg"), Vab->SelectedIsLandingLeg());
	TestFalse(TEXT("Fairing is not an engine"), Vab->SelectedIsEngine());
	TestTrue(TEXT("Empty profile explains how to start"),
		Vab->GetFairingProfileSummary().Contains(TEXT("not started")));
	TestEqual(TEXT("Profile starts empty"), Vab->GetFairingProfileCount(), 0);

	Vab->OpenFairingDesignerForSelected();
	const int32 FirstLeaf = Vab->AddFairingProfileNode(1.60, 1.10);
	TestEqual(TEXT("Add node creates base ring + dragged ring"), Vab->GetFairingProfileCount(), 2);
	TestEqual(TEXT("Added node becomes the second ring"), FirstLeaf, 1);
	TestTrue(TEXT("Two rings activate the lofts"),
		CosmFairing::HasCustomProfile(Vab->Parts[0].Fairing));
	TestTrue(TEXT("Setting profile node succeeds"), Vab->SetFairingProfileNode(FirstLeaf, 1.80, 1.40));
	TestTrue(TEXT("Edited height sticks"),
		FMath::IsNearlyEqual(Vab->GetFairingProfileRings()[FirstLeaf].HeightM, 1.80, 1.0e-3));
	TestTrue(TEXT("Edited radius sticks"),
		FMath::IsNearlyEqual(Vab->GetFairingProfileRings()[FirstLeaf].RadiusM, 1.40, 1.0e-3));
	TestTrue(TEXT("Designer summary describes the custom profile"),
		Vab->GetFairingDesignerSummary().Contains(TEXT("CUSTOM VERTICAL PROFILE")));

	const int32 TopNode = Vab->AddFairingProfileNode(2.60, 0.70);
	TestEqual(TEXT("Third ring added"), TopNode, 2);
	TestTrue(TEXT("Close profile succeeds"), Vab->CloseFairingProfile());
	TestTrue(TEXT("Profile is marked closed"), Vab->IsFairingProfileClosed());
	TestTrue(TEXT("Closed profile ends at zero radius"),
		Vab->GetFairingProfileRings().Last().RadiusM == 0.0);
	TestTrue(TEXT("Closed summary reports the closure"),
		Vab->GetFairingProfileSummary().Contains(TEXT("closed on the axis")));
	TestTrue(TEXT("Profile summary reports three rings"),
		Vab->GetFairingProfileSummary().Contains(TEXT("3 rings")));
	// Slider helpers: ring cursor stepping and selected-ring readback.
	Vab->SelectFairingProfileNode(1);
	TestEqual(TEXT("Selecting profile node 1 sets the cursor"), Vab->GetFairingProfileCursor(), 1);
	Vab->StepFairingProfileSelection(1);
	TestEqual(TEXT("Stepping forward selects the closing top ring"), Vab->GetFairingProfileCursor(), 2);
	TestTrue(TEXT("Selected top ring height reads back"),
		FMath::IsNearlyEqual(Vab->GetFairingProfileCursorHeightM(), 2.60, 0.02));
	TestTrue(TEXT("Selected closed top ring radius is zero"), Vab->GetFairingProfileCursorRadiusM() == 0.0);
	Vab->StepFairingProfileSelection(-1);
	TestEqual(TEXT("Stepping backward returns to the middle ring"), Vab->GetFairingProfileCursor(), 1);
	TestTrue(TEXT("Selected middle ring radius reads back"), Vab->GetFairingProfileCursorRadiusM() > 0.5);
	Vab->StepFairingProfileSelection(1);
	TestEqual(TEXT("Cursor ends on the top ring for the round trip"), Vab->GetFairingProfileCursor(), 2);

	// Loft mesh + composed visual layers use the custom profile shell.
	const TArray<FCosmFairingProfileRing>& Rings = Vab->GetFairingProfileRings();
	UStaticMesh* ProfileMesh = CosmVesselVisuals::GetFairingProfileMesh(
		Rings, Vab->Parts[0].Fairing.Petals);
	TestNotNull(TEXT("Custom profile builds a loft mesh"), ProfileMesh);
	{
		TArray<CosmVesselVisuals::FLayer> Layers;
		CosmVesselVisuals::ComposePartLayers(*RingPart, Vab->Parts[0].Transform, Layers,
			&Vab->Parts[0].Fairing, &Vab->Parts[0].Customization);
		bool bFoundShell = false;
		for (const CosmVesselVisuals::FLayer& Layer : Layers)
		{
			bFoundShell |= Layer.Mesh == ProfileMesh;
		}
		TestTrue(TEXT("Composed ring layers include the lofted profile shell"), bFoundShell);
	}

	// Jettison splits the custom profile into one petal per configured petal.
	{
		FCosmVesselPartInstance Instance;
		Instance.Part = RingPart;
		Instance.RelTransform = Vab->Parts[0].Transform;
		Instance.Fairing = Vab->Parts[0].Fairing;
		TArray<CosmFairing::FPetalPlacement> Placements;
		CosmFairing::AppendJettisonPetals(Instance, Placements);
		const int32 Petals = CosmFairing::NormalizePetals(Instance.Fairing.Petals);
		TestEqual(TEXT("Custom profile releases one debris piece per petal"), Placements.Num(), Petals);
		for (int32 K = 0; K < Placements.Num(); ++K)
		{
			TestEqual(TEXT("Profile petal carries the profile rings"), Placements[K].Profile.Num(), 3);
			TestNotNull(TEXT("Profile petal has a single-petal loft mesh"),
				CosmVesselVisuals::GetFairingProfileMesh(
					Placements[K].Profile, Placements[K].Petals, Placements[K].PetalIndex));
			TestTrue(TEXT("Profile petal has a positive mass"), Placements[K].MassKg > 0.0);
		}
	}

	// Craft-file round trip preserves the profile.
	{
		const FString CraftPath = Vab->CraftFilePath();
		ON_SCOPE_EXIT { IFileManager::Get().Delete(*CraftPath, false, true, true); };
		Vab->SaveCraft();
		Vab->NewEmptyCraft();
		Vab->SetCraftName(TEXT("PartEditingTest"));
		Vab->LoadCraft();
		if (!TestEqual(TEXT("Round trip reloads the ring"), Vab->Parts.Num(), 1))
		{
			return false;
		}
		const FCosmFairingConfig& Loaded = Vab->Parts[0].Fairing;
		TestEqual(TEXT("Round trip keeps three profile rings"), Loaded.Profile.Num(), 3);
		TestTrue(TEXT("Round trip keeps the closed flag"), Loaded.bProfileClosed);
		TestTrue(TEXT("Round trip keeps the top height"),
			FMath::IsNearlyEqual(CosmFairing::ProfileTopHeightM(Loaded), 2.60, 0.02));
		TestTrue(TEXT("Round trip keeps the selected cursor"), Loaded.ProfileCursor == 2);
		Vab->SelectedIndex = 0;
	}

	TestTrue(TEXT("Clearing the profile succeeds"), Vab->ClearFairingProfile());
	TestEqual(TEXT("Cleared profile has no rings"), Vab->GetFairingProfileCount(), 0);
	TestFalse(TEXT("Cleared profile is open"), Vab->IsFairingProfileClosed());

	// 3D fairing drawing API (floating window START DRAWING -> viewport follows mouse).
	Vab->SelectedIndex = 0;
	Vab->OpenFairingDesignerForSelected();
	TestTrue(TEXT("BeginFairingDrawing starts 3D drawing"), Vab->BeginFairingDrawing());
	TestTrue(TEXT("Drawing mode reports active"), Vab->IsFairingDrawing());
	TestTrue(TEXT("Drawing hint explains the 3D gestures"),
		Vab->GetFairingDrawingHint().Contains(TEXT("DRAWING")));
	TestEqual(TEXT("Drawing starts with base + working ring"), Vab->GetFairingProfileCount(), 2);
	TestTrue(TEXT("Confirm adds the next working ring"), Vab->ConfirmFairingDrawingRing());
	TestEqual(TEXT("Three rings after one confirm"), Vab->GetFairingProfileCount(), 3);
	TestTrue(TEXT("RemoveLast removes the working ring"), Vab->RemoveLastFairingProfileRing());
	TestEqual(TEXT("Two rings after removal"), Vab->GetFairingProfileCount(), 2);
	TestTrue(TEXT("Close top closes the profile"), Vab->CloseFairingProfile());
	TestTrue(TEXT("Confirm on a closed profile finishes drawing"), Vab->ConfirmFairingDrawingRing());
	TestFalse(TEXT("Drawing stops after confirming closed shell"), Vab->IsFairingDrawing());
	TestFalse(TEXT("Idle hint explains how to start drawing"),
		Vab->GetFairingDrawingHint().Contains(TEXT("DRAWING:")));
	Vab->ClearFairingProfile();
	Vab->CloseFairingDesigner();

	// ---- Landing leg: editable deploy angle ------------------------------
	{
		Vab->NewEmptyCraft();
		Vab->SetCraftName(TEXT("PartEditingTest"));
		UPartDefinition* LegPart = CosmPartCatalog::CreatePart(Vab, TEXT("landing_leg_m"));
		if (!TestNotNull(TEXT("landing_leg_m part"), LegPart))
		{
			return false;
		}
		FCosmVabPart& LegSlot = AddRootPart(LegPart, FVector(0.0, 0.0, 0.0));
		Vab->SelectedIndex = 0;
		Vab->RefreshCraft();
		TestTrue(TEXT("Selected leg exposes part options"), Vab->SelectedHasPartOptions());
		TestTrue(TEXT("Selected part is a landing leg"), Vab->SelectedIsLandingLeg());
		TestEqual(TEXT("Leg starts straight (0 deg)"), Vab->GetSelectedLegAngleDeg(), 0.0);
		TestTrue(TEXT("Leg summary mentions the deploy angle"),
			Vab->GetPartOptionsSummary().Contains(TEXT("Landing leg deploy angle")));

		TestTrue(TEXT("Set leg angle 35 deg"), Vab->SetSelectedLegAngleDeg(35.0));
		TestTrue(TEXT("Leg angle reads back 35 deg"),
			FMath::IsNearlyEqual(Vab->GetSelectedLegAngleDeg(), 35.0, 1.0e-4));
		TestTrue(TEXT("Leg angle clamps to 75 deg"), Vab->SetSelectedLegAngleDeg(120.0));
		TestTrue(TEXT("Leg angle maximum is 75 deg"),
			FMath::IsNearlyEqual(Vab->GetSelectedLegAngleDeg(), 75.0, 1.0e-4));

		const double HalfZM = LegPart->Physics.GetProxyExtentM().Z;
		const FVector FootStraight = CosmDeployedLegFootLocalM(
			FCosmPartCustomization(), HalfZM, CosmRecovery::LegStrokeM);
		const FVector FootDeployed = CosmDeployedLegFootLocalM(
			LegSlot.Customization, HalfZM, CosmRecovery::LegStrokeM);
		TestTrue(TEXT("Deployed foot swings sideways"), FMath::Abs(FootDeployed.X) > 0.1);
		TestTrue(TEXT("Deployed foot rises toward the pivot"), FootDeployed.Z > FootStraight.Z);
		TestTrue(TEXT("Straight foot stays on -Z"), FMath::IsNearlyEqual(FootStraight.X, 0.0, 1.0e-6));

		const FTransform BaseT = CosmVesselVisuals::GetBaseTransform(*LegPart, LegSlot.Transform);
		const FTransform SwingT = CosmVesselVisuals::GetCustomizedBaseTransform(
			*LegPart, LegSlot.Transform, &LegSlot.Customization);
		TestTrue(TEXT("Visual leg swing rotates around the top pivot"),
			BaseT.GetRotation().AngularDistance(SwingT.GetRotation()) > 0.3);
		{
			TArray<CosmVesselVisuals::FLayer> Layers;
			CosmVesselVisuals::ComposePartLayers(*LegPart, LegSlot.Transform, Layers,
				&LegSlot.Fairing, &LegSlot.Customization);
			if (!Layers.IsEmpty())
			{
				TestTrue(TEXT("Leg base layer uses the customized transform"),
					Layers[0].Transform.GetRotation().Equals(SwingT.GetRotation(), 1.0e-4));
			}
		}
		TestTrue(TEXT("Reset leg angle to 40 deg"), Vab->SetSelectedLegAngleDeg(40.0));

		// Continuous slider session pushes one undo entry for the whole drag.
		Vab->BeginFineEdit();
		Vab->SetSelectedLegAngleDeg(45.0);
		Vab->SetSelectedLegAngleDeg(50.0);
		Vab->SetSelectedTransformField(ECosmVabTransformField::LocationZ, 100.0);
		Vab->SetSelectedTransformField(ECosmVabTransformField::LocationZ, 200.0);
		Vab->EndFineEdit();
		TestTrue(TEXT("Slider edits stay live at 50 deg and Z=200"), 
			FMath::IsNearlyEqual(LegSlot.Customization.LegDeployAngleDeg, 50.0, 1.0e-4)
			&& FMath::IsNearlyEqual(LegSlot.Transform.GetLocation().Z, 200.0, 1.0e-3)
			&& !Vab->IsFineEditActive());
		Vab->Undo();
		TestTrue(TEXT("One undo restores the pre-drag leg angle and position"),
			Vab->Parts.IsValidIndex(0)
			&& FMath::IsNearlyEqual(Vab->Parts[0].Customization.LegDeployAngleDeg, 40.0, 1.0e-4)
			&& FMath::IsNearlyEqual(Vab->Parts[0].Transform.GetLocation().Z, 0.0, 1.0e-3));
		Vab->SelectedIndex = 0;
	}

	// ---- Engine: closure shroud toggle, length and visual layer ----------
	{
		UPartDefinition* EnginePart = CosmPartCatalog::CreatePart(Vab, TEXT("engine_terrier"));
		if (!TestNotNull(TEXT("engine_terrier part"), EnginePart))
		{
			return false;
		}
		FCosmVabPart& EngineSlot = AddRootPart(EnginePart, FVector(0.0, 0.0, 200.0));
		const int32 EngineIndex = Vab->Parts.Num() - 1;
		Vab->SelectedIndex = EngineIndex;
		Vab->RefreshCraft();
		TestTrue(TEXT("Selected engine exposes part options"), Vab->SelectedHasPartOptions());
		TestTrue(TEXT("Selected part is an engine"), Vab->SelectedIsEngine());
		TestFalse(TEXT("Closure shroud starts off"), Vab->GetSelectedClosureShroud());
		TestEqual(TEXT("Closure shroud length starts at auto (0)"), Vab->GetSelectedClosureShroudLengthM(), 0.0);
		TestTrue(TEXT("Closure shroud slider upper bound is the engine height"),
			FMath::IsNearlyEqual(Vab->GetSelectedClosureShroudMaxLengthM(), EnginePart->Physics.SizeM.Z, 1.0e-4));

		TArray<CosmVesselVisuals::FLayer> BaseLayers;
		CosmVesselVisuals::ComposePartLayers(*EnginePart, EngineSlot.Transform, BaseLayers,
			&EngineSlot.Fairing, &EngineSlot.Customization);
		TestTrue(TEXT("Closure shroud toggle succeeds"), Vab->SetSelectedClosureShroud(true));
		TestTrue(TEXT("Closure shroud reads ON"), Vab->GetSelectedClosureShroud());
		TestTrue(TEXT("Engine summary reports closure shroud ON"),
			Vab->GetPartOptionsSummary().Contains(TEXT("ON")));
		TestTrue(TEXT("Set closure shroud length 0.4 m"), Vab->SetSelectedClosureShroudLengthM(0.4));
		TestTrue(TEXT("Closure shroud length clamps to engine height"),
			Vab->SetSelectedClosureShroudLengthM(99.0));
		TestTrue(TEXT("Clamped length equals engine height"),
			FMath::IsNearlyEqual(Vab->GetSelectedClosureShroudLengthM(), EnginePart->Physics.SizeM.Z, 1.0e-4));
		Vab->SetSelectedClosureShroudLengthM(0.4);

		TArray<CosmVesselVisuals::FLayer> ShroudLayers;
		CosmVesselVisuals::ComposePartLayers(*EnginePart, EngineSlot.Transform, ShroudLayers,
			&EngineSlot.Fairing, &EngineSlot.Customization);
		TestTrue(TEXT("Closure shroud adds a visual layer"), ShroudLayers.Num() > BaseLayers.Num());
		const double RadiusM = EnginePart->Physics.SizeM.X * 0.5;
		TArray<FCosmFairingProfileRing> ExpectedRings;
		FCosmFairingProfileRing Low; Low.HeightM = 0.0; Low.RadiusM = RadiusM * 0.74;
		FCosmFairingProfileRing Mid; Mid.HeightM = 0.4 * 0.55; Mid.RadiusM = RadiusM * 0.93;
		FCosmFairingProfileRing Top; Top.HeightM = 0.4; Top.RadiusM = RadiusM * 1.07;
		ExpectedRings.Add(Low); ExpectedRings.Add(Mid); ExpectedRings.Add(Top);
		UStaticMesh* ExpectedMesh = CosmVesselVisuals::GetFairingProfileMesh(ExpectedRings, 4);
		bool bFoundShroud = false;
		for (const CosmVesselVisuals::FLayer& Layer : ShroudLayers)
		{
			bFoundShroud |= Layer.Mesh == ExpectedMesh && ExpectedMesh != nullptr;
		}
		TestTrue(TEXT("Engine layers include the closure shroud collar mesh"), bFoundShroud);
	}

	// Craft-file round trip preserves customization on both parts.
	{
		const FString CraftPath = Vab->CraftFilePath();
		ON_SCOPE_EXIT { IFileManager::Get().Delete(*CraftPath, false, true, true); };
		Vab->SaveCraft();
		Vab->NewEmptyCraft();
		Vab->SetCraftName(TEXT("PartEditingTest"));
		Vab->LoadCraft();
		if (!TestEqual(TEXT("Round trip reloads leg + engine"), Vab->Parts.Num(), 2))
		{
			return false;
		}
		for (const FCosmVabPart& P : Vab->Parts)
		{
			if (P.Part && P.Part->bLandingLeg)
			{
				TestTrue(TEXT("Round trip keeps the leg deploy angle"),
					FMath::IsNearlyEqual(P.Customization.LegDeployAngleDeg, 40.0, 1.0e-3));
			}
			if (P.Part && P.Part->HasEngine())
			{
				TestTrue(TEXT("Round trip keeps closure shroud ON"), P.Customization.bClosureShroud);
				TestTrue(TEXT("Round trip keeps closure shroud length"),
					FMath::IsNearlyEqual(P.Customization.ClosureShroudLengthM, 0.4, 1.0e-3));
			}
		}
	}

	// BuildDefinition carries customization into the runtime vessel definition.
	{
		Vab->RefreshCraft();
		const UVesselDefinition* Definition = Vab->PreviewDefinition;
		if (TestNotNull(TEXT("Craft preview definition exists"), Definition))
		{
			bool bFoundLegAngle = false;
			bool bFoundShroud = false;
			for (const FCosmVesselPartInstance& Instance : Definition->Parts)
			{
				if (!Instance.Part) { continue; }
				if (Instance.Part->bLandingLeg)
				{
					bFoundLegAngle = FMath::IsNearlyEqual(Instance.Customization.LegDeployAngleDeg, 40.0, 1.0e-3);
				}
				if (Instance.Part->HasEngine())
				{
					bFoundShroud = Instance.Customization.bClosureShroud
						&& FMath::IsNearlyEqual(Instance.Customization.ClosureShroudLengthM, 0.4, 1.0e-3);
				}
			}
			TestTrue(TEXT("Preview definition carries the leg angle"), bFoundLegAngle);
			TestTrue(TEXT("Preview definition carries the closure shroud"), bFoundShroud);
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
