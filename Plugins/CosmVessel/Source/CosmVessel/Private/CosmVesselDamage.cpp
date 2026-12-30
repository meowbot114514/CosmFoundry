#include "CosmVesselActor.h"

#include "CosmDebris.h"
#include "CosmFairing.h"
#include "CosmOrbitSubsystem.h"
#include "CosmVesselAssembler.h"
#include "CosmVesselVisuals.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace
{
	/** S27: 1 = damage time window / impulse damage; 0 = legacy per-step instant failure. */
	TAutoConsoleVariable<int32> CVarRigidBodyDamageWindow(
		TEXT("cosm.RigidBody.DamageWindow"), 1,
		TEXT("Use the S27 joint damage time window and impulse damage model (1) or legacy per-step overload failure (0)."),
		ECVF_Default);
}

bool AVessel::UseDamageWindow() const
{
	return CVarRigidBodyDamageWindow.GetValueOnGameThread() != 0;
}

void AVessel::EnsureJointDamageTopology()
{
	const int32 Count = StructureGraph.IsValid() ? StructureGraph.Joints.Num() : 0;
	uint32 Hash = 2166136261u;
	auto Mix = [&Hash](uint32 Value)
	{
		Hash ^= Value;
		Hash *= 16777619u;
	};
	for (const CosmStructure::FCosmJoint& Joint : StructureGraph.Joints)
	{
		Mix(static_cast<uint32>(Joint.ParentIndex + 1));
		Mix(static_cast<uint32>(Joint.ChildIndex + 1));
		Mix(Joint.bBrace ? 1u : 0u);
		Mix(static_cast<uint32>(Joint.Type));
	}
	Mix(bStrutsEnabled ? 1u : 0u);
	Mix(static_cast<uint32>(CurrentStage + 1));
	if (Hash != JointDamageTopologyHash || JointDamageTracker.Num() != Count
		|| JointDamageCapacities.Num() != Count)
	{
		JointDamageTopologyHash = Hash;
		JointDamageTracker.Reset();
		JointDamageTracker.SetJointCount(Count);
		LastJointDamageStep = {};
		BuildJointCapacityByEdge(JointDamageCapacities);
	}
}

void AVessel::BuildJointCapacityByEdge(TArray<CosmStructure::FCosmJointCapacity>& OutCapacities) const
{
	OutCapacities.Reset();
	if (!VesselDefinition || !StructureGraph.IsValid())
	{
		return;
	}
	const int32 Count = StructureGraph.Joints.Num();
	OutCapacities.SetNum(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const CosmStructure::FCosmJoint& Joint = StructureGraph.Joints[Index];
		double Fallback = 0.0;
		if (VesselDefinition->Parts.IsValidIndex(Joint.ChildIndex))
		{
			const FCosmVesselPartInstance& Mount = VesselDefinition->Parts[Joint.ChildIndex];
			if (Mount.Part && Mount.Stage >= CurrentStage)
			{
				Fallback = CosmStructure::PartJointStrengthN(Mount);
			}
		}
		CosmStructure::FCosmJoint Scaled = Joint;
		double BaseStrength = Scaled.StrengthN > 0.0 ? Scaled.StrengthN : Fallback;
		// VAB strut reinforcement stays a caller-side capacity scale; joint
		// StrengthN itself is not rewritten.
		if (bStrutsEnabled)
		{
			BaseStrength *= 2.6;
		}
		Scaled.StrengthN = BaseStrength;
		OutCapacities[Index] = CosmStructure::JointCapacityForEdge(Scaled, 1.0, BaseStrength);
	}
}

double AVessel::GetJointDamage(int32 EdgeIndex) const
{
	return JointDamageTracker.GetDamage(EdgeIndex);
}

double AVessel::GetJointDamageEnvelope(int32 EdgeIndex) const
{
	return JointDamageTracker.GetEnvelope(EdgeIndex);
}

bool AVessel::IsJointDamageFailed(int32 EdgeIndex) const
{
	return JointDamageTracker.IsFailed(EdgeIndex);
}

int32 AVessel::GetDamagedJointCount() const
{
	int32 Count = 0;
	for (const CosmDamage::FCosmJointDamageState& State : JointDamageTracker.CaptureStates())
	{
		if (State.Damage > 0.0)
		{
			++Count;
		}
	}
	return Count;
}

TArray<CosmDamage::FCosmJointDamageState> AVessel::CaptureJointDamageState() const
{
	return JointDamageTracker.CaptureStates();
}

bool AVessel::RestoreJointDamageState(const TArray<CosmDamage::FCosmJointDamageState>& States)
{
	EnsureJointDamageTopology();
	if (!JointDamageTracker.RestoreStates(States))
	{
		return false;
	}
	LastJointDamageStep = {};
	return true;
}

TArray<double> AVessel::CaptureJointDamageArray() const
{
	TArray<double> Out;
	const TArray<CosmDamage::FCosmJointDamageState> States = JointDamageTracker.CaptureStates();
	Out.Reserve(States.Num());
	for (const CosmDamage::FCosmJointDamageState& State : States)
	{
		Out.Add(State.Damage);
	}
	return Out;
}

TArray<double> AVessel::CaptureJointDamageEnvelopeArray() const
{
	TArray<double> Out;
	const TArray<CosmDamage::FCosmJointDamageState> States = JointDamageTracker.CaptureStates();
	Out.Reserve(States.Num());
	for (const CosmDamage::FCosmJointDamageState& State : States)
	{
		Out.Add(State.Envelope);
	}
	return Out;
}

bool AVessel::RestoreJointDamageArrays(const TArray<double>& Damage, const TArray<double>& Envelope)
{
	EnsureJointDamageTopology();
	const int32 Count = JointDamageTracker.Num();
	auto ClearToCount = [this, Count]()
	{
		JointDamageTracker.Reset();
		JointDamageTracker.SetJointCount(Count);
		LastJointDamageStep = {};
	};
	if (Count == 0 || Damage.Num() != Count || Envelope.Num() != Count)
	{
		ClearToCount();
		return false;
	}
	TArray<CosmDamage::FCosmJointDamageState> States;
	States.SetNum(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		CosmDamage::FCosmJointDamageState& State = States[Index];
		State.Damage = FMath::Clamp(Damage[Index], 0.0, 1.0);
		State.Envelope = FMath::Max(Envelope[Index], 0.0);
		State.LastUtilization = State.Envelope;
		State.bFailed = State.Damage >= 1.0 - 1.0e-12;
		if (!FMath::IsFinite(Damage[Index]) || !FMath::IsFinite(Envelope[Index])
			|| Damage[Index] < 0.0 || Damage[Index] > 1.0 || Envelope[Index] < 0.0
			|| !CosmDamage::FCosmDamageTracker::IsValidState(State))
		{
			ClearToCount();
			return false;
		}
	}
	if (!JointDamageTracker.RestoreStates(States))
	{
		ClearToCount();
		return false;
	}
	LastJointDamageStep = {};
	return true;
}

bool AVessel::UpdateJointDamage(bool bImpulse, double DtSec, const TArray<CosmStructure::FCosmEdgeLoad>& EdgeLoads,
	TArray<int32>& OutFailedEdges)
{
	OutFailedEdges.Reset();
	EnsureJointDamageTopology();
	if (JointDamageCapacities.Num() != StructureGraph.Joints.Num())
	{
		BuildJointCapacityByEdge(JointDamageCapacities);
	}
	LastJointDamageStep = JointDamageTracker.Update(DtSec, EdgeLoads, JointDamageCapacities, bImpulse);
	OutFailedEdges = LastJointDamageStep.NewlyFailedJoints;
	return !OutFailedEdges.IsEmpty();
}

