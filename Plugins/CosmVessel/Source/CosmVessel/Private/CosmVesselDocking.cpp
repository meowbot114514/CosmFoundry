#include "CosmVesselActor.h"

#include "CosmCheats.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "Engine/World.h"

bool CosmDocking::SelectFreePair(const AVessel& Ship, const AVessel& Target, const FVector& Separation,
	FCosmDockingPort& A, FCosmDockingPort& B, int32 PreferredShip, int32 PreferredTarget)
{
	if (PreferredShip != INDEX_NONE || PreferredTarget != INDEX_NONE)
	{
		return ReadPort(Ship.GetVesselDefinition(), Ship.GetCurrentStage(), PreferredShip, A)
			&& ReadPort(Target.GetVesselDefinition(), Target.GetCurrentStage(), PreferredTarget, B)
			&& A.Size == B.Size && !Ship.IsPortOccupied(A.PartIndex) && !Target.IsPortOccupied(B.PartIndex);
	}
	TArray<FCosmDockingPort> ShipPorts, TargetPorts;
	Ship.GetDockingPorts(ShipPorts);
	Target.GetDockingPorts(TargetPorts);
	const FQuat ShipQ = Ship.GetPhysicsAttitude(), TargetQ = Target.GetPhysicsAttitude();
	double Best = TNumericLimits<double>::Max();
	for (const auto& Local : ShipPorts)
	{
		for (const auto& Other : TargetPorts)
		{
			if (Local.Size != Other.Size) { continue; }
			const double D = (Separation + TargetQ.RotateVector(Other.PositionLocalM)
				- ShipQ.RotateVector(Local.PositionLocalM)).SizeSquared();
			if (D < Best) { Best = D; A = Local; B = Other; }
		}
	}
	return Best < TNumericLimits<double>::Max();
}

bool CosmDocking::ValidateTopology(const TArray<FCosmDockingJoint>& Joints, FString& Error)
{
	Error.Reset();
	TSet<FGuid> Guests;
	TMap<FGuid, TSet<int32>> Occupied;
	for (const auto& Link : Joints)
	{
		const auto* Ports = Occupied.Find(Link.HostId);
		if (!Link.HostId.IsValid() || !Link.GuestId.IsValid() || Link.HostId == Link.GuestId
			|| Link.HostPort < 0 || Link.GuestPort < 0 || Guests.Contains(Link.HostId) || Guests.Contains(Link.GuestId)
			|| Occupied.Contains(Link.GuestId) || (Ports && Ports->Contains(Link.HostPort)))
		{
			Error = TEXT("Docking requires unique station ports and a single host per guest");
			return false;
		}
		Occupied.FindOrAdd(Link.HostId).Add(Link.HostPort);
		Guests.Add(Link.GuestId);
	}
	return true;
}

bool CosmDocking::ReadPort(const UVesselDefinition* Design, int32 FirstStage, int32 PartIndex, FCosmDockingPort& Out)
{
	if (!Design || !Design->Parts.IsValidIndex(PartIndex)) { return false; }
	const FCosmVesselPartInstance& Mount = Design->Parts[PartIndex];
	const UPartDefinition* Part = Mount.Part;
	if (!Part || Mount.Stage < FirstStage || Part->DockingSize.IsNone() || !Part->DockingNormal.IsNormalized()) { return false; }
	const FQuat Q = Mount.RelTransform.GetRotation();
	const FVector Stretch = Mount.RelTransform.GetScale3D() / Part->GetVisualScaleM().GetAbs().ComponentMax(FVector(0.001));
	Out = {PartIndex, Part->DockingSize, Mount.RelTransform.GetLocation() / 100.0 + Q.RotateVector(Part->DockingOffsetM * Stretch),
		Q.RotateVector(Part->DockingNormal)};
	return true;
}

bool CosmDocking::ValidJoint(const FCosmDockingJoint& Joint, const UVesselDefinition* Host, int32 HostStage,
	const UVesselDefinition* Guest, int32 GuestStage)
{
	FCosmDockingPort A, B;
	if (!FMath::IsFinite(Joint.NetFuelToGuestKg) || !Joint.HostId.IsValid() || !Joint.GuestId.IsValid() || Joint.HostId == Joint.GuestId || Joint.GuestOffsetLocalM.ContainsNaN()
		|| Joint.GuestRotationLocal.ContainsNaN() || !Joint.GuestRotationLocal.IsNormalized()
		|| !ReadPort(Host, HostStage, Joint.HostPort, A) || !ReadPort(Guest, GuestStage, Joint.GuestPort, B) || A.Size != B.Size) { return false; }
	const FVector Offset = Joint.GuestOffsetLocalM + Joint.GuestRotationLocal.RotateVector(B.PositionLocalM) - A.PositionLocalM;
	return Offset.SizeSquared() <= FMath::Square(0.4) && (A.NormalLocal | Joint.GuestRotationLocal.RotateVector(B.NormalLocal)) <= -0.996;
}

