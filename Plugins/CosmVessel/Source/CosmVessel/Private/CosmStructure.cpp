#include "CosmStructure.h"

namespace
{
	constexpr double CosmStructureAxisEpsilonCm = 0.01;
	/** A stack gap up to three metres still reads as a decoupler interface. */
	constexpr double CosmStructureStageInterfaceCm = 300.0;
	/** Above this part count inference is skipped; see BuildGraph. */
	constexpr int32 CosmStructureMaxInferredParts = 512;
	/** Parts this close to the interface plane count as being on the dropped side. */
	constexpr double CosmStructureSideToleranceCm = 10.0;
	/** Bound on stage-interface welds so a pathological hull cannot loop. */
	constexpr int32 CosmStructureMaxInterfaceMerges = 64;

	FVector PartCenterCm(const FCosmVesselPartInstance& Instance)
	{
		return Instance.RelTransform.GetLocation();
	}

	/** Root preference: a command part wins, then the lowest part, then index 0. */
	int32 PickRoot(TConstArrayView<FCosmVesselPartInstance> Parts)
	{
		int32 Command = INDEX_NONE;
		int32 Lowest = INDEX_NONE;
		double LowestZ = TNumericLimits<double>::Max();
		for (int32 Index = 0; Index < Parts.Num(); ++Index)
		{
			if (!Parts[Index].Part)
			{
				continue;
			}
			if (Command == INDEX_NONE && Parts[Index].Part->bIsCommand)
			{
				Command = Index;
			}
			const double Z = PartCenterCm(Parts[Index]).Z;
			if (Z < LowestZ)
			{
				LowestZ = Z;
				Lowest = Index;
			}
		}
		return Command != INDEX_NONE ? Command : Lowest;
	}
}

namespace CosmStructure
{
	void ComputeSectionLoads(const FCosmSectionLoadInput& Input, TArray<FCosmSectionLoad>& OutLoads)
	{
		OutLoads.Reset();
		const int32 Num = Input.MassKg.Num();
		if (Num <= 0 || Input.ParentIndex.Num() != Num || Input.CenterLocalM.Num() != Num
			|| Input.ExternalForceN.Num() != Num || Input.AccelerationMps2.Num() != Num)
		{
			return;
		}
		// Children first, then each part adds itself to its parent's subtree. Roots carry
		// no joint, so only non-root parts produce a section load.
		TArray<int32> Order;
		Order.Reserve(Num);
		TArray<int32> Depth;
		Depth.Init(0, Num);
		for (int32 I = 0; I < Num; ++I)
		{
			int32 Walk = I;
			int32 Guard = 0;
			while (Walk >= 0 && Walk < Num && Input.ParentIndex[Walk] >= 0)
			{
				Walk = Input.ParentIndex[Walk];
				if (++Guard > Num) { Depth[I] = -1; break; }
			}
			if (Depth[I] >= 0) { Depth[I] = Guard; Order.Add(I); }
		}
		Order.Sort([&Depth](int32 A, int32 B) { return Depth[A] > Depth[B]; });

		TArray<double> SubMass;
		TArray<FVector> SubForce;
		TArray<FVector> SubMomentAtOwnCenter;
		SubMass.Init(0.0, Num);
		SubForce.Init(FVector::ZeroVector, Num);
		SubMomentAtOwnCenter.Init(FVector::ZeroVector, Num);

		for (const int32 Part : Order)
		{
			// What this part needs beyond the forces already acting on it.
			const FVector Demand =
				Input.MassKg[Part] * Input.AccelerationMps2[Part] - Input.ExternalForceN[Part];
			SubMass[Part] += Input.MassKg[Part];
			SubForce[Part] += Demand;
			if (Input.ExternalTorqueNm.IsValidIndex(Part))
			{
				SubMomentAtOwnCenter[Part] -= Input.ExternalTorqueNm[Part];
			}

			const int32 Parent = Input.ParentIndex[Part];
			if (Parent >= 0 && Parent < Num)
			{
				// The joint at this part carries its whole subtree, taken about the joint.
				FCosmSectionLoad Load;
				Load.ChildPartIndex = Part;
				const FVector Joint = Input.JointPointLocalM.IsValidIndex(Part)
					? Input.JointPointLocalM[Part] : Input.CenterLocalM[Part];
				const FVector Axis = Input.JointAxisLocal.IsValidIndex(Part)
					? Input.JointAxisLocal[Part].GetSafeNormal() : FVector::UpVector;
				const FVector Moment = SubMomentAtOwnCenter[Part]
					+ FVector::CrossProduct(Input.CenterLocalM[Part] - Joint, SubForce[Part]);
				Load.AxialN = FVector::DotProduct(SubForce[Part], Axis);
				Load.ShearN = (SubForce[Part] - Axis * Load.AxialN).Size();
				Load.TorsionNm = FVector::DotProduct(Moment, Axis);
				Load.BendingNm = (Moment - Axis * Load.TorsionNm).Size();
				Load.ForceMagnitudeN = SubForce[Part].Size();
				Load.MomentMagnitudeNm = Moment.Size();
				OutLoads.Add(Load);

				SubMass[Parent] += SubMass[Part];
				SubForce[Parent] += SubForce[Part];
				SubMomentAtOwnCenter[Parent] += SubMomentAtOwnCenter[Part]
					+ FVector::CrossProduct(Input.CenterLocalM[Part] - Input.CenterLocalM[Parent],
						SubForce[Part]);
			}
		}
	}

