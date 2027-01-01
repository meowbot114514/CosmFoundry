#include "CosmVesselAero.h"
#include "CosmStructure.h"
#include "HAL/IConsoleManager.h"
#include <algorithm>

namespace
{
	TAutoConsoleVariable<int32> CVarCosmAeroModel(
		TEXT("cosm.Aero.Model"), 1,
		TEXT("Aero model: 1 = local-inclination/wing-strip/wake (default), 0 = legacy pre-Phase-1/2 behavior."),
		ECVF_Cheat);

	/**
	* Local transonic multiplier for the shield, wing and generic body terms.
	* Sphere and cube use independent total-drag tables.
	*/
	double MachDragMultiplier(double Mach)
	{
		const double Peak = FMath::Exp(-FMath::Square((Mach - 1.15) / 0.35));
		const double High = 0.35 * FMath::Clamp((Mach - 2.0) / 3.0, 0.0, 1.0);
		return 1.0 + 0.95 * Peak + High;
	}

	/**
	* Sharp-cone foredrag coefficient CDf = CDt - CDb (base drag removed), digitized
	* from NASA TN D-3088 (Owens 1965) Fig. 13, d/D = 0, reference area pi*D^2/4.
	* Includes wave drag and skin friction; the plotted curves are read with an
	* estimated uncertainty of +/-0.02 (report quotes +/-0.01 for faired data).
	* Mirrors Tools/AeroReferenceData/cone_foredrag_tn_d3088_fig13.csv.
	*/
	constexpr int32 ConeAngleCount = 8;
	constexpr double ConeAnglesDeg[ConeAngleCount] = {10.0, 13.3, 15.0, 20.0, 25.0, 30.0, 40.0, 50.0};
	struct FConeForedragRow
	{
		double Mach;
		double Cd[ConeAngleCount];
	};
	const FConeForedragRow ConeForedragTable[] = {
		{0.00, {0.018, 0.028, 0.036, 0.044, 0.070, 0.120, 0.180, 0.380}},
		{0.40, {0.022, 0.035, 0.045, 0.055, 0.085, 0.148, 0.200, 0.400}},
		{0.50, {0.028, 0.049, 0.059, 0.066, 0.117, 0.182, 0.258, 0.490}},
		{0.60, {0.035, 0.062, 0.075, 0.100, 0.160, 0.230, 0.380, 0.520}},
		{0.70, {0.050, 0.080, 0.105, 0.145, 0.215, 0.299, 0.430, 0.560}},
		{0.80, {0.065, 0.100, 0.125, 0.185, 0.255, 0.340, 0.490, 0.610}},
		{0.90, {0.090, 0.130, 0.160, 0.235, 0.310, 0.412, 0.560, 0.680}},
		{1.00, {0.125, 0.170, 0.215, 0.320, 0.380, 0.524, 0.660, 0.750}},
		{1.10, {0.155, 0.210, 0.285, 0.420, 0.480, 0.618, 0.750, 0.840}},
		{1.20, {0.165, 0.228, 0.310, 0.455, 0.555, 0.678, 0.830, 0.915}},
		{1.30, {0.160, 0.229, 0.284, 0.438, 0.587, 0.716, 0.900, 0.975}},
		{1.40, {0.155, 0.226, 0.274, 0.412, 0.585, 0.732, 0.932, 1.015}},
		{1.50, {0.150, 0.218, 0.263, 0.391, 0.575, 0.733, 0.951, 1.060}},
		{1.60, {0.142, 0.208, 0.247, 0.372, 0.537, 0.724, 0.992, 1.100}},
		{1.80, {0.132, 0.195, 0.228, 0.347, 0.508, 0.685, 1.018, 1.160}},
		{2.00, {0.123, 0.178, 0.214, 0.330, 0.480, 0.652, 1.022, 1.195}},
		{2.50, {0.114, 0.162, 0.197, 0.313, 0.434, 0.605, 0.984, 1.242}},
		{3.00, {0.108, 0.153, 0.193, 0.300, 0.418, 0.583, 0.954, 1.262}},
		{3.50, {0.103, 0.148, 0.191, 0.296, 0.408, 0.570, 0.933, 1.260}},
		{4.00, {0.101, 0.150, 0.190, 0.292, 0.410, 0.561, 0.916, 1.252}},
		{4.50, {0.101, 0.152, 0.189, 0.290, 0.410, 0.551, 0.901, 1.244}},
		{5.00, {0.102, 0.153, 0.188, 0.288, 0.410, 0.542, 0.892, 1.238}},
	};

	double ConeForedragCd(double HalfAngleRad, double Mach)
	{
		const double AngleDeg = FMath::Clamp(FMath::RadiansToDegrees(HalfAngleRad), 10.0, 50.0);
		const double M = FMath::Clamp(Mach, 0.0, 5.0);
		const int32 NumRows = UE_ARRAY_COUNT(ConeForedragTable);
		int32 Hi = 1;
		while (Hi < NumRows && ConeForedragTable[Hi].Mach < M) { ++Hi; }
		const FConeForedragRow* A = &ConeForedragTable[0];
		const FConeForedragRow* B = &ConeForedragTable[NumRows - 1];
		double TM = 0.0;
		if (Hi < NumRows)
		{
			A = &ConeForedragTable[Hi - 1];
			B = &ConeForedragTable[Hi];
			const double Span = B->Mach - A->Mach;
			TM = Span > 1.0e-9 ? FMath::Clamp((M - A->Mach) / Span, 0.0, 1.0) : 0.0;
		}
		auto AtRow = [AngleDeg](const FConeForedragRow& Row) -> double
		{
			int32 H = 1;
			while (H < ConeAngleCount && ConeAnglesDeg[H] < AngleDeg) { ++H; }
			if (H >= ConeAngleCount) { return Row.Cd[ConeAngleCount - 1]; }
			const double Span = ConeAnglesDeg[H] - ConeAnglesDeg[H - 1];
			const double T = Span > 1.0e-9 ? FMath::Clamp((AngleDeg - ConeAnglesDeg[H - 1]) / Span, 0.0, 1.0) : 0.0;
			return FMath::Lerp(Row.Cd[H - 1], Row.Cd[H], T);
		};
		return FMath::Lerp(AtRow(*A), AtRow(*B), TM);
	}

	/**
	* Wake base-pressure magnitude -Cpb(M) for an aft-facing open base.
	* Transonic M 0.69-1.39: average of the 32 HB-2 wind-tunnel rows
	* (Damljanovic et al. 2025, Tables 4-5, Cpb0). Supersonic M 1.5-10.1:
	* AEDC-TDR-64-137 Fig. 15c CAb divided by base area ratio 2.56. The two sources
	* disagree across M 1.39->1.5 (Cpb -0.28 vs -0.135); the table keeps each source
	* in its own range with a linear bridge between M 1.39 and 1.5 and is documented
	* in AERO_VALIDATION.md / AERO_REFERENCE_DATA.md.
	*/
	struct FBaseCpbRow { double Mach; double CpbAbs; };
	const FBaseCpbRow BaseCpbTable[] = {
		{0.00, 0.220}, {0.40, 0.220}, {0.70, 0.220}, {0.80, 0.220}, {0.90, 0.233},
		{1.00, 0.293}, {1.10, 0.332}, {1.20, 0.326}, {1.30, 0.305}, {1.39, 0.284},
		{1.50, 0.135}, {2.00, 0.122}, {3.00, 0.086}, {4.00, 0.062}, {5.00, 0.041},
		{6.00, 0.027}, {7.00, 0.018}, {8.00, 0.010}, {10.10, 0.0023}, {12.00, 0.001},
	};

	double BasePressureCdAbs(double Mach)
	{
		const int32 NumRows = UE_ARRAY_COUNT(BaseCpbTable);
		if (Mach <= BaseCpbTable[0].Mach) { return BaseCpbTable[0].CpbAbs; }
		if (Mach >= BaseCpbTable[NumRows - 1].Mach) { return BaseCpbTable[NumRows - 1].CpbAbs; }
		int32 Hi = 1;
		while (Hi < NumRows && BaseCpbTable[Hi].Mach < Mach) { ++Hi; }
		const FBaseCpbRow& A = BaseCpbTable[Hi - 1];
		const FBaseCpbRow& B = BaseCpbTable[Hi];
		const double Span = B.Mach - A.Mach;
		const double T = Span > 1.0e-9 ? FMath::Clamp((Mach - A.Mach) / Span, 0.0, 1.0) : 0.0;
		return FMath::Lerp(A.CpbAbs, B.CpbAbs, T);
	}

	/**
	* Total drag coefficients of bluff reference shapes, referenced to the projected
	* frontal area. Sphere: high-Re continuum table from NASA TN D-8120 Table III
	* (Walsh 1976, M 0.1-2.0, Bailey & Hiatt data) continued with NASA TN D-5600
	* Fig. 6 readings (M 2.3-10.49, +/-0.015) in Tools/AeroReferenceData/
	* sphere_highre_0.3_6.csv. Cube: tumbling-average face-area values from Holmes
	* et al. 2004 (subsonic ~1.16), IOP Conf. Ser. MSE 896 (2020) Fig. 5 (M 0.8-3.8,
	* +/-0.05, converted from equal-volume sphere area by 1.209) and Rees et al.
	* Acta Astronautica 183 (2021) Table 5 (M 5 CFD 1.62). Endpoints are clamped.
	*/
	struct FMachCdRow { double Mach; double Cd; };
	const FMachCdRow SphereCdTable[] = {
		{0.10, 0.380}, {0.15, 0.381}, {0.20, 0.390}, {0.25, 0.392}, {0.30, 0.398},
		{0.35, 0.403}, {0.40, 0.410}, {0.45, 0.419}, {0.50, 0.426}, {0.55, 0.435},
		{0.60, 0.443}, {0.65, 0.453}, {0.70, 0.466}, {0.75, 0.480}, {0.80, 0.500},
		{0.85, 0.513}, {0.90, 0.540}, {0.95, 0.600}, {1.00, 0.710}, {1.10, 0.780},
		{1.20, 0.820}, {1.30, 0.860}, {1.40, 0.890}, {1.50, 0.910}, {1.60, 0.920},
		{1.70, 0.930}, {1.80, 0.940}, {1.90, 0.940}, {2.00, 0.940}, {2.30, 0.970},
		{2.96, 0.940}, {3.96, 0.910}, {4.63, 0.895}, {10.49, 0.870},
	};
	const FMachCdRow CubeCdTable[] = {
		{0.30, 1.160}, {0.80, 1.770}, {1.15, 2.180}, {1.50, 2.260}, {1.90, 2.300},
		{2.00, 2.240}, {2.40, 2.060}, {3.00, 1.950}, {3.60, 1.890}, {3.80, 1.900},
		{5.00, 1.620},
	};

	/**
	* Blunt entry-capsule drag coefficient with the heat shield facing the flow.
	* Apollo CM clean configuration, referenced to the maximum cross-section area:
	* M 0.2/0.4 from NASA TN D-3890 Fig. 6(f) (NAA-TWT, +/-0.03), M 0.7-3.4 from
	* Fig. 5(k)/(l) (Ames UPWT, +/-0.03), M 4.0-20.0 from the AEDC-TR-67-238 Table III
	* alpha ~170 deg group means (VKF-A/B/C/F, +/-0.05). Mirrors
	* Tools/AeroReferenceData/apollo_cm_cd_shield_forward_tn_d3890.csv for the
	* digitized part; endpoints clamp (M<0.2 -> 0.84, M>20 -> 1.47).
	*/
	const FMachCdRow ShieldCdTable[] = {
		{0.20, 0.84}, {0.40, 0.88}, {0.70, 1.01}, {0.90, 1.10}, {1.10, 1.30},
		{1.20, 1.30}, {1.35, 1.39}, {1.55, 1.23}, {2.00, 1.47}, {2.60, 1.48},
		{3.00, 1.47}, {3.40, 1.44}, {4.00, 1.47}, {6.00, 1.45}, {8.00, 1.46},
		{12.00, 1.45}, {15.00, 1.45}, {20.00, 1.47},
	};

	double InterpMachCd(const FMachCdRow* Table, int32 NumRows, double Mach)
	{
		if (Mach <= Table[0].Mach) { return Table[0].Cd; }
		if (Mach >= Table[NumRows - 1].Mach) { return Table[NumRows - 1].Cd; }
		int32 Hi = 1;
		while (Hi < NumRows && Table[Hi].Mach < Mach) { ++Hi; }
		const FMachCdRow& A = Table[Hi - 1];
		const FMachCdRow& B = Table[Hi];
		const double Span = B.Mach - A.Mach;
		const double T = Span > 1.0e-9 ? FMath::Clamp((Mach - A.Mach) / Span, 0.0, 1.0) : 0.0;
		return FMath::Lerp(A.Cd, B.Cd, T);
	}

	double SphereDragCd(double Mach)
	{
		return InterpMachCd(SphereCdTable, UE_ARRAY_COUNT(SphereCdTable), Mach);
	}

	double CubeDragCd(double Mach)
	{
		return InterpMachCd(CubeCdTable, UE_ARRAY_COUNT(CubeCdTable), Mach);
	}

	double ShieldDragCd(double Mach)
	{
		return InterpMachCd(ShieldCdTable, UE_ARRAY_COUNT(ShieldCdTable), Mach);
	}

	/**
	* Modified Newtonian local-inclination pressure coefficient behind a normal
	* shock (NACA Report 1135, gamma = 1.4): Cp_max = (p02 - p_inf) / q_inf.
	* M <= 1 is clamped to the M = 1 value 1.2756; the limit M -> inf is 1.8393.
	* Used for supersonic/hypersonic crossflow on canonical round bodies instead
	* of the unbounded 0.68*MachCd empirical multiplier. Mirrors the offline
	* table generated by Tools/AeroCfd/aero_cfd_pipeline.py.
	*/
	double ModifiedNewtonianCpMax(double Mach)
	{
		constexpr double Gamma = 1.4;
		const double M = FMath::Max(Mach, 1.0);
		const double M2 = M * M;
		const double P02PInf = FMath::Pow(
			((Gamma + 1.0) * (Gamma + 1.0) * M2) / (4.0 * Gamma * M2 - 2.0 * (Gamma - 1.0)),
			Gamma / (Gamma - 1.0)) * ((1.0 - Gamma + 2.0 * Gamma * M2) / (Gamma + 1.0));
		return (2.0 / (Gamma * M2)) * (P02PInf - 1.0);
	}