bool AVessel::SampleFlightState(FCosmBodyHandle Parent, double EpochSec, FVector& PositionM, FVector& VelocityMps) const
{
	if (Parent != GetVelocityReferenceBody() || !FMath::IsFinite(EpochSec)) { return false; }
	FCosmBodyInfo Body;
	if (!GetWorld()->GetSubsystem<UCosmOrbitSubsystem>()->GetBodyInfo(Parent, Body)) { return false; }
	if (bOnRails)
	{
		CosmKepler::FOrbitalState State;
		FOrbitalElements Elements;
		FCosmBodyHandle Frame;
		if (!GetOrbitElements(Elements, Frame) || !CosmKepler::SolveState(Elements, Body.GM, EpochSec, State)) { return false; }
		PositionM = State.PosM;
		VelocityMps = State.VelMps;
		return true;
	}
	const double Dt = EpochSec - GetStateUniverseTimeSec();
	if (FMath::Abs(Dt) > 1.0 || !GetBodyRelativeState(Parent, PositionM, VelocityMps)) { return false; }
	const double R = FMath::Max(1.0, PositionM.Size());
	const FVector A = -PositionM * (Body.GM / (R * R * R));
	PositionM += (VelocityMps + 0.5 * Dt * A) * Dt;
	VelocityMps += A * Dt;
	return true;
}

void AVessel::GetDockingPorts(TArray<FCosmDockingPort>& Out) const
{
	Out.Reset();
	if (!VesselDefinition) { return; }
	for (int32 I = 0; I < VesselDefinition->Parts.Num(); ++I)
	{
		FCosmDockingPort Port;
		if (CosmDocking::ReadPort(VesselDefinition, CurrentStage, I, Port) && !IsPortOccupied(I)) { Out.Add(Port); }
	}
}

const AVessel::FDockedHull* AVessel::FindGuestJoint() const
{
	const AVessel* Host = DockHost.Get();
	return Host ? Host->DockedHulls.FindByPredicate([this](const FDockedHull& Hull)
	{
		return Hull.Joint.GuestId == PersistentId;
	}) : nullptr;
}

bool AVessel::IsPortOccupied(int32 PartIndex) const
{
	if (const FDockedHull* AsGuest = FindGuestJoint()) { return AsGuest->Joint.GuestPort == PartIndex; }
	return DockedHulls.ContainsByPredicate([PartIndex](const FDockedHull& Hull) { return Hull.Joint.HostPort == PartIndex; });
}

AVessel* AVessel::GetDockGuest(int32 HostPort) const
{
	const FDockedHull* Hull = DockedHulls.FindByPredicate([HostPort](const FDockedHull& Entry) { return Entry.Joint.HostPort == HostPort; });
	return Hull ? Hull->Guest.Get() : nullptr;
}

TOptional<FCosmDockingJoint> AVessel::GetDockingJoint() const
{
	if (DockedHulls.IsEmpty()) { return {}; }
	return DockedHulls.Last().Joint;
}

TArray<FCosmDockingJoint> AVessel::GetDockingJoints() const
{
	TArray<FCosmDockingJoint> Joints;
	Joints.Reserve(DockedHulls.Num());
	for (const FDockedHull& Hull : DockedHulls)
	{
		if (Hull.Guest.IsValid()) { Joints.Add(Hull.Joint); }
	}
	return Joints;
}

double AVessel::GetWetMassKg() const
{
	// Ablated shield material is gone: it no longer pushes back on the hull.
	double TotalKg = FMath::Max(DryMassKg - AblatedMassKg, 0.0) + FuelKg;
	for (const FDockedHull& Hull : DockedHulls)
	{
		if (const auto* Guest = Hull.Guest.Get()) { TotalKg += Guest->GetWetMassKg(); }
	}
	return FMath::Max(1.0, TotalKg);
}

void AVessel::IncludeDockedMass(FCosmMassDistribution& Wet) const
{
	for (const FDockedHull& Hull : DockedHulls)
	{
		const AVessel* Guest = Hull.Guest.Get();
		if (!Guest) { continue; }
		const FQuat& Q = Hull.Joint.GuestRotationLocal;
		// The guest's full tensor reaches the host frame through the joint
		// rotation; the offset below adds the parallel-axis term.
		const FCosmInertiaTensor GuestTensor = Guest->InertiaTensorLocalKgM2.RotatedBy(Q);
		Wet.Add(Guest->GetWetMassKg(), Hull.Joint.GuestOffsetLocalM + Q.RotateVector(Guest->CenterOfMassLocalM),
			GuestTensor);
	}
}

