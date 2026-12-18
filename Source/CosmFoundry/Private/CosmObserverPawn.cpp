#include "CosmObserverPawn.h"

#include "Camera/CameraComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"

#include "CosmBodyFrame.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetSceneSubsystem.h"
#include "CosmTimeSubsystem.h"

ACosmObserverPawn::ACosmObserverPawn()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostPhysics;

	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetupAttachment(Root);
	Camera->SetFieldOfView(75.0f);
	Camera->bUsePawnControlRotation = false;
}

void ACosmObserverPawn::InitializeAt(
	const FCosmBodyHandle& InBody,
	const FVector& InBodyFixedDir,
	double InRadiusM,
	const FQuat& InBodyFixedOrientation,
	APawn* InReturnPawn)
{
	AnchorBody = InBody;
	AnchorDir = InBodyFixedDir.GetSafeNormal();
	AnchorRadiusM = InRadiusM;
	AnchorOrientation = InBodyFixedOrientation;
	ReturnPawn = InReturnPawn;
}

void ACosmObserverPawn::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	UWorld* World = GetWorld();
	if (!World || !AnchorBody.IsValid() || AnchorRadiusM <= 0.0)
	{
		return;
	}
	UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
	if (!Orbit || !Origin)
	{
		return;
	}
	FCosmBodyInfo Info;
	if (!Orbit->GetBodyInfo(AnchorBody, Info))
	{
		return;
	}

	// The anchor is body-fixed, so the observer rides the rotation: the drawn planet
	// comes from the same actor quaternion the terrain chunks inherit.
	FQuat BodyQuat = FQuat::Identity;
	if (const ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(World, AnchorBody))
	{
		BodyQuat = Planet->GetActorQuat();
	}

	const FVector Local = AnchorDir * AnchorRadiusM;
	const FVector UniM = Info.UniPosM + BodyQuat.RotateVector(Local);
	SetActorLocation(Origin->ToWorldCm(UniM), false, nullptr, ETeleportType::TeleportPhysics);

	// The camera stays fixed on the planet but the view is steerable: accumulate the
	// mouse delta into an offset relative to the anchor, so looking around works and
	// the view still turns with the body instead of being snapped back every frame.
	if (AController* LookController = GetController())
	{
		const FRotator Control = LookController->GetControlRotation();
		if (bHaveLastControl)
		{
			LookOffset.Yaw += FRotator::NormalizeAxis(Control.Yaw - LastControlRotation.Yaw);
			LookOffset.Pitch = FMath::Clamp(
				LookOffset.Pitch + FRotator::NormalizeAxis(Control.Pitch - LastControlRotation.Pitch),
				-80.0f, 80.0f);
		}
		LastControlRotation = Control;
		bHaveLastControl = true;
	}
	const FQuat LookQuat = FRotator(LookOffset.Pitch, LookOffset.Yaw, 0.0f).Quaternion();
	SetActorRotation((BodyQuat * AnchorOrientation * LookQuat).Rotator(), ETeleportType::TeleportPhysics);
}

namespace
{
	/** Possess a fixed ground observer at the controlled vessel's current spot. */
	void ToggleObserver(UWorld* World)
	{
		if (!World)
		{
			return;
		}
		ACosmPlayerController* PC = Cast<ACosmPlayerController>(World->GetFirstPlayerController());
		UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
		if (!PC || !Orbit)
		{
			return;
		}

		if (ACosmObserverPawn* Existing = Cast<ACosmObserverPawn>(PC->GetPawn()))
		{
			if (APawn* Return = Existing->GetReturnPawn())
			{
				PC->Possess(Return);
			}
			Existing->Destroy();
			return;
		}

		AVessel* Ship = Cast<AVessel>(PC->GetPawn());
		if (!Ship)
		{
			UE_LOG(LogTemp, Warning, TEXT("CosmObserver: possess a vessel first"));
			return;
		}
		const FCosmBodyHandle Body = Ship->GetVelocityReferenceBody();
		FCosmBodyInfo Info;
		FVector RelM, VelMps;
		if (!Orbit->GetBodyInfo(Body, Info)
			|| !Ship->GetBodyRelativeState(Body, RelM, VelMps))
		{
			UE_LOG(LogTemp, Warning, TEXT("CosmObserver: no body-relative state to anchor to"));
			return;
		}

		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride =
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ACosmObserverPawn* Observer = World->SpawnActor<ACosmObserverPawn>(
			ACosmObserverPawn::StaticClass(), Ship->GetActorTransform(), Params);
		if (!Observer)
		{
			return;
		}

		// Look along the local horizon so the ground and the sky are both in frame;
		// the point itself stays on the hull so the view starts where the player was.
		const FVector Up = RelM.GetSafeNormal();
		const FVector Forward = FVector::CrossProduct(Up, FVector::UpVector).GetSafeNormal();
		const FQuat LookRot = FRotationMatrix::MakeFromXZ(
			Forward.IsNearlyZero() ? FVector::ForwardVector : Forward, Up).ToQuat();
		Observer->InitializeAt(Body, Up, RelM.Size(), LookRot, Ship);
		PC->Possess(Observer);
		UE_LOG(LogTemp, Display, TEXT("CosmObserver: fixed point on %s at %.0f km; warp is unrestricted"),
			*Info.Name.ToString(), (RelM.Size() - Info.SurfaceRadiusM) / 1000.0);
	}
}

static FAutoConsoleCommandWithWorld GObserverCommand(
	TEXT("CosmObserver"),
	TEXT("CosmObserver - place a fixed observation camera where the controlled vessel is, and toggle back with the same command."),
	FConsoleCommandWithWorldDelegate::CreateStatic([](UWorld* World) { ToggleObserver(World); }));
