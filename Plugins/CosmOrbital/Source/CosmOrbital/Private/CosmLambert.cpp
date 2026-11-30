#include "CosmLambert.h"

namespace
{
	double StumpffC(double Z)
	{
		if (Z > 1.0e-6)
		{
			const double S = FMath::Sqrt(Z);
			return (1.0 - FMath::Cos(S)) / Z;
		}
		if (Z < -1.0e-6)
		{
			const double S = FMath::Sqrt(-Z);
			return (FMath::Cosh(S) - 1.0) / (-Z);
		}
		return 0.5 - Z / 24.0 + Z * Z / 720.0;
	}

	double StumpffS(double Z)
	{
		if (Z > 1.0e-6)
		{
			const double S = FMath::Sqrt(Z);
			return (S - FMath::Sin(S)) / (S * S * S);
		}
		if (Z < -1.0e-6)
		{
			const double S = FMath::Sqrt(-Z);
			return (FMath::Sinh(S) - S) / (S * S * S);
		}
		return 1.0 / 6.0 - Z / 120.0 + Z * Z / 5040.0;
	}
}

namespace CosmLambert
{
	bool LambertVelocities(
		const FVector& R1,
		const FVector& R2,
		double TimeOfFlightSec,
		double Mu,
		double TransferAngleRad,
		FVector& OutV1,
		FVector& OutV2)
	{
		OutV1 = FVector::ZeroVector;
		OutV2 = FVector::ZeroVector;

		const double R1Mag = R1.Size();
		const double R2Mag = R2.Size();
		if (Mu <= 0.0 || TimeOfFlightSec <= 1.0
			|| R1Mag < 1.0 || R2Mag < 1.0)
		{
			return false;
		}
		const double SinD = FMath::Sin(TransferAngleRad);
		const double CosD = FMath::Cos(TransferAngleRad);
		const double OneMinusCos = 1.0 - CosD;
		if (FMath::Abs(SinD) < 1.0e-3 || OneMinusCos < 1.0e-9)
		{
			// Collinear geometry has no unique transfer plane; the caller
			// scans other departure/arrival pairs.
			return false;
		}
		const double A = SinD * FMath::Sqrt(R1Mag * R2Mag / OneMinusCos);

		double Lo = -4.0 * UE_DOUBLE_PI * UE_DOUBLE_PI;
		double Hi = 4.0 * UE_DOUBLE_PI * UE_DOUBLE_PI - 0.5;
		double Z = 0.0;
		double Y = 1.0;
		double C = 0.5;
		double S = 1.0 / 6.0;
		for (int32 Iter = 0; Iter < 120; ++Iter)
		{
			Z = 0.5 * (Lo + Hi);
			C = StumpffC(Z);
			S = StumpffS(Z);
			if (!FMath::IsFinite(C) || C <= 1.0e-9)
			{
				Lo = Z;
				continue;
			}
			Y = R1Mag + R2Mag + A * (Z * S - 1.0) / FMath::Sqrt(C);
			if (A > 0.0 && Y <= 0.0)
			{
				Lo = Z;
				continue;
			}
			const double Chi = FMath::Sqrt(Y / C);
			const double Dt = (Chi * Chi * Chi * S + A * FMath::Sqrt(Y))
				/ FMath::Sqrt(Mu);
			if (!FMath::IsFinite(Dt))
			{
				Lo = Z;
				continue;
			}
			if (FMath::Abs(Dt - TimeOfFlightSec)
				<= FMath::Max(TimeOfFlightSec * 1.0e-6, 1.0e-4))
			{
				break;
			}
			if (Dt < TimeOfFlightSec)
			{
				Lo = Z;
			}
			else
			{
				Hi = Z;
			}
		}

		C = StumpffC(Z);
		S = StumpffS(Z);
		Y = R1Mag + R2Mag + A * (Z * S - 1.0)
			/ FMath::Sqrt(FMath::Max(C, 1.0e-9));
		if (!FMath::IsFinite(Y) || Y <= 0.0)
		{
			return false;
		}
		const double ChiCheck = FMath::Sqrt(Y / FMath::Max(C, 1.0e-9));
		const double DtCheck = (ChiCheck * ChiCheck * ChiCheck * S
			+ A * FMath::Sqrt(Y)) / FMath::Sqrt(Mu);
		if (!FMath::IsFinite(DtCheck)
			|| FMath::Abs(DtCheck - TimeOfFlightSec)
				> FMath::Max(TimeOfFlightSec * 1.0e-4, 1.0))
		{
			// Bisection hit a guard or the requested arc is outside the
			// single-revolution branch.
			return false;
		}

		const double F = 1.0 - Y / R1Mag;
		const double G = A * FMath::Sqrt(Y / Mu);
		const double Gdot = 1.0 - Y / R2Mag;
		if (!FMath::IsFinite(G) || FMath::Abs(G) < 1.0e-9)
		{
			return false;
		}
		OutV1 = (R2 - R1 * F) / G;
		OutV2 = (R2 * Gdot - R1) / G;
		return FMath::IsFinite(OutV1.X) && FMath::IsFinite(OutV1.Y)
			&& FMath::IsFinite(OutV1.Z) && FMath::IsFinite(OutV2.X)
			&& FMath::IsFinite(OutV2.Y) && FMath::IsFinite(OutV2.Z);
	}
}
