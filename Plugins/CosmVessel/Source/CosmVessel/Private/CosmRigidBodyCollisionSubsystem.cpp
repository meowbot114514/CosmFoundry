#include "CosmRigidBodyCollisionSubsystem.h"

#include "CosmDebris.h"
#include "CosmRigidBodyCollision.h"
#include "CosmVesselActor.h"
#include "CosmInertia.h"
#include "CosmOrbitSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "Engine/World.h"
#include "EngineUtils.h"

namespace
{
	struct FBodyView
	{
		AVessel* Vessel = nullptr;
		ACosmDebris* Debris = nullptr;
		FVector PosM = FVector::ZeroVector;
		FVector VelMps = FVector::ZeroVector;
		FVector OmegaWorld = FVector::ZeroVector;
		FQuat Attitude = FQuat::Identity;
		FVector CapsuleA = FVector::ZeroVector;
		FVector CapsuleB = FVector::ZeroVector;
		double RadiusM = 0.5;
		double InvMass = 1.0;
		const FCosmInertiaTensor* InvInertiaLocal = nullptr;
		double DebrisInertiaKgM2 = 1.0;
		FVector UniOffsetM = FVector::ZeroVector;
		bool bDebris = false;

		bool IsValid() const { return Vessel != nullptr || Debris != nullptr; }
	};

	double InverseMassAlongDirection(const FBodyView& Body, const FVector& Arm, const FVector& Dir)
	{
		const double Linear = Body.InvMass;
		const FVector RCrossDir = FVector::CrossProduct(Arm, Dir);
		if (Body.bDebris)
		{
			return Linear + RCrossDir.SizeSquared() / FMath::Max(Body.DebrisInertiaKgM2, 0.05);
		}
		if (!Body.InvInertiaLocal)
		{
			return Linear;
		}
		const FVector TorqueLocal = Body.Attitude.UnrotateVector(RCrossDir);
		const FVector OmegaLocal = Body.InvInertiaLocal->Multiply(TorqueLocal);
		return Linear + FVector::DotProduct(TorqueLocal, OmegaLocal);
	}

	FVector VelocityAtPoint(const FBodyView& Body, const FVector& PointM)
	{
		return Body.VelMps + FVector::CrossProduct(Body.OmegaWorld, PointM - Body.PosM);
	}

	void ApplyBodyImpulse(FBodyView& Body, const FVector& ImpulseNs, const FVector& ContactM, bool bWake)
	{
		if (Body.bDebris)
		{
			Body.Debris->ApplyCollisionImpulse(ImpulseNs, ContactM + Body.UniOffsetM);
			return;
		}
		Body.Vessel->ApplyCollisionImpulseAtRelativePointWorld(ImpulseNs, ContactM - Body.PosM);
		if (bWake && Body.Vessel->IsLandedSleeping())
		{
			Body.Vessel->WakeForRigidBodyCollision();
		}
	}

	void TranslateBody(FBodyView& Body, const FVector& DeltaM)
	{
		if (DeltaM.SizeSquared() <= 1.0e-22)
		{
			return;
		}
		if (Body.bDebris)
		{
			Body.Debris->TranslateUniverse(DeltaM);
			Body.PosM += DeltaM;
			return;
		}
		Body.Vessel->TranslateManualRelative(DeltaM);
		Body.PosM += DeltaM;
		if (Body.Vessel->IsLandedSleeping())
		{
			Body.Vessel->WakeForRigidBodyCollision();
		}
	}