	/** Crossflow drag of an infinite circular cylinder: (2/3)*Cp_max(M), reference D*L. */
	double NewtonianCylinderCrossflowCd(double Mach)
	{
		return (2.0 / 3.0) * ModifiedNewtonianCpMax(Mach);
	}

	/** Smooth Mach blend from empirical transonic crossflow (1 - t) to Newtonian (t), full at M=1.8. */
	double NewtonianCrossflowBlend(double Mach)
	{
		const double T = FMath::Clamp((Mach - 1.0) / 0.8, 0.0, 1.0);
		return T * T * (3.0 - 2.0 * T);
	}

	/** Axial drag coefficient for a part already on the generic (non-lookup) path. Sphere returns earlier. */
	double AxialCdAt(const FCosmAeroPart& P, double Mach, double MachCd, bool bForward)
	{
		if (P.bCubeDrag) { return CubeDragCd(Mach) * P.DragScale; }
		return (bForward ? P.AxialCd : P.ReverseCd) * MachCd;
	}

	/** Crossflow coefficient for the quadratic side term, aligned with AxialCdAt. */
	double SideCdAt(const FCosmAeroPart& P, double Mach, double MachCd, bool bLegacy)
	{
		if (P.bCubeDrag) { return CubeDragCd(Mach) * P.DragScale; }
		const double Empirical = P.SideCd * MachCd;
		if (bLegacy || !P.bRound)
		{
			return Empirical;
		}
		const double Blend = NewtonianCrossflowBlend(Mach);
		return FMath::Lerp(Empirical, NewtonianCylinderCrossflowCd(Mach) * P.DragScale, Blend);
	}

	/**
	* Transonic lift-slope hump for lifting surfaces, fitted to the AGARD-B wing-body
	* CL_alpha measured at M 0.77 / 1.00 / 1.17 (3.02 / 3.32 / 3.03 per rad). It leaves
	* subsonic (M < 0.5) and supersonic (M > 1.6) lift unchanged.
	*/
	double WingLiftMachFactor(double Mach)
	{
		return 1.0 + 0.15 * FMath::Exp(-FMath::Square((Mach - 1.02) / 0.16));
	}

	/**
	* Smooth supersonic lift-slope decay for finite lifting surfaces. The existing
	* 1/sqrt(1 + 0.18 M^2) * WingLiftMachFactor reproduces AGARD-B at M 0.77-1.20,
	* but its slope falls only 15% from M 1.62 to M 2.41; NACA TN 3300 measures
	* CL_alpha 2.64 / 2.35 / 1.95 per rad at M 1.62 / 1.94 / 2.41 (a 26% fall).
	* The (M - 1.2)^2 correction is zero at M <= 1.2 and gives 0.985 / 0.952 / 0.871
	* at those Mach numbers, bringing the AGARD-B model slope within ~3%.
	*/
	double SupersonicWingLiftSlopeDecay(double Mach)
	{
		if (Mach <= 1.2) { return 1.0; }
		const double D = Mach - 1.2;
		return FMath::Clamp(1.0 - 0.088 * D * D, 0.55, 1.0);
	}

	/**
	* Supersonic lift-dependent drag factor K in CD = CD0 + K * CL^2 for the generic
	* WingForce lifting surface. Ackeret flat-plate theory gives K = sqrt(M^2 - 1)/4.
	* WingForce already adds an attached-flow crossflow term that grows with angle of
	* attack, so fitting the total model polar (K*CL^2 + crossflow) to NACA TN 3300
	* AGARD-B supersonic polars at M 1.62 / 1.94 / 2.41 (dCD/dCL^2 = 0.35 / 0.46 /
	* 0.62) yields 0.8 x Ackeret: K_sup = 0.20 * sqrt(M^2 - 1). Used as a lower bound
	* on the subsonic induced factor, so M <= 1.2 stays on the existing calibration.
	*/
	double SupersonicWingLiftDragK(double Mach)
	{
		return Mach > 1.0 ? 0.20 * FMath::Sqrt(Mach * Mach - 1.0) : 0.0;
	}

	/**
	* Ackeret flat-plate supersonic drag-due-to-lift K = sqrt(M^2 - 1)/4. The
	* distributed aircraft model has no attached-flow crossflow drag on wings
	* (separation starts only near stall), so it uses this full flat-plate factor
	* as a lower bound on the subsonic induced-drag factor. At M 1.62 this gives
	* K = 0.318, comparable to the NACA TN 3300 AGARD-B dCD/dCL^2 = 0.35.
	*/
	double SupersonicFlatPlateLiftDragK(double Mach)
	{
		return Mach > 1.0 ? 0.25 * FMath::Sqrt(Mach * Mach - 1.0) : 0.0;
	}

	/**
	* Linear normal-force slope coefficient of a conical nose as a function of its
	* half-angle. Calibrated against HB-2 (25 deg, CN_alpha ~4.5 per rad total with
	* the 10 deg flare) and AGARD-B (slender 9.5 deg nose stand-in). The old constant
	* 0.85 left HB-2 at ~30 % of the measured normal-force slope.
	*/
	double ConeNormalSlope(double HalfAngleRad)
	{
		const double Clamped = FMath::Clamp(HalfAngleRad, 0.0, FMath::DegreesToRadians(75.0));
		return 0.40 + 4.39 * FMath::Sin(Clamped);
	}

	/** Linear normal-force slope factor on a frustum's annular area change (HB-2 10 deg flare). */
	constexpr double FrustumNormalSlope = 1.44;

	/**
	* High-Mach decay of the body normal-force slope. Fitted to the HB-2 CN_alpha fall
	* from 4.78 per rad at M 2 to 2.69 per rad at M 10.1 (AEDC-TDR-64-137 Fig. 15a).
	* Trims the constant slender-body value; 1.0 below M 2.
	*/
	double BodyNormalMachFactor(double Mach)
	{
		// Compensated for the Newtonian high-Mach crossflow increment so the total
		// HB-2 CN_alpha fall (4.78 -> 2.69 per rad) stays calibrated.
		return 1.0 - 0.465 * FMath::Clamp((Mach - 2.0) / 8.0, 0.0, 1.0);
	}

	/**
	* Transonic hump of the body linear normal-force slope. Both HB-2 models on both
	* balances measure CN_alpha ~5.4-5.5 per rad around M 0.88-0.90 against ~4.7-4.8
	* outside the hump (Damljanovic et al. 2025, Tables 4-5). Narrow Gaussian fitted
	* to those rows; ~1 away from M 0.8-1.0.
	*/
	double BodyNormalTransonicFactor(double Mach)
	{
		return 1.0 + 0.17 * FMath::Exp(-FMath::Square((Mach - 0.89) / 0.07));
	}

	/**
	* Transonic aft shift of a lifting surface's centre of pressure, returned in metres
	* (fraction of the part chord DimsM.Z, applied along local -Z). Fitted to AGARD-B
	* Cm_alpha: the measured CP moves from 32.8% MAC at M 0.77 to 41.1% MAC at M 1.00
	* and 41.0% at M 1.17; the shift peaks near M 1.08 (~0.088 chord) and vanishes
	* outside the transonic range so subsonic and supersonic moments stay unchanged.
	*/
	double WingCpShiftM(const FCosmAeroPart& P, double Mach)
	{
		auto Ramp = [](double T) { T = FMath::Clamp(T, 0.0, 1.0); return T * T * (3.0 - 2.0 * T); };
		// Compact window [0.55, 1.60] Mach keeps the subsonic and supersonic CP exactly
		// unchanged (a Gaussian tail would leak a nanometre shift into low-speed moments).
		const double Window = Ramp((Mach - 0.55) / 0.15) * Ramp((1.60 - Mach) / 0.15);
		return 0.10 * P.DimsM.Z * FMath::Exp(-FMath::Square((Mach - 1.08) / 0.22)) * Window;
	}

	// Bounds support both axial drag-cube lookups and the six projected
	// footprints used by the flight model.
	struct FPartRegion
	{
		FBox Centers{ForceInit};
		FVector MaxDimsM = FVector::ZeroVector;
		int32 Start = 0, Count = 0;
		int32 Left = INDEX_NONE, Right = INDEX_NONE;
	};

	struct FPartRegions
	{
		struct FFaceRect { double MinU = 0.0, MaxU = 0.0, MinV = 0.0, MaxV = 0.0; };

		const TArray<FCosmAeroPart>& Parts;
		TArray<int32> Indices;
		TArray<FPartRegion> Nodes;
		TArray<FVector> BoundsM;

		explicit FPartRegions(const TArray<FCosmAeroPart>& InParts, bool bRotate = false) : Parts(InParts)
		{
			Indices.Reserve(Parts.Num());
			BoundsM.Reserve(Parts.Num());
			for (int32 Index = 0; Index < Parts.Num(); ++Index)
			{
				Indices.Add(Index);
				const FCosmAeroPart& P = Parts[Index];
				const FVector D = P.DimsM;
				if (!bRotate) { BoundsM.Add(D); continue; }
				const FVector X = P.Orientation.GetAxisX().GetAbs() * D.X;
				const FVector Y = P.Orientation.GetAxisY().GetAbs() * D.Y;
				const FVector Z = P.Orientation.GetAxisZ().GetAbs() * D.Z;
				// An elliptical stack should not become wider by rotating about its axis.
				const FVector Radial2 = X * X + Y * Y;
				const FVector Radial = P.bRound ? FVector(FMath::Sqrt(Radial2.X), FMath::Sqrt(Radial2.Y),
					FMath::Sqrt(Radial2.Z)) : X + Y;
				BoundsM.Add(Radial + Z);
			}
			Build(0, Indices.Num());
		}

		int32 Build(int32 Start, int32 Count)
		{
			FPartRegion Region;
			Region.Start = Start;
			Region.Count = Count;
			for (int32 I = Start; I < Start + Count; ++I)
			{
				const FCosmAeroPart& Part = Parts[Indices[I]];
				Region.Centers += Part.RelPosM;
				Region.MaxDimsM = Region.MaxDimsM.ComponentMax(BoundsM[Indices[I]]);
			}
			const int32 NodeIndex = Nodes.Add(Region);
			const FVector Size = Region.Centers.GetSize();
			if (Count > 8 && Size.GetMax() > 0.0)
			{
				const int32 Axis = Size.Z > FMath::Max(Size.X, Size.Y) ? 2 : (Size.X >= Size.Y ? 0 : 1);
				int32* First = Indices.GetData() + Start;
				const int32 Half = Count / 2;
				std::nth_element(First, First + Half, First + Count, [this, Axis](int32 A, int32 B)
				{
					return Parts[A].RelPosM[Axis] < Parts[B].RelPosM[Axis];
				});
				const int32 Left = Build(Start, Half);
				const int32 Right = Build(Start + Half, Count - Half);
				Nodes[NodeIndex].Left = Left;
				Nodes[NodeIndex].Right = Right;
			}
			return NodeIndex;
		}

		// Visibility relative to the strongest single blocker on either side.
		// A thin antenna does not erase the entire nose underneath it. Bounds on
		// possible overlap discard subtrees once a better blocker is known.
		void TraceFaces(int32 NodeIndex, int32 Index, int32 Axis, double& Pos, double& Neg) const
		{
			const FPartRegion& Node = Nodes[NodeIndex];
			const FVector& C = Parts[Index].RelPosM;
			const FVector& D = BoundsM[Index];
			const double Forward = C[Axis] + 0.05, Aft = C[Axis] - 0.05;
			const bool bPos = Pos > 0.0 && Node.Centers.Max[Axis] > Forward;
			const bool bNeg = Neg > 0.0 && Node.Centers.Min[Axis] < Aft;
			if (!bPos && !bNeg) { return; }
			const int32 X = (Axis + 1) % 3, Y = (Axis + 2) % 3;
			auto Overlap = [&](int32 I, const FVector& Size, const FVector& Dist)
			{
				return FMath::Clamp((D[I] + Size[I]) * 0.5 - Dist[I], 0.0, FMath::Min(D[I], Size[I])) / D[I];
			};
			const FVector Dist = (Node.Centers.GetClosestPointTo(C) - C).GetAbs();
			const double Best = 1.0 - Overlap(X, Node.MaxDimsM, Dist) * Overlap(Y, Node.MaxDimsM, Dist);
			if ((!bPos || Pos <= Best) && (!bNeg || Neg <= Best)) { return; }
			if (Node.Left != INDEX_NONE)
			{
				TraceFaces(Node.Left, Index, Axis, Pos, Neg);
				TraceFaces(Node.Right, Index, Axis, Pos, Neg);
				return;
			}
			for (int32 I = Node.Start; I < Node.Start + Node.Count; ++I)
			{
				const int32 Other = Indices[I];
				const FVector& O = Parts[Other].RelPosM;
				if (O[Axis] <= Forward && O[Axis] >= Aft) { continue; }
				const FVector Delta = (C - O).GetAbs();
				const double Visible = 1.0 - Overlap(X, BoundsM[Other], Delta) * Overlap(Y, BoundsM[Other], Delta);
				double& Face = O[Axis] > Forward ? Pos : Neg;
				Face = FMath::Min(Face, Visible);
			}
		}

		void FindOccluders(int32 NodeIndex, FCosmAeroPart& Part) const
		{
			const FPartRegion& Region = Nodes[NodeIndex];
			const FVector& Min = Region.Centers.Min;
			const FVector& Max = Region.Centers.Max;
			const FVector& Pos = Part.RelPosM;
			const double TopZ = Pos.Z + 0.05, BottomZ = Pos.Z - 0.05;
			const bool bAbove = !Part.bTopOccluded && Max.Z > TopZ;
			const bool bBelow = !Part.bBottomOccluded && Min.Z < BottomZ;
			if (!bAbove && !bBelow)
			{
				return;
			}
			const FVector Half = Part.DimsM.ComponentMax(Region.MaxDimsM) * 0.5;
			if (Min.X - Pos.X >= Half.X || Pos.X - Max.X >= Half.X ||
				Min.Y - Pos.Y >= Half.Y || Pos.Y - Max.Y >= Half.Y)
			{
				return;
			}
			// Every centre projects inside this part. The extreme Z values
			// answer both face queries, even for a 10,000-part vertical stack.
			if (FMath::Max(Pos.X - Min.X, Max.X - Pos.X) < Part.DimsM.X * 0.5 &&
				FMath::Max(Pos.Y - Min.Y, Max.Y - Pos.Y) < Part.DimsM.Y * 0.5)
			{
				Part.bTopOccluded |= bAbove;
				Part.bBottomOccluded |= bBelow;
				return;
			}
			if (Region.Left != INDEX_NONE)
			{
				FindOccluders(Region.Left, Part);
				FindOccluders(Region.Right, Part);
				return;
			}
			for (int32 I = Region.Start; I < Region.Start + Region.Count; ++I)
			{
				const FCosmAeroPart& Other = Parts[Indices[I]];
				if (FMath::Abs(Pos.X - Other.RelPosM.X) < 0.5 * FMath::Max(Part.DimsM.X, Other.DimsM.X) &&
					FMath::Abs(Pos.Y - Other.RelPosM.Y) < 0.5 * FMath::Max(Part.DimsM.Y, Other.DimsM.Y))
				{
					Part.bTopOccluded |= Other.RelPosM.Z > TopZ;
					Part.bBottomOccluded |= Other.RelPosM.Z < BottomZ;
				}
			}
		}

