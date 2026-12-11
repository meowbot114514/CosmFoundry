#include "CosmVesselAero.h"
#include <algorithm>

namespace
{
	/** Cd rise around transonic flow; simplified but recognisably KSP-like. */
	double MachDragMultiplier(double Mach)
	{
		const double Peak = FMath::Exp(-FMath::Square((Mach - 1.05) / 0.35));
		const double High = 0.35 * FMath::Clamp((Mach - 2.0) / 3.0, 0.0, 1.0);
		return 1.0 + 0.95 * Peak + High;
	}

	// Partition centres in the cross-section. Each node retains the Z range
	// and largest footprint so distant columns and coplanar layers can be
	// discarded together. Coincident XY centres form a single column.
	struct FPartRegion
	{
		FBox Centers{ForceInit};
		FVector MaxDimsM = FVector::ZeroVector;
		int32 Start = 0, Count = 0;
		int32 Left = INDEX_NONE, Right = INDEX_NONE;
	};

	struct FPartRegions
	{
		const TArray<FCosmAeroPart>& Parts;
		TArray<int32> Indices;
		TArray<FPartRegion> Nodes;

		explicit FPartRegions(const TArray<FCosmAeroPart>& InParts) : Parts(InParts)
		{
			Indices.Reserve(Parts.Num());
			for (int32 Index = 0; Index < Parts.Num(); ++Index)
			{
				Indices.Add(Index);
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
				Region.MaxDimsM = Region.MaxDimsM.ComponentMax(Part.DimsM);
			}
			const int32 NodeIndex = Nodes.Add(Region);
			const FVector Size = Region.Centers.GetSize();
			if (Count > 8 && (Size.X > 0.0 || Size.Y > 0.0))
			{
				const int32 Axis = Size.X >= Size.Y ? 0 : 1;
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
	};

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
