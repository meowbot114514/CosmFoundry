#include "CosmSurveyPawn.h"

#include "CosmPlanetSceneSubsystem.h"

#include "Camera/CameraComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "GameFramework/FloatingPawnMovement.h"
#include "CosmOriginSubsystem.h"
#include "CosmOrbitSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmSurfaceRules.h"
#include "CosmTimeSubsystem.h"

ACosmSurveyPawn::ACosmSurveyPawn()
{
	PrimaryActorTick.bCanEverTick = true;
	bUseControllerRotationYaw = true;
	bUseControllerRotationPitch = true;

	SceneRootComp = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRootComp);

	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetupAttachment(SceneRootComp);
	Camera->bUsePawnControlRotation = false;

	Movement = CreateDefaultSubobject<UFloatingPawnMovement>(TEXT("Movement"));
	Movement->MaxSpeed = 200000.0;      // 2 km/s
	Movement->Acceleration = 400000.0;
	Movement->Deceleration = 400000.0;
}

void ACosmSurveyPawn::BeginPlay()
{
	Super::BeginPlay();
	// Surface exploration speed: 50 m/s (use = / - to change).
	Movement->MaxSpeed = 5000.0;
}

void ACosmSurveyPawn::ScaleFlySpeed(double Factor)
{
	if (Movement)
	{
		// Clamp: 1 m/s .. 100 km/s.
		Movement->MaxSpeed = FMath::Clamp(Movement->MaxSpeed * Factor, 100.0, 1.0e7);
	}
}

void ACosmSurveyPawn::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	Super::SetupPlayerInputComponent(PlayerInputComponent);

	PlayerInputComponent->BindAxis(TEXT("MoveForward"), this, &ACosmSurveyPawn::MoveForward);
	PlayerInputComponent->BindAxis(TEXT("MoveRight"), this, &ACosmSurveyPawn::MoveRight);
	PlayerInputComponent->BindAxis(TEXT("MoveUp"), this, &ACosmSurveyPawn::MoveUp);
}

void ACosmSurveyPawn::MoveForward(float Val)
{
	if (!FMath::IsNearlyZero(Val))
	{
		AddMovementInput(FRotationMatrix(GetControlRotation()).GetUnitAxis(EAxis::X), Val);
	}
}

void ACosmSurveyPawn::MoveRight(float Val)
{
	if (!FMath::IsNearlyZero(Val))
	{
		AddMovementInput(FRotationMatrix(GetControlRotation()).GetUnitAxis(EAxis::Y), Val);
	}
}

void ACosmSurveyPawn::MoveUp(float Val)
{
	if (!FMath::IsNearlyZero(Val))
	{
		AddMovementInput(FRotationMatrix(GetControlRotation()).GetUnitAxis(EAxis::Z), Val);
	}
}

void ACosmSurveyPawn::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	// Temporary surface explorer: keep the free-fly camera from sinking into
	// the terrain. This is not a physical walker; a proper EVA character comes
	// with the content phase.
	if (UWorld* World = GetWorld())
	{
		UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
		UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
		if (Origin && Orbit)
		{
			const FVector UniPosM = Origin->ToUniverseM(GetActorLocation());
			const FCosmBodyHandle Soi = Orbit->FindSOIBody(UniPosM);
			if (ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(GetWorld(), Soi))
			{
				FCosmBodyInfo Info;
				if (Orbit->GetBodyInfo(Soi, Info) && Info.SurfaceRadiusM > 0.0)
				{
					const FVector Rel = UniPosM - Info.UniPosM;
					const double DistanceM = Rel.Size();
					if (DistanceM > 1.0)
					{
						const FVector Dir = Rel / DistanceM;
						const double HeightM = Planet->GetHeightAtDirMeters(Dir);
						const double SeaLevelM = Planet->GetPlanetDefinition()
							? Planet->GetPlanetDefinition()->SeaLevelMeters : 0.0;
						// The space layer renders a whole-planet shell inset by
						// 30 km; keep the survey camera above it. Reaching the
						// actual ground is the separate surface world (L).
						const double MinRadiusM = Info.SurfaceRadiusM + FMath::Max(HeightM, SeaLevelM) + 35000.0;
						if (DistanceM < MinRadiusM)
						{
							SetActorLocation(Origin->ToWorldCm(Info.UniPosM + Dir * MinRadiusM));
						}
					}
				}
			}
		}
	}

	UpdateDebugHud();
}

void ACosmSurveyPawn::UpdateDebugHud()
{
	if (!IsPlayerControlled())
	{
		return;
	}

	UWorld* World = GetWorld();
	UCosmOriginSubsystem* Origin = World ? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmTimeSubsystem* Time = World ? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	if (!GEngine || !Origin || !Orbit)
	{
		return;
	}

	const FVector UniPosM = Origin->ToUniverseM(GetActorLocation());
	const FCosmBodyHandle Soi = Orbit->FindSOIBody(UniPosM);
	FCosmBodyInfo Info;

	FString SoiName = TEXT("-");
	FString AltText = TEXT("n/a");
	bool bCanLand = false;
	double AltitudeM = 0.0;
	if (Orbit->GetBodyInfo(Soi, Info))
	{
		SoiName = Info.Name.ToString();
		if (Info.SurfaceRadiusM > 0.0)
		{
			AltitudeM = FVector::Dist(UniPosM, Info.UniPosM) - Info.SurfaceRadiusM;
			AltText = FString::Printf(TEXT("%.1f km"), AltitudeM / 1000.0);
		}
		bCanLand = Info.bHasSurface
			&& AltitudeM > 0.0
			&& AltitudeM <= CosmSurface::LandingAltitudeLimitM(Info.AtmosphereTopM);
	}

	FString LandHint;
	if (Info.bHasSurface)
	{
		LandHint = bCanLand
			? FString(TEXT("  [L: LAND]"))
			: FString::Printf(TEXT("  L: land < %.0f km"),
				CosmSurface::LandingAltitudeLimitM(Info.AtmosphereTopM) / 1000.0);
	}

	const double Warp = Time ? Time->GetEffectiveWarpRate() : 1.0;
	GEngine->AddOnScreenDebugMessage(
		1, 0.0f, bCanLand ? FColor(130, 235, 150) : FColor::Yellow,
		FString::Printf(TEXT("ORBIT  SOI: %s  alt: %s  fly: %.0f m/s  warp: x%g%s  [V: vessel, M: map]"),
			*SoiName, *AltText, Movement ? Movement->MaxSpeed / 100.0 : 0.0, Warp, *LandHint));
}
