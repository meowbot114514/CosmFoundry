#include "CosmSpaceSky.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureCube.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "ProceduralMeshComponent.h"

#include "CosmLighting.h"
#include "CosmOriginSubsystem.h"
#include "CosmOrbitSubsystem.h"
#include "CosmPlayerController.h"

namespace
{
	constexpr double DomeLocalRadiusCm = 100.0;
	constexpr double DomeWorldRadiusCm = 5.0e13;

	/** Great-circle plane of the procedural Milky Way. */
	FVector GalacticNormal()
	{
		return FVector(0.32, -0.58, 0.75).GetSafeNormal();
	}

	FVector GalacticAxisA()
	{
		return FVector::CrossProduct(
			GalacticNormal(), FVector::UpVector).GetSafeNormal();
	}

	FVector GalacticAxisB()
	{
		return FVector::CrossProduct(GalacticNormal(), GalacticAxisA());
	}
}

ACosmSpaceSky::ACosmSpaceSky()
{
	PrimaryActorTick.bCanEverTick = true;

	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(
		TEXT("SpaceSkyRoot"));
	SetRootComponent(Root);

	Dome = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("GalaxyDome"));
	Dome->SetupAttachment(Root);
	Dome->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Dome->SetGenerateOverlapEvents(false);
	Dome->SetCastShadow(false);
	Dome->bUseAsyncCooking = false;
	Dome->SetRelativeScale3D(FVector(DomeWorldRadiusCm / DomeLocalRadiusCm));

	GalaxyAmbient = CreateDefaultSubobject<USkyLightComponent>(
		TEXT("GalaxyAmbient"));
	GalaxyAmbient->SetupAttachment(Root);
	GalaxyAmbient->SetMobility(EComponentMobility::Movable);
	GalaxyAmbient->SourceType = ESkyLightSourceType::SLS_CapturedScene;
	GalaxyAmbient->bRealTimeCapture = false;
	GalaxyAmbient->bLowerHemisphereIsBlack = false;
	GalaxyAmbient->SetIntensity(0.10f);
	GalaxyAmbient->SetLightColor(FLinearColor(0.62f, 0.72f, 1.0f));
	GalaxyAmbient->SetCastShadows(false);
}

FVector ACosmSpaceSky::GetGalacticCoreDirection()
{
	// Sit inside the band plane, between the two in-plane basis vectors.
	return (GalacticAxisA() * 0.82 + GalacticAxisB() * 0.57).GetSafeNormal();
}

FVector ACosmSpaceSky::GetGalacticPlaneNormal()
{
	return GalacticNormal();
}

void ACosmSpaceSky::InitializeSky(const FLinearColor& InStarTint)
{
	if (bSkyInitialized)
	{
		return;
	}
	bSkyInitialized = true;

	const double StartSec = FPlatformTime::Seconds();
	BuildDome();
	// Unlit opaque emissive material: emits the texture and writes far depth,
	// so nearby planets/stars simply draw over the galaxy.
	GalaxyTexture = GenerateGalaxyTexture(4096, 2048);
	if (!GalaxyTexture)
	{
		UE_LOG(LogTemp, Warning, TEXT("CosmSky: galaxy texture generation failed"));
	}
	ApplyDomeMaterial(InStarTint);

	// Galaxy ambient: a small blurred cubemap generated from the same band /
	// nebula function. A specified cubemap avoids a scene capture every time
	// the camera moves and gives the night side a directional starlight tint.
	GalaxyCube = GenerateGalaxyCubemap(64);
	if (GalaxyCube && GalaxyAmbient)
	{
		GalaxyAmbient->SourceType = ESkyLightSourceType::SLS_SpecifiedCubemap;
		GalaxyAmbient->bRealTimeCapture = false;
		GalaxyAmbient->Cubemap = GalaxyCube;
		GalaxyAmbient->SetIntensity(1.0f);
		GalaxyAmbient->MarkRenderStateDirty();
		GalaxyAmbient->RecaptureSky();
	}

	UE_LOG(LogTemp, Display,
		TEXT("CosmSky: galaxy dome ready in %.2f s (tex=%s, cube=%s)"),
		FPlatformTime::Seconds() - StartSec,
		GalaxyTexture ? *GalaxyTexture->GetName() : TEXT("none"),
		GalaxyCube ? *GalaxyCube->GetName() : TEXT("none"));
}