	namespace
	{
		bool SolveDenseLinearSystem(TArray<double>& A, TArray<double>& B, int32 N, TArray<double>& OutX)
		{
			if (N <= 0 || A.Num() < N * N || B.Num() < N)
			{
				return false;
			}
			for (int32 Col = 0; Col < N; ++Col)
			{
				int32 Pivot = Col;
				double MaxAbs = FMath::Abs(A[Col * N + Col]);
				for (int32 Row = Col + 1; Row < N; ++Row)
				{
					const double Value = FMath::Abs(A[Row * N + Col]);
					if (Value > MaxAbs)
					{
						MaxAbs = Value;
						Pivot = Row;
					}
				}
				if (!FMath::IsFinite(MaxAbs) || MaxAbs <= 1.e-18)
				{
					return false;
				}
				if (Pivot != Col)
				{
					for (int32 C = Col; C < N; ++C)
					{
						Swap(A[Col * N + C], A[Pivot * N + C]);
					}
					Swap(B[Col], B[Pivot]);
				}
				const double Diag = A[Col * N + Col];
				for (int32 Row = Col + 1; Row < N; ++Row)
				{
					const double Entry = A[Row * N + Col];
					if (Entry == 0.0) { continue; }
					const double Factor = Entry / Diag;
					A[Row * N + Col] = 0.0;
					for (int32 C = Col + 1; C < N; ++C)
					{
						A[Row * N + C] -= Factor * A[Col * N + C];
					}
					B[Row] -= Factor * B[Col];
				}
			}
			OutX.SetNumZeroed(N);
			for (int32 Row = N - 1; Row >= 0; --Row)
			{
				double Sum = B[Row];
				for (int32 C = Row + 1; C < N; ++C)
				{
					Sum -= A[Row * N + C] * OutX[C];
				}
				OutX[Row] = Sum / A[Row * N + Row];
			}
			return true;
		}
	}

	void ComputeSectionLoadsWithBraces(
		const FCosmSectionLoadInput& Input, const FCosmGraph& Graph,
		TArray<FCosmEdgeLoad>& OutEdgeLoads)
	{
		OutEdgeLoads.Reset();
		const int32 Num = Input.MassKg.Num();
		if (Num <= 0 || Graph.NumParts() != Num || Input.CenterLocalM.Num() != Num
			|| Input.ExternalForceN.Num() != Num || Input.AccelerationMps2.Num() != Num
			|| Input.ParentIndex.Num() != Num || Graph.Joints.IsEmpty())
		{
			return;
		}
		// Roots are fixed gauges: internal loads depend on relative displacements.
		TArray<int32> DofMap;
		DofMap.Init(INDEX_NONE, Num);
		int32 DofCount = 0;
		for (int32 I = 0; I < Num; ++I)
		{
			if (Input.ParentIndex[I] != INDEX_NONE && Input.ParentIndex[I] >= 0 && Input.ParentIndex[I] < Num)
			{
				DofMap[I] = DofCount;
				DofCount += 6;
			}
		}
		if (DofCount == 0)
		{
			return;
		}

		TArray<double> Stiffness;
		Stiffness.SetNumZeroed(DofCount * DofCount);
		TArray<double> Rhs;
		Rhs.SetNumZeroed(DofCount);
		for (int32 I = 0; I < Num; ++I)
		{
			const int32 Base = DofMap[I];
			if (Base == INDEX_NONE) { continue; }
			const FVector Demand = Input.MassKg[I] * Input.AccelerationMps2[I] - Input.ExternalForceN[I];
			const FVector Moment = Input.ExternalTorqueNm.IsValidIndex(I)
				? -Input.ExternalTorqueNm[I] : FVector::ZeroVector;
			Rhs[Base + 0] = Demand.X;
			Rhs[Base + 1] = Demand.Y;
			Rhs[Base + 2] = Demand.Z;
			Rhs[Base + 3] = Moment.X;
			Rhs[Base + 4] = Moment.Y;
			Rhs[Base + 5] = Moment.Z;
		}

		struct FEdgeStiffness
		{
			double TranslationNPerM = 0.0;
			double RotationNmPerRad = 0.0;
		};
		TArray<FEdgeStiffness> EdgeStiffness;
		EdgeStiffness.SetNum(Graph.Joints.Num());
		auto AddSpring = [&](int32 NodeA, int32 NodeB, double Kt, double Kr)
		{
			const int32 A = DofMap.IsValidIndex(NodeA) ? DofMap[NodeA] : INDEX_NONE;
			const int32 B = DofMap.IsValidIndex(NodeB) ? DofMap[NodeB] : INDEX_NONE;
			const double Diag[6] = { Kt, Kt, Kt, Kr, Kr, Kr };
			for (int32 C = 0; C < 6; ++C)
			{
				if (A != INDEX_NONE)
				{
					Stiffness[(A + C) * DofCount + (A + C)] += Diag[C];
				}
				if (B != INDEX_NONE)
				{
					Stiffness[(B + C) * DofCount + (B + C)] += Diag[C];
				}
				if (A != INDEX_NONE && B != INDEX_NONE)
				{
					Stiffness[(A + C) * DofCount + (B + C)] -= Diag[C];
					Stiffness[(B + C) * DofCount + (A + C)] -= Diag[C];
				}
			}
		};
		for (int32 JointIndex = 0; JointIndex < Graph.Joints.Num(); ++JointIndex)
		{
			const FCosmJoint& Joint = Graph.Joints[JointIndex];
			const int32 P = Joint.ParentIndex;
			const int32 C = Joint.ChildIndex;
			if (P < 0 || P >= Num || C < 0 || C >= Num || P == C) { continue; }
			const double LengthM = FMath::Max(FVector::Dist(Input.CenterLocalM[P], Input.CenterLocalM[C]), 0.25);
			const double StrengthN = Joint.StrengthN > 0.0 ? Joint.StrengthN : 1.0e6;
			// Translational stiffness N/m; rotational stiffness N*m/rad with a 1 m arm.
			const double Kt = StrengthN / LengthM;
			const double Kr = StrengthN;
			EdgeStiffness[JointIndex] = { Kt, Kr };
			AddSpring(P, C, Kt, Kr);
		}

		TArray<double> Displacement;
		if (!SolveDenseLinearSystem(Stiffness, Rhs, DofCount, Displacement))
		{
			return;
		}
		for (int32 JointIndex = 0; JointIndex < Graph.Joints.Num(); ++JointIndex)
		{
			const FCosmJoint& Joint = Graph.Joints[JointIndex];
			const int32 P = Joint.ParentIndex;
			const int32 C = Joint.ChildIndex;
			if (P < 0 || P >= Num || C < 0 || C >= Num || P == C) { continue; }
			const FEdgeStiffness& K = EdgeStiffness[JointIndex];
			double Delta[6];
			for (int32 Component = 0; Component < 6; ++Component)
			{
				const int32 ChildDof = DofMap[C] != INDEX_NONE ? DofMap[C] + Component : INDEX_NONE;
				const int32 ParentDof = DofMap[P] != INDEX_NONE ? DofMap[P] + Component : INDEX_NONE;
				const double UC = ChildDof != INDEX_NONE ? Displacement[ChildDof] : 0.0;
				const double UP = ParentDof != INDEX_NONE ? Displacement[ParentDof] : 0.0;
				Delta[Component] = UC - UP;
			}
			const FVector ForceN(Delta[0] * K.TranslationNPerM, Delta[1] * K.TranslationNPerM,
				Delta[2] * K.TranslationNPerM);
			const FVector MomentNm(Delta[3] * K.RotationNmPerRad, Delta[4] * K.RotationNmPerRad,
				Delta[5] * K.RotationNmPerRad);
			const FVector& CenterP = Input.CenterLocalM[P];
			const FVector& CenterC = Input.CenterLocalM[C];
			const FVector JointPoint = 0.5 * (CenterP + CenterC);
			FVector Axis = (CenterP - CenterC).GetSafeNormal();
			if (Axis.IsNearlyZero()) { Axis = FVector::UpVector; }
			const FVector MomentAtJoint = MomentNm + FVector::CrossProduct(CenterC - JointPoint, ForceN);

			FCosmEdgeLoad Edge;
			Edge.JointIndex = JointIndex;
			Edge.ParentPartIndex = P;
			Edge.ChildPartIndex = C;
			Edge.bBrace = Joint.bBrace;
			Edge.Load.ChildPartIndex = C;
			Edge.Load.AxialN = FVector::DotProduct(ForceN, Axis);
			Edge.Load.ShearN = (ForceN - Axis * Edge.Load.AxialN).Size();
			Edge.Load.TorsionNm = FVector::DotProduct(MomentAtJoint, Axis);
			Edge.Load.BendingNm = (MomentAtJoint - Axis * Edge.Load.TorsionNm).Size();
			Edge.Load.ForceMagnitudeN = ForceN.Size();
			Edge.Load.MomentMagnitudeNm = MomentAtJoint.Size();
			OutEdgeLoads.Add(Edge);
		}
	}

