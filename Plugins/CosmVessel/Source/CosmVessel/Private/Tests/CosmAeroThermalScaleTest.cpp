#if WITH_DEV_AUTOMATION_TESTS

#include "CosmAtmosphere.h"
#include "CosmStructure.h"
#include "CosmVesselAero.h"
#include "CosmVesselPartCatalog.h"
#include "CosmVesselThermal.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAeroThermalScaleTest, "CosmFoundry.Part.AeroThermalScale",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmAeroThermalScaleTest::RunTest(const FString&)
{
	// Include the large shield-array projection path and one conduction edge per joint.
	// The timings exclude asset creation, structure solving, the world and rendering.
	for (int32 Count : {20, 100, 500, 10000})
	{
		auto* Craft = NewObject<UVesselDefinition>();
		auto* Tank = CosmPartCatalog::CreatePart(Craft, TEXT("tank_m_short"));
		auto* Shield = CosmPartCatalog::CreatePart(Craft, TEXT("heat_shield_m"));
		if (!Tank || !Shield) { AddError(TEXT("Missing stack parts")); return false; }
		CosmStructure::FCosmGraph Graph;
		const int32 Columns = Count == 10000 ? 100 : Count / 20;
		for (int32 I = 0; I < Count; ++I)
		{
			auto& Mount = Craft->Parts.AddDefaulted_GetRef();
			Mount.Links.InstanceId = FGuid(1, 2, 3, I);
			Mount.Part = I < Columns ? Shield : Tank;
			const int32 Column = I % Columns;
			Mount.RelTransform.SetLocation(FVector(Column % 10 * 300, Column / 10 * 300, I / Columns * 200));
			if (I >= Columns)
			{
				auto& Joint = Graph.Joints.AddDefaulted_GetRef();
				Joint.ParentIndex = I - Columns;
				Joint.ChildIndex = I;
			}
		}
		FCosmVesselThermal Heat;
		TArray<FCosmAeroPart> Parts;
		const double Start = FPlatformTime::Seconds();
		CosmVesselAero::BuildParts(*Craft, 0, Parts);
		Heat.Configure(*Craft, Parts, {});
		const double BuildMs = 1000.0 * (FPlatformTime::Seconds() - Start);
		const auto Air = CosmAtmosphere::Sample(35000, 100000, 1, 9000, 1200, 295.15);
		FCosmAeroFlow Flow;
		Flow.DensityKgM3 = Air.DensityKgM3;
		Flow.SoundSpeedMps = Air.SoundSpeedMps;
		TArray<FVector> Forces;
		TArray<double> TimesMs;
		FCosmAeroResult Loads;
		double SumMs = 0;
		for (int32 I = -4; I < 128; ++I)
		{
			Flow.VelocityMps = FVector(2 * I, 40, -3200);
			const double Before = FPlatformTime::Seconds();
			Loads = CosmVesselAero::SolveParts(Parts, Flow, &Forces);
			Heat.Step(Parts, Graph, Air, Flow.VelocityMps, 1.0 / 60.0);
			const double Ms = 1000.0 * (FPlatformTime::Seconds() - Before);
			if (I >= 0) { TimesMs.Add(Ms); SumMs += Ms; }
		}
		TimesMs.Sort();
		AddInfo(FString::Printf(TEXT("AeroThermal %d parts: setup %.3f ms, mean %.4f ms, P99 %.4f ms"),
			Count, BuildMs, SumMs / TimesMs.Num(), TimesMs[126]));
		TestTrue(TEXT("Full force and temperature arrays, real drag and heat flux"),
			Forces.Num() == Count && Heat.Parts().Num() == Count && Heat.PeakFluxWm2 > 0
			&& Loads.DragN > 0 && !Loads.TorqueLocalNm.ContainsNaN() && FMath::IsFinite(Heat.CriticalK));
		// Upper bounds for a subsystem, not an end-to-end frame-time guarantee.
		const double BudgetMs = Count <= 20 ? 0.50 : Count <= 100 ? 2.0 : Count <= 500 ? 8.0 : 16.67;
		TestTrue(*FString::Printf(TEXT("P99 under %.2f ms for %d parts"), BudgetMs, Count), TimesMs[126] < BudgetMs);
	}
	return true;
}
#endif
