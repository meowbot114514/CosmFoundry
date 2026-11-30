#include "CosmNoise.h"

namespace
{
	// ---- integer hash (used instead of a permutation table: stateless & thread safe) ----
	FORCEINLINE uint32 HashCorner(int32 X, int32 Y, int32 Z, int32 Seed)
	{
		uint32 H = static_cast<uint32>(X) * 374761393u
			^ static_cast<uint32>(Y) * 668265263u
			^ static_cast<uint32>(Z) * 2246822519u;
		H = (H ^ static_cast<uint32>(Seed) * 3266489917u) + 0x9E3779B9u;
		H = (H ^ (H >> 13u)) * 1274126177u;
		H ^= H >> 16u;
		return H;
	}

	// 12 classic simplex gradients (Gustavson), chosen by hash % 12.
	FORCEINLINE void Grad3(int32 Hash, double& GX, double& GY, double& GZ)
	{
		switch (Hash % 12)
		{
		case 0:  GX = 1;  GY = 1;  GZ = 0;  break;
		case 1:  GX = -1; GY = 1;  GZ = 0;  break;
		case 2:  GX = 1;  GY = -1; GZ = 0;  break;
		case 3:  GX = -1; GY = -1; GZ = 0;  break;
		case 4:  GX = 1;  GY = 0;  GZ = 1;  break;
		case 5:  GX = -1; GY = 0;  GZ = 1;  break;
		case 6:  GX = 1;  GY = 0;  GZ = -1; break;
		case 7:  GX = -1; GY = 0;  GZ = -1; break;
		case 8:  GX = 0;  GY = 1;  GZ = 1;  break;
		case 9:  GX = 0;  GY = -1; GZ = 1;  break;
		case 10: GX = 0;  GY = 1;  GZ = -1; break;
		default: GX = 0;  GY = -1; GZ = -1; break;
		}
	}

	FORCEINLINE double CornerContribution(double X0, double Y0, double Z0, double GX, double GY, double GZ)
	{
		const double T = 0.6 - X0 * X0 - Y0 * Y0 - Z0 * Z0; // 0.6 keeps gradients continuous for 3D simplex
		if (T <= 0.0)
		{
			return 0.0;
		}
		const double TT = T * T;
		return TT * TT * (GX * X0 + GY * Y0 + GZ * Z0);
	}
}

double CosmNoise::Simplex3(double X, double Y, double Z, int32 Seed)
{
	// Skewing factors for 3D simplex.
	constexpr double F3 = 1.0 / 3.0;
	constexpr double G3 = 1.0 / 6.0;

	const double S = (X + Y + Z) * F3;
	const int32 I = FMath::FloorToInt32(X + S);
	const int32 J = FMath::FloorToInt32(Y + S);
	const int32 K = FMath::FloorToInt32(Z + S);

	const double T = (I + J + K) * G3;
	const double X0 = X - (I - T);
	const double Y0 = Y - (J - T);
	const double Z0 = Z - (K - T);

	// Rank the simplex corners.
	int32 I1, J1, K1, I2, J2, K2;
	if (X0 >= Y0)
	{
		if (Y0 >= Z0)      { I1 = 1; J1 = 0; K1 = 0; I2 = 1; J2 = 1; K2 = 0; }
		else if (X0 >= Z0) { I1 = 1; J1 = 0; K1 = 0; I2 = 1; J2 = 0; K2 = 1; }
		else               { I1 = 0; J1 = 0; K1 = 1; I2 = 1; J2 = 0; K2 = 1; }
	}
	else
	{
		if (Y0 < Z0)       { I1 = 0; J1 = 0; K1 = 1; I2 = 0; J2 = 1; K2 = 1; }
		else if (X0 < Z0)  { I1 = 0; J1 = 1; K1 = 0; I2 = 0; J2 = 1; K2 = 1; }
		else               { I1 = 0; J1 = 1; K1 = 0; I2 = 1; J2 = 1; K2 = 0; }
	}

	const double X1 = X0 - I1 + G3;
	const double Y1 = Y0 - J1 + G3;
	const double Z1 = Z0 - K1 + G3;
	const double X2 = X0 - I2 + 2.0 * G3;
	const double Y2 = Y0 - J2 + 2.0 * G3;
	const double Z2 = Z0 - K2 + 2.0 * G3;
	const double X3 = X0 - 1.0 + 3.0 * G3;
	const double Y3 = Y0 - 1.0 + 3.0 * G3;
	const double Z3 = Z0 - 1.0 + 3.0 * G3;

	double GX, GY, GZ;

	Grad3(static_cast<int32>(HashCorner(I, J, K, Seed)), GX, GY, GZ);
	const double N0 = CornerContribution(X0, Y0, Z0, GX, GY, GZ);

	Grad3(static_cast<int32>(HashCorner(I + I1, J + J1, K + K1, Seed)), GX, GY, GZ);
	const double N1 = CornerContribution(X1, Y1, Z1, GX, GY, GZ);

	Grad3(static_cast<int32>(HashCorner(I + I2, J + J2, K + K2, Seed)), GX, GY, GZ);
	const double N2 = CornerContribution(X2, Y2, Z2, GX, GY, GZ);

	Grad3(static_cast<int32>(HashCorner(I + 1, J + 1, K + 1, Seed)), GX, GY, GZ);
	const double N3 = CornerContribution(X3, Y3, Z3, GX, GY, GZ);

	// 32 scales simplex back to roughly [-1,1].
	return 32.0 * (N0 + N1 + N2 + N3);
}