void ACosmSpaceSky::BuildDome()
{
	constexpr int32 LonSegments = 64;
	constexpr int32 LatSegments = 32;

	TArray<FVector> Vertices;
	TArray<FVector> Normals;
	TArray<FVector2D> UVs;
	TArray<int32> Triangles;
	Vertices.Reserve((LonSegments + 1) * (LatSegments + 1));
	Normals.Reserve(Vertices.Max());
	UVs.Reserve(Vertices.Max());

	for (int32 Lat = 0; Lat <= LatSegments; ++Lat)
	{
		const double V = static_cast<double>(Lat) / LatSegments;
		const double Phi = (0.5 - V) * UE_DOUBLE_PI;   // +pi/2 north
		const double SinPhi = FMath::Sin(Phi);
		const double CosPhi = FMath::Cos(Phi);
		for (int32 Lon = 0; Lon <= LonSegments; ++Lon)
		{
			const double U = static_cast<double>(Lon) / LonSegments;
			const double Theta = (U - 0.5) * 2.0 * UE_DOUBLE_PI;
			const FVector Dir(
				CosPhi * FMath::Cos(Theta),
				CosPhi * FMath::Sin(Theta),
				SinPhi);
			Vertices.Add(Dir * DomeLocalRadiusCm);
			// Viewing from inside: the visible face normal points inward.
			Normals.Add(-Dir);
			UVs.Add(FVector2D(U, V));
		}
	}

	auto Index = [LonSegments](int32 Lon, int32 Lat)
	{
		return Lat * (LonSegments + 1) + Lon;
	};

	for (int32 Lat = 0; Lat < LatSegments; ++Lat)
	{
		for (int32 Lon = 0; Lon < LonSegments; ++Lon)
		{
			const int32 A = Index(Lon, Lat);
			const int32 B = Index(Lon + 1, Lat);
			const int32 C = Index(Lon + 1, Lat + 1);
			const int32 D = Index(Lon, Lat + 1);

			// Single winding: the dome material is two-sided and additive, so a
			// reversed copy would add the galaxy twice.
			Triangles.Add(A); Triangles.Add(B); Triangles.Add(C);
			Triangles.Add(A); Triangles.Add(C); Triangles.Add(D);
		}
	}

	Dome->CreateMeshSection_LinearColor(
		0, Vertices, Triangles, Normals, UVs,
		TArray<FLinearColor>(), TArray<FProcMeshTangent>(), false);
	Dome->SetVisibility(true, true);
}