		// ---- Phase 2: union occlusion coverage along the six vessel axes ----
		// Collect the projected rectangles of every blocker on one side of a part
		// face. Unlike TraceFaces (strongest single blocker), these are combined as
		// an exact 2D union in FaceOcclusion so two side-by-side partial blockers
		// block the whole face. A single blocker reproduces the previous overlap
		// fraction exactly.
		void CollectFaceBlockers(int32 NodeIndex, int32 Index, int32 Axis, bool bPositive, TArray<FFaceRect>& Out) const
		{
			const FPartRegion& Node = Nodes[NodeIndex];
			const FVector& C = Parts[Index].RelPosM;
			const FVector& D = BoundsM[Index];
			const double FaceCoord = C[Axis] + (bPositive ? 0.05 : -0.05);
			if (bPositive ? Node.Centers.Max[Axis] <= FaceCoord : Node.Centers.Min[Axis] >= FaceCoord) { return; }
			const int32 U = (Axis + 1) % 3, V = (Axis + 2) % 3;
			if (Node.Centers.Max[U] + 0.5 * Node.MaxDimsM[U] <= C[U] - 0.5 * D[U] ||
				Node.Centers.Min[U] - 0.5 * Node.MaxDimsM[U] >= C[U] + 0.5 * D[U] ||
				Node.Centers.Max[V] + 0.5 * Node.MaxDimsM[V] <= C[V] - 0.5 * D[V] ||
				Node.Centers.Min[V] - 0.5 * Node.MaxDimsM[V] >= C[V] + 0.5 * D[V]) { return; }
			if (Node.Left != INDEX_NONE)
			{
				CollectFaceBlockers(Node.Left, Index, Axis, bPositive, Out);
				CollectFaceBlockers(Node.Right, Index, Axis, bPositive, Out);
				return;
			}
			for (int32 I = Node.Start; I < Node.Start + Node.Count; ++I)
			{
				const int32 Other = Indices[I];
				if (Other == Index) { continue; }
				const FVector& O = Parts[Other].RelPosM;
				if (bPositive ? O[Axis] <= FaceCoord : O[Axis] >= FaceCoord) { continue; }
				const double HU = 0.5 * BoundsM[Other][U];
				const double HV = 0.5 * BoundsM[Other][V];
				FFaceRect R;
				R.MinU = FMath::Max(-0.5 * D[U], O[U] - C[U] - HU);
				R.MaxU = FMath::Min(0.5 * D[U], O[U] - C[U] + HU);
				R.MinV = FMath::Max(-0.5 * D[V], O[V] - C[V] - HV);
				R.MaxV = FMath::Min(0.5 * D[V], O[V] - C[V] + HV);
				if (R.MaxU - R.MinU > 1.0e-12 && R.MaxV - R.MinV > 1.0e-12) { Out.Add(R); }
			}
		}

		double FaceOcclusion(int32 Index, int32 Axis, bool bPositive) const
		{
			const FVector& D = BoundsM[Index];
			const int32 U = (Axis + 1) % 3, V = (Axis + 2) % 3;
			const double Full = D[U] * D[V];
			if (Full <= 1.0e-18) { return 0.0; }
			TArray<FFaceRect> Rects;
			Rects.Reserve(8);
			CollectFaceBlockers(0, Index, Axis, bPositive, Rects);
			if (Rects.IsEmpty()) { return 0.0; }
			for (const FFaceRect& R : Rects)
			{
				if (R.MinU <= -0.5 * D[U] + 1.0e-12 && R.MaxU >= 0.5 * D[U] - 1.0e-12 &&
					R.MinV <= -0.5 * D[V] + 1.0e-12 && R.MaxV >= 0.5 * D[V] - 1.0e-12)
				{
					return 1.0;
				}
			}
			TArray<double> Xs;
			Xs.Reserve(Rects.Num() * 2);
			for (const FFaceRect& R : Rects) { Xs.Add(R.MinU); Xs.Add(R.MaxU); }
			Xs.Sort();
			double Area = 0.0;
			TArray<FVector2D> Span;
			for (int32 I = 0; I + 1 < Xs.Num(); ++I)
			{
				const double X0 = Xs[I], X1 = Xs[I + 1];
				if (X1 - X0 <= 1.0e-12) { continue; }
				const double XM = 0.5 * (X0 + X1);
				Span.Reset();
				for (const FFaceRect& R : Rects)
				{
					if (R.MinU < XM && R.MaxU > XM) { Span.Add(FVector2D(R.MinV, R.MaxV)); }
				}
				if (Span.IsEmpty()) { continue; }
				Span.Sort([](const FVector2D& A, const FVector2D& B) { return A.X < B.X; });
				double Covered = 0.0, CurMin = Span[0].X, CurMax = Span[0].Y;
				for (int32 S = 1; S < Span.Num(); ++S)
				{
					if (Span[S].X > CurMax) { Covered += CurMax - CurMin; CurMin = Span[S].X; CurMax = Span[S].Y; }
					else { CurMax = FMath::Max(CurMax, Span[S].Y); }
				}
				Covered += CurMax - CurMin;
				Area += Covered * (X1 - X0);
				if (Area >= Full - 1.0e-12) { return 1.0; }
			}
			return FMath::Clamp(Area / Full, 0.0, 1.0);
		}

		// Parts whose centers are upstream along vessel Z for forward (+Z) or
		// reversed (-Z) flow, pruned to the target's projected X/Y bounds.
		void CollectUpstream(int32 NodeIndex, int32 Index, bool bForward, TArray<int32>& Out) const
		{
			const FPartRegion& Node = Nodes[NodeIndex];
			const FVector& C = Parts[Index].RelPosM;
			const FVector& D = BoundsM[Index];
			if (bForward ? Node.Centers.Max.Z <= C.Z + 0.05 : Node.Centers.Min.Z >= C.Z - 0.05) { return; }
			for (int32 Axis = 0; Axis < 2; ++Axis)
			{
				if (Node.Centers.Max[Axis] + 0.5 * Node.MaxDimsM[Axis] <= C[Axis] - 0.5 * D[Axis] ||
					Node.Centers.Min[Axis] - 0.5 * Node.MaxDimsM[Axis] >= C[Axis] + 0.5 * D[Axis]) { return; }
			}
			if (Node.Left != INDEX_NONE)
			{
				CollectUpstream(Node.Left, Index, bForward, Out);
				CollectUpstream(Node.Right, Index, bForward, Out);
				return;
			}
			for (int32 I = Node.Start; I < Node.Start + Node.Count; ++I)
			{
				const int32 Other = Indices[I];
				if (Other == Index) { continue; }
				const double QO = bForward ? Parts[Other].RelPosM.Z : -Parts[Other].RelPosM.Z;
				const double QI = bForward ? C.Z : -C.Z;
				if (QO > QI + 0.05) { Out.Add(Other); }
			}
		}
	};

	// Phase 2 wake shadow and base pressure closure. Only parts with an exposed
	// downstream base cast a wake: attached stacks have their base covered by the
	// next part (exposure ~0) and keep neutral factors 1. A downstream part in
	// the near wake sees a reduced dynamic pressure; a close downstream body also
	// closes the upstream base and lowers its base-drag multiplier.
	void AnalyzeWakeAndBase(TArray<FCosmAeroPart>& Parts, const FPartRegions& Regions)
	{
		for (FCosmAeroPart& P : Parts)
		{
			P.WakeForward = 1.0;
			P.WakeBackward = 1.0;
			P.BaseClosure = 1.0;
		}
		const int32 Num = Parts.Num();
		TArray<int32> Candidates;
		Candidates.Reserve(16);
		for (int32 Pass = 0; Pass < 2; ++Pass)
		{
			const bool bForward = Pass == 0;
			const double Sign = bForward ? 1.0 : -1.0;
			for (int32 I = 0; I < Num; ++I)
			{
				const FCosmAeroPart& P = Parts[I];
				const FVector& C = P.RelPosM;
				const FVector& DP = Regions.BoundsM[I];
				Candidates.Reset();
				Regions.CollectUpstream(0, I, bForward, Candidates);
				if (Candidates.IsEmpty()) { continue; }
				double Wake = bForward ? Parts[I].WakeForward : Parts[I].WakeBackward;
				for (int32 Other : Candidates)
				{
					FCosmAeroPart& U = Parts[Other];
					const double BaseExposure = bForward ? U.Negative.Z : U.Positive.Z;
					if (BaseExposure <= 0.05) { continue; }
					const FVector& O = U.RelPosM;
					const FVector& DU = Regions.BoundsM[Other];
					const double QU = Sign * O.Z, QI = Sign * C.Z;
					if (QU <= QI + 0.05) { continue; }
					const double Gap = (QU - 0.5 * DU.Z) - (QI + 0.5 * DP.Z);
					if (Gap < -0.05) { continue; }
					const double Ox = FMath::Max(0.0,
						FMath::Min(C.X + 0.5 * DP.X, O.X + 0.5 * DU.X) - FMath::Max(C.X - 0.5 * DP.X, O.X - 0.5 * DU.X));
					const double Oy = FMath::Max(0.0,
						FMath::Min(C.Y + 0.5 * DP.Y, O.Y + 0.5 * DU.Y) - FMath::Max(C.Y - 0.5 * DP.Y, O.Y - 0.5 * DU.Y));
					const double Ov = (DP.X * DP.Y > 1.0e-12) ? FMath::Clamp((Ox * Oy) / (DP.X * DP.Y), 0.0, 1.0) : 0.0;
					if (Ov <= 1.0e-4) { continue; }
					const double Db = FMath::Sqrt(FMath::Max(1.0e-6, 4.0 * DU.X * DU.Y / UE_DOUBLE_PI));
					const double G = FMath::Max(Gap, 0.0);
					const double Deficit = 0.65 * Ov * FMath::Exp(-G / FMath::Max(3.5 * Db, 1.0e-6));
					Wake = FMath::Max(0.25, Wake * (1.0 - Deficit));
					if (bForward)
					{
						const double Closure = 1.0 - 0.85 * Ov * (1.0 - FMath::Clamp(G / FMath::Max(2.0 * Db, 1.0e-6), 0.0, 1.0));
						U.BaseClosure = FMath::Min(U.BaseClosure, FMath::Clamp(Closure, 0.15, 1.0));
					}
				}
				if (bForward) { Parts[I].WakeForward = Wake; } else { Parts[I].WakeBackward = Wake; }
			}
		}
	}

	void AddFace(FCosmDragFace& Face, double AreaCd, const FVector& CenterM)
	{
		Face.AreaCd += AreaCd;
		Face.FirstMoment += CenterM * AreaCd;
	}

	void AddPart(FCosmDragCube& Cube, const FCosmAeroPart& Part)
	{
		const double Axial = Part.AxialAreaM2 * Part.AxialCd;
		if (!Part.bTopOccluded)
		{
			AddFace(Cube.Top, Axial, Part.RelPosM);
		}
		if (!Part.bBottomOccluded)
		{
			AddFace(Cube.Bottom, Axial, Part.RelPosM);
		}
		AddFace(Cube.SideX, Part.SideAreaXM2 * Part.SideCd, Part.RelPosM);
		AddFace(Cube.SideY, Part.SideAreaYM2 * Part.SideCd, Part.RelPosM);
		if (Part.JointStrengthN > 0.0)
		{
			Cube.MinJointStrengthN = Cube.MinJointStrengthN <= 0.0
				? Part.JointStrengthN : FMath::Min(Cube.MinJointStrengthN, Part.JointStrengthN);
		}
	}
}

FCosmDragCube CosmVesselAero::BuildDragCube(TArray<FCosmAeroPart>& Parts)
{
	FCosmDragCube Cube;
	if (Parts.IsEmpty())
	{
		return Cube;
	}
	const FPartRegions Regions(Parts);
	for (FCosmAeroPart& Part : Parts)
	{
		Part.bTopOccluded = Part.bBottomOccluded = false;
		Regions.FindOccluders(0, Part);
		AddPart(Cube, Part);
	}
	return Cube;
}