	bool ResolvePair(FBodyView& A, FBodyView& B, int32& InOutImpulses, double& InOutLastImpulse)
	{
		if (!A.IsValid() || !B.IsValid())
		{
			return false;
		}
		const FCosmCollisionCapsule CapsuleA{ A.CapsuleA, A.CapsuleB, A.RadiusM };
		const FCosmCollisionCapsule CapsuleB{ B.CapsuleA, B.CapsuleB, B.RadiusM };
		const FCosmCollisionContact Contact = CosmCollideCapsules(CapsuleA, CapsuleB);
		if (!Contact.bHit)
		{
			return false;
		}

		const FVector Normal = Contact.Normal;
		// Midpoint of the two actual surface points, not of the core points.
		// Using core midpoints biases the torque arm toward the overlap centre
		// and makes spinning fragments chatter against each other.
		const FVector PointA = Contact.PointA - Normal * A.RadiusM;
		const FVector PointB = Contact.PointB + Normal * B.RadiusM;
		const FVector ContactPoint = (PointA + PointB) * 0.5;
		const FVector ArmA = ContactPoint - A.PosM;
		const FVector ArmB = ContactPoint - B.PosM;
		const FVector VelA = VelocityAtPoint(A, ContactPoint);
		const FVector VelB = VelocityAtPoint(B, ContactPoint);
		const FVector RelativeVel = VelA - VelB;
		const double NormalSpeed = FVector::DotProduct(RelativeVel, Normal);

		if (NormalSpeed < -1.0e-4)
		{
			const bool bHard = FMath::Abs(NormalSpeed) > 0.5;
			const double Restitution = bHard ? 0.12 : 0.0;
			const double Kn = InverseMassAlongDirection(A, ArmA, Normal)
				+ InverseMassAlongDirection(B, ArmB, Normal);
			double NormalImpulse = Kn > 1.0e-12
				? -(1.0 + Restitution) * NormalSpeed / Kn
				: 0.0;
			NormalImpulse = FMath::Max(0.0, NormalImpulse);

			FVector Tangent = RelativeVel - Normal * NormalSpeed;
			double TangentImpulse = 0.0;
			if (NormalImpulse > 0.0 && Tangent.SizeSquared() > 1.0e-10)
			{
				const FVector TangentDir = Tangent.GetSafeNormal();
				const double Kt = InverseMassAlongDirection(A, ArmA, TangentDir)
					+ InverseMassAlongDirection(B, ArmB, TangentDir);
				if (Kt > 1.0e-12)
				{
					const double Wanted = -FVector::DotProduct(RelativeVel, TangentDir) / Kt;
					const double MaxFriction = 0.55 * NormalImpulse;
					TangentImpulse = FMath::Clamp(Wanted, -MaxFriction, MaxFriction);
				}
			}

			const FVector Impulse = Normal * NormalImpulse
				+ (TangentImpulse != 0.0 ? Tangent.GetSafeNormal() * TangentImpulse : FVector::ZeroVector);
			if (Impulse.SizeSquared() > 1.0e-12)
			{
				ApplyBodyImpulse(A, Impulse, ContactPoint, true);
				ApplyBodyImpulse(B, -Impulse, ContactPoint, true);
				++InOutImpulses;
				InOutLastImpulse = Impulse.Size();
			}
		}

		// Position separation keeps capsule skins from sinking into each other
		// while preserving inverse-mass shares. Apply it gently once the pair
		// is already separating; shoving an outgoing fragment every frame is
		// the visible jitter/ghost after a separation event.
		const double InvSum = A.InvMass + B.InvMass;
		if (InvSum > 1.0e-12 && NormalSpeed <= 0.05)
		{
			constexpr double SlopM = 0.006;
			const double Correction = FMath::Max(0.0, Contact.PenetrationM - SlopM) * 0.55;
			if (Correction > 1.0e-7)
			{
				const FVector Push = Normal * Correction;
				TranslateBody(A, Push * (A.InvMass / InvSum));
				TranslateBody(B, -Push * (B.InvMass / InvSum));
			}
		}
		return true;
	}

	FBodyView MakeVesselView(AVessel& Vessel)
	{
		FBodyView Body;
		Body.Vessel = &Vessel;
		Body.PosM = Vessel.GetManualRelPosM();
		Body.VelMps = Vessel.GetManualLinearVelocityMps();
		Body.OmegaWorld = Vessel.GetManualAngularVelocityWorld();
		Body.Attitude = Vessel.GetManualAttitude();
		Body.InvMass = 1.0 / FMath::Max(Vessel.GetWetMassKg(), 1.0);
		Body.InvInertiaLocal = &Vessel.GetInverseInertiaTensorLocalKgM2();
		FVector LocalA, LocalB;
		double Radius = 0.5;
		Vessel.BuildCollisionCapsuleLocal(LocalA, LocalB, Radius);
		Body.CapsuleA = Body.PosM + Body.Attitude.RotateVector(LocalA);
		Body.CapsuleB = Body.PosM + Body.Attitude.RotateVector(LocalB);
		Body.RadiusM = Radius;
		return Body;
	}