void AVessel::ApplyContactDamage(const FVector& IncomingMps)
{
	const double SpeedMps = IncomingMps.Size();
	if (SpeedMps <= CrashToleranceMps) { return; }
	LastSplitError.Reset();
	ImpactSpeedMps = SpeedMps;
	PendingImpactFeedback = IncomingMps;
	bImpactDamage = true;
	bStructuralFailure = true;
	// A crash does not erase the hull: the parts that survived decide what it can still
	// do. Thrust and RCS are cut either way (they are what just failed), but a hull with
	// a command module keeps its automation instead of being switched off wholesale.
	const CosmStructure::FCosmSurvivorCapabilities Caps = VesselDefinition
		? CosmStructure::EvaluateSurvivorCapabilities(VesselDefinition->Parts, CurrentStage)
		: CosmStructure::FCosmSurvivorCapabilities();
	CutThrottle();
	StopRcs();
	if (!CanOperateAfterDamage())
	{
		SetAutomationCommand({});
	}
	UE_LOG(LogTemp, Display,
		TEXT("CosmImpact: before fracture command=%d engine=%d rcs=%d power=%d automationCleared=%d"),
		Caps.CommandParts, Caps.EngineParts, Caps.RcsParts, Caps.BatteryParts,
		CanOperateAfterDamage() ? 0 : 1);
	if (GEngine && IsPlayerControlled())
	{
		// Fixed key: repeated warnings replace the previous line on the HUD
		// instead of stacking hundreds of red copies.
		constexpr uint64 ImpactMessageKey = 0x434F534D494D5041ULL;
		GEngine->AddOnScreenDebugMessage(ImpactMessageKey, 8.0f, FColor::Red,
			FString::Printf(TEXT("IMPACT %.1f m/s exceeded %.1f m/s | Inspect surviving systems"), SpeedMps, CrashToleranceMps));
	}
}

void AVessel::DumpSurvivorState(const TCHAR* Context) const
{
	int32 PartCount = VesselDefinition ? VesselDefinition->Parts.Num() : 0;
	int32 ActiveParts = 0;
	double ActiveDryKg = 0.0;
	if (VesselDefinition)
	{
		for (const FCosmVesselPartInstance& Instance : VesselDefinition->Parts)
		{
			if (!Instance.Part || Instance.Stage < CurrentStage) { continue; }
			++ActiveParts;
			ActiveDryKg += Instance.Part->Physics.DryMassKg;
		}
	}
	TArray<double> PartMassKg;
	GetPartMassKg(PartMassKg);
	double SumPartKg = 0.0;
	for (const double Kg : PartMassKg) { SumPartKg += Kg; }

	const double GravityMps2 = 9.80665;
	const FVector AccelLocal = FVector(0.0, 0.0, LastAppliedThrustN / FMath::Max(GetWetMassKg(), 1.0));

	const CosmStructure::FCosmSurvivorCapabilities Caps = VesselDefinition
		? CosmStructure::EvaluateSurvivorCapabilities(VesselDefinition->Parts, CurrentStage)
		: CosmStructure::FCosmSurvivorCapabilities();
	UE_LOG(LogTemp, Display,
		TEXT("CosmSurvivorCaps %s command=%d engine=%d tank=%d rcs=%d power=%d canFly=%d canSteer=%d"),
		Context ? Context : TEXT("-"), Caps.CommandParts, Caps.EngineParts, Caps.TankParts,
		Caps.RcsParts, Caps.BatteryParts, CanOperateAfterDamage() ? 1 : 0, CanSteerAfterDamage() ? 1 : 0);
	UE_LOG(LogTemp, Display,
		TEXT("CosmSurvivor %s parts=%d(active %d) joints=%d graphParts=%d mass wet=%.1f sumParts=%.1f dry=%.1f thrust=%.0f aero=%d legs=%d fuel=%.1f stage=%d rails=%d manual=%d sleep=%d landed=%d vel=%.1f accelLocal=(%.2f,%.2f,%.2f) g=%.2f"),
		Context ? Context : TEXT("-"),
		PartCount, ActiveParts,
		StructureGraph.Joints.Num(), StructureGraph.NumParts(),
		GetWetMassKg(), SumPartKg, ActiveDryKg, MaxThrustN,
		AeroParts.Num(), LegTipLocalM.Num(), GetTotalActiveFuelKg(), CurrentStage,
		IsOnRails() ? 1 : 0, IsManualControlOverride() ? 1 : 0,
		bLandedSleep ? 1 : 0, 0,
		ManualBodyState.LinearVelocityMps.Size(), AccelLocal.X, AccelLocal.Y, AccelLocal.Z, GravityMps2);
}
void AVessel::ComputeSectionLoadsInternal(bool bImpact, const FVector& ImpactAccelLocalMps2,
	TArray<CosmStructure::FCosmSectionLoad>& OutLoads,
	TArray<CosmStructure::FCosmEdgeLoad>* OutEdgeLoads) const
{
	OutLoads.Reset();
	if (OutEdgeLoads)
	{
		OutEdgeLoads->Reset();
	}
	if (!VesselDefinition || !StructureGraph.IsValid())
	{
		return;
	}
	const int32 Num = VesselDefinition->Parts.Num();
	if (Num <= 0)
	{
		return;
	}
	TArray<double> MassKg;
	GetPartMassKg(MassKg);
	if (MassKg.Num() != Num)
	{
		return;
	}

	TArray<FVector> Center;
	TArray<FVector> External;
	TArray<FVector> ExternalTorque;
	TArray<int32> Parent;
	TArray<FVector> Joint;
	TArray<FVector> Axis;
	TArray<FVector> Accel;
	Center.SetNum(Num);
	External.SetNum(Num);
	ExternalTorque.SetNum(Num);
	Parent.SetNum(Num);
	Joint.SetNum(Num);
	Axis.SetNum(Num);
	Accel.SetNum(Num);
	for (int32 I = 0; I < Num; ++I)
	{
		const auto& Mount = VesselDefinition->Parts[I];
		Center[I] = Mount.RelTransform.GetLocation() * 0.01;
		if (Mount.Part)
		{
			Center[I] += Mount.RelTransform.GetRotation().RotateVector(Mount.Part->Physics.CenterOfMassM);
		}
		const bool bActive = Mount.Part && Mount.Stage >= CurrentStage;
		if (!bActive)
		{
			MassKg[I] = 0.0;
		}
		External[I] = FVector::ZeroVector;
		ExternalTorque[I] = FVector::ZeroVector;
		Parent[I] = StructureGraph.ParentOf.IsValidIndex(I) ? StructureGraph.ParentOf[I] : INDEX_NONE;
		Joint[I] = Center[I];
		Axis[I] = FVector::UpVector;
		const FVector Arm = Center[I] - StepOriginLocal;
		const FVector Acceleration = bImpact
			? ImpactAccelLocalMps2
			: StepAccelerationLocal;
		Accel[I] = Acceleration + FVector::CrossProduct(StepAlphaLocal, Arm)
			+ FVector::CrossProduct(StepOmegaLocal, FVector::CrossProduct(StepOmegaLocal, Arm));
		if (bActive)
		{
			// The rotational inertia demand is subtracted from the external torque
			// so ComputeSectionLoads returns what the joint must supply beyond it.
			const auto& Physics = Mount.Part->Physics;
			const double MassDelta = MassKg[I] - Physics.DryMassKg;
			const auto Tensor = FCosmInertiaTensor::FromDiagonal(Physics.GetInertiaDiagKgM2()
				+ Physics.GetInertiaPerKgM2() * MassDelta).RotatedBy(Mount.RelTransform.GetRotation());
			ExternalTorque[I] -= Tensor.Multiply(StepAlphaLocal)
				+ FVector::CrossProduct(StepOmegaLocal, Tensor.Multiply(StepOmegaLocal));
		}
	}
	// Parent centres must be filled for every part before a child reads them:
	// a parent can have a higher index than its child in the authored order.
	for (int32 I = 0; I < Num; ++I)
	{
		if (Parent[I] >= 0 && Parent[I] < Num)
		{
			Axis[I] = (Center[Parent[I]] - Center[I]).GetSafeNormal();
			if (Axis[I].IsNearlyZero()) { Axis[I] = FVector::UpVector; }
			Joint[I] = 0.5 * (Center[I] + Center[Parent[I]]);
		}
	}

	if (!bImpact)
	{
		// Part-attributed ledger rows are the external forces. Hull-level rows are
		// skipped here: gravity is distributed per part below, and the aggregate
		// attitude-control couple has no single mount yet.
		for (const CosmStructure::FCosmPartForceRecord& Record : ForceLedger.Rows)
		{
			if (Record.PartIndex < 0 || Record.PartIndex >= Num) { continue; }
			if (Record.Source == CosmStructure::ECosmLoadSource::Gravity
				|| Record.Source == CosmStructure::ECosmLoadSource::Control)
			{
				continue;
			}
			// The integration ledger stays capped. Only the aerodynamic rows
			// in this non-impact structural calculation recover the raw load.
			const FVector Force = Record.Source == CosmStructure::ECosmLoadSource::Aero && LastAero.bLimited
				&& LastAero.AppliedScale > 0.0 ? Record.ForceLocalN / LastAero.AppliedScale : Record.ForceLocalN;
			External[Record.PartIndex] += Force;
			ExternalTorque[Record.PartIndex] += Record.TorqueLocalNm
				+ FVector::CrossProduct(Record.PointLocalM - Center[Record.PartIndex], Force);
		}
		for (int32 I = 0; I < Num; ++I)
		{
			if (MassKg[I] > 0.0)
			{
				External[I] += StepGravityLocal * MassKg[I];
			}
		}
	}

	CosmStructure::FCosmSectionLoadInput Input;
	Input.MassKg = MassKg;
	Input.CenterLocalM = Center;
	Input.ExternalForceN = External;
	Input.ExternalTorqueNm = ExternalTorque;
	Input.ParentIndex = Parent;
	Input.JointPointLocalM = Joint;
	Input.JointAxisLocal = Axis;
	Input.AccelerationMps2 = Accel;
	// Braced assemblies are statically indeterminate: solve the spring network
	// so primary joints and braces share load by rated stiffness. Very large
	// braced hulls fall back to the tree pass to keep the per-step cost bounded.
	const bool bHasBraces = StructureGraph.Joints.ContainsByPredicate(
		[](const CosmStructure::FCosmJoint& Joint) { return Joint.bBrace; });
	if (bHasBraces && Num <= 128)
	{
		TArray<CosmStructure::FCosmEdgeLoad> Edges;
		CosmStructure::ComputeSectionLoadsWithBraces(Input, StructureGraph, Edges);
		if (!Edges.IsEmpty())
		{
			for (const CosmStructure::FCosmEdgeLoad& Edge : Edges)
			{
				if (!Edge.bBrace) { OutLoads.Add(Edge.Load); }
				if (OutEdgeLoads) { OutEdgeLoads->Add(Edge); }
			}
			return;
		}
	}
	CosmStructure::ComputeSectionLoads(Input, OutLoads);
	if (OutEdgeLoads)
	{
		for (const CosmStructure::FCosmSectionLoad& Load : OutLoads)
		{
			CosmStructure::FCosmEdgeLoad Edge;
			Edge.ParentPartIndex = Parent.IsValidIndex(Load.ChildPartIndex) ? Parent[Load.ChildPartIndex] : INDEX_NONE;
			Edge.ChildPartIndex = Load.ChildPartIndex;
			Edge.bBrace = false;
			Edge.Load = Load;
			for (int32 J = 0; J < StructureGraph.Joints.Num(); ++J)
			{
				const CosmStructure::FCosmJoint& Candidate = StructureGraph.Joints[J];
				if (!Candidate.bBrace && Candidate.ChildIndex == Edge.ChildPartIndex
					&& Candidate.ParentIndex == Edge.ParentPartIndex)
				{
					Edge.JointIndex = J;
					break;
				}
			}
			OutEdgeLoads->Add(Edge);
		}
	}
}