FCosmAeroResult CosmVesselAero::Solve(
	const FCosmDragCube& Cube,
	const FVector& LocalVelocityMps,
	const FVector& LocalUp,
	double DensityKgM3,
	double SpeedOfSoundMps,
	double WingAreaM2,
	double AvgLiftCoeff,
	double ThrustN,
	bool bStruts)
{
	FCosmAeroResult Out;
	Out.DensityKgM3 = FMath::Max(DensityKgM3, 0.0);
	Out.SpeedMps = LocalVelocityMps.Size();
	Out.DynamicPressurePa = 0.5 * Out.DensityKgM3
		* Out.SpeedMps * Out.SpeedMps;
	if (Out.SpeedMps < 0.01 || Out.DynamicPressurePa <= 0.0)
	{
		return Out;
	}

	const FVector VDir = LocalVelocityMps / Out.SpeedMps;
	Out.DragDirLocal = -VDir;
	Out.Mach = Out.SpeedMps / FMath::Max(SpeedOfSoundMps, 1.0);
	const double CosAoA = FMath::Clamp(FVector::DotProduct(VDir, LocalUp.GetSafeNormal()), -1.0, 1.0);
	const double AoA = FMath::Acos(CosAoA);
	Out.AngleOfAttackDeg = FMath::RadiansToDegrees(AoA);

	// ---------------- drag cube ----------------
	const FCosmDragFace& Axial = VDir.Z >= 0.0 ? Cube.Top : Cube.Bottom;
	const FVector Weight = VDir.GetAbs();
	const double AreaCd = Cube.SideX.AreaCd * Weight.X + Cube.SideY.AreaCd * Weight.Y + Axial.AreaCd * Weight.Z;
	const FVector WeightedCp = Cube.SideX.FirstMoment * Weight.X + Cube.SideY.FirstMoment * Weight.Y + Axial.FirstMoment * Weight.Z;
	Out.MinJointStrengthN = Cube.MinJointStrengthN * (bStruts ? 2.6 : 1.0);

	if (AreaCd <= 1.0e-6)
	{
		return Out;
	}

	Out.CenterOfPressureLocalM = WeightedCp / AreaCd;
	Out.DragN = Out.DynamicPressurePa * AreaCd * MachDragMultiplier(Out.Mach);
	Out.DragForceLocalN = Out.DragDirLocal * Out.DragN;

	// ---------------- lifting surfaces ----------------
	if (WingAreaM2 > 0.0 && AvgLiftCoeff > 0.0)
	{
		const double Sin2AoA = FMath::Sin(2.0 * AoA);
		const double CL = AvgLiftCoeff * Sin2AoA;
		Out.LiftN = Out.DynamicPressurePa * WingAreaM2 * CL;

		FVector LiftDir = LocalUp - VDir * CosAoA;
		if (!LiftDir.Normalize())
		{
			LiftDir = FVector::ZeroVector;
		}
		Out.LiftDirLocal = LiftDir;
		Out.LiftForceLocalN = LiftDir * Out.LiftN;

		// Induced drag: CL^2 / (pi * AR * e). AR = 4 is a good default for
		// the compact fins on the demo stack.
		if (Out.DynamicPressurePa > 1.0)
		{
			const double CL2 = CL * CL;
			Out.InducedDragN = Out.DynamicPressurePa * WingAreaM2
				* CL2 / (UE_DOUBLE_PI * 4.0 * 0.85);
		}
		Out.DragN += FMath::Abs(Out.InducedDragN);
		Out.DragForceLocalN = Out.DragDirLocal * Out.DragN;
	}

	// ---------------- structural load ----------------
	// The weld sees thrust, drag, lift and the inertial reaction of the
	// attached parts. The first implementation uses the direct force sum;
	// the center of pressure is retained for future torque/flex.
	Out.LoadN = FMath::Abs(ThrustN) + Out.DragN + FMath::Abs(Out.LiftN);
	return Out;
}

FCosmAeroResult CosmVesselAero::Solve(
	const TArray<FCosmAeroPart>& Parts,
	const FVector& LocalVelocityMps, const FVector& LocalUp, double DensityKgM3,
	double SpeedOfSoundMps, double WingAreaM2, double AvgLiftCoeff, double ThrustN, bool bStruts)
{
	FCosmDragCube Cube;
	for (const FCosmAeroPart& Part : Parts)
	{
		AddPart(Cube, Part);
	}
	return Solve(Cube, LocalVelocityMps, LocalUp, DensityKgM3, SpeedOfSoundMps,
		WingAreaM2, AvgLiftCoeff, ThrustN, bStruts);
}

void CosmVesselAero::BuildParts(const UVesselDefinition& Definition, int32 MinStage, TArray<FCosmAeroPart>& Out)
{
	Out.Reset(Definition.Parts.Num());
	for (int32 Index = 0; Index < Definition.Parts.Num(); ++Index)
	{
		const FCosmVesselPartInstance& Instance = Definition.Parts[Index];
		const UPartDefinition* Part = Instance.Part;
		if (!Part || Instance.Stage < MinStage) { continue; }

		FCosmAeroPart& P = Out.AddDefaulted_GetRef();
		P.DefinitionIndex = Index;
		P.Stage = Instance.Stage;
		P.RelPosM = Instance.RelTransform.GetLocation() * 0.01;
		P.Orientation = Instance.RelTransform.GetRotation().GetNormalized();
		P.DimsM = Part->Physics.SizeM.ComponentMax(FVector(0.05));
		P.WingAreaM2 = FMath::Max(Part->Physics.WingAreaM2, 0.0);
		P.LiftCoeff = FMath::Max(Part->Physics.LiftCoefficient, 0.0);
		P.ParachuteAreaM2 = Part->bParachute ? FMath::Max(Part->ParachuteDragAreaM2, 0.0) : 0.0;
		P.DryMassKg = Part->Physics.DryMassKg;
		P.CenterOfMassM = Part->Physics.CenterOfMassM;
		P.JointStrengthN = CosmStructure::PartJointStrengthN(Instance);
		const ECosmPartShape Shape = Part->Physics.AeroShape;
		const bool bFrustum = Part->Physics.AeroUsesFrustum();
		P.bAircraft = Shape == ECosmPartShape::Aircraft;
		P.Aircraft = P.bAircraft ? Part->Physics.Aircraft : FCosmPartAircraftSpec();
		P.bRound = Shape != ECosmPartShape::Wing && Shape != ECosmPartShape::Cube && !P.bAircraft;
		P.bCone = Shape == ECosmPartShape::Cone;
		// Only true sharp-cone forebodies use the TN D-3088 lookup. Engine bells,
		// parachute packs and frustum shells keep the generic body model they had
		// when authored as Cylinder parts, so the aero model does not depend on
		// which primitive label happens to represent the visual model.
		P.bSharpCone = P.bCone && !Part->HasEngine() && !Part->bParachute && !bFrustum;
		P.bSphereDrag = Shape == ECosmPartShape::Sphere;
		P.bCubeDrag = Shape == ECosmPartShape::Cube;
		P.AxialAreaM2 = (P.bRound ? UE_DOUBLE_PI * 0.25 : 1.0) * P.DimsM.X * P.DimsM.Y;
		P.SideAreaXM2 = P.DimsM.Y * P.DimsM.Z;
		P.SideAreaYM2 = P.DimsM.X * P.DimsM.Z;
		switch (Shape)
		{
		case ECosmPartShape::Cone:
			// SideCd is referenced to the true triangular side silhouette below;
			// 0.80 replaces the old 0.40 that was carried on the bounding rectangle.
			P.AxialCd = 0.24; P.ReverseCd = 0.92; P.SideCd = 0.80;
			break;
		case ECosmPartShape::Sphere:
			P.AxialCd = P.ReverseCd = P.SideCd = 0.45;
			break;
		case ECosmPartShape::Wing:
			// Thin-fin profile/edge drag calibrated with the AGARD-B zero-lift forebody
			// table after the cone lookup and base-drag split (5% thick delta wing).
			P.AxialCd = 0.12; P.ReverseCd = 0.12; P.SideCd = 0.12;
			break;
		case ECosmPartShape::Cube:
			P.AxialCd = P.ReverseCd = P.SideCd = 0.85;
			break;
		default:
			P.AxialCd = P.ReverseCd = 0.72; P.SideCd = 0.68;
			break;
		}
		if (bFrustum)
		{
			// A frustum is a shell of revolution whatever primitive label the part
			// carries: take the flare foredrag, flat-base reverse drag and crossflow
			// drag from the shape itself, independent of the AeroShape label.
			P.TopDiameterM = Part->Physics.TopDiameterM;
			P.AxialCd = 0.72; P.ReverseCd = 0.92; P.SideCd = 0.68;
			P.SideAreaXM2 = P.SideAreaYM2 = .5*(P.DimsM.X + P.TopDiameterM)*P.DimsM.Z;
		}
		else if (Shape == ECosmPartShape::Cone)
		{
			// Side view of a sharp cone is a triangle, not the bounding rectangle.
			P.SideAreaXM2 = .5 * P.DimsM.Y * P.DimsM.Z;
			P.SideAreaYM2 = .5 * P.DimsM.X * P.DimsM.Z;
		}
		else if (Shape == ECosmPartShape::Sphere)
		{
			// Side view of a sphere/ellipsoid is its projected disk area.
			P.SideAreaXM2 = UE_DOUBLE_PI * 0.25 * P.DimsM.Y * P.DimsM.Z;
			P.SideAreaYM2 = UE_DOUBLE_PI * 0.25 * P.DimsM.X * P.DimsM.Z;
		}
		// Model-measured reference areas (silhouette projections of the actual
		// CF25R mesh) override the shape formula where authored on the catalog.
		if (Part->Physics.AeroAxialAreaM2 > 0.0) { P.AxialAreaM2 = Part->Physics.AeroAxialAreaM2; }
		if (Part->Physics.AeroSideAreaXM2 > 0.0) { P.SideAreaXM2 = Part->Physics.AeroSideAreaXM2; }
		if (Part->Physics.AeroSideAreaYM2 > 0.0) { P.SideAreaYM2 = Part->Physics.AeroSideAreaYM2; }
		if (Part->bParachute && !bFrustum)
		{
			// A stowed canopy is a pack, not a sharp nose: use the same blunt body
			// coefficients whether the catalog labels its primitive Cone or Cylinder.
			P.AxialCd = P.ReverseCd = 0.72; P.SideCd = 0.68;
		}
		P.bHeatShield = Part->bHeatShield;
		P.BaseDragScale = (Shape == ECosmPartShape::Sphere || Shape == ECosmPartShape::Cube
			|| Shape == ECosmPartShape::Wing || P.bAircraft) ? 0.0 : 1.0;
		if (P.bHeatShield) { P.ReverseCd = 1.28; } // local -Z is the ablative face
		if (Part->HasEngine()) { P.AxialCd = P.ReverseCd = 0.84; }
		// The catalogue's default 0.30 leaves the shape calibration intact.
		const double ProfileScale = FMath::Max(0.0, Part->Physics.DragCoefficient) / 0.30;
		P.DragScale = ProfileScale;
		P.AxialCd *= ProfileScale;
		P.ReverseCd *= ProfileScale;
		P.SideCd *= ProfileScale;
	}
	if (Out.IsEmpty()) { return; }
	const FPartRegions Regions(Out, true);
	for (int32 I = 0; I < Out.Num(); ++I)
	{
		FCosmAeroPart& P = Out[I];
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			P.Positive[Axis] = 1.0 - Regions.FaceOcclusion(I, Axis, true);
			P.Negative[Axis] = 1.0 - Regions.FaceOcclusion(I, Axis, false);
		}
		P.bTopOccluded = P.Positive.Z <= UE_DOUBLE_SMALL_NUMBER;
		P.bBottomOccluded = P.Negative.Z <= UE_DOUBLE_SMALL_NUMBER;
	}
	AnalyzeWakeAndBase(Out, Regions);
}

namespace
{
	// Section loads in part axes. Local positive X is the stock fin normal,
	// Y the span and Z the chord. The lift vector always lies in the section
	// plane and is orthogonal to the local velocity, even with sideslip.
	// AreaFrac lets SolveParts integrate several span/chord strips per wing while
	// preserving the single-point section law for pure translation.
	FVector WingForce(const FCosmAeroPart& P, const FVector& D, double Q, double Mach,
		double MachCd, double& InducedN, double AreaFrac, bool bLegacy)
	{
		const double D2 = FMath::Square(D.X) + FMath::Square(D.Z);
		const double EdgeCdA = (P.AxialAreaM2 * P.AxialCd * FMath::Square(D.Z)
			+ P.SideAreaYM2 * P.SideCd * FMath::Square(D.Y)) * AreaFrac;
		FVector Force = -D * (Q * MachCd * EdgeCdA);
		if (D2 <= UE_DOUBLE_SMALL_NUMBER) { return Force; }
		const double SectionFraction = FMath::Sqrt(D2);
		const double Sin = D.X / SectionFraction;
		const double Cos = D.Z / SectionFraction;
		const double AR = FMath::Clamp(FMath::Square(P.DimsM.Y) / P.WingAreaM2, 0.5, 12.0);
		// AR + Mach scaling with the AGARD-B transonic lift-slope hump near M 1.0
		// and the TN 3300 supersonic decay beyond M 1.2.
		const double LiftScale = (2.0 * AR / (AR + 2.0)) / FMath::Sqrt(1.0 + 0.18 * Mach * Mach)
			* WingLiftMachFactor(Mach) * (bLegacy ? 1.0 : SupersonicWingLiftSlopeDecay(Mach));
		// Sharp stall: linear (2U) through ~12 deg, peak near 13.5 deg, then drops fast.
		// The old 2U/(1+U^2) stalled far too early for the AGARD-B delta wing, which
		// stays linear out to 12 deg.
		const double U = Sin / 0.285;
		const double U2 = U * U;
		const double U4 = U2 * U2;
		const double U12 = U4 * U4 * U4;
		const double CL = P.LiftCoeff * LiftScale * (2.0 * U / (1.0 + U12)) * Cos;
		const double QS = Q * P.WingAreaM2 * AreaFrac * D2;
		const double SubsonicK = 1.0 / (UE_DOUBLE_PI * AR * 0.82);
		const double LiftK = bLegacy ? SubsonicK : FMath::Max(SubsonicK, SupersonicWingLiftDragK(Mach));
		const double Di = QS * CL * CL * LiftK;
		InducedN += Di;
		Force -= FVector(Cos, 0.0, -Sin) * (QS * CL);
		// Attached flow: induced drag plus a reduced crossflow/viscous term (0.68
		// of the old 1.14 coefficient) calibrated to the AGARD-B CDf at 6-12 deg;
		// the full 1.14 crossflow term ramps back in beyond the attached range
		// (~14 deg -> 34 deg) as separated-flow drag for post-stall buffet.
		const double AbsSin = FMath::Abs(Sin);
		double CrossCoeff = 1.14;
		if (!bLegacy)
		{
			constexpr double SinSepStart = 0.241922; // sin 14 deg
			constexpr double SinSepFull = 0.559193;  // sin 34 deg
			const double T = FMath::Clamp((AbsSin - SinSepStart) / (SinSepFull - SinSepStart), 0.0, 1.0);
			const double Separated = T * T * (3.0 - 2.0 * T);
			CrossCoeff = FMath::Lerp(0.74, 1.14, Separated);
		}
		Force -= FVector(Sin, 0.0, Cos) * (Di + QS * CrossCoeff * MachCd * Sin * Sin);
		return Force;
	}