bool AVessel::TryDock(AVessel& Guest, int32 HostPort, int32 GuestPort, FString& Error)
{
	// Direct SetActorRotation calls (placement, scripts, tests) become the
	// physical attitude before port geometry and closing speed are evaluated.
	AdoptExternalActorAttitude();
	Guest.AdoptExternalActorAttitude();
	const FCosmBodyHandle Frame = GetVelocityReferenceBody();
	FVector P, V, GuestP, GuestV;
	const double Epoch = GetStateUniverseTimeSec();
	if (&Guest == this || DockHost.IsValid() || IsPortOccupied(HostPort) || Guest.IsDocked() || !CanOperateAfterDamage()
		|| !Guest.CanOperateAfterDamage() || Guest.GetVelocityReferenceBody() != Frame
		|| !GetBodyRelativeState(Frame, P, V) || !Guest.SampleFlightState(Frame, Epoch, GuestP, GuestV))
	{
		Error = TEXT("A free host port and an unattached, intact target in the same reference frame are required");
		return false;
	}
	FCosmDockingJoint Joint;
	Joint.CaptureId = FGuid::NewGuid();
	Joint.HostId = GetPersistentId();
	Joint.GuestId = Guest.GetPersistentId();
	Joint.HostPort = HostPort;
	Joint.GuestPort = GuestPort;
	const FQuat HostAttitude = GetPhysicsAttitude();
	const FQuat GuestAttitude = Guest.GetPhysicsAttitude();
	Joint.GuestOffsetLocalM = HostAttitude.UnrotateVector(GuestP - P);
	Joint.GuestRotationLocal = HostAttitude.Inverse() * GuestAttitude;
	if (!CosmDocking::ValidJoint(Joint, VesselDefinition, CurrentStage, Guest.VesselDefinition, Guest.CurrentStage))
	{
		Error = TEXT("Compatible port faces must be within 0.4 m and aligned within 5°");
		return false;
	}
	FCosmDockingPort A, B;
	CosmDocking::ReadPort(VesselDefinition, CurrentStage, HostPort, A);
	CosmDocking::ReadPort(Guest.VesselDefinition, Guest.CurrentStage, GuestPort, B);
	const FVector Closing = GuestV - V + GuestAttitude.RotateVector(FVector::CrossProduct(Guest.ManualBodyState.AngularVelocityLocalRadPerSec, B.PositionLocalM))
		- HostAttitude.RotateVector(FVector::CrossProduct(ManualBodyState.AngularVelocityLocalRadPerSec, A.PositionLocalM));
	if (Closing.SizeSquared() > FMath::Square(0.4)) { Error = TEXT("Port closing speed must be below 0.4 m/s"); return false; }
	const double Fraction = Guest.GetWetMassKg() / (GetWetMassKg() + Guest.GetWetMassKg());
	if (!RestoreDockingJoint(Guest, Joint)) { Error = TEXT("Docking connection unavailable"); return false; }
	SetBodyRelativeState(Frame, P, V + (GuestV - V) * Fraction);
	for (const FDockedHull& Hull : DockedHulls) { if (AVessel* Attached = Hull.Guest.Get()) { Attached->FollowDockHost(); } }
	return true;
}

bool AVessel::RestoreDockingJoint(AVessel& Guest, const FCosmDockingJoint& Joint)
{
	if (&Guest == this || DockHost.IsValid() || IsPortOccupied(Joint.HostPort) || Guest.IsDocked()
		|| Joint.HostId != GetPersistentId() || Joint.GuestId != Guest.GetPersistentId()
		|| !CosmDocking::ValidJoint(Joint, VesselDefinition, CurrentStage, Guest.VesselDefinition, Guest.CurrentStage)) { return false; }
	FDockedHull& Hull = DockedHulls.AddDefaulted_GetRef();
	Hull.Joint = Joint;
	Hull.Guest = &Guest;
	Guest.DockHost = this;
	Guest.CutThrottle();
	Guest.StopRcs();
	Guest.DockedVisualThrottle = 0.0;
	Guest.ForceLedger.Reset();
	Guest.RcsGlow.Reset();
	Guest.SetAutomationCommand({});
	Guest.AddTickPrerequisiteActor(this);
	UpdatePhysicsMass();
	Guest.FollowDockHost();
	return true;
}