bool AVessel::ComputeLedgerSectionLoads(TArray<CosmStructure::FCosmSectionLoad>& OutLoads) const
{
	ComputeSectionLoadsInternal(false, FVector::ZeroVector, OutLoads);
	return VesselDefinition && StructureGraph.IsValid() && VesselDefinition->Parts.Num() > 0;
}

void AVessel::ComputeImpactSectionLoads(const FVector& ImpactAccelLocalMps2,
	TArray<CosmStructure::FCosmSectionLoad>& OutLoads) const
{
	ComputeSectionLoadsInternal(true, ImpactAccelLocalMps2, OutLoads);
}

void AVessel::DumpShadowSectionLoads(const TCHAR* Context) const
{
	if (!VesselDefinition || ForceLedger.Rows.IsEmpty())
	{
		return;
	}
	TArray<CosmStructure::FCosmSectionLoad> NewLoads;
	if (!ComputeLedgerSectionLoads(NewLoads))
	{
		return;
	}
	const int32 Num = VesselDefinition->Parts.Num();
	TArray<double> MassKg;
	GetPartMassKg(MassKg);
	if (MassKg.Num() != Num) { return; }
	for (int32 I = 0; I < Num; ++I)
	{
		if (VesselDefinition->Parts[I].Stage < CurrentStage) { MassKg[I] = 0.0; }
	}

	// The old model, unchanged, for the same joints.
	CosmStructure::FCosmLoadState LegacyState;
	LegacyState.LinearAccelLocalMps2 = FVector(
		0.0, 0.0, LastAppliedThrustN / FMath::Max(GetWetMassKg(), 1.0));
	LegacyState.AngularVelocityLocalRad = ManualBodyState.AngularVelocityLocalRadPerSec;
	LegacyState.AngularAccelLocalRadPerSec2 = FVector(
		LastAttitudeTorqueLocalNm.X / FMath::Max(InertiaDiagonalLocalKgM2.X, 1.0),
		LastAttitudeTorqueLocalNm.Y / FMath::Max(InertiaDiagonalLocalKgM2.Y, 1.0),
		LastAttitudeTorqueLocalNm.Z / FMath::Max(InertiaDiagonalLocalKgM2.Z, 1.0));

	UE_LOG(LogTemp, Display,
		TEXT("CosmShadowLoads %s parts=%d records=%d joints=%d"),
		Context ? Context : TEXT("-"), Num, ForceLedger.Rows.Num(), NewLoads.Num());
	for (const CosmStructure::FCosmSectionLoad& Load : NewLoads)
	{
		if (!VesselDefinition->Parts.IsValidIndex(Load.ChildPartIndex)) { continue; }
		const CosmStructure::FCosmJointLoad Legacy = CosmStructure::ComputeJointLoad(
			StructureGraph, VesselDefinition->Parts, MassKg, Load.ChildPartIndex, LegacyState);
		const double LegacyMagnitudeN = FMath::Sqrt(
			Legacy.AxialN * Legacy.AxialN + Legacy.ShearN * Legacy.ShearN);
		UE_LOG(LogTemp, Display,
			TEXT("CosmShadowLoads joint=%d part=%s new(axial=%.0f shear=%.0f bend=%.0f torsion=%.0f) legacy(axial=%.0f shear=%.0f) ratio=%.2f"),
			Load.ChildPartIndex,
			*VesselDefinition->Parts[Load.ChildPartIndex].Links.InstanceId.ToString(),
			Load.AxialN, Load.ShearN, Load.BendingNm, Load.TorsionNm,
			Legacy.AxialN, Legacy.ShearN,
			NewLoads.Num() > 0 && LegacyMagnitudeN > 1.0
				? FMath::Sqrt(Load.AxialN * Load.AxialN + Load.ShearN * Load.ShearN) / LegacyMagnitudeN
				: 0.0);
	}
}
void AVessel::BuildJointCapacityByChild(TArray<CosmStructure::FCosmJointCapacity>& OutCapacityByChild) const
{
	OutCapacityByChild.Reset();
	if (!VesselDefinition)
	{
		return;
	}
	OutCapacityByChild.SetNum(VesselDefinition->Parts.Num());
	const double StrutFactor = bStrutsEnabled ? 2.6 : 1.0;
	for (int32 I = 0; I < VesselDefinition->Parts.Num(); ++I)
	{
		const auto& Mount = VesselDefinition->Parts[I];
		if (!Mount.Part || Mount.Stage < CurrentStage) { continue; }
		OutCapacityByChild[I] = CosmStructure::JointCapacityN(
			CosmStructure::PartJointStrengthN(Mount) * StrutFactor, 1.0);
	}
}

