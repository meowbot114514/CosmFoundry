#include "CosmVesselAero.h"
#include "CosmStructure.h"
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
		return 1.0 - 0.45 * FMath::Clamp((Mach - 2.0) / 8.0, 0.0, 1.0);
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
		P.JointStrengthN = CosmStructure::PartJointStrengthN(Instance);
		const ECosmPartShape Shape = Part->Physics.AeroShape;
		P.bRound = Shape != ECosmPartShape::Wing && Shape != ECosmPartShape::Cube;
		P.bCone = Shape == ECosmPartShape::Cone;
		P.AxialAreaM2 = (P.bRound ? UE_DOUBLE_PI * 0.25 : 1.0) * P.DimsM.X * P.DimsM.Y;
		P.SideAreaXM2 = P.DimsM.Y * P.DimsM.Z;
		P.SideAreaYM2 = P.DimsM.X * P.DimsM.Z;
		switch (Shape)
		{
		case ECosmPartShape::Cone:
			P.AxialCd = 0.24; P.ReverseCd = 0.92; P.SideCd = 0.40;
			break;
		case ECosmPartShape::Sphere:
			P.AxialCd = P.ReverseCd = P.SideCd = 0.45;
			break;
		case ECosmPartShape::Wing:
			P.AxialCd = P.ReverseCd = 0.28; P.SideCd = 0.12;
			break;
		case ECosmPartShape::Cube:
			P.AxialCd = P.ReverseCd = P.SideCd = 0.85;
			break;
		default:
			P.AxialCd = P.ReverseCd = 0.72; P.SideCd = 0.68;
			break;
		}
		if (Part->Physics.IsFrustum())
		{
			P.TopDiameterM = Part->Physics.TopDiameterM;
			P.SideAreaXM2 = P.SideAreaYM2 = .5*(P.DimsM.X + P.TopDiameterM)*P.DimsM.Z;
		}
		P.bHeatShield = Part->bHeatShield;
		if (P.bHeatShield) { P.ReverseCd = 1.28; } // local -Z is the ablative face
		if (Part->HasEngine()) { P.AxialCd = P.ReverseCd = 0.84; }
		// The catalogue's default 0.30 leaves the shape calibration intact.
		const double ProfileScale = FMath::Max(0.0, Part->Physics.DragCoefficient) / 0.30;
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
			Regions.TraceFaces(0, I, Axis, P.Positive[Axis], P.Negative[Axis]);
		}
		P.bTopOccluded = P.Positive.Z <= UE_DOUBLE_SMALL_NUMBER;
		P.bBottomOccluded = P.Negative.Z <= UE_DOUBLE_SMALL_NUMBER;
	}
}

namespace
{
	// Section loads in part axes. Local positive X is the stock fin normal,
	// Y the span and Z the chord. The lift vector always lies in the section
	// plane and is orthogonal to the local velocity, even with sideslip.
	FVector WingForce(const FCosmAeroPart& P, const FVector& D, double Q, double Mach,
		double MachCd, double& InducedN)
	{
		const double D2 = FMath::Square(D.X) + FMath::Square(D.Z);
		const double EdgeCdA = P.AxialAreaM2 * P.AxialCd * FMath::Square(D.Z)
			+ P.SideAreaYM2 * P.SideCd * FMath::Square(D.Y);
		FVector Force = -D * (Q * MachCd * EdgeCdA);
		if (D2 <= UE_DOUBLE_SMALL_NUMBER) { return Force; }
		const double SectionFraction = FMath::Sqrt(D2);
		const double Sin = D.X / SectionFraction;
		const double Cos = D.Z / SectionFraction;
		const double AR = FMath::Clamp(FMath::Square(P.DimsM.Y) / P.WingAreaM2, 0.5, 12.0);
		// AR + Mach scaling with the AGARD-B transonic lift-slope hump near M 1.0.
		const double LiftScale = (2.0 * AR / (AR + 2.0)) / FMath::Sqrt(1.0 + 0.18 * Mach * Mach)
			* WingLiftMachFactor(Mach);
		// Sharp stall: linear (2U) through ~12 deg, peak near 13.5 deg, then drops fast.
		// The old 2U/(1+U^2) stalled far too early for the AGARD-B delta wing, which
		// stays linear out to 12 deg.
		const double U = Sin / 0.285;
		const double U2 = U * U;
		const double U4 = U2 * U2;
		const double U12 = U4 * U4 * U4;
		const double CL = P.LiftCoeff * LiftScale * (2.0 * U / (1.0 + U12)) * Cos;
		const double QS = Q * P.WingAreaM2 * D2;
		const double Di = QS * CL * CL / (UE_DOUBLE_PI * AR * 0.82);
		InducedN += Di;
		Force -= FVector(Cos, 0.0, -Sin) * (QS * CL);
		Force -= FVector(Sin, 0.0, Cos) * (Di + QS * 1.14 * MachCd * Sin * Sin);
		return Force;
	}

