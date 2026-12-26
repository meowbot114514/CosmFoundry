#include "CosmLocalMapActor.h"

#include "CosmOrbitSubsystem.h"
#include "CosmFlightSurface.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetGeography.h"
#include "CosmPlanetTypes.h"
#include "CosmPlanetSceneSubsystem.h"
#include "CosmSessionSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"

ACosmLocalMapActor::ACosmLocalMapActor()
{
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("SurveyFrame")));
	SetActorEnableCollision(false);
	PrimaryActorTick.bCanEverTick = false;
}

ACosmPlanetActor* ACosmLocalMapActor::ResolveSite(UWorld* World, const FCosmLandingSite& Site, FCosmBodyHandle& OutBody, FName Expected)
{
	if (!World || !Site.bValid || Site.Direction.ContainsNaN() || Site.Direction.IsNearlyZero()) { return nullptr; }
	TArray<FCosmBodyInfo> Bodies;
	World->GetSubsystem<UCosmOrbitSubsystem>()->GetAllBodies(Bodies);
	for (const auto& Info : Bodies)
	{
		if (!Info.bHasSurface || Info.SurfaceRadiusM <= 0.0 || (!Expected.IsNone() && Info.Name != Expected)) { continue; }
		ACosmPlanetActor* Target = UCosmPlanetSceneSubsystem::FindPlanet(World, Info.Handle);
		if (!Target || (Info.Name.ToString() != Site.PlanetName &&
			(!Target->GetPlanetDefinition() || Target->GetPlanetDefinition()->DisplayName.ToString() != Site.PlanetName))) { continue; }
		OutBody = Info.Handle;
		return Target;
	}
	return nullptr;
}

bool ACosmLocalMapActor::BindSite(const FCosmLandingSite& Site)
{
	if (auto* Target = ResolveSite(GetWorld(), Site, Body))
	{
		Planet = Target;
		RadiusM = Target->GetRadiusMeters();
		PlanetName = Site.PlanetName;
		BiomeName = Site.BiomeName;
		const FVector Up = Site.Direction.GetSafeNormal();
		const FVector East = FVector::CrossProduct(FMath::Abs(Up.Z) < 0.999 ? FVector::UpVector : FVector::RightVector, Up).GetSafeNormal();
		AttachToActor(Target, FAttachmentTransformRules::KeepWorldTransform);
		SetActorRelativeLocation(Up * (RadiusM * 100.0));
		SetActorRelativeRotation(FRotationMatrix::MakeFromXZ(East, Up).ToQuat());
		return true;
	}
	return false;
}

FVector ACosmLocalMapActor::LocalToWorldCm(double X, double Y, double Z) const
{
	return GetActorTransform().TransformPositionNoScale(FVector(X,Y,Z) * 100.0);
}

FString ACosmLocalMapActor::GetBiomeNameAt(const FVector& LocalM) const
{
	// A saved landing site may predate climate changes. Keep its coordinates
	// and use today's terrain and biome windows even before the next rebase.
	const auto* Target = Planet.Get();
	const auto* Geo = Target ? Target->GetGeography() : nullptr;
	const auto* Definition = Target ? Target->GetPlanetDefinition() : nullptr;
	if (Geo && Geo->IsInitialized() && Definition)
	{
		const FVector Radial(LocalM.X, LocalM.Y, RadiusM + LocalM.Z);
		const FVector Up = GetRootComponent()->GetRelativeRotation().RotateVector(Radial).GetSafeNormal();
		const double Height = Target->GetHeightAtDirMeters(Up) - Definition->SeaLevelMeters;
		double TempC, Moisture;
		Geo->EvalClimate(Up, Height, TempC, Moisture);
		if (const auto* Biome = Definition->SelectBiome(TempC, Moisture, Height))
		{
			return Biome->BiomeId.ToString();
		}
	}
	return BiomeName;
}

FVector ACosmLocalMapActor::WorldCmToLocal(const FVector& WorldCm) const
{
	return GetActorTransform().InverseTransformPositionNoScale(WorldCm) * 0.01;
}

double ACosmLocalMapActor::GetGroundZLocal(double X, double Y) const
{
	if (!Planet.IsValid()) { return 0.0; }
	// Intersect the survey frame vertical with the curved datum, then refine
	// with the same deterministic height sampler used by walking EVA.
	const double LateralSq = X*X + Y*Y;
	double R = RadiusM;
	const double Epoch = GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime();
	for (int32 Pass = 0; Pass < 3; ++Pass)
	{
		const double Vertical = FMath::Sqrt(FMath::Max(0.0, R*R - LateralSq));
		const FVector RelativeM = GetActorQuat().RotateVector(FVector(X,Y,Vertical));
		FCosmSurfaceSample Sample;
		if (!CosmFlightSurface::SampleFloor(*Planet, Body, Epoch, RelativeM, Sample)) { break; }
		R = Sample.DatumRadiusM + Sample.GetSurfaceHeightM();
	}
	return FMath::Sqrt(FMath::Max(0.0, R*R - LateralSq)) - RadiusM;
}