	FVector BodyForce(const FCosmAeroPart& P, const FVector& D, double Q, double Mach, double MachCd,
		double& OutBaseDragN, bool bLegacy)
	{
		// Axial exposure is independent of the visible flank. A stacked tank
		// still produces cross-flow drag when the nose hides its forward face.
		if (P.bSphereDrag)
		{
			// A sphere (or oblate/prolate spheroid) is isotropic about the flow:
			// pressure drag points straight along -D with no lift component. Use the
			// projected ellipse area for the local flow direction so non-spherical
			// "Sphere" parts keep the right silhouette without inventing lift.
			const double AreaX = UE_DOUBLE_PI * 0.25 * P.DimsM.Y * P.DimsM.Z;
			const double AreaY = UE_DOUBLE_PI * 0.25 * P.DimsM.X * P.DimsM.Z;
			const double AreaZ = P.AxialAreaM2;
			const double Projected = FMath::Sqrt(FMath::Square(AreaX * D.X) + FMath::Square(AreaY * D.Y)
				+ FMath::Square(AreaZ * D.Z));
			const double Exposed = P.Exposure(P.Orientation.RotateVector(D));
			return -D * (Q * SphereDragCd(Mach) * P.DragScale * Projected * Exposed);
		}
		const double Axial = P.Exposure(P.Orientation.GetAxisZ() * (D.Z >= 0.0 ? 1.0 : -1.0));
		double CdA = 0.0;
		if (D.Z >= 0.0)
		{
			if (P.TopDiameterM > 0.0 && P.DimsM.X > P.TopDiameterM)
			{
				// Expanding frustum shoulder: treat the exposed projected annulus as a
				// conical shoulder with the same foredrag lookup at its flare angle.
				const double FlareAngle = FMath::Atan2(0.5 * (P.DimsM.X - P.TopDiameterM), FMath::Max(P.DimsM.Z, 1.0e-6));
				CdA = Axial * P.AxialAreaM2 * D.Z * D.Z * ConeForedragCd(FlareAngle, Mach) * P.DragScale;
			}
			else if (P.bSharpCone)
			{
				// Sharp cone forebody: half-angle lookup from TN D-3088 Fig. 13.
				const double HalfAngle = FMath::Atan2(0.5 * P.DimsM.X, FMath::Max(P.DimsM.Z, 1.0e-6));
				CdA = Axial * P.AxialAreaM2 * D.Z * D.Z * ConeForedragCd(HalfAngle, Mach) * P.DragScale;
			}
			else
			{
				CdA = Axial * P.AxialAreaM2 * D.Z * D.Z * AxialCdAt(P, Mach, MachCd, true);
			}
		}
		else
		{
			CdA = Axial * P.AxialAreaM2 * D.Z * D.Z * AxialCdAt(P, Mach, MachCd, false);
		}
		FVector Force = -D * (Q * CdA);
		if (D.Z > 0.0 && P.BaseDragScale > 0.0)
		{
			// Low pressure on the aft-facing open base adds wake drag. Shapes whose
			// nominal Cd already includes the wake (sphere/cube/wing) opt out.
			const double BaseExposure = P.Exposure(-P.Orientation.GetAxisZ());
			if (BaseExposure > 0.0)
			{
				const double BaseCdA = BaseExposure * P.AxialAreaM2 * D.Z * D.Z
					* BasePressureCdAbs(Mach) * P.BaseDragScale * P.DragScale
					* (bLegacy ? 1.0 : FMath::Clamp(P.BaseClosure, 0.0, 1.0));
				OutBaseDragN += Q * BaseCdA;
				Force -= D * (Q * BaseCdA);
			}
		}
		const FVector Across(D.X, D.Y, 0.0);
		const double S = Across.Size();
		if (S > UE_DOUBLE_SMALL_NUMBER)
		{
			const FVector Side = Across / S;
			const double SideExposure = P.Exposure(P.Orientation.RotateVector(Side));
			const double A = P.SideAreaXM2 * FMath::Abs(Side.X);
			const double B = P.SideAreaYM2 * FMath::Abs(Side.Y);
			const double SideArea = P.bRound ? FMath::Sqrt(A * A + B * B) : A + B;
			// Linear normal-force slope at changes of section, quadratic crossflow
			// on the exposed length of the hull. Both oppose lateral motion.
			// The taper contributes at most the annular change in cross-section.
			// A matching upper tank is already counted by axial exposure.
			const double Shoulder = P.TopDiameterM > 0.
				? FMath::Min(Axial, 1. - FMath::Square(P.TopDiameterM / P.DimsM.X)) : Axial;
			// Slender-body linear normal force: the cone nose scales with its half-angle,
			// a frustum with its annular area change, other shapes keep the generic 0.20
			// shoulder. High Mach trims the body slope to the HB-2 measured decay.
			double Slope = 0.20;
			if (P.TopDiameterM > 0.0)
			{
				Slope = FrustumNormalSlope;
			}
			else if (P.bSharpCone)
			{
				Slope = ConeNormalSlope(FMath::Atan2(0.5 * P.DimsM.X, P.DimsM.Z));
			}
			const double Section = Slope * Shoulder * P.AxialAreaM2 * D.Z * D.Z
				* BodyNormalMachFactor(Mach) * BodyNormalTransonicFactor(Mach);
			Force -= Across * (Q * (Section + SideArea * SideExposure * SideCdAt(P, Mach, MachCd, bLegacy) * S));
		}
		return Force;
	}

	// Shallow spherical cap, hot face along -Z. For local surface coordinate
	// x the normal inflow is Vn + x*(Vx/Rc + omega_y), similarly for y.
	// Integrate the linear term of normal pressure proportional to inflow^2
	// over the disk (mean x^2 = r^2/4). The resultant normal passes through
	// the centre of curvature. A COM above that centre remains unstable.
	FVector ShieldForce(const FCosmAeroPart& P, const FVector& V, const FVector& Omega, double Density,
		double Mach, double MachCd, FVector& PointM, bool bLegacy)
	{
		const double Radius = 0.5 * FMath::Min(P.DimsM.X, P.DimsM.Y);
		const double Rc = Radius * 2.5;
		const FVector Pole(0, 0, -0.5 * P.DimsM.Z);
		const FVector Tangent = V + FVector::CrossProduct(Omega, Pole);
		const FVector Gradient(Tangent.X / Rc + Omega.Y, Tangent.Y / Rc - Omega.X, 0);
		const FVector Offset = (Gradient * (Radius * Radius / (2.0 * FMath::Max(-V.Z, 0.01))))
			.GetClampedToMaxSize(0.75 * Radius);
		PointM += P.Orientation.RotateVector(Pole + Offset);
		const double Load = 0.5 * Density * ShieldDragCd(Mach) * P.DragScale * P.AxialAreaM2
			* P.Exposure(-P.Orientation.GetAxisZ()) * V.Z * V.Z;
		const FVector Lateral(V.X, V.Y, 0);
		const double SideSpeed = Lateral.Size();
		const double Side = P.Exposure(P.Orientation.RotateVector(Lateral.GetSafeNormal()));
		const double RimArea = 2.0 * Radius * P.DimsM.Z;
		return (FVector::UpVector - Offset / Rc) * Load
			- Lateral * (0.5 * Density * SideCdAt(P, Mach, MachCd, bLegacy) * Side * RimArea * SideSpeed);
	}

	// ------------------------------------------------------------------
	// Single-piece aircraft (AeroShape == Aircraft)
	// ------------------------------------------------------------------
	double TableLookup(const double* Xs, const double* Ys, int32 Num, double X)
	{
		if (X <= Xs[0]) { return Ys[0]; }
		if (X >= Xs[Num - 1]) { return Ys[Num - 1]; }
		int32 Hi = 1;
		while (Hi < Num - 1 && Xs[Hi] < X) { ++Hi; }
		const double Span = Xs[Hi] - Xs[Hi - 1];
		const double T = Span > 1.0e-9 ? (X - Xs[Hi - 1]) / Span : 0.0;
		return FMath::Lerp(Ys[Hi - 1], Ys[Hi], T);
	}

	/** Lift-slope Mach factor: mild subsonic rise, transonic hump, supersonic decay. */
	double AircraftLiftMachFactor(double Mach)
	{
		static const double M[] = {0.0, 0.6, 0.85, 1.0, 1.15, 1.4, 1.6, 2.0, 2.5, 3.0};
		static const double L[] = {1.0, 1.02, 1.07, 1.15, 1.08, 0.86, 0.72, 0.52, 0.40, 0.33};
		return TableLookup(M, L, UE_ARRAY_COUNT(M), Mach);
	}

	/** Transonic wave-drag hump (peak 1.0 at M 1.05) plus a small supersonic floor ramp. */
	double AircraftWaveShape(double Mach)
	{
		const double Peak = Mach <= 1.05
			? FMath::Exp(-FMath::Square((Mach - 1.05) / 0.17))
			: FMath::Exp(-FMath::Square((Mach - 1.05) / 0.55));
		return Peak + 0.25 * FMath::Clamp((Mach - 1.2) / 1.3, 0.0, 1.0);
	}

	/**
	 * Legacy lumped wing-body-tail aircraft load in part axes, moments about the part CG.
	 * D is the unit flow direction in part axes (positive AoA when D.X < 0),
	 * Omega the air-relative angular velocity in part axes, Q the dynamic pressure.
	 */
	FVector AircraftLumpedForce(const FCosmAeroPart& P, const FVector& D, const FVector& Omega,
		double Q, double Speed, double Mach, FVector& OutMomentLocalNm)
	{
		const FCosmPartAircraftSpec& A = P.Aircraft;
		OutMomentLocalNm = FVector::ZeroVector;
		const double S = FMath::Max(P.WingAreaM2, 1.0e-3);
		const double Span = FMath::Max(P.DimsM.Y, 0.1);
		const double AR = FMath::Clamp(Span * Span / S, 0.5, 12.0);
		const double MAC = A.MACM > 0.0 ? A.MACM : FMath::Max(S / Span, 0.1);
		const double Dp2 = FMath::Square(D.X) + FMath::Square(D.Z);
		const double Dp = FMath::Sqrt(Dp2);
		const double Alpha = Dp > 1.0e-4 ? FMath::Atan2(-D.X, D.Z) : 0.0;
		const double AbsAlpha = FMath::Abs(Alpha);
		const double Sign = Alpha >= 0.0 ? 1.0 : -1.0;
		const double Stall = FMath::DegreesToRadians(FMath::Clamp(A.StallAoADeg, 4.0, 45.0));
		const double CLPeak = FMath::Max(A.MaxLiftCoeff, 0.05);
		const double CLa = FMath::Max(A.LiftSlopePerRad, 0.0) * AircraftLiftMachFactor(Mach) * Dp2;
		double CL = 0.0;
		if (AbsAlpha <= Stall)
		{
			CL = FMath::Clamp(CLa * Alpha, -CLPeak, CLPeak);
		}
		else
		{
			// Post-stall cross-fade from the wing stall break to flat-plate lift.
			const double CLStall = Sign * FMath::Min(CLa * Stall, CLPeak);
			const double T = FMath::Clamp((AbsAlpha - Stall) / FMath::DegreesToRadians(7.0), 0.0, 1.0);
			const double Blend = T * T * (3.0 - 2.0 * T);
			CL = FMath::Lerp(CLStall, 1.05 * FMath::Sin(2.0 * Alpha), Blend);
		}
		const double SubsonicK = FMath::Max(A.InducedDragFactor, 0.0) / (UE_DOUBLE_PI * AR * 0.85);
		const double CDi = CL * CL * FMath::Max(SubsonicK, SupersonicFlatPlateLiftDragK(Mach));
		const double StallFrac = FMath::Clamp((AbsAlpha - 0.55 * Stall) / (0.75 * Stall), 0.0, 1.0);
		const double CDSep = 0.45 * FMath::Square(FMath::Sin(Alpha)) * StallFrac;
		const double CDBeta = (FMath::Max(A.SideAreaM2, 0.0) / S) * 0.30 * FMath::Pow(FMath::Abs(D.Y), 3.0);
		const double CD0 = (FMath::Max(A.ZeroLiftDragAreaM2, 0.0)
			+ FMath::Max(A.WaveDragAreaM2, 0.0) * AircraftWaveShape(Mach)) / S;
		const double CD = CD0 + CDi + CDSep + CDBeta;
		const double Qp = Q * Dp2;
		const FVector LiftDir(FMath::Cos(Alpha), 0.0, FMath::Sin(Alpha));
		const FVector WingF = LiftDir * (Qp * S * CL) - D * (Q * S * CD);
		const FVector Rw(0.0, 0.0, A.WingACOffsetM);
		FVector F = WingF;
		FVector M = FVector::CrossProduct(Rw, WingF);
		// Wing airfoil zero-lift pitching moment (nose-down) about the AC.
		// Local +Y torque pitches the nose up (positive AoA rate), so a
		// nose-down moment is +Y. The old negative sign trimmed the aircraft
		// hands-off at about -1.8 deg AoA, i.e. with persistent downforce.
		M.Y += 0.012 * Qp * S * MAC * (1.0 + 0.5 * FMath::Square(FMath::Sin(Alpha)));

		// Horizontal stabilator: downwash, tail arm and pitch-rate damping via local velocity.
		if (A.TailAreaM2 > 0.0 && A.TailLiftSlopePerRad > 0.0 && A.TailArmM > 0.0)
		{
			const FVector Rt(0.0, 0.0, -A.TailArmM);
			const FVector Vt = D * Speed + FVector::CrossProduct(Omega, Rt);
			const double Vt2 = Vt.SizeSquared();
			if (Vt2 > 1.0e-4 && Speed > 0.05)
			{
				const double VtLen = FMath::Sqrt(Vt2);
				const FVector Dt = Vt / VtLen;
				const double AlphaT = FMath::Atan2(-Dt.X, FMath::Max(Dt.Z, 0.05));
				const double Eps = FMath::Clamp(A.DownwashGradient, 0.0, 1.0) * Alpha;
				const double CLt = 0.95 * FMath::Tanh(A.TailLiftSlopePerRad * AircraftLiftMachFactor(Mach) * (AlphaT - Eps) / 0.95);
				const double Qt = Q * Vt2 / FMath::Max(Speed * Speed, 1.0e-6);
				const FVector LiftDirT(FMath::Cos(AlphaT), 0.0, FMath::Sin(AlphaT));
				const double TailK = FMath::Max(0.9 / (UE_DOUBLE_PI * 4.0 * 0.8), SupersonicFlatPlateLiftDragK(Mach));
				const double CDt = 0.010 + TailK * CLt * CLt;
				const FVector Ft = LiftDirT * (Qt * A.TailAreaM2 * CLt) - Dt * (Qt * A.TailAreaM2 * CDt);
				F += Ft;
				M += FVector::CrossProduct(Rt, Ft);
			}
		}

		// Fuselage crossflow side force and vertical-tail weathercock/yaw damping.
		const double Beta = FMath::Asin(FMath::Clamp(D.Y, -1.0, 1.0));
		const double Sb = FMath::Max(A.SideAreaM2, 0.0) * 0.6;
		F.Y += -Q * Sb * FMath::Abs(FMath::Sin(Beta)) * FMath::Sin(Beta);
		if (A.VertTailAreaM2 > 0.0 && A.VertTailLiftSlopePerRad > 0.0 && A.TailArmM > 0.0)
		{
			const FVector Rv(0.0, 0.0, -A.TailArmM);
			const FVector Vv = D * Speed + FVector::CrossProduct(Omega, Rv);
			const double Vv2 = Vv.SizeSquared();
			if (Vv2 > 1.0e-4 && Speed > 0.05)
			{
				const FVector Dv = Vv / FMath::Sqrt(Vv2);
				const double BetaV = FMath::Asin(FMath::Clamp(Dv.Y, -1.0, 1.0));
				const double CLv = FMath::Clamp(-A.VertTailLiftSlopePerRad * AircraftLiftMachFactor(Mach) * BetaV, -1.0, 1.0);
				const double Qv = Q * Vv2 / FMath::Max(Speed * Speed, 1.0e-6);
				const FVector Fv(0.0, Qv * A.VertTailAreaM2 * CLv, 0.0);
				F += Fv;
				M += FVector::CrossProduct(Rv, Fv);
			}
		}
		// Pitch and roll damping about the body axes (wing-body contributions; the
		// horizontal tail also damps pitch through its local velocity above).
		M.Y -= Q * S * MAC * FMath::Max(A.PitchDampingCoeff, 0.0) * Omega.Y * MAC
			/ (2.0 * FMath::Max(Speed, 1.0));
		M.Z -= Q * S * Span * Span / (2.0 * FMath::Max(Speed, 1.0))
			* FMath::Max(A.RollDampingCoeff, 0.0) * Omega.Z;
		OutMomentLocalNm = M;
		return F;
	}

