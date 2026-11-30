#include "CosmArchTrace.h"

#include "HAL/CriticalSection.h"
#include "HAL/PlatformTLS.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"

#include <atomic>

namespace
{
	constexpr int32 MaxOperations = 96;
	constexpr int32 MaxSpansPerOperation = 3000;
	constexpr int32 MaxMergedOperations = 64;

	struct FOperationData
	{
		uint64 Id = 0;
		FName Name;
		FName Category;
		double StartSec = 0.0;
		double EndSec = 0.0;
		int32 SpanCount = 0;
		int32 ErrorCount = 0;
		int32 DroppedSpans = 0;
		bool bActive = true;
		bool bTruncated = false;

		TArray<FCosmArchSpan> Spans;
		TMap<uint64, int32> SpanIndex;
		TArray<FCosmArchEdge> Edges;
	};

	struct FThreadTraceState
	{
		TArray<uint64> Stack;
		uint64 CurrentOperationId = 0;
	};

	struct FTraceState
	{
		FCriticalSection Lock;
		std::atomic<bool> bEnabled{ false };
		std::atomic<bool> bFrozen{ false };

		uint64 NextOperationId = 1;
		uint64 NextSpanId = 1;
		int32 DroppedSpans = 0;

		TArray<uint64> OperationOrder;
		TMap<uint64, TSharedPtr<FOperationData>> Operations;
		TMap<uint32, FThreadTraceState> Threads;
	};

	FTraceState& State()
	{
		// Deliberately leaked: scope destructors can run during static teardown
		// after the engine has already destroyed subsystems.
		static FTraceState* Instance = new FTraceState();
		return *Instance;
	}

	void TrimOperations(FTraceState& S)
	{
		while (S.OperationOrder.Num() > MaxOperations)
		{
			const uint64 Oldest = S.OperationOrder[0];
			S.OperationOrder.RemoveAt(0);
			S.Operations.Remove(Oldest);
		}
	}

	void MergeEdge(TArray<FCosmArchEdge>& Edges, const FCosmArchEdge& In)
	{
		for (FCosmArchEdge& Existing : Edges)
		{
			if (Existing.From == In.From && Existing.To == In.To)
			{
				Existing.Count += In.Count;
				Existing.TotalMs += In.TotalMs;
				Existing.MaxMs = FMath::Max(Existing.MaxMs, In.MaxMs);
				Existing.bActive = Existing.bActive || In.bActive;
				if (Existing.Category.IsNone())
				{
					Existing.Category = In.Category;
				}
				return;
			}
		}
		Edges.Add(In);
	}

	void MergeNode(TArray<FCosmArchNodeInfo>& Nodes, const FCosmArchSpan& Span)
	{
		for (FCosmArchNodeInfo& Node : Nodes)
		{
			if (Node.Name == Span.Name)
			{
				Node.Count++;
				Node.TotalMs += Span.GetDurationMs();
				Node.Depth = FMath::Min(Node.Depth, Span.Depth);
				Node.bActive = Node.bActive || Span.bActive;
				if (Node.Category.IsNone())
				{
					Node.Category = Span.Category;
				}
				return;
			}
		}

		FCosmArchNodeInfo Node;
		Node.Name = Span.Name;
		Node.Category = Span.Category;
		Node.Depth = Span.Depth;
		Node.Count = 1;
		Node.TotalMs = Span.GetDurationMs();
		Node.bActive = Span.bActive;
		Nodes.Add(Node);
	}

	/**
	 * Low-level solver helpers are called every frame from many places. They
	 * are only meaningful as children of a user operation; making them root
	 * operations floods the debugger. Only high-signal categories may start a
	 * new operation when no scope is active.
	 */
	bool IsOperationCategory(FName Category)
	{
		static const TSet<FName> Allowed = {
			FName(TEXT("Input")),
			FName(TEXT("Map")),
			FName(TEXT("AutoTransfer")),
			FName(TEXT("Planner")),
			FName(TEXT("Lambert")),
			FName(TEXT("Node")),
			FName(TEXT("Mission")),
			FName(TEXT("VAB")),
			FName(TEXT("Colony")),
			FName(TEXT("Surface")),
			FName(TEXT("World")),
			FName(TEXT("Arch")),
			FName(TEXT("UI")),
			FName(TEXT("Vessel")),
			FName(TEXT("Planet"))
		};
		return Allowed.Contains(Category);
	}
}