	FCosmConservationError CompareConservation(
		const FCosmMomentumSum& Before, const FCosmMomentumSum& After,
		double MassTolerance, double MomentumTolerance)
	{
		FCosmConservationError Error;
		const double MassRef = FMath::Max(Before.MassKg, 1.0);
		Error.MassFraction = FMath::Abs(After.MassKg - Before.MassKg) / MassRef;
		Error.bMassOk = Error.MassFraction <= MassTolerance;

		const double MomentumRef = FMath::Max(Before.MomentumKgmps.Size(), 1.0);
		Error.MomentumFraction = (After.MomentumKgmps - Before.MomentumKgmps).Size() / MomentumRef;
		Error.bMomentumOk = Error.MomentumFraction <= MomentumTolerance;
		return Error;
	}
	FCosmSurvivorCapabilities EvaluateSurvivorCapabilities(
		TConstArrayView<FCosmVesselPartInstance> Parts, int32 CurrentStage)
	{
		FCosmSurvivorCapabilities Caps;
		for (const FCosmVesselPartInstance& Instance : Parts)
		{
			const UPartDefinition* Part = Instance.Part;
			if (!Part || Instance.Stage < CurrentStage) { continue; }
			if (Part->bIsCommand) { ++Caps.CommandParts; }
			if (Part->Engine.MaxThrustN > 0.0) { ++Caps.EngineParts; }
			if (Part->Tank.CapacityKg > 0.0) { ++Caps.TankParts; }
			if (Part->RcsThrustN > 0.0) { ++Caps.RcsParts; }
			if (Part->BatteryEC > 0.0 || Part->SolarECPerSec > 0.0) { ++Caps.BatteryParts; }
		}
		Caps.bHasCommand = Caps.CommandParts > 0;
		Caps.bHasThrust = Caps.EngineParts > 0;
		Caps.bHasFuel = Caps.TankParts > 0;
		Caps.bHasPower = Caps.BatteryParts > 0;
		Caps.bHasRcs = Caps.RcsParts > 0;
		return Caps;
	}
	FCosmPartLoadSum SumPartForces(
		TConstArrayView<FCosmPartForceRecord> Records, const FVector& AboutLocalM)
	{
		FCosmPartLoadSum Sum;
		for (const FCosmPartForceRecord& Record : Records)
		{
			Sum.ForceN += Record.ForceLocalN;
			Sum.TorqueNm += FVector::CrossProduct(Record.PointLocalM - AboutLocalM, Record.ForceLocalN)
				+ Record.TorqueLocalNm;
			Sum.MassKg += Record.MassKg;
		}
		return Sum;
	}

	FCosmPartForceRecord& FCosmForceLedger::Add(
		int32 PartIndex, const FGuid& InstanceId, ECosmLoadSource Source,
		const FVector& PointLocalM, const FVector& ForceLocalN,
		const FVector& TorqueLocalNm, double MassKg, const FVector& CenterOfMassLocalM,
		double MassFlowKgPerSec)
	{
		FCosmPartForceRecord& Record = Rows.AddDefaulted_GetRef();
		Record.PartIndex = PartIndex;
		Record.InstanceId = InstanceId;
		Record.Source = Source;
		Record.PointLocalM = PointLocalM;
		Record.ForceLocalN = ForceLocalN;
		Record.TorqueLocalNm = TorqueLocalNm;
		Record.MassKg = MassKg;
		Record.CenterOfMassLocalM = CenterOfMassLocalM;
		Record.MassFlowKgPerSec = MassFlowKgPerSec;
		return Record;
	}

	FCosmPartLoadSum FCosmForceLedger::SumAbout(const FVector& AboutLocalM) const
	{
		return SumPartForces(Rows, AboutLocalM);
	}

