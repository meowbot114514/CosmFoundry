#include "CosmNoise.h"
#include "CosmLayerNoise.h"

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

	FORCEINLINE double CornerContribution(double X0, double Y0, double Z0, double GX, double GY, double GZ, double Cutoff)
	{
		const double T = Cutoff - X0 * X0 - Y0 * Y0 - Z0 * Z0;
		if (T <= 0.0)
		{
			return 0.0;
		}
		const double TT = T * T;
		return TT * TT * (GX * X0 + GY * Y0 + GZ * Z0);
	}
}

template<bool Layered>
static double SampleSimplex(double X, double Y, double Z, int32 Seed)
{
	// A corner can leave the tetrahedron at squared distance 1/2. A larger
	// support creates steps in the one-metre normal even on smooth terrain.
	constexpr double Cutoff = Layered ? 0.5 : 0.6;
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
	const double N0 = CornerContribution(X0, Y0, Z0, GX, GY, GZ, Cutoff);

	Grad3(static_cast<int32>(HashCorner(I + I1, J + J1, K + K1, Seed)), GX, GY, GZ);
	const double N1 = CornerContribution(X1, Y1, Z1, GX, GY, GZ, Cutoff);

	Grad3(static_cast<int32>(HashCorner(I + I2, J + J2, K + K2, Seed)), GX, GY, GZ);
	const double N2 = CornerContribution(X2, Y2, Z2, GX, GY, GZ, Cutoff);

	Grad3(static_cast<int32>(HashCorner(I + 1, J + 1, K + 1, Seed)), GX, GY, GZ);
	const double N3 = CornerContribution(X3, Y3, Z3, GX, GY, GZ, Cutoff);

	return (Layered ? 76.0 : 32.0) * (N0 + N1 + N2 + N3);
}

double CosmNoise::Simplex3(double X, double Y, double Z, int32 Seed)
{
	return SampleSimplex<false>(X, Y, Z, Seed);
}

