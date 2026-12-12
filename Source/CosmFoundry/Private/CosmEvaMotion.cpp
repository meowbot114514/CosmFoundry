#include "CosmEvaMotion.h"

void CosmEva::FMotion::Advance(double Seconds, double GM, const FVector& ThrustMps2)
{
	const auto Acceleration = [&]()
	{
		const double R = FMath::Max(PositionM.Size(), 1.0);
		return ThrustMps2 - PositionM * (GM / (R * R * R));
	};
	// Kick-drift-kick keeps a free suit in orbit when the player releases the controls.
	while (Seconds > 0.0)
	{
		const double Dt = FMath::Min(Seconds, 1.0 / 60.0);
		VelocityMps += Acceleration() * (Dt * 0.5);
		PositionM += VelocityMps * Dt;
		VelocityMps += Acceleration() * (Dt * 0.5);
		Seconds -= Dt;
	}
}

void CosmEva::FMotion::ChangeParent(const FCosmBodyInfo& From, const FCosmBodyInfo& To)
{
	check(FMath::IsNearlyEqual(From.UniverseTimeSec, To.UniverseTimeSec, 1.e-6));
	PositionM += From.UniPosM - To.UniPosM;
	VelocityMps += From.UniVelMps - To.UniVelMps;
}

FVector CosmEva::FBarrier::ExpandedExtent(const FVector& Up, double RadiusM, double HalfHeightM) const
{
	return HalfSizeM + FVector(RadiusM)
		+ Orientation.UnrotateVector(Up).GetAbs() * FMath::Max(0.0, HalfHeightM - RadiusM);
}

bool CosmEva::IsClear(TConstArrayView<FBarrier> Obstacles, const FVector& AtM, const FVector& Up, double RadiusM, double HalfHeightM)
{
	for (const FBarrier& Box : Obstacles)
	{
		const FVector Delta = Box.Orientation.UnrotateVector(AtM - Box.CentreM).GetAbs();
		if ((Delta - Box.ExpandedExtent(Up, RadiusM, HalfHeightM)).GetMax() < 0.0)
		{
			return false;
		}
	}
	return true;
}

CosmEva::FContact CosmEva::Sweep(TConstArrayView<FBarrier> Obstacles, const FVector& StartM, const FVector& EndM,
	const FVector& Up, double RadiusM, double HalfHeightM, double Seconds)
{
	FContact Nearest;
	for (const FBarrier& Box : Obstacles)
	{
		const FVector Origin = Box.Orientation.UnrotateVector(StartM + Box.VelocityMps * Seconds - Box.CentreM);
		const FVector Delta = Box.Orientation.UnrotateVector(EndM - Box.CentreM) - Origin;
		const FVector Extent = Box.ExpandedExtent(Up, RadiusM, HalfHeightM);
		double Entry = 0.0;
		double Exit = Nearest.Fraction;
		int32 Axis = INDEX_NONE;
		for (int32 I = 0; I < 3; ++I)
		{
			if (FMath::Abs(Delta[I]) < 1.e-10)
			{
				if (FMath::Abs(Origin[I]) >= Extent[I])
				{
					Exit = -1.0;
					break;
				}
				continue;
			}
			const double A = (-Extent[I] - Origin[I]) / Delta[I];
			const double B = (Extent[I] - Origin[I]) / Delta[I];
			if (FMath::Min(A, B) >= Entry)
			{
				Entry = FMath::Min(A, B);
				Axis = I;
			}
			Exit = FMath::Min(Exit, FMath::Max(A, B));
		}
		// If a new obstacle spawned over the suit, allow the player to move out of it.
		if (Axis != INDEX_NONE && Entry < Exit)
		{
			FVector Normal = FVector::ZeroVector;
			Normal[Axis] = -FMath::Sign(Delta[Axis]);
			Nearest = { Entry, Box.Orientation.RotateVector(Normal), Box.VelocityMps };
		}
	}
	return Nearest;
}