void AVessel::FollowDockHost()
{
	const AVessel* Host = DockHost.Get();
	const FDockedHull* Hull = FindGuestJoint();
	if (!Host || !Hull) { return; }
	const auto& Joint = Hull->Joint;
	const FQuat Q = Host->GetPhysicsAttitude();
	const FQuat GuestAttitude = (Q * Joint.GuestRotationLocal).GetNormalized();
	const FVector Offset = Q.RotateVector(Joint.GuestOffsetLocalM);
	ManualBody = SoiBody = Host->GetVelocityReferenceBody();
	FVector P, V;
	if (!Host->GetBodyRelativeState(ManualBody, P, V)) { return; }
	const double Dt = Host->GetStateUniverseTimeSec() - LastStateUniverseTimeSec;
	const FVector OldOffset = GetPhysicsAttitude().RotateVector(Joint.GuestRotationLocal.UnrotateVector(Joint.GuestOffsetLocalM));
	ManualBodyState.LinearVelocityMps = UniVelMps = V + (Dt > 1.e-5 ? (Offset - OldOffset) / Dt : FVector::CrossProduct(Q.RotateVector(Host->ManualBodyState.AngularVelocityLocalRadPerSec), Offset));
	ManualBodyState.PositionM = P + Offset;
	UniPosM = Host->GetUniversePosMeters() + Offset;
	ManualBodyState.AngularVelocityLocalRadPerSec = Joint.GuestRotationLocal.UnrotateVector(Host->ManualBodyState.AngularVelocityLocalRadPerSec);
	ManualBodyState.Attitude = GuestAttitude;
	bManualAttitudeValid = true;
	LastStateUniverseTimeSec = Host->GetStateUniverseTimeSec();
	bOnRails = bLandedSleep = false;
	ResetManualClockAndInterpolation();
	if (GetRootComponent())
	{
		// The host actor already carries its interpolated render transform for
		// this frame; attach the guest to that view so docked hulls do not
		// visually separate by the host's remaining fixed-step fraction.
		const FQuat HostRenderQ = Host->GetActorQuat();
		const FQuat GuestRenderQ = (HostRenderQ * Joint.GuestRotationLocal).GetNormalized();
		const FVector GuestWorldCm = Host->GetActorLocation()
			+ HostRenderQ.RotateVector(Joint.GuestOffsetLocalM) * 100.0;
		SetActorLocationAndRotation(GuestWorldCm, GuestRenderQ);
	}
	LastPublishedAttitude = GetActorQuat();
}

bool AVessel::Undock(bool bPushApart)
{
	if (const FDockedHull* Hull = FindGuestJoint()) { return DockHost->UndockPort(Hull->Joint.HostPort, bPushApart); }
	return !DockedHulls.IsEmpty() && UndockPort(DockedHulls.Last().Joint.HostPort, bPushApart);
}

void AVessel::UndockAll()
{
	if (DockHost.IsValid()) { Undock(false); }
	while (!DockedHulls.IsEmpty() && Undock(false)) {}
}

bool AVessel::UndockPort(int32 HostPort, bool bPushApart)
{
	const int32 Index = DockedHulls.IndexOfByPredicate([HostPort](const FDockedHull& Entry) { return Entry.Joint.HostPort == HostPort; });
	if (Index == INDEX_NONE) { return false; }
	AVessel* Guest = DockedHulls[Index].Guest.Get();
	if (!Guest)
	{
		DockedHulls.RemoveAt(Index);
		UpdatePhysicsMass();
		return true;
	}
	Guest->FollowDockHost();
	const FCosmBodyHandle Frame = GetVelocityReferenceBody();
	FVector P, V;
	if (bPushApart && !GetBodyRelativeState(Frame, P, V)) { return false; }
	const FVector GuestP = Guest->ManualBodyState.PositionM, GuestV = Guest->ManualBodyState.LinearVelocityMps;
	FCosmDockingPort Port;
	const bool bHasPort = CosmDocking::ReadPort(VesselDefinition, CurrentStage, HostPort, Port);
	const double MassFraction = Guest->GetWetMassKg() / GetWetMassKg();
	Guest->RemoveTickPrerequisiteActor(this);
	Guest->DockHost.Reset();
	Guest->DockedVisualThrottle = 0.0;
	Guest->ForceLedger.Reset();
	Guest->RcsGlow.Reset();
	Guest->ResetManualClockAndInterpolation();
	DockedHulls.RemoveAt(Index);
	UpdatePhysicsMass();
	if (bPushApart)
	{
		const FVector Impulse = (bHasPort ? GetPhysicsAttitude().RotateVector(Port.NormalLocal) : (GuestP - P).GetSafeNormal()) * 0.5;
		SetBodyRelativeState(Frame, P, V - Impulse * MassFraction);
		Guest->SetBodyRelativeState(Frame, GuestP, GuestV + Impulse * (1.0 - MassFraction));
		for (const FDockedHull& Hull : DockedHulls) { if (AVessel* Attached = Hull.Guest.Get()) { Attached->FollowDockHost(); } }
	}
	return true;
}