	bool MakeDebrisView(ACosmDebris& Debris, const FCosmBodyInfo& Info, FBodyView& OutBody)
	{
		if (!Debris.IsDebrisActive() || Debris.GetAgeSec() < 0.25 || Debris.GetBodyHandle() != Info.Handle)
		{
			return false;
		}
		FBodyView Body;
		Body.Debris = &Debris;
		Body.UniOffsetM = Info.UniPosM;
		Body.PosM = Debris.GetUniversePosM() - Info.UniPosM;
		Body.VelMps = Debris.GetUniverseVelMps() - Info.UniVelMps;
		Body.OmegaWorld = Debris.GetSpinRad();
		Body.Attitude = Debris.GetUniverseAttitude();
		Body.InvMass = 1.0 / FMath::Max(Debris.GetMassKg(), 1.0);
		Body.DebrisInertiaKgM2 = FMath::Max(Debris.GetInertiaKgM2(), 0.05);
		const double HalfLen = Debris.GetCapsuleHalfLengthM();
		const FVector Axis = Body.Attitude.RotateVector(FVector::UpVector);
		Body.CapsuleA = Body.PosM - Axis * HalfLen;
		Body.CapsuleB = Body.PosM + Axis * HalfLen;
		Body.RadiusM = Debris.GetCapsuleRadiusM();
		Body.bDebris = true;
		OutBody = Body;
		return true;
	}

	bool IsVesselCollidable(const AVessel& Vessel)
	{
		return IsValid(&Vessel) && !Vessel.IsHidden() && !Vessel.IsOnRails() && !Vessel.IsDocked()
			&& !Vessel.IsActorBeingDestroyed();
	}
}

void UCosmRigidBodyCollisionSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Collection.InitializeDependency<UCosmOrbitSubsystem>();
	PostActorTickHandle = FWorldDelegates::OnWorldPostActorTick.AddUObject(
		this, &UCosmRigidBodyCollisionSubsystem::HandlePostActorTick);
}

void UCosmRigidBodyCollisionSubsystem::Deinitialize()
{
	FWorldDelegates::OnWorldPostActorTick.Remove(PostActorTickHandle);
	PostActorTickHandle.Reset();
	Super::Deinitialize();
}

bool UCosmRigidBodyCollisionSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UCosmRigidBodyCollisionSubsystem::HandlePostActorTick(
	UWorld* World, ELevelTick TickType, float DeltaSeconds)
{
	if (World != GetWorld() || World == nullptr || TickType == LEVELTICK_TimeOnly
		|| !World->HasBegunPlay() || World->IsPaused() || DeltaSeconds <= 0.0f)
	{
		return;
	}
	ResolveCollisions(DeltaSeconds);
}

