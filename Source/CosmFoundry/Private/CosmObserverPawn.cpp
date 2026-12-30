#include "CosmObserverPawn.h"

#include "Camera/CameraComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"

#include "CosmPlayerController.h"
#include "CosmVesselActor.h"
#include "HAL/IConsoleManager.h"
#include "CosmFlightSurface.h"
#include "CosmTerrainLODComponent.h"
#include "ProceduralMeshComponent.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetVisual.h"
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

bool ACosmObserverPawn::GetUniversePositionAt(double EpochSec, FVector& OutUniM) const
{
	const UWorld* World = GetWorld();
	const UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!Orbit || EpochSec < 0.0 || !AnchorBody.IsValid() || AnchorRadiusM <= 0.0)
	{
		return false;
	}
	FCosmBodyInfo Info;
	if (!Orbit->GetBodyInfoAtTime(AnchorBody, EpochSec, Info))
	{
		return false;
	}
	FQuat BodyQuat = FQuat::Identity;
	if (const ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(World, AnchorBody))
	{
		if (Planet->IsVisualRotationFrozen())
		{
			BodyQuat = Planet->GetFrozenVisualRotation();
		}
		else if (const UPlanetDefinition* Def = Planet->GetPlanetDefinition())
		{
			BodyQuat = ACosmPlanetActor::RotationAt(*Def, EpochSec);
		}
		else
		{
			BodyQuat = Planet->GetActorQuat();
		}
	}
	OutUniM = Info.UniPosM + BodyQuat.RotateVector(AnchorDir * AnchorRadiusM);
	return true;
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
	FVector UniM;
	if (!GetUniversePositionAt(Info.UniverseTimeSec, UniM))
	{
		UniM = Info.UniPosM + BodyQuat.RotateVector(Local);
	}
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
	const FRotator Look = (BodyQuat * AnchorOrientation * LookQuat).Rotator();
	GetRootComponent()->SetRelativeRotationExact(Look, false, nullptr, ETeleportType::TeleportPhysics);
	GetRootComponent()->UpdateComponentToWorld(EUpdateTransformFlags::None, ETeleportType::TeleportPhysics);
}

namespace
{
	/** Possess a fixed ground observer at the controlled vessel's current spot. */
	void ToggleObserver(const TArray<FString>& Args, UWorld* World)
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
				World->GetSubsystem<UCosmOriginSubsystem>()->SetFocusActor(Return);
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

		const auto* Planet = UCosmPlanetSceneSubsystem::FindPlanet(World, Body);
		if (!Planet || !Planet->GetPlanetDefinition()) { return; }
		const FQuat Frame = ACosmPlanetActor::RotationAt(*Planet->GetPlanetDefinition(), Ship->GetStateUniverseTimeSec());
		FVector Fixed = Frame.UnrotateVector(RelM.GetSafeNormal());
		double Radius = RelM.Size();
		double Yaw = 0.0, Pitch = 0.0;
		if (!Args.IsEmpty())
		{
			double Lat, Lon, Agl;
			if ((Args.Num() != 3 && Args.Num() != 5)
				|| !LexTryParseString(Lat, *Args[0]) || !LexTryParseString(Lon, *Args[1])
				|| !LexTryParseString(Agl, *Args[2]) || (Args.Num() == 5
					&& (!LexTryParseString(Yaw, *Args[3]) || !LexTryParseString(Pitch, *Args[4])))
				|| !FMath::IsFinite(Lat + Lon + Agl + Yaw + Pitch) || FMath::Abs(Lat) > 90
				|| FMath::Abs(Lon) > 180 || Agl < 0.0 || Agl > 1000000.0 || FMath::Abs(Pitch) > 90)
			{
				UE_LOG(LogTemp, Warning, TEXT("Usage: CosmObserver [latitude longitude height_m [yaw pitch]]"));
				return;
			}
			Fixed = FRotator(Lat, Lon, 0.0).Vector();
			FCosmSurfaceSample Site;
			if (!CosmFlightSurface::SampleFloor(*Planet, Body, Info.UniverseTimeSec,
				Planet->GetActorQuat().RotateVector(Fixed) * Info.SurfaceRadiusM, Site)) { return; }
			Radius = Site.DatumRadiusM + Site.GetFloorHeightM() + Agl;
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

		const FVector Forward = FVector::CrossProduct(Fixed, FVector::UpVector).GetSafeNormal();
		const FQuat Look = FRotationMatrix::MakeFromZX(Fixed,
			Forward.IsNearlyZero() ? FVector::ForwardVector : Forward).ToQuat() * FRotator(Pitch, Yaw, 0.0).Quaternion();
		Observer->InitializeAt(Body, Fixed, Radius, Look, Ship);
		const FQuat Current = Planet->GetActorQuat();
		Observer->SetActorLocationAndRotation(Planet->GetActorLocation() + Current.RotateVector(Fixed) * Radius * 100.0,
			Current * Look, false, nullptr, ETeleportType::TeleportPhysics);
		PC->Possess(Observer);
		World->GetSubsystem<UCosmOriginSubsystem>()->SetFocusActor(Observer);
		UE_LOG(LogTemp, Display, TEXT("CosmObserver: fixed point on %s at %.0f km; warp is unrestricted"),
			*Info.Name.ToString(), (Radius - Info.SurfaceRadiusM) / 1000.0);
	}
}

