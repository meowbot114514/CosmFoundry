#include "CosmEvaCharacter.h"
#include "CosmFlightSurface.h"

#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "CosmConstructionSite.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetSceneSubsystem.h"
#include "CosmVabHangar.h"
#include "CosmVesselActor.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"

namespace CosmEva
{
	// Mesh offsets use UE centimetres. Resolve actor translation from simulation state
	// at the suit's epoch, not a possibly stale pre-rebase world location.
	static bool ReadMesh(const UStaticMeshComponent* Mesh, const FVector& ActorRelM, FBarrier& Out)
	{
		if (!IsValid(Mesh) || !Mesh->IsRegistered() || !Mesh->GetStaticMesh()) { return false; }
		const FTransform& T = Mesh->GetComponentTransform();
		const FBox Local = Mesh->GetStaticMesh()->GetBoundingBox();
		if (!Local.IsValid) { return false; }
		Out.CentreM = ActorRelM + (T.TransformPosition(Local.GetCenter()) - Mesh->GetOwner()->GetActorLocation()) * 0.01;
		Out.HalfSizeM = Local.GetExtent() * T.GetScale3D().GetAbs() * 0.01;
		Out.Orientation = T.GetRotation();
		return Out.HalfSizeM.GetMin() > 0.0;
	}

	static bool SampleShip(const AVessel& Ship, const FCosmBodyInfo& Body, bool bSurface, FMotion& State)
	{
		const FCosmBodyHandle Parent = Ship.GetVelocityReferenceBody();
		if (bSurface || FMath::IsNearlyEqual(Ship.GetStateUniverseTimeSec(), Body.UniverseTimeSec, 1.e-7))
		{
			return Ship.GetBodyRelativeState(Body.Handle, State.PositionM, State.VelocityMps);
		}
		if (!Ship.SampleFlightState(Parent, Body.UniverseTimeSec, State.PositionM, State.VelocityMps))
		{
			return false;
		}
		if (Parent != Body.Handle)
		{
			FCosmBodyInfo ShipBody;
			const auto* Orbit = Ship.GetWorld()->GetSubsystem<UCosmOrbitSubsystem>();
			if (!Orbit->GetBodyInfoAtTime(Parent, Body.UniverseTimeSec, ShipBody)) { return false; }
			State.ChangeParent(ShipBody, Body);
		}
		return true;
	}

	static FVector Spin(const AVessel& Ship)
	{
		return Ship.GetPhysicsAttitude().RotateVector(Ship.CaptureSteeringState().ManualAngularVelocityLocalRad);
	}
}

void ACosmEvaCharacter::GatherBarriers(const FCosmBodyInfo& Body)
{
	Barriers.Reset();
	UWorld* World = GetWorld();
	for (TActorIterator<AVessel> It(World); It; ++It)
	{
		const AVessel& Ship = **It;
		if (Ship.IsHidden() || Ship.IsDeepSpacePointMass()) { continue; }
		CosmEva::FMotion State;
		if (!CosmEva::SampleShip(Ship, Body, !bOrbital, State)
			|| FVector::DistSquared(State.PositionM, Motion.PositionM) > FMath::Square(2000.0)) { continue; }
		const FVector Spin = CosmEva::Spin(Ship);
		const auto AddHull = [&](const UStaticMeshComponent* Mesh)
		{
			CosmEva::FBarrier Box;
			if (CosmEva::ReadMesh(Mesh, State.PositionM, Box))
			{
				Box.VelocityMps = CosmEva::VelocityAtHatch(State.VelocityMps, Spin, Box.CentreM - State.PositionM);
				Barriers.Add(Box);
			}
		};
		if (Ship.PartMeshes.IsEmpty()) { AddHull(Ship.BodyMesh); }
		for (const UStaticMeshComponent* Part : Ship.PartMeshes) { AddHull(Part); }
	}
	if (bOrbital) { return; }

	for (TActorIterator<ACosmConstructionSite> It(World); It; ++It)
	{
		if (It->IsHidden() || It->State == EConstructionState::Ghost || It->GetAnchorBody() != Body.Handle) { continue; }
		CosmEva::FBarrier Box;
		if (CosmEva::ReadMesh(It->MeshComp, GetSurfacePlanet() ? GetSurfacePlanet()->GetActorQuat().RotateVector(It->GetAnchorPositionM()) : It->GetAnchorPositionM(), Box)) { Barriers.Add(Box); }
	}
	const auto* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
	for (TActorIterator<ACosmVabHangar> It(World); It; ++It)
	{
		if (It->IsHidden()) { continue; }
		const FVector BaseRelM = Origin->ToUniverseM(It->GetActorLocation()) - Body.UniPosM;
		if (FVector::DistSquared(BaseRelM, Motion.PositionM) > FMath::Square(1000.0)) { continue; }
		TInlineComponentArray<UStaticMeshComponent*> Meshes;
		It->GetComponents(Meshes);
		for (const UStaticMeshComponent* Mesh : Meshes)
		{
			CosmEva::FBarrier Box;
			if (!Mesh->IsVisible() || !CosmEva::ReadMesh(Mesh, BaseRelM, Box)) { continue; }
			// Pavement, markings, the pad and its foundation are represented by the PQS floor.
			const FVector BaseUp = It->GetActorUpVector();
			const double TopM = (BaseUp | (Box.CentreM - BaseRelM))
				+ (Box.Orientation.UnrotateVector(BaseUp).GetAbs() | Box.HalfSizeM);
			if (TopM > 1.6) { Barriers.Add(Box); }
		}
	}
}

