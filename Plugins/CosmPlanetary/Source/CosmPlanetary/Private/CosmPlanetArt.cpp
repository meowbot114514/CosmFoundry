#include "CosmPlanetActor.h"
#include "CosmPlanetVisual.h"
#include "CosmPlanetShellComponent.h"
#include "CosmTimeSubsystem.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"

UMaterialInterface* ACosmPlanetActor::GetSurfaceLook(UMaterialInterface* Fallback) const
{
	return SurfaceLook ? SurfaceLook.Get() : Fallback;
}

void ACosmPlanetActor::BuildWeather()
{
	WeatherShell->ClearAllMeshSections();
	ResetPlantField();
	WeatherTier=0;
	WeatherLook = SurfaceLook = nullptr;
	bool Detail = false;
	UMaterialInterface* Master = CosmPlanetVisual::ResolveSurfaceMaterial(PlanetDefinition, nullptr, &Detail);
	if (!Detail || !Master) { return; }
	SurfaceLook = UMaterialInstanceDynamic::Create(Master, this);
	const auto& Air = PlanetDefinition->Atmosphere;
	if (!Air.bHasAtmosphere || Air.SeaLevelDensity <= 0 || Air.TopAltitudeMeters < 10000 || !PlanetDefinition->bHasOcean) { return; }
	auto* Cloud = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Cosm/Materials/Planet/M_Cosm_Clouds.M_Cosm_Clouds"));
	if (!Cloud) { return; }
	WeatherLook = UMaterialInstanceDynamic::Create(Cloud, this);
	WeatherLook->SetScalarParameterValue(TEXT("Weather"), 1);
	SurfaceLook->SetScalarParameterValue(TEXT("Weather"), 1);
	auto AddDeck = [&](int32 Tier, int32 N)
	{
		TArray<FVector> Vertices, Normals;
		TArray<int32> Tris;
		TArray<FVector2D> XY, Z;
		Vertices.Reserve((N+1)*(2*N+1));
		Tris.Reserve(12*N*(N-1));
		const double Radius = (GetRadiusMeters()+PlanetDefinition->SeaLevelMeters+FMath::Min(8500., Air.TopAltitudeMeters*.09))*100;
		for (int32 Y=0; Y<=N; ++Y)
		{
			const double A = UE_DOUBLE_PI*Y/N;
			for (int32 X=0; X<=2*N; ++X)
			{
				const double B = UE_DOUBLE_PI*X/N;
				const FVector D(FMath::Sin(A)*FMath::Cos(B),FMath::Sin(A)*FMath::Sin(B),FMath::Cos(A));
				Vertices.Add(D*Radius);
				Normals.Add(D);
				XY.Emplace(D.X,D.Y);
				Z.Emplace(D.Z,0.);
				if (Y && X)
				{
					const int32 I=Vertices.Num()-1, J=I-2*N-1;
					if (Y>1) { Tris.Append({J-1,J,I-1}); }
					if (Y<N) { Tris.Append({J,I,I-1}); }
				}
			}
		}
		WeatherShell->CreateMeshSection_LinearColor(Tier,Vertices,Tris,Normals,XY,{}, {}, Z,{}, {},false);
		WeatherShell->SetMaterial(Tier,WeatherLook);
		WeatherShell->SetMeshSectionVisible(Tier,Tier==0);
	};
	AddDeck(0,128);
	AddDeck(1,80);
	AddDeck(2,48);
	AddDeck(3,20);
	AddDeck(4,8);
}

void ACosmPlanetActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!PlanetDefinition || IsHidden()) { return; }
	if (FarShell) { FarShell->RefreshScreenLod(); }
	if (!SurfaceLook) { return; }
	const auto* Clock = GetWorld()->GetSubsystem<UCosmTimeSubsystem>();
	const double Seconds = Clock ? Clock->GetUniverseTime() : 0;
	// No wave detail is visible on the distant shell. Resume from absolute
	// universe time to avoid a phase discontinuity after time warp.
	const int32 Tier = FarShell && FarShell->IsVisible() ? FarShell->GetActiveShellLod() : 0;
	if (!bMapPreviewActive && Tier == 0 && PlanetDefinition->bHasOcean)
	{
		SurfaceLook->SetScalarParameterValue(TEXT("Wave"), FMath::Fmod(Seconds*.77,2*UE_DOUBLE_PI));
	}
	if (WeatherLook)
	{
		if (WeatherTier != Tier)
		{
			WeatherShell->SetMeshSectionVisible(Tier,true);
			WeatherShell->SetMeshSectionVisible(WeatherTier,false);
			WeatherTier=Tier;
		}
		const double Drift = Seconds*18/FMath::Max(1.,GetRadiusMeters());
		const float Phase = FMath::Fmod(Drift + PlanetDefinition->Recipe.Resolve(0)*.017,2*UE_DOUBLE_PI);
		const FVector Sun = GetActorQuat().UnrotateVector(-GetUniversePosMeters().GetSafeNormal());
		const FLinearColor Light(Sun.X, Sun.Y, Sun.Z);
		WeatherLook->SetVectorParameterValue(TEXT("Sun"), Light);
		SurfaceLook->SetVectorParameterValue(TEXT("Sun"), Light);
		WeatherLook->SetScalarParameterValue(TEXT("Phase"), Phase);
		SurfaceLook->SetScalarParameterValue(TEXT("Phase"), Phase);
	}
	UpdateVegetation();
}