	FCosmAppliedStepLoads CaptureAppliedStepLoads(
		double ThrustN, const FVector& TorqueLocalNm, double MassKg, double EpochSec)
	{
		FCosmAppliedStepLoads Loads;
		Loads.ThrustN = FMath::Max(ThrustN, 0.0);
		Loads.TorqueLocalNm = TorqueLocalNm;
		Loads.MassKg = FMath::Max(MassKg, 1.0);
		Loads.EpochSec = EpochSec;
		Loads.bValid = true;
		return Loads;
	}

	COSMVESSEL_API FCosmJointCapacity JointCapacityN(double StrengthN, double MomentArmM)
	{
		FCosmJointCapacity Capacity;
		const double Strength = FMath::Max(StrengthN, 0.0);
		Capacity.AxialN = Strength;
		Capacity.ShearN = Strength;
		Capacity.BendingNm = Strength * FMath::Max(MomentArmM, 0.0);
		Capacity.TorsionNm = Strength * FMath::Max(MomentArmM, 0.0);
		return Capacity;
	}

	FCosmJointCapacity JointCapacityForEdge(
		const FCosmJoint& Joint, double MomentArmM, double FallbackStrengthN)
	{
		const double Strength = Joint.StrengthN > 0.0
			? Joint.StrengthN : FMath::Max(FallbackStrengthN, 0.0);
		FCosmJointCapacity Capacity = JointCapacityN(Strength, MomentArmM);
		if (Joint.ShearStrengthN > 0.0) { Capacity.ShearN = Joint.ShearStrengthN; }
		if (Joint.BendingStrengthNm > 0.0) { Capacity.BendingNm = Joint.BendingStrengthNm; }
		if (Joint.TorsionStrengthNm > 0.0) { Capacity.TorsionNm = Joint.TorsionStrengthNm; }
		return Capacity;
	}

	double PartJointStrengthN(const FCosmVesselPartInstance& Instance)
	{
		if (!Instance.Part)
		{
			return 0.0;
		}
		double Strength = 1.5e6 + 2.5e5 * FMath::Max(Instance.Part->Physics.DryMassKg, 0.0);
		if (Instance.Part->Category == EPartCategory::Engine)
		{
			Strength *= 1.2;
		}
		return Strength;
	}

	FCosmJointUtilization EvaluateJointUtilization(
		const FCosmSectionLoad& Load, const FCosmJointCapacity& Capacity)
	{
		FCosmJointUtilization Result;
		Result.Load = Load;
		Result.Capacity = Capacity;
		if (Capacity.AxialN > 0.0) { Result.Axial = FMath::Abs(Load.AxialN) / Capacity.AxialN; }
		if (Capacity.ShearN > 0.0) { Result.Shear = FMath::Abs(Load.ShearN) / Capacity.ShearN; }
		if (Capacity.BendingNm > 0.0) { Result.Bending = FMath::Abs(Load.BendingNm) / Capacity.BendingNm; }
		if (Capacity.TorsionNm > 0.0) { Result.Torsion = FMath::Abs(Load.TorsionNm) / Capacity.TorsionNm; }
		Result.Max = FMath::Max(FMath::Max(Result.Axial, Result.Shear),
			FMath::Max(Result.Bending, Result.Torsion));
		return Result;
	}

	void FindFailedPrimaryJoints(
		TConstArrayView<FCosmSectionLoad> Loads, const FCosmGraph& Graph,
		TConstArrayView<FCosmJointCapacity> CapacityByChild, double Limit,
		TArray<int32>& OutFailedChildParts)
	{
		OutFailedChildParts.Reset();
		for (const FCosmSectionLoad& Load : Loads)
		{
			const int32 Child = Load.ChildPartIndex;
			if (!Graph.HasPart(Child) || Graph.ParentOf[Child] == INDEX_NONE
				|| !CapacityByChild.IsValidIndex(Child))
			{
				continue;
			}
			const FCosmJointUtilization Utilization =
				EvaluateJointUtilization(Load, CapacityByChild[Child]);
			if (Utilization.Max >= Limit)
			{
				OutFailedChildParts.AddUnique(Child);
			}
		}
		OutFailedChildParts.Sort();
	}

	double PartHalfLengthCm(const FCosmVesselPartInstance& Instance)
	{
		return Instance.Part ? FMath::Max(Instance.Part->Physics.SizeM.Z, 0.0) * 50.0 : 0.0;
	}

	double PartRadiusCm(const FCosmVesselPartInstance& Instance)
	{
		if (!Instance.Part)
		{
			return 0.0;
		}
		return FMath::Max(Instance.Part->Physics.SizeM.X, Instance.Part->Physics.SizeM.Y) * 50.0;
	}

	bool PartsTouch(
		const FCosmVesselPartInstance& A, const FCosmVesselPartInstance& B,
		double ToleranceCm)
	{
		if (!A.Part || !B.Part)
		{
			return false;
		}
		const FVector CenterA = PartCenterCm(A);
		const FVector CenterB = PartCenterCm(B);
		const double HalfA = PartHalfLengthCm(A);
		const double HalfB = PartHalfLengthCm(B);
		const double RadiusA = PartRadiusCm(A);
		const double RadiusB = PartRadiusCm(B);
		const double Horizontal = FVector(CenterA.X - CenterB.X, CenterA.Y - CenterB.Y, 0.0).Size();
		const double Vertical = FMath::Abs(CenterA.Z - CenterB.Z);

		// Stacked: end caps meet, or one section is sunk into the other. Two
		// cylinders overlap whenever their centre distance is inside the sum of
		// their radii, which is how a fin embedded in a tank reads.
		if (Horizontal <= RadiusA + RadiusB + ToleranceCm)
		{
			if (FMath::Abs(Vertical - (HalfA + HalfB)) <= ToleranceCm)
			{
				return true;
			}
			// Nose cones, adapters and radial fins share volume with the hull.
			if (Vertical < HalfA + HalfB - ToleranceCm)
			{
				return true;
			}
		}
		// Side by side: radial surfaces meet within the tolerance.
		const double CenterDistance = FVector::Dist(CenterA, CenterB);
		if (FMath::Abs(CenterDistance - (RadiusA + RadiusB)) <= ToleranceCm)
		{
			return true;
		}
		// A radial part whose centre sits on the parent's surface.
		if (Vertical <= HalfA + HalfB + ToleranceCm
			&& Horizontal <= RadiusA + ToleranceCm
			&& Horizontal >= FMath::Max(RadiusA - RadiusB, 0.0) - ToleranceCm)
		{
			return true;
		}
		return false;
	}