FLinearColor ACosmSpaceSky::EvaluateGalaxyColor(const FVector& Dir) const
{
	const FVector N = GalacticNormal();
	const FVector AxisA = GalacticAxisA();
	const FVector AxisB = GalacticAxisB();
	const FVector Core = GetGalacticCoreDirection();
	const FLinearColor BaseColor(0.0009f, 0.0012f, 0.0028f, 1.0f);
	const FLinearColor Warm(1.0f, 0.86f, 0.63f, 1.0f);
	const FLinearColor Cool(0.52f, 0.63f, 0.94f, 1.0f);

	static const FVector NebulaDirs[4] = {
		(Core * 0.55 + AxisA * 0.80 + N * 0.10).GetSafeNormal(),
		(Core * 0.75 - AxisB * 0.55 - N * 0.08).GetSafeNormal(),
		(-Core * 0.30 + AxisB * 0.93 + N * 0.05).GetSafeNormal(),
		(Core * 0.20 - AxisA * 0.95 - N * 0.12).GetSafeNormal(),
	};
	static const FLinearColor NebulaColors[4] = {
		FLinearColor(0.22f, 0.62f, 0.72f, 1.0f),
		FLinearColor(0.72f, 0.34f, 0.52f, 1.0f),
		FLinearColor(0.78f, 0.55f, 0.26f, 1.0f),
		FLinearColor(0.34f, 0.44f, 0.86f, 1.0f)
	};
	static const float NebulaWidth[4] = { 0.10f, 0.075f, 0.13f, 0.09f };

	FLinearColor Color = BaseColor;
	const double BandDist = FMath::Abs(FVector::DotProduct(Dir, N));
	if (BandDist >= 0.55)
	{
		return Color;
	}

	const double CoreBand = FMath::Exp(
		-(BandDist / 0.105) * (BandDist / 0.105));
	const double HaloBand = FMath::Exp(
		-(BandDist / 0.30) * (BandDist / 0.30));

	const double N1 = 0.5 + 0.5 * FMath::PerlinNoise3D(
		Dir * 3.2 + FVector(11.3, -4.7, 7.9));
	const double N2 = 0.5 + 0.5 * FMath::PerlinNoise3D(
		Dir * 8.5 + FVector(-3.1, 9.4, 2.2));
	const double N3 = 0.5 + 0.5 * FMath::PerlinNoise3D(
		Dir * 17.0 + FVector(5.5, 1.3, -8.8));

	double Band = HaloBand * 0.060
		+ CoreBand * (0.075 + 0.16 * N1) * (0.55 + 0.45 * N2);

	// Dark dust lanes cut through the bright Galactic core.
	double Dust = FMath::Clamp((N3 - 0.52) / 0.28, 0.0, 1.0);
	Dust = Dust * Dust * (3.0 - 2.0 * Dust);
	Band *= 1.0 - 0.55 * Dust * CoreBand;

	const double ToCore = FMath::Max(0.0, FVector::DotProduct(Dir, Core));
	const double Bulge = FMath::Pow(ToCore, 900.0) * 0.22;
	Band += Bulge;

	const double WarmMix = FMath::Clamp(
		CoreBand * 0.55 + Bulge * 2.0, 0.0, 1.0);
	const FLinearColor BandColor = FMath::Lerp(Cool, Warm, WarmMix);
	Color += BandColor * static_cast<float>(Band * 0.75);

	// Soft emission nebulae along the band.
	for (int32 Blob = 0; Blob < 4; ++Blob)
	{
		const double CosAngle = FMath::Clamp(
			FVector::DotProduct(Dir, NebulaDirs[Blob]), -1.0, 1.0);
		const double Angle = FMath::Acos(CosAngle);
		const double W = NebulaWidth[Blob];
		const double Glow = FMath::Exp(-(Angle * Angle) / (2.0 * W * W));
		Color += NebulaColors[Blob] * static_cast<float>(Glow * 0.050);
	}
	return Color;
}