	struct FAircraftCompLoadLocal
	{
		FName Name;
		ECosmAirframeComponent Kind = ECosmAirframeComponent::Other;
		FVector ForcePartN = FVector::ZeroVector;
		FVector PointPartM = FVector::ZeroVector;
		double AoaDeg = 0.0;
		double Cl = 0.0;
	};

	/** Wing lift coefficient with the calibrated stall break, flat-plate blend and camber CL0. */
	double AircraftWingCL(double Alpha, double Stall, double CLPeak, double CLa, double CL0 = 0.0)
	{
		const double AbsAlpha = FMath::Abs(Alpha);
		const double Sign = Alpha >= 0.0 ? 1.0 : -1.0;
		const double Linear = CLa * Alpha + CL0;
		if (AbsAlpha <= Stall)
		{
			// Cambered (flapped) sections may carry more lift before the break.
			const double LocalPeak = CLPeak + FMath::Max(0.0, Sign * CL0);
			return FMath::Clamp(Linear, -LocalPeak, LocalPeak);
		}
		const double CLStall = FMath::Clamp(CLa * Stall + CL0, -CLPeak, CLPeak);
		const double T = FMath::Clamp((AbsAlpha - Stall) / FMath::DegreesToRadians(7.0), 0.0, 1.0);
		const double Blend = T * T * (3.0 - 2.0 * T);
		return FMath::Lerp(CLStall, 1.05 * FMath::Sin(2.0 * Alpha), Blend);
	}

	/**
	 * Distributed airframe load: evaluates the local flow at every modeled
	 * component (wing panels, control surfaces, stabilators, canted fins,
	 * fuselage sections, intakes, LERX, nozzles) and sums force + moment about
	 * the part CG.  With FCosmAirframeControlState zero-initialised this is the
	 * clean, gear-up configuration used by isolated wind-tunnel probes.
	 */
	FVector AircraftComponentForce(const FCosmAeroPart& P, const FVector& D, const FVector& Omega,
		double Q, double Speed, double Mach, FVector& OutMomentLocalNm, TArray<FAircraftCompLoadLocal>* OutLoads,
		const FCosmAirframeControlState& Controls)
	{
		const FCosmPartAircraftSpec& A = P.Aircraft;
		OutMomentLocalNm = FVector::ZeroVector;
		// High-alpha refinements apply to the real-geometry oriented lifting
		// surfaces (F/A-18D). Legacy component aircraft (F-35A) keep bit-identical
		// coefficients and post-stall behavior.
		bool bRealGeometryAero = false;
		for (const FCosmAirframeComponent& Probe : A.Components)
		{
			if (Probe.bOrientedAero) { bRealGeometryAero = true; break; }
		}
		const double S = FMath::Max(P.WingAreaM2, 1.0e-3);
		const double Span = FMath::Max(P.DimsM.Y, 0.1);
		const double AR = FMath::Clamp(Span * Span / S, 0.5, 12.0);
		const double MAC = A.MACM > 0.0 ? A.MACM : FMath::Max(S / Span, 0.1);
		const double Dp2 = FMath::Square(D.X) + FMath::Square(D.Z);
		const double Dp = FMath::Sqrt(Dp2);
		const double Alpha = Dp > 1.0e-4 ? FMath::Atan2(-D.X, D.Z) : 0.0;
		const double Stall = FMath::DegreesToRadians(FMath::Clamp(A.StallAoADeg, 4.0, 45.0));
		const double CLPeak = FMath::Max(A.MaxLiftCoeff, 0.05);
		const double MachF = AircraftLiftMachFactor(Mach);
		const double WaveShape = AircraftWaveShape(Mach);
		const double V2Ref = FMath::Max(Speed * Speed, 1.0e-6);
		// Wing fold: outer panels turn vertical, collapse in planform and add bluff drag.
		const double FoldDeg = FMath::Clamp(Controls.WingFoldDeg, 0.0, 93.0);
		const double FoldRad = FMath::DegreesToRadians(FoldDeg);
		const double FoldCos = FMath::Max(FMath::Cos(FoldRad), 0.02);
		const double FoldLock = 1.0 - FMath::Clamp((FoldDeg - 2.0) / 10.0, 0.0, 1.0);
		const double GearDeploy = FMath::Clamp(Controls.GearDeployment, 0.0, 1.0);
		const double HookDeploy = FMath::Clamp(Controls.HookDeployment, 0.0, 1.0);
		// Flaps and leading-edge flaps raise the usable lift coefficient.
		const double FlapAvg = FMath::Max(0.0, 0.5 * (Controls.FlapL + Controls.FlapR));
		const double SlatAvg = FMath::Max(0.0, 0.5 * (Controls.SlatL + Controls.SlatR));
		const double HighLiftBonus = 0.25 * FMath::Sin(FMath::Clamp(FlapAvg / 45.0, 0.0, 1.0) * UE_DOUBLE_HALF_PI)
			+ 0.20 * FMath::Sin(FMath::Clamp(SlatAvg / 19.0, 0.0, 1.0) * UE_DOUBLE_HALF_PI);
		const double CLPeakEff = CLPeak + HighLiftBonus;
		FVector F = FVector::ZeroVector;
		FVector M = FVector::ZeroVector;
		TArray<FAircraftCompLoadLocal, TInlineAllocator<40>> Loads;
		auto Record = [&Loads, &F, &M, &P](const FCosmAirframeComponent& C, const FVector& CompF, double AoaDeg, double Cl)
		{
			F += CompF;
			// Force acts at the calibrated aerodynamic centre (or real body centroid),
			// while CenterM/SizeM/Orientation carry the real geometry for display/CFD.
			const FVector R = C.AeroCenterM - P.CenterOfMassM;
			M += FVector::CrossProduct(R, CompF);
			FAircraftCompLoadLocal& L = Loads.AddDefaulted_GetRef();
			L.Name = C.Name;
			L.Kind = C.Kind;
			L.ForcePartN = CompF;
			L.PointPartM = C.AeroCenterM;
			L.AoaDeg = AoaDeg;
			L.Cl = Cl;
		};
		auto IsLiftingKind = [](ECosmAirframeComponent Kind)
		{
			return Kind == ECosmAirframeComponent::Wing || Kind == ECosmAirframeComponent::Aileron
				|| Kind == ECosmAirframeComponent::Flap || Kind == ECosmAirframeComponent::Slat;
		};

		// Pass 1: wing lifting surfaces (local flow at each panel, coupled induced drag).
		struct FWingEval
		{
			FVector Dl = FVector::ZeroVector;
			FQuat Frame = FQuat::Identity;
			bool bOriented = false;
			double Alpha = 0.0;
			double Dp2 = 0.0;
			double Cl = 0.0;
			double Area = 0.0;
			double DeltaRad = 0.0;
			double FoldF = 1.0;
			int32 Index = INDEX_NONE;
		};
		double WingAreaUsed = 0.0;
		double WingLiftSum = 0.0;
		TArray<FWingEval, TInlineAllocator<16>> WingEvals;
		for (int32 I = 0; I < A.Components.Num(); ++I)
		{
			const FCosmAirframeComponent& C = A.Components[I];
			if (!IsLiftingKind(C.Kind) || C.AreaM2 <= 0.0) { continue; }
			const FVector R = C.AeroCenterM - P.CenterOfMassM;
			const FVector V = D * Speed + FVector::CrossProduct(Omega, R);
			const double VLen = V.Size();
			const FVector Dl = VLen > 1.0e-6 ? V / VLen : D;
			// Real swept surface frame: normalise the flow in the panel's own
			// normal/span/chord axes so alpha and the lift direction follow sweep.
			const bool bOriented = C.bOrientedAero;
			const FQuat Frame = bOriented ? C.Orientation.GetNormalized() : FQuat::Identity;
			const FVector DlLocal = bOriented ? Frame.UnrotateVector(Dl) : Dl;
			const double Dp2i = FMath::Square(DlLocal.X) + FMath::Square(DlLocal.Z);
			const double Alphai = Dp2i > 1.0e-8 ? FMath::Atan2(-DlLocal.X, DlLocal.Z) : 0.0;
			const int32 Side = C.AeroCenterM.Y >= 0.0 ? 1 : 0;
			double DeltaDeg = 0.0;
			bool bControl = false;
			switch (C.Kind)
			{
			case ECosmAirframeComponent::Aileron:
				DeltaDeg = Side ? Controls.AileronR : Controls.AileronL;
				bControl = true;
				break;
			case ECosmAirframeComponent::Flap:
				DeltaDeg = Side ? Controls.FlapR : Controls.FlapL;
				bControl = true;
				break;
			case ECosmAirframeComponent::Slat:
				DeltaDeg = Side ? Controls.SlatR : Controls.SlatL;
				bControl = true;
				break;
			default: break;
			}
			const double FoldFactor = (C.bFoldDependent && FoldDeg > 0.5) ? FoldCos : 1.0;
			if (C.bFoldDependent && bControl && FoldDeg > 0.5)
			{
				// The ailerons lock faired as the wing folds.
				DeltaDeg *= FoldLock;
			}
			FWingEval E;
			E.Index = I;
			E.Dl = Dl;
			E.Frame = Frame;
			E.bOriented = bOriented;
			E.Alpha = Alphai;
			E.Dp2 = Dp2i;
			E.Area = C.AreaM2 * FoldFactor;
			E.DeltaRad = FMath::DegreesToRadians(DeltaDeg);
			E.FoldF = FoldFactor;
			const double CL0 = C.ControlEffectiveness * E.DeltaRad;
			E.Cl = AircraftWingCL(Alphai, Stall, CLPeakEff, FMath::Max(A.LiftSlopePerRad, 0.0) * MachF * Dp2i, CL0);
			WingEvals.Add(E);
			WingAreaUsed += E.Area;
			WingLiftSum += E.Area * E.Cl;
		}
		const double WingCLAvg = WingAreaUsed > 1.0e-9 ? WingLiftSum / WingAreaUsed : 0.0;
		const double SubsonicWingK = FMath::Max(A.InducedDragFactor, 0.0) / (UE_DOUBLE_PI * AR * 0.85);
		const double CDi = WingCLAvg * WingCLAvg
			* FMath::Max(SubsonicWingK, SupersonicFlatPlateLiftDragK(Mach));
		for (const FWingEval& E : WingEvals)
		{
			const FCosmAirframeComponent& C = A.Components[E.Index];
			const double AbsDelta = FMath::Abs(E.DeltaRad);
			const double SinD = FMath::Sin(AbsDelta);
			double ExtraDrag = 0.0;
			switch (C.Kind)
			{
			case ECosmAirframeComponent::Flap: ExtraDrag = 0.055 * SinD * SinD + 0.010 * SinD; break;
			case ECosmAirframeComponent::Aileron: ExtraDrag = 0.008 * SinD * SinD; break;
			case ECosmAirframeComponent::Slat: ExtraDrag = 0.015 * SinD * SinD; break;
			default: break;
			}
			const double FoldDrag = (C.bFoldDependent && FoldDeg > 0.5)
				? C.AreaM2 * (1.0 - E.FoldF) * 0.30 * FMath::Square(FMath::Sin(FoldRad)) : 0.0;
			const double StallFrac = FMath::Clamp((FMath::Abs(E.Alpha) - 0.55 * Stall) / (0.75 * Stall), 0.0, 1.0);
			const double CDSep = 0.45 * FMath::Square(FMath::Sin(E.Alpha)) * StallFrac;
			FVector LiftDir(FMath::Cos(E.Alpha), 0.0, FMath::Sin(E.Alpha));
			if (E.bOriented) { LiftDir = E.Frame.RotateVector(LiftDir); }
			const FVector Fi = LiftDir * (Q * E.Dp2 * E.Area * E.Cl)
				- E.Dl * (Q * E.Area * (CDi + CDSep + ExtraDrag))
				- E.Dl * (Q * (FMath::Max(C.DragAreaM2, 0.0) * E.FoldF
					+ FMath::Max(C.WaveDragAreaM2, 0.0) * WaveShape * E.FoldF + FoldDrag));
			Record(C, Fi, FMath::RadiansToDegrees(E.Alpha), E.Cl);
			// Wing airfoil zero-lift moment share + wing-body pitch/roll damping share.
			M.Y += 0.012 * (Q * E.Dp2) * E.Area * MAC * (1.0 + 0.5 * FMath::Square(FMath::Sin(E.Alpha)));
			M.Y -= Q * E.Area * MAC * MAC * FMath::Max(A.PitchDampingCoeff, 0.0) * Omega.Y / (2.0 * FMath::Max(Speed, 1.0));
			M.Z -= Q * E.Area * Span * Span / (2.0 * FMath::Max(Speed, 1.0)) * FMath::Max(A.RollDampingCoeff, 0.0) * Omega.Z;
		}

		// Pass 2: stabilators, rudders, fins, LERX, speed brake, bodies and deployed drag items.
		for (int32 I = 0; I < A.Components.Num(); ++I)
		{
			const FCosmAirframeComponent& C = A.Components[I];
			if (IsLiftingKind(C.Kind)) { continue; }
			const FVector R = C.AeroCenterM - P.CenterOfMassM;
			const FVector V = D * Speed + FVector::CrossProduct(Omega, R);
			const double V2 = V.SizeSquared();
			const double Ratio = V2 / V2Ref;
			const FVector Dl = V2 > 1.0e-8 ? V / FMath::Sqrt(V2) : D;
			switch (C.Kind)
			{
			case ECosmAirframeComponent::Stabilator:
			{
				if (C.AreaM2 <= 0.0 || A.TailLiftSlopePerRad <= 0.0 || V2 <= 1.0e-4 || Speed <= 0.05) { break; }
				const bool bOriented = C.bOrientedAero;
				const FQuat Frame = bOriented ? C.Orientation.GetNormalized() : FQuat::Identity;
				const FVector DlLocal = bOriented ? Frame.UnrotateVector(Dl) : Dl;
				const double AlphaT = FMath::Atan2(-DlLocal.X, FMath::Max(DlLocal.Z, 0.05));
				const double Eps = FMath::Clamp(A.DownwashGradient, 0.0, 1.0) * Alpha;
				const bool bRight = C.AeroCenterM.Y >= 0.0;
				const double DeflRad = FMath::DegreesToRadians(bRight ? Controls.StabilatorR : Controls.StabilatorL);
				// All-moving stabilator: deflection shifts the local incidence directly.
				// Real-geometry aircraft use a slightly higher stall CL cap (1.05),
				// giving the nose-down authority needed to recover from deep stall.
				const double StabCap = bRealGeometryAero ? 1.05 : 0.95;
				const double CLt = StabCap * FMath::Tanh(A.TailLiftSlopePerRad * MachF * (AlphaT - Eps + DeflRad) / StabCap);
				const double Qt = Q * Ratio;
				// Lift acts perpendicular to the stabilator's own chord line (real sweep frame).
				const double LiftAng = AlphaT + DeflRad;
				FVector LiftDirT(FMath::Cos(LiftAng), 0.0, FMath::Sin(LiftAng));
				if (bOriented) { LiftDirT = Frame.RotateVector(LiftDirT); }
				const double TailK = FMath::Max(0.9 / (UE_DOUBLE_PI * 4.0 * 0.8), SupersonicFlatPlateLiftDragK(Mach));
				const double CDt = 0.010 + TailK * CLt * CLt + 0.020 * FMath::Square(FMath::Sin(DeflRad));
				const FVector Ft = LiftDirT * (Qt * C.AreaM2 * CLt)
					- Dl * (Qt * (C.AreaM2 * CDt + FMath::Max(C.WaveDragAreaM2, 0.0) * WaveShape));
				Record(C, Ft, FMath::RadiansToDegrees(AlphaT), CLt);
				break;
			}
			case ECosmAirframeComponent::VerticalTail:
			{
				if (C.AreaM2 <= 0.0 || A.VertTailLiftSlopePerRad <= 0.0 || V2 <= 1.0e-4 || Speed <= 0.05) { break; }
				const double BetaV = FMath::Asin(FMath::Clamp(Dl.Y, -1.0, 1.0));
				const double CLv = FMath::Clamp(-A.VertTailLiftSlopePerRad * MachF * BetaV, -1.0, 1.0);
				const FVector Fv = FVector(0.0, Q * Ratio * C.AreaM2 * CLv, 0.0)
					- Dl * (Q * Ratio * (FMath::Max(C.DragAreaM2, 0.0)
						+ FMath::Max(C.WaveDragAreaM2, 0.0) * WaveShape));
				Record(C, Fv, FMath::RadiansToDegrees(BetaV), CLv);
				break;
			}
			case ECosmAirframeComponent::Rudder:
			{
				if (C.AreaM2 <= 0.0 || V2 <= 1.0e-4 || Speed <= 0.05) { break; }
				const bool bRight = C.AeroCenterM.Y >= 0.0;
				const double DeflRad = FMath::DegreesToRadians(bRight ? Controls.RudderR : Controls.RudderL);
				// Positive TE-right deflection adds +Y side force (+X torque).
				const double BetaV = FMath::Asin(FMath::Clamp(Dl.Y, -1.0, 1.0));
				const double CE = C.ControlEffectiveness > 0.0 ? C.ControlEffectiveness
					: FMath::Max(A.VertTailLiftSlopePerRad, 0.0) * 0.7;
				const double CLv = FMath::Clamp(-A.VertTailLiftSlopePerRad * MachF * BetaV + CE * DeflRad, -1.2, 1.2);
				const double Extra = 0.020 * FMath::Square(FMath::Sin(DeflRad));
				const FVector Fv = FVector(0.0, Q * Ratio * C.AreaM2 * CLv, 0.0)
					- Dl * (Q * Ratio * (C.AreaM2 * Extra + FMath::Max(C.DragAreaM2, 0.0)
						+ FMath::Max(C.WaveDragAreaM2, 0.0) * WaveShape));
				Record(C, Fv, FMath::RadiansToDegrees(BetaV), CLv);
				break;
			}
			case ECosmAirframeComponent::LERX:
			{
				// Leading-edge-extension vortex lift. Below the stall break it is
				// CN = Kv * sin(a) * |sin(a)| * cos(a) (odd in alpha, same positive-alpha
				// lift as before), with induced drag Kv * |sin(a)|^3 along the flow.
				// Real-geometry aircraft break the LERX vortices down smoothly over
				// 22..34 deg AoA: without that breakdown the forward LERX pitch-up
				// exceeds stabilator authority and turns every stall into an
				// unrecoverable tumble / falling leaf.
				const double AlphaL = FMath::Atan2(-Dl.X, FMath::Max(Dl.Z, 0.05));
				const double AlphaDeg = FMath::RadiansToDegrees(AlphaL);
				const double Sa = FMath::Sin(AlphaL);
				const double Ca = FMath::Cos(AlphaL);
				const double Kv = FMath::Max(C.VortexLiftCoeff, 0.0);
				double Breakdown = 1.0;
				if (bRealGeometryAero)
				{
					const double AbsDeg = FMath::Abs(AlphaDeg);
					if (AbsDeg > 22.0)
					{
						const double T = FMath::Clamp((AbsDeg - 22.0) / 12.0, 0.0, 1.0);
						Breakdown = 1.0 - T * T * (3.0 - 2.0 * T);
					}
				}
				FVector Ff = FVector::ZeroVector;
				double ClLex = 0.0;
				if (C.AreaM2 > 0.0 && Kv > 0.0 && FMath::Abs(AlphaL) < FMath::DegreesToRadians(60.0))
				{
					ClLex = Kv * Sa * FMath::Abs(Sa) * Ca * Breakdown;
					Ff.X += Q * Ratio * C.AreaM2 * ClLex;
					Ff -= Dl * (Q * Ratio * C.AreaM2 * Kv * FMath::Abs(Sa) * Sa * Sa * Breakdown);
				}
				Ff -= Dl * (Q * Ratio * (FMath::Max(C.DragAreaM2, 0.0) + FMath::Max(C.WaveDragAreaM2, 0.0) * WaveShape));
				Record(C, Ff, AlphaDeg, ClLex);
				break;
			}
			case ECosmAirframeComponent::SpeedBrake:
			{
				const double Defl = FMath::DegreesToRadians(FMath::Clamp(Controls.SpeedBrakeDeg, 0.0, 60.0));
				FVector Ff = -Dl * (Q * (FMath::Max(C.DragAreaM2, 0.0)
					+ FMath::Max(C.WaveDragAreaM2, 0.0) * WaveShape));
				if (C.AreaM2 > 0.0 && Defl > 1.0e-4)
				{
					const double Sd = FMath::Sin(Defl);
					// Flat-plate panel hinged at its leading edge: streamwise drag,
					// a small upward normal component and reduced lift in sideslip.
					const double CdPanel = 0.08 * Sd + 1.15 * Sd * Sd;
					const double ClPanel = 0.30 * FMath::Sin(2.0 * Defl) * FMath::Clamp(-Dl.Z, 0.0, 1.0);
					Ff += -Dl * (Q * Ratio * C.AreaM2 * CdPanel) + FVector(Q * Ratio * C.AreaM2 * ClPanel, 0.0, 0.0);
				}
				Record(C, Ff, FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(Dl.Y, -1.0, 1.0))), 0.0);
				break;
			}
			default:
			{
				double Eff = 1.0;
				if (C.bGearDependent) { Eff *= GearDeploy; }
				if (C.bHookDependent) { Eff *= HookDeploy; }
				if (C.bFoldDependent && FoldDeg > 0.5) { Eff *= FoldCos; }
				FVector Ff = FVector::ZeroVector;
				const double Beta = FMath::Asin(FMath::Clamp(Dl.Y, -1.0, 1.0));
				if (C.SideAreaM2 > 0.0 && Eff > 0.0)
				{
					Ff.Y += -Q * Ratio * (C.SideAreaM2 * 0.6 * Eff) * FMath::Abs(FMath::Sin(Beta)) * FMath::Sin(Beta);
					Ff -= Dl * (Q * Ratio * C.SideAreaM2 * 0.30 * Eff * FMath::Pow(FMath::Abs(Dl.Y), 3.0));
				}
				Ff -= Dl * (Q * Ratio * Eff * (FMath::Max(C.DragAreaM2, 0.0)
					+ FMath::Max(C.WaveDragAreaM2, 0.0) * WaveShape));
				Record(C, Ff, FMath::RadiansToDegrees(Beta), 0.0);
				break;
			}
			}
		}
		OutMomentLocalNm = M;
		if (OutLoads)
		{
			OutLoads->Reserve(Loads.Num());
			for (const FAircraftCompLoadLocal& L : Loads) { OutLoads->Add(L); }
		}
		return F;
	}

	FVector AircraftForce(const FCosmAeroPart& P, const FVector& D, const FVector& Omega,
		double Q, double Speed, double Mach, FVector& OutMomentLocalNm, TArray<FAircraftCompLoadLocal>* OutLoads,
		const FCosmAirframeControlState& Controls)
	{
		if (P.Aircraft.Components.Num() > 0)
		{
			return AircraftComponentForce(P, D, Omega, Q, Speed, Mach, OutMomentLocalNm, OutLoads, Controls);
		}
		return AircraftLumpedForce(P, D, Omega, Q, Speed, Mach, OutMomentLocalNm);
	}
}

