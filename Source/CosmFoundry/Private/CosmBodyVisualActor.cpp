#include "CosmBodyVisualActor.h"

#include "Components/SceneComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "ProceduralMeshComponent.h"

#include "CosmLighting.h"
#include "CosmOriginSubsystem.h"
#include "CosmOrbitSubsystem.h"
#include "CosmPlanetVisual.h"

ACosmBodyVisualActor::ACosmBodyVisualActor()
{
	PrimaryActorTick.bCanEverTick = true;

	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	Sphere = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Sphere"));
	Sphere->SetupAttachment(Root);
	Sphere->SetMobility(EComponentMobility::Movable);
	Sphere->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Sphere->SetGenerateOverlapEvents(false);
	Sphere->SetCastShadow(false);
	Sphere->SetReceivesDecals(false);

	SetActorEnableCollision(false);
}

void ACosmBodyVisualActor::InitVisual(
	const FCosmBodyHandle& InBodyHandle,
	double InRadiusM,
	const FColor& InColor,
	float InBrightness,
	bool bInIsStar)
{
	BodyHandle = InBodyHandle;
	VisualRadiusM = FMath::Max(InRadiusM, 1.0);
	Color = InColor;
	Brightness = FMath::Max(InBrightness, 0.0f);
	bIsStar = bInIsStar;

	if (!Sphere)
	{
		return;
	}

	// Small unit sphere (local radius 50 cm); actor scale inflates it to the
	// requested physical radius. 32x16 is plenty at interplanetary distances.
	constexpr int32 Lon = 32;
	constexpr int32 Lat = 16;
	constexpr double R = 50.0;
	const double TwoPiLocal = 2.0 * UE_DOUBLE_PI;
	const double PiLocal = UE_DOUBLE_PI;

	TArray<FVector> Vertices;
	TArray<FVector> Normals;
	TArray<FVector2D> UVs;
	TArray<FLinearColor> Colors;
	TArray<int32> Triangles;

	const FLinearColor VertexColor = FLinearColor(Color) * Brightness;

	for (int32 IY = 0; IY <= Lat; ++IY)
	{
		const double V = static_cast<double>(IY) / Lat;
		const double Phi = PiLocal * (V - 0.5);
		for (int32 IX = 0; IX <= Lon; ++IX)
		{
			const double U = static_cast<double>(IX) / Lon;
			const double Theta = TwoPiLocal * U;
			const FVector Dir(
				FMath::Cos(Phi) * FMath::Cos(Theta),
				FMath::Cos(Phi) * FMath::Sin(Theta),
				FMath::Sin(Phi));

			Vertices.Add(Dir * R);
			Normals.Add(Dir);
			UVs.Add(FVector2D(U, V));
			Colors.Add(VertexColor);
		}
	}

	for (int32 IY = 0; IY < Lat; ++IY)
	{
		for (int32 IX = 0; IX < Lon; ++IX)
		{
			const int32 I0 = IY * (Lon + 1) + IX;
			const int32 I1 = I0 + 1;
			const int32 I2 = I0 + (Lon + 1);
			const int32 I3 = I2 + 1;

			auto PushTri = [&Vertices, &Triangles](int32 A, int32 B, int32 C)
			{
				const FVector E1 = Vertices[B] - Vertices[A];
				const FVector E2 = Vertices[C] - Vertices[A];
				const FVector N = FVector::CrossProduct(E1, E2);
				if (FVector::DotProduct(N, Vertices[A].GetSafeNormal()) < 0.0)
				{
					Swap(B, C);
				}
				Triangles.Add(A);
				Triangles.Add(B);
				Triangles.Add(C);
			};

			PushTri(I0, I1, I2);
			PushTri(I1, I3, I2);
		}
	}

	Sphere->CreateMeshSection_LinearColor(0, Vertices, Triangles, Normals, UVs, Colors,
		TArray<FProcMeshTangent>(), false);

	if (bIsStar)
	{
		// Procedural photosphere: granulation, bright faculae and dark spots.
		StarTexture = CreateStarSurfaceTexture(1024, 512);
		UMaterialInterface* StarBase = LoadObject<UMaterialInterface>(
			nullptr,
			TEXT("/Game/Cosm/Materials/Sky/M_Cosm_StarPhotosphere.M_Cosm_StarPhotosphere"));
		const bool bHdrStar = StarBase != nullptr;
		if (!StarBase)
		{
			StarBase = LoadObject<UMaterialInterface>(
				nullptr,
				TEXT("/Engine/EngineMaterials/EmissiveTexturedMaterial.EmissiveTexturedMaterial"));
		}
		if (StarBase && StarTexture)
		{
			StarMaterial = UMaterialInstanceDynamic::Create(StarBase, this);
			StarMaterial->SetTextureParameterValue(TEXT("Texture"), StarTexture);
			if (bHdrStar)
			{
				StarMaterial->SetVectorParameterValue(
					TEXT("Tint"), FLinearColor(1.0f, 0.94f, 0.84f, 1.0f));
				StarMaterial->SetScalarParameterValue(TEXT("Intensity"), 8.0f);
			}
			Sphere->SetMaterial(0, StarMaterial);
		}
		else if (UMaterialInterface* Material =
			CosmPlanetVisual::ResolveUnlitVertexColorMaterial())
		{
			Sphere->SetMaterial(0, Material);
		}
		// Start at an arbitrary longitude; the spin then exposes new features.
		SetActorRotation(FRotator(
			0.0, static_cast<float>(FMath::FRandRange(0.0, 360.0)), 0.0));
	}
	else if (UMaterialInterface* Material = CosmPlanetVisual::ResolveUnlitVertexColorMaterial())
	{
		Sphere->SetMaterial(0, Material);
	}

	// Local sphere radius is 50 cm, so world radius (cm) = 50 * scale.
	SetActorScale3D(FVector(VisualRadiusM * 2.0));
	UpdateLocation();
}

