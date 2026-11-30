#include "CosmVesselAero.h"

namespace
{
	/** Cd rise around transonic flow; simplified but recognisably KSP-like. */
	double MachDragMultiplier(double Mach)
	{
		const double Peak = FMath::Exp(-FMath::Square((Mach - 1.05) / 0.35));
		const double High = 0.35 * FMath::Clamp((Mach - 2.0) / 3.0, 0.0, 1.0);
		return 1.0 + 0.95 * Peak + High;
	}
}

FCosmAeroResult CosmVesselAero::Solve(
	const TArray<FCosmAeroPart>& Parts,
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

	// ---------------- drag cube ----------------
	double AreaCd = 0.0;
	FVector WeightedCp = FVector::ZeroVector;
	for (const FCosmAeroPart& Part : Parts)
	{
		double PartAreaCd = 0.0;

		// Axial faces (+Z / -Z).
		if (!Part.bTopOccluded && VDir.Z > 0.0)
		{
			PartAreaCd += Part.AxialAreaM2 * Part.AxialCd * VDir.Z;
		}
		if (!Part.bBottomOccluded && VDir.Z < 0.0)
		{
			PartAreaCd += Part.AxialAreaM2 * Part.AxialCd * (-VDir.Z);
		}

		// Radial faces. Each side is counted once; a box has two opposed
		// faces but only the windward one contributes.
		PartAreaCd += Part.SideAreaXM2 * Part.SideCd * FMath::Abs(VDir.X);
		PartAreaCd += Part.SideAreaYM2 * Part.SideCd * FMath::Abs(VDir.Y);

		AreaCd += PartAreaCd;
		WeightedCp += Part.RelPosM * PartAreaCd;
		if (Part.JointStrengthN > 0.0)
		{
			const double Strength = Part.JointStrengthN * (bStruts ? 2.6 : 1.0);
			Out.MinJointStrengthN = Out.MinJointStrengthN <= 0.0
				? Strength : FMath::Min(Out.MinJointStrengthN, Strength);
		}
	}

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
		const double CosAoA = FMath::Clamp(
			FVector::DotProduct(VDir, LocalUp.GetSafeNormal()), -1.0, 1.0);
		const double AoA = FMath::Acos(CosAoA);
		Out.AngleOfAttackDeg = FMath::RadiansToDegrees(AoA);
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
	}

	// ---------------- structural load ----------------
	// The weld sees thrust, drag, lift and the inertial reaction of the
	// attached parts. The first implementation uses the direct force sum;
	// the center of pressure is retained for future torque/flex.
	Out.LoadN = FMath::Abs(ThrustN) + Out.DragN + FMath::Abs(Out.LiftN);
	return Out;
}
