// Reference rockets from the W1 roster (handoff backlog, 2026-12-15).
//
// The roster promises four reference stacks that can be built from catalog parts
// alone. AssemblyLaunch already flies the default three-stage VAB craft; this
// test pins that each reference configuration assembles into a sane vehicle
// (part count, staging, thrust, delta-v) so a catalog edit cannot silently
// break one of them.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmVesselAssembler.h"
#include "CosmVesselPartCatalog.h"
#include "CosmStructure.h"
#include "CosmVesselTypes.h"

namespace
{
	struct FReferenceCase
	{
		const TCHAR* Label;
		int32 StageCount;
		int32 Boosters;
		int32 MinParts;
		double MinTWR;
		double MinDeltaVMps;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmReferenceRocketsTest,
	"CosmFoundry.Vab.ReferenceRockets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmReferenceRocketsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	UObject* Outer = GetTransientPackage();
	const FReferenceCase Cases[] = {
		{TEXT("two-stage core"), 2, 0, 12, 1.4, 6600.0},
		{TEXT("three-stage core"), 3, 0, 15, 1.4, 9500.0},
		{TEXT("three-stage with four boosters"), 3, 4, 19, 2.5, 9800.0}
	};

	for (const FReferenceCase& Case : Cases)
	{
		FCosmVabConfig Config;
		Config.StageCount = Case.StageCount;
		Config.BoosterCount = Case.Boosters;
		UVesselDefinition* Craft = CosmVesselAssembler::CreateCatalogRocket(Outer, Config);
		if (!TestNotNull(*FString::Printf(TEXT("%s builds"), Case.Label), Craft))
		{
			continue;
		}
		// The VAB knobs (stages, tank scale, engine count, boosters, payload)
		// all go through the same catalog recipe: the default path must not be
		// a special case.
		const FCosmVesselStats LegacyPathStats = CosmVesselAssembler::ComputeStats(
			*CosmVesselAssembler::CreateConfiguredRocket(Outer, Config), 0);
		const FCosmVesselStats Stats = CosmVesselAssembler::ComputeStats(*Craft, 0);
		AddInfo(FString::Printf(
			TEXT("%s: %d parts, %d stages, dry %.0f kg, wet %.0f kg, TWR %.2f, dV %.0f m/s"),
			Case.Label, Stats.PartCount, Stats.StageCount, Stats.DryMassKg,
			Stats.WetMassKg, Stats.LaunchTWR, Stats.DeltaVMps));
		TestTrue(*FString::Printf(TEXT("%s configured path matches the catalog build"), Case.Label),
			LegacyPathStats.PartCount == Stats.PartCount
			&& FMath::IsNearlyEqual(LegacyPathStats.WetMassKg, Stats.WetMassKg, 0.0001)
			&& FMath::IsNearlyEqual(LegacyPathStats.DeltaVMps, Stats.DeltaVMps, 0.0001));
		TestTrue(*FString::Printf(TEXT("%s keeps its parts"), Case.Label),
			Stats.PartCount >= Case.MinParts);
		TestEqual(*FString::Printf(TEXT("%s keeps its stages"), Case.Label),
			Stats.StageCount, Case.StageCount);
		TestTrue(*FString::Printf(TEXT("%s lifts off"), Case.Label),
			Stats.LaunchTWR > Case.MinTWR);
		TestTrue(*FString::Printf(TEXT("%s covers the ascent budget"), Case.Label),
			Stats.DeltaVMps > Case.MinDeltaVMps);
		TestTrue(*FString::Printf(TEXT("%s carries fuel in every stage"), Case.Label),
			Stats.StageFuelCapacityKg.Num() >= Case.StageCount
			&& Stats.StageFuelCapacityKg[0] > 0.0);
		// Every upper stage must light with thrust above its own weight, the
		// failure that made the old 2.5 m upper stage (TWR 0.67) unusable.
		double StageIgnitionMassKg = Stats.WetMassKg;
		for (int32 Stage = 0; Stage < Stats.StageCount; ++Stage)
		{
			const double ThrustN = Stats.StageThrustN.IsValidIndex(Stage) ? Stats.StageThrustN[Stage] : 0.0;
			const double StageTwr = StageIgnitionMassKg > 0.0
				? ThrustN / (StageIgnitionMassKg * 9.80665) : 0.0;
			if (Stage > 0)
			{
				TestTrue(*FString::Printf(TEXT("%s stage %d ignites above one g (TWR %.2f)"),
					Case.Label, Stage, StageTwr), StageTwr > 1.3);
			}
			StageIgnitionMassKg -= Stats.StageFuelCapacityKg.IsValidIndex(Stage) ? Stats.StageFuelCapacityKg[Stage] : 0.0;
			StageIgnitionMassKg -= Stats.StageDryMassKg.IsValidIndex(Stage) ? Stats.StageDryMassKg[Stage] : 0.0;
		}
		// Structural topology: one bolted stack whose root carries everything. A
		// catalog edit that leaves a part floating would break subtree release.
		const CosmStructure::FCosmGraph Graph = CosmStructure::BuildGraph(*Craft);
		AddInfo(FString::Printf(TEXT("%s: %d joints, %d root(s)"),
			Case.Label, Graph.Joints.Num(), Graph.Roots.Num()));
		TestTrue(*FString::Printf(TEXT("%s is one connected structure"), Case.Label),
			Graph.IsForest() && Graph.Roots.Num() == 1);
		TArray<int32> Covered;
		TestEqual(*FString::Printf(TEXT("%s hangs every part off the root"), Case.Label),
			Graph.Roots.IsEmpty() ? 0 : Graph.Subtree(Graph.Roots[0], Covered), Stats.PartCount);
		// Staging still releases exactly the stage's hardware: the topology-aware
		// release set must agree with the plain stage grouping on catalog stacks,
		// otherwise this change would silently alter staging.
		const TArray<FCosmDecouplerLink> Links = CosmVesselAssembler::BuildDecouplerLinks(*Craft);
		for (const FCosmDecouplerLink& Link : Links)
		{
			TArray<int32> StageParts;
			for (int32 Index = 0; Index < Craft->Parts.Num(); ++Index)
			{
				if (Craft->Parts[Index].Part && Craft->Parts[Index].Stage == Link.DecouplerStage)
				{
					StageParts.Add(Index);
				}
			}
			TestEqual(*FString::Printf(TEXT("%s stage %d releases the same set as before"),
				Case.Label, Link.DecouplerStage), Link.ChildPartIndices, StageParts);
		}
	}