double CosmNoise::Ridged3(const FVector& P, int32 Octaves, double Lacunarity, double Gain, int32 Seed)
{
	double Sum = 0.0;
	double Amp = 1.0;
	double Freq = 1.0;
	double Prev = 1.0;
	for (int32 O = 0; O < Octaves; ++O)
	{
		const double N = 1.0 - FMath::Abs(Simplex3(P.X * Freq, P.Y * Freq, P.Z * Freq, Seed + O * 131));
		const double Weighted = N * N * Prev;
		Prev = FMath::Min(FMath::Max(N, 0.0), 1.0);
		Sum += Weighted * Amp;
		Freq *= Lacunarity;
		Amp *= Gain;
	}
	return FMath::Clamp(Sum, 0.0, 1.0);
}

double CosmNoise::Billow3(const FVector& P, int32 Octaves, double Lacunarity, double Gain, int32 Seed)
{
	double Sum = 0.0;
	double Amp = 1.0;
	double Freq = 1.0;
	double Norm = 0.0;
	for (int32 O = 0; O < Octaves; ++O)
	{
		const double N = FMath::Abs(Simplex3(P.X * Freq, P.Y * Freq, P.Z * Freq, Seed + O * 131));
		Sum += N * Amp;
		Norm += Amp;
		Freq *= Lacunarity;
		Amp *= Gain;
	}
	return Sum / FMath::Max(Norm, 1.0);
}

double UCosmNoiseStackDef::FBM3(const FVector& P, int32 Octaves, double Lacunarity, double Gain, int32 Seed)
{
	double Sum = 0.0;
	double Amp = 1.0;
	double Freq = 1.0;
	double Norm = 0.0;
	for (int32 O = 0; O < Octaves; ++O)
	{
		Sum += CosmNoise::Simplex3(P.X * Freq, P.Y * Freq, P.Z * Freq, Seed + O * 131) * Amp;
		Norm += Amp;
		Freq *= Lacunarity;
		Amp *= Gain;
	}
	return FMath::Clamp(Sum / FMath::Max(Norm, 1.0), -1.0, 1.0);
}

