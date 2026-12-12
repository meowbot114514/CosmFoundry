#include "CosmVesselActor.h"

#include "CosmDebris.h"
#include "CosmOrbitSubsystem.h"
#include "CosmVesselAssembler.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"

void AVessel::ApplyContactDamage(const FVector& IncomingMps)
{
	const double SpeedMps = IncomingMps.Size();
	if (bImpactDamage || SpeedMps <= CrashToleranceMps) { return; }
	ImpactSpeedMps = SpeedMps;
	bImpactDamage = true;
	bStructuralFailure = true;
	CutThrottle();
	StopRcs();
	SetAutomationCommand({});
	if (GEngine && IsPlayerControlled())
	{
		GEngine->AddOnScreenDebugMessage(-1, 8.0f, FColor::Red,
			FString::Printf(TEXT("IMPACT %.1f m/s exceeded %.1f m/s | Hull disabled"), SpeedMps, CrashToleranceMps));
	}
}

void AVessel::ResolveStructuralFailure(bool bOverheated)
{
	CutThrottle();
	bStructuralFailure = true;
	// A damaged docking assembly must retain its part indices until the ports release.
	// Command modules stay with the player. Do not modify a shared catalog definition.
	int32 LostIndex = INDEX_NONE;
	double LowestLimit = TNumericLimits<double>::Max();
	if (!IsDocked() && VesselDefinition && AeroParts.Num() > 1)
	{
		int32 Active = 0;
		for (int32 I = 0; I < VesselDefinition->Parts.Num(); ++I)
		{
			const auto& Mount = VesselDefinition->Parts[I];
			if (!Mount.Part || Mount.Stage < CurrentStage) { continue; }
			const auto& Aero = AeroParts[Active++];
			if (Mount.Part->bIsCommand) { continue; }
			const double Limit = bOverheated ? Mount.Part->MaxTemperatureK : Aero.JointStrengthN * (bStrutsEnabled ? 2.6 : 1.0);
			if (Limit < LowestLimit && Limit < (bOverheated ? HeatTempK : LastAero.LoadN))
			{
				LowestLimit = Limit;
				LostIndex = I;
			}
		}
	}

	FString Report = bOverheated ? TEXT("HULL OVERHEAT") : TEXT("JOINT OVERLOAD");
	if (LostIndex != INDEX_NONE)
	{
		const auto Lost = VesselDefinition->Parts[LostIndex];
		const auto& Orbit = *GetWorld()->GetSubsystem<UCosmOrbitSubsystem>();
		FCosmBodyInfo Frame;
		UStaticMesh* Mesh = CosmVesselAssembler::GetPartMesh(*Lost.Part);
		if (Mesh && Orbit.GetBodyInfoAtTime(ManualBody, LastStateUniverseTimeSec, Frame))
		{
			const FTransform Transform = Lost.RelTransform * GetActorTransform();
			FActorSpawnParameters Params;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			if (auto* Debris = GetWorld()->SpawnActor<ACosmDebris>(ACosmDebris::StaticClass(), Transform, Params))
			{
				const FVector OffsetM = GetActorQuat().RotateVector(Lost.RelTransform.GetLocation() / 100.0);
				const FVector OffsetVelocityMps = FVector::CrossProduct(GetActorQuat().RotateVector(ManualAngularVelocityLocalRad), OffsetM);
				const double LostMass = Lost.Part->DryMassKg + GetStageFillFraction(Lost.Stage) * Lost.Part->Tank.CapacityKg;
				Debris->InitDebris(ManualBody, Transform, UniPosM + OffsetM, Frame.UniVelMps + ManualRelVelMps + OffsetVelocityMps,
					Mesh, nullptr, Transform.GetScale3D(), LostMass);
				UVesselDefinition* Survivor = NewObject<UVesselDefinition>(this);
				Survivor->Parts = VesselDefinition->Parts;
				Survivor->Parts.RemoveAt(LostIndex);
				VesselDefinition = Survivor;
				// ApplyStats retains the pre-fracture fuel fraction of each stage.
				BuildModularAssembly();
				Report += FString::Printf(TEXT(" | Lost %s, %.1f kg"), *Lost.Part->PartId.ToString(), LostMass);
			}
		}
	}
	if (GEngine && IsPlayerControlled()) { GEngine->AddOnScreenDebugMessage(-1, 6.0f, FColor::Red, Report); }
}