void AVessel::GatherStackEngineGroups(TArray<FStackEngineGroup>& Out) const
{
	Out.Reset();
	auto AddGroup = [&Out](AVessel* HullOwner, bool bHost, const FVector& Offset, const FQuat& Rot)
	{
		FStackEngineGroup Group;
		Group.HullOwner = HullOwner;
		Group.bHost = bHost;
		Group.OffsetLocalM = Offset;
		Group.RotationLocal = Rot;
		if (!HullOwner)
		{
			Out.Add(Group);
			return;
		}
		Group.MaxThrustN = HullOwner->MaxThrustN;
		Group.IspSec = HullOwner->IspSec;
		Group.FuelKg = HullOwner->GetCurrentStageFuelKg();
		Group.FuelCapacityKg = HullOwner->GetCurrentStageFuelCapacityKg();
		Group.bOperational = HullOwner->CanOperateAfterDamage();
		FVector ForceHost = FVector::ZeroVector;
		if (HullOwner->VesselDefinition && HullOwner->MaxThrustN > 0.0)
		{
			for (const int32 PartIndex : HullOwner->StageEngineIndices)
			{
				if (!HullOwner->VesselDefinition->Parts.IsValidIndex(PartIndex)) { continue; }
				const FCosmVesselPartInstance& Instance = HullOwner->VesselDefinition->Parts[PartIndex];
				const UPartDefinition* Part = Instance.Part;
				if (!Part || Instance.Stage != HullOwner->CurrentStage || Part->Engine.MaxThrustN <= 0.0) { continue; }
				const FVector MountM = HullOwner->GetEnginePivotLocalM(PartIndex);
				const FVector DirLocal = HullOwner->ComputeEngineThrustDirectionLocal(
					FMath::DegreesToRadians(Part->Engine.GimbalRangeDeg), MountM);
				const FVector ForceOwner = DirLocal * Part->Engine.MaxThrustN;
				ForceHost += bHost ? ForceOwner : Rot.RotateVector(ForceOwner);
			}
		}
		Group.ForceFullLocalN = ForceHost;
		Out.Add(Group);
	};
	AddGroup(const_cast<AVessel*>(this), true, FVector::ZeroVector, FQuat::Identity);
	for (const FDockedHull& Hull : DockedHulls)
	{
		AddGroup(Hull.Guest.Get(), false, Hull.Joint.GuestOffsetLocalM, Hull.Joint.GuestRotationLocal);
	}
}

void AVessel::ComputeStackEngineWeights(const TArray<FStackEngineGroup>& Groups,
	ECosmEngineControlMode Mode, TArray<double>& OutWeights)
{
	OutWeights.SetNumZeroed(Groups.Num());
	if (Groups.Num() <= 1)
	{
		if (Groups.Num() == 1 && Groups[0].bOperational) { OutWeights[0] = 1.0; }
		return;
	}
	if (Mode == ECosmEngineControlMode::Manual)
	{
		for (int32 Index = 0; Index < Groups.Num(); ++Index)
		{
			const FStackEngineGroup& G = Groups[Index];
			const bool bEnabled = G.HullOwner && G.HullOwner->IsHullEngineEnabled();
			OutWeights[Index] = bEnabled && G.bOperational ? 1.0 : 0.0;
		}
		return;
	}
	// Auto: prefer every group whose thrust adds along the stack's forward +Z
	// axis. Groups pointing against it are skipped so a nose-to-nose pair does
	// not cancel itself. If no group points forward, fall back to the strongest
	// single group so an inverted guest can still drive the stack.
	bool bAnyForward = false;
	for (int32 Index = 0; Index < Groups.Num(); ++Index)
	{
		const FStackEngineGroup& G = Groups[Index];
		const bool bFueled = CosmCheats::bInfiniteFuel || G.FuelKg > 0.0;
		if (!G.bOperational || !bFueled || G.ForceFullLocalN.IsNearlyZero(1.0e-6)) { continue; }
		if ((G.ForceFullLocalN | FVector::UpVector) > 0.05 * G.ForceFullLocalN.Size())
		{
			OutWeights[Index] = 1.0;
			bAnyForward = true;
		}
	}
	if (!bAnyForward)
	{
		int32 Best = INDEX_NONE;
		double BestMag = 0.0;
		for (int32 Index = 0; Index < Groups.Num(); ++Index)
		{
			const FStackEngineGroup& G = Groups[Index];
			const bool bFueled = CosmCheats::bInfiniteFuel || G.FuelKg > 0.0;
			if (!G.bOperational || !bFueled) { continue; }
			const double Mag = G.ForceFullLocalN.Size();
			if (Mag > BestMag * 1.0001)
			{
				BestMag = Mag;
				Best = Index;
			}
		}
		if (Best != INDEX_NONE) { OutWeights[Best] = 1.0; }
	}
}