double CosmNoise::CraterField(const FVector& P, double Frequency, int32 Seed)
{
	if (Frequency <= 0.0)
	{
		return 0.0;
	}
	const double FS = Frequency;
	const FIntVector Base(
		FMath::FloorToInt32(P.X * FS),
		FMath::FloorToInt32(P.Y * FS),
		FMath::FloorToInt32(P.Z * FS));

	double Result = 0.0;
	for (int32 DX = -1; DX <= 1; ++DX)
	{
		for (int32 DY = -1; DY <= 1; ++DY)
		{
			for (int32 DZ = -1; DZ <= 1; ++DZ)
			{
				const int32 CX = Base.X + DX;
				const int32 CY = Base.Y + DY;
				const int32 CZ = Base.Z + DZ;

				const uint32 H = HashCorner(CX, CY, CZ, Seed ^ 0x9E3779B9u);
				// ~35% of cells carry a crater.
				if ((H & 0xFFu) > 90u)
				{
					continue;
				}

				// Crater center somewhere inside the cell.
				const FVector Center(
					(static_cast<double>(CX) + (H & 0xFFu) / 255.0) / FS,
					(static_cast<double>(CY) + ((H >> 8) & 0xFFu) / 255.0) / FS,
					(static_cast<double>(CZ) + ((H >> 16) & 0xFFu) / 255.0) / FS);

				const double D = FVector::Dist(P, Center) * FS;
				const double R = 0.25 + ((H >> 24) & 0x3Fu) / 255.0;
				if (D > R * 1.45)
				{
					continue;
				}

				const double X = D / FMath::Max(R, 1e-4);
				if (X < 1.0)
				{
					// Bowl: smooth depression.
					Result -= (1.0 - X * X) * 0.85;
					// Rim: small raised lip just outside the bowl edge.
					const double Rim = X - 1.05;
					Result += FMath::Exp(-Rim * Rim / 0.01) * 0.30;
				}
				else
				{
					const double Rim = X - 1.05;
					Result += FMath::Exp(-Rim * Rim / 0.01) * 0.30;
				}
			}
		}
	}
	return FMath::Clamp(Result, -1.0, 1.0);
}

double UCosmNoiseStackDef::EvalHeightMeters(const FVector& UnitDir) const
{
	double Height = 0.0;
	for (const FCosmNoiseLayer& Layer : Layers)
	{
		if (!Layer.bEnabled)
		{
			continue;
		}

		FVector P = UnitDir * Layer.Frequency;
		if (Layer.WarpAmount > 0.0)
		{
			const int32 WSeed = static_cast<int32>(BaseSeed) + Layer.SeedOffset + 777;
			const double WX = CosmNoise::Simplex3(P.X * 0.5 + 11.3, P.Y * 0.5 + 17.7, P.Z * 0.5 + 23.1, WSeed);
			const double WY = CosmNoise::Simplex3(P.X * 0.5 + 41.2, P.Y * 0.5 + 13.9, P.Z * 0.5 + 19.3, WSeed + 1);
			const double WZ = CosmNoise::Simplex3(P.X * 0.5 + 71.6, P.Y * 0.5 + 53.4, P.Z * 0.5 + 37.8, WSeed + 2);
			P += FVector(WX, WY, WZ) * Layer.WarpAmount;
		}

		const int32 Seed = static_cast<int32>(BaseSeed) + Layer.SeedOffset;

		double Sample = 0.0;
		switch (Layer.Type)
		{
		case ECosmNoiseType::FBM:
			Sample = FBM3(P, Layer.Octaves, Layer.Lacunarity, Layer.Gain, Seed);
			break;
		case ECosmNoiseType::Ridged:
			Sample = CosmNoise::Ridged3(P, Layer.Octaves, Layer.Lacunarity, Layer.Gain, Seed) * 2.0 - 1.0;
			break;
		case ECosmNoiseType::Billow:
			Sample = CosmNoise::Billow3(P, Layer.Octaves, Layer.Lacunarity, Layer.Gain, Seed) * 2.0 - 1.0;
			break;
		case ECosmNoiseType::Crater:
			Sample = CosmNoise::CraterField(P, Layer.Frequency, Seed);
			break;
		case ECosmNoiseType::Constant:
			Sample = 1.0;
			break;
		default:
			Sample = 0.0;
			break;
		}

		Height += Sample * Layer.Amplitude + Layer.BaseOffset;
	}
	return Height;
}
