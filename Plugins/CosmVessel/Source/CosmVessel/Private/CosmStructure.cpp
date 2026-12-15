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
		}
		return Graph;
	}

	FCosmGraph BuildGraph(const UVesselDefinition& Definition, double ToleranceCm)
	{
		return BuildGraph(
			TConstArrayView<FCosmVesselPartInstance>(Definition.Parts), ToleranceCm);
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
