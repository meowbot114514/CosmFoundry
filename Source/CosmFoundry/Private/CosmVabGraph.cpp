#include "CosmVabGraph.h"

#include "CosmVesselTypes.h"

namespace
{
	constexpr double VabGraphAxisEpsilonCm = 1.0;

	bool IsIncluded(
		const TArray<bool>* Connected, int32 Index, int32 Count)
	{
		(void)Count;
		return !Connected
			|| (Connected->IsValidIndex(Index) && (*Connected)[Index]);
	}

	bool HasExplicitParent(const TArray<FCosmVabPart>& Parts)
	{
		for (const FCosmVabPart& Part : Parts)
		{
			if (Part.Parent != INDEX_NONE)
			{
				return true;
			}
		}
		return false;
	}

	void BuildAdjacency(
		const TArray<FCosmVabPart>& Parts, double ToleranceCm,
		TArray<TArray<int32>>& OutAdjacency)
	{
		const int32 Count = Parts.Num();
		OutAdjacency.Reset();
		OutAdjacency.SetNum(Count);
		for (int32 A = 0; A < Count; ++A)
		{
			if (Parts[A].Parent != INDEX_NONE && Parts.IsValidIndex(Parts[A].Parent))
			{
				OutAdjacency[A].AddUnique(Parts[A].Parent);
				OutAdjacency[Parts[A].Parent].AddUnique(A);
			}
			for (int32 B = A + 1; B < Count; ++B)
			{
				if (CosmVabGraph::PartsTouch(Parts[A], Parts[B], ToleranceCm))
				{
					OutAdjacency[A].AddUnique(B);
					OutAdjacency[B].AddUnique(A);
				}
			}
		}
	}

	ECosmVabAttach DetermineAttachSide(
		const FCosmVabPart& Parent, const FCosmVabPart& Child, double ToleranceCm)
	{
		const FVector ParentTop = CosmVabGraph::GetNodeLocal(Parent, true);
		const FVector ParentBottom = CosmVabGraph::GetNodeLocal(Parent, false);
		const FVector ChildTop = CosmVabGraph::GetNodeLocal(Child, true);
		const FVector ChildBottom = CosmVabGraph::GetNodeLocal(Child, false);

		const double StackUp = FVector::Dist(ChildBottom, ParentTop);
		const double StackDown = FVector::Dist(ChildTop, ParentBottom);
		if (StackUp <= ToleranceCm || StackDown <= ToleranceCm)
		{
			return StackUp <= StackDown
				? ECosmVabAttach::Top : ECosmVabAttach::Bottom;
		}

		// Off-axis contact (boosters, fins, landing legs): radial.
		return ECosmVabAttach::Radial;
	}

	int32 FindComponentRootPreferCommand(
		const TArray<FCosmVabPart>& Parts,
		const TArray<TArray<int32>>& Adjacency,
		const TArray<int32>& Component)
	{
		if (Component.IsEmpty())
		{
			return INDEX_NONE;
		}
		for (const int32 Index : Component)
		{
			if (Parts.IsValidIndex(Index)
				&& Parts[Index].Part && Parts[Index].Part->bIsCommand)
			{
				return Index;
			}
		}
		// No command part: root at the top of the component so the tree grows
		// downward through the stack.
		int32 Best = Component[0];
		double BestZ = Parts.IsValidIndex(Best)
			? Parts[Best].Transform.GetLocation().Z
			: 0.0;
		for (const int32 Index : Component)
		{
			const double Z = Parts[Index].Transform.GetLocation().Z;
			if (Z > BestZ)
			{
				BestZ = Z;
				Best = Index;
			}
		}
		return Best;
	}
}

namespace CosmVabGraph
{
	FVector GetPartCenterLocal(const FCosmVabPart& Part)
	{
		return Part.Transform.GetLocation();
	}

	FVector GetNodeLocal(const FCosmVabPart& Part, bool bTop)
	{
		const double HalfZ = Part.Part ? Part.Part->MeshScaleM.Z * 50.0 : 0.0;
		const FVector Axis = Part.Transform.GetRotation().RotateVector(
			FVector(0.0, 0.0, bTop ? HalfZ : -HalfZ));
		return Part.Transform.GetLocation() + Axis;
	}

