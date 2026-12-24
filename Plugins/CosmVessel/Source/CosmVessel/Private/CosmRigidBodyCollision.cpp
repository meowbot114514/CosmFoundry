#include "CosmRigidBodyCollision.h"

void CosmLSSegmentSegmentClosest(
	const FVector& P1, const FVector& Q1, const FVector& P2, const FVector& Q2,
	FVector& OutC1, FVector& OutC2)
{
	const FVector D1 = Q1 - P1;
	const FVector D2 = Q2 - P2;
	const FVector R = P1 - P2;
	const double A = FVector::DotProduct(D1, D1);
	const double E = FVector::DotProduct(D2, D2);
	const double F = FVector::DotProduct(D2, R);
	double S = 0.0;
	double T = 0.0;

	if (A <= 1.0e-18 && E <= 1.0e-18)
	{
		OutC1 = P1;
		OutC2 = P2;
		return;
	}
	if (A <= 1.0e-18)
	{
		S = 0.0;
		T = FMath::Clamp(F / E, 0.0, 1.0);
	}
	else
	{
		const double C = FVector::DotProduct(D1, R);
		if (E <= 1.0e-18)
		{
			T = 0.0;
			S = FMath::Clamp(-C / A, 0.0, 1.0);
		}
		else
		{
			const double B = FVector::DotProduct(D1, D2);
			const double Denom = A * E - B * B;
			S = Denom > 1.0e-12
				? FMath::Clamp((B * F - C * E) / Denom, 0.0, 1.0)
				: 0.0;
			T = (B * S + F) / E;
			if (T < 0.0)
			{
				T = 0.0;
				S = FMath::Clamp(-C / A, 0.0, 1.0);
			}
			else if (T > 1.0)
			{
				T = 1.0;
				S = FMath::Clamp((B - C) / A, 0.0, 1.0);
			}
		}
	}
	OutC1 = P1 + D1 * S;
	OutC2 = P2 + D2 * T;
}

FCosmCollisionContact CosmCollideCapsules(
	const FCosmCollisionCapsule& A, const FCosmCollisionCapsule& B)
{
	FCosmCollisionContact Contact;
	FVector C1, C2;
	CosmLSSegmentSegmentClosest(A.A, A.B, B.A, B.B, C1, C2);
	const FVector Delta = C1 - C2;
	const double Dist = Delta.Size();
	const double SumR = FMath::Max(A.RadiusM, 0.0) + FMath::Max(B.RadiusM, 0.0);
	Contact.DistanceM = Dist;
	Contact.PointA = C1;
	Contact.PointB = C2;
	Contact.PenetrationM = SumR - Dist;
	Contact.bHit = Contact.PenetrationM > 0.0;
	if (Contact.bHit)
	{
		Contact.Normal = Dist > 1.0e-9
			? Delta / Dist
			: (FVector::UpVector);
	}
	return Contact;
}