void UCosmRigidBodyCollisionSubsystem::ResolveCollisions(float DeltaSeconds)
{
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!World || !Orbit)
	{
		return;
	}

	TArray<AVessel*> Vessels;
	for (TActorIterator<AVessel> It(World); It; ++It)
	{
		if (IsVesselCollidable(**It))
		{
			Vessels.Add(*It);
		}
	}
	Vessels.Sort([](const AVessel& A, const AVessel& B) { return A.GetUniqueID() < B.GetUniqueID(); });

	TArray<ACosmDebris*> DebrisPieces;
	for (TActorIterator<ACosmDebris> It(World); It; ++It)
	{
		if (It->IsDebrisActive() && It->GetAgeSec() >= 0.25)
		{
			DebrisPieces.Add(*It);
		}
	}
	DebrisPieces.Sort([](const ACosmDebris& A, const ACosmDebris& B) { return A.GetUniqueID() < B.GetUniqueID(); });

	int32 Impulses = 0;
	int32 Contacts = 0;
	double LastImpulse = 0.0;
	UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>();
	const double NowSec = Time ? Time->GetUniverseTime() : World->GetTimeSeconds();

	// Vessel <-> vessel (skip docked assemblies; they already move as one hull).
	for (int32 I = 0; I < Vessels.Num(); ++I)
	{
		AVessel& ShipA = *Vessels[I];
		FBodyView BodyA = MakeVesselView(ShipA);
		for (int32 J = I + 1; J < Vessels.Num(); ++J)
		{
			AVessel& ShipB = *Vessels[J];
			if (ShipA.GetVelocityReferenceBody() != ShipB.GetVelocityReferenceBody())
			{
				continue;
			}
			if (ShipA.IsSeparatingFrom(&ShipB, NowSec) || ShipB.IsSeparatingFrom(&ShipA, NowSec))
			{
				continue;
			}
			// A launch-clamped stack is held rigid by its pad supports; a freshly
			// detached stage resting directly below it must not shove the clamped
			// parent awake and make the upper stage drop.
			if (ShipA.IsLaunchClamped() || ShipB.IsLaunchClamped())
			{
				continue;
			}
			FBodyView BodyB = MakeVesselView(ShipB);
			if (ResolvePair(BodyA, BodyB, Impulses, LastImpulse))
			{
				++Contacts;
				BodyA = MakeVesselView(ShipA);
			}
		}
	}

	// Vessel <-> detached rigid pieces.
	for (int32 I = 0; I < Vessels.Num(); ++I)
	{
		AVessel& Ship = *Vessels[I];
		FBodyView ShipView = MakeVesselView(Ship);
		const FCosmBodyHandle ShipBody = Ship.GetVelocityReferenceBody();
		const double ShipEpochSec = Ship.GetStateUniverseTimeSec() >= 0.0
			? Ship.GetStateUniverseTimeSec() : NowSec;
		FCosmBodyInfo Info;
		const bool bHasInfo = Orbit->GetBodyInfoAtTime(ShipBody, ShipEpochSec, Info);
		if (!bHasInfo)
		{
			continue;
		}
		for (int32 J = 0; J < DebrisPieces.Num(); ++J)
		{
			ACosmDebris* Piece = DebrisPieces[J];
			if (!Piece || Piece->GetBodyHandle() != ShipBody
				|| Piece->IsCollisionIgnoredWith(Ship))
			{
				continue;
			}
			FBodyView DebrisView;
			if (!MakeDebrisView(*Piece, Info, DebrisView))
			{
				continue;
			}
			if (ResolvePair(ShipView, DebrisView, Impulses, LastImpulse))
			{
				++Contacts;
				// Reflect updated vessel state for further contacts this frame.
				ShipView = MakeVesselView(Ship);
			}
		}
	}

	// Debris <-> debris within the same SOI body.
	for (int32 I = 0; I < DebrisPieces.Num(); ++I)
	{
		ACosmDebris* PieceA = DebrisPieces[I];
		if (!PieceA)
		{
			continue;
		}
		FCosmBodyInfo Info;
		if (!Orbit->GetBodyInfoAtTime(PieceA->GetBodyHandle(), NowSec, Info))
		{
			continue;
		}
		FBodyView BodyA;
		if (!MakeDebrisView(*PieceA, Info, BodyA))
		{
			continue;
		}
		for (int32 J = I + 1; J < DebrisPieces.Num(); ++J)
		{
			ACosmDebris* PieceB = DebrisPieces[J];
			if (!PieceB || PieceB->GetBodyHandle() != PieceA->GetBodyHandle()
				|| PieceA->IsCollisionIgnoredWith(*PieceB))
			{
				continue;
			}
			FBodyView BodyB;
			if (MakeDebrisView(*PieceB, Info, BodyB))
			{
				ResolvePair(BodyA, BodyB, Impulses, LastImpulse);
				MakeDebrisView(*PieceA, Info, BodyA);
			}
		}
	}

	// Collision impulses are applied after actor ticks; publish the corrected
	// debris pose now so this frame draws the solved position instead of a
	// one-frame-late ghost that visibly trails every contact.
	for (ACosmDebris* Piece : DebrisPieces)
	{
		if (Piece && Piece->IsDebrisActive())
		{
			Piece->SyncVisualTransform();
		}
	}

	LastContactCount = Contacts;
	if (Impulses > 0)
	{
		TotalImpulseCount += Impulses;
		LastImpulseNs = LastImpulse;
	}
}
