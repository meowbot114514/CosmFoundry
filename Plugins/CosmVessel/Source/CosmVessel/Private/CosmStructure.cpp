#include "CosmStructure.h"

namespace
{
	constexpr double CosmStructureAxisEpsilonCm = 0.01;
	/** A stack gap up to three metres still reads as a decoupler interface. */
	constexpr double CosmStructureStageInterfaceCm = 300.0;
	/** Above this part count inference is skipped; see BuildGraph. */
	constexpr int32 CosmStructureMaxInferredParts = 512;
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
}