UTexture2D* ACosmSpaceSky::GenerateGalaxyTexture(int32 Width, int32 Height) const
{
	if (Width < 64 || Height < 32)
	{
		return nullptr;
	}

	TArray<FLinearColor> Pixels;
	Pixels.SetNumUninitialized(Width * Height);

	const FVector N = GalacticNormal();
	const FVector AxisA = GalacticAxisA();
	const FVector AxisB = GalacticAxisB();

	for (int32 Y = 0; Y < Height; ++Y)
	{
		const double V = (Y + 0.5) / Height;
		const double Phi = (0.5 - V) * UE_DOUBLE_PI;
		const double SinPhi = FMath::Sin(Phi);
		const double CosPhi = FMath::Cos(Phi);
		for (int32 X = 0; X < Width; ++X)
		{
			const double U = (X + 0.5) / Width;
			const double Theta = (U - 0.5) * 2.0 * UE_DOUBLE_PI;
			const FVector Dir(
				CosPhi * FMath::Cos(Theta),
				CosPhi * FMath::Sin(Theta),
				SinPhi);

			Pixels[Y * Width + X] = EvaluateGalaxyColor(Dir);
		}
	}

	// ------------------------------------------------------------------
	// Stars. Uniform field + a dense band population + a handful of bright
	// navigation stars with a subtle cross glare.
	// ------------------------------------------------------------------
	FRandomStream Rng(0x5EEDC05);
	auto SplatStar = [&](const FVector& Dir, float Brightness,
		float SigmaPx, const FLinearColor& Tint, bool bCross)
	{
		const double U = FMath::Atan2(Dir.Y, Dir.X) / (2.0 * UE_DOUBLE_PI) + 0.5;
		const double V = FMath::Acos(FMath::Clamp(Dir.Z, -1.0, 1.0)) / UE_DOUBLE_PI;
		const double PX = U * Width - 0.5;
		const double PY = V * Height - 0.5;
		const int32 R = FMath::CeilToInt(SigmaPx * 2.6);
		// One texture pixel spans less world angle in longitude near the poles
		// (by cos(latitude)). Widen the splat horizontally by 1/cos(latitude)
		// so a star keeps a round angular shape in the sky. Cap the stretch so
		// the exact pole does not produce enormous splats.
		const double CosLat = FMath::Sqrt(FMath::Max(0.0, 1.0 - Dir.Z * Dir.Z));
		const float SigmaX = FMath::Clamp(
			SigmaPx / FMath::Max(static_cast<float>(CosLat), 0.16f),
			SigmaPx, SigmaPx * 6.0f);
		const float Inv2S2X = 1.0f / (2.0f * SigmaX * SigmaX);
		const float Inv2S2Y = 1.0f / (2.0f * SigmaPx * SigmaPx);
		for (int32 DY = -R; DY <= R; ++DY)
		{
			const int32 IY = FMath::RoundToInt(PY) + DY;
			if (IY < 0 || IY >= Height)
			{
				continue;
			}
			for (int32 DX = -R; DX <= R; ++DX)
			{
				int32 IX = FMath::RoundToInt(PX) + DX;
				IX %= Width;
				if (IX < 0)
				{
					IX += Width;
				}
				const float DXf = static_cast<float>(DX);
				const float DYf = static_cast<float>(DY);
				float W = FMath::Exp(-(DXf * DXf * Inv2S2X
					+ DYf * DYf * Inv2S2Y));
				if (bCross)
				{
					const float RayH = FMath::Exp(-FMath::Abs(static_cast<float>(DY)) * 1.8f)
						* FMath::Exp(-FMath::Abs(static_cast<float>(DX)) * 0.24f);
					const float RayV = FMath::Exp(-FMath::Abs(static_cast<float>(DX)) * 1.8f)
						* FMath::Exp(-FMath::Abs(static_cast<float>(DY)) * 0.24f);
					W = FMath::Max(W, (RayH + RayV) * 0.28f);
				}
				Pixels[IY * Width + IX] += Tint * (Brightness * W);
			}
		}
	};

	auto StarTint = [&Rng]()
	{
		const float T = FMath::Pow(Rng.FRand(), 0.7f);
		FLinearColor C = FMath::Lerp(
			FLinearColor(1.0f, 0.63f, 0.40f, 1.0f),
			FLinearColor(0.70f, 0.83f, 1.0f, 1.0f), T);
		if (Rng.FRand() < 0.45f)
		{
			C = FMath::Lerp(C, FLinearColor::White, 0.55f);
		}
		return C;
	};

	const int32 UniformStars = 9000;
	for (int32 I = 0; I < UniformStars; ++I)
	{
		const double Z = Rng.FRandRange(-1.0, 1.0);
		const double Angle = Rng.FRandRange(0.0, 2.0 * UE_DOUBLE_PI);
		const double R = FMath::Sqrt(FMath::Max(0.0, 1.0 - Z * Z));
		const FVector Dir(R * FMath::Cos(Angle), R * FMath::Sin(Angle), Z);
		const float Mag = FMath::Pow(Rng.FRand(), 3.2f);
		const float Brightness = 0.030f + 0.18f * Mag;
		SplatStar(Dir, Brightness, 0.55f + 0.55f * Rng.FRand(),
			StarTint(), false);
	}

	const int32 BandStars = 10000;
	for (int32 I = 0; I < BandStars; ++I)
	{
		const double Along = Rng.FRandRange(0.0, 2.0 * UE_DOUBLE_PI);
		const double Lat = (Rng.FRand() + Rng.FRand() + Rng.FRand()
			+ Rng.FRand() - 2.0) * 0.10;
		const FVector Dir = (AxisA * FMath::Cos(Along)
			+ AxisB * FMath::Sin(Along)) * FMath::Cos(Lat)
			+ N * FMath::Sin(Lat);
		const float Mag = FMath::Pow(Rng.FRand(), 3.6f);
		SplatStar(Dir.GetSafeNormal(), 0.018f + 0.12f * Mag,
			0.50f + 0.50f * Rng.FRand(), StarTint(), false);
	}

	const int32 BrightStars = 45;
	for (int32 I = 0; I < BrightStars; ++I)
	{
		FVector Dir;
		if (I < 30)
		{
			const double Along = Rng.FRandRange(0.0, 2.0 * UE_DOUBLE_PI);
			const double Lat = (Rng.FRand() + Rng.FRand() - 1.0) * 0.12;
			Dir = (AxisA * FMath::Cos(Along) + AxisB * FMath::Sin(Along))
				* FMath::Cos(Lat) + N * FMath::Sin(Lat);
			Dir.Normalize();
		}
		else
		{
			const double Z = Rng.FRandRange(-1.0, 1.0);
			const double Angle = Rng.FRandRange(0.0, 2.0 * UE_DOUBLE_PI);
			const double R = FMath::Sqrt(FMath::Max(0.0, 1.0 - Z * Z));
			Dir = FVector(R * FMath::Cos(Angle), R * FMath::Sin(Angle), Z);
		}
		const float Brightness = 0.25f + 0.55f * Rng.FRand();
		SplatStar(Dir, Brightness, 0.8f + 0.9f * Rng.FRand(),
			StarTint(), false);
	}

	// A few navigation-grade stars with a restrained diffraction cross.
	for (int32 I = 0; I < 6; ++I)
	{
		const double Z = Rng.FRandRange(-0.95, 0.95);
		const double Angle = Rng.FRandRange(0.0, 2.0 * UE_DOUBLE_PI);
		const double R = FMath::Sqrt(FMath::Max(0.0, 1.0 - Z * Z));
		const FVector Dir(R * FMath::Cos(Angle), R * FMath::Sin(Angle), Z);
		SplatStar(Dir, 0.6f + 0.5f * Rng.FRand(), 1.4f + 0.7f * Rng.FRand(),
			StarTint(), true);
	}

	UTexture2D* Texture = UTexture2D::CreateTransient(
		Width, Height, PF_B8G8R8A8);
	if (!Texture)
	{
		return nullptr;
	}
	Texture->SRGB = true;
	Texture->Filter = TF_Bilinear;
	Texture->AddressX = TA_Wrap;
	Texture->AddressY = TA_Clamp;
	Texture->LODGroup = TEXTUREGROUP_Skybox;
	Texture->NeverStream = true;
	Texture->VirtualTextureStreaming = false;

	FTexture2DMipMap& Mip = Texture->GetPlatformData()->Mips[0];
	void* Dest = Mip.BulkData.Lock(LOCK_READ_WRITE);
	uint8* Bytes = static_cast<uint8*>(Dest);
	for (int32 I = 0; I < Pixels.Num(); ++I)
	{
		const FColor C = Pixels[I].ToFColor(true);
		Bytes[I * 4 + 0] = C.B;
		Bytes[I * 4 + 1] = C.G;
		Bytes[I * 4 + 2] = C.R;
		Bytes[I * 4 + 3] = 255;
	}
	Mip.BulkData.Unlock();
	Texture->UpdateResource();

	UE_LOG(LogTemp, Display,
		TEXT("CosmSky: generated %dx%d galaxy texture (%d stars)"),
		Width, Height, UniformStars + BandStars + BrightStars + 6);
	return Texture;
}