FCosmAeroResult CosmVesselAero::SolveParts(const TArray<FCosmAeroPart>& Parts, const FCosmAeroFlow& Flow,
	TArray<FVector>* OutForcesN, TArray<FVector>* OutPointsM, TArray<FVector>* OutCouplesNm)
{
	FCosmAeroResult R;
	if (OutForcesN) { OutForcesN->Reset(Parts.Num()); }
	if (OutPointsM) { OutPointsM->Reset(Parts.Num()); }
	if (OutCouplesNm) { OutCouplesNm->Reset(Parts.Num()); }
	if (Flow.DensityKgM3 <= 0.0) { return R; }
	R.DensityKgM3 = Flow.DensityKgM3;
	R.SpeedMps = Flow.VelocityMps.Size();
	const double Sound = FMath::Max(Flow.SoundSpeedMps, 1.0);
	R.Mach = R.SpeedMps / Sound;
	R.SoundSpeedMps = Flow.SoundSpeedMps;
	R.DynamicPressurePa = 0.5 * Flow.DensityKgM3 * R.SpeedMps * R.SpeedMps;
	if (R.SpeedMps > 0.01)
	{
		R.DragDirLocal = -Flow.VelocityMps / R.SpeedMps;
		R.AngleOfAttackDeg = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(-R.DragDirLocal.Z, -1.0, 1.0)));
		R.SlipDeg = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(Flow.VelocityMps.Y / R.SpeedMps, -1.0, 1.0)));
	}
	double ChuteArea = 0.0;
	if (Flow.ChuteDragN > 0.0)
	{
		for (const auto& P : Parts) { ChuteArea += P.ParachuteAreaM2; }
	}
	FVector TotalN = FVector::ZeroVector;
	double SumWeights = 0.0;
	double BaseDragNTotal = 0.0;
	const bool bLegacy = CVarCosmAeroModel.GetValueOnAnyThread() == 0;
	const double FlowDirZ = R.SpeedMps > 1.0e-6 ? Flow.VelocityMps.Z / R.SpeedMps : 0.0;
	for (const FCosmAeroPart& P : Parts)
	{
		FVector PointM = P.RelPosM;
		const FVector Velocity = Flow.VelocityAtMps(P.RelPosM);
		const double V2 = Velocity.SizeSquared();
		FVector F = FVector::ZeroVector;
		double PartBaseDrag = 0.0;
		// Aircraft loads act about the part CG and carry their own moment; other
		// parts keep the single force-at-point ledger unchanged.
		const FVector CgPartM = P.RelPosM + P.Orientation.RotateVector(P.CenterOfMassM);
		FVector AircraftTorqueLocalNm = FVector::ZeroVector;
		// Real-geometry (oriented) aircraft carry an explicit pure couple because
		// yaw moment is about the same body +X axis as the lift force; a single
		// force at an offset point cannot reproduce that lift-parallel moment.
		// Legacy aircraft keep the historical point-force ledger bit-for-bit.
		bool bPreserveAircraftCouple = false;
		if (P.bAircraft)
		{
			for (const FCosmAirframeComponent& C : P.Aircraft.Components)
			{
				if (C.bOrientedAero) { bPreserveAircraftCouple = true; break; }
			}
		}
		FVector PartCoupleNm = FVector::ZeroVector;
		const bool bAircraftLoad = P.bAircraft && V2 > 0.0001;
		if (V2 > 0.0001)
		{
			const double Speed = FMath::Sqrt(V2);
			const FVector U = Velocity / Speed;
			const FVector D = P.Orientation.UnrotateVector(U);
			// Phase 2 wake attenuation: only the axial component of the vessel-frame
			// flow samples the precomputed base-wake shadow, so pure crossflow keeps
			// the full dynamic pressure.
			double WakeFactor = 1.0;
			if (!bLegacy)
			{
				const double WakeAxial = FlowDirZ >= 0.0 ? P.WakeForward : P.WakeBackward;
				WakeFactor = FMath::Clamp(1.0 - (1.0 - WakeAxial) * FlowDirZ * FlowDirZ, 0.0, 1.0);
			}
			const double Q = 0.5 * Flow.DensityKgM3 * V2 * WakeFactor;
			const double LocalMach = Speed / Sound;
			const double MachCd = MachDragMultiplier(LocalMach);
			if (P.bAircraft)
			{
				const FVector OmegaLocal = P.Orientation.UnrotateVector(Flow.AngularRadPerSec);
				TArray<FAircraftCompLoadLocal> CompLoads;
				const FVector PartN = AircraftForce(P, D, OmegaLocal, Q, Speed, LocalMach, AircraftTorqueLocalNm, &CompLoads, Flow.Airframe);
				// Publish the equivalent centre of pressure (CG + F x M / |F|^2) for
				// the ledger/telemetry. The applied torque below is the exact moment.
				const FVector RotF = P.Orientation.RotateVector(PartN);
				F = RotF;
				const FVector RotT = P.Orientation.RotateVector(AircraftTorqueLocalNm);
				PointM = CgPartM + FVector::CrossProduct(RotF, RotT) / FMath::Max(PartN.SizeSquared(), 1.0);
				if (bPreserveAircraftCouple)
				{
					// Moment left over after the offset-point force: exactly the
					// component of RotT parallel to RotF (zero for legacy aircraft).
					PartCoupleNm = RotT - FVector::CrossProduct(PointM - CgPartM, RotF);
				}
				for (const FAircraftCompLoadLocal& L : CompLoads)
				{
					FCosmAeroComponentLoad& OutLoad = R.AircraftLoads.AddDefaulted_GetRef();
					OutLoad.Name = L.Name;
					OutLoad.Kind = L.Kind;
					OutLoad.ForceLocalN = P.Orientation.RotateVector(L.ForcePartN);
					OutLoad.PointLocalM = P.RelPosM + P.Orientation.RotateVector(L.PointPartM);
					OutLoad.LocalAoaDeg = L.AoaDeg;
					OutLoad.LocalCl = L.Cl;
				}
			}
			else if (P.bHeatShield && D.Z < 0.0)
			{
				const FVector PartN = ShieldForce(P, D * Speed, P.Orientation.UnrotateVector(Flow.AngularRadPerSec),
					Flow.DensityKgM3 * WakeFactor, Speed / Sound, MachCd, PointM, bLegacy);
				F = P.Orientation.RotateVector(PartN);
			}
			else if (P.WingAreaM2 > 0.0)
			{
				if (bLegacy)
				{
					FVector PartN = WingForce(P, D, Q * P.Exposure(U), Speed / Sound, MachCd, R.InducedDragN, 1.0, true);
					// Transonic CP shift of lifting surfaces along the chord (local -Z).
					PointM -= P.Orientation.GetAxisZ() * WingCpShiftM(P, Speed / Sound);
					F = P.Orientation.RotateVector(PartN);
				}
				else
				{
					// Phase 1: distribute each wing over a small span x chord strip grid.
					// Pure translation gives every strip the same velocity and reproduces
					// the single-point WingForce total; pitch/roll/yaw rates now vary the
					// local velocity across the surface and produce distributed damping and
					// a force-weighted centre of pressure.
					constexpr int32 SpanStrips = 4;
					constexpr int32 ChordStrips = 2;
					const double AreaFrac = 1.0 / double(SpanStrips * ChordStrips);
					FVector TotalStripForce = FVector::ZeroVector;
					FVector TorqueRelOrigin = FVector::ZeroVector;
					FVector WeightedPoint = FVector::ZeroVector;
					double WeightSum = 0.0;
					const FVector AxisZ = P.Orientation.GetAxisZ();
					for (int32 Iy = 0; Iy < SpanStrips; ++Iy)
					{
						const double LocalY = (-0.5 + (Iy + 0.5) / double(SpanStrips)) * P.DimsM.Y;
						for (int32 Iz = 0; Iz < ChordStrips; ++Iz)
						{
							const double LocalZ = (-0.5 + (Iz + 0.5) / double(ChordStrips)) * P.DimsM.Z;
							const FVector PanelLocal(0.0, LocalY, LocalZ);
							const FVector PanelPoint = P.RelPosM + P.Orientation.RotateVector(PanelLocal);
							const FVector VPanel = Flow.VelocityAtMps(PanelPoint);
							const double PSpeed2 = VPanel.SizeSquared();
							if (PSpeed2 <= 0.0001) { continue; }
							const double PSpeed = FMath::Sqrt(PSpeed2);
							const FVector UPanel = VPanel / PSpeed;
							const FVector DPanel = P.Orientation.UnrotateVector(UPanel);
							const double PMach = PSpeed / Sound;
							const double PQ = 0.5 * Flow.DensityKgM3 * PSpeed2 * P.Exposure(UPanel) * WakeFactor;
							const FVector PanelLocalForce = WingForce(P, DPanel, PQ, PMach, MachDragMultiplier(PMach),
								R.InducedDragN, AreaFrac, false);
							const FVector PanelForce = P.Orientation.RotateVector(PanelLocalForce);
							const FVector ApplyPoint = PanelPoint - AxisZ * WingCpShiftM(P, PMach);
							TotalStripForce += PanelForce;
							TorqueRelOrigin += FVector::CrossProduct(ApplyPoint - P.RelPosM, PanelForce);
							const double Weight = PanelForce.Size();
							WeightSum += Weight;
							WeightedPoint += ApplyPoint * Weight;
						}
					}
					F = TotalStripForce;
					if (WeightSum > 1.0e-18)
					{
						PointM = WeightedPoint / WeightSum;
						// Distributed forces may also carry a couple relative to the weighted
						// point. Represent the perpendicular part by shifting the single ledger
						// point only when net force is significant; near force cancellation
						// (pure couple) skip it instead of amplifying numerical residue.
						const double NetForce = TotalStripForce.Size();
						if (NetForce > 0.25 * WeightSum)
						{
							const FVector ResidualTorque = TorqueRelOrigin - FVector::CrossProduct(PointM - P.RelPosM, TotalStripForce);
							const FVector Offset = FVector::CrossProduct(TotalStripForce, ResidualTorque) / TotalStripForce.SizeSquared();
							const double MaxOffset = 2.0 * P.DimsM.GetMax();
							PointM += Offset.GetClampedToMaxSize(MaxOffset);
						}
					}
				}
			}
			else
			{
				FVector PartN = BodyForce(P, D, Q, Speed / Sound, MachCd, PartBaseDrag, bLegacy);
				if (P.TopDiameterM > 0.)
				{
					// Centroid of the trapezoidal side silhouette, measured from the geometric centre.
					const double Z = P.DimsM.Z*(P.TopDiameterM-P.DimsM.X)/(6.*(P.TopDiameterM+P.DimsM.X));
					PointM += P.Orientation.GetAxisZ()*Z;
				}
				F = P.Orientation.RotateVector(PartN);
			}
		}
		if (ChuteArea > 0.0 && P.ParachuteAreaM2 > 0.0)
		{
			F += R.DragDirLocal * (Flow.ChuteDragN * P.ParachuteAreaM2 / ChuteArea);
		}
		BaseDragNTotal += PartBaseDrag;
		if (OutForcesN) { OutForcesN->Add(F); }
		if (OutPointsM) { OutPointsM->Add(PointM); }
		if (OutCouplesNm) { OutCouplesNm->Add(PartCoupleNm); }
		TotalN += F;
		if (bAircraftLoad)
		{
			R.TorqueLocalNm += FVector::CrossProduct(CgPartM - Flow.CenterM, F)
				+ P.Orientation.RotateVector(AircraftTorqueLocalNm);
		}
		else
		{
			R.TorqueLocalNm += FVector::CrossProduct(PointM - Flow.CenterM, F);
		}
		const double Weight = F.Size();
		SumWeights += Weight;
		R.CenterOfPressureLocalM += PointM * Weight;
		if (P.JointStrengthN > 0 && (R.MinJointStrengthN <= 0 || P.JointStrengthN < R.MinJointStrengthN))
		{
			R.MinJointStrengthN = P.JointStrengthN;
		}
	}
	if (Flow.bStruts) { R.MinJointStrengthN *= 2.6; }
	if (SumWeights > UE_DOUBLE_SMALL_NUMBER) { R.CenterOfPressureLocalM /= SumWeights; }

	// Preserve the existing 12 g safety limit while keeping moments, the load
	// ledger and telemetry consistent with what the rigid body receives.
	R.RawForceLocalN = TotalN;
	R.RawTorqueLocalNm = R.TorqueLocalNm;
	const double Magnitude = TotalN.Size();
	if (Magnitude > Flow.MaxForceN && Magnitude > 0.0)
	{
		R.bLimited = true;
		const double Scale = FMath::Max(0.0, Flow.MaxForceN) / Magnitude;
		R.AppliedScale = Scale;
		TotalN *= Scale;
		R.TorqueLocalNm *= Scale;
		R.InducedDragN *= Scale;
		BaseDragNTotal *= Scale;
		if (OutForcesN) { for (FVector& F : *OutForcesN) { F *= Scale; } }
		if (OutCouplesNm) { for (FVector& C : *OutCouplesNm) { C *= Scale; } }
		for (FCosmAeroComponentLoad& L : R.AircraftLoads) { L.ForceLocalN *= Scale; }
	}
	R.BaseDragN = BaseDragNTotal;
	R.DragN = FVector::DotProduct(TotalN, R.DragDirLocal);
	R.DragForceLocalN = R.DragDirLocal * R.DragN;
	R.LiftForceLocalN = TotalN - R.DragForceLocalN;
	R.LiftN = R.LiftForceLocalN.Size();
	R.LiftDirLocal = R.LiftForceLocalN.GetSafeNormal();
	R.LoadN = FMath::Abs(Flow.ThrustN) + FMath::Abs(R.DragN) + R.LiftN;
	return R;
}