	FVector BodyForce(const FCosmAeroPart& P, const FVector& D, double Q, double Mach, double MachCd)
	{
		// Axial exposure is independent of the visible flank. A stacked tank
		// still produces cross-flow drag when the nose hides its forward face.
		const double Axial = P.Exposure(P.Orientation.GetAxisZ() * (D.Z >= 0.0 ? 1.0 : -1.0));
		const double AxialCd = D.Z >= 0.0 ? P.AxialCd : P.ReverseCd;
		const double CdA = Axial * AxialCd * P.AxialAreaM2 * D.Z * D.Z;
		FVector Force = -D * (Q * MachCd * CdA);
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
			else if (P.bCone)
			{
				Slope = ConeNormalSlope(FMath::Atan2(0.5 * P.DimsM.X, P.DimsM.Z));
			}
			const double Section = Slope * Shoulder * P.AxialAreaM2 * D.Z * D.Z
				* BodyNormalMachFactor(Mach) * BodyNormalTransonicFactor(Mach);
			Force -= Across * (Q * (Section + SideArea * SideExposure * P.SideCd * MachCd * S));
		}
		return Force;
	}

	// Shallow spherical cap, hot face along -Z. For local surface coordinate
	// x the normal inflow is Vn + x*(Vx/Rc + omega_y), similarly for y.
	// Integrate the linear term of normal pressure proportional to inflow^2
	// over the disk (mean x^2 = r^2/4). The resultant normal passes through
	// the centre of curvature. A COM above that centre remains unstable.
	FVector ShieldForce(const FCosmAeroPart& P, const FVector& V, const FVector& Omega, double Density,
		double MachCd, FVector& PointM)
	{
		const double Radius = 0.5 * FMath::Min(P.DimsM.X, P.DimsM.Y);
		const double Rc = Radius * 2.5;
		const FVector Pole(0, 0, -0.5 * P.DimsM.Z);
		const FVector Tangent = V + FVector::CrossProduct(Omega, Pole);
		const FVector Gradient(Tangent.X / Rc + Omega.Y, Tangent.Y / Rc - Omega.X, 0);
		const FVector Offset = (Gradient * (Radius * Radius / (2.0 * FMath::Max(-V.Z, 0.01))))
			.GetClampedToMaxSize(0.75 * Radius);
		PointM += P.Orientation.RotateVector(Pole + Offset);
		const double Load = 0.5 * Density * MachCd * P.ReverseCd * P.AxialAreaM2
			* P.Exposure(-P.Orientation.GetAxisZ()) * V.Z * V.Z;
		const FVector Lateral(V.X, V.Y, 0);
		const double SideSpeed = Lateral.Size();
		const double Side = P.Exposure(P.Orientation.RotateVector(Lateral.GetSafeNormal()));
		const double RimArea = 2.0 * Radius * P.DimsM.Z;
		return (FVector::UpVector - Offset / Rc) * Load
			- Lateral * (0.5 * Density * MachCd * Side * P.SideCd * RimArea * SideSpeed);
	}
}