bool AVessel::FindOverloadedJoints(bool bImpact, const FVector& ImpactAccelLocalMps2, double Limit,
	TArray<CosmStructure::FCosmSectionLoad>& OutLoads,
	TArray<CosmStructure::FCosmEdgeLoad>& OutEdgeLoads,
	TArray<int32>& OutFailedEdgeIndices, double& OutMaxUtilization) const
{
	OutLoads.Reset();
	OutEdgeLoads.Reset();
	OutFailedEdgeIndices.Reset();
	OutMaxUtilization = 0.0;
	if (!VesselDefinition || !StructureGraph.IsValid() || VesselDefinition->Parts.Num() <= 1)
	{
		return false;
	}
	ComputeSectionLoadsInternal(bImpact, ImpactAccelLocalMps2, OutLoads, &OutEdgeLoads);
	TArray<CosmStructure::FCosmJointCapacity> CapacityByChild;
	BuildJointCapacityByChild(CapacityByChild);
	const double StrutFactor = bStrutsEnabled ? 2.6 : 1.0;
	for (const CosmStructure::FCosmEdgeLoad& Edge : OutEdgeLoads)
	{
		if (!StructureGraph.Joints.IsValidIndex(Edge.JointIndex)) { continue; }
		const CosmStructure::FCosmJoint& Joint = StructureGraph.Joints[Edge.JointIndex];
		const double BaseStrength = Joint.StrengthN > 0.0
			? Joint.StrengthN
			: (CapacityByChild.IsValidIndex(Edge.ChildPartIndex)
				? CapacityByChild[Edge.ChildPartIndex].AxialN / FMath::Max(StrutFactor, 1.0e-9) : 0.0);
		CosmStructure::FCosmJoint ScaledJoint = Joint;
		ScaledJoint.StrengthN = BaseStrength * StrutFactor;
		const CosmStructure::FCosmJointCapacity Capacity =
			CosmStructure::JointCapacityForEdge(ScaledJoint, 1.0, ScaledJoint.StrengthN);
		const CosmStructure::FCosmJointUtilization Utilization =
			CosmStructure::EvaluateJointUtilization(Edge.Load, Capacity);
		OutMaxUtilization = FMath::Max(OutMaxUtilization, Utilization.Max);
		if (Utilization.Max >= Limit)
		{
			OutFailedEdgeIndices.AddUnique(Edge.JointIndex);
		}
	}
	OutFailedEdgeIndices.Sort();
	return true;
}

