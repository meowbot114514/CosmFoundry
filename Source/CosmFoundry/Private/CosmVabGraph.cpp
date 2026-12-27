#include "CosmVabGraph.h"

#include "Algo/BinarySearch.h"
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

	// A part's axial nodes, radial nodes and stack-overlap extents each fit
	// within MaxExtentCm of its centre on every axis. Touching centres must
	// therefore be in the same cell or neighbouring cells on all three axes.
	class FContactSearch
	{
	public:
		FContactSearch(const TArray<FCosmVabPart>& InParts, double InToleranceCm)
			: Parts(InParts), ToleranceCm(InToleranceCm)
		{
			FirstChild.Init(INDEX_NONE, Parts.Num());
			NextSibling.Init(INDEX_NONE, Parts.Num());
			Visited.Init(false, Parts.Num());
			Grid.Build(Parts, ToleranceCm);
			for (int32 I = Parts.Num() - 1; I >= 0; --I)
			{
				const FCosmVabPart& Part = Parts[I];
				if (Parts.IsValidIndex(Part.Parent))
				{
					NextSibling[I] = FirstChild[Part.Parent];
					FirstChild[Part.Parent] = I;
				}
			}

		}

		TArray<int32> FindBestComponent()
		{
			TArray<int32> Best, Component;
			bool bBestHasCommand = false;
			for (int32 Start = 0; Start < Parts.Num(); ++Start)
			{
				if (Visited[Start])
				{
					continue;
				}
				Walk(Start, Component);
				const bool bHasCommand = Component.ContainsByPredicate([this](int32 I)
				{
					return Parts[I].Part && Parts[I].Part->bIsCommand;
				});
				if (Best.IsEmpty() || (bHasCommand && !bBestHasCommand)
					|| (bHasCommand == bBestHasCommand && Component.Num() > Best.Num()))
				{
					Swap(Best, Component);
					bBestHasCommand = bHasCommand;
				}
			}
			return Best;
		}

		void Walk(int32 Start, TArray<int32>& Queue, TArray<int32>* Parents = nullptr)
		{
			Queue.Reset();
			Visited[Start] = true;
			Queue.Add(Start);
			++VisitedCount;
			for (int32 Head = 0; Head < Queue.Num() && VisitedCount < Parts.Num(); ++Head)
			{
				const int32 Current = Queue[Head];
				const int32 FirstNew = Queue.Num();
				auto Visit = [&](int32 Next)
				{
					if (Parts.IsValidIndex(Next) && !Visited[Next])
					{
						Visited[Next] = true;
						++VisitedCount;
						Queue.Add(Next);
						if (Parents)
						{
							(*Parents)[Next] = Current;
						}
					}
				};
				Visit(Parts[Current].Parent);
				for (int32 Child = FirstChild[Current]; Child != INDEX_NONE; Child = NextSibling[Child])
				{
					Visit(Child);
				}
				if (Parts[Current].Part)
				{
					const FInt64Vector Cell = Grid.CellOf(Parts[Current].Transform.GetLocation());
					for (int32 X = -1; X <= 1; ++X)
					for (int32 Y = -1; Y <= 1; ++Y)
					for (int32 Z = -1; Z <= 1; ++Z)
					{
						TArray<int32>* Bucket = Grid.Cells.Find(Cell + FInt64Vector(X, Y, Z));
						if (!Bucket)
						{
							continue;
						}
						for (int32 I = Bucket->Num() - 1; I >= 0; --I)
						{
							const int32 Next = (*Bucket)[I];
							if (!Visited[Next] && CosmVabGraph::PartsTouch(Parts[Current], Parts[Next], ToleranceCm))
							{
								Visit(Next);
							}
							if (Visited[Next])
							{
								Bucket->RemoveAtSwap(I, 1, EAllowShrinking::No);
							}
						}
					}
				}
				// Preserve the original index-ordered BFS for transform-only
				// recipes with several equally plausible parents or commands.
				if (Queue.Num() > FirstNew + 1)
				{
					MakeArrayView(Queue).RightChop(FirstNew).Sort();
				}
			}
		}

	private:
		const TArray<FCosmVabPart>& Parts;
		const double ToleranceCm;
		CosmVabGraph::FPartGrid Grid;
		TArray<int32> FirstChild, NextSibling;
		TBitArray<> Visited;
		int32 VisitedCount = 0;
	};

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
	void FPartGrid::Build(const TArray<FCosmVabPart>& Parts, double ToleranceCm)
	{
		Cells.Reset();
		double MaxExtentCm = 0.0;
		for (const FCosmVabPart& Part : Parts)
		{
			if (Part.Part)
			{
				MaxExtentCm = FMath::Max(MaxExtentCm, 50.0 * Part.Part->Physics.SizeM.GetAbsMax());
			}
		}
		CellSizeCm = FMath::Max(1.0, 2.0 * MaxExtentCm + FMath::Max(0.0, ToleranceCm));
		for (int32 I = 0; I < Parts.Num(); ++I)
		{
			if (Parts[I].Part)
			{
				Cells.FindOrAdd(CellOf(Parts[I].Transform.GetLocation())).Add(I);
			}
		}
	}

	FInt64Vector FPartGrid::CellOf(const FVector& PositionCm) const
	{
		const FVector Cell = PositionCm / CellSizeCm;
		return FInt64Vector(
			FMath::FloorToInt64(Cell.X), FMath::FloorToInt64(Cell.Y), FMath::FloorToInt64(Cell.Z));
	}

	FVector GetPartCenterLocal(const FCosmVabPart& Part)
	{
		return Part.Transform.GetLocation();
	}

	FVector GetNodeLocal(const FCosmVabPart& Part, bool bTop)
	{
		const double HalfZ = Part.Part ? Part.Part->Physics.SizeM.Z * 50.0 : 0.0;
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
		const auto& Spec = Part.Part->Physics;
		if (Spec.IsFrustum()) { return 25.*(Spec.SizeM.X+Spec.TopDiameterM); }
		return FMath::Max(Spec.SizeM.X, Spec.SizeM.Y) * 50.0;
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

		// A fin root can land below the tank midpoint. A centre-to-centre sphere
		// test misses that contact once the span actually points radially outward.
		auto WingRootTouches = [ToleranceCm](const FCosmVabPart& Wing, const FCosmVabPart& Tank)
		{
			if (Wing.Part->Category != EPartCategory::Wing || Tank.Part->Category != EPartCategory::FuelTank
				|| Tank.Part->Physics.AeroShape != ECosmPartShape::Cylinder) { return false; }
			const FVector Span = Wing.Transform.GetUnitAxis(EAxis::Y);
			const FVector Root = GetPartCenterLocal(Wing) - Span * Wing.Part->Physics.SizeM.Y * 50.0;
			const FVector Offset = Root - GetPartCenterLocal(Tank);
			const FVector Axis = Tank.Transform.GetUnitAxis(EAxis::Z);
			const double Z = FVector::DotProduct(Offset, Axis);
			return FMath::Abs(Z) <= Tank.Part->Physics.SizeM.Z * 50.0 + ToleranceCm
				&& (Offset - Axis * Z - Span * GetPartRadiusCm(Tank)).Size() <= ToleranceCm;
		};
		if (WingRootTouches(A, B) || WingRootTouches(B, A)) { return true; }

		// Side-by-side radial contact: the surfaces meet within the tolerance.
		if (FMath::Abs(CenterDist - (RadiusA + RadiusB)) <= ToleranceCm)
		{
			return true;
		}

		// Overlapping stack sections (nose cones sunk into a pod, adapter rings).
		const double HalfZA = A.Part->Physics.SizeM.Z * 50.0;
		const double HalfZB = B.Part->Physics.SizeM.Z * 50.0;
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

		const TArray<int32> BestComponent = FContactSearch(Parts, ToleranceCm).FindBestComponent();
		if (BestComponent.IsEmpty())
		{
			return;
		}

		const int32 Root = FindComponentRootPreferCommand(
			Parts, BestComponent);
		if (!Parts.IsValidIndex(Root))
		{
			return;
		}

		TArray<int32> Parents, Component;
		Parents.Init(INDEX_NONE, Count);
		FContactSearch(Parts, ToleranceCm).Walk(Root, Component, &Parents);
		for (const int32 Child : Component)
		{
			const int32 Parent = Parents[Child];
			if (Parent != INDEX_NONE)
			{
				Parts[Child].Parent = Parent;
				Parts[Child].ParentAttach = DetermineAttachSide(Parts[Parent], Parts[Child], ToleranceCm);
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

		const TArray<int32> BestComponent = FContactSearch(Parts, DefaultContactToleranceCm).FindBestComponent();
		for (const int32 Index : BestComponent)
		{
			Connected[Index] = true;
		}
		OutRoot = BestComponent.IsEmpty() ? INDEX_NONE : BestComponent[0];
		return Connected;
	}

	int32 FindInvalidParentChain(const TArray<FCosmVabPart>& Parts)
	{
		// A path reaching a previously validated node shares its valid suffix.
		TArray<int32> VisitStart;
		VisitStart.Init(INDEX_NONE, Parts.Num());
		for (int32 Start = 0; Start < Parts.Num(); ++Start)
		{
			int32 Node = Start;
			while (Node != INDEX_NONE)
			{
				if (!Parts.IsValidIndex(Node) || VisitStart[Node] == Start)
				{
					return Start;
				}
				if (VisitStart[Node] != INDEX_NONE)
				{
					break;
				}
				VisitStart[Node] = Start;
				Node = Parts[Node].Parent;
			}
		}
		return INDEX_NONE;
	}

	void CollectSubtree(const TArray<FCosmVabPart>& Parts, int32 Root, TArray<int32>& Out)
	{
		Out.Reset();
		if (!Parts.IsValidIndex(Root))
		{
			return;
		}
		TMultiMap<int32, int32> Children;
		Children.Reserve(Parts.Num());
		for (int32 I = 0; I < Parts.Num(); ++I)
		{
			if (Parts.IsValidIndex(Parts[I].Parent))
			{
				Children.Add(Parts[I].Parent, I);
			}
		}
		TBitArray<> Seen(false, Parts.Num());
		Out.Add(Root);
		Seen[Root] = true;
		for (int32 Head = 0; Head < Out.Num(); ++Head)
		{
			for (auto It = Children.CreateConstKeyIterator(Out[Head]); It; ++It)
			{
				const int32 Child = It.Value();
				if (!Seen[Child])
				{
					Seen[Child] = true;
					Out.Add(Child);
				}
			}
		}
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
			Part.ActionStage = Algo::LowerBoundBy(Decouplers, Part.ReleaseOrder, [&Parts](int32 Index)
			{
				return Parts[Index].ReleaseOrder;
			});
			Part.Stage = DecouplerCount;
		}

		// Everything else follows the closest decoupler above it. Reordering
		// the decouplers therefore moves whole physical groups between stages.
		auto Height = [&Parts](int32 Index) { return Parts[Index].Transform.GetLocation().Z; };
		// At equal height retain the first release event, as in the linear scan.
		Decouplers.StableSort([&Height](int32 A, int32 B) { return Height(A) < Height(B); });
		for (FCosmVabPart& Part : Parts)
		{
			if (IsReleaseEvent(Part))
			{
				continue;
			}
			const double MinHeight = Part.Transform.GetLocation().Z + VabGraphAxisEpsilonCm;
			const int32 Above = Algo::UpperBoundBy(Decouplers, MinHeight, Height);
			Part.Stage = Decouplers.IsValidIndex(Above) ? Parts[Decouplers[Above]].Stage : DecouplerCount;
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