static FAutoConsoleCommandWithWorldAndArgs GObserverCommand(
	TEXT("CosmObserver"),
	TEXT("CosmObserver - place a fixed observation camera where the controlled vessel is, and toggle back with the same command."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&ToggleObserver));

// Explicit one-shot only. Do not trace the procedural meshes in the flight integrator.
static FAutoConsoleCommandWithWorld GSurfaceProbe(TEXT("CosmSurfaceProbe"),
	TEXT("Compare the active ground, visible triangles and cooked collision beneath the focus and each foot."),
	FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
	{
		auto* PC = World ? World->GetFirstPlayerController() : nullptr;
		APawn* Pawn = PC ? PC->GetPawn() : nullptr;
		const auto* Observer = Cast<ACosmObserverPawn>(Pawn);
		const auto* Ship = Cast<AVessel>(Pawn);
		if (!Ship && !Observer) { return; }
		const auto Body = Ship ? Ship->GetVelocityReferenceBody() : Observer->GetAnchorBody();
		const auto* Planet = UCosmPlanetSceneSubsystem::FindPlanet(World, Body);
		const auto* Clock = World->GetSubsystem<UCosmTimeSubsystem>();
		if (!Planet || !Clock || !Planet->GetTerrainLOD()) { return; }
		auto Dump = [&](int32 Foot, const FVector& WorldCm)
		{
			const FVector Rel = (WorldCm - Planet->GetActorLocation()) * 0.01;
			const FVector Up = Rel.GetSafeNormal();
			FCosmSurfaceSample Raw, Floor;
			FVector FloorNormal;
			const double Time = Clock->GetUniverseTime();
			if (!Planet->SampleSurface(Body, Time, Rel, Raw)
				|| !CosmFlightSurface::SampleFloor(*Planet, Body, Time, Rel, Floor, &FloorNormal)) { return; }
			const auto Hit = Planet->GetTerrainLOD()->ProbeSurface(Up);
			auto Format = [](TOptional<double> Value)
			{
				return Value ? FString::Printf(TEXT("%.5f"), Value.GetValue()) : FString(TEXT("NA"));
			};
			const bool Water = Raw.bHasOcean && Raw.TerrainHeightM < Raw.SeaLevelM;
			const bool SeparateOcean = Planet->GetPlanetDefinition()->SurfaceProfile.bUseOceanSphere
				&& !CosmPlanetVisual::UsesPqsWater(*Planet->GetPlanetDefinition());
			const double Reference = SeparateOcean ? Raw.TerrainHeightM : Raw.GetNaturalHeightM();
			auto Delta = [](const TOptional<double>& Value, double Base)
			{
				return Value ? TOptional<double>(*Value - Base) : TOptional<double>();
			};
			UE_LOG(LogTemp, Display, TEXT("CosmSurfaceProbe ut=%.6f body=%d foot=%d fixed=%s lod=%d terrainM=%.5f floorM=%.5f contactM=%.5f visualM=%s collisionM=%s pointM=%.5f slopeDeg=%.3f surfaceSpeedMps=%.5f water=%d separateOcean=%d oceanVisible=%d seaM=%.5f oceanMeshM=%s oceanDeltaM=%s pqsDeltaM=%s collisionDeltaM=%s deckM=%s"),
				Time, Body.Handle, Foot, *Raw.BodyFixedDir.ToString(), Hit.VisualLevel,
				Raw.TerrainHeightM, Floor.GetSurfaceHeightM(), Floor.GetFloorHeightM(), *Format(Hit.VisualM),
				*Format(Hit.CollisionM), Rel.Size() - Raw.DatumRadiusM,
				FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FloorNormal | Up, -1.0, 1.0))),
				Floor.GetSurfaceVelocityMps().Size(), Water ? 1 : 0, SeparateOcean ? 1 : 0,
				Planet->OceanSphere && Planet->OceanSphere->IsVisible() ? 1 : 0,
				Raw.SeaLevelM, *Format(Hit.OceanM), *Format(Delta(Hit.OceanM, Raw.SeaLevelM)),
				*Format(Delta(Hit.VisualM, Reference)), *Format(Delta(Hit.CollisionM, Reference)), *Format(Floor.DeckHeightM));
		};
		Dump(INDEX_NONE, Pawn->GetActorLocation());
		if (Ship)
		{
			const auto& Tips = Ship->GetLegTipsLocalM();
			for (int32 I = 0; I < Tips.Num(); ++I)
			{
				Dump(I, Ship->GetActorTransform().TransformPositionNoScale(Tips[I] * 100.0));
			}
		}
	}));
