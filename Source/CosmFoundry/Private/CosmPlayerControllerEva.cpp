#include "CosmPlayerController.h"

#include "CosmArchTrace.h"
#include "CosmCareerSubsystem.h"
#include "CosmEvaCharacter.h"
#include "CosmFlightControlSubsystem.h"
#include "CosmFlightSurface.h"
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

namespace
{
	void ShowEvaWarning(const TCHAR* Message)
	{
		if (GEngine) { GEngine->AddOnScreenDebugMessage(-1, 3.0f, FColor::Orange, Message); }
	}
}

void ACosmPlayerController::OnEnterSurfaceEva()
{
	COSM_ARCH_SCOPE_CAT(TEXT("OnEnterSurfaceEva"), TEXT("Surface"));
	// E is also a vessel axis. Only handle it when a landed craft can egress.
	if (const AVessel* Ship = Cast<AVessel>(GetPawn()); Ship && CosmFlightSurface::CanRecover(*Ship))
	{
		OnRequestEva();
	}
}

void ACosmPlayerController::OnRequestEva()
{
	if (bVabMode || bSurfaceWorld || bEvaMode || bMapMode || bColonyScreenOpen || IsSlateTextInputFocused())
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

	const auto* Career = World->GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>();
	if (Career && Career->IsEnabled() && !Career->HasCrew(*Vessel))
	{
		ShowEvaWarning(TEXT("EVA requires a crew member"));
		return;
	}
	const auto* Flight = World->GetSubsystem<UCosmFlightControlSubsystem>();
	if (Vessel->HasImpactDamage() || Vessel->GetThrottle() > 0.01 || Vessel->GetRcsRemainingSec() > 0.0
		|| (Flight && Flight->ReadState(Vessel).OwnsFlightControls()))
	{
		ShowEvaWarning(TEXT("EVA requires an intact vessel with engines, RCS and flight programs stopped"));
		return;
	}
	const FCosmBodyHandle Soi = Vessel->GetVelocityReferenceBody();
	FCosmBodyInfo Info;
	if (!Orbit->GetBodyInfoAtTime(Soi, Vessel->GetStateUniverseTimeSec(), Info))
	{
		return;
	}

	if (!CosmFlightSurface::CanRecover(*Vessel))
	{
		FOrbitalElements Elements;
		FCosmBodyHandle Parent;
		const double MinimumRadiusM = Info.SurfaceRadiusM + FMath::Max(Info.AtmosphereTopM + 1000.0, 10000.0);
		if (!Vessel->GetOrbitElements(Elements, Parent) || Parent != Soi || Elements.Eccentricity >= 1.0
			|| Elements.SemiMajorAxisM * (1.0 - Elements.Eccentricity) < MinimumRadiusM)
		{
			ShowEvaWarning(TEXT("Land or reach a stable orbit above the atmosphere before EVA"));
			return;
		}
		if (Vessel->IsDeepSpacePointMass() || World->GetSubsystem<UCosmTimeSubsystem>()->GetEffectiveWarpRate() > 1.0)
		{
			ShowEvaWarning(TEXT("Return to 1x before orbital EVA"));
			return;
		}
		if (!SpawnEvaAtHatch(*Vessel, Info, nullptr))
		{
			ShowEvaWarning(TEXT("No clear orbital hatch available"));
		}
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

bool ACosmPlayerController::SpawnEvaAtHatch(AVessel& Ship, const FCosmBodyInfo& Body, ACosmPlanetActor* Planet)
{
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	auto* Suit = GetWorld()->SpawnActor<ACosmEvaCharacter>(ACosmEvaCharacter::StaticClass(),
		FTransform(Ship.GetActorLocation()), Params);
	if (!Suit) { return false; }
	if (!Suit->InitializeAtHatch(Ship, Body, Planet) || !BeginEva(Ship, Ship, *Suit))
	{
		Suit->Destroy();
		return false;
	}

	const FVector& ViewUp = Suit->GetSurfaceUp();
	const FVector& ViewForward = Suit->GetSurfaceForward();
	const FVector ViewRight = FVector::CrossProduct(ViewUp, ViewForward);
	const FVector ToHull = (Ship.GetStructureCenterWorldCm() - Suit->GetActorLocation()).GetSafeNormal();
	EvaViewYawDeg = FMath::RadiansToDegrees(FMath::Atan2(ToHull | ViewRight, ToHull | ViewForward));
	EvaViewPitchDeg = FMath::Clamp(FMath::RadiansToDegrees(FMath::Asin(ToHull | ViewUp)), -80.0, 70.0);
	UpdateEvaControlRotation();
	return true;
}

bool ACosmPlayerController::EnterEvaAtSite(
	const FCosmLandingSite& Site,
	ACosmPlanetActor& Planet,
	const FCosmBodyInfo& Info,
	AVessel& Vessel)
{
	UWorld* World = GetWorld();
	auto* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
	if (!Origin || !SpawnEvaAtHatch(Vessel, Info, &Planet)) { return false; }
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
	Vessel.SetVirtualThrottleAxis(0.0f);
	Vessel.SetVirtualAttitude(0.0f, 0.0f, 0.0f);
	ClearVirtualInputs();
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
	const auto* Suit = Cast<ACosmEvaCharacter>(EvaPawn.Get());
	if (Vessel && Suit && !Suit->CanBoardShip())
	{
		ShowEvaWarning(Suit->IsInSpace()
			? TEXT("Approach the hatch within 2.5 m and match speed below 1.5 m/s [X]")
			: TEXT("Approach the hatch within 2.5 m with a clear path"));
		return;
	}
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
