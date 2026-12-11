#include "CosmPlayerController.h"

#include "CosmArchTrace.h"
#include "CosmEvaCharacter.h"
#include "CosmLocalMapActor.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetSceneSubsystem.h"
#include "CosmSessionSubsystem.h"
#include "CosmTerrainLODComponent.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselActor.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"

void ACosmPlayerController::OnEnterSurfaceEva()
{
	COSM_ARCH_SCOPE_CAT(TEXT("OnEnterSurfaceEva"), TEXT("Surface"));
	// E is also a vessel axis. Only handle it when a landed craft can egress.
	if (bVabMode || bSurfaceWorld || bEvaMode || bMapMode || !bSeamlessLanded)
	{
		return;
	}

	AVessel* Vessel = Cast<AVessel>(GetPawn());
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!Vessel || !Orbit)
	{
		return;
	}

	const FCosmBodyHandle Soi = Orbit->FindSOIBodyAtTime(
		Vessel->GetUniversePosMeters(), Vessel->GetStateUniverseTimeSec());
	FCosmBodyInfo Info;
	if (!Orbit->GetBodyInfo(Soi, Info) || !Info.bHasSurface)
	{
		return;
	}
	ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(World, Soi);
	if (!Planet)
	{
		return;
	}

	FVector RelPosM;
	FVector RelVelMps;
	FCosmLandingSite Site;
	if (Vessel->GetBodyRelativeState(Soi, RelPosM, RelVelMps)
		&& MakeLandingSiteForDirection(Planet, RelPosM.GetSafeNormal(), Site)
		&& !EnterEvaAtSite(Site, *Planet, Info, *Vessel) && GEngine)
	{
		GEngine->AddOnScreenDebugMessage(-1, 3.0f, FColor::Orange, TEXT("Could not exit the vessel"));
	}
}

bool ACosmPlayerController::EnterEvaAtSite(
	const FCosmLandingSite& Site,
	ACosmPlanetActor& Planet,
	const FCosmBodyInfo& Info,
	AVessel& Vessel)
{
	UWorld* World = GetWorld();
	UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
	FVector VesselRelM;
	FVector VesselRelVelMps;
	if (!Origin || !Vessel.GetBodyRelativeState(Info.Handle, VesselRelM, VesselRelVelMps))
	{
		return false;
	}

	// Until there is a hatch transform, place the character beside the hull.
	const FVector Up = VesselRelM.GetSafeNormal();
	const FVector Reference = FMath::Abs(Up.Z) < 0.99 ? FVector::UpVector : FVector::RightVector;
	const FVector East = FVector::CrossProduct(Reference, Up).GetSafeNormal();
	const FVector North = FVector::CrossProduct(Up, East);
	const FVector SpawnRelM = VesselRelM + East * 12.0 + North * 8.0;
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ACosmEvaCharacter* SurfacePawn = World->SpawnActor<ACosmEvaCharacter>(
		ACosmEvaCharacter::StaticClass(),
		FTransform(Origin->ToWorldCm(Info.UniPosM + SpawnRelM)), Params);
	if (!SurfacePawn)
	{
		return false;
	}
	if (!SurfacePawn->InitializeSurface(Planet, Info, SpawnRelM) || !BeginEva(Vessel, Vessel, *SurfacePawn))
	{
		SurfacePawn->Destroy();
		return false;
	}

	Vessel.SetLandedSleep(true);
	Origin->SetSurfaceClearanceM(0.0);
	if (ACosmLocalMapActor* Map = SeamlessSurfaceMap.Get())
	{
		Map->SetSurfaceVisible(false);
		if (ACosmPlanetActor* TilePlanet = SeamlessSurfacePlanet.Get())
		{
			TilePlanet->SetNearTerrainSuppressed(false);
		}
		bLocalTileActive = false;
	}
	Planet.SetNearTerrainSuppressed(false);
	if (Planet.Terrain)
	{
		Planet.Terrain->SetStreamingFrozen(false);
	}
	PlanetArbiterNextTime = 0.0;
	UpdatePlanetLODArbiter();

	const FVector& ViewUp = SurfacePawn->GetSurfaceUp();
	const FVector& ViewForward = SurfacePawn->GetSurfaceForward();
	const FVector ViewRight = FVector::CrossProduct(ViewUp, ViewForward);
	const FVector ToHull = (Vessel.GetStructureCenterWorldCm() - SurfacePawn->GetActorLocation()).GetSafeNormal();
	EvaViewYawDeg = FMath::RadiansToDegrees(FMath::Atan2(ToHull | ViewRight, ToHull | ViewForward));
	EvaViewPitchDeg = FMath::Clamp(FMath::RadiansToDegrees(FMath::Asin(ToHull | ViewUp)), -80.0, 70.0);
	UpdateEvaControlRotation();

	if (UGameInstance* GameInstance = World->GetGameInstance())
	{
		if (UCosmSessionSubsystem* Session = GameInstance->GetSubsystem<UCosmSessionSubsystem>())
		{
			Session->Landing = Site;
			Session->bSurfaceMode = false;
			Session->FlightHandoff = FCosmFlightHandoff{};
			const UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>();
			Session->SpaceTimeSec = Time ? Time->GetUniverseTime() : 0.0;
		}
	}

	UE_LOG(LogTemp, Display, TEXT("CosmEVA: exited %s on %s"), *Vessel.GetName(), *Site.PlanetName);
	return true;
}