UTextureCube* ACosmSpaceSky::GenerateGalaxyCubemap(int32 FaceSize) const
{
	if (FaceSize < 8)
	{
		return nullptr;
	}

	UTextureCube* Cube = UTextureCube::CreateTransient(
		FaceSize, FaceSize, PF_B8G8R8A8);
	if (!Cube)
	{
		return nullptr;
	}
	Cube->SRGB = true;
	Cube->Filter = TF_Bilinear;
	Cube->LODGroup = TEXTUREGROUP_Skybox;
	Cube->NeverStream = true;

	FTexture2DMipMap& Mip = Cube->GetPlatformData()->Mips[0];
	void* Dest = Mip.BulkData.Lock(LOCK_READ_WRITE);
	uint8* Bytes = static_cast<uint8*>(Dest);
	int32 Offset = 0;
	for (int32 Face = 0; Face < 6; ++Face)
	{
		for (int32 Y = 0; Y < FaceSize; ++Y)
		{
			const float V = 2.0f * (Y + 0.5f) / FaceSize - 1.0f;
			for (int32 X = 0; X < FaceSize; ++X)
			{
				const float U = 2.0f * (X + 0.5f) / FaceSize - 1.0f;
				FVector Dir;
				switch (Face)
				{
				case 0: Dir = FVector(1.0, -V, -U); break;   // +X
				case 1: Dir = FVector(-1.0, -V, U); break;   // -X
				case 2: Dir = FVector(U, 1.0, V); break;     // +Y
				case 3: Dir = FVector(U, -1.0, -V); break;   // -Y
				case 4: Dir = FVector(U, -V, 1.0); break;    // +Z
				default: Dir = FVector(-U, -V, -1.0); break; // -Z
				}
				Dir.Normalize();

				// Average in a tiny amount of starlight so the ambient has a
				// faint neutral floor instead of only the band.
				FLinearColor Color = EvaluateGalaxyColor(Dir);
				Color += FLinearColor(0.006f, 0.007f, 0.010f, 0.0f);
				Color.A = 1.0f;
				const FColor C = Color.ToFColor(true);
				Bytes[Offset + 0] = C.B;
				Bytes[Offset + 1] = C.G;
				Bytes[Offset + 2] = C.R;
				Bytes[Offset + 3] = 255;
				Offset += 4;
			}
		}
	}
	Mip.BulkData.Unlock();
	Cube->UpdateResource();

	UE_LOG(LogTemp, Display,
		TEXT("CosmSky: generated %dx%d galaxy cubemap for ambient light"),
		FaceSize, FaceSize);
	return Cube;
}

