#pragma once

#include "CosmContact.h"
#include "CosmInertia.h"

namespace CosmSurfaceContact
{
	// Axial scale for a deployed analytic leg. Apply it both to cooked
	// vertices and to the local support direction at the Chaos handoff.
	inline double LegAxialScale(double HalfHeightM, double StrokeM)
	{
		return HalfHeightM > UE_SMALL_NUMBER ? 1.0 + StrokeM / (2.0 * HalfHeightM) : 1.0;
	}

	// All vectors use the same planet-centred inertial axes, in SI units.
	inline FVector VelocityAtOffset(const FVector& VelocityMps, const FVector& OmegaRadS, const FVector& OffsetM)
	{
		return VelocityMps + FVector::CrossProduct(OmegaRadS, OffsetM);
	}

	inline FCosmContactMaterial GroundPair(const FCosmContactMaterial& Part, bool bDeck)
	{
		// Effective dry contacts for game tuning. Terrain and deck use the
		// same geometric-mean rule as the manual constraint solver.
		FCosmContactMaterial Ground;
		Ground.FrictionStatic = bDeck ? 0.95 : 0.8;
		Ground.FrictionDynamic = bDeck ? 0.78 : 0.62;
		Ground.Restitution = 0.3;
		return CosmContact::CombineMaterials(Part, Ground);
	}

	struct FSupport
	{
		int32 PartIndex = INDEX_NONE;
		FVector ArmM = FVector::ZeroVector;
		FVector Normal = FVector::UpVector;
		FCosmContactMaterial Material;
		double LoadN = 0.0;
		FVector TangentImpulseNs = FVector::ZeroVector;
	};

	// Chaos owns the normal collision. Only solve tangent impulses here:
	// the velocity of a freshly cooked or rebased kinematic mesh is not a
	// reliable substitute for the physical surface velocity. Project the
	// accumulated impulse, so each contact spends its friction budget once.
	inline void SolveFriction(TArrayView<FSupport> Supports, double Dt, double MassKg,
		const FQuat& Attitude, const FCosmInertiaTensor& InvInertiaLocal,
		FVector RelativeVelocityMps, FVector RelativeOmegaRadS)
	{
		if (Dt <= UE_SMALL_NUMBER || MassKg <= UE_SMALL_NUMBER || Supports.IsEmpty()) { return; }
		// Three non-collinear resting supports constrain pitch and roll. Chaos
		// can still report small corrective angular velocities at such a rest.
		// Feeding them back as rolling slip would drive a tall hull sideways.
		// Keep yaw free and retain full angular response on edges and tips.
		FVector BracedNormal = FVector::ZeroVector;
		if (Supports.Num() >= 3)
		{
			const FVector N = Supports[0].Normal;
			const FVector Span = Supports[1].ArmM - Supports[0].ArmM;
			bool bPlanar = true;
			bool bArea = false;
			for (const FSupport& Point : Supports)
			{
				const FVector Delta = Point.ArmM - Supports[0].ArmM;
				bArea |= FMath::Abs(N | FVector::CrossProduct(Span, Delta)) > 1.e-4;
				bPlanar &= Point.LoadN > 0.0 && (N | Point.Normal) > 0.9999
					&& FMath::Abs(N | Delta) < 0.02
					&& FMath::Abs(N | FVector::CrossProduct(RelativeOmegaRadS, Delta)) < 0.02;
			}
			if (bPlanar && bArea)
			{
				BracedNormal = N;
				RelativeOmegaRadS = N * (N | RelativeOmegaRadS);
			}
		}
		auto InverseInertia = [&](FVector Momentum)
		{
			if (!BracedNormal.IsZero()) { Momentum = BracedNormal * (BracedNormal | Momentum); }
			const FVector Delta = Attitude.RotateVector(InvInertiaLocal.Multiply(Attitude.UnrotateVector(Momentum)));
			return BracedNormal.IsZero() ? Delta : BracedNormal * (BracedNormal | Delta);
		};
		for (int32 Iteration = 0; Iteration < 6; ++Iteration)
		{
			for (FSupport& Point : Supports)
			{
				if (Point.LoadN <= 0.0) { continue; }
				const FVector Slip = FVector::VectorPlaneProject(
					VelocityAtOffset(RelativeVelocityMps, RelativeOmegaRadS, Point.ArmM), Point.Normal);
				const double Speed = Slip.Size();
				if (Speed < 1.e-7) { continue; }
				const FVector Direction = Slip / Speed;
				const FVector Lever = FVector::CrossProduct(Point.ArmM, Direction);
				const double K = 1.0 / MassKg + FVector::DotProduct(Lever, InverseInertia(Lever));
				if (K <= 0.0) { continue; }
				const FVector Stop = Point.TangentImpulseNs - Slip / K;
				const double NormalNs = Point.LoadN * Dt;
				const double StaticLimit = Point.Material.FrictionStatic * NormalNs;
				const double SlidingLimit = FMath::Min(Point.Material.FrictionDynamic, Point.Material.FrictionStatic) * NormalNs;
				const FVector Next = Stop.SizeSquared() <= FMath::Square(StaticLimit)
					? Stop : Stop.GetClampedToMaxSize(SlidingLimit);
				const FVector Delta = Next - Point.TangentImpulseNs;
				Point.TangentImpulseNs = Next;
				RelativeVelocityMps += Delta / MassKg;
				RelativeOmegaRadS += InverseInertia(FVector::CrossProduct(Point.ArmM, Delta));
			}
		}
	}
}
