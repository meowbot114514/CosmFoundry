// In-game fairing designer: interface ring + stacked Barrel/Nose sections,
// click-to-open petal designer, assembly-wide petal sync, legacy craft
// migration and craft-file round trip.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmFairing.h"
#include "CosmVabSubsystem.h"
#include "CosmVabTypes.h"
#include "CosmVesselPartCatalog.h"
#include "CosmVesselTypes.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

namespace
{
	constexpr EAutomationTestFlags VabFairingFlags =
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	const UPartDefinition* FindDefinition(UObject* Outer, const TCHAR* Id)
	{
		return CosmPartCatalog::CreatePart(Outer, FName(Id));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmVabFairingDesignerTest,
	"CosmFoundry.Vab.FairingDesigner",
	VabFairingFlags)

bool FCosmVabFairingDesignerTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("VAB fairing test world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UCosmVabSubsystem* Vab = World->GetSubsystem<UCosmVabSubsystem>();
	if (!TestNotNull(TEXT("VAB subsystem"), Vab))
	{
		return false;
	}

	// ---- Pure rules -------------------------------------------------------
	TestEqual(TEXT("2 petals stay 2"), CosmFairing::NormalizePetals(2), 2);
	TestEqual(TEXT("1 petal clamps up to 2"), CosmFairing::NormalizePetals(1), 2);
	TestEqual(TEXT("3 petals stay 3"), CosmFairing::NormalizePetals(3), 3);
	TestEqual(TEXT("5 petals clamp to 4"), CosmFairing::NormalizePetals(5), 4);
	TestEqual(TEXT("9 petals clamp to 6"), CosmFairing::NormalizePetals(9), 6);

	// Legacy catalog IDs are the interface rings; six opaque IDs are sections.
	const UPartDefinition* RingM = FindDefinition(Vab, TEXT("fairing_m"));
	const UPartDefinition* BarrelM = FindDefinition(Vab, TEXT("cfp-000043"));
	const UPartDefinition* NoseM = FindDefinition(Vab, TEXT("cfp-000046"));
	if (!TestNotNull(TEXT("2.5 m interface ring exists"), RingM)
		|| !TestNotNull(TEXT("2.5 m barrel section exists"), BarrelM)
		|| !TestNotNull(TEXT("2.5 m nose section exists"), NoseM))
	{
		return false;
	}
	TestTrue(TEXT("fairing_m is an interface ring release trigger"),
		RingM->bFairing && RingM->FairingRole == ECosmFairingPartRole::InterfaceRing);
	TestTrue(TEXT("The barrel is a non-release fairing section"),
		!BarrelM->bFairing && CosmFairing::IsBarrel(BarrelM));
	TestTrue(TEXT("The nose is a non-release fairing section"),
		!NoseM->bFairing && CosmFairing::IsNose(NoseM));
	TestTrue(TEXT("The legacy ring keeps the old 2.5 x 3.4 m envelope as its default shroud"),
		FMath::IsNearlyEqual(CosmFairing::LegacyShroudHeightM(*RingM), 3.4, 0.001));
	float DefaultBarrelM = 0.0f;
	float DefaultNoseM = 0.0f;
	CosmFairing::GetLegacyShroudSectionHeightsM(*RingM, DefaultBarrelM, DefaultNoseM);
	TestTrue(TEXT("Default barrel + ring + nose reproduce 3.4 m"),
		FMath::IsNearlyEqual(DefaultBarrelM + DefaultNoseM + RingM->Physics.SizeM.Z, 3.4, 0.001));
	TestTrue(TEXT("Default section masses add up to the old 320 kg fairing"),
		FMath::IsNearlyEqual(
			RingM->Physics.DryMassKg + BarrelM->Physics.DryMassKg + NoseM->Physics.DryMassKg,
			CosmFairing::LegacyShroudMassKg(*RingM), 0.001));

	// ---- Manual stack: ring + barrel + nose under a pod -------------------
	auto AddPart = [Vab](const TCHAR* Id, int32 Parent, ECosmVabAttach Attach,
		const FVector& LocationCm) -> int32
	{
		UPartDefinition* Part = CosmPartCatalog::CreatePart(Vab, FName(Id));
		if (!Part)
		{
			return INDEX_NONE;
		}
		FCosmFairingConfig ParentConfig;
		bool bHasParentConfig = false;
		for (int32 Ancestor = Parent; Vab->Parts.IsValidIndex(Ancestor); Ancestor = Vab->Parts[Ancestor].Parent)
		{
			if (CosmFairing::IsFairingPart(Vab->Parts[Ancestor].Part))
			{
				ParentConfig = Vab->Parts[Ancestor].Fairing;
				bHasParentConfig = true;
				break;
			}
		}
		FCosmVabPart& P = Vab->Parts.AddDefaulted_GetRef();
		P.Links.InstanceId = FGuid::NewGuid();
		P.PartId = Part->PartId;
		P.Part = Part;
		P.Transform = FTransform(FRotator::ZeroRotator, LocationCm, Part->GetVisualScaleM());
		P.Stage = 0;
		P.Parent = Parent;
		P.ParentAttach = Attach;
		P.Fairing = CosmFairing::DefaultConfigForPart(*Part, bHasParentConfig ? &ParentConfig : nullptr);
		return Vab->Parts.Num() - 1;
	};

	const int32 PodIndex = AddPart(TEXT("pod_mk2"), INDEX_NONE, ECosmVabAttach::Root, FVector(0.0, 0.0, 0.0));
	const double PodTopM = 1.30;
	const int32 RingIndex = AddPart(TEXT("fairing_m"), PodIndex, ECosmVabAttach::Top,
		FVector(0.0, 0.0, (PodTopM + 0.20 * 0.5) * 100.0));
	const double RingTopM = PodTopM + 0.20;
	const int32 BarrelIndex = AddPart(TEXT("cfp-000043"), RingIndex, ECosmVabAttach::Top,
		FVector(0.0, 0.0, (RingTopM + 1.15 * 0.5) * 100.0));
	const int32 NoseIndex = AddPart(TEXT("cfp-000046"), BarrelIndex, ECosmVabAttach::Top,
		FVector(0.0, 0.0, (RingTopM + 1.15 + 2.05 * 0.5) * 100.0));
	if (!TestEqual(TEXT("Pod + ring + barrel + nose"), Vab->Parts.Num(), 4))
	{
		return false;
	}
	Vab->SelectedIndex = NoseIndex;
	Vab->RefreshCraft();
	for (const int32 Index : { RingIndex, BarrelIndex, NoseIndex })
	{
		TestTrue(TEXT("New fairing parts start at version 1 with 2 petals"),
			Vab->Parts[Index].Fairing.Version == 1 && Vab->Parts[Index].Fairing.Petals == 2);
		TestFalse(TEXT("New sections do not claim a legacy shroud"),
			Vab->Parts[Index].Fairing.bLegacyShroud);
	}
	TestTrue(TEXT("The stack totals 3.4 m above the pod"),
		FMath::IsNearlyEqual(
			Vab->Parts[RingIndex].Part->Physics.SizeM.Z
				+ Vab->Parts[BarrelIndex].Part->Physics.SizeM.Z
				+ Vab->Parts[NoseIndex].Part->Physics.SizeM.Z,
			3.4, 1.0e-4));

	// Clicking any fairing part opens the designer on its assembly.
	TestTrue(TEXT("The nose section is recognised as a fairing part"), Vab->IsSelectedFairing());
	Vab->OpenFairingDesignerForSelected();
	TestTrue(TEXT("Clicking the part opens the designer"), Vab->IsFairingDesignerOpen());
	TestEqual(TEXT("Designer starts at 2 petals"), Vab->GetFairingDesignerPetals(), 2);
	TestTrue(TEXT("Title names the interface ring"),
		Vab->GetFairingDesignerTitle().Contains(TEXT("Interface Ring")));
	TestTrue(TEXT("Summary reports the stacked sections"),
		Vab->GetFairingDesignerSummary().Contains(TEXT("1 barrel, 1 nose cone")));

	TestTrue(TEXT("Set the stack to 4 petals"), Vab->SetFairingDesignerPetals(4));
	TestTrue(TEXT("Designer remains open after applying petals"), Vab->IsFairingDesignerOpen());
	TestEqual(TEXT("Designer reports 4 petals"), Vab->GetFairingDesignerPetals(), 4);
	for (const int32 Index : { RingIndex, BarrelIndex, NoseIndex })
	{
		TestEqual(TEXT("Every part in the stack follows the petal count"),
			Vab->Parts[Index].Fairing.Petals, 4);
	}
	TestTrue(TEXT("Summary reports 4 petals and 8 debris pieces"),
		Vab->GetFairingDesignerSummary().Contains(TEXT("4 petals"))
			&& Vab->GetFairingDesignerSummary().Contains(TEXT("8 debris pieces")));
	TestTrue(TEXT("The definition snapshot carries the petal count"),
		Vab->PreviewDefinition && Vab->PreviewDefinition->Parts.Num() == 4);
	for (const FCosmVesselPartInstance& Instance : Vab->PreviewDefinition->Parts)
	{
		if (Instance.Part && CosmFairing::IsFairingPart(Instance.Part))
		{
			TestEqual(*FString::Printf(TEXT("%s carries 4 petals into the vessel definition"),
				*Instance.Part->PartId.ToString()), Instance.Fairing.Petals, 4);
		}
	}
	TestTrue(TEXT("Dry mass sums pod + ring + sections"),
		FMath::IsNearlyEqual(Vab->Stats.DryMassKg, 3200.0 + 110.0 + 115.0 + 95.0, 0.01));
	TestTrue(TEXT("An unsupported 5 normalises to 4 without changing the stack"),
		Vab->SetFairingDesignerPetals(5) && Vab->GetFairingDesignerPetals() == 4);
	TestTrue(TEXT("Set 6 petals"), Vab->SetFairingDesignerPetals(6));
	TestTrue(TEXT("Selected inspector text mentions the fairing"),
		Vab->GetSelectedText().Contains(TEXT("6 petals")));
	Vab->CloseFairingDesigner();
	TestFalse(TEXT("Done closes the designer"), Vab->IsFairingDesignerOpen());

	// ---- Attachment flow: sections stack along +Z and inherit petals --------
	// The bare automation world has no content catalog subsystem, so drive the
	// same private placement path used by AttachPending: MakeAttachTransform +
	// AddPart (config inheritance lives in AddPart).
	Vab->NewEmptyCraft();
	Vab->SetSymmetry(1);
	Vab->SetSymmetryMode(ECosmVabSymmetryMode::Radial);
	auto PlaceRoot = [Vab](const TCHAR* Id) -> int32
	{
		UPartDefinition* Part = CosmPartCatalog::CreatePart(Vab, FName(Id));
		if (!Part) { return INDEX_NONE; }
		const FTransform T(FRotator::ZeroRotator,
			FVector(0.0, 0.0, Part->Physics.SizeM.Z * 50.0), Part->GetVisualScaleM());
		Vab->AddPart(Part, T, 0, INDEX_NONE, ECosmVabAttach::Root, INDEX_NONE, 0, 1);
		Vab->SelectedIndex = Vab->Parts.Num() - 1;
		return Vab->SelectedIndex;
	};
	auto PlaceOnTop = [Vab](const TCHAR* Id, int32 ParentIndex) -> int32
	{
		UPartDefinition* Part = CosmPartCatalog::CreatePart(Vab, FName(Id));
		if (!Part || !Vab->Parts.IsValidIndex(ParentIndex)) { return INDEX_NONE; }
		const FTransform T = Vab->MakeAttachTransform(
			ParentIndex, ECosmVabAttach::Top, FVector(1.0, 0.0, 0.0), *Part);
		Vab->AddPart(Part, T, Vab->Parts[ParentIndex].Stage,
			ParentIndex, ECosmVabAttach::Top, INDEX_NONE, 0, 1);
		Vab->SelectedIndex = Vab->Parts.Num() - 1;
		return Vab->SelectedIndex;
	};
	const int32 FlowPod = PlaceRoot(TEXT("pod_mk2"));
	const int32 FlowRing = PlaceOnTop(TEXT("fairing_m"), FlowPod);
	TestEqual(TEXT("Ring placed on the pod top"), Vab->Parts.Num(), 2);
	const double RingZ = Vab->Parts[FlowRing].Transform.GetLocation().Z;
	const int32 FlowBarrel = PlaceOnTop(TEXT("cfp-000043"), FlowRing);
	TestEqual(TEXT("Barrel stacks above the ring"), Vab->Parts.Num(), 3);
	const double BarrelZ = Vab->Parts[FlowBarrel].Transform.GetLocation().Z;
	const int32 FlowNose = PlaceOnTop(TEXT("cfp-000046"), FlowBarrel);
	TestEqual(TEXT("Nose stacks above the barrel"), Vab->Parts.Num(), 4);
	const double NoseZ = Vab->Parts[FlowNose].Transform.GetLocation().Z;
	Vab->RefreshCraft();
	TestTrue(TEXT("Sections stack strictly along +Z with no gaps"),
		FMath::IsNearlyEqual(BarrelZ - RingZ, (0.20 + 1.15) * 50.0, 0.01)
			&& FMath::IsNearlyEqual(NoseZ - BarrelZ, (1.15 + 2.05) * 50.0, 0.01));
	TestTrue(TEXT("Stacked sections carry parent links back to the ring"),
		Vab->Parts[FlowBarrel].Parent == FlowRing && Vab->Parts[FlowNose].Parent == FlowBarrel);
	TestTrue(TEXT("New sections inherit the ring's petal count"),
		Vab->Parts[FlowBarrel].Fairing.Petals == 2 && Vab->Parts[FlowNose].Fairing.Petals == 2
			&& Vab->Parts[FlowBarrel].Fairing.Version == 1);
	bool bHasFairingRelease = false;
	for (const FCosmVabReleaseEvent& Event : Vab->GetReleaseEvents())
	{
		bHasFairingRelease |= Event.Type == ECosmVabReleaseType::Fairing;
	}
	TestTrue(TEXT("The interface ring remains the release-sequence event"), bHasFairingRelease);

	Vab->SelectedIndex = FlowBarrel; // configure from a middle section, not the ring
	Vab->OpenFairingDesignerForSelected();
	TestTrue(TEXT("Configure from a middle section"), Vab->SetFairingDesignerPetals(3));
	for (const int32 Index : { FlowRing, FlowBarrel, FlowNose })
	{
		TestEqual(TEXT("All stack parts follow the ring to 3 petals"),
			Vab->Parts[Index].Fairing.Petals, 3);
	}

	// ---- Craft-file round trip preserves petals and stack config ----------
	Vab->RefreshCraft();
	Vab->SetCraftName(TEXT("FairingDesignerTest"));
	const FString CraftPath = Vab->CraftFilePath();
	ON_SCOPE_EXIT { IFileManager::Get().Delete(*CraftPath, false, true, true); };
	Vab->SaveCraft();
	Vab->NewEmptyCraft();
	Vab->SetCraftName(TEXT("FairingDesignerTest"));
	Vab->LoadCraft();
	TestEqual(TEXT("Round trip keeps all four parts"), Vab->Parts.Num(), 4);
	for (int32 Index = 1; Index <= 3; ++Index)
	{
		TestTrue(TEXT("Round trip keeps version 1, 3 petals and no legacy flag"),
			Vab->Parts[Index].Fairing.Version == 1
				&& Vab->Parts[Index].Fairing.Petals == 3
				&& !Vab->Parts[Index].Fairing.bLegacyShroud);
	}

	// ---- Old craft definition: full-height fairing becomes ring + legacy shroud
	Vab->CloseFairingDesigner();
	UVesselDefinition* Legacy = NewObject<UVesselDefinition>(Vab);
	auto AddLegacy = [Legacy](UPartDefinition* Part, const FVector& OffsetM, const FVector& ScaleM,
		const FCosmFairingConfig& Config, const FGuid& ParentId = FGuid())
	{
		FCosmVesselPartInstance& Instance = Legacy->Parts.AddDefaulted_GetRef();
		Instance.Part = Part;
		Instance.Stage = 0;
		Instance.RelTransform = FTransform(FQuat::Identity, OffsetM * 100.0, ScaleM);
		Instance.Fairing = Config;
		Instance.Links.InstanceId = FGuid::NewGuid();
		Instance.Links.ParentId = ParentId;
		return Instance.Links.InstanceId;
	};
	UPartDefinition* LegacyPod = CosmPartCatalog::CreatePart(Legacy, TEXT("pod_mk2"));
	UPartDefinition* LegacyRing = CosmPartCatalog::CreatePart(Legacy, TEXT("fairing_m"));
	// Links deliberately invalid/absent: InferParentLinks rebuilds them from geometry.
	AddLegacy(LegacyPod, FVector(0.0, 0.0, 0.0), LegacyPod->GetVisualScaleM(), FCosmFairingConfig());
	AddLegacy(LegacyRing, FVector(0.0, 0.0, 3.0), FVector(2.5, 2.5, 3.4), FCosmFairingConfig());
	// Strip links so this definition follows the legacy (transform-only) path.
	for (FCosmVesselPartInstance& Instance : Legacy->Parts) { Instance.Links = FCosmPartLinks(); }
	Vab->RebuildFromDefinition(*Legacy);
	Vab->RefreshCraft();
	TestEqual(TEXT("Legacy craft has pod + ring"), Vab->Parts.Num(), 2);
	const FCosmVabPart& LegacyRingPart = Vab->Parts[1];
	TestTrue(TEXT("Legacy ring is migrated to version 1 with 2 petals and an implicit shroud"),
		LegacyRingPart.Fairing.Version == 1 && LegacyRingPart.Fairing.Petals == 2
			&& LegacyRingPart.Fairing.bLegacyShroud);
	TestTrue(TEXT("Legacy ring transform shrinks to the 0.20 m ring at the old bottom plane"),
		LegacyRingPart.Transform.GetScale3D().Equals(FVector(2.5, 2.5, 0.20), 0.001)
			&& FMath::IsNearlyEqual(LegacyRingPart.Transform.GetLocation().Z, 140.0, 0.01));
	TestTrue(TEXT("Old ring is inferred as attached to the pod top"),
		LegacyRingPart.Parent == 0 && LegacyRingPart.ParentAttach == ECosmVabAttach::Top);
	Vab->SelectedIndex = 1;
	Vab->OpenFairingDesignerForSelected();
	TestTrue(TEXT("Legacy summary explains the default shroud"),
		Vab->GetFairingDesignerSummary().Contains(TEXT("Legacy default shroud")));
	TestTrue(TEXT("Legacy ring accepts a new petal count"), Vab->SetFairingDesignerPetals(3));
	TestTrue(TEXT("3 petals keep the legacy shroud active while no sections exist"),
		Vab->Parts[1].Fairing.bLegacyShroud && Vab->Parts[1].Fairing.Petals == 3);
	TestTrue(TEXT("Legacy summary reports 2 x 3 = 6 debris pieces"),
		Vab->GetFairingDesignerSummary().Contains(TEXT("6 debris pieces")));

	// Stacking an explicit barrel replaces the legacy default shroud.
	UPartDefinition* ExplicitBarrel = CosmPartCatalog::CreatePart(Vab, TEXT("cfp-000043"));
	if (!TestNotNull(TEXT("Explicit 2.5 m barrel for the legacy ring"), ExplicitBarrel))
	{
		return false;
	}
	{
		const FTransform BarrelT = Vab->MakeAttachTransform(
			1, ECosmVabAttach::Top, FVector(1.0, 0.0, 0.0), *ExplicitBarrel);
		Vab->AddPart(ExplicitBarrel, BarrelT, Vab->Parts[1].Stage,
			1, ECosmVabAttach::Top, INDEX_NONE, 0, 1);
		Vab->SelectedIndex = Vab->Parts.Num() - 1;
		Vab->RefreshCraft();
	}
	TestEqual(TEXT("Barrel added above the legacy ring"), Vab->Parts.Num(), 3);
	TestEqual(TEXT("The new barrel inherits the ring's 3 petals"),
		Vab->Parts[2].Fairing.Petals, 3);
	TestFalse(TEXT("Explicit sections clear the implicit legacy shroud"),
		Vab->Parts[1].Fairing.bLegacyShroud);
	Vab->SelectedIndex = 2;
	Vab->OpenFairingDesignerForSelected();
	TestFalse(TEXT("Summary switches from legacy to stacked mode"),
		Vab->GetFairingDesignerSummary().Contains(TEXT("Legacy default shroud")));
	TestTrue(TEXT("Stacked summary reports the single barrel"),
		Vab->GetFairingDesignerSummary().Contains(TEXT("1 barrel, 0 nose cone")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