TOptional<double> CosmVesselAero::StaticMargin(const TArray<FCosmAeroPart>& Parts,
	FCosmAeroFlow Flow, const FVector& Axis, double Mach, double DiameterM)
{
	if (Mach <= 0.0 || DiameterM <= 0.0 || Flow.DensityKgM3 <= 0.0 || Flow.SoundSpeedMps <= 0.0) { return {}; }
	Flow.MaxForceN = TNumericLimits<double>::Max();
	Flow.AngularRadPerSec = FVector::ZeroVector;
	Flow.ChuteDragN = 0.0;
	const double Angle = FMath::DegreesToRadians(2.0);
	const FVector Along = FVector::UpVector * FMath::Cos(Angle);
	const FVector Across = Axis * FMath::Sin(Angle);
	const double Speed = Flow.SoundSpeedMps * Mach;
	Flow.VelocityMps = (Along + Across) * Speed;
	const auto Plus = SolveParts(Parts, Flow);
	Flow.VelocityMps = (Along - Across) * Speed;
	const auto Minus = SolveParts(Parts, Flow);
	// Project normal to each probe separately so tilted drag cannot dilute the slope.
	const FVector Transverse = Axis * FMath::Cos(Angle);
	const FVector Axial = FVector::UpVector * FMath::Sin(Angle);
	const double Slope = (Plus.LiftForceLocalN | (Transverse - Axial))
		- (Minus.LiftForceLocalN | (Transverse + Axial));
	if (Slope >= -UE_DOUBLE_SMALL_NUMBER) { return {}; }
	const FVector DT = Plus.TorqueLocalNm - Minus.TorqueLocalNm;
	return -(DT | FVector::CrossProduct(FVector::UpVector, Axis)) / (Slope * DiameterM);
}

FCosmStaticStability CosmVesselAero::Preview(const UVesselDefinition& Definition)
{
	FCosmStaticStability R;
	TArray<FCosmAeroPart> Parts;
	BuildParts(Definition, 0, Parts);
	if (Parts.IsEmpty()) { return R; }
	double MassKg = 0.0;
	bool HasAircraft = false;
	FBox Bounds(ForceInit);
	for (const FCosmAeroPart& P : Parts)
	{
		const UPartDefinition* Part = Definition.Parts[P.DefinitionIndex].Part;
		const double M = P.DryMassKg + Part->Tank.CapacityKg;
		R.CenterM += (P.RelPosM + P.Orientation.RotateVector(Part->Physics.CenterOfMassM)) * M;
		MassKg += M;
		if (P.bAircraft)
		{
			// Integrated aircraft: report the static margin in mean aerodynamic chords.
			const double MAC = P.Aircraft.MACM > 0.0 ? P.Aircraft.MACM
				: FMath::Max(P.WingAreaM2 / FMath::Max(P.DimsM.Y, 0.1), 0.1);
			R.DiameterM = FMath::Max(R.DiameterM, MAC);
			HasAircraft = true;
		}
		else if (P.WingAreaM2 <= 0.0)
		{
			R.DiameterM = FMath::Max3(R.DiameterM, P.DimsM.X, P.DimsM.Y);
		}
		const FVector Half = P.DimsM * 0.5;
		Bounds += FBox(-Half, Half).TransformBy(FTransform(P.Orientation, P.RelPosM));
	}
	if (MassKg <= 0.0) { return R; }
	R.CenterM /= MassKg;
	if (R.DiameterM <= 0.0) { return R; }
	FCosmAeroFlow Flow;
	Flow.CenterM = R.CenterM;
	Flow.DensityKgM3 = 1.0;
	// Each transverse axis uses the same probe as Aero Lab.
	const FVector Size = Bounds.GetSize();
	R.bRocket = !HasAircraft && Size.Z > 2.0 * FMath::Max(Size.X, Size.Y)
		&& (R.CenterM - Bounds.GetCenter()).Size2D() < R.DiameterM * 0.25;
	for (const FVector& Axis : {FVector::ForwardVector, FVector::RightVector})
	{
		const auto Probe = StaticMargin(Parts, Flow, Axis, 0.30, R.DiameterM);
		if (!Probe.IsSet()) { R.bRocket = false; continue; }
		const double Margin = Probe.GetValue();
		const double OffsetM = -Margin * R.DiameterM;
		if (!R.bHasPressure || Margin < R.Margin)
		{
			R.bHasPressure = true;
			R.PressureM = R.CenterM + FVector::UpVector * OffsetM;
			R.Margin = Margin;
		}
	}
	return R;
}