namespace CosmArchTrace
{
	bool IsEnabled()
	{
		return State().bEnabled.load(std::memory_order_relaxed);
	}

	void SetEnabled(bool bEnabled)
	{
		State().bEnabled.store(bEnabled, std::memory_order_relaxed);
	}

	bool IsFrozen()
	{
		return State().bFrozen.load(std::memory_order_relaxed);
	}

	void SetFrozen(bool bFrozen)
	{
		State().bFrozen.store(bFrozen, std::memory_order_relaxed);
	}

	void Clear()
	{
		FTraceState& S = State();
		FScopeLock Lock(&S.Lock);
		S.OperationOrder.Reset();
		S.Operations.Reset();
		S.Threads.Reset();
		S.DroppedSpans = 0;
	}

	uint64 BeginSpan(
		const TCHAR* Name,
		const TCHAR* Category,
		const ANSICHAR* File,
		int32 Line)
	{
		FTraceState& S = State();
		if (!S.bEnabled.load(std::memory_order_relaxed)
			|| S.bFrozen.load(std::memory_order_relaxed))
		{
			return 0;
		}

		const uint32 ThreadId = FPlatformTLS::GetCurrentThreadId();
		const double Now = FPlatformTime::Seconds();

		FScopeLock Lock(&S.Lock);

		FThreadTraceState& Thread = S.Threads.FindOrAdd(ThreadId);
		uint64 ParentId = Thread.Stack.Num() > 0
			? Thread.Stack.Last() : 0;

		TSharedPtr<FOperationData> Operation;
		if (ParentId != 0 && Thread.CurrentOperationId != 0)
		{
			TSharedPtr<FOperationData>* Found =
				S.Operations.Find(Thread.CurrentOperationId);
			if (!Found || !Found->IsValid())
			{
				// Clear() ran underneath an active scope stack. Start a fresh
				// operation instead of writing into a stale thread state.
				Thread.Stack.Reset();
				Thread.CurrentOperationId = 0;
				ParentId = 0;
			}
			else
			{
				Operation = *Found;
			}
		}

		if (!Operation.IsValid())
		{
			if (ParentId == 0
				&& !IsOperationCategory(FName(Category)))
			{
				// Low-level per-frame helper outside a user operation.
				return 0;
			}

			Thread.Stack.Reset();
			Operation = MakeShared<FOperationData>();
			Operation->Id = S.NextOperationId++;
			Operation->Name = FName(Name);
			Operation->Category = FName(Category);
			Operation->StartSec = Now;
			Operation->bActive = true;

			S.Operations.Add(Operation->Id, Operation);
			S.OperationOrder.Add(Operation->Id);
			Thread.CurrentOperationId = Operation->Id;
			ParentId = 0;
			TrimOperations(S);
		}

		if (Operation->SpanCount >= MaxSpansPerOperation)
		{
			Operation->bTruncated = true;
			Operation->DroppedSpans++;
			S.DroppedSpans++;
			return 0;
		}

		FCosmArchSpan Span;
		Span.Id = S.NextSpanId++;
		Span.ParentId = ParentId;
		Span.OperationId = Operation->Id;
		Span.Name = FName(Name);
		Span.Category = FName(Category);
		Span.StartSec = Now;
		Span.Depth = Thread.Stack.Num();
		Span.ThreadId = ThreadId;
		Span.bActive = true;
		Span.File = File ? FString(ANSI_TO_TCHAR(File)) : FString();
		Span.Line = Line;

		const int32 Index = Operation->Spans.Add(Span);
		Operation->SpanIndex.Add(Span.Id, Index);
		Operation->SpanCount++;

		Thread.Stack.Add(Span.Id);
		return Span.Id;
	}

