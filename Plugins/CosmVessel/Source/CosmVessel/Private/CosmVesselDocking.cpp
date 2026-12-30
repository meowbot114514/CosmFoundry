#include "CosmVesselActor.h"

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

void AVessel::EndPlay(const EEndPlayReason::Type Reason)
{
	ClearWarpBoundaryEvent();
	if (IsDocked() && Reason == EEndPlayReason::Destroyed) { UndockAll(); }
	Super::EndPlay(Reason);
}