	FCosmGraph BuildGraph(
		TConstArrayView<FCosmVesselPartInstance> Parts, double ToleranceCm)
	{
		FCosmGraph Graph;
		const int32 Count = Parts.Num();
		Graph.ParentOf.Init(INDEX_NONE, Count);
		Graph.ChildrenOf.SetNum(Count);
		if (Count == 0)
		{
			return Graph;
		}
		// Inference is quadratic in the part count, and a stress hull can hold
		// thousands of parts (Part.LargeVesselRelease builds ten thousand). Past
		// this size the vessel is treated as one rigid hull with no inferred
		// joints: subtree release then falls back to single-part removal instead
		// of stalling the assembly.
		if (Count > CosmStructureMaxInferredParts)
		{
			Graph.Roots.Reserve(Count);
			for (int32 Index = 0; Index < Count; ++Index)
			{
				Graph.Roots.Add(Index);
			}
			return Graph;
		}

		// Contact adjacency, built once. Parts are kept small (a reference rocket
		// is a few dozen), so the quadratic pass is cheaper than a spatial grid.
		TArray<TArray<int32>> Neighbours;
		Neighbours.SetNum(Count);
		for (int32 A = 0; A < Count; ++A)
		{
			for (int32 B = A + 1; B < Count; ++B)
			{
				if (PartsTouch(Parts[A], Parts[B], ToleranceCm))
				{
					Neighbours[A].Add(B);
					Neighbours[B].Add(A);
				}
			}
		}

		// Breadth-first from the preferred root, then from every part the walk
		// missed. Re-run after a stage interface is welded so the tree is rebuilt
		// from scratch instead of patched.
		TArray<bool> Visited;
		auto RunBfs = [&]()
		{
			Graph.ParentOf.Init(INDEX_NONE, Count);
			for (TArray<int32>& Children : Graph.ChildrenOf)
			{
				Children.Reset();
			}
			Graph.Roots.Reset();
			Visited.Init(false, Count);
			auto WalkFrom = [&](int32 Start)
			{
				if (!Visited.IsValidIndex(Start) || Visited[Start])
				{
					return;
				}
				Graph.Roots.Add(Start);
				Visited[Start] = true;
				TArray<int32> Queue;
				Queue.Add(Start);
				for (int32 Head = 0; Head < Queue.Num(); ++Head)
				{
					const int32 Current = Queue[Head];
					for (const int32 Next : Neighbours[Current])
					{
						if (Visited[Next])
						{
							continue;
						}
						Visited[Next] = true;
						Graph.ParentOf[Next] = Current;
						Graph.ChildrenOf[Current].Add(Next);
						Queue.Add(Next);
					}
				}
			};
			const int32 Preferred = PickRoot(Parts);
			if (Preferred != INDEX_NONE)
			{
				WalkFrom(Preferred);
			}
			for (int32 Index = 0; Index < Count; ++Index)
			{
				WalkFrom(Index);
			}
		};

		RunBfs();

		// A decoupler leaves a gap between stages, and authored parts are rarely
		// modelled down to the last centimetre. Treat the closest pair of separate
		// trees as bolted while the axial gap stays inside a stage interface
		// (3 m) and the parts share the same axis.
		auto TreeOf = [&](int32 Index)
		{
			int32 Current = Index;
			for (int32 Guard = 0; Guard <= Count && Current != INDEX_NONE; ++Guard)
			{
				const int32 Parent = Graph.ParentOf[Current];
				if (Parent == INDEX_NONE)
				{
					break;
				}
				Current = Parent;
			}
			return Current;
		};
		for (int32 Pass = 0; Pass < FMath::Min(Count, CosmStructureMaxInterfaceMerges); ++Pass)
		{
			int32 BestA = INDEX_NONE;
			int32 BestB = INDEX_NONE;
			double BestGap = CosmStructureStageInterfaceCm;
			for (int32 A = 0; A < Count; ++A)
			{
				if (!Parts[A].Part)
				{
					continue;
				}
				for (int32 B = A + 1; B < Count; ++B)
				{
					if (!Parts[B].Part || TreeOf(A) == TreeOf(B))
					{
						continue;
					}
					const FVector CenterA = PartCenterCm(Parts[A]);
					const FVector CenterB = PartCenterCm(Parts[B]);
					const double HalfA = PartHalfLengthCm(Parts[A]);
					const double HalfB = PartHalfLengthCm(Parts[B]);
					const double AxialGap = FMath::Abs(CenterA.Z - CenterB.Z) - (HalfA + HalfB);
					const double Horizontal = FVector(
						CenterA.X - CenterB.X, CenterA.Y - CenterB.Y, 0.0).Size();
					if (AxialGap > BestGap)
					{
						continue;
					}
					if (Horizontal > FMath::Max(PartRadiusCm(Parts[A]), PartRadiusCm(Parts[B])) + ToleranceCm)
					{
						continue;
					}
					BestGap = FMath::Max(AxialGap, 0.0);
					BestA = A;
					BestB = B;
				}
			}
			if (BestA == INDEX_NONE)
			{
				break;
			}
			Neighbours[BestA].Add(BestB);
			Neighbours[BestB].Add(BestA);
			RunBfs();
		}

		// Children stay index-ordered so a subtree walk is deterministic.
		for (TArray<int32>& Children : Graph.ChildrenOf)
		{
			Children.Sort();
		}
		for (int32 Child = 0; Child < Count; ++Child)
		{
			const int32 Parent = Graph.ParentOf[Child];
			if (Parent == INDEX_NONE)
			{
				continue;
			}
			FCosmJoint& Joint = Graph.Joints.AddDefaulted_GetRef();
			Joint.ParentIndex = Parent;
			Joint.ChildIndex = Child;
			Joint.LocalPointCm = (PartCenterCm(Parts[Parent]) + PartCenterCm(Parts[Child])) * 0.5;
			// A strut braces the stack rather than hanging off it; release logic
			// treats that edge differently from a rigid mount.
			Joint.bStrut = (Parts[Parent].Part && Parts[Parent].Part->bStrut)
				|| (Parts[Child].Part && Parts[Child].Part->bStrut);
			// A weld is only as strong as its weaker endpoint.
			Joint.StrengthN = FMath::Min(PartJointStrengthN(Parts[Parent]), PartJointStrengthN(Parts[Child]));
		}
		return Graph;
	}