double CosmLayerNoise::Sample(double X, double Y, double Z, int32 Seed)
{
	return SampleSimplex<true>(X, Y, Z, Seed);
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

template<bool Layered>
static double SampleFractal(const FVector& P, int32 Octaves, double Lacunarity, double Gain, int32 Seed)
{
	double Sum = 0.0;
	double Amp = 1.0;
	double Freq = 1.0;
	double Norm = 0.0;
	for (int32 O = 0; O < Octaves; ++O)
	{
		Sum += SampleSimplex<Layered>(P.X * Freq, P.Y * Freq, P.Z * Freq, Seed + O * 131) * Amp;
		Norm += Amp;
		Freq *= Lacunarity;
		Amp *= Gain;
	}
	return FMath::Clamp(Sum / FMath::Max(Norm, 1.0), -1.0, 1.0);
}

double UCosmNoiseStackDef::FBM3(const FVector& P, int32 Octaves, double Lacunarity, double Gain, int32 Seed)
{
	return SampleFractal<false>(P, Octaves, Lacunarity, Gain, Seed);
}

double CosmLayerNoise::Fractal(const FVector& P, int32 Octaves, double Lacunarity, double Gain, int32 Seed)
{
	return SampleFractal<true>(P, Octaves, Lacunarity, Gain, Seed);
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

CosmNoise::FLunarCraterMorphology CosmNoise::LunarCraterMorphology(
	double DiameterM, double TransitionDiameterM)
{
	FLunarCraterMorphology Morph;
	const double Transition = FMath::Max(TransitionDiameterM, 1000.0);
	const double Diameter = FMath::Max(DiameterM, 1.0);
	const double Ratio = Diameter / Transition;
	auto Smooth = [](double A, double B, double X)
	{
		const double T = FMath::Clamp((X - A) / FMath::Max(B - A, 1.0e-6), 0.0, 1.0);
		return T * T * (3.0 - 2.0 * T);
	};
	const double ComplexBlend = Smooth(0.80, 1.35, Ratio);
	Morph.bComplex = ComplexBlend >= 0.5;
	if (Ratio <= 1.0)
	{
		Morph.DepthRatio = 0.18;
	}
	else
	{
		// Depth/diameter drops from ~0.18 for simple craters to ~0.04-0.06
		// for large complex craters (Pike 1980 lunar morphometry trend).
		Morph.DepthRatio = FMath::Clamp(
			0.18 * FMath::Pow(1.0 / Ratio, 0.8), 0.035, 0.18);
	}
	Morph.RimRatio = FMath::Lerp(0.045, 0.026, ComplexBlend);
	return Morph;
}

double CosmNoise::LunarCraterProfileMeters(
	double NormalizedRadius, double DiameterM, double Freshness,
	int32 Seed, bool bForceComplex)
{
	if (!FMath::IsFinite(NormalizedRadius) || NormalizedRadius < 0.0
		|| !(DiameterM > 0.0))
	{
		return 0.0;
	}
	if (NormalizedRadius > 1.75)
	{
		return 0.0;
	}
	// Compress lunar-scale depth slightly so the 600 km moon fits the
	// gameplay relief budget while preserving relative morphology.
	constexpr double VisualScale = 0.34;
	const FLunarCraterMorphology Morph = LunarCraterMorphology(DiameterM);
	const bool bComplex = Morph.bComplex || bForceComplex;
	const double Fresh = FMath::Clamp(Freshness, 0.35, 1.0);
	const double Depth = Morph.DepthRatio * DiameterM * VisualScale
		* FMath::Lerp(0.55, 1.0, Fresh);
	const double Rim = Morph.RimRatio * DiameterM * VisualScale
		* FMath::Lerp(0.55, 1.0, Fresh);
	const double X = NormalizedRadius;
	auto Smooth = [](double A, double B, double V)
	{
		const double T = FMath::Clamp((V - A) / FMath::Max(B - A, 1.0e-6), 0.0, 1.0);
		return T * T * (3.0 - 2.0 * T);
	};
	double Z = 0.0;
	if (!bComplex)
	{
		// Simple crater: smooth bowl with a raised rim crest.
		if (X < 1.0)
		{
			const double Bowl = FMath::Pow(FMath::Max(0.0, 1.0 - X * X), 1.15);
			Z -= Depth * Bowl;
		}
		const double RimDist = (X - 1.035) / 0.085;
		Z += Rim * FMath::Exp(-RimDist * RimDist);
	}
	else
	{
		const double Blend = FMath::Clamp(
			(DiameterM / 16000.0 - 0.80) / 0.55, 0.0, 1.0);
		const double FloorFrac = FMath::Lerp(0.28, 0.52, Blend)
			+ 0.02 * ((Seed & 0xFF) / 255.0);
		const uint32 H0 = static_cast<uint32>(Seed) * 2654435761u + 0x9E3779B9u;
		const uint32 H1 = (H0 ^ (H0 >> 13u)) * 1274126177u;
		const uint32 H2 = (H1 ^ (H1 >> 16u));
		const double UPeak = (H2 & 0xFFu) / 255.0;
		const double PeakChance = FMath::Lerp(0.55, 0.92, Blend);
		const double PeakHeight = UPeak <= PeakChance
			? Depth * FMath::Lerp(0.14, 0.26, Blend) * (0.70 + 0.30 * UPeak)
			: 0.0;
		const double PeakFrac = FMath::Lerp(0.14, 0.26, Blend);

		if (X < FloorFrac)
		{
			Z = -Depth;
		}
		else if (X < 1.0)
		{
			const double W = (X - FloorFrac) / FMath::Max(1.0 - FloorFrac, 1.0e-4);
			const int32 Terraces = 3 + ((H2 >> 8) & 1);
			const double Steps = W * Terraces;
			const double Stepped = (FMath::FloorToDouble(Steps)
				+ Smooth(0.0, 0.35, Steps - FMath::FloorToDouble(Steps))) / Terraces;
			const double WallT = FMath::Lerp(W, Stepped, 0.15 + 0.15 * Blend);
			Z = FMath::Lerp(-Depth, 0.0, WallT);
		}
		if (PeakHeight > 0.0)
		{
			const double Px = X / FMath::Max(PeakFrac, 1.0e-4);
			Z += PeakHeight * FMath::Exp(-Px * Px * 2.4);
		}
		const double RimDist = (X - 1.03) / (0.075 + 0.04 * Blend);
		Z += Rim * FMath::Exp(-RimDist * RimDist);
	}
	if (X > 0.98)
	{
		const double Ejecta = Rim * 0.32
			* FMath::Exp(-FMath::Max(X - 1.0, 0.0) / 0.35)
			* FMath::Clamp((1.75 - X) / 0.25, 0.0, 1.0);
		Z += Ejecta;
	}
	return Z;
}

double CosmNoise::LunarCraterField(
	const FVector& UnitDir, double ReferenceRadiusMeters,
	double BaseCellFrequency, int32 Bands, double BandLacunarity,
	double Density, int32 Seed)
{
	const FVector Dir = UnitDir.GetSafeNormal();
	if (Dir.IsNearlyZero() || !(BaseCellFrequency > 0.0))
	{
		return 0.0;
	}
	const double R = ReferenceRadiusMeters > 1.0
		? ReferenceRadiusMeters : 600000.0;
	// Normalization reference: 1.0 corresponds to 0.4% of the body radius
	// (2.4 km on Dustmoon), the layer amplitude rescales the final relief.
	const double RefReliefM = FMath::Max(R * 0.004, 1.0);
	const int32 BandCount = FMath::Clamp(Bands, 1, 6);
	const double BandStep = FMath::Clamp(BandLacunarity, 2.0, 4.0);
	const double DensityScale = FMath::Clamp(Density, 0.1, 1.8);
	auto Smooth = [](double A, double B, double X)
	{
		const double T = FMath::Clamp((X - A) / FMath::Max(B - A, 1.0e-6), 0.0, 1.0);
		return T * T * (3.0 - 2.0 * T);
	};
	auto Hash01 = [](uint32 H, int32 Shift)
	{
		return static_cast<double>((H >> Shift) & 0xFFu) / 255.0;
	};

	// --- macro highlands and smooth dark mare basins -------------------
	const double Macro = UCosmNoiseStackDef::FBM3(
		Dir * 1.6 + FVector(11.3, 5.7, 9.1), 4, 2.0, 0.5, Seed + 101);
	const double Fine = UCosmNoiseStackDef::FBM3(
		Dir * 4.8 + FVector(2.1, 8.3, 15.9), 3, 2.0, 0.5, Seed + 307);
	const double MareField = UCosmNoiseStackDef::FBM3(
		Dir * 1.25 + FVector(3.1, 17.7, 6.3), 3, 2.0, 0.5, Seed + 211);
	const double MareMask = Smooth(0.08, 0.30, MareField);
	const double Highland = 0.12 * Macro + 0.05 * Fine;
	const double MareFloor = -0.24
		+ 0.012 * UCosmNoiseStackDef::FBM3(
			Dir * 5.1 + FVector(7.7, 1.9, 4.2), 2, 2.0, 0.5, Seed + 401)
		+ 0.012 * Smooth(0.60, 0.95,
			CosmNoise::Ridged3(Dir * 4.5, 2, 2.0, 0.5, Seed + 503));
	double Result = FMath::Lerp(Highland, MareFloor, MareMask);
	const double CraterScale = FMath::Lerp(1.0, 0.24, MareMask);

	// --- sparse large simple/complex craters (D ~ 13 km .. 0.16 R) -----
	const int32 LargeCount = 40;
	const double Yaw = Hash01(HashCorner(Seed, 11, 29, Seed), 0) * 2.0 * UE_DOUBLE_PI;
	const double Pitch = (Hash01(HashCorner(Seed, 7, 53, Seed), 8) - 0.5) * 1.2;
	const double Roll = (Hash01(HashCorner(Seed, 3, 71, Seed), 16) - 0.5) * 1.2;
	const double Cy = FMath::Cos(Yaw), Sy = FMath::Sin(Yaw);
	const double Cp = FMath::Cos(Pitch), Sp = FMath::Sin(Pitch);
	const double Cr = FMath::Cos(Roll), Sr = FMath::Sin(Roll);
	auto Rotate = [=](const FVector& V)
	{
		FVector A(V.X * Cy - V.Y * Sy, V.X * Sy + V.Y * Cy, V.Z);
		FVector B(A.X, A.Y * Cp - A.Z * Sp, A.Y * Sp + A.Z * Cp);
		return FVector(B.X * Cr + B.Y * Sr, -B.X * Sr + B.Y * Cr, B.Z);
	};
	const double ThetaMax = FMath::Clamp(0.156 * 0.5, 0.01, 0.12);
	const double ThetaMin = FMath::Clamp(12600.0 / (2.0 * R), 0.004, ThetaMax * 0.5);
	for (int32 I = 0; I < LargeCount; ++I)
	{
		const double Zc = 1.0 - 2.0 * (I + 0.5) / LargeCount;
		const double Rc = FMath::Sqrt(FMath::Max(0.0, 1.0 - Zc * Zc));
		const double Phi = I * 2.399963229728653
			+ Hash01(HashCorner(Seed, 19, 43, Seed), 24) * 2.0 * UE_DOUBLE_PI;
		const FVector Center = Rotate(FVector(Rc * FMath::Cos(Phi), Rc * FMath::Sin(Phi), Zc));
		double Theta = 0.0;
		if (I == 0)
		{
			Theta = ThetaMax;
		}
		else if (I == 1)
		{
			Theta = ThetaMax * 0.78;
		}
		else if (I == 2)
		{
			Theta = ThetaMax * 0.62;
		}
		else if (I == 3)
		{
			Theta = ThetaMax * 0.48;
		}
		else if (I == 4)
		{
			Theta = ThetaMax * 0.38;
		}
		else
		{
			const double U = Hash01(HashCorner(I, 13, 37, Seed + 7), 0);
			const double LargeMax = ThetaMax * 0.30;
			const double InvMin = 1.0 / (ThetaMin * ThetaMin);
			const double InvMax = 1.0 / (LargeMax * LargeMax);
			const double InvD2 = InvMin - U * (InvMin - InvMax);
			Theta = 1.0 / FMath::Sqrt(FMath::Max(InvD2, 1.0e-12));
		}
		const double Dot = FMath::Clamp(FVector::DotProduct(Dir, Center), -1.0, 1.0);
		const double Chord = FMath::Sqrt(FMath::Max(0.0, 2.0 - 2.0 * Dot));
		const double X = Chord / FMath::Max(Theta, 1.0e-6);
		if (X > 1.75)
		{
			continue;
		}
		const double Diameter = 2.0 * R * Theta;
		const double Fresh = 0.45 + 0.55 * Hash01(
			HashCorner(I, 23, 47, Seed + 29), 8);
		Result += LunarCraterProfileMeters(X, Diameter, Fresh, Seed + I * 97)
			/ RefReliefM;
	}

	// --- log-spaced simple crater bands: N(>D) ~ D^-2 ----------------
	// Higher bands are attenuated slightly: the coarse orbit shell samples
	// the same height field and sub-cell craters would otherwise alias into
	// speckle while keeping almost no recognisable shape.
	double Freq = BaseCellFrequency;
	double BandWeight = 1.0;
	for (int32 Band = 0; Band < BandCount; ++Band)
	{
		const FVector P = Dir * Freq;
		const int32 BX = FMath::FloorToInt32(P.X);
		const int32 BY = FMath::FloorToInt32(P.Y);
		const int32 BZ = FMath::FloorToInt32(P.Z);
		const double Presence = 0.42 * DensityScale;
		for (int32 DZ = -1; DZ <= 1; ++DZ)
		{
			for (int32 DY = -1; DY <= 1; ++DY)
			{
				for (int32 DX = -1; DX <= 1; ++DX)
				{
					const int32 CX = BX + DX;
					const int32 CY = BY + DY;
					const int32 CZ = BZ + DZ;
					const uint32 H = HashCorner(
						CX, CY, CZ, Seed ^ (0x51ED270Bu + Band * 7919u));
					if (Hash01(H, 0) > Presence)
					{
						continue;
					}
					const uint32 H2 = HashCorner(
						CX + 101, CY - 57, CZ + 211, Seed + Band * 131);
					const double RadiusFrac = FMath::Lerp(0.20, 0.48, Hash01(H2, 16));
					const FVector Center(
						(static_cast<double>(CX) + Hash01(H, 8)) / Freq,
						(static_cast<double>(CY) + Hash01(H, 16)) / Freq,
						(static_cast<double>(CZ) + Hash01(H, 24)) / Freq);
					const double X = FVector::Dist(P, Center) / FMath::Max(RadiusFrac, 1.0e-4);
					if (X > 1.75)
					{
						continue;
					}
					const double Diameter = 2.0 * R * RadiusFrac / Freq;
					const double Fresh = 0.42 + 0.58 * Hash01(H2, 8);
					Result += CraterScale * BandWeight * LunarCraterProfileMeters(
						X, Diameter, Fresh, static_cast<int32>(H2), false) / RefReliefM;
				}
			}
		}
		Freq *= BandStep;
		BandWeight *= 0.5;
	}
	return FMath::Clamp(Result, -1.0, 1.0);
}

double UCosmNoiseStackDef::EvalHeightMeters(
	const FVector& UnitDir, double ReferenceRadiusMeters) const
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
		case ECosmNoiseType::LunarCrater:
			Sample = CosmNoise::LunarCraterField(
				UnitDir, ReferenceRadiusMeters, Layer.Frequency,
				Layer.Octaves, Layer.Lacunarity,
				FMath::Clamp(Layer.Gain * 2.0, 0.1, 1.8), Seed);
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

double CosmNoise::ImpactReliefM(const FVector& Up, double RadiusM, double Cells,
	double Density, double DepthRatio, double Rim, double Age, int32 Seed)
{
	if (Density <= 0.0) { return 0.0; }
	const FVector P = Up * Cells;
	const FIntVector Base(FMath::FloorToInt(P.X), FMath::FloorToInt(P.Y), FMath::FloorToInt(P.Z));
	double H = 0.0;
	for (int32 X = Base.X - 1; X <= Base.X + 1; ++X)
	{
		for (int32 Y = Base.Y - 1; Y <= Base.Y + 1; ++Y)
		{
			for (int32 Z = Base.Z - 1; Z <= Base.Z + 1; ++Z)
			{
				const uint32 Hash = HashCorner(X, Y, Z, Seed);
				if (double(Hash & 65535u) >= 65536.0 * Density) { continue; }
				const uint32 J = HashCorner(X, Y, Z, Seed + 911);
				const FVector Delta = P - FVector(X + double(J & 255) / 256.0,
					Y + double((J >> 8) & 255) / 256.0, Z + double((J >> 16) & 255) / 256.0);
				const double R = 0.16 + 0.49 * double(Hash >> 24) / 255.0;
				const double Distance2 = Delta.SizeSquared() / (R * R);
				if (Distance2 >= 2.25) { continue; }
				const double D = FMath::Sqrt(Distance2);
				const double Wear = Age * (0.55 + double((Hash >> 16) & 255) / 570.0);
				const double Bowl = 1.0 - FMath::SmoothStep(0.15, 1.0, D);
				const double Lip = 1.0 - FMath::SmoothStep(0.0, 0.21 + 0.25 * Wear, FMath::Abs(D - 1.0));
				const double Peak = Cells < 10.0 ? 0.26 * (1.0 - FMath::SmoothStep(0.0, 0.28, D)) : 0.0;
				const double DiameterM = 2.0 * R * RadiusM / Cells;
				H += DiameterM * (1.0 - 0.66 * Wear)
					* (DepthRatio * (Peak - Bowl) + 0.008 * Rim * Lip * (1.0 - Wear));
			}
		}
	}
	return H;
}