	void EndSpan(uint64 SpanId)
	{
		if (SpanId == 0)
		{
			return;
		}

		FTraceState& S = State();
		const uint32 ThreadId = FPlatformTLS::GetCurrentThreadId();
		const double Now = FPlatformTime::Seconds();

		FScopeLock Lock(&S.Lock);

		FThreadTraceState* Thread = S.Threads.Find(ThreadId);
		if (!Thread)
		{
			return;
		}

		if (Thread->Stack.Num() > 0 && Thread->Stack.Last() == SpanId)
		{
			Thread->Stack.Pop();
		}
		else
		{
			Thread->Stack.RemoveSingleSwap(SpanId);
		}

		TSharedPtr<FOperationData>* Found =
			S.Operations.Find(Thread->CurrentOperationId);
		if (!Found || !Found->IsValid())
		{
			if (Thread->Stack.Num() == 0)
			{
				Thread->CurrentOperationId = 0;
			}
			return;
		}

		TSharedPtr<FOperationData> Operation = *Found;
		int32* SpanIndex = Operation->SpanIndex.Find(SpanId);
		if (!SpanIndex || !Operation->Spans.IsValidIndex(*SpanIndex))
		{
			return;
		}

		FCosmArchSpan& Span = Operation->Spans[*SpanIndex];
		Span.EndSec = Now;
		Span.bActive = false;

		if (Span.Depth == 0)
		{
			Operation->EndSec = Now;
			Operation->bActive = false;
		}

		if (Span.bEvent)
		{
			// Events are leaves and never become graph edges.
		}
		else if (Span.ParentId != 0)
		{
			const int32* ParentIndex =
				Operation->SpanIndex.Find(Span.ParentId);
			if (ParentIndex && Operation->Spans.IsValidIndex(*ParentIndex))
			{
				const FCosmArchSpan& Parent =
					Operation->Spans[*ParentIndex];
				FCosmArchEdge Edge;
				Edge.From = Parent.Name;
				Edge.To = Span.Name;
				Edge.Category = Span.Category;
				Edge.Count = 1;
				Edge.TotalMs = Span.GetDurationMs();
				Edge.MaxMs = Edge.TotalMs;
				Edge.bActive = Span.bActive;
				MergeEdge(Operation->Edges, Edge);
			}
		}

		if (Thread->Stack.Num() == 0)
		{
			Thread->CurrentOperationId = 0;
			Operation->bActive = false;
			if (Operation->EndSec <= 0.0)
			{
				Operation->EndSec = Now;
			}
		}
	}

	void AddEvent(const TCHAR* Name, const TCHAR* Category)
	{
		if (!IsEnabled() || IsFrozen())
		{
			return;
		}

		const uint64 SpanId = BeginSpan(Name, Category, nullptr, 0);
		if (SpanId == 0)
		{
			return;
		}

		FTraceState& S = State();
		FScopeLock Lock(&S.Lock);

		const uint32 ThreadId = FPlatformTLS::GetCurrentThreadId();
		FThreadTraceState* Thread = S.Threads.Find(ThreadId);
		if (!Thread)
		{
			return;
		}
		TSharedPtr<FOperationData>* Found =
			S.Operations.Find(Thread->CurrentOperationId);
		if (!Found || !Found->IsValid())
		{
			return;
		}
		TSharedPtr<FOperationData> Operation = *Found;
		int32* SpanIndex = Operation->SpanIndex.Find(SpanId);
		if (SpanIndex && Operation->Spans.IsValidIndex(*SpanIndex))
		{
			Operation->Spans[*SpanIndex].bEvent = true;
		}

		// EndSpan takes the lock; release it first.
		Lock.Unlock();
		EndSpan(SpanId);
	}