	double GetPartRadiusCm(const FCosmVabPart& Part)
	{
		if (!Part.Part)
		{
			return 0.0;
		}
		return FMath::Max(Part.Part->MeshScaleM.X, Part.Part->MeshScaleM.Y) * 50.0;
	}

	bool PartsTouch(
		const FCosmVabPart& A, const FCosmVabPart& B, double ToleranceCm)
	{
		if (!A.Part || !B.Part)
		{
			return false;
		}

		// Axial nodes.
		const FVector ATop = GetNodeLocal(A, true);
		const FVector ABottom = GetNodeLocal(A, false);
		const FVector BTop = GetNodeLocal(B, true);
		const FVector BBottom = GetNodeLocal(B, false);
		if (FVector::Dist(ATop, BBottom) <= ToleranceCm
			|| FVector::Dist(ABottom, BTop) <= ToleranceCm
			|| FVector::Dist(ATop, BTop) <= ToleranceCm
			|| FVector::Dist(ABottom, BBottom) <= ToleranceCm)
		{
			return true;
		}

		const FVector CenterA = GetPartCenterLocal(A);
		const FVector CenterB = GetPartCenterLocal(B);
		const double RadiusA = GetPartRadiusCm(A);
		const double RadiusB = GetPartRadiusCm(B);
		const double CenterDist = FVector::Dist(CenterA, CenterB);

		// Side-by-side radial contact: the surfaces meet within the tolerance.
		if (FMath::Abs(CenterDist - (RadiusA + RadiusB)) <= ToleranceCm)
		{
			return true;
		}

		// Overlapping stack sections (nose cones sunk into a pod, adapter rings).
		const double HalfZA = A.Part->MeshScaleM.Z * 50.0;
		const double HalfZB = B.Part->MeshScaleM.Z * 50.0;
		const double VerticalGap =
			FMath::Abs(CenterA.Z - CenterB.Z) - (HalfZA + HalfZB);
		const double HorizontalGap =
			FVector(CenterA.X - CenterB.X, CenterA.Y - CenterB.Y, 0.0).Size();
		if (VerticalGap <= ToleranceCm
			&& HorizontalGap <= FMath::Min(RadiusA, RadiusB) + ToleranceCm)
		{
			return true;
		}

		// Radial nodes on rotated parts (fin roots, boosters).
		const FVector AxisA = A.Transform.GetRotation().GetUpVector();
		const FVector AxisB = B.Transform.GetRotation().GetUpVector();
		for (int32 Side = 0; Side < 4; ++Side)
		{
			const double Angle = UE_DOUBLE_PI * 0.5 * Side;
			const FVector DirA = A.Transform.GetRotation().RotateVector(
				FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0));
			const FVector DirB = B.Transform.GetRotation().RotateVector(
				FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0));
			const FVector NodeA = CenterA + DirA * RadiusA;
			const FVector NodeB = CenterB + DirB * RadiusB;
			if (FVector::Dist(NodeA, NodeB) <= ToleranceCm)
			{
				return true;
			}
			(void)AxisA;
			(void)AxisB;
		}
		return false;
	}

	void InferParentLinks(TArray<FCosmVabPart>& Parts, double ToleranceCm)
	{
		const int32 Count = Parts.Num();
		if (Count <= 1 || HasExplicitParent(Parts))
		{
			return;
		}

		TArray<TArray<int32>> Adjacency;
		BuildAdjacency(Parts, ToleranceCm, Adjacency);

		// Pick the component root: command part first, else top of the largest
		// component.
		TArray<bool> Visited;
		Visited.Init(false, Count);
		TArray<int32> BestComponent;
		bool bBestHasCommand = false;
		for (int32 Start = 0; Start < Count; ++Start)
		{
			if (Visited[Start])
			{
				continue;
			}
			TArray<int32> Component;
			TArray<int32> Queue;
			Queue.Add(Start);
			Visited[Start] = true;
			bool bHasCommand = false;
			for (int32 Head = 0; Head < Queue.Num(); ++Head)
			{
				const int32 Current = Queue[Head];
				Component.Add(Current);
				if (Parts[Current].Part && Parts[Current].Part->bIsCommand)
				{
					bHasCommand = true;
				}
				for (const int32 Next : Adjacency[Current])
				{
					if (!Visited[Next])
					{
						Visited[Next] = true;
						Queue.Add(Next);
					}
				}
			}
			const bool bBetter = BestComponent.IsEmpty()
				|| (bHasCommand && !bBestHasCommand)
				|| (bHasCommand == bBestHasCommand
					&& Component.Num() > BestComponent.Num());
			if (bBetter)
			{
				BestComponent = MoveTemp(Component);
				bBestHasCommand = bHasCommand;
			}
		}
		if (BestComponent.IsEmpty())
		{
			return;
		}

		const int32 Root = FindComponentRootPreferCommand(
			Parts, Adjacency, BestComponent);
		if (!Parts.IsValidIndex(Root))
		{
			return;
		}

		TArray<bool> Assigned;
		Assigned.Init(false, Count);
		TArray<int32> Queue;
		Queue.Add(Root);
		Assigned[Root] = true;
		for (int32 Head = 0; Head < Queue.Num(); ++Head)
		{
			const int32 ParentIndex = Queue[Head];
			for (const int32 ChildIndex : Adjacency[ParentIndex])
			{
				if (Assigned[ChildIndex])
				{
					continue;
				}
				Assigned[ChildIndex] = true;
				Parts[ChildIndex].Parent = ParentIndex;
				Parts[ChildIndex].ParentAttach = DetermineAttachSide(
					Parts[ParentIndex], Parts[ChildIndex], ToleranceCm);
				Queue.Add(ChildIndex);
			}
		}
	}

	TArray<bool> ComputeConnectedParts(
		const TArray<FCosmVabPart>& Parts, int32& OutRoot)
	{
		OutRoot = INDEX_NONE;
		TArray<bool> Connected;
		Connected.Init(false, Parts.Num());
		if (Parts.IsEmpty())
		{
			return Connected;
		}

		TArray<TArray<int32>> Adjacency;
		BuildAdjacency(Parts, DefaultContactToleranceCm, Adjacency);

		TArray<bool> Visited;
		Visited.Init(false, Parts.Num());
		TArray<int32> BestComponent;
		bool bBestHasCommand = false;
		for (int32 Start = 0; Start < Parts.Num(); ++Start)
		{
			if (Visited[Start])
			{
				continue;
			}
			TArray<int32> Component;
			TArray<int32> Queue;
			Queue.Add(Start);
			Visited[Start] = true;
			bool bHasCommand = false;
			for (int32 Head = 0; Head < Queue.Num(); ++Head)
			{
				const int32 Current = Queue[Head];
				Component.Add(Current);
				if (Parts[Current].Part && Parts[Current].Part->bIsCommand)
				{
					bHasCommand = true;
				}
				for (const int32 Next : Adjacency[Current])
				{
					if (!Visited[Next])
					{
						Visited[Next] = true;
						Queue.Add(Next);
					}
				}
			}

			const bool bBetter = BestComponent.IsEmpty()
				|| (bHasCommand && !bBestHasCommand)
				|| (bHasCommand == bBestHasCommand
					&& Component.Num() > BestComponent.Num());
			if (bBetter)
			{
				BestComponent = MoveTemp(Component);
				bBestHasCommand = bHasCommand;
			}
		}

		for (const int32 Index : BestComponent)
		{
			Connected[Index] = true;
		}
		OutRoot = BestComponent.IsEmpty() ? INDEX_NONE : BestComponent[0];
		return Connected;
	}

	bool IsReleaseEvent(const FCosmVabPart& Part)
	{
		return Part.Part
			&& (Part.Part->bDecoupler || Part.Part->bFairing
				|| Part.Part->bParachute);
	}

	ECosmVabReleaseType GetReleaseType(const FCosmVabPart& Part)
	{
		if (Part.Part && Part.Part->bFairing)
		{
			return ECosmVabReleaseType::Fairing;
		}
		if (Part.Part && Part.Part->bParachute)
		{
			return ECosmVabReleaseType::Parachute;
		}
		return ECosmVabReleaseType::Decoupler;
	}

	FString GetReleaseTypeLabel(ECosmVabReleaseType Type)
	{
		switch (Type)
		{
		case ECosmVabReleaseType::Fairing: return TEXT("FAIRING");
		case ECosmVabReleaseType::Parachute: return TEXT("CHUTE");
		case ECosmVabReleaseType::Decoupler:
		default: return TEXT("SEP");
		}
	}

	void NormalizeReleaseOrders(
		TArray<FCosmVabPart>& Parts, const TArray<bool>* Connected)
	{
		struct FEventRef
		{
			int32 Index = INDEX_NONE;
			int32 ExistingOrder = INDEX_NONE;
			int32 Stage = 0;
			double Z = 0.0;
		};
		TArray<FEventRef> Events;
		for (int32 Index = 0; Index < Parts.Num(); ++Index)
		{
			FCosmVabPart& Part = Parts[Index];
			if (!IsReleaseEvent(Part)
				|| !IsIncluded(Connected, Index, Parts.Num()))
			{
				Part.ReleaseOrder = INDEX_NONE;
				continue;
			}
			FEventRef& Ref = Events.AddDefaulted_GetRef();
			Ref.Index = Index;
			Ref.ExistingOrder = Part.ReleaseOrder;
			Ref.Stage = Part.Stage;
			Ref.Z = Part.Transform.GetLocation().Z;
		}
		Events.Sort([](const FEventRef& A, const FEventRef& B)
		{
			const bool bAHasOrder = A.ExistingOrder >= 0;
			const bool bBHasOrder = B.ExistingOrder >= 0;
			if (bAHasOrder != bBHasOrder)
			{
				return bAHasOrder;
			}
			if (bAHasOrder && A.ExistingOrder != B.ExistingOrder)
			{
				return A.ExistingOrder < B.ExistingOrder;
			}
			if (A.Stage != B.Stage)
			{
				return A.Stage < B.Stage;
			}
			return A.Z < B.Z;
		});
		for (int32 Index = 0; Index < Events.Num(); ++Index)
		{
			Parts[Events[Index].Index].ReleaseOrder = Index;
		}
	}

	void ApplyReleaseOrder(
		TArray<FCosmVabPart>& Parts, const TArray<bool>* Connected)
	{
		NormalizeReleaseOrders(Parts, Connected);

		TArray<int32> Decouplers;
		for (int32 Index = 0; Index < Parts.Num(); ++Index)
		{
			if (IsIncluded(Connected, Index, Parts.Num())
				&& GetReleaseType(Parts[Index]) == ECosmVabReleaseType::Decoupler
				&& IsReleaseEvent(Parts[Index]))
			{
				Decouplers.Add(Index);
			}
		}
		Decouplers.Sort([&Parts](const int32 A, const int32 B)
		{
			return Parts[A].ReleaseOrder < Parts[B].ReleaseOrder;
		});

		const int32 DecouplerCount = Decouplers.Num();
		for (int32 Order = 0; Order < DecouplerCount; ++Order)
		{
			FCosmVabPart& Decoupler = Parts[Decouplers[Order]];
			Decoupler.Stage = Order;
			Decoupler.ActionStage = Order;
		}

		// Fairings and parachutes belong to the surviving upper stack; their
		// action stage is the propulsion stage at the moment they fire.
		for (FCosmVabPart& Part : Parts)
		{
			if (!IsReleaseEvent(Part)
				|| GetReleaseType(Part) == ECosmVabReleaseType::Decoupler)
			{
				continue;
			}
			int32 PrecedingDecouplers = 0;
			for (const int32 DecouplerIndex : Decouplers)
			{
				if (Parts[DecouplerIndex].ReleaseOrder < Part.ReleaseOrder)
				{
					++PrecedingDecouplers;
				}
			}
			Part.ActionStage = PrecedingDecouplers;
			Part.Stage = DecouplerCount;
		}

		// Everything else follows the closest decoupler above it. Reordering
		// the decouplers therefore moves whole physical groups between stages.
		for (FCosmVabPart& Part : Parts)
		{
			if (IsReleaseEvent(Part))
			{
				continue;
			}
			int32 BestDecoupler = INDEX_NONE;
			double BestGap = TNumericLimits<double>::Max();
			const double PartZ = Part.Transform.GetLocation().Z;
			for (const int32 DecouplerIndex : Decouplers)
			{
				const double DecouplerZ =
					Parts[DecouplerIndex].Transform.GetLocation().Z;
				const double Gap = DecouplerZ - PartZ;
				if (Gap > VabGraphAxisEpsilonCm && Gap < BestGap)
				{
					BestGap = Gap;
					BestDecoupler = DecouplerIndex;
				}
			}
			Part.Stage = Parts.IsValidIndex(BestDecoupler)
				? Parts[BestDecoupler].Stage : DecouplerCount;
		}
	}

	TArray<FCosmVabReleaseEvent> BuildReleaseEvents(
		const TArray<FCosmVabPart>& Parts, const TArray<bool>* Connected)
	{
		TArray<FCosmVabReleaseEvent> Events;
		for (int32 Index = 0; Index < Parts.Num(); ++Index)
		{
			const FCosmVabPart& Part = Parts[Index];
			if (!IsReleaseEvent(Part) || Part.ReleaseOrder < 0
				|| !IsIncluded(Connected, Index, Parts.Num()))
			{
				continue;
			}
			FCosmVabReleaseEvent& Event = Events.AddDefaulted_GetRef();
			Event.PartIndex = Index;
			Event.Order = Part.ReleaseOrder;
			Event.Type = GetReleaseType(Part);
			Event.PartName = Part.Part
				? Part.Part->DisplayName.ToString() : Part.PartId.ToString();
		}
		Events.Sort([](const FCosmVabReleaseEvent& A, const FCosmVabReleaseEvent& B)
		{
			return A.Order < B.Order;
		});
		int32 DecouplersSeen = 0;
		for (FCosmVabReleaseEvent& Event : Events)
		{
			Event.Stage = DecouplersSeen;
			Event.Label = FString::Printf(TEXT("%d  %s  %s"),
				Event.Order, *GetReleaseTypeLabel(Event.Type), *Event.PartName);
			if (Event.Type == ECosmVabReleaseType::Decoupler)
			{
				++DecouplersSeen;
			}
		}
		return Events;
	}

	bool MoveReleaseEvent(
		TArray<FCosmVabPart>& Parts, int32 SourcePart, int32 TargetSlot,
		const TArray<bool>* Connected)
	{
		if (!Parts.IsValidIndex(SourcePart) || !IsReleaseEvent(Parts[SourcePart])
			|| !IsIncluded(Connected, SourcePart, Parts.Num()))
		{
			return false;
		}
		NormalizeReleaseOrders(Parts, Connected);
		TArray<int32> Ordered;
		for (int32 Index = 0; Index < Parts.Num(); ++Index)
		{
			if (IsReleaseEvent(Parts[Index])
				&& IsIncluded(Connected, Index, Parts.Num()))
			{
				Ordered.Add(Index);
			}
		}
		Ordered.Sort([&Parts](const int32 A, const int32 B)
		{
			return Parts[A].ReleaseOrder < Parts[B].ReleaseOrder;
		});
		const int32 From = Ordered.IndexOfByKey(SourcePart);
		if (From == INDEX_NONE)
		{
			return false;
		}
		const int32 To = FMath::Clamp(TargetSlot, 0, Ordered.Num() - 1);
		if (From == To)
		{
			return false;
		}
		Ordered.RemoveAt(From);
		Ordered.Insert(SourcePart, To);
		for (int32 Index = 0; Index < Ordered.Num(); ++Index)
		{
			Parts[Ordered[Index]].ReleaseOrder = Index;
		}
		ApplyReleaseOrder(Parts, Connected);
		return true;
	}
}