TArray<FCosmEngineGroupSummary> AVessel::GetEngineGroupSummaries() const
{
	TArray<FStackEngineGroup> Groups;
	GatherStackEngineGroups(Groups);
	TArray<double> Weights;
	ComputeStackEngineWeights(Groups, EngineControlMode, Weights);
	TArray<FCosmEngineGroupSummary> Out;
	Out.Reserve(Groups.Num());
	for (int32 Index = 0; Index < Groups.Num(); ++Index)
	{
		const FStackEngineGroup& G = Groups[Index];
		FCosmEngineGroupSummary Summary;
		Summary.Hull = G.HullOwner;
		Summary.bHost = G.bHost;
		Summary.bOperational = G.bOperational;
		Summary.bManualEnabled = G.HullOwner ? G.HullOwner->IsHullEngineEnabled() : false;
		Summary.bFueled = CosmCheats::bInfiniteFuel || G.FuelKg > 0.0;
		Summary.AvailableFuelKg = G.FuelKg;
		Summary.FuelCapacityKg = G.FuelCapacityKg;
		Summary.MaxThrustN = G.MaxThrustN;
		Summary.IspSec = G.IspSec;
		Summary.Weight = Weights.IsValidIndex(Index) ? Weights[Index] : 0.0;
		if (Summary.bOperational && Summary.bFueled)
		{
			Summary.ForceLocalN = G.ForceFullLocalN * Summary.Weight;
		}
		Out.Add(Summary);
	}
	return Out;
}

FVector AVessel::GetStackThrustLocalN() const
{
	FVector Total = FVector::ZeroVector;
	for (const FCosmEngineGroupSummary& Group : GetEngineGroupSummaries())
	{
		Total += Group.ForceLocalN;
	}
	return Total;
}

FVector AVessel::GetStackThrustAxisLocal() const
{
	const FVector Thrust = GetStackThrustLocalN();
	return Thrust.SizeSquared() > 1.0e-6 ? Thrust.GetSafeNormal() : FVector::UpVector;
}

double AVessel::GetStackDeltaVMps() const
{
	TArray<FStackEngineGroup> Groups;
	GatherStackEngineGroups(Groups);
	TArray<double> Weights;
	ComputeStackEngineWeights(Groups, EngineControlMode, Weights);
	constexpr double Gravity0 = 9.80665;
	FVector NetForce = FVector::ZeroVector;
	double MassFlowKgPerSec = 0.0;
	double UsableFuelKg = 0.0;
	for (int32 Index = 0; Index < Groups.Num(); ++Index)
	{
		const FStackEngineGroup& G = Groups[Index];
		const double Weight = Weights.IsValidIndex(Index) ? Weights[Index] : 0.0;
		const bool bFueled = CosmCheats::bInfiniteFuel || G.FuelKg > 0.0;
		if (!G.bOperational || !bFueled || Weight <= 0.0) { continue; }
		NetForce += G.ForceFullLocalN * Weight;
		MassFlowKgPerSec += Weight * G.MaxThrustN / (FMath::Max(G.IspSec, 1.0) * Gravity0);
		UsableFuelKg += G.FuelKg;
	}
	// In automatic fuel-transfer mode every docked hull can feed the firing
	// engines, so the whole current-stage pool is usable.
	if (bAutoTransferFuel && !DockedHulls.IsEmpty())
	{
		UsableFuelKg = GetCurrentStageFuelKg();
		for (const FDockedHull& Hull : DockedHulls)
		{
			if (const AVessel* Guest = Hull.Guest.Get()) { UsableFuelKg += Guest->GetCurrentStageFuelKg(); }
		}
	}
	const double NetThrustN = NetForce.Size();
	if (MassFlowKgPerSec <= 0.0 || NetThrustN <= 0.0 || UsableFuelKg <= 0.0) { return 0.0; }
	const double EffectiveIsp = NetThrustN / (Gravity0 * MassFlowKgPerSec);
	const double WetKg = FMath::Max(GetWetMassKg(), 1.0);
	const double FinalKg = FMath::Max(WetKg - UsableFuelKg, 1.0);
	return EffectiveIsp * Gravity0 * FMath::Loge(WetKg / FinalKg);
}

void AVessel::ComputeStackEngineThrust(double SimDt, double InThrottle, const FCosmBodyInfo& Info, double AltM,
	const FCosmAirSample& Air, const FVector& AirRelativeVelMps, const FVector& CenterLocalM,
	FStackEngineStepResult& Out, TArray<FVector>* OutChaosMountPointsLocalM, TArray<FVector>* OutChaosForcesLocalN)
{
	Out = FStackEngineStepResult();
	TArray<FStackEngineGroup> Groups;
	GatherStackEngineGroups(Groups);
	TArray<double> Weights;
	ComputeStackEngineWeights(Groups, EngineControlMode, Weights);
	for (const FDockedHull& Hull : DockedHulls)
	{
		if (AVessel* Guest = Hull.Guest.Get())
		{
			Guest->ForceLedger.Reset();
			Guest->DockedVisualThrottle = 0.0;
		}
	}
	constexpr double Gravity0 = 9.80665;
	const double ThrottleClamped = FMath::Clamp(InThrottle, 0.0, 1.0);
	bool bBurnedHost = false;
	TArray<AVessel*> BurnedGuests;
	for (int32 GroupIndex = 0; GroupIndex < Groups.Num(); ++GroupIndex)
	{
		const FStackEngineGroup& G = Groups[GroupIndex];
		AVessel* HullOwner = G.HullOwner;
		const double Weight = Weights.IsValidIndex(GroupIndex) ? Weights[GroupIndex] : 0.0;
		if (!HullOwner || Weight <= 0.0 || ThrottleClamped <= 0.0 || SimDt <= 0.0) { continue; }
		const bool bFueled = CosmCheats::bInfiniteFuel || HullOwner->GetCurrentStageFuelKg() > 0.0;
		if (!bFueled || HullOwner->MaxThrustN <= 0.0 || !HullOwner->CanOperateAfterDamage()) { continue; }
		const double ThrustScale = HullOwner->StageThrustScale(Info, AltM, Air, AirRelativeVelMps);
		const double RequestedThrustN = HullOwner->MaxThrustN * ThrottleClamped * Weight * ThrustScale;
		const double RequestedBurnKg = RequestedThrustN / (FMath::Max(HullOwner->IspSec, 1.0) * Gravity0) * SimDt;
		if (RequestedBurnKg <= 0.0) { continue; }
		const double CurrentFuel = HullOwner->GetCurrentStageFuelKg();
		const double BurnKg = CosmCheats::bInfiniteFuel ? RequestedBurnKg : FMath::Min(RequestedBurnKg, CurrentFuel);
		const double ActualThrustN = RequestedThrustN * (BurnKg / RequestedBurnKg);
		if (ActualThrustN <= 0.0) { continue; }
		if (!G.bHost) { HullOwner->DockedVisualThrottle = FMath::Max(HullOwner->DockedVisualThrottle, ThrottleClamped * Weight); }
		const double FlowKgPerSec = CosmCheats::bInfiniteFuel
			? 0.0 : BurnKg / FMath::Max(SimDt, UE_DOUBLE_SMALL_NUMBER);
		FVector GroupForceHost = FVector::ZeroVector;
		FVector GroupTorqueHost = FVector::ZeroVector;
		bool bAnyEnginePart = false;
		if (HullOwner->VesselDefinition && HullOwner->MaxThrustN > 0.0)
		{
			for (const int32 PartIndex : HullOwner->StageEngineIndices)
			{
				if (!HullOwner->VesselDefinition->Parts.IsValidIndex(PartIndex)) { continue; }
				const FCosmVesselPartInstance& Instance = HullOwner->VesselDefinition->Parts[PartIndex];
				const UPartDefinition* Part = Instance.Part;
				if (!Part || Instance.Stage != HullOwner->CurrentStage || Part->Engine.MaxThrustN <= 0.0) { continue; }
				bAnyEnginePart = true;
				const double PartShare = Part->Engine.MaxThrustN / HullOwner->MaxThrustN;
				const double PartThrustN = ActualThrustN * PartShare;
				const FVector MountLocal = HullOwner->GetEnginePivotLocalM(PartIndex);
				const FVector DirLocal = HullOwner->ComputeEngineThrustDirectionLocal(
					FMath::DegreesToRadians(Part->Engine.GimbalRangeDeg), MountLocal);
				const FVector ForceOwner = DirLocal * PartThrustN;
				const FVector MountHost = G.OffsetLocalM + G.RotationLocal.RotateVector(MountLocal);
				const FVector ForceHost = G.bHost ? ForceOwner : G.RotationLocal.RotateVector(ForceOwner);
				GroupForceHost += ForceHost;
				GroupTorqueHost += FVector::CrossProduct(MountHost - CenterLocalM, ForceHost);
				if (G.bHost)
				{
					RecordStepForce(PartIndex, CosmStructure::ECosmLoadSource::Engine, MountLocal,
						ForceOwner, FlowKgPerSec * PartShare);
					Out.HostThrustN += PartThrustN;
					LastHostEngineThrustN = Out.HostThrustN;
				}
				else
				{
					HullOwner->RecordStepForce(PartIndex, CosmStructure::ECosmLoadSource::Engine, MountLocal,
						ForceOwner, FlowKgPerSec * PartShare);
				}
				if (OutChaosMountPointsLocalM && OutChaosForcesLocalN)
				{
					OutChaosMountPointsLocalM->Add(MountHost);
					OutChaosForcesLocalN->Add(ForceHost);
				}
			}
		}
		if (!bAnyEnginePart)
		{
			const FVector ForceOwner = FVector::UpVector * ActualThrustN;
			const FVector MountLocal = HullOwner->StageThrustCenterLocalM;
			const FVector MountHost = G.OffsetLocalM + G.RotationLocal.RotateVector(MountLocal);
			const FVector ForceHost = G.bHost ? ForceOwner : G.RotationLocal.RotateVector(ForceOwner);
			GroupForceHost += ForceHost;
			GroupTorqueHost += FVector::CrossProduct(MountHost - CenterLocalM, ForceHost);
			if (G.bHost) { Out.HostThrustN += ActualThrustN; LastHostEngineThrustN = Out.HostThrustN; }
			if (OutChaosMountPointsLocalM && OutChaosForcesLocalN)
			{
				OutChaosMountPointsLocalM->Add(MountHost);
				OutChaosForcesLocalN->Add(ForceHost);
			}
		}
		Out.ForceLocalN += GroupForceHost;
		Out.TorqueLocalNm += GroupTorqueHost;
		if (!G.bHost && (!GroupForceHost.IsNearlyZero() || !GroupTorqueHost.IsNearlyZero()))
		{
			// One hull-level row carries the guest engine resultant into the
			// host force ledger; guest-local rows above only drive its visuals.
			ForceLedger.Add(INDEX_NONE, FGuid(), CosmStructure::ECosmLoadSource::Engine, CenterLocalM,
				GroupForceHost, GroupTorqueHost, 0.0, CenterOfMassLocalM, FlowKgPerSec);
		}
		if (!CosmCheats::bInfiniteFuel)
		{
			HullOwner->StageFuelKg[HullOwner->CurrentStage] = FMath::Max(CurrentFuel - BurnKg, 0.0);
			HullOwner->FuelKg = HullOwner->GetTotalActiveFuelKg();
			if (G.bHost) { bBurnedHost = true; }
			else if (!BurnedGuests.Contains(HullOwner)) { BurnedGuests.Add(HullOwner); }
		}
	}
	for (AVessel* Guest : BurnedGuests) { Guest->UpdatePhysicsMass(); }
	if (bBurnedHost || !BurnedGuests.IsEmpty()) { UpdatePhysicsMass(); }
	Out.NetThrustN = Out.ForceLocalN.Size();
	// Can any selected group still produce thrust after this step?
	for (int32 GroupIndex = 0; GroupIndex < Groups.Num(); ++GroupIndex)
	{
		const FStackEngineGroup& G = Groups[GroupIndex];
		const double Weight = Weights.IsValidIndex(GroupIndex) ? Weights[GroupIndex] : 0.0;
		if (!G.HullOwner || Weight <= 0.0 || !G.bOperational || G.MaxThrustN <= 0.0) { continue; }
		if (CosmCheats::bInfiniteFuel || G.HullOwner->GetCurrentStageFuelKg() > 0.0)
		{
			Out.bAnyCapability = true;
			break;
		}
	}
}

void AVessel::SettleDockedResourceTransfer()
{
	if (DockedHulls.IsEmpty() || (!bAutoTransferFuel && !bAutoTransferPower)) { return; }
	if (bAutoTransferFuel)
	{
		for (const FDockedHull& Hull : DockedHulls)
		{
			AVessel* Guest = Hull.Guest.Get();
			if (!Guest) { continue; }
			const double HostCapacity = GetCurrentStageFuelCapacityKg();
			const double GuestCapacity = Guest->GetCurrentStageFuelCapacityKg();
			if (HostCapacity <= 0.0 || GuestCapacity <= 0.0) { continue; }
			const double HostFill = GetCurrentStageFuelKg() / HostCapacity;
			const double GuestFill = Guest->GetCurrentStageFuelKg() / GuestCapacity;
			const double Diff = GuestFill - HostFill;
			if (FMath::Abs(Diff) <= 1.0e-5) { continue; }
			const double Amount = Diff / (1.0 / GuestCapacity + 1.0 / HostCapacity);
			if (Amount > 0.0)
			{
				Guest->TransferFuelTo(*this, Guest->CurrentStage, CurrentStage, Amount);
			}
			else
			{
				TransferFuelTo(*Guest, CurrentStage, Guest->CurrentStage, -Amount);
			}
		}
	}
	if (bAutoTransferPower)
	{
		for (const FDockedHull& Hull : DockedHulls)
		{
			AVessel* Guest = Hull.Guest.Get();
			if (!Guest) { continue; }
			const double HostCapacity = GetChargeCapacityEC();
			const double GuestCapacity = Guest->GetChargeCapacityEC();
			if (HostCapacity <= 0.0 || GuestCapacity <= 0.0) { continue; }
			const double HostFill = GetChargeEC() / HostCapacity;
			const double GuestFill = Guest->GetChargeEC() / GuestCapacity;
			const double Diff = GuestFill - HostFill;
			if (FMath::Abs(Diff) <= 1.0e-5) { continue; }
			const double Amount = Diff / (1.0 / GuestCapacity + 1.0 / HostCapacity);
			if (Amount > 0.0)
			{
				Guest->TransferChargeTo(*this, Amount);
			}
			else
			{
				TransferChargeTo(*Guest, -Amount);
			}
		}
	}
}

void AVessel::EndPlay(const EEndPlayReason::Type Reason)
{
	ClearWarpBoundaryEvent();
	if (IsDocked() && Reason == EEndPlayReason::Destroyed) { UndockAll(); }
	Super::EndPlay(Reason);
}
