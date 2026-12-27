#include "CosmSystemLoader.h"

#include "CosmNoise.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	double ReadNumber(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, double Default)
	{
		double Value = 0.0;
		return (Object.IsValid() && Object->TryGetNumberField(Field, Value)) ? Value : Default;
	}

	FString ReadString(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, const FString& Default)
	{
		FString Value;
		return (Object.IsValid() && Object->TryGetStringField(Field, Value)) ? Value : Default;
	}

	bool ReadBool(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, bool Default)
	{
		bool Value = false;
		return (Object.IsValid() && Object->TryGetBoolField(Field, Value)) ? Value : Default;
	}

	const TArray<TSharedPtr<FJsonValue>>* ReadArray(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
	{
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (Object.IsValid() && Object->TryGetArrayField(Field, Values))
		{
			return Values;
		}
		return nullptr;
	}

	FName ParseName(const FString& Text)
	{
		return Text.IsEmpty() ? NAME_None : FName(*Text);
	}

	FColor ReadColor(const TArray<TSharedPtr<FJsonValue>>* Values, const FColor& Default)
	{
		if (!Values || Values->Num() < 3)
		{
			return Default;
		}

		auto Channel = [Values](int32 Index) -> uint8
		{
			const double Value = (*Values)[Index]->AsNumber();
			return static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Value), 0, 255));
		};

		const uint8 Alpha = Values->Num() > 3 ? Channel(3) : 255;
		return FColor(Channel(0), Channel(1), Channel(2), Alpha);
	}

	ECosmNoiseType ParseNoiseType(const FString& Text)
	{
		if (Text.Equals(TEXT("ridged"), ESearchCase::IgnoreCase))
		{
			return ECosmNoiseType::Ridged;
		}
		if (Text.Equals(TEXT("billow"), ESearchCase::IgnoreCase))
		{
			return ECosmNoiseType::Billow;
		}
		if (Text.Equals(TEXT("crater"), ESearchCase::IgnoreCase))
		{
			return ECosmNoiseType::Crater;
		}
		if (Text.Equals(TEXT("lunar_crater"), ESearchCase::IgnoreCase)
			|| Text.Equals(TEXT("lunar"), ESearchCase::IgnoreCase))
		{
			return ECosmNoiseType::LunarCrater;
		}
		if (Text.Equals(TEXT("constant"), ESearchCase::IgnoreCase))
		{
			return ECosmNoiseType::Constant;
		}
		return ECosmNoiseType::FBM;
	}

	UPlanetDefinition* BuildPlanet(
		UObject* Outer,
		const TSharedPtr<FJsonObject>& Object,
		TArray<TObjectPtr<UPlanetDefinition>>& OutPlanets)
	{
		if (!Object.IsValid())
		{
			return nullptr;
		}

		UPlanetDefinition* Planet = NewObject<UPlanetDefinition>(Outer);
		if (!Planet)
		{
			return nullptr;
		}

		Planet->DisplayName = FText::FromString(ReadString(Object, TEXT("displayName"), TEXT("Unnamed")));
		Planet->RadiusMeters = FMath::Max(ReadNumber(Object, TEXT("radius"), 2000000.0), 1000.0);
		Planet->SurfaceGravity = FMath::Max(ReadNumber(Object, TEXT("gravity"), 9.81), 0.01);
		Planet->SeaLevelMeters = ReadNumber(Object, TEXT("seaLevel"), 0.0);
		Planet->bHasOcean = ReadBool(Object, TEXT("ocean"), false);
		Planet->OceanFraction = FMath::Clamp(
			ReadNumber(Object, TEXT("oceanFraction"), 0.68), 0.05, 0.95);
		Planet->OceanColor = FLinearColor(ReadColor(
			ReadArray(Object, TEXT("oceanColor")), FColor(4, 30, 70)));
		Planet->BeachHeightMeters = FMath::Max(ReadNumber(Object, TEXT("beachHeight"), 250.0), 0.0);
		Planet->BeachColor = FLinearColor(ReadColor(
			ReadArray(Object, TEXT("beachColor")), FColor(194, 168, 117)));
		Planet->RockSlopeThreshold = FMath::Clamp(ReadNumber(Object, TEXT("rockSlope"), 0.35), 0.05, 0.95);
		Planet->RockColor = FLinearColor(ReadColor(
			ReadArray(Object, TEXT("rockColor")), FColor(61, 56, 51)));
		Planet->SnowLineMeters = FMath::Max(ReadNumber(Object, TEXT("snowLine"), 0.0), 0.0);
		Planet->SnowColor = FLinearColor(ReadColor(
			ReadArray(Object, TEXT("snowColor")), FColor(230, 237, 245)));
		Planet->RotationPeriodSec = FMath::Max(ReadNumber(Object, TEXT("rotationPeriod"), 86400.0), 1.0);
		Planet->AxialTiltDeg = ReadNumber(Object, TEXT("axialTilt"), 23.4);
		Planet->BaseTemperatureC = ReadNumber(Object, TEXT("baseTemperature"), 26.0);
		Planet->TectonicPlateCount = FMath::Clamp(
			FMath::RoundToInt32(ReadNumber(Object, TEXT("tectonicPlates"), 18.0)), 4, 64);
		Planet->ContinentalPlateFraction = FMath::Clamp(
			ReadNumber(Object, TEXT("continentalFraction"), 0.42), 0.05, 0.95);

		const double AtmosphereTopM = FMath::Max(ReadNumber(Object, TEXT("atmosphereTop"), 0.0), 0.0);
		Planet->Atmosphere.bHasAtmosphere = AtmosphereTopM > 0.0;
		Planet->Atmosphere.TopAltitudeMeters = AtmosphereTopM;
		Planet->Atmosphere.SeaLevelDensity = FMath::Max(ReadNumber(Object, TEXT("atmosphereDensity"), 1.225), 0.0);
		Planet->Atmosphere.ScaleHeightMeters = FMath::Max(ReadNumber(Object, TEXT("atmosphereScaleHeight"), 8500.0), 1.0);
		Planet->Atmosphere.bOverrideSeaLevelTemperature = Object->HasField(TEXT("atmosphereTemperature"));
		if (Planet->Atmosphere.bOverrideSeaLevelTemperature)
		{
			Planet->Atmosphere.SeaLevelTemperatureC = ReadNumber(Object, TEXT("atmosphereTemperature"), Planet->BaseTemperatureC);
		}
		Planet->Atmosphere.TintColor = FLinearColor(ReadColor(
			ReadArray(Object, TEXT("atmosphereTint")), FColor(77, 128, 230)));
		Planet->MaxSettledGroundWarpRate = FMath::Clamp(
			ReadNumber(Object, TEXT("warpGroundRate"), 1000.0), 1.0, 100000.0);
		Planet->MaxAtmosphereWarpRate = FMath::Clamp(
			ReadNumber(Object, TEXT("warpAtmosphereRate"), 4.0), 1.0, 100000.0);
		Planet->MaxSpaceWarpRate = FMath::Clamp(
			ReadNumber(Object, TEXT("warpSpaceRate"), 1000.0), 1.0, 100000.0);
		Planet->SafeWarpAltitudeM = FMath::Max(
			ReadNumber(Object, TEXT("warpSafeAltitude"), 0.0), 0.0);

		// ---- colony district content ----
		Planet->ColonyTileSpanM = FMath::Max(
			ReadNumber(Object, TEXT("colonyTileSpan"), 38000.0), 0.0);
		Planet->bColonizable = ReadBool(Object, TEXT("colonizable"), true);
		Planet->ColonyRulesetId = ParseName(ReadString(
			Object, TEXT("colonyRuleset"), TEXT("default")));

		// ---- shape: noise stack ----
		UCosmNoiseStackDef* Shape = NewObject<UCosmNoiseStackDef>(Outer);
		Shape->BaseSeed = static_cast<int64>(ReadNumber(Object, TEXT("noiseSeed"), 1337.0));

		if (const TArray<TSharedPtr<FJsonValue>>* Layers = ReadArray(Object, TEXT("noiseLayers")))
		{
			for (const TSharedPtr<FJsonValue>& Value : *Layers)
			{
				const TSharedPtr<FJsonObject> LayerObject = Value->AsObject();
				if (!LayerObject.IsValid())
				{
					continue;
				}

				FCosmNoiseLayer& Layer = Shape->Layers.AddDefaulted_GetRef();
				Layer.Type = ParseNoiseType(ReadString(LayerObject, TEXT("type"), TEXT("fbm")));
				Layer.Frequency = FMath::Max(ReadNumber(LayerObject, TEXT("frequency"), 3.0), 0.0001);
				Layer.Amplitude = ReadNumber(LayerObject, TEXT("amplitude"), 3000.0);
				Layer.Octaves = FMath::Clamp(static_cast<int32>(ReadNumber(LayerObject, TEXT("octaves"), 5.0)), 1, 12);
				Layer.Lacunarity = FMath::Max(ReadNumber(LayerObject, TEXT("lacunarity"), 2.0), 1.0);
				Layer.Gain = FMath::Clamp(ReadNumber(LayerObject, TEXT("gain"), 0.5), 0.0, 1.0);
				Layer.WarpAmount = FMath::Max(ReadNumber(LayerObject, TEXT("warp"), 0.0), 0.0);
				Layer.BaseOffset = ReadNumber(LayerObject, TEXT("offset"), 0.0);
				Layer.SeedOffset = static_cast<int32>(ReadNumber(LayerObject, TEXT("seedOffset"), 0.0));
			}
		}

		if (Shape->Layers.IsEmpty())
		{
			FCosmNoiseLayer& Layer = Shape->Layers.AddDefaulted_GetRef();
			Layer.Frequency = 3.0;
			Layer.Amplitude = 3000.0;
			Layer.Octaves = 5;
		}
		Planet->Shape = Shape;

		// ---- climate: biome matrix ----
		if (const TArray<TSharedPtr<FJsonValue>>* Biomes = ReadArray(Object, TEXT("biomes")))
		{
			for (const TSharedPtr<FJsonValue>& Value : *Biomes)
			{
				const TSharedPtr<FJsonObject> BiomeObject = Value->AsObject();
				if (!BiomeObject.IsValid())
				{
					continue;
				}

				UBiomeDefinition* Biome = NewObject<UBiomeDefinition>(Outer);
				Biome->BiomeId = ParseName(ReadString(BiomeObject, TEXT("id"), TEXT("biome")));
				Biome->TerrainTint = FLinearColor(ReadColor(
					ReadArray(BiomeObject, TEXT("tint")), FColor(128, 128, 128)));

				FCosmClimateWindow& Window = Biome->ClimateWindow;
				Window.TempMinC = ReadNumber(BiomeObject, TEXT("tempMin"), -1000.0);
				Window.TempMaxC = ReadNumber(BiomeObject, TEXT("tempMax"), 1000.0);
				Window.MoistureMin = FMath::Clamp(ReadNumber(BiomeObject, TEXT("moistMin"), 0.0), 0.0, 1.0);
				Window.MoistureMax = FMath::Clamp(ReadNumber(BiomeObject, TEXT("moistMax"), 1.0), 0.0, 1.0);
				Window.AltitudeMinM = ReadNumber(BiomeObject, TEXT("altMin"), -1.0e7);
				Window.AltitudeMaxM = ReadNumber(BiomeObject, TEXT("altMax"), 1.0e7);

				Planet->Biomes.Add(Biome);
			}
		}

		if (Planet->Biomes.IsEmpty())
		{
			UBiomeDefinition* Biome = NewObject<UBiomeDefinition>(Outer);
			Biome->BiomeId = TEXT("default");
			Biome->TerrainTint = FLinearColor(0.45f, 0.45f, 0.45f, 1.0f);
			Planet->Biomes.Add(Biome);
		}

		// ---- optional extensible height/ocean-ramp profile ----
		const TSharedPtr<FJsonObject>* SurfaceObject = nullptr;
		if (Object->TryGetObjectField(TEXT("surfaceProfile"), SurfaceObject)
			&& SurfaceObject && SurfaceObject->IsValid())
		{
			FCosmPlanetSurfaceProfile& Profile = Planet->SurfaceProfile;
			Profile.bEnabled = ReadBool(*SurfaceObject, TEXT("enabled"), true);
			Profile.StyleId = ParseName(ReadString(
				*SurfaceObject, TEXT("styleId"), TEXT("earthlike")));
			Profile.ReliefMeters = FMath::Max(
				ReadNumber(*SurfaceObject, TEXT("relief"), 12000.0), 1.0);
			Profile.bUseOceanSphere = ReadBool(
				*SurfaceObject, TEXT("oceanSphere"), false);

			if (const TArray<TSharedPtr<FJsonValue>>* Layers =
				ReadArray(*SurfaceObject, TEXT("noise")))
			{
				for (const TSharedPtr<FJsonValue>& Value : *Layers)
				{
					const TSharedPtr<FJsonObject> LayerObject = Value->AsObject();
					if (!LayerObject.IsValid())
					{
						continue;
					}
					FCosmProfileNoiseLayer Layer;
					Layer.Type = ParseNoiseType(ReadString(
						LayerObject, TEXT("type"), TEXT("fbm")));
					Layer.Frequency = FMath::Max(
						ReadNumber(LayerObject, TEXT("frequency"), 2.0), 0.0001);
					Layer.AmplitudeFraction = ReadNumber(
						LayerObject, TEXT("amplitude"), 0.5);
					Layer.Octaves = FMath::Clamp(
						static_cast<int32>(ReadNumber(LayerObject, TEXT("octaves"), 5.0)),
						1, 12);
					Layer.Lacunarity = FMath::Max(
						ReadNumber(LayerObject, TEXT("lacunarity"), 2.0), 1.0);
					Layer.Gain = FMath::Clamp(
						ReadNumber(LayerObject, TEXT("gain"), 0.5), 0.0, 1.0);
					Layer.WarpAmount = FMath::Max(
						ReadNumber(LayerObject, TEXT("warp"), 0.0), 0.0);
					Layer.OffsetFraction = ReadNumber(
						LayerObject, TEXT("offset"), 0.0);
					Layer.SeedOffset = static_cast<int32>(ReadNumber(
						LayerObject, TEXT("seedOffset"), 0.0));
					Profile.Layers.Add(Layer);
				}
			}

			if (const TArray<TSharedPtr<FJsonValue>>* Heights =
				ReadArray(*SurfaceObject, TEXT("heightColors")))
			{
				for (const TSharedPtr<FJsonValue>& Value : *Heights)
				{
					const TSharedPtr<FJsonObject> StopObject = Value->AsObject();
					if (!StopObject.IsValid())
					{
						continue;
					}
					FCosmHeightColorStop Stop;
					Stop.HeightMeters = ReadNumber(
						StopObject, TEXT("height"), 0.0);
					Stop.Color = FLinearColor(ReadColor(
						ReadArray(StopObject, TEXT("color")),
						FColor(120, 140, 100)));
					Profile.HeightColors.Add(Stop);
				}
				Profile.HeightColors.Sort(
					[](const FCosmHeightColorStop& A,
						const FCosmHeightColorStop& B)
					{
						return A.HeightMeters < B.HeightMeters;
					});
			}
		}

		// ---- surface-profile style: one authoritative height field ----
		if (Planet->SurfaceProfile.bEnabled)
		{
			FCosmPlanetSurfaceProfile& Profile = Planet->SurfaceProfile;
			const bool bAirlessStyle =
				Profile.StyleId == FName(TEXT("regolith")) ||
				Profile.StyleId == FName(TEXT("moon")) ||
				Profile.StyleId == FName(TEXT("barren")) ||
				Profile.StyleId == FName(TEXT("airless"));

			if (bAirlessStyle)
			{
				// A regolith/moon profile is dry and airless by definition,
				// regardless of any stale ocean/atmosphere fields in the JSON.
				Planet->bHasOcean = false;
				Planet->OceanFraction = 0.0;
				Planet->Atmosphere.bHasAtmosphere = false;
				Planet->Atmosphere.TopAltitudeMeters = 0.0;
				Planet->Atmosphere.SeaLevelDensity = 0.0;
				Profile.bUseOceanSphere = false;

				if (Profile.Layers.IsEmpty())
				{
					FCosmProfileNoiseLayer& Craters =
						Profile.Layers.AddDefaulted_GetRef();
					Craters.Type = ECosmNoiseType::Crater;
					Craters.Frequency = 3.5;
					Craters.AmplitudeFraction = 0.55;
					Craters.Octaves = 1;

					FCosmProfileNoiseLayer& Fbm =
						Profile.Layers.AddDefaulted_GetRef();
					Fbm.Type = ECosmNoiseType::FBM;
					Fbm.Frequency = 18.0;
					Fbm.AmplitudeFraction = 0.18;
					Fbm.Octaves = 4;
					Fbm.WarpAmount = 0.25;
				}
				if (Profile.HeightColors.IsEmpty())
				{
					auto AddGray = [&Profile](double Height, int32 Value)
					{
						FCosmHeightColorStop& Stop =
							Profile.HeightColors.AddDefaulted_GetRef();
						Stop.HeightMeters = Height;
						Stop.Color = FLinearColor(
							Value / 255.0f, Value / 255.0f,
							(Value + 3) / 255.0f, 1.0f);
					};
					AddGray(-2000.0, 58);
					AddGray(-500.0, 84);
					AddGray(0.0, 104);
					AddGray(800.0, 126);
					AddGray(1800.0, 150);
					AddGray(3000.0, 176);
				}
			}

			if (Profile.Layers.Num() > 0)
			{
				// Keep the legacy Shape stack in lockstep with the profile. The
				// shell, PQS, seamless tile and EVA world all sample one field;
				// style presets can no longer diverge from the profile.
				if (!Planet->Shape)
				{
					Planet->Shape = NewObject<UCosmNoiseStackDef>(Outer);
				}
				Planet->Shape->Layers.Reset();
				const double Relief = FMath::Max(Profile.ReliefMeters, 1.0);
				for (const FCosmProfileNoiseLayer& Src : Profile.Layers)
				{
					FCosmNoiseLayer& Layer =
						Planet->Shape->Layers.AddDefaulted_GetRef();
					Layer.Type = Src.Type;
					Layer.Frequency = FMath::Max(Src.Frequency, 0.0001);
					Layer.Amplitude = Src.AmplitudeFraction * Relief;
					Layer.Octaves = FMath::Clamp(Src.Octaves, 1, 12);
					Layer.Lacunarity = FMath::Max(Src.Lacunarity, 1.0);
					Layer.Gain = FMath::Clamp(Src.Gain, 0.0, 1.0);
					Layer.WarpAmount = FMath::Max(Src.WarpAmount, 0.0);
					Layer.BaseOffset = Src.OffsetFraction * Relief;
					Layer.SeedOffset = Src.SeedOffset;
				}
			}
		}

		const TSharedPtr<FJsonObject>* RenderObject = nullptr;
		if (Object->TryGetObjectField(TEXT("renderTransitions"), RenderObject)
			&& RenderObject && RenderObject->IsValid())
		{
			FCosmLayerTransitionSettings& Trans = Planet->LayerTransitions;
			Trans.ShellPqsFadeStartM = ReadNumber(
				*RenderObject, TEXT("shellPqsFadeStart"), 100000.0);
			Trans.ShellPqsFadeEndM = ReadNumber(
				*RenderObject, TEXT("shellPqsFadeEnd"), 95000.0);
			Trans.ShellPqsBufferM = FMath::Max(ReadNumber(
				*RenderObject, TEXT("shellPqsBuffer"), 10000.0), 0.0);
			Trans.PqsTileFadeStartM = ReadNumber(
				*RenderObject, TEXT("pqsTileFadeStart"), 32000.0);
			Trans.PqsTileFadeEndM = ReadNumber(
				*RenderObject, TEXT("pqsTileFadeEnd"), 28000.0);
		}

		if (Object->HasField(TEXT("generation")))
		{
			const TSharedPtr<FJsonObject>* Generation = nullptr;
			if (!Object->TryGetObjectField(TEXT("generation"), Generation)
				|| ReadNumber(*Generation, TEXT("version"), -1) != FCosmPlanetRecipe::Version
				|| !Planet->SurfaceProfile.bEnabled)
			{
				return nullptr;
			}
			FCosmPlanetRecipe Recipe;
			const FName Style = Planet->SurfaceProfile.StyleId;
			if (Style == TEXT("earthlike") && Planet->bHasOcean) { Recipe.Kind = FCosmPlanetRecipe::EKind::Earth; }
			else if (Style == TEXT("regolith")) { Recipe.Kind = FCosmPlanetRecipe::EKind::Moon; }
			else { return nullptr; }

			for (const auto& Param : FCosmPlanetRecipe::Parameters())
			{
				if (!Param.Supports(Recipe)) { continue; }
				const auto& Json = Param.bPlanetField ? Object : *Generation;
				double& V = Recipe.*Param.Field;
				if (Json->HasField(Param.Key) && (!Json->TryGetNumberField(Param.Key, V)
					|| !FMath::IsFinite(V) || V < Param.Min || V > Param.Max
					|| (Param.Step >= 1.0 && FMath::FloorToDouble(V) != V)))
				{
					return nullptr;
				}
			}
			Recipe.Apply(*Planet);
		}
		OutPlanets.Add(Planet);
		return Planet;
	}
}