	FCosmGraph BuildGraph(const UVesselDefinition& Definition, double ToleranceCm, int32 MinStage)
	{
		const auto& Parts = Definition.Parts;
		if (!HasLinks(Definition))
		{
			return BuildGraph(TConstArrayView<FCosmVesselPartInstance>(Parts), ToleranceCm);
		}
		FCosmGraph Graph;
		if (!ValidateLinks(Definition)) { return Graph; }

		TMap<FGuid, int32> Indices;
		Graph.ParentOf.Init(INDEX_NONE, Parts.Num());
		Graph.ChildrenOf.SetNum(Parts.Num());
		for (int32 I = 0; I < Parts.Num(); ++I)
		{
			if (Parts[I].Stage >= MinStage) { Indices.Add(Parts[I].Links.InstanceId, I); }
		}
		auto AddEdge = [&](int32 Parent, int32 Child, bool bBrace)
		{
			auto& Joint = Graph.Joints.AddDefaulted_GetRef();
			Joint.ParentIndex = Parent;
			Joint.ChildIndex = Child;
			Joint.LocalPointCm = (PartCenterCm(Parts[Parent]) + PartCenterCm(Parts[Child])) * 0.5;
			Joint.bBrace = bBrace;
			Joint.Type = bBrace ? ECosmJointType::Brace : ECosmJointType::Weld;
			Joint.bStrut = bBrace || (Parts[Parent].Part && Parts[Parent].Part->bStrut)
				|| (Parts[Child].Part && Parts[Child].Part->bStrut);
			// A weld is only as strong as its weaker endpoint.
			Joint.StrengthN = FMath::Min(PartJointStrengthN(Parts[Parent]), PartJointStrengthN(Parts[Child]));
		};
		for (int32 I = 0; I < Parts.Num(); ++I)
		{
			if (Parts[I].Stage < MinStage) { continue; }
			const auto& Links = Parts[I].Links;
			if (const int32* Parent = Indices.Find(Links.ParentId))
			{
				Graph.ParentOf[I] = *Parent;
				Graph.ChildrenOf[*Parent].Add(I);
				AddEdge(*Parent, I, false);
			}
			else { Graph.Roots.Add(I); }
			for (FGuid Other : Links.Braces)
			{
				if (const int32* Target = Indices.Find(Other)) { AddEdge(*Target, I, true); }
			}
		}
		return Graph;
	}

	bool HasLinks(const UVesselDefinition& Definition)
	{
		return Definition.Parts.ContainsByPredicate([](const FCosmVesselPartInstance& Part)
		{
			return Part.Links.InstanceId.IsValid() || Part.Links.ParentId.IsValid() || !Part.Links.Braces.IsEmpty();
		});
	}

	bool ValidateLinks(const UVesselDefinition& Definition)
	{
		if (!HasLinks(Definition)) { return true; }
		const auto& Parts = Definition.Parts;
		TMap<FGuid, int32> Index;
		for (int32 I = 0; I < Parts.Num(); ++I)
		{
			const auto& L = Parts[I].Links;
			if (!L.InstanceId.IsValid() || Index.Contains(L.InstanceId) || L.ParentAttach > 3) { return false; }
			Index.Add(L.InstanceId, I);
		}
		TSet<uint64> Braces;
		TArray<uint8> Marks;
		Marks.Init(0, Parts.Num());
		for (int32 I = 0; I < Parts.Num(); ++I)
		{
			for (FGuid Other : Parts[I].Links.Braces)
			{
				const int32* J = Index.Find(Other);
				if (!J || I == *J) { return false; }
				const uint64 Key = (uint64(FMath::Min(I,*J)) << 32) | uint32(FMath::Max(I,*J));
				if (Braces.Contains(Key)) { return false; }
				Braces.Add(Key);
			}
			int32 Node = I;
			while (Node != INDEX_NONE && Marks[Node] == 0)
			{
				Marks[Node] = 1;
				const FGuid Parent = Parts[Node].Links.ParentId;
				if (Parent.IsValid() && !Index.Contains(Parent)) { return false; }
				Node = Parent.IsValid() ? Index.FindChecked(Parent) : INDEX_NONE;
			}
			if (Node != INDEX_NONE && Marks[Node] == 1) { return false; }
			Node = I;
			while (Node != INDEX_NONE && Marks[Node] == 1)
			{
				Marks[Node] = 2;
				const FGuid Parent = Parts[Node].Links.ParentId;
				Node = Parent.IsValid() ? Index.FindChecked(Parent) : INDEX_NONE;
			}
		}
		return true;
	}

	void MaterializeLegacy(UVesselDefinition& Definition)
	{
		if (HasLinks(Definition)) { return; }
		const FCosmGraph Graph = BuildGraph(Definition);
		for (auto& Part : Definition.Parts) { Part.Links.InstanceId = FGuid::NewGuid(); }
		for (const auto& Joint : Graph.Joints)
		{
			Definition.Parts[Joint.ChildIndex].Links.ParentId = Definition.Parts[Joint.ParentIndex].Links.InstanceId;
		}
	}