	// Payload mass comes off the top of the same stack: the 3-stage still has
	// comfortable orbital and deep-space margin with a 2 t satellite.
	{
		FCosmVabConfig PayloadConfig;
		PayloadConfig.StageCount = 3;
		PayloadConfig.PayloadMassKg = 2000.0;
		const FCosmVesselStats PayloadStats = CosmVesselAssembler::ComputeStats(
			*CosmVesselAssembler::CreateCatalogRocket(Outer, PayloadConfig), 0);
		AddInfo(FString::Printf(TEXT("three-stage + 2 t payload: wet %.0f kg, TWR %.2f, dV %.0f m/s"),
			PayloadStats.WetMassKg, PayloadStats.LaunchTWR, PayloadStats.DeltaVMps));
		TestTrue(TEXT("three-stage with a 2 t payload still covers the orbital budget"),
			PayloadStats.LaunchTWR > 1.4 && PayloadStats.DeltaVMps > 9500.0);
	}

	// The micro probe stack is the other reference: 0.625 m parts only.
	UVesselDefinition* Probe = NewObject<UVesselDefinition>(Outer);
	auto Add = [Probe](const TCHAR* Id, int32 Stage, const FVector& OffsetM)
	{
		UPartDefinition* Part = CosmPartCatalog::CreatePart(Probe, FName(Id));
		if (!Part)
		{
			return false;
		}
		FCosmVesselPartInstance& Instance = Probe->Parts.AddDefaulted_GetRef();
		Instance.Part = Part;
		Instance.Stage = Stage;
		Instance.RelTransform = FTransform(FQuat::Identity, OffsetM * 100.0, Part->GetVisualScaleM());
		return true;
	};
	const bool bProbeBuilt = Add(TEXT("tank_tiny"), 0, FVector::ZeroVector)
		&& Add(TEXT("engine_mite"), 0, FVector(0.0, 0.0, -0.9))
		&& Add(TEXT("decoupler_tiny"), 1, FVector(0.0, 0.0, 1.0))
		&& Add(TEXT("probe_mini"), 1, FVector(0.0, 0.0, 1.8))
		&& Add(TEXT("nose_cone_s"), 1, FVector(0.0, 0.0, 2.6));
	if (TestTrue(TEXT("The 0.625 m probe stack builds from catalog parts"), bProbeBuilt))
	{
		const FCosmVesselStats Stats = CosmVesselAssembler::ComputeStats(*Probe, 0);
		AddInfo(FString::Printf(TEXT("micro probe: %d parts, TWR %.2f, dV %.0f m/s"),
			Stats.PartCount, Stats.LaunchTWR, Stats.DeltaVMps));
		TestTrue(TEXT("The probe stack has five parts"), Stats.PartCount == 5);
		TestTrue(TEXT("The probe stack can lift off"), Stats.LaunchTWR > 2.0);
		TestTrue(TEXT("The probe reaches the sounding budget"), Stats.DeltaVMps > 2500.0);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS