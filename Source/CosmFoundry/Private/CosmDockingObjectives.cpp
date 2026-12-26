#include "CosmMonitorSubsystem.h"

#include "CosmFlightControlSubsystem.h"
#include "CosmOrbitSubsystem.h"
#include "CosmPlayerController.h"
#include "CosmVesselActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"

bool UCosmMonitorSubsystem::BindDockingPair(int32 Index, double Now)
{
	auto* PC = Cast<ACosmPlayerController>(GetWorld()->GetFirstPlayerController());
	AVessel* Ship = PC ? PC->GetVizVessel() : nullptr;
	AVessel* Target = PC ? PC->GetNavigationVesselTarget() : nullptr;
	if (!IsValid(Ship) || !IsValid(Target) || Ship == Target)
	{
		Message = TEXT("Select another vessel as your map target first");
		return false;
	}
	const FCosmBodyHandle Frame = Ship->GetVelocityReferenceBody();
	FCosmBodyInfo Body;
	FVector P, V, TP, TV;
	auto* Orbit = GetWorld()->GetSubsystem<UCosmOrbitSubsystem>();
	if (!Orbit || Target->GetVelocityReferenceBody() != Frame || !Orbit->GetBodyInfo(Frame, Body)
		|| !Ship->GetBodyRelativeState(Frame, P, V) || !Target->GetBodyRelativeState(Frame, TP, TV)
		|| Ship->IsRestingOnGround(Body) || Target->IsRestingOnGround(Body))
	{
		Message = TEXT("Both vessels must be flying around the same body");
		return false;
	}
	FCosmDockingPort A, B;
	if (Ship->IsDocked() || Target->IsDocked() || !Ship->CanOperateAfterDamage() || !Target->CanOperateAfterDamage()
		|| !CosmDocking::SelectFreePair(*Ship, *Target, TP - P, A, B))
	{
		Message = TEXT("Use two free operational vessels with matching ports");
		return false;
	}
	if (!Ship->HasRcs() || Ship->GetCurrentStageFuelKg() <= 0.0)
	{
		Message = TEXT("The active vessel needs fueled RCS");
		return false;
	}
	if (!Runtime.Start(Index, Now, Ship->GetPersistentId(), Target->GetPersistentId()))
	{
		Message = Runtime.Tasks[Index].Detail();
		return false;
	}
	Runtime.Tasks[Index].PairLabel = Ship->GetName() + TEXT(" / ") + Target->GetName();
	return true;
}

void UCosmMonitorSubsystem::SampleDockingPairs()
{
	using namespace CosmObjectives;
	TMap<FGuid,AVessel*> Bound;
	for (const FTask& Task : Runtime.Tasks)
	{
		if (Task.bDockingPair && Task.Status == EStatus::Running)
		{
			Bound.Add(Task.DockHostId, nullptr);
			Bound.Add(Task.DockGuestId, nullptr);
		}
	}
	if (Bound.IsEmpty()) { return; }

	// Resolve saved IDs, not the current pawn or navigation selection. No
	// retained actor pointers survive map travel, craft switches or load.
	for (TActorIterator<AVessel> It(GetWorld()); It; ++It)
	{
		if (AVessel** Found = Bound.Find(It->GetPersistentId())) { *Found = *It; }
	}
	const auto* Control = GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();
	for (FTask& Task : Runtime.Tasks)
	{
		if (!Task.bDockingPair || Task.Status != EStatus::Running) { continue; }
		auto Fail = [&](const TCHAR* Reason)
		{
			Task.Status = EStatus::Failed;
			Task.Reason = Reason;
			Runtime.Note(Task.Id + TEXT(" / ") + Task.Reason);
		};
		auto& Metrics = Task.PairMetrics;
		Metrics.Reset();
		AVessel* Host = Bound.FindChecked(Task.DockHostId);
		AVessel* Guest = Bound.FindChecked(Task.DockGuestId);
		if (!IsValid(Host) || !IsValid(Guest) || !Host->CanOperateAfterDamage() || !Guest->CanOperateAfterDamage())
		{
			Fail(TEXT("Bound vessel lost or disabled"));
			continue;
		}
		if (Task.PairLabel.IsEmpty()) { Task.PairLabel = Host->GetName() + TEXT(" / ") + Guest->GetName(); }
		const FCosmBodyHandle Frame = Host->GetVelocityReferenceBody();
		if (!Frame.IsValid() || Guest->GetVelocityReferenceBody() != Frame)
		{
			Fail(TEXT("Vessels left their shared reference body"));
			continue;
		}
		if (Host->GetDockHost() || (Guest->IsDocked() && Guest->GetDockHost() != Host)
			|| (Host->IsDocked() && Guest->GetDockHost() != Host))
		{
			Fail(TEXT("Docked to another vessel"));
			continue;
		}

		const bool bLinked = Guest->GetDockHost() == Host;
		FVector P, V, TP, TV;
		if (!Host->GetBodyRelativeState(Frame, P, V)
			|| !Guest->SampleFlightState(Frame, Host->GetStateUniverseTimeSec(), TP, TV)) { continue; }
		const FVector Separation = TP - P;
		Metrics.Add(TEXT("target_distance_m"), Separation.Size());
		Metrics.Add(TEXT("relative_speed_mps"), (TV - V).Size());
		Metrics.Add(TEXT("docked"), bLinked ? 1.0 : 0.0);
		FCosmDockingPort A, B;
		if (bLinked)
		{
			const auto Links = Host->GetDockingJoints();
			const auto* Link = Links.FindByPredicate([&](const auto& J) { return J.GuestId == Task.DockGuestId; });
			if (!Link || !Link->CaptureId.IsValid() || (Task.DockCaptureId.IsValid() && Task.DockCaptureId != Link->CaptureId))
			{
				Fail(TEXT("Docking connection changed"));
				continue;
			}
			Task.DockCaptureId = Link->CaptureId;
			Task.DockHostPort = Link->HostPort;
			Task.DockGuestPort = Link->GuestPort;
			Metrics.Add(TEXT("transferred_fuel_kg"), FMath::Abs(Link->NetFuelToGuestKg));
		}

		if (Task.DockCaptureId.IsValid())
		{
			// A release must be witnessed after a real latch. Reuse the original
			// faces, even if another free pair is now closer.
			const bool bReleaseStep = Task.Steps[Task.Index].Conditions.ContainsByPredicate([](const FCondition& Condition)
			{
				return Condition.Key == TEXT("undocked_distance_m");
			});
			if (!bLinked && !bReleaseStep)
			{
				Fail(TEXT("Released before hold and transfer completed"));
				continue;
			}
			if (!CosmDocking::ReadPort(Host->GetVesselDefinition(), Host->GetCurrentStage(), Task.DockHostPort, A)
				|| !CosmDocking::ReadPort(Guest->GetVesselDefinition(), Guest->GetCurrentStage(), Task.DockGuestPort, B))
			{
				Fail(TEXT("Original docking port detached"));
				continue;
			}
		}
		else
		{
			const auto& Approach = Control->ReadState(Host).Rendezvous;
			const bool bGuided = Approach && Approach->IsRunning() && Approach->bDock && Approach->Target.Get() == Guest;
			if (!CosmDocking::SelectFreePair(*Host, *Guest, Separation, A, B,
				bGuided ? Approach->Port : INDEX_NONE, bGuided ? Approach->TargetPort : INDEX_NONE))
			{
				Fail(TEXT("Matching port lost"));
				continue;
			}
		}
		const FQuat Q = Host->GetPhysicsAttitude(), TQ = Guest->GetPhysicsAttitude();
		const FVector OffsetA = Q.RotateVector(A.PositionLocalM), OffsetB = TQ.RotateVector(B.PositionLocalM);
		const double Distance = (Separation + OffsetB - OffsetA).Size();
		const double Alignment = Q.RotateVector(A.NormalLocal) | -TQ.RotateVector(B.NormalLocal);
		const FVector VA = V + (Q.RotateVector(Host->GetAngularVelocityLocalRad()) ^ OffsetA);
		const FVector VB = TV + (TQ.RotateVector(Guest->GetAngularVelocityLocalRad()) ^ OffsetB);
		Metrics.Add(TEXT("port_distance_m"), Distance);
		Metrics.Add(TEXT("port_alignment_deg"), FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Alignment, -1.0, 1.0))));
		Metrics.Add(TEXT("closing_speed_mps"), (VB - VA).Size());
		if (!bLinked && Task.DockCaptureId.IsValid()) { Metrics.Add(TEXT("undocked_distance_m"), Distance); }
	}
}