bool CosmSystemLoader::LoadSystem(
	UObject* Outer,
	const FString& FilePath,
	TArray<FCosmSystemBodyDef>& OutBodies,
	FName& OutHomeBodyName,
	TArray<TObjectPtr<UPlanetDefinition>>& OutPlanets,
	FString& OutError)
{
	OutBodies.Reset();
	OutPlanets.Reset();
	OutHomeBodyName = NAME_None;
	OutError.Reset();

	if (!Outer)
	{
		OutError = TEXT("no outer object for transient definitions");
		return false;
	}

	FString JsonText;
	if (!FFileHelper::LoadFileToString(JsonText, *FilePath))
	{
		OutError = FString::Printf(TEXT("cannot read %s"), *FilePath);
		return false;
	}

	TSharedPtr<FJsonObject> RootObject;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
	if (!FJsonSerializer::Deserialize(Reader, RootObject) || !RootObject.IsValid())
	{
		OutError = FString::Printf(TEXT("invalid JSON in %s"), *FilePath);
		return false;
	}

	const TArray<TSharedPtr<FJsonValue>>* BodyArray = ReadArray(RootObject, TEXT("bodies"));
	if (!BodyArray || BodyArray->IsEmpty())
	{
		OutError = TEXT("'bodies' array is missing or empty");
		return false;
	}

	TSet<FName> SeenNames;
	for (const TSharedPtr<FJsonValue>& Value : *BodyArray)
	{
		const TSharedPtr<FJsonObject> BodyObject = Value->AsObject();
		if (!BodyObject.IsValid())
		{
			continue;
		}

		FCosmSystemBodyDef Body;
		Body.Name = ParseName(ReadString(BodyObject, TEXT("name"), FString()));
		if (Body.Name.IsNone())
		{
			OutError = TEXT("body without a name");
			return false;
		}
		if (SeenNames.Contains(Body.Name))
		{
			OutError = FString::Printf(TEXT("duplicate body name '%s'"), *Body.Name.ToString());
			return false;
		}
		SeenNames.Add(Body.Name);

		Body.ParentName = ParseName(ReadString(BodyObject, TEXT("parent"), FString()));
		Body.GMOverride = FMath::Max(ReadNumber(BodyObject, TEXT("gm"), 0.0), 0.0);
		Body.SOIRadiusOverrideM = FMath::Max(ReadNumber(BodyObject, TEXT("soiRadius"), 0.0), 0.0);
		Body.MapColor = ReadColor(ReadArray(BodyObject, TEXT("mapColor")), FColor::White);
		Body.VisualRadiusM = FMath::Max(ReadNumber(BodyObject, TEXT("visualRadius"), 0.0), 0.0);
		Body.TemperatureK = FMath::Max(
			ReadNumber(BodyObject, TEXT("temperatureK"), 0.0), 0.0);
		Body.LuminositySolar = FMath::Clamp(
			ReadNumber(BodyObject, TEXT("luminosity"), 1.0), 0.01, 100.0);

		const TSharedPtr<FJsonObject>* OrbitObject = nullptr;
		const bool bHasOrbit = BodyObject->TryGetObjectField(TEXT("orbit"), OrbitObject) && OrbitObject && OrbitObject->IsValid();

		if (bHasOrbit)
		{
			FOrbitalElements& Elements = Body.Elements;
			Elements.SemiMajorAxisM = ReadNumber(*OrbitObject, TEXT("semiMajorAxis"), 1.0e8);
			Elements.Eccentricity = FMath::Clamp(ReadNumber(*OrbitObject, TEXT("eccentricity"), 0.01), 0.0, 0.9);
			Elements.InclinationDeg = ReadNumber(*OrbitObject, TEXT("inclinationDeg"), 0.0);
			Elements.AscendingNodeDeg = ReadNumber(*OrbitObject, TEXT("ascendingNodeDeg"), 0.0);
			Elements.ArgPeriapsisDeg = ReadNumber(*OrbitObject, TEXT("argPeriapsisDeg"), 0.0);
			Elements.MeanAnomalyAtEpoch = FMath::DegreesToRadians(
				ReadNumber(*OrbitObject, TEXT("meanAnomalyDeg"), 0.0));
			Elements.EpochTimeSec = ReadNumber(*OrbitObject, TEXT("epochTimeSec"), 0.0);
		}

		if (!Body.ParentName.IsNone() && !bHasOrbit)
		{
			OutError = FString::Printf(TEXT("body '%s' has a parent but no 'orbit' block"), *Body.Name.ToString());
			return false;
		}
		if (!Body.ParentName.IsNone() && Body.Elements.SemiMajorAxisM <= 0.0)
		{
			OutError = FString::Printf(TEXT("body '%s' has a non-positive semi-major axis"), *Body.Name.ToString());
			return false;
		}

		const TSharedPtr<FJsonObject>* PlanetObject = nullptr;
		if (BodyObject->TryGetObjectField(TEXT("planet"), PlanetObject) && PlanetObject && PlanetObject->IsValid())
		{
			Body.PlanetDefinition = BuildPlanet(Outer, *PlanetObject, OutPlanets);
			if (!Body.PlanetDefinition)
			{
				OutError = FString::Printf(TEXT("Invalid planet or unsupported generation settings for %s"), *Body.Name.ToString());
				return false;
			}
		}

		OutBodies.Add(Body);
	}

	if (OutBodies.IsEmpty())
	{
		OutError = TEXT("no valid bodies");
		return false;
	}

	// ---- hierarchy validation: exactly one root, all parents exist, no cycles ----
	int32 RootCount = 0;
	FName RootName = NAME_None;
	for (const FCosmSystemBodyDef& Body : OutBodies)
	{
		if (Body.ParentName.IsNone())
		{
			++RootCount;
			RootName = Body.Name;
		}
	}

	if (RootCount != 1)
	{
		OutError = FString::Printf(TEXT("expected exactly one root body, found %d"), RootCount);
		return false;
	}

	for (const FCosmSystemBodyDef& Body : OutBodies)
	{
		if (!Body.ParentName.IsNone() && !SeenNames.Contains(Body.ParentName))
		{
			OutError = FString::Printf(TEXT("body '%s' references missing parent '%s'"),
				*Body.Name.ToString(), *Body.ParentName.ToString());
			return false;
		}
	}

	TMap<FName, FName> ParentOf;
	for (const FCosmSystemBodyDef& Body : OutBodies)
	{
		ParentOf.Add(Body.Name, Body.ParentName);
	}

	for (const FCosmSystemBodyDef& Body : OutBodies)
	{
		FName Cursor = Body.ParentName;
		int32 Depth = 0;
		while (!Cursor.IsNone())
		{
			if (++Depth > OutBodies.Num())
			{
				OutError = FString::Printf(TEXT("orbit hierarchy contains a cycle at '%s'"), *Body.Name.ToString());
				return false;
			}
			const FName* Next = ParentOf.Find(Cursor);
			if (!Next)
			{
				break;
			}
			Cursor = *Next;
		}
	}

	// Root must be able to hold the system together (GM from override or a planet definition).
	for (const FCosmSystemBodyDef& Body : OutBodies)
	{
		if (Body.Name == RootName && Body.GMOverride <= 0.0 && !Body.PlanetDefinition)
		{
			OutError = TEXT("root body needs 'gm' (star) or a planet definition");
			return false;
		}
	}

	// ---- home body ----
	FString HomeText;
	if (RootObject->TryGetStringField(TEXT("homeBody"), HomeText))
	{
		OutHomeBodyName = ParseName(HomeText);
	}

	const FCosmSystemBodyDef* HomeBody = nullptr;
	for (const FCosmSystemBodyDef& Body : OutBodies)
	{
		if (Body.Name == OutHomeBodyName && Body.PlanetDefinition)
		{
			HomeBody = &Body;
			break;
		}
	}
	if (!HomeBody)
	{
		for (const FCosmSystemBodyDef& Body : OutBodies)
		{
			if (Body.PlanetDefinition)
			{
				HomeBody = &Body;
				break;
			}
		}
	}
	if (!HomeBody)
	{
		OutError = TEXT("system has no body with a planet definition (nowhere to spawn the player)");
		return false;
	}

	OutHomeBodyName = HomeBody->Name;
	return true;
}
