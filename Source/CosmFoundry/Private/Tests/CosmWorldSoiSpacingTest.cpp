#if WITH_DEV_AUTOMATION_TESTS

#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmWorldSoiSpacingTest, "CosmFoundry.World.SoiSpacing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
	struct FCosmWorldBodySpec
	{
		FString Name;
		FString Parent;
		double OrbitM = 0.0;
		double Eccentricity = 0.0;
		double RadiusM = 0.0;
		double GM = 0.0;
		double SOIM = 0.0;
	};
}

bool FCosmWorldSoiSpacingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	const FString Path = FPaths::ProjectConfigDir() / TEXT("CosmSystem.json");
	FString Text;
	if (!TestTrue(TEXT("CosmSystem.json is readable"), FFileHelper::LoadFileToString(Text, *Path)))
	{
		return true;
	}

	TSharedPtr<FJsonObject> Root;
	if (!TestTrue(TEXT("CosmSystem.json parses"),
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) && Root.IsValid()))
	{
		return true;
	}

	const TArray<TSharedPtr<FJsonValue>>* Bodies = nullptr;
	if (!TestTrue(TEXT("System has bodies"), Root->TryGetArrayField(TEXT("bodies"), Bodies)))
	{
		return true;
	}

	TMap<FString, FCosmWorldBodySpec> Specs;
	for (const TSharedPtr<FJsonValue>& Value : *Bodies)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		if (!Value->TryGetObject(Object) || !Object)
		{
			continue;
		}

		FCosmWorldBodySpec Spec;
		(*Object)->TryGetStringField(TEXT("name"), Spec.Name);
		(*Object)->TryGetStringField(TEXT("parent"), Spec.Parent);

		const TSharedPtr<FJsonObject>* Orbit = nullptr;
		if ((*Object)->TryGetObjectField(TEXT("orbit"), Orbit) && Orbit)
		{
			(*Orbit)->TryGetNumberField(TEXT("semiMajorAxis"), Spec.OrbitM);
			(*Orbit)->TryGetNumberField(TEXT("eccentricity"), Spec.Eccentricity);
		}

		const TSharedPtr<FJsonObject>* Planet = nullptr;
		double Gravity = 0.0;
		if ((*Object)->TryGetObjectField(TEXT("planet"), Planet) && Planet)
		{
			(*Planet)->TryGetNumberField(TEXT("radius"), Spec.RadiusM);
			(*Planet)->TryGetNumberField(TEXT("gravity"), Gravity);
		}
		(*Object)->TryGetNumberField(TEXT("gm"), Spec.GM);
		(*Object)->TryGetNumberField(TEXT("soiRadius"), Spec.SOIM);

		if (Spec.GM <= 0.0 && Spec.RadiusM > 0.0)
		{
			Spec.GM = Gravity * Spec.RadiusM * Spec.RadiusM;
		}
		Specs.Add(Spec.Name, Spec);
	}

	TestTrue(TEXT("The system registers bodies"), Specs.Num() >= 5);

	// Resolve patched-conic SOIs bottom-up (parents appear before children in
	// the file, but do not rely on it).
	for (int32 Pass = 0; Pass < Specs.Num(); ++Pass)
	{
		for (auto& Pair : Specs)
		{
			FCosmWorldBodySpec& Spec = Pair.Value;
			if (Spec.SOIM > 0.0 || Spec.Parent.IsEmpty() || Spec.OrbitM <= 0.0)
			{
				continue;
			}
			const FCosmWorldBodySpec* Parent = Specs.Find(Spec.Parent);
			if (!Parent || Parent->GM <= 0.0)
			{
				continue;
			}
			Spec.SOIM = Spec.OrbitM * FMath::Pow(Spec.GM / Parent->GM, 0.4);
		}
	}

	for (const auto& Pair : Specs)
	{
		const FCosmWorldBodySpec& Spec = Pair.Value;
		TestTrue(*FString::Printf(TEXT("%s has a positive SOI"), *Spec.Name), Spec.SOIM > 0.0);
		if (Spec.RadiusM > 0.0)
		{
			TestTrue(*FString::Printf(TEXT("%s SOI clears its surface"), *Spec.Name),
				Spec.SOIM > Spec.RadiusM);
		}
	}

	// Moons must sit inside the parent SOI with room to orbit.
	for (const auto& Pair : Specs)
	{
		const FCosmWorldBodySpec& Spec = Pair.Value;
		const FCosmWorldBodySpec* Parent = Specs.Find(Spec.Parent);
		if (!Parent || Parent->RadiusM <= 0.0 || Spec.OrbitM <= 0.0)
		{
			continue;
		}
		const double Margin = Parent->SOIM / Spec.OrbitM;
		TestTrue(*FString::Printf(TEXT("%s orbits inside %s's SOI (margin %.2f)"),
			*Spec.Name, *Parent->Name, Margin), Margin >= 2.0);
	}

	// Sibling planets must not have overlapping SOI spheres. Comets with a
	// significant eccentricity are exempt: their crossing orbit is intentional.
	for (const auto& A : Specs)
	{
		for (const auto& B : Specs)
		{
			if (&A.Value == &B.Value || A.Value.Parent != B.Value.Parent
				|| A.Value.Parent.IsEmpty())
			{
				continue;
			}
			if (A.Value.Eccentricity > 0.1 || B.Value.Eccentricity > 0.1)
			{
				continue;
			}
			const double SeparationM = FMath::Abs(A.Value.OrbitM - B.Value.OrbitM);
			TestTrue(*FString::Printf(TEXT("%s and %s SOIs do not overlap (gap %.0f km)"),
				*A.Value.Name, *B.Value.Name, (SeparationM - A.Value.SOIM - B.Value.SOIM) / 1000.0),
				SeparationM > A.Value.SOIM + B.Value.SOIM);
		}
	}
	return true;
}

#endif