void AVessel::ResolveStructuralFailure(bool bOverheated, const FVector& ImpactAccelLocalMps2,
	const TArray<int32>* PrecomputedFailedEdges)
{
	UE_LOG(LogTemp, Display,
		TEXT("CosmFractureTrigger %s overheated=%d temp=%.0f limit=%.0f shield=%.2f flux=%.0f impactAccel=%.2f speed=%.2f throttle=%.2f thrust=%.0f mass=%.1f stage=%d parts=%d"),
		*GetName(), bOverheated ? 1 : 0, HeatTempK, HullMaxTemperatureK, HeatShieldCoverage,
		HeatFluxWm2, ImpactAccelLocalMps2.Size(), ManualBodyState.LinearVelocityMps.Size(),
		Throttle, LastAppliedThrustN, GetWetMassKg(), CurrentStage,
		VesselDefinition ? VesselDefinition->Parts.Num() : 0);
	if (!VesselDefinition || !StructureGraph.IsValid() || IsDocked())
	{
		return;
	}
	const bool bImpact = !ImpactAccelLocalMps2.IsNearlyZero();
	DumpShadowSectionLoads(TEXT("failure"));

	TArray<CosmStructure::FCosmSectionLoad> Loads;
	TArray<CosmStructure::FCosmEdgeLoad> EdgeLoads;
	TArray<int32> FailedEdgeIndices;
	double MaxUtilization = 0.0;
	int32 OverheatedPart = INDEX_NONE;
	if (bOverheated)
	{
		OverheatedPart = Thermal.CriticalIndex;
		if (HeatTempK <= HullMaxTemperatureK || !VesselDefinition->Parts.IsValidIndex(OverheatedPart)) { return; }
	}
	else
	{
		TArray<int32> LegacyFailedEdges;
		FindOverloadedJoints(bImpact, ImpactAccelLocalMps2, 1.0, Loads, EdgeLoads, LegacyFailedEdges, MaxUtilization);
		SetMaxJointUtilizationGauge(MaxUtilization);
		if (UseDamageWindow())
		{
			if (bImpact)
			{
				UpdateJointDamage(true, 0.0, EdgeLoads, FailedEdgeIndices);
			}
			else if (PrecomputedFailedEdges)
			{
				FailedEdgeIndices = *PrecomputedFailedEdges;
			}
			else
			{
				UpdateJointDamage(false, 1.0 / 120.0, EdgeLoads, FailedEdgeIndices);
			}
		}
		else
		{
			FailedEdgeIndices = LegacyFailedEdges;
		}
		if (FailedEdgeIndices.IsEmpty())
		{
			// A hard contact has already flagged the hull as damaged; with no joint
			// over its rating there is no cut to make.
			return;
		}
	}

	// From here the fracture is certain. Stop thrust and publish the state before
	// changing the assembly, matching the impact path's existing semantics.
	CutThrottle();
	bStructuralFailure = true;
	LastFractureJointCount = bOverheated ? 1 : FailedEdgeIndices.Num();
	LastDetachedVesselCount = 0;

	const int32 Num = VesselDefinition->Parts.Num();
	auto IsActive = [this](int32 Index)
	{
		return VesselDefinition->Parts.IsValidIndex(Index)
			&& VesselDefinition->Parts[Index].Part
			&& VesselDefinition->Parts[Index].Stage >= CurrentStage;
	};
	TSet<int32> FailedEdgeSet;
	for (const int32 EdgeIndex : FailedEdgeIndices) { FailedEdgeSet.Add(EdgeIndex); }
	TSet<int32> FailedPrimaryChildren;
	for (const int32 EdgeIndex : FailedEdgeIndices)
	{
		if (!StructureGraph.Joints.IsValidIndex(EdgeIndex)) { continue; }
		const CosmStructure::FCosmJoint& Joint = StructureGraph.Joints[EdgeIndex];
		if (!Joint.bBrace) { FailedPrimaryChildren.Add(Joint.ChildIndex); }
	}
	int32 RemovedNode = INDEX_NONE;
	if (bOverheated)
	{
		const bool bHasParent = StructureGraph.HasPart(OverheatedPart)
			&& StructureGraph.ParentOf[OverheatedPart] != INDEX_NONE;
		if (bHasParent)
		{
			for (int32 J = 0; J < StructureGraph.Joints.Num(); ++J)
			{
				const CosmStructure::FCosmJoint& Joint = StructureGraph.Joints[J];
				if (!Joint.bBrace && Joint.ChildIndex == OverheatedPart)
				{
					FailedEdgeIndices.Add(J);
					FailedEdgeSet.Add(J);
					FailedPrimaryChildren.Add(OverheatedPart);
					break;
				}
			}
			UE_LOG(LogTemp, Display, TEXT("CosmFractureEdge cause=overheat child=%d part=%s temp=%.0f limit=%.0f"),
				OverheatedPart, *VesselDefinition->Parts[OverheatedPart].Part->PartId.ToString(),
				HeatTempK, VesselDefinition->Parts[OverheatedPart].Part->MaxTemperatureK);
		}
		else
		{
			RemovedNode = OverheatedPart;
			UE_LOG(LogTemp, Display, TEXT("CosmFractureEdge cause=overheat root=%d part=%s temp=%.0f limit=%.0f"),
				OverheatedPart, *VesselDefinition->Parts[OverheatedPart].Part->PartId.ToString(),
				HeatTempK, VesselDefinition->Parts[OverheatedPart].Part->MaxTemperatureK);
		}
	}
	else
	{
		const double StrutFactor = bStrutsEnabled ? 2.6 : 1.0;
		for (const int32 EdgeIndex : FailedEdgeIndices)
		{
			if (!StructureGraph.Joints.IsValidIndex(EdgeIndex)) { continue; }
			const CosmStructure::FCosmJoint& Joint = StructureGraph.Joints[EdgeIndex];
			const CosmStructure::FCosmEdgeLoad* EdgeLoad = EdgeLoads.FindByPredicate(
				[EdgeIndex](const CosmStructure::FCosmEdgeLoad& Edge) { return Edge.JointIndex == EdgeIndex; });
			if (!EdgeLoad) { continue; }
			CosmStructure::FCosmJoint ScaledJoint = Joint;
			ScaledJoint.StrengthN = Joint.StrengthN * StrutFactor;
			const CosmStructure::FCosmJointCapacity Capacity =
				CosmStructure::JointCapacityForEdge(ScaledJoint, 1.0, ScaledJoint.StrengthN);
			const CosmStructure::FCosmJointUtilization Utilization =
				CosmStructure::EvaluateJointUtilization(EdgeLoad->Load, Capacity);
			UE_LOG(LogTemp, Display,
				TEXT("CosmFractureEdge cause=%s brace=%d edge=%d child=%d part=%s max=%.3f axial=%.0f shear=%.0f bend=%.0f torsion=%.0f util(axial=%.2f shear=%.2f bend=%.2f torsion=%.2f)"),
				bImpact ? TEXT("impact") : TEXT("overload"), Joint.bBrace ? 1 : 0, EdgeIndex,
				Joint.ChildIndex, *VesselDefinition->Parts[Joint.ChildIndex].Part->PartId.ToString(),
				Utilization.Max, Utilization.Load.AxialN, Utilization.Load.ShearN,
				Utilization.Load.BendingNm, Utilization.Load.TorsionNm,
				Utilization.Axial, Utilization.Shear, Utilization.Bending, Utilization.Torsion);
		}
	}

	// Undirected adjacency of surviving edges. A failed primary edge is removed,
	// a failed brace is removed, and any other brace keeps its branch connected.
	TArray<TArray<int32>> PrimaryAdj;
	TArray<TArray<int32>> BraceAdj;
	PrimaryAdj.SetNum(Num);
	BraceAdj.SetNum(Num);
	for (int32 JointIndex = 0; JointIndex < StructureGraph.Joints.Num(); ++JointIndex)
	{
		const CosmStructure::FCosmJoint& Joint = StructureGraph.Joints[JointIndex];
		if (!IsActive(Joint.ParentIndex) || !IsActive(Joint.ChildIndex)) { continue; }
		if (RemovedNode != INDEX_NONE && (Joint.ParentIndex == RemovedNode || Joint.ChildIndex == RemovedNode))
		{
			continue;
		}
		if (FailedEdgeSet.Contains(JointIndex)) { continue; }
		if (Joint.bBrace)
		{
			BraceAdj[Joint.ParentIndex].Add(Joint.ChildIndex);
			BraceAdj[Joint.ChildIndex].Add(Joint.ParentIndex);
		}
		else
		{
			PrimaryAdj[Joint.ParentIndex].Add(Joint.ChildIndex);
			PrimaryAdj[Joint.ChildIndex].Add(Joint.ParentIndex);
		}
	}

	// Connected components over the surviving edges.
	TArray<int32> ComponentOf;
	ComponentOf.Init(INDEX_NONE, Num);
	TArray<TArray<int32>> Components;
	for (int32 Start = 0; Start < Num; ++Start)
	{
		if (!IsActive(Start) || Start == RemovedNode || ComponentOf[Start] != INDEX_NONE) { continue; }
		const int32 ComponentId = Components.AddDefaulted();
		TArray<int32>& Component = Components[ComponentId];
		TArray<int32> Queue;
		Queue.Add(Start);
		ComponentOf[Start] = ComponentId;
		for (int32 Head = 0; Head < Queue.Num(); ++Head)
		{
			const int32 Node = Queue[Head];
			Component.Add(Node);
			for (const TArray<int32>* Adjacency : { &PrimaryAdj[Node], &BraceAdj[Node] })
			{
				for (const int32 Next : *Adjacency)
				{
					if (ComponentOf[Next] != INDEX_NONE) { continue; }
					ComponentOf[Next] = ComponentId;
					Queue.Add(Next);
				}
			}
		}
		Components[ComponentId].Sort();
	}

	int32 SurvivorComponent = INDEX_NONE;
	int32 SurvivorRoot = INDEX_NONE;
	if (RemovedNode == INDEX_NONE)
	{
		for (const int32 Root : StructureGraph.Roots)
		{
			if (IsActive(Root) && ComponentOf[Root] != INDEX_NONE)
			{
				SurvivorComponent = ComponentOf[Root];
				SurvivorRoot = Root;
				break;
			}
		}
	}
	if (SurvivorComponent == INDEX_NONE)
	{
		// Removing the root part leaves only candidate components: keep the
		// heaviest one (ties by part count, then lowest first index).
		TArray<double> PartMassKg;
		GetPartMassKg(PartMassKg);
		double BestMass = -1.0;
		int32 BestCount = -1;
		for (int32 ComponentId = 0; ComponentId < Components.Num(); ++ComponentId)
		{
			double MassKg = 0.0;
			for (const int32 Index : Components[ComponentId])
			{
				if (PartMassKg.IsValidIndex(Index)) { MassKg += FMath::Max(PartMassKg[Index], 0.0); }
			}
			if (MassKg > BestMass + 1.e-9
				|| (FMath::Abs(MassKg - BestMass) <= 1.e-9 && Components[ComponentId].Num() > BestCount))
			{
				BestMass = MassKg;
				BestCount = Components[ComponentId].Num();
				SurvivorComponent = ComponentId;
			}
		}
		if (SurvivorComponent != INDEX_NONE && !Components[SurvivorComponent].IsEmpty())
		{
			SurvivorRoot = Components[SurvivorComponent][0];
			for (const int32 Index : Components[SurvivorComponent])
			{
				if (VesselDefinition->Parts[Index].Part && VesselDefinition->Parts[Index].Part->bIsCommand)
				{
					SurvivorRoot = Index;
					break;
				}
			}
		}
	}
	if (SurvivorComponent == INDEX_NONE || SurvivorRoot == INDEX_NONE)
	{
		// Keep the final wreck as a physical body without a functioning command path.
		if (bOverheated)
		{
			bBurnedOut = true;
			StopRcs();
			SetAutomationCommand({});
			ParachuteAreaM2 = 0.0;
			ChutePhase = CosmRecovery::ECosmChutePhase::Stowed;
		}
		return;
	}

	TArray<int32> Detached;
	for (int32 I = 0; I < Num; ++I)
	{
		if (IsActive(I) && (I == RemovedNode || ComponentOf[I] != SurvivorComponent))
		{
			Detached.Add(I);
		}
	}
	Detached.Sort();

	// Rebuild the survivor's primary links as a tree over the surviving edges,
	// preferring surviving primary links and promoting a brace only when needed.
	UVesselDefinition* Survivor = NewObject<UVesselDefinition>(this);
	Survivor->Parts = VesselDefinition->Parts;
	auto RemoveBrace = [&Survivor](int32 A, int32 B)
	{
		const FGuid IdA = Survivor->Parts[A].Links.InstanceId;
		const FGuid IdB = Survivor->Parts[B].Links.InstanceId;
		Survivor->Parts[A].Links.Braces.RemoveAll([&IdB](const FGuid& Id) { return Id == IdB; });
		Survivor->Parts[B].Links.Braces.RemoveAll([&IdA](const FGuid& Id) { return Id == IdA; });
	};
	for (const int32 EdgeIndex : FailedEdgeIndices)
	{
		if (!StructureGraph.Joints.IsValidIndex(EdgeIndex)) { continue; }
		const CosmStructure::FCosmJoint& Joint = StructureGraph.Joints[EdgeIndex];
		if (Joint.bBrace) { RemoveBrace(Joint.ParentIndex, Joint.ChildIndex); }
	}
	{
		Survivor->Parts[SurvivorRoot].Links.ParentId.Invalidate();
		Survivor->Parts[SurvivorRoot].Links.ParentAttach = 0;
		TArray<bool> Visited;
		Visited.Init(false, Num);
		Visited[SurvivorRoot] = true;
		TArray<int32> Queue;
		Queue.Add(SurvivorRoot);
		for (int32 Head = 0; Head < Queue.Num(); ++Head)
		{
			const int32 Node = Queue[Head];
			auto Visit = [&](const TArray<int32>& Neighbors, bool bViaBrace)
			{
				for (const int32 Next : Neighbors)
				{
					if (Visited[Next]) { continue; }
					Visited[Next] = true;
					FCosmVesselPartInstance& Child = Survivor->Parts[Next];
					Child.Links.ParentId = Survivor->Parts[Node].Links.InstanceId;
					Child.Links.ParentAttach = bViaBrace ? 3 : Child.Links.ParentAttach;
					if (bViaBrace) { RemoveBrace(Node, Next); }
					Queue.Add(Next);
				}
			};
			Visit(PrimaryAdj[Node], false);
			Visit(BraceAdj[Node], true);
		}
		const bool bAllReached = Components.IsValidIndex(SurvivorComponent)
			&& Queue.Num() == Components[SurvivorComponent].Num();
		if (!bAllReached)
		{
			UE_LOG(LogTemp, Warning, TEXT("CosmFracture: survivor link rebuild missed parts (%d of %d)"),
				Queue.Num(), Components.IsValidIndex(SurvivorComponent) ? Components[SurvivorComponent].Num() : 0);
			return;
		}
	}

	const int32 FirstFailedChild = !FailedEdgeIndices.IsEmpty()
		&& FailedEdgeIndices[0] >= 0 && FailedEdgeIndices[0] < StructureGraph.Joints.Num()
		? StructureGraph.Joints[FailedEdgeIndices[0]].ChildIndex : INDEX_NONE;
	const int32 ReportPart = bOverheated ? OverheatedPart : FirstFailedChild;
	const FString LostName = VesselDefinition->Parts.IsValidIndex(ReportPart)
		&& VesselDefinition->Parts[ReportPart].Part
		? VesselDefinition->Parts[ReportPart].Part->PartId.ToString() : TEXT("part");
	const FString Cause = bImpact ? TEXT("IMPACT FRACTURE") : bOverheated ? TEXT("HULL OVERHEAT") : TEXT("JOINT OVERLOAD");
	FString Report = Cause;
	if (!bOverheated && !FailedEdgeIndices.IsEmpty())
	{
		Report += FString::Printf(TEXT(" | %d joint(s) failed, worst utilization %.2f"),
			FailedEdgeIndices.Num(), MaxUtilization);
	}

	if (Detached.IsEmpty())
	{
		// The primary branch stayed attached (a spanning brace took over), or
		// only a redundant brace failed and the hull itself is unchanged.
		bool bPrimaryCut = false;
		for (const int32 EdgeIndex : FailedEdgeIndices)
		{
			if (StructureGraph.Joints.IsValidIndex(EdgeIndex)
				&& !StructureGraph.Joints[EdgeIndex].bBrace) { bPrimaryCut = true; break; }
		}
		VesselDefinition = Survivor;
		StructureGraph = CosmStructure::BuildGraph(*Survivor, 5.0, CurrentStage);
		UE_LOG(LogTemp, Display, TEXT("CosmFracture: %s %s"), *GetName(),
			bPrimaryCut ? TEXT("mount failed, branch retained by brace")
				: TEXT("failed brace removed; primary hull unchanged"));
		return;
	}

	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	FCosmBodyInfo Frame;
	if (!World || !Orbit || !Orbit->GetBodyInfoAtTime(ManualBody, LastStateUniverseTimeSec, Frame))
	{
		return;
	}

	// Group detached parts by connected component: a multi-part component (a
	// whole booster stage, a still-welded cluster) becomes an independent AVessel
	// with its own mass, fuel, control and orbit; a lone part becomes debris.
	TArray<TArray<int32>> DetachedGroups;
	for (int32 ComponentId = 0; ComponentId < Components.Num(); ++ComponentId)
	{
		if (ComponentId == SurvivorComponent || Components[ComponentId].IsEmpty()) { continue; }
		DetachedGroups.Add(Components[ComponentId]);
	}
	if (RemovedNode != INDEX_NONE)
	{
		TArray<int32> Single;
		Single.Add(RemovedNode);
		DetachedGroups.Add(Single);
	}
	DetachedGroups.Sort([](const TArray<int32>& A, const TArray<int32>& B)
	{
		return A[0] < B[0];
	});

	double LostMassKg = 0.0;
	TArray<int32> Spawned;
	TArray<ACosmDebris*> Fragments;
	TArray<AVessel*> DetachedVessels;
	// Conservation audit: what the hull had before the cut against the survivor
	// plus every detached body it threw off.
	CosmStructure::FCosmMomentumSum MassBefore;
	// Audit in a translating, non-rotating frame centred on the original wet COM.
	// Orbital speed must not dilute the error denominator.
	const FQuat Attitude = GetPhysicsAttitude();
	const FVector OriginalCenter = CenterOfMassLocalM;
	const FVector ReferenceV = Frame.UniVelMps + ManualBodyState.LinearVelocityMps;
	const FVector Spin = ManualBodyState.AngularVelocityLocalRadPerSec;
	const FVector AngularBefore = InertiaTensorLocalKgM2.Multiply(Spin);
	FVector AngularAfter = FVector::ZeroVector;
	double MomentumScale = 0.0;
	MassBefore.AddPiece(GetWetMassKg(), FVector::ZeroVector);
	CosmStructure::FCosmMomentumSum MassAfter;

	auto CleanupDetached = [&]()
	{
		for (AVessel* Child : DetachedVessels) { if (IsValid(Child)) { Child->Destroy(); } }
		for (ACosmDebris* Fragment : Fragments) { if (Fragment) { Fragment->Destroy(); } }
	};
	for (const TArray<int32>& Group : DetachedGroups)
	{
		if (Group.Num() >= 2)
		{
			int32 ChildMinStage = INDEX_NONE;
			AVessel* Child = nullptr;
			UVesselDefinition* ChildDefinition = CosmVesselAssembler::BuildSubVesselDefinition(
				*VesselDefinition, Group, World, ChildMinStage);
			if (!ChildDefinition) { CleanupDetached(); return; }
			FTransform SpawnTransform = GetActorTransform();
			SpawnTransform.SetRotation(GetPhysicsAttitude());
			Child = World->SpawnActorDeferred<AVessel>(
				AVessel::StaticClass(), SpawnTransform, this, nullptr,
				ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
			if (!Child)
			{
				CleanupDetached();
				return;
			}
			Child->SetVesselDefinition(ChildDefinition);
			Child->FinishSpawning(SpawnTransform);
			if (Child->StageFuelKg.IsEmpty())
			{
				Child->BuildModularAssembly();
			}
			// Preserve the parent's fill fraction per original stage, renumbered
			// from ChildMinStage by BuildSubVesselDefinition.
			if (Child->StageFuelKg.Num() < Child->Stats.StageFuelCapacityKg.Num())
			{
				Child->StageFuelKg.SetNum(Child->Stats.StageFuelCapacityKg.Num());
			}
			for (int32 ChildStage = 0; ChildStage < Child->StageFuelKg.Num(); ++ChildStage)
			{
				const int32 OriginalStage = ChildStage + ChildMinStage;
				const double Capacity = Child->Stats.StageFuelCapacityKg.IsValidIndex(ChildStage)
					? Child->Stats.StageFuelCapacityKg[ChildStage] : 0.0;
				Child->StageFuelKg[ChildStage] = Capacity * GetStageFillFraction(OriginalStage);
			}
			Child->FuelKg = Child->GetTotalActiveFuelKg();
			Child->ElectricalBus.ChargeEC = Child->ElectricalBus.CapacityEC * ElectricalBus.FillFraction();
			Child->RestoreThermal(Thermal.Parts());
			Child->ThermalFailureDelaySec = ThermalFailureDelaySec;
			Child->SoiBody = GetVelocityReferenceBody();
			const FVector ChildArm = Child->CenterOfMassLocalM - OriginalCenter;
			const FVector ChildRelV = Attitude.RotateVector(FVector::CrossProduct(Spin, ChildArm));
			Child->InitializeInUniverse(UniPosM, UniVelMps + ChildRelV, LastStateUniverseTimeSec);
			Child->ManualBodyState.AngularVelocityLocalRadPerSec = Spin;
			DetachedVessels.Add(Child);
			const double ChildMassKg = Child->GetWetMassKg();
			const FVector ChildActualV = FVector::CrossProduct(Spin, ChildArm);
			LostMassKg += ChildMassKg;
			MassAfter.AddPiece(ChildMassKg, ChildActualV);
			MomentumScale += ChildMassKg * ChildActualV.Size();
			AngularAfter += Child->InertiaTensorLocalKgM2.Multiply(Spin)
				+ FVector::CrossProduct(ChildArm, ChildMassKg * ChildActualV);
			Spawned.Append(Group);
			continue;
		}
		const int32 Index = Group[0];
		if (!VesselDefinition->Parts.IsValidIndex(Index)) { CleanupDetached(); return; }
		const FCosmVesselPartInstance& Instance = VesselDefinition->Parts[Index];
		if (!Instance.Part) { CleanupDetached(); return; }
		// A missing visual mesh must not veto the fracture: the debris actor still
		// carries the physical state even when there is nothing to draw.
		UStaticMesh* Mesh = CosmVesselAssembler::GetPartMesh(*Instance.Part);
		FTransform Visual = Instance.RelTransform;
		Visual.AddToTranslation(Visual.GetRotation().RotateVector(Instance.Part->GetVisualPivotCm()));
		const FTransform Transform = Visual * GetActorTransform();
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ACosmDebris* Debris = World->SpawnActor<ACosmDebris>(ACosmDebris::StaticClass(), Transform, Params);
		if (!Debris) { CleanupDetached(); return; }
		Fragments.Add(Debris);
		const FQuat Mount = Instance.RelTransform.GetRotation();
		const auto& Physics = Instance.Part->Physics;
		const FVector PartCenter = Instance.RelTransform.GetLocation() * 0.01 + Mount.RotateVector(Physics.CenterOfMassM);
		const FVector Arm = PartCenter - OriginalCenter;
		const double Fuel = GetStageFillFraction(Instance.Stage) * Instance.Part->Tank.CapacityKg;
		const double PartMassKg = Physics.DryMassKg + Fuel - Thermal.LostKg(Index);
		const FVector PartV = ReferenceV + Attitude.RotateVector(FVector::CrossProduct(Spin, Arm));
		Debris->InitDebris(ManualBody, Transform, UniPosM + Attitude.RotateVector(PartCenter),
			PartV, Mesh, Mesh ? Instance.Part->Visual.Material.LoadSynchronous() : nullptr,
			Transform.GetScale3D(), PartMassKg);
		Debris->SetTemperatureK(Thermal.TemperatureK(Index));
		Debris->SetSpinRad(Attitude.RotateVector(Spin));
		LostMassKg += Debris->GetMassKg();
		const FVector ActualV = Attitude.UnrotateVector(Debris->GetUniverseVelMps() - ReferenceV);
		MassAfter.AddPiece(Debris->GetMassKg(), ActualV);
		MomentumScale += Debris->GetMassKg() * ActualV.Size();
		const auto Tensor = FCosmInertiaTensor::FromDiagonal(Physics.GetInertiaDiagKgM2()
			+ Physics.GetInertiaPerKgM2() * (Fuel - Thermal.LostKg(Index))).RotatedBy(Mount);
		AngularAfter += Tensor.Multiply(Attitude.UnrotateVector(Debris->GetSpinRad()))
			+ FVector::CrossProduct(Arm, Debris->GetMassKg() * ActualV);
		Spawned.Add(Index);
	}
	LastDetachedVesselCount = DetachedVessels.Num();
	if (Spawned.Num() != Detached.Num())
	{
		LastDetachedVesselCount = 0;
		CleanupDetached();
		return;
	}

	Spawned.Sort([](int32 A, int32 B) { return A > B; });
	for (const int32 Index : Spawned)
	{
		Survivor->Parts.RemoveAt(Index);
	}
	CosmStructure::PruneLinks(*Survivor);
	VesselDefinition = Survivor;
	// ApplyStats retains the pre-fracture fuel fraction of each stage.
	BuildModularAssembly();
	const FVector SurvivorArm = CenterOfMassLocalM - OriginalCenter;
	const FVector DeltaV = FVector::CrossProduct(Spin, SurvivorArm);
	ManualBodyState.LinearVelocityMps += Attitude.RotateVector(DeltaV);
	UniVelMps = ManualBodyState.LinearVelocityMps;
	MassAfter.AddPiece(GetWetMassKg(), DeltaV);
	MomentumScale += GetWetMassKg() * DeltaV.Size();
	AngularAfter += InertiaTensorLocalKgM2.Multiply(ManualBodyState.AngularVelocityLocalRadPerSec)
		+ FVector::CrossProduct(SurvivorArm, GetWetMassKg() * DeltaV);
	const double MassError = FMath::Abs(MassBefore.MassKg - MassAfter.MassKg) / FMath::Max(1.0, MassBefore.MassKg);
	const double LinearError = MassAfter.MomentumKgmps.Size() / FMath::Max(1.0, MomentumScale);
	const double AngularError = (AngularBefore - AngularAfter).Size() / FMath::Max(1.0, AngularBefore.Size());
	LastSplitError = FMath::Max3(MassError, LinearError, AngularError);
	UE_LOG(LogTemp, Display, TEXT("CosmFractureConservation before=%.3f kg after=%.3f kg massErr=%.9g momentumErr=%.9g angularErr=%.9g ok=%d"),
		MassBefore.MassKg, MassAfter.MassKg, MassError, LinearError, AngularError,
		LastSplitError.GetValue() <= 1.e-8 ? 1 : 0);
	DumpSurvivorState(TEXT("post-fracture"));
	SurvivorTraceUntilSec = (World ? World->GetTimeSeconds() : 0.0) + 20.0;
	SurvivorTraceNextSec = (World ? World->GetTimeSeconds() : 0.0) + 1.0;
	Report += FString::Printf(TEXT(" | Lost %s and %d attached part(s), %.1f kg"),
		*LostName, FMath::Max(Detached.Num() - 1, 0), LostMassKg);
	UE_LOG(LogTemp, Display, TEXT("CosmFracture: %s %s"), *GetName(), *Report);
	if (GEngine && IsPlayerControlled())
	{
		GEngine->AddOnScreenDebugMessage(-1, 6.0f, FColor::Red, Report);
	}
}

bool AVessel::HasFairing() const
{
	if (!VesselDefinition) { return false; }
	for (const FCosmVesselPartInstance& Instance : VesselDefinition->Parts)
	{
		if (!Instance.Part || Instance.Stage < CurrentStage) { continue; }
		if (CosmFairing::IsSection(Instance.Part)) { return true; }
		if (CosmFairing::IsRing(Instance.Part)
			&& (CosmFairing::HasCustomProfile(Instance.Fairing)
				|| CosmFairing::IsLegacyShroudActive(Instance.Part, Instance.Fairing)))
		{
			return true;
		}
	}
	return false;
}

bool AVessel::JettisonFairings()
{
	if (!VesselDefinition || IsDocked() || !CanOperateAfterDamage()) { return false; }
	UWorld* World = GetWorld();
	if (!World) { return false; }
	UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	// Frame velocity is a nicety: without it the shroud still leaves with the
	// vessel's own body-relative velocity (tests and bare worlds have no bodies).
	FCosmBodyInfo Frame;
	const bool bHaveFrame = Orbit
		&& Orbit->GetBodyInfoAtTime(ManualBody, LastStateUniverseTimeSec, Frame);

	// Find the configured Barrel/Nose sections and any legacy rings that still
	// carry the implicit pre-designer shroud. Explicit sections are identified
	// by their parent links so real stacked sections supersede the legacy shape.
	TArray<int32> SectionIndices;
	TSet<int32> RingsWithSections;
	if (const int32 NumParts = VesselDefinition->Parts.Num(); NumParts > 0)
	{
		TMap<FGuid, int32> IndexById;
		for (int32 I = 0; I < NumParts; ++I)
		{
			const FGuid Id = VesselDefinition->Parts[I].Links.InstanceId;
			if (Id.IsValid()) { IndexById.Add(Id, I); }
		}
		for (int32 I = 0; I < NumParts; ++I)
		{
			const FCosmVesselPartInstance& Instance = VesselDefinition->Parts[I];
			if (!Instance.Part || !CosmFairing::IsSection(Instance.Part)) { continue; }
			if (Instance.Stage >= CurrentStage) { SectionIndices.Add(I); }
			const FGuid ParentId = Instance.Links.ParentId;
			int32 ParentIndex = INDEX_NONE;
			const int32* Found = IndexById.Find(ParentId);
			if (Found) { ParentIndex = *Found; }
			for (int32 Guard = 0; Guard < NumParts && VesselDefinition->Parts.IsValidIndex(ParentIndex); ++Guard)
			{
				const FCosmVesselPartInstance& Parent = VesselDefinition->Parts[ParentIndex];
				if (Parent.Part && CosmFairing::IsRing(Parent.Part))
				{
					RingsWithSections.Add(ParentIndex);
					break;
				}
				if (!Parent.Part || !CosmFairing::IsFairingPart(Parent.Part)) { break; }
				const FGuid NextId = Parent.Links.ParentId;
				const int32* Next = IndexById.Find(NextId);
				ParentIndex = Next ? *Next : INDEX_NONE;
			}
		}
	}
	TArray<int32> LegacyRings;
	TArray<int32> ProfileRings;
	for (int32 I = 0; I < VesselDefinition->Parts.Num(); ++I)
	{
		const FCosmVesselPartInstance& Instance = VesselDefinition->Parts[I];
		if (!Instance.Part || Instance.Stage < CurrentStage) { continue; }
		if (!CosmFairing::IsRing(Instance.Part) || RingsWithSections.Contains(I)) { continue; }
		if (CosmFairing::HasCustomProfile(Instance.Fairing))
		{
			ProfileRings.Add(I);
		}
		else if (CosmFairing::IsLegacyShroudActive(Instance.Part, Instance.Fairing))
		{
			LegacyRings.Add(I);
		}
	}
	if (SectionIndices.IsEmpty() && LegacyRings.IsEmpty() && ProfileRings.IsEmpty()) { return false; }

	FTransform ParentTransform = GetActorTransform();
	ParentTransform.SetRotation(GetPhysicsAttitude());
	const FQuat Attitude = GetPhysicsAttitude();
	const FVector AxisWorld = Attitude.RotateVector(FVector::UpVector);
	const FVector AngularVelWorld = Attitude.RotateVector(ManualBodyState.AngularVelocityLocalRadPerSec);
	const FVector FrameVelMps = bHaveFrame ? Frame.UniVelMps : FVector::ZeroVector;
	const FVector BaseVelMps = FrameVelMps + ManualBodyState.LinearVelocityMps;

	// Spawn every petal as debris before touching the definition, so a failed
	// spawn leaves the vessel intact and the event can be retried.
	static int32 NextFairingGroup = 1;
	const int32 FairingGroup = NextFairingGroup++;
	TArray<ACosmDebris*> Spawned;
	auto SpawnPetal = [&](const FCosmVesselPartInstance& OwnerInstance,
		const CosmFairing::FPetalPlacement& Placement) -> bool
	{
		if (!OwnerInstance.Part) { return false; }
		UStaticMesh* Mesh = Placement.Profile.Num() >= 2
			? CosmVesselVisuals::GetFairingProfileMesh(
				Placement.Profile, Placement.Petals, Placement.PetalIndex)
			: CosmVesselVisuals::GetFairingPetalMesh(Placement.Role, Placement.Petals);
		if (!Mesh) { return false; }
		const FTransform Transform = Placement.RelTransform * ParentTransform;
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ACosmDebris* Debris = World->SpawnActor<ACosmDebris>(
			ACosmDebris::StaticClass(), Transform, Params);
		if (!Debris) { return false; }
		const FVector OffsetM = Attitude.RotateVector(
			Placement.RelTransform.GetLocation() / 100.0);
		const FVector RadialWorld = Attitude.RotateVector(Placement.RadialRel).GetSafeNormal();
		const FVector TangentWorld = FVector::CrossProduct(AxisWorld, RadialWorld).GetSafeNormal();
		const FVector SeparationMps = RadialWorld * 3.6 + TangentWorld * 1.2
			+ FVector::CrossProduct(AngularVelWorld, OffsetM);
		const double MassKg = FMath::Max(Placement.MassKg, 0.1);
		UMaterialInstanceDynamic* Material = CosmVesselVisuals::CreateStyleMaterial(
			Debris, CosmVesselVisuals::EStyle::Painted,
			CosmVesselVisuals::ResolveBaseColor(*OwnerInstance.Part), true);
		Debris->InitDebris(ManualBody, Transform, UniPosM + OffsetM,
			BaseVelMps + SeparationMps, Mesh, Material,
			Transform.GetScale3D(), MassKg);
		Debris->SetSpinRad(RadialWorld * 0.35 + TangentWorld * 0.2
			+ AxisWorld * (Placement.Role == ECosmFairingPartRole::Nose ? 0.6 : -0.4));
		Debris->SetSeparationGrace(2.0, this, FairingGroup);
		Spawned.Add(Debris);
		return true;
	};

	TArray<CosmFairing::FPetalPlacement> Placements;
	for (const int32 Index : SectionIndices)
	{
		const FCosmVesselPartInstance& Instance = VesselDefinition->Parts[Index];
		Placements.Reset();
		CosmFairing::AppendJettisonPetals(Instance, Placements);
		if (Placements.IsEmpty())
		{
			for (ACosmDebris* Already : Spawned) { if (Already) { Already->Destroy(); } }
			return false;
		}
		for (const CosmFairing::FPetalPlacement& Placement : Placements)
		{
			if (!SpawnPetal(Instance, Placement))
			{
				for (ACosmDebris* Already : Spawned) { if (Already) { Already->Destroy(); } }
				return false;
			}
		}
	}
	auto SpawnRingPetals = [&](const TArray<int32>& RingIndices) -> bool
	{
		for (const int32 RingIndex : RingIndices)
		{
			const FCosmVesselPartInstance& Instance = VesselDefinition->Parts[RingIndex];
			Placements.Reset();
			CosmFairing::AppendJettisonPetals(Instance, Placements);
			for (const CosmFairing::FPetalPlacement& Placement : Placements)
			{
				if (!SpawnPetal(Instance, Placement))
				{
					for (ACosmDebris* Already : Spawned) { if (Already) { Already->Destroy(); } }
					return false;
				}
			}
		}
		return true;
	};
	if (!SpawnRingPetals(LegacyRings)) { return false; }
	if (!SpawnRingPetals(ProfileRings)) { return false; }
	if (Spawned.IsEmpty()) { return false; }

	UVesselDefinition* Survivor = NewObject<UVesselDefinition>(this);
	Survivor->Parts = VesselDefinition->Parts;
	// The interface ring stays on the craft; only its implicit legacy shroud is spent.
	for (const int32 RingIndex : LegacyRings)
	{
		if (!Survivor->Parts.IsValidIndex(RingIndex)) { continue; }
		FCosmFairingConfig& Config = Survivor->Parts[RingIndex].Fairing;
		Config.Version = 1;
		Config.bLegacyShroud = false;
		Config.Petals = CosmFairing::NormalizePetals(Config.Petals);
	}
	// The custom vertical profile shell is released in petals; the interface
	// ring stays on the craft as a bare ring afterwards.
	for (const int32 RingIndex : ProfileRings)
	{
		if (!Survivor->Parts.IsValidIndex(RingIndex)) { continue; }
		FCosmFairingConfig& Config = Survivor->Parts[RingIndex].Fairing;
		Config.Version = 1;
		Config.bLegacyShroud = false;
		Config.Profile.Reset();
		Config.bProfileClosed = false;
		Config.ProfileCursor = -1;
		Config.Petals = CosmFairing::NormalizePetals(Config.Petals);
	}
	// A ring that carried explicit sections never keeps an implicit shroud.
	for (const int32 RingIndex : RingsWithSections)
	{
		if (!Survivor->Parts.IsValidIndex(RingIndex)) { continue; }
		FCosmFairingConfig& Config = Survivor->Parts[RingIndex].Fairing;
		Config.Version = 1;
		Config.bLegacyShroud = false;
		Config.Petals = CosmFairing::NormalizePetals(Config.Petals);
	}
	TArray<int32> SortedSections = SectionIndices;
	SortedSections.Sort([](const int32 A, const int32 B) { return A > B; });
	for (const int32 Index : SortedSections)
	{
		if (Survivor->Parts.IsValidIndex(Index)) { Survivor->Parts.RemoveAt(Index); }
	}
	CosmStructure::PruneLinks(*Survivor);
	VesselDefinition = Survivor;
	BuildModularAssembly();
	if (GEngine && IsPlayerControlled())
	{
		GEngine->AddOnScreenDebugMessage(-1, 4.0f, FColor::Cyan,
			FString::Printf(TEXT("FAIRING JETTISONED  %d petal(s) released; interface ring stays"), Spawned.Num()));
	}
	return true;
}