FCosmAeroResult CosmVesselAero::SolveParts(const TArray<FCosmAeroPart>& Parts, const FCosmAeroFlow& Flow,
	TArray<FVector>* OutForcesN, TArray<FVector>* OutPointsM)
{
	FCosmAeroResult R;
	if (OutForcesN) { OutForcesN->Reset(Parts.Num()); }
	if (OutPointsM) { OutPointsM->Reset(Parts.Num()); }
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
	const double MachCd = MachDragMultiplier(R.Mach);
	for (const FCosmAeroPart& P : Parts)
	{
		const FVector Arm = P.RelPosM - Flow.CenterM;
		FVector PointM = P.RelPosM;
		const FVector Velocity = Flow.VelocityMps + FVector::CrossProduct(Flow.AngularRadPerSec, Arm);
		const double V2 = Velocity.SizeSquared();
		FVector F = FVector::ZeroVector;
		if (V2 > 0.0001)
		{
			const double Speed = FMath::Sqrt(V2);
			const FVector U = Velocity / Speed;
			const FVector D = P.Orientation.UnrotateVector(U);
			const double Q = 0.5 * Flow.DensityKgM3 * V2;
			FVector PartN;
			if (P.bHeatShield && D.Z < 0.0)
			{
				PartN = ShieldForce(P, D * Speed, P.Orientation.UnrotateVector(Flow.AngularRadPerSec),
					Flow.DensityKgM3, MachCd, PointM);
			}
			else
			{
				if (P.WingAreaM2 > 0.0)
				{
					PartN = WingForce(P, D, Q * P.Exposure(U), Speed / Sound, MachCd, R.InducedDragN);
					// Transonic CP shift of lifting surfaces along the chord (local -Z).
					PointM -= P.Orientation.GetAxisZ() * WingCpShiftM(P, Speed / Sound);
				}
				else
				{
					PartN = BodyForce(P, D, Q, Speed / Sound, MachCd);
				}
			}
			if (P.TopDiameterM > 0.)
			{
				// Centroid of the trapezoidal side silhouette, measured from the geometric centre.
				const double Z = P.DimsM.Z*(P.TopDiameterM-P.DimsM.X)/(6.*(P.TopDiameterM+P.DimsM.X));
				PointM += P.Orientation.GetAxisZ()*Z;
			}
			F = P.Orientation.RotateVector(PartN);
		}
		if (ChuteArea > 0.0 && P.ParachuteAreaM2 > 0.0)
		{
			F += R.DragDirLocal * (Flow.ChuteDragN * P.ParachuteAreaM2 / ChuteArea);
		}
		if (OutForcesN) { OutForcesN->Add(F); }
		if (OutPointsM) { OutPointsM->Add(PointM); }
		TotalN += F;
		R.TorqueLocalNm += FVector::CrossProduct(PointM - Flow.CenterM, F);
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
	const double Magnitude = TotalN.Size();
	if (Magnitude > Flow.MaxForceN && Magnitude > 0.0)
	{
		R.bLimited = true;
		const double Scale = Flow.MaxForceN / Magnitude;
		TotalN *= Scale;
		R.TorqueLocalNm *= Scale;
		R.InducedDragN *= Scale;
		if (OutForcesN) { for (FVector& F : *OutForcesN) { F *= Scale; } }
	}
	R.DragN = FVector::DotProduct(TotalN, R.DragDirLocal);
	R.DragForceLocalN = R.DragDirLocal * R.DragN;
	R.LiftForceLocalN = TotalN - R.DragForceLocalN;
	R.LiftN = R.LiftForceLocalN.Size();
	R.LiftDirLocal = R.LiftForceLocalN.GetSafeNormal();
	R.LoadN = FMath::Abs(Flow.ThrustN) + FMath::Abs(R.DragN) + R.LiftN;
	return R;
}


FCosmStaticStability CosmVesselAero::Preview(const UVesselDefinition& Definition)
{
	FCosmStaticStability R;
	TArray<FCosmAeroPart> Parts;
	BuildParts(Definition, 0, Parts);
	if (Parts.IsEmpty()) { return R; }
	double MassKg = 0.0;
	FBox Bounds(ForceInit);
	for (const FCosmAeroPart& P : Parts)
	{
		const UPartDefinition* Part = Definition.Parts[P.DefinitionIndex].Part;
		const double M = P.DryMassKg + Part->Tank.CapacityKg;
		R.CenterM += (P.RelPosM + P.Orientation.RotateVector(Part->Physics.CenterOfMassM)) * M;
		MassKg += M;
		if (P.WingAreaM2 <= 0.0)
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
	const double ProbeRad = FMath::DegreesToRadians(2.0);
	const FVector Size = Bounds.GetSize();
	R.bRocket = Size.Z > 2.0 * FMath::Max(Size.X, Size.Y)
		&& (R.CenterM - Bounds.GetCenter()).Size2D() < R.DiameterM * 0.25;
	for (const FVector& Axis : {FVector::ForwardVector, FVector::RightVector})
	{
		// Differentiate about the current centre of mass. Selecting the lower
		// margin avoids declaring a two-fin design stable in both axes.
		auto Probe = [&](double Sign)
		{
			Flow.VelocityMps = (FVector::UpVector * FMath::Cos(ProbeRad)
				+ Axis * (Sign * FMath::Sin(ProbeRad))) * (Flow.SoundSpeedMps * 0.30);
			return SolveParts(Parts, Flow);
		};
		const FCosmAeroResult Plus = Probe(1.0);
		const FCosmAeroResult Minus = Probe(-1.0);
		// Project each load onto the normal direction of its own probe. Differencing the
		// total force vector along the axis would also include the rotation of the drag
		// vector (~2*Drag*beta), which inflated the slope and diluted the CP on high-drag
		// bodies such as HB-2. The moment difference still contains the physical moment of
		// the tilted drag along the body.
		const FVector NormalPlus = -Axis * FMath::Cos(ProbeRad) + FVector::UpVector * FMath::Sin(ProbeRad);
		const FVector NormalMinus = Axis * FMath::Cos(ProbeRad) + FVector::UpVector * FMath::Sin(ProbeRad);
		const double Slope = -(((Plus.DragForceLocalN + Plus.LiftForceLocalN) | NormalPlus)
			+ ((Minus.DragForceLocalN + Minus.LiftForceLocalN) | NormalMinus));
		const FVector DT = Plus.TorqueLocalNm - Minus.TorqueLocalNm;
		if (Slope >= -UE_DOUBLE_SMALL_NUMBER)
		{
			R.bRocket = false;
			continue;
		}
		const double OffsetM = (DT | FVector::CrossProduct(FVector::UpVector, Axis)) / Slope;
		const double Margin = -OffsetM / R.DiameterM;
		if (!R.bHasPressure || Margin < R.Margin)
		{
			R.bHasPressure = true;
			R.PressureM = R.CenterM + FVector::UpVector * OffsetM;
			R.Margin = Margin;
		}
	}
	return R;
}
