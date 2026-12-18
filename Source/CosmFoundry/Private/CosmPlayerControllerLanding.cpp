#include "CosmPlayerController.h"

#include "CosmFlightSurface.h"
#include "CosmPlanetActor.h"
#include "CosmSessionSubsystem.h"
#include "CosmVesselActor.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"

void ACosmPlayerController::UpdateSurfaceContact(AVessel& Ship, ACosmPlanetActor& Planet, const FVector& RadialUp)
{
	// The physical substep owns position, velocity and impact damage. Rendering
	// a new surface or switching ships must never turn a crash into a landing.
	TOptional<FVector> Incoming = Ship.GetLastSurfaceContactMps();
	if (Ship.HasImpactDamage())
	{
		bSeamlessLanded = false;
		FVector FirstImpact;
		if (!Ship.TakeImpactFeedback(FirstImpact)) { return; }
		Incoming = FirstImpact;
		ContactFeedbackShip.Reset();
	}
	if (!Incoming && !Ship.IsLandedSleeping())
	{
		bSeamlessLanded = false;
		ContactFeedbackShip.Reset();
		return;
	}
	bSeamlessLanded = CosmFlightSurface::CanRecover(Ship);
	if (ContactFeedbackShip.Get() == &Ship) { return; }
	if (Incoming && (!CosmFlightSurface::IsSoftContact(RadialUp, *Incoming) || Ship.HasImpactDamage()))
	{
		ContactFeedbackShip = &Ship;
		const double Vertical = *Incoming | RadialUp;
		const double Horizontal = (*Incoming - RadialUp * Vertical).Size();
		const FString Result = FString::Printf(TEXT("%s: vertical %.1f m/s, horizontal %.1f m/s. Recovery unavailable."),
			Ship.HasImpactDamage() ? TEXT("CRASH") : TEXT("HARD LANDING"), Vertical, Horizontal);
		if (GEngine) { GEngine->AddOnScreenDebugMessage(29, 7.0f, FColor::Red, Result); }
		UE_LOG(LogTemp, Display, TEXT("CosmTouchdown: %s %s"), *Ship.GetName(), *Result);
		return;
	}
	if (!bSeamlessLanded) { return; }
	ContactFeedbackShip = &Ship;
	FCosmLandingSite Site;
	if (MakeLandingSiteForDirection(&Planet, RadialUp, Site))
	{
		if (auto* Session = GetGameInstance()->GetSubsystem<UCosmSessionSubsystem>()) { Session->Landing = Site; }
	}
	if (Incoming)
	{
		if (GEngine) { GEngine->AddOnScreenDebugMessage(29, 4.0f, FColor::Green, TEXT("TOUCHDOWN  E / Enter for EVA")); }
		UE_LOG(LogTemp, Display, TEXT("CosmTouchdown: %s first contact %.2f m/s"), *Ship.GetName(), Incoming->Size());
	}
}