bool ACosmEvaCharacter::InitializeAtHatch(AVessel& Ship, const FCosmBodyInfo& Body, ACosmPlanetActor* Planet)
{
	const UCosmOriginSubsystem* Origin = GetWorld()->GetSubsystem<UCosmOriginSubsystem>();
	if (!Origin || !CosmEva::SampleShip(Ship, Body, Planet != nullptr, Motion)) { return false; }

	SurfaceBody = Body.Handle;
	EpochSec = Body.UniverseTimeSec;
	bOrbital = !Planet;
	SurfacePlanet = Planet;
	// The newly possessed suit starts at the hatch epoch, which can precede
	// the first walking tick. Carry that first spin interval as well.
	bHasSurfaceQuat = Planet && Planet->GetPlanetDefinition();
	if (bHasSurfaceQuat)
	{
		SurfaceQuat = UCosmPlanetSceneSubsystem::GetEffectiveRotation(*Planet->GetPlanetDefinition(), EpochSec);
	}
	DepartedShip = &Ship;
	GatherBarriers(Body);

	// Derive an accessible side hatch from the staged assembly, including vehicles
	// with no authored capsule socket. First-person meshes are still solid.
	FBox Bounds(ForceInit);
	const auto AddMesh = [&](const UStaticMeshComponent* Mesh)
	{
		if (!IsValid(Mesh) || !Mesh->GetStaticMesh()) { return; }
		const FTransform Local = Mesh->GetComponentTransform().GetRelativeTransform(Ship.GetActorTransform());
		Bounds += Mesh->GetStaticMesh()->GetBoundingBox().TransformBy(Local);
	};
	if (Ship.PartMeshes.IsEmpty()) { AddMesh(Ship.BodyMesh); }
	for (const UStaticMeshComponent* Part : Ship.PartMeshes) { AddMesh(Part); }
	if (!Bounds.IsValid) { return false; }

	const FVector ShipRelM = Motion.PositionM;
	const FQuat Orientation = Ship.GetPhysicsAttitude();
	const FVector CentreM = Bounds.GetCenter() * 0.01;
	const FVector ExtentM = Bounds.GetExtent() * 0.01;
	const double RadiusM = Capsule->GetUnscaledCapsuleRadius() * 0.01;
	SurfaceUp = bOrbital ? Ship.GetPhysicsUpVector() : ShipRelM.GetSafeNormal();
	for (const FVector& Side : {FVector::RightVector, -FVector::RightVector, FVector::ForwardVector, -FVector::ForwardVector})
	{
		const FVector Out = Orientation.RotateVector(Side);
		FVector HatchM = ShipRelM + Orientation.RotateVector(CentreM + Side * (ExtentM + FVector(0.55)));
		FVector SpawnM = HatchM + Out * 1.5;
		if (Planet)
		{
			FCosmSurfaceSample HatchFloor, SpawnFloor;
			if (!CosmFlightSurface::SampleFloor(*Planet, SurfaceBody, EpochSec, HatchM, HatchFloor)
				|| !CosmFlightSurface::SampleFloor(*Planet, SurfaceBody, EpochSec, SpawnM, SpawnFloor)) { continue; }
			GroundRadiusM = SpawnFloor.DatumRadiusM + SpawnFloor.GetSurfaceHeightM();
			SurfaceUp = SpawnFloor.GetRadialUp();
			SpawnM = SurfaceUp * (GroundRadiusM + CapsuleHalfHeightM);
			HatchM = HatchFloor.GetRadialUp() * (HatchFloor.DatumRadiusM + HatchFloor.GetSurfaceHeightM() + CapsuleHalfHeightM);
		}
		if (!CosmEva::CanBoard((HatchM - SpawnM).Size(), 0.0)
			|| !CosmEva::IsClear(Barriers, SpawnM, SurfaceUp, RadiusM, CapsuleHalfHeightM)
			|| CosmEva::Sweep(Barriers, SpawnM, HatchM, SurfaceUp, RadiusM, CapsuleHalfHeightM).Fraction < 1.0)
		{
			continue;
		}

		HatchLocalM = Orientation.UnrotateVector(HatchM - ShipRelM);
		SurfaceForward = FVector::VectorPlaneProject(-Out, SurfaceUp).GetSafeNormal();
		Motion.PositionM = SpawnM;
		if (bOrbital)
		{
			Motion.VelocityMps = CosmEva::VelocityAtHatch(Motion.VelocityMps, CosmEva::Spin(Ship), SpawnM - ShipRelM) + Out * 0.15;
		}
		SetActorLocationAndRotation(Origin->ToWorldCm(Body.UniPosM + SpawnM),
			FRotationMatrix::MakeFromXZ(SurfaceForward, SurfaceUp).Rotator());
		AddTickPrerequisiteActor(&Ship);
		return true;
	}
	return false;
}