	void PruneLinks(UVesselDefinition& Definition)
	{
		TSet<FGuid> Kept;
		for (const auto& P : Definition.Parts) { Kept.Add(P.Links.InstanceId); }
		for (auto& P : Definition.Parts)
		{
			if (!Kept.Contains(P.Links.ParentId))
			{
				P.Links.ParentId.Invalidate();
				P.Links.ParentAttach = 0;
			}
			P.Links.Braces.RemoveAll([&](FGuid Id) { return !Kept.Contains(Id); });
		}
	}

	bool RerouteAfterCut(UVesselDefinition& Definition, int32 Child, int32 MinStage)
	{
		const FCosmGraph Graph = BuildGraph(Definition, 5.0, MinStage);
		if (!HasLinks(Definition) || !Graph.HasPart(Child) || Graph.ParentOf[Child] == INDEX_NONE) { return false; }
		auto& Parts = Definition.Parts;
		// Find the active branch and its original root. An unrelated island
		// cannot support a failed mount merely because it has a brace to it.
		TArray<int32> Branch;
		Graph.Subtree(Child, Branch);
		TSet<int32> Inside;
		Inside.Append(Branch);
		for (const auto& Edge : Graph.Joints)
		{
			if (!Edge.bBrace || Inside.Contains(Edge.ChildIndex) == Inside.Contains(Edge.ParentIndex)) { continue; }
			const int32 Inner = Inside.Contains(Edge.ChildIndex) ? Edge.ChildIndex : Edge.ParentIndex;
			const int32 Outer = Inner == Edge.ChildIndex ? Edge.ParentIndex : Edge.ChildIndex;
			auto ActiveRoot = [&](int32 Node) -> int32
			{
				while (Node != INDEX_NONE && Parts[Node].Stage >= MinStage)
				{
					if (Graph.ParentOf[Node] == INDEX_NONE) { return Node; }
					Node = Graph.ParentOf[Node];
				}
				return INDEX_NONE;
			};
			const int32 Root = ActiveRoot(Inner);
			if (Root == INDEX_NONE || ActiveRoot(Outer) != Root) { continue; }
			Parts[Edge.ChildIndex].Links.Braces.Remove(Parts[Edge.ParentIndex].Links.InstanceId);
			// Reverse only the path from the surviving support to the failed edge.
			int32 Parent = Outer;
			for (int32 Node = Inner; ; Node = Graph.ParentOf[Node])
			{
				Parts[Node].Links.ParentId = Parts[Parent].Links.InstanceId;
				Parts[Node].Links.ParentAttach = 3;
				if (Node == Child) { break; }
				Parent = Node;
			}
			return true;
		}
		return false;
	}

	int32 FCosmGraph::Subtree(int32 PartIndex, TArray<int32>& OutIndices) const
	{
		OutIndices.Reset();
		if (!HasPart(PartIndex))
		{
			return 0;
		}
		TArray<int32> Stack;
		Stack.Add(PartIndex);
		while (!Stack.IsEmpty())
		{
			const int32 Current = Stack.Pop(EAllowShrinking::No);
			OutIndices.Add(Current);
			if (ChildrenOf.IsValidIndex(Current))
			{
				// Push in reverse so the walk emits ascending indices.
				for (int32 Index = ChildrenOf[Current].Num() - 1; Index >= 0; --Index)
				{
					Stack.Add(ChildrenOf[Current][Index]);
				}
			}
		}
		return OutIndices.Num();
	}