void ACosmSpaceSky::ApplyDomeMaterial(const FLinearColor& StarTint)
{
	(void)StarTint;

	// Project additive unlit dome: black contributes nothing, so Brightness can
	// fade the galaxy smoothly from invisible inside the atmosphere to full
	// deep space without popping an opaque dome over the SkyAtmosphere sky.
	UMaterialInterface* Base = LoadObject<UMaterialInterface>(
		nullptr,
		TEXT("/Game/Cosm/Materials/Sky/M_Cosm_GalaxyDome.M_Cosm_GalaxyDome"));
	const bool bProjectDome = Base != nullptr;
	if (!Base)
	{
		// Fallback: opaque engine emissive dome (binary visibility).
		Base = LoadObject<UMaterialInterface>(
			nullptr,
			TEXT("/Engine/EngineMaterials/EmissiveTexturedMaterial.EmissiveTexturedMaterial"));
	}
	if (!Base)
	{
		UE_LOG(LogTemp, Warning, TEXT("CosmSky: sky dome material not found"));
		return;
	}

	DomeMID = UMaterialInstanceDynamic::Create(Base, this);
	if (!DomeMID)
	{
		return;
	}
	Dome->SetMaterial(0, DomeMID);

	if (GalaxyTexture)
	{
		DomeMID->SetTextureParameterValue(TEXT("Texture"), GalaxyTexture);
		UE_LOG(LogTemp, Display, TEXT("CosmSky: galaxy texture applied (%dx%d)"),
			GalaxyTexture->GetSizeX(), GalaxyTexture->GetSizeY());
	}
	bHasBrightnessParam = bProjectDome;
	if (bHasBrightnessParam)
	{
		DomeMID->SetScalarParameterValue(TEXT("Brightness"), 0.0f);
		LastDomeBrightness = 0.0f;
	}
	Dome->SetVisibility(false, true);
	bDomeVisible = false;
}

void ACosmSpaceSky::SetMapDimmed(bool bDimmed)
{
	bMapDimmed = bDimmed;
}