	void GetSnapshot(FCosmArchSnapshot& OutSnapshot)
	{
		OutSnapshot = FCosmArchSnapshot();

		FTraceState& S = State();
		FScopeLock Lock(&S.Lock);

		OutSnapshot.NowSec = FPlatformTime::Seconds();
		OutSnapshot.Stats.OperationCount = S.OperationOrder.Num();
		OutSnapshot.Stats.ThreadCount = S.Threads.Num();
		OutSnapshot.Stats.DroppedSpans = S.DroppedSpans;

		// Newest first for the operation list, but merge graph data from the
		// most recent N operations only so the picture stays readable.
		const int32 First = FMath::Max(0, S.OperationOrder.Num() - MaxMergedOperations);
		for (int32 Index = S.OperationOrder.Num() - 1; Index >= 0; --Index)
		{
			TSharedPtr<FOperationData>* Found =
				S.Operations.Find(S.OperationOrder[Index]);
			if (!Found || !Found->IsValid())
			{
				continue;
			}
			const TSharedPtr<FOperationData>& Operation = *Found;

			FCosmArchOperationSummary Summary;
			Summary.Id = Operation->Id;
			Summary.Name = Operation->Name;
			Summary.Category = Operation->Category;
			Summary.StartSec = Operation->StartSec;
			Summary.EndSec = Operation->EndSec;
			Summary.SpanCount = Operation->SpanCount;
			Summary.ErrorCount = Operation->ErrorCount;
			Summary.bActive = Operation->bActive;
			Summary.bTruncated = Operation->bTruncated;
			OutSnapshot.Operations.Add(Summary);

			OutSnapshot.Stats.TotalSpans += Operation->SpanCount;
			OutSnapshot.Stats.TracedMs += Summary.GetDurationMs();
			if (Operation->bActive)
			{
				OutSnapshot.Stats.ActiveSpans += 1;
			}

			if (Index < First)
			{
				continue;
			}

			for (const FCosmArchEdge& Edge : Operation->Edges)
			{
				MergeEdge(OutSnapshot.Edges, Edge);
			}
			for (const FCosmArchSpan& Span : Operation->Spans)
			{
				MergeNode(OutSnapshot.Nodes, Span);
			}
		}

		// Build the live execution stack from the first active operation.
		for (const TPair<uint64, TSharedPtr<FOperationData>>& Pair : S.Operations)
		{
			const TSharedPtr<FOperationData>& Operation = Pair.Value;
			if (!Operation.IsValid() || !Operation->bActive)
			{
				continue;
			}

			TArray<FCosmArchSpan> ActiveSpans;
			for (const FCosmArchSpan& Span : Operation->Spans)
			{
				if (Span.bActive && !Span.bEvent)
				{
					ActiveSpans.Add(Span);
				}
			}
			if (ActiveSpans.Num() == 0)
			{
				continue;
			}

			ActiveSpans.Sort([](const FCosmArchSpan& A, const FCosmArchSpan& B)
			{
				return A.Depth < B.Depth;
			});

			// Pick the deepest active leaf and walk its parent chain so the
			// displayed path is a real call path, not a flat set.
			const FCosmArchSpan* Leaf = &ActiveSpans.Last();
			TArray<FName> Path;
			uint64 Cursor = Leaf->Id;
			for (int32 Guard = 0; Guard < 64 && Cursor != 0; ++Guard)
			{
				const FCosmArchSpan* Span = Operation->Spans.FindByPredicate(
					[Cursor](const FCosmArchSpan& Candidate)
					{
						return Candidate.Id == Cursor;
					});
				if (!Span)
				{
					break;
				}
				Path.Insert(Span->Name, 0);
				Cursor = Span->ParentId;
			}
			OutSnapshot.ActivePath = Path;
			break;
		}

		OutSnapshot.Stats.EdgeCount = OutSnapshot.Edges.Num();
		OutSnapshot.Stats.NodeCount = OutSnapshot.Nodes.Num();
	}

	bool GetOperationSpans(
		uint64 OperationId,
		TArray<FCosmArchSpan>& OutSpans)
	{
		OutSpans.Reset();

		FTraceState& S = State();
		FScopeLock Lock(&S.Lock);

		TSharedPtr<FOperationData>* Found = S.Operations.Find(OperationId);
		if (!Found || !Found->IsValid())
		{
			return false;
		}

		OutSpans = (*Found)->Spans;
		return true;
	}

	FString GetStatsLine()
	{
		FCosmArchSnapshot Snapshot;
		GetSnapshot(Snapshot);
		return FString::Printf(
			TEXT("ops %d  spans %d  nodes %d  edges %d  dropped %d"),
			Snapshot.Stats.OperationCount,
			Snapshot.Stats.TotalSpans,
			Snapshot.Stats.NodeCount,
			Snapshot.Stats.EdgeCount,
			Snapshot.Stats.DroppedSpans);
	}
}
