#include "CosmVesselActor.h"

#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "Engine/World.h"

bool CosmDocking::ReadPort(const UVesselDefinition* Design, int32 FirstStage, int32 PartIndex, FCosmDockingPort& Out)
{
	if (!Design || !Design->Parts.IsValidIndex(PartIndex)) { return false; }
	const FCosmVesselPartInstance& Mount = Design->Parts[PartIndex];
	const UPartDefinition* Part = Mount.Part;
	if (!Part || Mount.Stage < FirstStage || Part->DockingSize.IsNone() || !Part->DockingNormal.IsNormalized()) { return false; }
	const FQuat Q = Mount.RelTransform.GetRotation();
	const FVector Stretch = Mount.RelTransform.GetScale3D() / Part->MeshScaleM.GetAbs().ComponentMax(FVector(0.001));
	Out = {PartIndex, Part->DockingSize, Mount.RelTransform.GetLocation() / 100.0 + Q.RotateVector(Part->DockingOffsetM * Stretch),
		Q.RotateVector(Part->DockingNormal)};
	return true;
}

bool CosmDocking::ValidJoint(const FCosmDockingJoint& Joint, const UVesselDefinition* Host, int32 HostStage,
	const UVesselDefinition* Guest, int32 GuestStage)
{
	FCosmDockingPort A, B;
	if (!Joint.HostId.IsValid() || !Joint.GuestId.IsValid() || Joint.HostId == Joint.GuestId || Joint.GuestOffsetLocalM.ContainsNaN()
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
		if (CosmDocking::ReadPort(VesselDefinition, CurrentStage, I, Port)) { Out.Add(Port); }
	}
}

double AVessel::GetWetMassKg() const
{
	const AVessel* Guest = DockGuest.Get();
	return FMath::Max(1.0, DryMassKg + FuelKg + (Guest ? Guest->DryMassKg + Guest->FuelKg : 0.0));
}

void AVessel::IncludeDockedMass(FCosmMassDistribution& Wet) const
{
	const AVessel* Guest = DockGuest.Get();
	if (!Guest || !DockingJoint) { return; }
	const FQuat& Q = DockingJoint->GuestRotationLocal;
	const FVector X = Q.GetAxisX(), Y = Q.GetAxisY(), Z = Q.GetAxisZ();
	const FVector I = Guest->InertiaDiagonalLocalKgM2;
	Wet.Add(Guest->GetWetMassKg(), DockingJoint->GuestOffsetLocalM + Q.RotateVector(Guest->CenterOfMassLocalM),
		X * X * I.X + Y * Y * I.Y + Z * Z * I.Z);
}

bool AVessel::TryDock(AVessel& Guest, int32 HostPort, int32 GuestPort, FString& Error)
{
	const FCosmBodyHandle Frame = GetVelocityReferenceBody();
	FVector P, V, GuestP, GuestV;
	const double Epoch = GetStateUniverseTimeSec();
	if (&Guest == this || IsDocked() || Guest.IsDocked() || Guest.GetVelocityReferenceBody() != Frame
		|| !GetBodyRelativeState(Frame, P, V) || !Guest.SampleFlightState(Frame, Epoch, GuestP, GuestV))
	{
		Error = TEXT("Two free vessels in the same reference frame are required");
		return false;
	}
	FCosmDockingJoint Joint;
	Joint.HostId = GetPersistentId();
	Joint.GuestId = Guest.GetPersistentId();
	Joint.HostPort = HostPort;
	Joint.GuestPort = GuestPort;
	Joint.GuestOffsetLocalM = GetActorQuat().UnrotateVector(GuestP - P);
	Joint.GuestRotationLocal = GetActorQuat().Inverse() * Guest.GetActorQuat();
	if (!CosmDocking::ValidJoint(Joint, VesselDefinition, CurrentStage, Guest.VesselDefinition, Guest.CurrentStage))
	{
		Error = TEXT("Compatible port faces must be within 0.4 m and aligned within 5°");
		return false;
	}
	FCosmDockingPort A, B;
	CosmDocking::ReadPort(VesselDefinition, CurrentStage, HostPort, A);
	CosmDocking::ReadPort(Guest.VesselDefinition, Guest.CurrentStage, GuestPort, B);
	const FVector Closing = GuestV - V + Guest.GetActorQuat().RotateVector(FVector::CrossProduct(Guest.ManualAngularVelocityLocalRad, B.PositionLocalM))
		- GetActorQuat().RotateVector(FVector::CrossProduct(ManualAngularVelocityLocalRad, A.PositionLocalM));
	if (Closing.SizeSquared() > FMath::Square(0.4)) { Error = TEXT("Port closing speed must be below 0.4 m/s"); return false; }
	const double Fraction = Guest.GetWetMassKg() / (GetWetMassKg() + Guest.GetWetMassKg());
	if (!RestoreDockingJoint(Guest, Joint)) { Error = TEXT("Docking connection unavailable"); return false; }
	SetBodyRelativeState(Frame, P, V + (GuestV - V) * Fraction);
	Guest.FollowDockHost();
	return true;
}