AVessel* ACosmPlayerController::GetEvaVessel() const
{
	return EvaVessel.Get();
}

bool ACosmPlayerController::BeginEva(AVessel& Vessel, APawn& InteriorPawn, APawn& ExteriorPawn)
{
	if (bEvaMode || GetPawn() != &InteriorPawn || Vessel.GetWorld() != GetWorld()
		|| ExteriorPawn.GetWorld() != GetWorld() || ExteriorPawn.GetController())
	{
		return false;
	}
	Possess(&ExteriorPawn);
	if (GetPawn() != &ExteriorPawn)
	{
		Possess(&InteriorPawn);
		return false;
	}

	EvaVessel = &Vessel;
	EvaPawn = &ExteriorPawn;
	bEvaMode = true;
	if (UCosmOriginSubsystem* Origin = GetWorld()->GetSubsystem<UCosmOriginSubsystem>())
	{
		Origin->SetFocusActor(&ExteriorPawn);
	}
	if (UCosmTimeSubsystem* Time = GetWorld()->GetSubsystem<UCosmTimeSubsystem>())
	{
		Time->SetWarpIndex(0);
	}
	return true;
}

void ACosmPlayerController::ExitEvaInWorld()
{
	AVessel* Vessel = GetEvaVessel();
	if (!Vessel || !CompleteEva(Vessel))
	{
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(-1, 3.0f, FColor::Orange, TEXT("Vessel unavailable for boarding"));
		}
		return;
	}
	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(-1, 3.0f, FColor(120, 235, 180),
			TEXT("Boarded vessel - W/S throttle, Z manual/rails"));
	}
	UE_LOG(LogTemp, Display, TEXT("CosmEVA: boarded %s"), *Vessel->GetName());
}

bool ACosmPlayerController::CompleteEva(APawn* Destination)
{
	APawn* ExteriorPawn = EvaPawn.Get();
	Destination = ResolveVesselControlPawn(Destination);
	if (!bEvaMode || (Destination && (Destination == ExteriorPawn
		|| Destination->GetWorld() != GetWorld()
		|| (Destination->GetController() && Destination->GetController() != this))))
	{
		return false;
	}
	if (Destination && GetPawn() != Destination)
	{
		Possess(Destination);
		if (GetPawn() != Destination)
		{
			if (ExteriorPawn)
			{
				Possess(ExteriorPawn);
			}
			return false;
		}
	}

	if (UCosmOriginSubsystem* Origin = GetWorld()->GetSubsystem<UCosmOriginSubsystem>())
	{
		if (Destination || Origin->GetFocusActor() == ExteriorPawn)
		{
			Origin->SetFocusActor(Destination);
		}
	}
	if (Destination)
	{
		SetControlRotation(Destination->GetActorRotation());
	}
	bEvaMode = false;
	EvaPawn.Reset();
	EvaVessel.Reset();
	if (ExteriorPawn)
	{
		ExteriorPawn->Destroy();
	}
	return true;
}

void ACosmPlayerController::UpdateEvaControlRotation()
{
	const ACosmEvaCharacter* SurfacePawn = Cast<ACosmEvaCharacter>(EvaPawn.Get());
	if (!SurfacePawn)
	{
		return;
	}
	const FVector& Up = SurfacePawn->GetSurfaceUp();
	const FVector& Forward = SurfacePawn->GetSurfaceForward();
	const FVector Right = FVector::CrossProduct(Up, Forward);
	const double YawRad = FMath::DegreesToRadians(EvaViewYawDeg);
	const double PitchRad = FMath::DegreesToRadians(EvaViewPitchDeg);
	const FVector Look = (Forward * FMath::Cos(YawRad) + Right * FMath::Sin(YawRad))
		* FMath::Cos(PitchRad) + Up * FMath::Sin(PitchRad);
	SetControlRotation(Look.Rotation());
}

void ACosmPlayerController::UpdateEva()
{
	APawn* ExteriorPawn = EvaPawn.Get();
	if (!ExteriorPawn || GetPawn() != ExteriorPawn)
	{
		APawn* Destination = GetPawn();
		if (!Destination)
		{
			Destination = GetEvaVessel();
		}
		if (!CompleteEva(Destination))
		{
			CompleteEva(nullptr);
		}
		return;
	}
	if (UCosmTimeSubsystem* Time = GetWorld()->GetSubsystem<UCosmTimeSubsystem>())
	{
		Time->SetWarpIndex(0);
	}
	UpdateEvaControlRotation();
}
