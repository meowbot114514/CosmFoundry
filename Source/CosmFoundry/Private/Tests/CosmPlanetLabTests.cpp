#if WITH_DEV_AUTOMATION_TESTS

#include "Lab/CosmPlanetLabDocument.h"
#include "Lab/CosmPlanetPreview.h"
#include "CosmSystemLoader.h"
#include "CosmPlanetVisual.h"
#include "CosmTileTerrain.h"
#include "Materials/MaterialInterface.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmLabRoundTrip, "CosmFoundry.PlanetLab.Document",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmLabRoundTrip::RunTest(const FString&)
{
	const FString Path = FPaths::ProjectConfigDir() / TEXT("CosmSystem.json");
	const FString Base = FPaths::ProjectSavedDir() / TEXT("Automation/") / FGuid::NewGuid().ToString();
	const FString Export = Base + TEXT("-system.json");
	const FString Preset = Base + TEXT("-preset.json");
	ON_SCOPE_EXIT { IFileManager::Get().Delete(*Export); IFileManager::Get().Delete(*Preset); };

	FCosmPlanetLabDocument Doc, Copy;
	FString Error, Original;
	if (!TestTrue(TEXT("Open stock system"), Doc.Open(Path, TEXT("Foundry-1"), Error))) { return false; }
	FFileHelper::LoadFileToString(Original, *Path);
	Doc.Draft.LandSeed = 0;
	const auto First = Doc.Draft;
	Doc.Locks.Add(TEXT("landSeed"));
	Doc.Reroll();
	TestEqual(TEXT("Locked inherited seed materialized"), Doc.Draft.LandSeed, First.NoiseSeed);
	TestTrue(TEXT("Undo"), Doc.Travel(true) && Doc.Draft.CacheKey() == First.CacheKey());
	TestTrue(TEXT("Redo"), Doc.Travel(false) && Doc.Draft.LandSeed == First.NoiseSeed);
	Doc.Draft.OceanFraction = 0.63;
	Doc.Draft.MountainM = 6550;
	Doc.Draft.CoastWarp = 0.43;
	Doc.Draft.SeaHue = 24.0;
	TestTrue(TEXT("Save recipe"), Doc.SavePreset(Preset));
	const auto Key = Doc.Draft.CacheKey();
	Doc.Draft = First;
	TestTrue(TEXT("Reload exact draft"), Doc.LoadPreset(Preset, Error) && Doc.Draft.CacheKey() == Key);
	TestTrue(TEXT("Export complete system"), Doc.WriteSystem(Export, false, Error));
	if (!TestTrue(TEXT("Regular game loader reads export"), Copy.Open(Export, TEXT("Foundry-1"), Error))) { return false; }
	TestEqual(TEXT("All effective settings survive export"), Copy.Draft.CacheKey(), Key);
	TestEqual(TEXT("Physical radius unchanged"), Copy.Source->RadiusMeters, Doc.Source->RadiusMeters);
	// Exercise the real backup/apply sequence only against the exported test system.
	FString BeforeApply;
	FFileHelper::LoadFileToString(BeforeApply, *Export);
	Copy.Draft.OceanFraction = 0.61;
	const FString Applied = Copy.Draft.CacheKey();
	TestTrue(TEXT("Apply validated temp system"), Copy.WriteSystem(Export, true, Error));
	FString Backup;
	if (!Copy.LastBackup.IsEmpty())
	{
		FFileHelper::LoadFileToString(Backup, *Copy.LastBackup);
		IFileManager::Get().Delete(*Copy.LastBackup);
	}
	TestEqual(TEXT("Backup is the complete previous document"), Backup, BeforeApply);
	TestTrue(TEXT("Applied file reopens"), Copy.Open(Export, TEXT("Foundry-1"), Error));
	TestEqual(TEXT("Published parameters reloaded"), Copy.Draft.CacheKey(), Applied);
	TestTrue(TEXT("Sibling still loads"), Copy.Open(Export, TEXT("Dustmoon"), Error));
	const auto Moon = Copy.Draft.CacheKey();
	TestFalse(TEXT("Reject cross-style preset"), Copy.LoadPreset(Preset, Error));
	TestEqual(TEXT("Rejected edit is atomic"), Copy.Draft.CacheKey(), Moon);
	FFileHelper::SaveStringToFile(Original + TEXT(" "), *Export);
	TestFalse(TEXT("Detect concurrent edit"), Copy.WriteSystem(Export, true, Error));
	FString Live;
	FFileHelper::LoadFileToString(Live, *Path);
	TestEqual(TEXT("Source untouched"), Live, Original);
	// Exercise both schemas even after Apply has changed the JSON formatting.
	TSharedPtr<FJsonObject> Root;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Original), Root)) { return false; }
	TSharedPtr<FJsonObject> HomePlanet;
	for (const auto& Value : Root->GetArrayField(TEXT("bodies")))
	{
		const auto& Body = Value->AsObject();
		if (Body->GetStringField(TEXT("name")) == TEXT("Foundry-1")) { HomePlanet = Body->GetObjectField(TEXT("planet")); }
	}
	if (!TestTrue(TEXT("Found home planet JSON"), HomePlanet.IsValid())) { return false; }
	auto StoreFixture = [&]()
	{
		FString Text;
		return FJsonSerializer::Serialize(Root.ToSharedRef(), TJsonWriterFactory<>::Create(&Text))
			&& FFileHelper::SaveStringToFile(Text, *Export);
	};
	HomePlanet->RemoveField(TEXT("generation"));
	if (!TestTrue(TEXT("Write legacy fixture"), StoreFixture())) { return false; }
	TArray<FCosmSystemBodyDef> LegacyBodies;
	TArray<TObjectPtr<UPlanetDefinition>> Definitions;
	FName LegacyHome;
	TestTrue(TEXT("Unversioned system remains readable"),
		CosmSystemLoader::LoadSystem(GetTransientPackage(), Export, LegacyBodies, LegacyHome, Definitions, Error));
	const auto* LegacyBody = LegacyBodies.FindByPredicate([](const FCosmSystemBodyDef& B) { return B.Name == TEXT("Foundry-1"); });
	TestTrue(TEXT("No automatic legacy upgrade"), LegacyBody && LegacyBody->PlanetDefinition && !LegacyBody->PlanetDefinition->Recipe.IsLayered());
	auto Settings = MakeShared<FJsonObject>();
	HomePlanet->SetObjectField(TEXT("generation"), Settings);
	Settings->SetNumberField(TEXT("version"), 9999);
	TestTrue(TEXT("Reject future generation"), StoreFixture() && !Copy.Open(Export, TEXT("Foundry-1"), Error));
	Settings->SetNumberField(TEXT("version"), FCosmPlanetRecipe::Version);
	Settings->SetNumberField(TEXT("mountainM"), -1);
	TestTrue(TEXT("Reject invalid relief"), StoreFixture() && !Copy.Open(Export, TEXT("Foundry-1"), Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmLabCoverage, "CosmFoundry.PlanetLab.Coverage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmLabCoverage::RunTest(const FString&)
{
	const FString Path = FPaths::ProjectConfigDir() / TEXT("CosmSystem.json");
	FCosmPlanetLabDocument Doc;
	FString Error;
	for (FName Name : {FName(TEXT("Foundry-1")), FName(TEXT("Dustmoon"))})
	{
		if (!TestTrue(TEXT("Read installed planet"), Doc.Open(Path, Name, Error))) { return false; }
		FCosmPlanetPreview Frame;
		Frame.Pass = ECosmLabPass::Full;
		Frame.Sun = FVector(-1, -0.32, 0.64).GetSafeNormal();
		Frame.Prepare(Doc.Source.Get(), Doc.Draft);
		Frame.Generate();
		TestTrue(TEXT("Complete finite mesh"), Frame.bValid && Frame.Vertices.Num() == Frame.Colors.Num());
		const auto& S = Frame.Stats;
		AddInfo(FString::Printf(TEXT("%s ocean %.3f%%, elevation %.1f..%.1f m, max slope %.1f, sites %d, full %.0f ms"),
			*Name.ToString(), 100*S.Ocean, S.LowM, S.HighM, S.MaxSlopeDeg, S.Sites, Frame.ElapsedMs));
		if (Doc.Draft.IsMoon())
		{
			TestEqual(TEXT("Moon dry"), S.Ocean, 0.0);
			TestTrue(TEXT("Resolved basins and uplands"), S.LowM < -300 && S.HighM > 500);
		}
		else
		{
			TestTrue(TEXT("Within one percentage point"), FMath::Abs(S.Ocean - Doc.Draft.OceanFraction) <= 0.01);
			TestTrue(TEXT("Equatorial launch footprint with founding district"), S.Sites > 0);
		}
		{
			FCosmPlanetPreview Overlay;
			Overlay.Sun = Frame.Sun;
			Overlay.Pass = ECosmLabPass::Fine;
			Overlay.Layer = ECosmLabLayer::Height;
			Overlay.Prepare(Doc.Source.Get(), Doc.Draft, &Frame);
			Overlay.Generate();
			TestTrue(TEXT("Changing a layer retains the full site analysis"),
				Overlay.Pass == ECosmLabPass::Full && Overlay.Grid.Get() == Frame.Grid.Get() && Overlay.Stats.Sites == S.Sites);
		}
		FCosmPlanetPreview Tint;
		auto Painted = Doc.Draft;
		Painted.Albedo = 0.5;
		Tint.Prepare(Doc.Source.Get(), Painted, &Frame);
		Tint.Generate();
		TestTrue(TEXT("A palette edit reuses the sampler"), Tint.Sampler.Get() == Frame.Sampler.Get());
		TestTrue(TEXT("A palette edit preserves the mesh"), Tint.Vertices == Frame.Vertices);
		TestTrue(TEXT("A palette edit changes the preview"), Tint.Colors != Frame.Colors);
		{
			auto VerticalSpread = [](const FCosmPlanetPreview& P)
			{
				double Low = TNumericLimits<double>::Max();
				double High = TNumericLimits<double>::Lowest();
				for (const FVector& V : P.Vertices)
				{
					const double R = V.Size();
					Low = FMath::Min(Low, R);
					High = FMath::Max(High, R);
				}
				return High - Low;
			};
			FCosmPlanetPreview Exag;
			Exag.Pass = ECosmLabPass::Fine;
			Exag.Sun = Frame.Sun;
			Exag.ReliefExaggeration = 8.0;
			Exag.Prepare(Doc.Source.Get(), Doc.Draft, &Frame);
			Exag.Generate();
			TestTrue(TEXT("Orbit relief exaggeration rebuilds the mesh"),
				Exag.Vertices.Num() > 0 && Exag.Vertices != Frame.Vertices);
			TestTrue(TEXT("Orbit relief exaggeration scales the mesh height spread"),
				VerticalSpread(Exag) > VerticalSpread(Frame) * 4.0);
		}
		FCosmPlanetPreview Quick;
		Quick.Pass = ECosmLabPass::Quick;
		Quick.Prepare(Doc.Source.Get(), Doc.Draft);
		Quick.Generate();
		AddInfo(FString::Printf(TEXT("Quick %.1f ms"), Quick.ElapsedMs));
		auto* Runtime = CreateNoiseTerrainSamplerForPlanet(GetTransientPackage(), Doc.Source.Get());
		int32 Mismatch = 0;
		for (int32 I = 0; I < 1000; ++I)
		{
			const FVector D = FCosmPlanetPreview::Direction(I * 0.18 - 90, I * 137.5);
			const double H = Runtime->GetHeightMeters(D);
			if (H != Frame.Sampler->GetHeightMeters(D) || H != Quick.Sampler->GetHeightMeters(D)
				|| H != Runtime->Geography->GetElevationMeters(D) + Doc.Source->SeaLevelMeters)
			{
				++Mismatch;
			}
		}
		TestEqual(TEXT("Preview and runtime share the complete height and datum"), Mismatch, 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmStockClimateTest, "CosmFoundry.PlanetLab.StockClimate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmStockClimateTest::RunTest(const FString&)
{
	const FString Path = FPaths::ProjectConfigDir() / TEXT("CosmSystem.json");
	TArray<FCosmSystemBodyDef> Bodies;
	TArray<TObjectPtr<UPlanetDefinition>> Definitions;
	FName HomeName;
	FString Error;
	if (!TestTrue(TEXT("Load installed climates"),
		CosmSystemLoader::LoadSystem(GetTransientPackage(), Path, Bodies, HomeName, Definitions, Error))) { return false; }
	TestNotNull(TEXT("Packaged detail material"), LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/CosmTerrain/M_SurfaceDetail.M_SurfaceDetail")));

	int32 Sampled = 0;
	for (const FCosmSystemBodyDef& Body : Bodies)
	{
		const bool bEarth = Body.Name == TEXT("Foundry-1");
		if (!bEarth && Body.Name != TEXT("Ceria")) { continue; }
		const UPlanetDefinition* Planet = Body.PlanetDefinition;
		if (!TestNotNull(TEXT("Definition"), Planet)) { return false; }
		const double Start = FPlatformTime::Seconds();
		auto* Geo = NewObject<UCosmPlanetGeography>();
		Geo->InitializeForPlanet(*Planet);
		const auto* Terrain = CreateNoiseTerrainSamplerForPlanet(GetTransientPackage(), Planet, Geo);
		const double GridMs = 1000.0 * (FPlatformTime::Seconds() - Start);
		++Sampled;

		TMap<FName, int32> Counts;
		int32 Bad = 0, RidgeCount = 0;
		double Windward = 0, Leeward = 0;
		constexpr int32 N = 65536;
		const double SamplingStart = FPlatformTime::Seconds();
		for (int32 I = 0; I < N; ++I)
		{
			const double Z = 1.0 - 2.0 * (I + 0.5) / N;
			const double R = FMath::Sqrt(1.0 - Z * Z);
			const double A = I * 2.399963229728653;
			const FVector Dir(R * FMath::Cos(A), R * FMath::Sin(A), Z);
			const double H = Terrain->GetHeightMeters(Dir) - Planet->SeaLevelMeters;
			double T, M, Rain;
			Geo->EvalClimate(Dir, H, T, M, &Rain);
			const auto* Biome = Planet->SelectBiome(T, M, H);
			if (!Biome || !Biome->ClimateWindow.Matches(T, M, H)
				|| !(Rain >= 0 && Rain <= 1 && M >= 0 && M <= 1))
			{
				++Bad;
				continue;
			}
			++Counts.FindOrAdd(Biome->BiomeId);
			const auto S = CosmPlanetVisual::ResolveSurfaceColor(*Planet, Dir, H, 0, Geo);
			if (S.bWater != (H < 0) || !FMath::IsFinite(S.Color.GetLuminance())
				|| !FMath::IsNearlyEqual(S.GrassWeight + S.RockWeight + S.SnowWeight + S.WaterWeight, 1.f, 1.e-5f))
			{
				++Bad;
			}
			// Compare paired flanks of high tropical ridges. The easterlies
			// arrive on the east side first. Exclude the mixed wind belts.
			if (bEarth && H > 2400 && FMath::Abs(Z) < 0.35)
			{
				const FVector Delta = FVector::CrossProduct(FVector::UpVector, Dir).GetSafeNormal() * (48000.0 / Planet->RadiusMeters);
				const FVector East = (Dir + Delta).GetSafeNormal(), West = (Dir - Delta).GetSafeNormal();
				if (Geo->GetElevationMeters(East) > H - 500 || Geo->GetElevationMeters(West) > H - 500) { continue; }
				Geo->EvalClimate(East, 0, T, M, &Rain);
				Windward += Rain;
				Geo->EvalClimate(West, 0, T, M, &Rain);
				Leeward += Rain;
				++RidgeCount;
			}
		}
		AddInfo(FString::Printf(TEXT("%s climate grid %.1f ms / %d terrain, climate and surface samples %.1f ms"),
			*Body.Name.ToString(), GridMs, N, 1000 * (FPlatformTime::Seconds() - SamplingStart)));
		TestEqual(TEXT("Climate, biome match and normalized cover"), Bad, 0);
		for (const UBiomeDefinition* Biome : Planet->Biomes)
		{
			AddInfo(FString::Printf(TEXT("%s %s %d / %d"), *Body.Name.ToString(),
				*Biome->BiomeId.ToString(), Counts.FindRef(Biome->BiomeId), N));
		}
		if (!bEarth)
		{
			TestTrue(TEXT("Ceria has sea ice and multiple land environments"),
				Counts.Contains(TEXT("frozen_sea")) && Counts.Num() >= 3);
			continue;
		}
		AddInfo(FString::Printf(TEXT("%d ridge pairs, rain windward %.4f / lee %.4f"), RidgeCount,
			Windward / FMath::Max(1, RidgeCount), Leeward / FMath::Max(1, RidgeCount)));
		TestTrue(TEXT("Wet windward and dry leeward flanks"), RidgeCount > 0 && Windward > Leeward);
		TestTrue(TEXT("At least 12 terrestrial and both ocean classes"), Counts.Num() >= 14
			&& Counts.Contains(TEXT("frozen_sea")) && Counts.Contains(TEXT("ocean"))
			&& Counts.Contains(TEXT("alpine")) && Counts.Contains(TEXT("rainforest")) && Counts.Contains(TEXT("desert")));
		TestEqual(TEXT("Altitude takes precedence over polar ice"),
			Planet->SelectBiome(-17., 0.5, 6000.)->BiomeId, FName(TEXT("alpine")));
		TestEqual(TEXT("Cold and dry no longer falls through to grassland"),
			Planet->SelectBiome(3., 0.2, 450.)->BiomeId, FName(TEXT("cold_desert")));
		auto* Replay = NewObject<UCosmPlanetGeography>();
		Replay->InitializeForPlanet(*Planet);
		int32 Mismatch = 0;
		for (int32 I = -90; I <= 90; ++I)
		{
			const FVector Dir = FCosmPlanetPreview::Direction(I, 180);
			double Temp, Moist, Rain, T, M, P;
			Geo->EvalClimate(Dir, 0, Temp, Moist, &Rain);
			Replay->EvalClimate(Dir, 0, T, M, &P);
			Mismatch += T != Temp || M != Moist || P != Rain;
			Geo->EvalClimate(FCosmPlanetPreview::Direction(I, -180), 1000, T, M, &P);
			Mismatch += FMath::Abs(Temp - T - 6.5) > 1.e-5 || FMath::Abs(P - Rain) > 1.e-5;
		}
		TestEqual(TEXT("Seed replay, signed longitude seam and lapse"), Mismatch, 0);

		const FVector Up(1,0,0);
		const auto Low = CosmPlanetVisual::ResolveSurfaceColor(*Planet, Up, 400, 0, Geo);
		const auto High = CosmPlanetVisual::ResolveSurfaceColor(*Planet, Up, 8200, 0, Geo);
		TestTrue(TEXT("Tropical peak retains snow while valley stays clear"), Low.SnowWeight < 0.01f && High.SnowWeight > 0.98f);
	}
	TestEqual(TEXT("Both stock atmospheres covered"), Sampled, 2);
	return true;
}
#endif