bool AVessel::RestoreDockingJoint(AVessel& Guest, const FCosmDockingJoint& Joint)
{
	if (&Guest == this || IsDocked() || Guest.IsDocked() || Joint.HostId != GetPersistentId() || Joint.GuestId != Guest.GetPersistentId()
		|| !CosmDocking::ValidJoint(Joint, VesselDefinition, CurrentStage, Guest.VesselDefinition, Guest.CurrentStage)) { return false; }
	DockingJoint = Joint;
	DockGuest = &Guest;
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
	if (!Host || !Host->DockingJoint) { return; }
	const auto& Joint = *Host->DockingJoint;
	const FQuat Q = Host->GetActorQuat();
	const FVector Offset = Q.RotateVector(Joint.GuestOffsetLocalM);
	ManualBody = SoiBody = Host->GetVelocityReferenceBody();
	FVector P, V;
	if (!Host->GetBodyRelativeState(ManualBody, P, V)) { return; }
	const double Dt = Host->GetStateUniverseTimeSec() - LastStateUniverseTimeSec;
	const FVector OldOffset = GetActorQuat().RotateVector(Joint.GuestRotationLocal.UnrotateVector(Joint.GuestOffsetLocalM));
	ManualRelVelMps = UniVelMps = V + (Dt > 1.e-5 ? (Offset - OldOffset) / Dt : FVector::CrossProduct(Q.RotateVector(Host->ManualAngularVelocityLocalRad), Offset));
	ManualRelPosM = P + Offset;
	UniPosM = Host->GetUniversePosMeters() + Offset;
	ManualAngularVelocityLocalRad = Joint.GuestRotationLocal.UnrotateVector(Host->ManualAngularVelocityLocalRad);
	LastStateUniverseTimeSec = Host->GetStateUniverseTimeSec();
	bOnRails = bLandedSleep = false;
	if (GetRootComponent()) { SetActorLocationAndRotation(GetWorld()->GetSubsystem<UCosmOriginSubsystem>()->ToWorldCm(UniPosM), Q * Joint.GuestRotationLocal); }
}

bool AVessel::Undock(bool bPushApart)
{
	if (DockHost.IsValid()) { return DockHost->Undock(bPushApart); }
	AVessel* Guest = DockGuest.Get();
	if (!DockingJoint) { return false; }
	if (!Guest)
	{
		DockGuest.Reset();
		DockingJoint.Reset();
		UpdatePhysicsMass();
		return true;
	}
	Guest->FollowDockHost();
	const FCosmBodyHandle Frame = GetVelocityReferenceBody();
	FVector P, V;
	if (!GetBodyRelativeState(Frame, P, V)) { return false; }
	const FVector GuestP = Guest->ManualRelPosM, GuestV = Guest->ManualRelVelMps;
	FCosmDockingPort Port;
	const bool bHasPort = CosmDocking::ReadPort(VesselDefinition, CurrentStage, DockingJoint->HostPort, Port);
	const double MassFraction = Guest->GetWetMassKg() / GetWetMassKg();
	Guest->RemoveTickPrerequisiteActor(this);
	Guest->DockHost.Reset();
	DockGuest.Reset();
	DockingJoint.Reset();
	UpdatePhysicsMass();
	if (bPushApart)
	{
		const FVector Impulse = (bHasPort ? GetActorQuat().RotateVector(Port.NormalLocal) : (GuestP - P).GetSafeNormal()) * 0.5;
		SetBodyRelativeState(Frame, P, V - Impulse * MassFraction);
		Guest->SetBodyRelativeState(Frame, GuestP, GuestV + Impulse * (1.0 - MassFraction));
	}
	return true;
}

void AVessel::EndPlay(const EEndPlayReason::Type Reason)
{
	if (IsDocked() && Reason == EEndPlayReason::Destroyed) { Undock(false); }
	Super::EndPlay(Reason);
}