UTexture2D* ACosmBodyVisualActor::CreateStarSurfaceTexture(
	int32 Width, int32 Height) const
{
	UTexture2D* Texture = UTexture2D::CreateTransient(
		Width, Height, PF_B8G8R8A8);
	if (!Texture)
	{
		return nullptr;
	}
	Texture->SRGB = true;
	Texture->Filter = TF_Bilinear;
	Texture->LODGroup = TEXTUREGROUP_Skybox;
	Texture->NeverStream = true;

	const FLinearColor Hot(1.0f, 0.93f, 0.78f, 1.0f);
	// Pull the photosphere colour toward the white-hot sun core that the
	// atmosphere sun disk renders; the HDR material turns this into a glowing
	// disk instead of a saturated orange dot.
	const FLinearColor BaseColor = FMath::Lerp(
		FLinearColor::FromSRGBColor(Color), Hot, 0.55f) * FMath::Max(Brightness, 1.0f);
	FTexture2DMipMap& Mip = Texture->GetPlatformData()->Mips[0];
	void* Dest = Mip.BulkData.Lock(LOCK_READ_WRITE);
	uint8* Bytes = static_cast<uint8*>(Dest);
	for (int32 Y = 0; Y < Height; ++Y)
	{
		const double V = (Y + 0.5) / Height;
		const double Phi = (0.5 - V) * UE_DOUBLE_PI;
		const double CosPhi = FMath::Cos(Phi);
		const double SinPhi = FMath::Sin(Phi);
		for (int32 X = 0; X < Width; ++X)
		{
			const double U = (X + 0.5) / Width;
			const double Theta = (U - 0.5) * 2.0 * UE_DOUBLE_PI;
			const FVector Dir(
				CosPhi * FMath::Cos(Theta),
				CosPhi * FMath::Sin(Theta),
				SinPhi);

			const double Granule = 0.5 + 0.5 * FMath::PerlinNoise3D(
				Dir * 5.0 + FVector(3.1, -7.4, 2.2));
			const double Fine = 0.5 + 0.5 * FMath::PerlinNoise3D(
				Dir * 18.0 + FVector(-4.0, 2.5, 8.1));
			const double SpotNoise = 0.5 + 0.5 * FMath::PerlinNoise3D(
				Dir * 2.6 + FVector(9.5, 1.7, -3.3));
			double Spot = FMath::Clamp((SpotNoise - 0.58) / 0.18, 0.0, 1.0);
			Spot = Spot * Spot * (3.0 - 2.0 * Spot);

			const double Lum = (0.60 + 0.55 * Granule + 0.22 * Fine)
				* (1.0 - 0.55 * Spot);
			FLinearColor C = BaseColor * static_cast<float>(Lum);
			// Faculae: hot bright filaments between granules.
			const float Facula = static_cast<float>(
				FMath::Clamp((Fine - 0.72) * 3.0, 0.0, 1.0) * (1.0 - Spot) * 0.35);
			C = FMath::Lerp(C, Hot * static_cast<float>(Lum * 1.25f), Facula);
			C.A = 1.0f;

			const FColor Out = C.ToFColor(true);
			const int32 Index = (Y * Width + X) * 4;
			Bytes[Index + 0] = Out.B;
			Bytes[Index + 1] = Out.G;
			Bytes[Index + 2] = Out.R;
			Bytes[Index + 3] = 255;
		}
	}
	Mip.BulkData.Unlock();
	Texture->UpdateResource();
	return Texture;
}

void ACosmBodyVisualActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bIsStar)
	{
		AddActorLocalRotation(FRotator(
			0.0, StarRotationDegPerSec * DeltaSeconds, 0.0));
	}
	UpdateLocation();
}

void ACosmBodyVisualActor::UpdateLocation()
{
	if (!BodyHandle.IsValid())
	{
		return;
	}

	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmOriginSubsystem* Origin = World ? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	if (!Orbit || !Origin)
	{
		return;
	}

	FVector BodyUniM;
	if (Orbit->GetBodyPosition(BodyHandle, BodyUniM))
	{
		SetActorLocation(Origin->ToWorldCm(BodyUniM));
	}

	if (bIsStar && Sphere)
	{
		// Keep the visible photosphere at the same apparent angular diameter as
		// the SkyAtmosphere sun disk (and the directional light's LightSourceAngle)
		// from any body, so the disk and its atmospheric glow stay one sun.
		double RadiusM = VisualRadiusM;
		if (APlayerController* PC = World->GetFirstPlayerController())
		{
			if (PC->PlayerCameraManager)
			{
				const double DistanceCm = FVector::Dist(
					PC->PlayerCameraManager->GetCameraLocation(), GetActorLocation());
				const double RadiusCm = DistanceCm * FMath::Tan(FMath::DegreesToRadians(
					CosmLighting::SunVisualDiameterDeg * 0.5));
				if (RadiusCm > 1.0)
				{
					RadiusM = RadiusCm * 0.01;
				}
			}
		}
		// Local sphere radius is 50 cm: world radius (m) = 0.5 * actor scale.
		SetActorScale3D(FVector(RadiusM * 2.0));
	}
}