	bool FCosmGraph::IsForest() const
	{
		const int32 Count = ParentOf.Num();
		if (Count == 0)
		{
			return true;
		}
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const int32 Parent = ParentOf[Index];
			if (Parent == INDEX_NONE)
			{
				continue;
			}
			if (!ParentOf.IsValidIndex(Parent)
				|| !ChildrenOf.IsValidIndex(Parent)
				|| !ChildrenOf[Parent].Contains(Index))
			{
				return false;
			}
			// Every chain must reach a root; a cycle would loop past the count.
			int32 Current = Parent;
			int32 Steps = 0;
			while (Current != INDEX_NONE)
			{
				if (!ParentOf.IsValidIndex(Current))
				{
					return false;
				}
				Current = ParentOf[Current];
				if (++Steps > Count)
				{
					return false;
				}
			}
		}
		for (int32 Parent = 0; Parent < Count; ++Parent)
		{
			for (const int32 Child : ChildrenOf[Parent])
			{
				if (!ParentOf.IsValidIndex(Child) || ParentOf[Child] != Parent)
				{
					return false;
				}
			}
		}
		return true;
	}

	double SubtreeMassKg(
		const FCosmGraph& Graph, TConstArrayView<double> PartMassKg, int32 PartIndex)
	{
		TArray<int32> Indices;
		Graph.Subtree(PartIndex, Indices);
		double Mass = 0.0;
		for (const int32 Index : Indices)
		{
			if (PartMassKg.IsValidIndex(Index))
			{
				Mass += FMath::Max(PartMassKg[Index], 0.0);
			}
		}
		return Mass;
	}

	double JointLoadN(
		const FCosmGraph& Graph, TConstArrayView<double> PartMassKg,
		int32 PartIndex, double AccelMps2)
	{
		if (!Graph.HasPart(PartIndex) || Graph.ParentOf[PartIndex] == INDEX_NONE)
		{
			return 0.0;
		}
		return SubtreeMassKg(Graph, PartMassKg, PartIndex) * FMath::Abs(AccelMps2);
	}

	FVector JointAxis(
		const FCosmGraph& Graph, TConstArrayView<FCosmVesselPartInstance> Parts,
		int32 PartIndex)	{
		if (!Graph.HasPart(PartIndex) || !Parts.IsValidIndex(PartIndex))
		{
			return FVector::UpVector;
		}
		const int32 Parent = Graph.ParentOf[PartIndex];
		if (!Parts.IsValidIndex(Parent))
		{
			return FVector::UpVector;
		}
		const FVector Axis = (PartCenterCm(Parts[Parent]) - PartCenterCm(Parts[PartIndex])).GetSafeNormal();
		return Axis.IsNearlyZero() ? FVector::UpVector : Axis;
	}

	FCosmJointLoad ComputeJointLoad(
		const FCosmGraph& Graph, TConstArrayView<FCosmVesselPartInstance> Parts,
		TConstArrayView<double> PartMassKg, int32 PartIndex,
		const FCosmLoadState& State, double CharacteristicArmCm)
	{
		FCosmJointLoad Load;
		if (!Graph.HasPart(PartIndex) || Graph.ParentOf[PartIndex] == INDEX_NONE
			|| !Parts.IsValidIndex(PartIndex))
		{
			return Load;
		}
		TArray<int32> Indices;
		Graph.Subtree(PartIndex, Indices);

		// Branch mass, centre of mass and the spread of that mass about it.
		double MassKg = 0.0;
		FVector MomentCm = FVector::ZeroVector;
		for (const int32 Index : Indices)
		{
			if (!Parts.IsValidIndex(Index) || !PartMassKg.IsValidIndex(Index))
			{
				continue;
			}
			const double PartMass = FMath::Max(PartMassKg[Index], 0.0);
			MassKg += PartMass;
			MomentCm += PartCenterCm(Parts[Index]) * PartMass;
		}
		if (MassKg <= 0.0)
		{
			return Load;
		}
		const FVector CenterCm = MomentCm / MassKg;
		double RadiusSquaredSum = 0.0;
		for (const int32 Index : Indices)
		{
			if (!Parts.IsValidIndex(Index) || !PartMassKg.IsValidIndex(Index))
			{
				continue;
			}
			const double PartMass = FMath::Max(PartMassKg[Index], 0.0);
			RadiusSquaredSum += PartMass * FVector::DistSquared(PartCenterCm(Parts[Index]), CenterCm);
		}
		const double GyrationRadiusSquaredM2 = RadiusSquaredSum / MassKg * 1.0e-4;

		// Joint centre: the middle of the two part centres, same as the graph.
		const FVector ChildCenterCm = PartCenterCm(Parts[PartIndex]);
		const int32 Parent = Graph.ParentOf[PartIndex];
		const FVector ParentCenterCm = Parts.IsValidIndex(Parent)
			? PartCenterCm(Parts[Parent]) : ChildCenterCm;
		const FVector JointCm = (ChildCenterCm + ParentCenterCm) * 0.5;

		const FVector OffsetM = (CenterCm - JointCm) * 0.01;
		const FVector Omega = State.AngularVelocityLocalRad;
		const FVector Alpha = State.AngularAccelLocalRadPerSec2;
		// Inertial acceleration of the branch centre of mass about the joint.
		const FVector Accel = State.LinearAccelLocalMps2
			+ FVector::CrossProduct(Omega, FVector::CrossProduct(Omega, OffsetM))
			+ FVector::CrossProduct(Alpha, OffsetM);
		const FVector ForceN = Accel * MassKg;

		const FVector Axis = JointAxis(Graph, Parts, PartIndex);
		Load.AxialN = FMath::Abs(FVector::DotProduct(ForceN, Axis));
		Load.ShearN = (ForceN - Axis * FVector::DotProduct(ForceN, Axis)).Size();
		// Offset moment plus the branch's own resistance to angular acceleration.
		const FVector OffsetMomentNm = FVector::CrossProduct(OffsetM, ForceN);
		const double InertiaTermNm = MassKg * GyrationRadiusSquaredM2 * Alpha.Size();
		Load.MomentNm = OffsetMomentNm.Size() + InertiaTermNm;
		const double ArmM = FMath::Max(CharacteristicArmCm, 1.0) * 0.01;
		Load.EquivalentN = FMath::Sqrt(Load.AxialN * Load.AxialN + Load.ShearN * Load.ShearN)
			+ Load.MomentNm / ArmM;
		return Load;
	}

	int32 DecouplerReleaseSet(
		const FCosmGraph& Graph, TConstArrayView<FCosmVesselPartInstance> Parts,
		int32 DecouplerIndex, int32 Stage, TArray<int32>& OutIndices)
	{
		OutIndices.Reset();
		if (!Graph.HasPart(DecouplerIndex) || !Parts.IsValidIndex(DecouplerIndex)
			|| !Parts[DecouplerIndex].Part)
		{
			return 0;
		}
		const int32 Parent = Graph.ParentOf[DecouplerIndex];
		if (Parent == INDEX_NONE || !Parts.IsValidIndex(Parent) || !Parts[Parent].Part)
		{
			return 0;
		}
		// A decoupler is the thin interface between two stacks: it is neither the
		// parent nor the head of its own branch, it is a leaf bolted to the
		// surviving side. What it drops is the hardware on the far side of that
		// interface, so the dropped side is the side most of its own stage sits
		// on. If the stage is centred on the interface the split is meaningless
		// and the caller's stage list is used unchanged.
		const FVector Center = Parts[DecouplerIndex].RelTransform.GetLocation();
		FVector StageCentroid = FVector::ZeroVector;
		int32 StageParts = 0;
		for (int32 Index = 0; Index < Parts.Num(); ++Index)
		{
			if (Parts[Index].Part && Parts[Index].Stage == Stage)
			{
				StageCentroid += Parts[Index].RelTransform.GetLocation();
				++StageParts;
			}
		}
		if (StageParts == 0)
		{
			return 0;
		}
		StageCentroid /= static_cast<double>(StageParts);
		const FVector Side = StageCentroid - Center;
		if (Side.SizeSquared() <= FMath::Square(CosmStructureSideToleranceCm))
		{
			return 0;
		}
		const FVector SideDir = Side.GetSafeNormal();
		for (int32 Index = 0; Index < Parts.Num(); ++Index)
		{
			if (!Parts[Index].Part || (Parts[Index].Stage != Stage && Index != DecouplerIndex))
			{
				continue;
			}
			if (Index == DecouplerIndex)
			{
				OutIndices.Add(Index);
				continue;
			}
			const double Offset = FVector::DotProduct(
				Parts[Index].RelTransform.GetLocation() - Center, SideDir);
			if (Offset >= -CosmStructureSideToleranceCm)
			{
				OutIndices.Add(Index);
			}
		}
		OutIndices.Sort();
		return OutIndices.Num();
	}
}