bool ACosmEvaCharacter::SampleHatch(CosmEva::FMotion& Hatch) const
{
	const AVessel* Ship = DepartedShip.Get();
	const auto* Orbit = GetWorld()->GetSubsystem<UCosmOrbitSubsystem>();
	FCosmBodyInfo Body;
	if (!Ship || Ship->HasImpactDamage() || !Orbit || !Orbit->GetBodyInfoAtTime(SurfaceBody, EpochSec, Body)
		|| !CosmEva::SampleShip(*Ship, Body, !bOrbital, Hatch)) { return false; }

	const FVector LeverM = Ship->GetPhysicsAttitude().RotateVector(HatchLocalM);
	Hatch.PositionM += LeverM;
	Hatch.VelocityMps = CosmEva::VelocityAtHatch(Hatch.VelocityMps, CosmEva::Spin(*Ship), LeverM);
	return true;
}

bool ACosmEvaCharacter::CanBoardShip() const
{
	CosmEva::FMotion Hatch;
	return SampleHatch(Hatch) && IsHatchReachable(Hatch);
}

bool ACosmEvaCharacter::IsHatchReachable(const CosmEva::FMotion& Hatch) const
{
	if (!CosmEva::CanBoard((Motion.PositionM - Hatch.PositionM).Size(),
		bOrbital ? (Motion.VelocityMps - Hatch.VelocityMps).Size() : 0.0)) { return false; }
	return CosmEva::Sweep(Barriers, Motion.PositionM, Hatch.PositionM, SurfaceUp, 0.05, 0.05).Fraction >= 1.0;
}

FString ACosmEvaCharacter::GetStatus() const
{
	CosmEva::FMotion Hatch;
	if (!SampleHatch(Hatch)) { return TEXT("EVA   Vessel unavailable"); }
	const FVector ToDoor = Hatch.PositionM - Motion.PositionM;
	const FVector Right = FVector::CrossProduct(SurfaceUp, GetControlRotation().Vector()).GetSafeNormal();
	const double Bearing = FMath::RadiansToDegrees(FMath::Atan2(ToDoor | Right, ToDoor | FVector::CrossProduct(Right, SurfaceUp)));
	const FString Mode = bOrbital
		? FString::Printf(TEXT("PACK  [WASD] thrust  [SPACE/CTRL] up/down  [X] brake  |  relative %.2f m/s"),
			(Motion.VelocityMps - Hatch.VelocityMps).Size())
		: TEXT("WALK  [WASD] move  [SPACE] jump");
	const FString Lift = bOrbital ? FString::Printf(TEXT("  height %+.1f m"), ToDoor | SurfaceUp) : FString();
	return FString::Printf(TEXT("EVA  %s  |  Hatch %.1f m  turn %+.0f deg%s  %s"),
		*Mode, ToDoor.Size(), Bearing, *Lift, IsHatchReachable(Hatch) ? TEXT("[F] board") : TEXT("Approach hatch"));
}