void ACosmSpaceSky::UpdateAtmosphereVisibility()
{
	// 1 = clear view of space, 0 = fully inside the atmosphere column.
	float SpaceVisibility = 1.0f;
	// 1 = local night, 0 = local day. Only used inside an atmosphere.
	float NightFactor = 0.0f;
	bool bInAtmosphere = false;

	UWorld* World = GetWorld();
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	APlayerCameraManager* Camera = PC ? PC->PlayerCameraManager : nullptr;
	if (Camera && !bMapDimmed)
	{
		UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
		UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
		if (Origin && Orbit)
		{
			const FVector UniM = Origin->ToUniverseM(Camera->GetCameraLocation());
			const FCosmBodyHandle Soi = Orbit->FindSOIBody(UniM);
			FCosmBodyInfo Info;
			if (Orbit->GetBodyInfo(Soi, Info)
				&& Info.bHasSurface && Info.AtmosphereTopM > 0.0)
			{
				const double AltM = (UniM - Info.UniPosM).Size() - Info.SurfaceRadiusM;
				SpaceVisibility = static_cast<float>(CosmLighting::AtmosphereSpaceVisibility(
					AltM, Info.AtmosphereTopM));
				bInAtmosphere = SpaceVisibility < 0.999f;
				if (bInAtmosphere)
				{
					FVector StarUniM;
					if (Orbit->GetBodyPosition(Orbit->GetRootBodyHandle(), StarUniM))
					{
						const FVector Up = (UniM - Info.UniPosM).GetSafeNormal();
						const FVector SunDir = (StarUniM - Info.UniPosM).GetSafeNormal();
						// Same twilight curve the lighting rig uses for exposure.
						NightFactor = static_cast<float>(CosmLighting::NightFactorFromSunElevationSin(
							FVector::DotProduct(Up, SunDir)));
					}
				}
			}
		}
	}

	// Fade the galaxy in smoothly with the atmospheric column (AtmosphereSpaceVisibility:
	// 90 -> 190 km) and with local nightfall inside the atmosphere. The old
	// binary visibility toggle at SpaceVisibility > 0.02 (~92 km) popped an
	// opaque dome over the sky atmosphere in one frame, which read as both the
	// galaxy and the atmospheric scattering changing abruptly around 100 km.
	const float NightGalaxy = FMath::SmoothStep(0.35f, 0.85f, NightFactor);
	const float DomeBrightness = bMapDimmed ? 0.0f
		: FMath::Clamp(FMath::Max(SpaceVisibility, NightGalaxy), 0.0f, 1.0f);
	AtmosphereOpacity = SpaceVisibility;
	BrightnessScale = DomeBrightness;

	bool bWantVisible = false;
	if (bHasBrightnessParam)
	{
		if (DomeMID && !FMath::IsNearlyEqual(LastDomeBrightness, DomeBrightness, 0.001f))
		{
			LastDomeBrightness = DomeBrightness;
			DomeMID->SetScalarParameterValue(TEXT("Brightness"), DomeBrightness);
		}
		bWantVisible = DomeBrightness > 0.002f;
	}
	else
	{
		// Fallback opaque dome cannot fade: keep its legacy thresholds.
		bWantVisible = !bMapDimmed
			&& (SpaceVisibility > 0.02f ? true : (bInAtmosphere && NightFactor > 0.35f));
	}
	if (bWantVisible != bDomeVisible || !bSkyInitialized)
	{
		bDomeVisible = bWantVisible;
		Dome->SetVisibility(bWantVisible, true);
		UE_LOG(LogTemp, Verbose,
			TEXT("CosmSky: dome visible=%d space=%.2f night=%.2f brightness=%.3f"),
			bWantVisible ? 1 : 0, SpaceVisibility, NightFactor, DomeBrightness);
	}

	// Galaxy cubemap ambient is for deep space. Inside an atmosphere the
	// local SkyAtmosphere/SkyLight owns ambient light; leaving the galaxy
	// skylight at full strength during a night landing lit the whole terrain
	// with a constant "day" ambient.
	if (GalaxyAmbient)
	{
		// Fade with the atmospheric column; a hard 1.0 -> 0.02 switch at the
		// atmosphere boundary made terrain brightness pulse during re-entry
		// when altitude jittered around the threshold.
		const float TargetIntensity = FMath::Lerp(
			0.02f, 1.0f,
			FMath::SmoothStep(0.32f, 0.78f, SpaceVisibility));
		if (!FMath::IsNearlyEqual(
			TargetIntensity, LastGalaxyAmbientIntensity, 0.001f))
		{
			LastGalaxyAmbientIntensity = TargetIntensity;
			GalaxyAmbient->SetIntensity(TargetIntensity);
		}
	}
}
void ACosmSpaceSky::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	APlayerController* PC = World->GetFirstPlayerController();
	APlayerCameraManager* Camera = PC ? PC->PlayerCameraManager : nullptr;
	if (Camera)
	{
		// Keep the dome centred on the viewer; its world rotation stays fixed,
		// so the galaxy behaves like a sky fixed in inertial space.
		SetActorLocation(Camera->GetCameraLocation());
	}

	const bool bMapMode = PC
		? (Cast<ACosmPlayerController>(PC) && Cast<ACosmPlayerController>(PC)->IsMapMode())
		: false;
	if (bMapMode != bMapDimmed)
	{
		bMapDimmed = bMapMode;
	}

	UpdateAtmosphereVisibility();
}
