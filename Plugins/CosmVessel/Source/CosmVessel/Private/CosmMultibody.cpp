#include "CosmMultibody.h"

namespace
{
	constexpr double MultibodyTiny = 1.0e-12;

	FVector VectorAt(const TArray<FVector>& Values, int32 Index)
	{
		return Values.IsValidIndex(Index) ? Values[Index] : FVector::ZeroVector;
	}

	FVector SafeNormalOr(const FVector& V, const FVector& Fallback)
	{
		if (V.SizeSquared() <= 1.0e-18)
		{
			return Fallback;
		}
		return V.GetSafeNormal();
	}

	bool FiniteVector(const FVector& V)
	{
		return FMath::IsFinite(V.X) && FMath::IsFinite(V.Y) && FMath::IsFinite(V.Z);
	}

	bool FiniteQuat(const FQuat& Q)
	{
		return FMath::IsFinite(Q.X) && FMath::IsFinite(Q.Y) && FMath::IsFinite(Q.Z) && FMath::IsFinite(Q.W);
	}

	FQuat NormalizedOrIdentity(const FQuat& Q)
	{
		FQuat Out = Q;
		if (!Out.IsNormalized())
		{
			Out.Normalize();
		}
		return Out;
	}

	void MakePerpendicularBasis(const FVector& AxisIn, FVector& OutU, FVector& OutV)
	{
		const FVector Axis = SafeNormalOr(AxisIn, FVector::UpVector);
		FVector U = FVector::CrossProduct(Axis, FVector::RightVector);
		if (U.SizeSquared() <= 1.0e-10)
		{
			U = FVector::CrossProduct(Axis, FVector::UpVector);
		}
		if (U.SizeSquared() <= 1.0e-10)
		{
			U = FVector::CrossProduct(Axis, FVector::ForwardVector);
		}
		OutU = SafeNormalOr(U, FVector::ForwardVector);
		OutV = SafeNormalOr(FVector::CrossProduct(Axis, OutU), FVector::RightVector);
	}

	struct FDsu
	{
		TArray<int32> Parent;

		void Init(int32 Count)
		{
			Parent.SetNum(Count);
			for (int32 I = 0; I < Count; ++I)
			{
				Parent[I] = I;
			}
		}

		int32 Find(int32 X)
		{
			int32 Root = X;
			while (Parent[Root] != Root)
			{
				Root = Parent[Root];
			}
			while (Parent[X] != X)
			{
				const int32 Next = Parent[X];
				Parent[X] = Root;
				X = Next;
			}
			return Root;
		}

		/** Always keep the smaller index as root so grouping stays deterministic. */
		void Unite(int32 A, int32 B)
		{
			A = Find(A);
			B = Find(B);
			if (A == B)
			{
				return;
			}
			if (A < B)
			{
				Parent[B] = A;
			}
			else
			{
				Parent[A] = B;
			}
		}
	};

	struct FCluster
	{
		TArray<int32> Members;
		FCosmVesselRigidBodyState State;
		/** Member reference origin and attitude in the cluster frame (constant during the step). */
		TArray<FVector> RelPos;
		TArray<FQuat> RelAtt;
	};

	struct FJointRowRange
	{
		int32 JointIndex = INDEX_NONE;
		int32 ClusterA = INDEX_NONE;
		int32 ClusterB = INDEX_NONE;
		int32 RowBegin = 0;
		int32 RowEnd = 0;
		FVector AnchorClusterA = FVector::ZeroVector;
		FVector AnchorClusterB = FVector::ZeroVector;
	};

	FCosmVesselRigidBodyState MergeBodiesInternal(
		const TArray<FCosmVesselRigidBodyState>& Source,
		const TArray<int32>& BodyIndices,
		bool bComReference)
	{
		FCosmVesselRigidBodyState Out;
		TArray<int32> Valid;
		for (const int32 Index : BodyIndices)
		{
			if (Source.IsValidIndex(Index) && !Valid.Contains(Index))
			{
				Valid.Add(Index);
			}
		}
		if (Valid.IsEmpty())
		{
			return Out;
		}
		if (Valid.Num() == 1 && !bComReference)
		{
			Out = Source[Valid[0]];
			Out.ClampAttitude();
			return Out;
		}
		const FCosmVesselRigidBodyState& Ref = Source[Valid[0]];
		const FQuat R0 = NormalizedOrIdentity(Ref.Attitude);
		const FQuat R0Inv = R0.Inverse();
		Out.Attitude = R0;
		Out.PositionM = Ref.PositionM;

		double TotalMass = 0.0;
		FVector MassMoment = FVector::ZeroVector;
		TArray<FVector> ComWorlds;
		TArray<FVector> ComLocalOffsets;
		TArray<double> Masses;
		ComWorlds.Reserve(Valid.Num());
		ComLocalOffsets.Reserve(Valid.Num());
		Masses.Reserve(Valid.Num());
		for (const int32 Index : Valid)
		{
			const FCosmVesselRigidBodyState& Body = Source[Index];
			const double Mass = FMath::Max(Body.MassKg, 0.0);
			const FVector ComWorld = Body.GetCenterOfMassPositionM();
			const FVector LocalOffset = R0Inv.RotateVector(ComWorld - Ref.PositionM);
			Masses.Add(Mass);
			ComWorlds.Add(ComWorld);
			ComLocalOffsets.Add(LocalOffset);
			TotalMass += Mass;
			MassMoment += Mass * LocalOffset;
		}
		if (TotalMass <= MultibodyTiny)
		{
			TotalMass = 1.0;
		}
		const FVector ComLocal = MassMoment / TotalMass;
		const FVector ComWorld = Ref.PositionM + R0.RotateVector(ComLocal);

		FCosmInertiaTensor Inertia;
		for (int32 K = 0; K < Valid.Num(); ++K)
		{
			const FCosmVesselRigidBodyState& Body = Source[Valid[K]];
			const FQuat Att = NormalizedOrIdentity(Body.Attitude);
			const FQuat Rel = (R0Inv * Att).GetNormalized();
			Inertia.Add(Body.InertiaLocalKgM2.RotatedBy(Rel));
			Inertia.AddParallelAxis(Masses[K], ComLocalOffsets[K] - ComLocal);
		}

		FVector LinearMomentum = FVector::ZeroVector;
		FVector AngularMomentum = FVector::ZeroVector;
		for (int32 K = 0; K < Valid.Num(); ++K)
		{
			const FCosmVesselRigidBodyState& Body = Source[Valid[K]];
			const FQuat Att = NormalizedOrIdentity(Body.Attitude);
			const FVector ComVelocity = Body.GetCenterOfMassVelocityMps();
			LinearMomentum += Masses[K] * ComVelocity;
			AngularMomentum += Att.RotateVector(
				Body.InertiaLocalKgM2.Multiply(Body.AngularVelocityLocalRadPerSec));
			AngularMomentum += Masses[K] * FVector::CrossProduct(ComWorlds[K] - ComWorld, ComVelocity);
		}

		Out.MassKg = TotalMass;
		Out.InertiaLocalKgM2 = Inertia;
		Out.InverseInertiaLocalKgM2 = Inertia.Inverse();
		const FVector AngularMomentumLocal = R0Inv.RotateVector(AngularMomentum);
		const FVector OmegaLocal = Out.InverseInertiaLocalKgM2.Multiply(AngularMomentumLocal);
		const FVector ComVelocity = LinearMomentum / TotalMass;
		Out.AngularVelocityLocalRadPerSec = OmegaLocal;
		if (bComReference)
		{
			// Solver-space state with the reference origin at the cluster COM.
			Out.PositionM = ComWorld;
			Out.CenterOfMassLocalM = FVector::ZeroVector;
			Out.LinearVelocityMps = ComVelocity;
		}
		else
		{
			Out.CenterOfMassLocalM = ComLocal;
			const FVector OmegaWorld = R0.RotateVector(OmegaLocal);
			const FVector ComOffsetWorld = R0.RotateVector(ComLocal);
			Out.LinearVelocityMps = ComVelocity - FVector::CrossProduct(OmegaWorld, ComOffsetWorld);
		}
		return Out;
	}
}

void CosmMultibody::ApplyJointReleaseImpulse(
	FCosmVesselRigidBodyState& BodyA, FCosmVesselRigidBodyState& BodyB,
	const FVector& AnchorLocalAM, const FVector& AnchorLocalBM,
	const FVector& ImpulseLocalANs)
{
	const FVector ImpulseWorld = BodyA.Attitude.RotateVector(ImpulseLocalANs);
	const FVector ImpulseLocalB = BodyB.Attitude.UnrotateVector(-ImpulseWorld);
	BodyA.ApplyImpulseAtPointLocal(ImpulseLocalANs, AnchorLocalAM);
	BodyB.ApplyImpulseAtPointLocal(ImpulseLocalB, AnchorLocalBM);
}

FCosmMultibodyJoint CosmMultibody::MakeJointFromStructure(
	const CosmStructure::FCosmJoint& Joint, int32 BodyA, int32 BodyB,
	const FVector& AnchorLocalAM, const FVector& AnchorLocalBM)
{
	FCosmMultibodyJoint Out;
	Out.BodyA = BodyA;
	Out.BodyB = BodyB;
	Out.Type = (Joint.bBrace && Joint.Type == CosmStructure::ECosmJointType::Weld)
		? CosmStructure::ECosmJointType::Brace
		: Joint.Type;
	Out.AnchorLocalAM = AnchorLocalAM;
	Out.AnchorLocalBM = AnchorLocalBM;
	Out.AxisLocalA = SafeNormalOr(Joint.LocalAxis, FVector::UpVector);
	Out.AxisLocalB = Out.AxisLocalA;
	Out.StiffnessNPerM = Joint.StiffnessNPerM;
	Out.DampingNsPerM = Joint.DampingNsPerM;
	Out.AngularStiffnessNmPerRad = Joint.AngularStiffnessNmPerRad;
	Out.AngularDampingNmsPerRad = Joint.AngularDampingNmsPerRad;
	Out.bLocked = Joint.bLocked;
	Out.bClosedLoop = Joint.bBrace || Out.Type == CosmStructure::ECosmJointType::Brace;
	return Out;
}

FVector CosmMultibody::BodyAngularMomentumAboutOrigin(const FCosmVesselRigidBodyState& Body)
{
	const FVector SpinWorld = Body.Attitude.RotateVector(
		Body.InertiaLocalKgM2.Multiply(Body.AngularVelocityLocalRadPerSec));
	return SpinWorld + Body.MassKg * FVector::CrossProduct(
		Body.GetCenterOfMassPositionM(), Body.GetCenterOfMassVelocityMps());
}

double CosmMultibody::BodyKineticEnergyJ(const FCosmVesselRigidBodyState& Body)
{
	const FVector VCom = Body.GetCenterOfMassVelocityMps();
	const FVector L = Body.InertiaLocalKgM2.Multiply(Body.AngularVelocityLocalRadPerSec);
	return 0.5 * Body.MassKg * VCom.SizeSquared()
		+ 0.5 * FVector::DotProduct(Body.AngularVelocityLocalRadPerSec, L);
}

// ---------------------------------------------------------------------------
// Joint factories
// ---------------------------------------------------------------------------

FCosmMultibodyJoint FCosmMultibodyJoint::MakeWeld(
	int32 BodyA, int32 BodyB, const FVector& AnchorLocalAM, const FVector& AnchorLocalBM)
{
	FCosmMultibodyJoint Out;
	Out.BodyA = BodyA;
	Out.BodyB = BodyB;
	Out.Type = CosmStructure::ECosmJointType::Weld;
	Out.AnchorLocalAM = AnchorLocalAM;
	Out.AnchorLocalBM = AnchorLocalBM;
	Out.bLocked = true;
	return Out;
}

FCosmMultibodyJoint FCosmMultibodyJoint::MakeFlexibleWeld(
	int32 BodyA, int32 BodyB, const FVector& AnchorLocalAM, const FVector& AnchorLocalBM,
	double LinearStiffnessNPerM, double LinearDampingNsPerM,
	double AngularStiffnessNmPerRad, double AngularDampingNmsPerRad)
{
	FCosmMultibodyJoint Out;
	Out.BodyA = BodyA;
	Out.BodyB = BodyB;
	Out.Type = CosmStructure::ECosmJointType::FlexibleWeld;
	Out.AnchorLocalAM = AnchorLocalAM;
	Out.AnchorLocalBM = AnchorLocalBM;
	Out.StiffnessNPerM = LinearStiffnessNPerM;
	Out.DampingNsPerM = LinearDampingNsPerM;
	Out.AngularStiffnessNmPerRad = AngularStiffnessNmPerRad > 0.0 ? AngularStiffnessNmPerRad : LinearStiffnessNPerM;
	Out.AngularDampingNmsPerRad = AngularDampingNmsPerRad > 0.0 ? AngularDampingNmsPerRad : LinearDampingNsPerM;
	Out.bLocked = true;
	return Out;
}

FCosmMultibodyJoint FCosmMultibodyJoint::MakeRevolute(
	int32 BodyA, int32 BodyB, const FVector& AnchorLocalAM, const FVector& AnchorLocalBM,
	const FVector& InAxisLocalA, const FVector& InAxisLocalB, bool bInLocked)
{
	FCosmMultibodyJoint Out;
	Out.BodyA = BodyA;
	Out.BodyB = BodyB;
	Out.Type = CosmStructure::ECosmJointType::Revolute;
	Out.AnchorLocalAM = AnchorLocalAM;
	Out.AnchorLocalBM = AnchorLocalBM;
	Out.AxisLocalA = SafeNormalOr(InAxisLocalA, FVector::UpVector);
	Out.AxisLocalB = SafeNormalOr(InAxisLocalB, FVector::UpVector);
	Out.bLocked = bInLocked;
	return Out;
}

FCosmMultibodyJoint FCosmMultibodyJoint::MakePrismatic(
	int32 BodyA, int32 BodyB, const FVector& AnchorLocalAM, const FVector& AnchorLocalBM,
	const FVector& InAxisLocalA, const FVector& InAxisLocalB, bool bInLocked)
{
	FCosmMultibodyJoint Out;
	Out.BodyA = BodyA;
	Out.BodyB = BodyB;
	Out.Type = CosmStructure::ECosmJointType::Prismatic;
	Out.AnchorLocalAM = AnchorLocalAM;
	Out.AnchorLocalBM = AnchorLocalBM;
	Out.AxisLocalA = SafeNormalOr(InAxisLocalA, FVector::UpVector);
	Out.AxisLocalB = SafeNormalOr(InAxisLocalB, FVector::UpVector);
	Out.bLocked = bInLocked;
	return Out;
}

FCosmMultibodyJoint FCosmMultibodyJoint::MakeSpherical(
	int32 BodyA, int32 BodyB, const FVector& AnchorLocalAM, const FVector& AnchorLocalBM)
{
	FCosmMultibodyJoint Out;
	Out.BodyA = BodyA;
	Out.BodyB = BodyB;
	Out.Type = CosmStructure::ECosmJointType::Spherical;
	Out.AnchorLocalAM = AnchorLocalAM;
	Out.AnchorLocalBM = AnchorLocalBM;
	Out.bLocked = true;
	return Out;
}

FCosmMultibodyJoint FCosmMultibodyJoint::MakeDocking(
	int32 BodyA, int32 BodyB, const FVector& AnchorLocalAM, const FVector& AnchorLocalBM,
	const FQuat& InRestRelativeRotation)
{
	FCosmMultibodyJoint Out;
	Out.BodyA = BodyA;
	Out.BodyB = BodyB;
	Out.Type = CosmStructure::ECosmJointType::Docking;
	Out.AnchorLocalAM = AnchorLocalAM;
	Out.AnchorLocalBM = AnchorLocalBM;
	Out.RestRelativeRotation = NormalizedOrIdentity(InRestRelativeRotation);
	Out.bLocked = true;
	return Out;
}

FCosmMultibodyJoint FCosmMultibodyJoint::MakeBrace(
	int32 BodyA, int32 BodyB, const FVector& AnchorLocalAM, const FVector& AnchorLocalBM,
	double InStiffnessNPerM, double InDampingNsPerM, double InRestLengthM)
{
	FCosmMultibodyJoint Out;
	Out.BodyA = BodyA;
	Out.BodyB = BodyB;
	Out.Type = CosmStructure::ECosmJointType::Brace;
	Out.AnchorLocalAM = AnchorLocalAM;
	Out.AnchorLocalBM = AnchorLocalBM;
	Out.StiffnessNPerM = InStiffnessNPerM;
	Out.DampingNsPerM = InDampingNsPerM;
	Out.RestLengthM = InRestLengthM;
	Out.bClosedLoop = true;
	Out.bLocked = true;
	return Out;
}

// ---------------------------------------------------------------------------
// System management
// ---------------------------------------------------------------------------

void FCosmMultibodySystem::WakeBody(int32 BodyIndex)
{
	if (!Bodies.IsValidIndex(BodyIndex))
	{
		return;
	}
	if (BodyIslandIndex.IsValidIndex(BodyIndex) && BodyIslandIndex[BodyIndex] != INDEX_NONE
		&& Islands.IsValidIndex(BodyIslandIndex[BodyIndex]))
	{
		for (const int32 Member : Islands[BodyIslandIndex[BodyIndex]].Bodies)
		{
			if (BodySleeping.IsValidIndex(Member))
			{
				BodySleeping[Member] = false;
			}
			if (SleepTimerSec.IsValidIndex(Member))
			{
				SleepTimerSec[Member] = 0.0;
			}
		}
		return;
	}
	if (BodySleeping.IsValidIndex(BodyIndex))
	{
		BodySleeping[BodyIndex] = false;
	}
	if (SleepTimerSec.IsValidIndex(BodyIndex))
	{
		SleepTimerSec[BodyIndex] = 0.0;
	}
}

void FCosmMultibodySystem::WakeAll()
{
	for (int32 I = 0; I < BodySleeping.Num(); ++I)
	{
		BodySleeping[I] = false;
	}
	for (int32 I = 0; I < SleepTimerSec.Num(); ++I)
	{
		SleepTimerSec[I] = 0.0;
	}
	for (FCosmMultibodyIsland& Island : Islands)
	{
		Island.bSleeping = false;
		Island.LowMotionSec = 0.0;
	}
}

void FCosmMultibodySystem::ResetSleepState()
{
	WakeAll();
	for (int32 I = 0; I < SleepAccelSnapshot.Num(); ++I)
	{
		SleepAccelSnapshot[I] = FVector::ZeroVector;
	}
	for (int32 I = 0; I < SleepTorqueSnapshot.Num(); ++I)
	{
		SleepTorqueSnapshot[I] = FVector::ZeroVector;
	}
}

int32 FCosmMultibodySystem::AddBody(const FCosmVesselRigidBodyState& Body)
{
	const int32 Index = Bodies.Add(Body);
	SleepTimerSec.Add(0.0);
	BodySleeping.Add(false);
	SleepAccelSnapshot.Add(FVector::ZeroVector);
	SleepTorqueSnapshot.Add(FVector::ZeroVector);
	Islands.Reset();
	BodyIslandIndex.Reset();
	bHasRailsHandoffSnapshot = false;
	RailsSnapshotLocalPositions.Reset();
	RailsSnapshotRelativeAttitudes.Reset();
	RailsLastHandoffPositions.Reset();
	return Index;
}

int32 FCosmMultibodySystem::AddJoint(const FCosmMultibodyJoint& InJoint)
{
	if (!Bodies.IsValidIndex(InJoint.BodyA) || !Bodies.IsValidIndex(InJoint.BodyB))
	{
		return INDEX_NONE;
	}
	FCosmMultibodyJoint Joint = InJoint;
	if (Joint.Id == INDEX_NONE)
	{
		Joint.Id = NextJointId;
	}
	NextJointId = FMath::Max(NextJointId, Joint.Id + 1);
	const FQuat AttA = NormalizedOrIdentity(Bodies[Joint.BodyA].Attitude);
	const FQuat AttB = NormalizedOrIdentity(Bodies[Joint.BodyB].Attitude);
	Joint.RestRelativeRotation = (AttA.Inverse() * AttB).GetNormalized();
	if (Joint.Type == CosmStructure::ECosmJointType::Brace && Joint.RestLengthM < 0.0)
	{
		const FVector WorldA = Bodies[Joint.BodyA].PositionM + AttA.RotateVector(Joint.AnchorLocalAM);
		const FVector WorldB = Bodies[Joint.BodyB].PositionM + AttB.RotateVector(Joint.AnchorLocalBM);
		Joint.RestLengthM = FVector::Dist(WorldA, WorldB);
	}
	Islands.Reset();
	BodyIslandIndex.Reset();
	bHasRailsHandoffSnapshot = false;
	RailsSnapshotLocalPositions.Reset();
	RailsSnapshotRelativeAttitudes.Reset();
	RailsLastHandoffPositions.Reset();
	return Joints.Add(Joint);
}

int32 FCosmMultibodySystem::AddWeldJoint(
	int32 BodyA, int32 BodyB, const FVector& AnchorLocalAM, const FVector& AnchorLocalBM)
{
	return AddJoint(FCosmMultibodyJoint::MakeWeld(BodyA, BodyB, AnchorLocalAM, AnchorLocalBM));
}

int32 FCosmMultibodySystem::AddFlexibleWeldJoint(
	int32 BodyA, int32 BodyB, const FVector& AnchorLocalAM, const FVector& AnchorLocalBM,
	double LinearStiffnessNPerM, double LinearDampingNsPerM,
	double AngularStiffnessNmPerRad, double AngularDampingNmsPerRad)
{
	return AddJoint(FCosmMultibodyJoint::MakeFlexibleWeld(BodyA, BodyB,
		AnchorLocalAM, AnchorLocalBM, LinearStiffnessNPerM, LinearDampingNsPerM,
		AngularStiffnessNmPerRad, AngularDampingNmsPerRad));
}

int32 FCosmMultibodySystem::AddRevoluteJoint(
	int32 BodyA, int32 BodyB, const FVector& AnchorLocalAM, const FVector& AnchorLocalBM,
	const FVector& AxisLocalA, const FVector& AxisLocalB, bool bLocked)
{
	return AddJoint(FCosmMultibodyJoint::MakeRevolute(BodyA, BodyB,
		AnchorLocalAM, AnchorLocalBM, AxisLocalA, AxisLocalB, bLocked));
}

int32 FCosmMultibodySystem::AddPrismaticJoint(
	int32 BodyA, int32 BodyB, const FVector& AnchorLocalAM, const FVector& AnchorLocalBM,
	const FVector& AxisLocalA, const FVector& AxisLocalB, bool bLocked)
{
	return AddJoint(FCosmMultibodyJoint::MakePrismatic(BodyA, BodyB,
		AnchorLocalAM, AnchorLocalBM, AxisLocalA, AxisLocalB, bLocked));
}

int32 FCosmMultibodySystem::AddSphericalJoint(
	int32 BodyA, int32 BodyB, const FVector& AnchorLocalAM, const FVector& AnchorLocalBM)
{
	return AddJoint(FCosmMultibodyJoint::MakeSpherical(BodyA, BodyB, AnchorLocalAM, AnchorLocalBM));
}

int32 FCosmMultibodySystem::AddDockingJoint(
	int32 BodyA, int32 BodyB, const FVector& AnchorLocalAM, const FVector& AnchorLocalBM,
	const FQuat& RestRelativeRotation)
{
	return AddJoint(FCosmMultibodyJoint::MakeDocking(BodyA, BodyB,
		AnchorLocalAM, AnchorLocalBM, RestRelativeRotation));
}

int32 FCosmMultibodySystem::AddBraceJoint(
	int32 BodyA, int32 BodyB, const FVector& AnchorLocalAM, const FVector& AnchorLocalBM,
	double StiffnessNPerM, double DampingNsPerM, double RestLengthM)
{
	return AddJoint(FCosmMultibodyJoint::MakeBrace(BodyA, BodyB,
		AnchorLocalAM, AnchorLocalBM, StiffnessNPerM, DampingNsPerM, RestLengthM));
}

int32 FCosmMultibodySystem::BuildIslands(const TArray<FCosmContactManifold>& Manifolds)
{
	Islands.Reset();
	BodyIslandIndex.Reset();
	const int32 Count = Bodies.Num();
	BodyIslandIndex.Init(INDEX_NONE, Count);
	if (Count == 0)
	{
		return 0;
	}
	FDsu Dsu;
	Dsu.Init(Count);
	for (const FCosmMultibodyJoint& Joint : Joints)
	{
		if (Bodies.IsValidIndex(Joint.BodyA) && Bodies.IsValidIndex(Joint.BodyB))
		{
			Dsu.Unite(Joint.BodyA, Joint.BodyB);
		}
	}
	for (const FCosmContactManifold& Manifold : Manifolds)
	{
		if (!Bodies.IsValidIndex(Manifold.BodyA))
		{
			continue;
		}
		if (Manifold.BodyB != INDEX_NONE && Bodies.IsValidIndex(Manifold.BodyB))
		{
			Dsu.Unite(Manifold.BodyA, Manifold.BodyB);
		}
	}

	TArray<int32> RootToIsland;
	RootToIsland.Init(INDEX_NONE, Count);
	for (int32 BodyIndex = 0; BodyIndex < Count; ++BodyIndex)
	{
		const int32 Root = Dsu.Find(BodyIndex);
		int32 IslandIndex = RootToIsland[Root];
		if (IslandIndex == INDEX_NONE)
		{
			IslandIndex = Islands.Num();
			RootToIsland[Root] = IslandIndex;
			Islands.AddDefaulted();
		}
		FCosmMultibodyIsland& Island = Islands[IslandIndex];
		Island.Bodies.Add(BodyIndex);
		BodyIslandIndex[BodyIndex] = IslandIndex;
	}
	for (int32 JointIndex = 0; JointIndex < Joints.Num(); ++JointIndex)
	{
		const FCosmMultibodyJoint& Joint = Joints[JointIndex];
		if (!Bodies.IsValidIndex(Joint.BodyA))
		{
			continue;
		}
		const int32 IslandIndex = BodyIslandIndex[Joint.BodyA];
		if (IslandIndex == INDEX_NONE)
		{
			continue;
		}
		if (Joint.BodyB != INDEX_NONE && Bodies.IsValidIndex(Joint.BodyB)
			&& Dsu.Find(Joint.BodyB) != Dsu.Find(Joint.BodyA))
		{
			continue;
		}
		Islands[IslandIndex].Joints.Add(JointIndex);
	}
	for (int32 ManifoldIndex = 0; ManifoldIndex < Manifolds.Num(); ++ManifoldIndex)
	{
		const FCosmContactManifold& Manifold = Manifolds[ManifoldIndex];
		if (!Bodies.IsValidIndex(Manifold.BodyA))
		{
			continue;
		}
		const int32 IslandIndex = BodyIslandIndex[Manifold.BodyA];
		if (IslandIndex == INDEX_NONE)
		{
			continue;
		}
		if (Manifold.BodyB != INDEX_NONE && Bodies.IsValidIndex(Manifold.BodyB)
			&& Dsu.Find(Manifold.BodyB) != Dsu.Find(Manifold.BodyA))
		{
			continue;
		}
		Islands[IslandIndex].Contacts.Add(ManifoldIndex);
	}
	for (FCosmMultibodyIsland& Island : Islands)
	{
		bool bAllSleeping = true;
		double MinTimer = TNumericLimits<double>::Max();
		double MaxSpeed = 0.0;
		double MaxSpeedRad = 0.0;
		for (const int32 BodyIndex : Island.Bodies)
		{
			const bool bSleeping = BodySleeping.IsValidIndex(BodyIndex) ? BodySleeping[BodyIndex] : false;
			if (!bSleeping)
			{
				bAllSleeping = false;
			}
			const double Timer = SleepTimerSec.IsValidIndex(BodyIndex) ? SleepTimerSec[BodyIndex] : 0.0;
			MinTimer = FMath::Min(MinTimer, Timer);
			if (Bodies.IsValidIndex(BodyIndex))
			{
				MaxSpeed = FMath::Max(MaxSpeed, Bodies[BodyIndex].GetCenterOfMassVelocityMps().Size());
				MaxSpeedRad = FMath::Max(MaxSpeedRad, Bodies[BodyIndex].AngularVelocityLocalRadPerSec.Size());
			}
		}
		Island.bSleeping = bAllSleeping && !Island.Bodies.IsEmpty();
		Island.LowMotionSec = Island.Bodies.IsEmpty() ? 0.0 : MinTimer;
		Island.MaxLinearSpeedMps = MaxSpeed;
		Island.MaxAngularSpeedRadPerSec = MaxSpeedRad;
	}
	return Islands.Num();
}

FCosmVesselRigidBodyState FCosmMultibodySystem::MergeBodies(const TArray<int32>& BodyIndices) const
{
	return MergeBodiesInternal(Bodies, BodyIndices, false);
}

bool FCosmMultibodySystem::ReleaseJointWithImpulse(
	int32 JointIndex, const FVector& ImpulseLocalANs, bool bRemoveJoint)
{
	if (!Joints.IsValidIndex(JointIndex))
	{
		return false;
	}
	const FCosmMultibodyJoint Joint = Joints[JointIndex];
	if (!Bodies.IsValidIndex(Joint.BodyA) || !Bodies.IsValidIndex(Joint.BodyB))
	{
		return false;
	}
	CosmMultibody::ApplyJointReleaseImpulse(
		Bodies[Joint.BodyA], Bodies[Joint.BodyB],
		Joint.AnchorLocalAM, Joint.AnchorLocalBM, ImpulseLocalANs);
	WakeBody(Joint.BodyA);
	WakeBody(Joint.BodyB);
	if (bRemoveJoint)
	{
		Joints.RemoveAt(JointIndex);
		Islands.Reset();
		BodyIslandIndex.Reset();
		bHasRailsHandoffSnapshot = false;
		RailsSnapshotLocalPositions.Reset();
		RailsSnapshotRelativeAttitudes.Reset();
		RailsLastHandoffPositions.Reset();
	}
	return true;
}

FCosmMultibodySplitResult FCosmMultibodySystem::BreakJointsAndSplit(
	const TArray<int32>& JointIndices, bool bRemoveJoints)
{
	FCosmMultibodySplitResult Result;
	const int32 BodyCount = Bodies.Num();
	if (BodyCount == 0)
	{
		Result.bConserved = true;
		return Result;
	}
	TArray<bool> FailedFlags;
	FailedFlags.Init(false, Joints.Num());
	for (const int32 JointIndex : JointIndices)
	{
		if (Joints.IsValidIndex(JointIndex) && !FailedFlags[JointIndex])
		{
			FailedFlags[JointIndex] = true;
			Result.RemovedJoints.Add(JointIndex);
		}
	}
	Result.RemovedJoints.Sort();

	double MassBefore = 0.0;
	FVector LinearBefore = FVector::ZeroVector;
	FVector AngularBefore = FVector::ZeroVector;
	double LinearScale = 0.0;
	double AngularScale = 0.0;
	for (const FCosmVesselRigidBodyState& Body : Bodies)
	{
		const double Mass = FMath::Max(Body.MassKg, 0.0);
		const FVector Com = Body.GetCenterOfMassPositionM();
		const FVector Velocity = Body.GetCenterOfMassVelocityMps();
		const FVector Spin = NormalizedOrIdentity(Body.Attitude).RotateVector(
			Body.InertiaLocalKgM2.Multiply(Body.AngularVelocityLocalRadPerSec));
		const FVector Orbital = FVector::CrossProduct(Com, Mass * Velocity);
		MassBefore += Mass;
		LinearBefore += Mass * Velocity;
		AngularBefore += Spin + Orbital;
		LinearScale += Mass * Velocity.Size();
		AngularScale += Spin.Size() + Orbital.Size();
	}

	FDsu Dsu;
	Dsu.Init(BodyCount);
	for (int32 JointIndex = 0; JointIndex < Joints.Num(); ++JointIndex)
	{
		if (FailedFlags.IsValidIndex(JointIndex) && FailedFlags[JointIndex])
		{
			continue;
		}
		const FCosmMultibodyJoint& Joint = Joints[JointIndex];
		if (Bodies.IsValidIndex(Joint.BodyA) && Bodies.IsValidIndex(Joint.BodyB))
		{
			Dsu.Unite(Joint.BodyA, Joint.BodyB);
		}
	}

	TArray<int32> RootToComponent;
	RootToComponent.Init(INDEX_NONE, BodyCount);
	for (int32 BodyIndex = 0; BodyIndex < BodyCount; ++BodyIndex)
	{
		const int32 Root = Dsu.Find(BodyIndex);
		int32 ComponentIndex = RootToComponent[Root];
		if (ComponentIndex == INDEX_NONE)
		{
			ComponentIndex = Result.Components.Num();
			RootToComponent[Root] = ComponentIndex;
			Result.Components.AddDefaulted();
		}
		Result.Components[ComponentIndex].Bodies.Add(BodyIndex);
	}

	double MassAfter = 0.0;
	FVector LinearAfter = FVector::ZeroVector;
	FVector AngularAfter = FVector::ZeroVector;
	for (FCosmMultibodyComponent& Component : Result.Components)
	{
		Component.State = MergeBodiesInternal(Bodies, Component.Bodies, true);
		const double Mass = FMath::Max(Component.State.MassKg, 0.0);
		const FVector Velocity = Component.State.LinearVelocityMps;
		const FVector Com = Component.State.PositionM;
		const FVector Spin = NormalizedOrIdentity(Component.State.Attitude).RotateVector(
			Component.State.InertiaLocalKgM2.Multiply(Component.State.AngularVelocityLocalRadPerSec));
		MassAfter += Mass;
		LinearAfter += Mass * Velocity;
		AngularAfter += Spin + FVector::CrossProduct(Com, Mass * Velocity);
	}
	Result.MassError = FMath::Abs(MassAfter - MassBefore) / FMath::Max(1.0, MassBefore);
	Result.LinearMomentumError = (LinearAfter - LinearBefore).Size() / FMath::Max(1.0, LinearScale);
	Result.AngularMomentumError = (AngularAfter - AngularBefore).Size() / FMath::Max(1.0, AngularScale);
	Result.bConserved = Result.MassError <= 1.0e-8
		&& Result.LinearMomentumError <= 1.0e-8
		&& Result.AngularMomentumError <= 1.0e-8;

	if (bRemoveJoints && !Result.RemovedJoints.IsEmpty())
	{
		for (int32 I = Result.RemovedJoints.Num() - 1; I >= 0; --I)
		{
			const int32 JointIndex = Result.RemovedJoints[I];
			if (Joints.IsValidIndex(JointIndex))
			{
				Joints.RemoveAt(JointIndex);
			}
		}
	}
	WakeAll();
	Islands.Reset();
	BodyIslandIndex.Reset();
	bHasRailsHandoffSnapshot = false;
	RailsSnapshotLocalPositions.Reset();
	RailsSnapshotRelativeAttitudes.Reset();
	RailsLastHandoffPositions.Reset();
	return Result;
}

FCosmMultibodyHandoffReport FCosmMultibodySystem::PrepareRailsHandoff(
	double MaxRelativeSpeedMps, double MaxRelativeAngularSpeedRadPerSec)
{
	FCosmMultibodyHandoffReport Report;
	const int32 Count = Bodies.Num();
	Report.Bodies = Count;
	if (Count == 0)
	{
		Report.bStable = true;
		Report.Cycles = RailsHandoffCycles;
		return Report;
	}
	TArray<int32> AllBodies;
	AllBodies.Reserve(Count);
	for (int32 I = 0; I < Count; ++I)
	{
		AllBodies.Add(I);
	}
	const FCosmVesselRigidBodyState Common = MergeBodiesInternal(Bodies, AllBodies, true);
	const FQuat CommonAttitude = NormalizedOrIdentity(Common.Attitude);
	const FVector CommonComPosition = Common.PositionM;
	const FVector CommonComVelocity = Common.LinearVelocityMps;
	const FVector OmegaWorld = CommonAttitude.RotateVector(Common.AngularVelocityLocalRadPerSec);

	TArray<FVector> LocalPositions;
	TArray<FQuat> RelativeAttitudes;
	LocalPositions.Reserve(Count);
	RelativeAttitudes.Reserve(Count);
	double MaxRelativeSpeed = 0.0;
	double MaxRelativeAngular = 0.0;
	for (int32 I = 0; I < Count; ++I)
	{
		const FCosmVesselRigidBodyState& Body = Bodies[I];
		const FVector BodyComPosition = Body.GetCenterOfMassPositionM();
		const FVector RigidComVelocity = CommonComVelocity
			+ FVector::CrossProduct(OmegaWorld, BodyComPosition - CommonComPosition);
		const FVector ComVelocity = Body.GetCenterOfMassVelocityMps();
		const FVector BodyOmega = NormalizedOrIdentity(Body.Attitude).RotateVector(
			Body.AngularVelocityLocalRadPerSec);
		MaxRelativeSpeed = FMath::Max(MaxRelativeSpeed, (ComVelocity - RigidComVelocity).Size());
		MaxRelativeAngular = FMath::Max(MaxRelativeAngular, (BodyOmega - OmegaWorld).Size());
		LocalPositions.Add(CommonAttitude.UnrotateVector(Body.PositionM - CommonComPosition));
		RelativeAttitudes.Add((CommonAttitude.Inverse() * NormalizedOrIdentity(Body.Attitude)).GetNormalized());
	}
	Report.MaxRelativeSpeedMps = MaxRelativeSpeed;
	Report.MaxRelativeAngularSpeedRadPerSec = MaxRelativeAngular;
	Report.bStable = MaxRelativeSpeed <= MaxRelativeSpeedMps
		&& MaxRelativeAngular <= MaxRelativeAngularSpeedRadPerSec;
	RailsSnapshotLocalPositions = MoveTemp(LocalPositions);
	RailsSnapshotRelativeAttitudes = MoveTemp(RelativeAttitudes);
	RailsLastHandoffPositions.SetNum(Count);
	for (int32 I = 0; I < Count; ++I)
	{
		RailsLastHandoffPositions[I] = Bodies[I].PositionM;
	}
	bHasRailsHandoffSnapshot = true;

	// Snap every body to the common rigid motion (positions stay fixed). The
	// merged state already carries the system linear/angular momentum, so the
	// projection conserves both while removing internal relative velocity.
	for (int32 I = 0; I < Count; ++I)
	{
		FCosmVesselRigidBodyState& Body = Bodies[I];
		const FQuat Attitude = NormalizedOrIdentity(Body.Attitude);
		const FVector ComArm = Attitude.RotateVector(Body.CenterOfMassLocalM);
		const FVector ComPosition = Body.PositionM + ComArm;
		const FVector ComVelocity = CommonComVelocity
			+ FVector::CrossProduct(OmegaWorld, ComPosition - CommonComPosition);
		Body.LinearVelocityMps = ComVelocity - FVector::CrossProduct(OmegaWorld, ComArm);
		Body.AngularVelocityLocalRadPerSec = Attitude.UnrotateVector(OmegaWorld);
	}
	WakeAll();
	Islands.Reset();
	BodyIslandIndex.Reset();
	Report.Cycles = RailsHandoffCycles;
	Report.PositionCorrectionM = 0.0;
	return Report;
}

FCosmMultibodyHandoffReport FCosmMultibodySystem::ResumeRailsHandoff(
	const FVector& CommonComPositionM, const FVector& CommonComVelocityMps,
	const FQuat& CommonAttitude, const FVector& CommonAngularVelocityLocalRadPerSec)
{
	FCosmMultibodyHandoffReport Report;
	const int32 Count = Bodies.Num();
	Report.Bodies = Count;
	if (!bHasRailsHandoffSnapshot || Count == 0
		|| RailsSnapshotLocalPositions.Num() != Count
		|| RailsSnapshotRelativeAttitudes.Num() != Count
		|| !FiniteVector(CommonComPositionM) || !FiniteVector(CommonComVelocityMps)
		|| !FiniteVector(CommonAngularVelocityLocalRadPerSec) || !FiniteQuat(CommonAttitude))
	{
		return Report;
	}
	const FQuat NewAttitude = CommonAttitude.GetNormalized();
	const FVector OmegaWorld = NewAttitude.RotateVector(CommonAngularVelocityLocalRadPerSec);
	double PositionCorrection = 0.0;
	for (int32 I = 0; I < Count; ++I)
	{
		const FQuat BodyAttitude = (NewAttitude * RailsSnapshotRelativeAttitudes[I]).GetNormalized();
		const FVector BodyPosition = CommonComPositionM
			+ NewAttitude.RotateVector(RailsSnapshotLocalPositions[I]);
		const FVector ReferenceVelocity = CommonComVelocityMps
			+ FVector::CrossProduct(OmegaWorld, BodyPosition - CommonComPositionM);
		if (RailsLastHandoffPositions.IsValidIndex(I))
		{
			PositionCorrection = FMath::Max(PositionCorrection,
				(BodyPosition - RailsLastHandoffPositions[I]).Size());
		}
		Bodies[I].PositionM = BodyPosition;
		Bodies[I].Attitude = BodyAttitude;
		Bodies[I].LinearVelocityMps = ReferenceVelocity;
		Bodies[I].AngularVelocityLocalRadPerSec = BodyAttitude.UnrotateVector(OmegaWorld);
		if (RailsLastHandoffPositions.IsValidIndex(I))
		{
			RailsLastHandoffPositions[I] = BodyPosition;
		}
	}
	WakeAll();
	Islands.Reset();
	BodyIslandIndex.Reset();
	++RailsHandoffCycles;
	Report.bStable = true;
	Report.PositionCorrectionM = PositionCorrection;
	Report.Cycles = RailsHandoffCycles;
	return Report;
}

// ---------------------------------------------------------------------------
// Step
// ---------------------------------------------------------------------------

FCosmMultibodyStepResult FCosmMultibodySystem::Step(
	double StepSec,
	const TArray<FVector>& ExternalAccelWorldMps2,
	const TArray<FVector>& ExternalTorqueLocalNm)
{
	TArray<FCosmContactManifold> NoManifolds;
	return Step(StepSec, ExternalAccelWorldMps2, ExternalTorqueLocalNm, NoManifolds);
}

FCosmMultibodyStepResult FCosmMultibodySystem::Step(double StepSec)
{
	const TArray<FVector> NoLoads;
	return Step(StepSec, NoLoads, NoLoads);
}

FCosmMultibodyStepResult FCosmMultibodySystem::Step(
	double StepSec,
	const TArray<FVector>& ExternalAccelWorldMps2,
	const TArray<FVector>& ExternalTorqueLocalNm,
	TArray<FCosmContactManifold>& Manifolds)
{
	FCosmMultibodyStepResult Result;
	ExecuteStep(StepSec, ExternalAccelWorldMps2, ExternalTorqueLocalNm, Manifolds, Result);
	return Result;
}

void FCosmMultibodySystem::ExecuteStep(
	double StepSec,
	const TArray<FVector>& ExternalAccelWorldMps2,
	const TArray<FVector>& ExternalTorqueLocalNm,
	TArray<FCosmContactManifold>& Manifolds,
	FCosmMultibodyStepResult& Result)
{
	if (!(StepSec > 0.0) || !FMath::IsFinite(StepSec))
	{
		return;
	}
	const int32 BodyCount = Bodies.Num();
	while (SleepTimerSec.Num() < BodyCount) { SleepTimerSec.Add(0.0); }
	while (BodySleeping.Num() < BodyCount) { BodySleeping.Add(false); }
	while (SleepAccelSnapshot.Num() < BodyCount) { SleepAccelSnapshot.Add(FVector::ZeroVector); }
	while (SleepTorqueSnapshot.Num() < BodyCount) { SleepTorqueSnapshot.Add(FVector::ZeroVector); }

	Result.BodyForces.SetNum(BodyCount);
	Result.JointReactions.SetNum(Joints.Num());
	for (int32 JointIndex = 0; JointIndex < Joints.Num(); ++JointIndex)
	{
		FCosmJointReaction& Reaction = Result.JointReactions[JointIndex];
		Reaction.JointIndex = JointIndex;
		Reaction.JointId = Joints[JointIndex].Id;
		Reaction.BodyA = Joints[JointIndex].BodyA;
		Reaction.BodyB = Joints[JointIndex].BodyB;
	}

	// 1. Islands and wake state.
	BuildIslands(Manifolds);
	if (!Options.bEnableSleeping)
	{
		for (int32 I = 0; I < BodyCount; ++I)
		{
			BodySleeping[I] = false;
			SleepTimerSec[I] = 0.0;
		}
	}
	else
	{
		for (int32 I = 0; I < BodyCount; ++I)
		{
			if (!BodySleeping[I])
			{
				continue;
			}
			const FVector Accel = VectorAt(ExternalAccelWorldMps2, I);
			const FVector Torque = VectorAt(ExternalTorqueLocalNm, I);
			if (!Accel.Equals(SleepAccelSnapshot[I], 1.0e-9)
				|| !Torque.Equals(SleepTorqueSnapshot[I], 1.0e-9))
			{
				WakeBody(I);
			}
		}
	}
	// An awake body wakes the sleeping members of its island (joints, then contacts).
	for (const FCosmMultibodyIsland& Island : Islands)
	{
		bool bAnyAwake = false;
		bool bAnySleep = false;
		for (const int32 BodyIndex : Island.Bodies)
		{
			if (BodySleeping[BodyIndex]) { bAnySleep = true; } else { bAnyAwake = true; }
		}
		if (bAnyAwake && bAnySleep)
		{
			for (const int32 BodyIndex : Island.Bodies)
			{
				BodySleeping[BodyIndex] = false;
				SleepTimerSec[BodyIndex] = 0.0;
			}
		}
	}
	for (const FCosmContactManifold& Manifold : Manifolds)
	{
		if (Manifold.Points.IsEmpty())
		{
			continue;
		}
		if (!Bodies.IsValidIndex(Manifold.BodyA) || Manifold.BodyB == INDEX_NONE
			|| !Bodies.IsValidIndex(Manifold.BodyB))
		{
			continue;
		}
		if (!BodySleeping[Manifold.BodyA] && BodySleeping[Manifold.BodyB])
		{
			WakeBody(Manifold.BodyB);
		}
		else if (BodySleeping[Manifold.BodyA] && !BodySleeping[Manifold.BodyB])
		{
			WakeBody(Manifold.BodyA);
		}
	}
	BuildIslands(Manifolds);

	TArray<int32> AwakeBodies;
	AwakeBodies.Reserve(BodyCount);
	for (int32 I = 0; I < BodyCount; ++I)
	{
		if (!BodySleeping[I])
		{
			AwakeBodies.Add(I);
		}
	}
	if (AwakeBodies.IsEmpty())
	{
		for (FCosmMultibodyIsland& Island : Islands)
		{
			Island.bSleeping = true;
		}
		Result.IslandCount = Islands.Num();
		Result.SleepingBodyCount = BodyCount;
		Result.Islands = Islands;
		return;
	}

	// 2. Merge rigid clusters over awake bodies.
	FDsu ClusterDsu;
	ClusterDsu.Init(BodyCount);
	if (Options.bMergeRigidClusters)
	{
		for (const FCosmMultibodyJoint& Joint : Joints)
		{
			if (!Joint.IsRigidClusterEdge())
			{
				continue;
			}
			if (!Bodies.IsValidIndex(Joint.BodyA) || !Bodies.IsValidIndex(Joint.BodyB))
			{
				continue;
			}
			if (BodySleeping[Joint.BodyA] || BodySleeping[Joint.BodyB])
			{
				continue;
			}
			ClusterDsu.Unite(Joint.BodyA, Joint.BodyB);
		}
	}
	TArray<int32> BodyToCluster;
	BodyToCluster.Init(INDEX_NONE, BodyCount);
	TArray<int32> RootToCluster;
	RootToCluster.Init(INDEX_NONE, BodyCount);
	TArray<FCluster> Clusters;
	for (const int32 BodyIndex : AwakeBodies)
	{
		const int32 Root = ClusterDsu.Find(BodyIndex);
		int32 ClusterIndex = RootToCluster[Root];
		if (ClusterIndex == INDEX_NONE)
		{
			ClusterIndex = Clusters.Num();
			RootToCluster[Root] = ClusterIndex;
			Clusters.AddDefaulted();
		}
		Clusters[ClusterIndex].Members.Add(BodyIndex);
		BodyToCluster[BodyIndex] = ClusterIndex;
	}
	for (FCluster& Cluster : Clusters)
	{
		// Solve every cluster in a COM-referenced frame so uniform external
		// accelerations integrate exactly and no offset kinematics are needed.
		Cluster.State = MergeBodiesInternal(Bodies, Cluster.Members, true);
		Cluster.State.ClampAttitude();
		const FQuat ClusterAttInv = Cluster.State.Attitude.Inverse();
		for (const int32 Member : Cluster.Members)
		{
			const FCosmVesselRigidBodyState& Body = Bodies[Member];
			Cluster.RelPos.Add(ClusterAttInv.RotateVector(Body.PositionM - Cluster.State.PositionM));
			Cluster.RelAtt.Add((ClusterAttInv * NormalizedOrIdentity(Body.Attitude)).GetNormalized());
		}
	}

	TArray<FCosmVesselRigidBodyState> WorkingStates;
	WorkingStates.SetNum(Clusters.Num());
	for (int32 C = 0; C < Clusters.Num(); ++C)
	{
		WorkingStates[C] = Clusters[C].State;
		WorkingStates[C].ClampAttitude();
	}
	TArray<FCosmVesselRigidBodyState*> WorkingPointers;
	WorkingPointers.Reserve(Clusters.Num());
	for (int32 C = 0; C < Clusters.Num(); ++C)
	{
		WorkingPointers.Add(&WorkingStates[C]);
	}

	// 3. Aggregate external loads per cluster (force = m * a at each original COM).
	TArray<FVector> WorkingAccel;
	TArray<FVector> WorkingTorque;
	WorkingAccel.SetNumZeroed(Clusters.Num());
	WorkingTorque.SetNumZeroed(Clusters.Num());
	for (int32 C = 0; C < Clusters.Num(); ++C)
	{
		const FCosmVesselRigidBodyState& ClusterState = WorkingStates[C];
		const FVector ClusterCom = ClusterState.GetCenterOfMassPositionM();
		FVector ForceTotal = FVector::ZeroVector;
		FVector TorqueTotal = FVector::ZeroVector;
		for (const int32 Member : Clusters[C].Members)
		{
			const FCosmVesselRigidBodyState& Body = Bodies[Member];
			const FVector Accel = VectorAt(ExternalAccelWorldMps2, Member);
			const FVector TorqueLocal = VectorAt(ExternalTorqueLocalNm, Member);
			const FVector Force = Body.MassKg * Accel;
			const FVector TorqueWorld = NormalizedOrIdentity(Body.Attitude).RotateVector(TorqueLocal);
			const FVector Com = Body.GetCenterOfMassPositionM();
			ForceTotal += Force;
			TorqueTotal += TorqueWorld + FVector::CrossProduct(Com - ClusterCom, Force);
			Result.BodyForces[Member].ExternalForceWorldN = Force;
			Result.BodyForces[Member].ExternalTorqueWorldNm = TorqueWorld;
		}
		const double SafeMass = FMath::Max(ClusterState.MassKg, 1.0e-9);
		WorkingAccel[C] = ForceTotal / SafeMass;
		WorkingTorque[C] = ClusterState.Attitude.UnrotateVector(TorqueTotal);
	}

	// 4. Remap contacts into cluster body indices and local anchors.
	TArray<FCosmContactManifold> WorkingManifolds;
	WorkingManifolds.Reserve(Manifolds.Num());
	for (const FCosmContactManifold& Manifold : Manifolds)
	{
		if (!Bodies.IsValidIndex(Manifold.BodyA) || BodyToCluster[Manifold.BodyA] == INDEX_NONE)
		{
			continue;
		}
		if (Manifold.BodyB != INDEX_NONE
			&& (!Bodies.IsValidIndex(Manifold.BodyB) || BodyToCluster[Manifold.BodyB] == INDEX_NONE))
		{
			continue;
		}
		const int32 ClusterA = BodyToCluster[Manifold.BodyA];
		const int32 ClusterB = Manifold.BodyB != INDEX_NONE ? BodyToCluster[Manifold.BodyB] : INDEX_NONE;
		if (ClusterB != INDEX_NONE && ClusterB == ClusterA)
		{
			continue;
		}
		FCosmContactManifold Working = Manifold;
		Working.BodyA = ClusterA;
		Working.BodyB = ClusterB;
		const FCosmVesselRigidBodyState& OrigA = Bodies[Manifold.BodyA];
		const FCosmVesselRigidBodyState& WorkA = WorkingStates[ClusterA];
		for (FCosmContactPoint& Point : Working.Points)
		{
			const FVector WorldA = OrigA.PositionM + OrigA.Attitude.RotateVector(Point.PointLocalM);
			Point.PointLocalM = WorkA.Attitude.UnrotateVector(WorldA - WorkA.PositionM);
			if (ClusterB != INDEX_NONE)
			{
				const FCosmVesselRigidBodyState& OrigB = Bodies[Manifold.BodyB];
				const FCosmVesselRigidBodyState& WorkB = WorkingStates[ClusterB];
				const FVector WorldB = OrigB.PositionM + OrigB.Attitude.RotateVector(Point.PointLocalBM);
				Point.PointLocalBM = WorkB.Attitude.UnrotateVector(WorldB - WorkB.PositionM);
			}
		}
		WorkingManifolds.Add(MoveTemp(Working));
	}

	// 5. Build joint rows between distinct clusters.
	TArray<FCosmConstraintRow> Rows;
	TArray<FJointRowRange> Ranges;
	int32 NextBlockGroup = 0;
	auto NewBlockGroup = [&NextBlockGroup]() { return NextBlockGroup++; };
	const FVector WorldAxes[3] = { FVector::ForwardVector, FVector::RightVector, FVector::UpVector };

	for (int32 JointIndex = 0; JointIndex < Joints.Num(); ++JointIndex)
	{
		const FCosmMultibodyJoint& Joint = Joints[JointIndex];
		if (!Bodies.IsValidIndex(Joint.BodyA) || !Bodies.IsValidIndex(Joint.BodyB))
		{
			continue;
		}
		if (BodySleeping[Joint.BodyA] || BodySleeping[Joint.BodyB])
		{
			continue;
		}
		if (Joint.Type == CosmStructure::ECosmJointType::DecouplerLocked && !Joint.bLocked)
		{
			continue;
		}
		const int32 ClusterA = BodyToCluster[Joint.BodyA];
		const int32 ClusterB = BodyToCluster[Joint.BodyB];
		if (ClusterA == INDEX_NONE || ClusterB == INDEX_NONE || ClusterA == ClusterB)
		{
			continue;
		}

		const FCosmVesselRigidBodyState& OrigA = Bodies[Joint.BodyA];
		const FCosmVesselRigidBodyState& OrigB = Bodies[Joint.BodyB];
		const FCosmVesselRigidBodyState& WorkA = WorkingStates[ClusterA];
		const FCosmVesselRigidBodyState& WorkB = WorkingStates[ClusterB];
		const FQuat AttA = NormalizedOrIdentity(OrigA.Attitude);
		const FQuat AttB = NormalizedOrIdentity(OrigB.Attitude);
		const FQuat WorkAttA = NormalizedOrIdentity(WorkA.Attitude);
		const FQuat WorkAttB = NormalizedOrIdentity(WorkB.Attitude);
		const FQuat RelAttA = (WorkAttA.Inverse() * AttA).GetNormalized();
		const FQuat RelAttB = (WorkAttB.Inverse() * AttB).GetNormalized();

		const FVector WorldAnchorA = OrigA.PositionM + AttA.RotateVector(Joint.AnchorLocalAM);
		const FVector WorldAnchorB = OrigB.PositionM + AttB.RotateVector(Joint.AnchorLocalBM);
		const FVector AnchorA = WorkA.Attitude.UnrotateVector(WorldAnchorA - WorkA.PositionM);
		const FVector AnchorB = WorkB.Attitude.UnrotateVector(WorldAnchorB - WorkB.PositionM);
		const FVector AxisWorldA = SafeNormalOr(AttA.RotateVector(Joint.AxisLocalA), FVector::UpVector);
		const FQuat RestCluster = (RelAttA * NormalizedOrIdentity(Joint.RestRelativeRotation)
			* RelAttB.Inverse()).GetNormalized();

		FJointRowRange Range;
		Range.JointIndex = JointIndex;
		Range.ClusterA = ClusterA;
		Range.ClusterB = ClusterB;
		Range.RowBegin = Rows.Num();
		Range.AnchorClusterA = AnchorA;
		Range.AnchorClusterB = AnchorB;

		auto AddLinearRow = [&](const FVector& AxisWorld, bool bSoft, double Stiffness, double Damping,
			bool bLiveAnchor, double OffsetM, int32 BlockGroup)
		{
			FCosmConstraintRow Row;
			Row.BodyA = ClusterA;
			Row.BodyB = ClusterB;
			Row.AnchorLocalAM = AnchorA;
			Row.AnchorLocalBM = AnchorB;
			Row.AxisWorld = SafeNormalOr(AxisWorld, FVector::UpVector);
			Row.bAngular = false;
			Row.bBilateral = true;
			Row.BlockGroup = BlockGroup;
			if (bSoft)
			{
				Row.StiffnessNPerM = Stiffness;
				Row.DampingNsPerM = Damping;
				Row.bUseAnchorPositionError = bLiveAnchor;
				Row.PositionErrorOffsetM = OffsetM;
			}
			Rows.Add(Row);
		};
		auto AddAngularRow = [&](const FVector& AxisWorld, bool bSoft, double Stiffness, double Damping,
			bool bLiveRotation, int32 BlockGroup)
		{
			FCosmConstraintRow Row;
			Row.BodyA = ClusterA;
			Row.BodyB = ClusterB;
			Row.AxisWorld = SafeNormalOr(AxisWorld, FVector::UpVector);
			Row.bAngular = true;
			Row.bBilateral = true;
			Row.BlockGroup = BlockGroup;
			if (bSoft)
			{
				Row.StiffnessNPerM = Stiffness;
				Row.DampingNsPerM = Damping;
				Row.bUseRelativeRotationError = bLiveRotation;
				Row.RestRelativeRotation = RestCluster;
			}
			Rows.Add(Row);
		};

		switch (Joint.Type)
		{
		case CosmStructure::ECosmJointType::Weld:
		case CosmStructure::ECosmJointType::Docking:
		case CosmStructure::ECosmJointType::DecouplerLocked:
		{
			const int32 Group = NewBlockGroup();
			for (const FVector& Axis : WorldAxes)
			{
				AddLinearRow(Axis, false, 0.0, 0.0, false, 0.0, Group);
			}
			for (const FVector& Axis : WorldAxes)
			{
				AddAngularRow(Axis, false, 0.0, 0.0, false, Group);
			}
			break;
		}
		case CosmStructure::ECosmJointType::FlexibleWeld:
		{
			const bool bLinearSoft = Joint.StiffnessNPerM > 0.0 && Joint.DampingNsPerM > 0.0;
			const bool bAngularSoft = Joint.AngularStiffnessNmPerRad > 0.0 && Joint.AngularDampingNmsPerRad > 0.0;
			const int32 LinearGroup = bLinearSoft ? INDEX_NONE : NewBlockGroup();
			for (const FVector& Axis : WorldAxes)
			{
				AddLinearRow(Axis, bLinearSoft, Joint.StiffnessNPerM, Joint.DampingNsPerM,
					true, 0.0, LinearGroup);
			}
			const int32 AngularGroup = bAngularSoft ? INDEX_NONE : NewBlockGroup();
			for (const FVector& Axis : WorldAxes)
			{
				AddAngularRow(Axis, bAngularSoft, Joint.AngularStiffnessNmPerRad,
					Joint.AngularDampingNmsPerRad, true, AngularGroup);
			}
			break;
		}
		case CosmStructure::ECosmJointType::Revolute:
		{
			const FVector HingeAxis = AxisWorldA;
			FVector U, V;
			MakePerpendicularBasis(HingeAxis, U, V);
			const int32 Group = NewBlockGroup();
			for (const FVector& Axis : WorldAxes)
			{
				AddLinearRow(Axis, false, 0.0, 0.0, false, 0.0, Group);
			}
			AddAngularRow(U, false, 0.0, 0.0, false, Group);
			AddAngularRow(V, false, 0.0, 0.0, false, Group);
			if (Joint.bLocked)
			{
				AddAngularRow(HingeAxis, false, 0.0, 0.0, false, Group);
			}
			break;
		}
		case CosmStructure::ECosmJointType::Prismatic:
		{
			const FVector SlideAxis = AxisWorldA;
			FVector U, V;
			MakePerpendicularBasis(SlideAxis, U, V);
			const int32 Group = NewBlockGroup();
			for (const FVector& Axis : WorldAxes)
			{
				AddAngularRow(Axis, false, 0.0, 0.0, false, Group);
			}
			AddLinearRow(U, false, 0.0, 0.0, false, 0.0, Group);
			AddLinearRow(V, false, 0.0, 0.0, false, 0.0, Group);
			if (Joint.bLocked)
			{
				AddLinearRow(SlideAxis, false, 0.0, 0.0, false, 0.0, Group);
			}
			break;
		}
		case CosmStructure::ECosmJointType::Spherical:
		{
			const int32 Group = NewBlockGroup();
			for (const FVector& Axis : WorldAxes)
			{
				AddLinearRow(Axis, false, 0.0, 0.0, false, 0.0, Group);
			}
			break;
		}
		case CosmStructure::ECosmJointType::Brace:
		{
			const FVector Delta = WorldAnchorA - WorldAnchorB;
			const double Length = Delta.Size();
			const FVector Direction = Length > 1.0e-9 ? Delta / Length : FVector::UpVector;
			const double RestLength = Joint.RestLengthM >= 0.0 ? Joint.RestLengthM : Length;
			const bool bSoft = Joint.StiffnessNPerM > 0.0 && Joint.DampingNsPerM > 0.0;
			AddLinearRow(Direction, bSoft, Joint.StiffnessNPerM, Joint.DampingNsPerM,
				true, RestLength, INDEX_NONE);
			break;
		}
		default:
			break;
		}

		Range.RowEnd = Rows.Num();
		if (Range.RowEnd > Range.RowBegin)
		{
			Ranges.Add(Range);
		}
	}

	// 6. Solve one fixed step with the S25 sequential-impulse solver.
	// Capture remapped contact points before the solver moves the clusters so
	// the contact force ledger uses the impulse application point.
	TArray<int32> WorkingPointOffsets;
	WorkingPointOffsets.SetNum(WorkingManifolds.Num());
	TArray<FVector> WorkingPointWorlds;
	for (int32 M = 0; M < WorkingManifolds.Num(); ++M)
	{
		WorkingPointOffsets[M] = WorkingPointWorlds.Num();
		const FCosmContactManifold& Manifold = WorkingManifolds[M];
		for (const FCosmContactPoint& Point : Manifold.Points)
		{
			FVector PointWorld = FVector::ZeroVector;
			if (WorkingStates.IsValidIndex(Manifold.BodyA))
			{
				const FCosmVesselRigidBodyState& StateA = WorkingStates[Manifold.BodyA];
				PointWorld = StateA.PositionM + StateA.Attitude.RotateVector(Point.PointLocalM);
			}
			else if (Manifold.BodyB != INDEX_NONE && WorkingStates.IsValidIndex(Manifold.BodyB))
			{
				const FCosmVesselRigidBodyState& StateB = WorkingStates[Manifold.BodyB];
				PointWorld = StateB.PositionM + StateB.Attitude.RotateVector(Point.PointLocalBM);
			}
			WorkingPointWorlds.Add(PointWorld);
		}
	}
	FCosmConstraintSolver Solver;
	Solver.SetOptions(Options.Solver);
	TArray<bool> DampingFlags;
	DampingFlags.Init(Options.bApplyAeroDamping, Clusters.Num());
	const FCosmContactStepResult ContactResult = Solver.Step(
		StepSec, WorkingPointers, WorkingManifolds, WorkingAccel, WorkingTorque, DampingFlags,
		nullptr, Rows.Num() > 0 ? &Rows : nullptr);
	const int32 Substeps = FMath::Clamp(Options.Solver.SubstepsPerStep, 1, 16);
	const double SubstepSec = StepSec / static_cast<double>(Substeps);
	Result.Substeps = ContactResult.Substeps > 0 ? ContactResult.Substeps : Substeps;
	Result.MaxResidualMps = ContactResult.MaxResidualMps;
	Result.ActiveContactPoints = ContactResult.ActiveContactPoints;
	// distributed to merged clusters at the remapped contact point.
	TArray<FVector> ClusterContactForce;
	TArray<FVector> ClusterContactTorque;
	ClusterContactForce.Init(FVector::ZeroVector, Clusters.Num());
	ClusterContactTorque.Init(FVector::ZeroVector, Clusters.Num());
	if (StepSec > 0.0)
	{
		for (const FCosmContactPointResult& PointResult : ContactResult.PointResults)
		{
			if (!WorkingManifolds.IsValidIndex(PointResult.ManifoldIndex)
				|| !WorkingPointOffsets.IsValidIndex(PointResult.ManifoldIndex))
			{
				continue;
			}
			const int32 FlatPoint = WorkingPointOffsets[PointResult.ManifoldIndex] + PointResult.PointIndex;
			if (!WorkingPointWorlds.IsValidIndex(FlatPoint))
			{
				continue;
			}
			const FVector ImpulseOnAWorld = PointResult.TotalNormalImpulseWorldNs
				+ PointResult.TotalTangentImpulseWorldNs;
			if (ImpulseOnAWorld.SizeSquared() <= 1.0e-24)
			{
				continue;
			}
			const FCosmContactManifold& Manifold = WorkingManifolds[PointResult.ManifoldIndex];
			if (!WorkingStates.IsValidIndex(Manifold.BodyA))
			{
				continue;
			}
			const int32 ClusterA = Manifold.BodyA;
			const int32 ClusterB = Manifold.BodyB;
			const FVector ForceOnAWorld = ImpulseOnAWorld / StepSec;
			const FVector PointWorld = WorkingPointWorlds[FlatPoint];
			const FVector ComA = WorkingStates[ClusterA].GetCenterOfMassPositionM();
			ClusterContactForce[ClusterA] += ForceOnAWorld;
			ClusterContactTorque[ClusterA] += FVector::CrossProduct(PointWorld - ComA, ForceOnAWorld);
			if (ClusterB != INDEX_NONE && WorkingStates.IsValidIndex(ClusterB) && ClusterB != ClusterA)
			{
				const FVector ComB = WorkingStates[ClusterB].GetCenterOfMassPositionM();
				ClusterContactForce[ClusterB] -= ForceOnAWorld;
				ClusterContactTorque[ClusterB] += FVector::CrossProduct(PointWorld - ComB, -ForceOnAWorld);
			}
		}
	}
	Result.ActiveContactPoints = ContactResult.ActiveContactPoints;
	Result.ActiveJointRows = Rows.Num();
	Result.RigidClusterCount = Clusters.Num();

	// 7. Unpack composite clusters back onto the original bodies.
	for (int32 C = 0; C < Clusters.Num(); ++C)
	{
		const FCluster& Cluster = Clusters[C];
		const FCosmVesselRigidBodyState& Final = WorkingStates[C];
		const FVector OmegaWorld = Final.Attitude.RotateVector(Final.AngularVelocityLocalRadPerSec);
		for (int32 K = 0; K < Cluster.Members.Num(); ++K)
		{
			const int32 Member = Cluster.Members[K];
			FCosmVesselRigidBodyState& Body = Bodies[Member];
			const FVector RelWorld = Final.Attitude.RotateVector(Cluster.RelPos[K]);
			Body.PositionM = Final.PositionM + RelWorld;
			Body.Attitude = (Final.Attitude * Cluster.RelAtt[K]).GetNormalized();
			Body.LinearVelocityMps = Final.LinearVelocityMps
				+ FVector::CrossProduct(OmegaWorld, RelWorld);
			Body.AngularVelocityLocalRadPerSec = Cluster.RelAtt[K].Inverse()
				.RotateVector(Final.AngularVelocityLocalRadPerSec);
		}
	}

	// 8. Joint reactions and per-body force ledger.
	TArray<FVector> ClusterJointForce;
	TArray<FVector> ClusterJointTorque;
	ClusterJointForce.Init(FVector::ZeroVector, Clusters.Num());
	ClusterJointTorque.Init(FVector::ZeroVector, Clusters.Num());
	for (const FJointRowRange& Range : Ranges)
	{
		const FCosmMultibodyJoint& Joint = Joints[Range.JointIndex];
		FVector ForceOnA = FVector::ZeroVector;
		FVector CoupleOnA = FVector::ZeroVector;
		bool bAnyImpulse = false;
		for (int32 RowIndex = Range.RowBegin; RowIndex < Range.RowEnd; ++RowIndex)
		{
			const FCosmConstraintRow& Row = Rows[RowIndex];
			const double Lambda = Row.AccumulatedImpulseNs;
			if (FMath::Abs(Lambda) <= 1.0e-14 || SubstepSec <= 0.0)
			{
				continue;
			}
			bAnyImpulse = true;
			const FVector Axis = SafeNormalOr(Row.AxisWorld, FVector::UpVector);
			const FVector Reaction = Axis * (Lambda / SubstepSec);
			if (Row.bAngular)
			{
				CoupleOnA += Reaction;
			}
			else
			{
				ForceOnA += Reaction;
			}
		}
		const FCosmVesselRigidBodyState& FinalClusterA = WorkingStates[Range.ClusterA];
		const FCosmVesselRigidBodyState& FinalClusterB = WorkingStates[Range.ClusterB];
		const FVector PointA = FinalClusterA.PositionM
			+ FinalClusterA.Attitude.RotateVector(Range.AnchorClusterA);
		const FVector PointB = FinalClusterB.PositionM
			+ FinalClusterB.Attitude.RotateVector(Range.AnchorClusterB);

		FCosmJointReaction& Reaction = Result.JointReactions[Range.JointIndex];
		const FCosmVesselRigidBodyState& OrigA = Bodies[Joint.BodyA];
		const FQuat OrigAttA = NormalizedOrIdentity(OrigA.Attitude);
		Reaction.ForceOnAWorldN = ForceOnA;
		Reaction.TorqueOnAWorldNm = CoupleOnA;
		Reaction.ForceOnALocalN = OrigAttA.UnrotateVector(ForceOnA);
		Reaction.TorqueOnALocalNm = OrigAttA.UnrotateVector(CoupleOnA);
		Reaction.PointWorldM = PointA;
		Reaction.bActive = bAnyImpulse;

		FVector ReferenceAxis;
		if (Joint.Type == CosmStructure::ECosmJointType::Brace)
		{
			ReferenceAxis = SafeNormalOr(Rows[Range.RowBegin].AxisWorld, FVector::UpVector);
		}
		else
		{
			ReferenceAxis = SafeNormalOr(OrigAttA.RotateVector(Joint.AxisLocalA), FVector::UpVector);
		}
		Reaction.AxialN = FVector::DotProduct(ForceOnA, ReferenceAxis);
		Reaction.ShearN = (ForceOnA - ReferenceAxis * Reaction.AxialN).Size();
		Reaction.TorsionNm = FVector::DotProduct(CoupleOnA, ReferenceAxis);
		Reaction.BendingNm = (CoupleOnA - ReferenceAxis * Reaction.TorsionNm).Size();

		const FVector ClusterComA = FinalClusterA.GetCenterOfMassPositionM();
		const FVector ClusterComB = FinalClusterB.GetCenterOfMassPositionM();
		ClusterJointForce[Range.ClusterA] += ForceOnA;
		ClusterJointTorque[Range.ClusterA] += FVector::CrossProduct(PointA - ClusterComA, ForceOnA) + CoupleOnA;
		ClusterJointForce[Range.ClusterB] -= ForceOnA;
		ClusterJointTorque[Range.ClusterB] += FVector::CrossProduct(PointB - ClusterComB, -ForceOnA) - CoupleOnA;
	}
	for (int32 C = 0; C < Clusters.Num(); ++C)
	{
		const FCluster& Cluster = Clusters[C];
		const FCosmVesselRigidBodyState& ClusterState = WorkingStates[C];
		const double ClusterMass = FMath::Max(ClusterState.MassKg, 1.0e-9);
		const FVector ClusterCom = ClusterState.GetCenterOfMassPositionM();
		for (const int32 Member : Cluster.Members)
		{
			const double Share = FMath::Clamp(Bodies[Member].MassKg / ClusterMass, 0.0, 1.0);
			const FVector ShareForce = ClusterJointForce[C] * Share;
			const FVector BodyCom = Bodies[Member].GetCenterOfMassPositionM();
			Result.BodyForces[Member].JointForceWorldN = ShareForce;
			Result.BodyForces[Member].JointTorqueWorldNm =
				ClusterJointTorque[C] * Share
				+ FVector::CrossProduct(ClusterCom - BodyCom, ShareForce);
			const FVector ContactShareForce = ClusterContactForce[C] * Share;
			Result.BodyForces[Member].ContactForceWorldN = ContactShareForce;
			Result.BodyForces[Member].ContactTorqueWorldNm =
				ClusterContactTorque[C] * Share
				+ FVector::CrossProduct(ClusterCom - BodyCom, ContactShareForce);
		}
	}
	for (int32 I = 0; I < BodyCount; ++I)
	{
		FCosmBodyForces& Forces = Result.BodyForces[I];
		Forces.TotalForceWorldN = Forces.ExternalForceWorldN + Forces.JointForceWorldN + Forces.ContactForceWorldN;
		Forces.TotalTorqueWorldNm = Forces.ExternalTorqueWorldNm + Forces.JointTorqueWorldNm + Forces.ContactTorqueWorldNm;
	}

	// 9. Sleep bookkeeping at the end of the step.
	if (Options.bEnableSleeping)
	{
		for (const FCosmMultibodyIsland& Island : Islands)
		{
			bool bAnySleeping = false;
			for (const int32 BodyIndex : Island.Bodies)
			{
				if (BodySleeping[BodyIndex]) { bAnySleeping = true; break; }
			}
			if (bAnySleeping)
			{
				for (const int32 BodyIndex : Island.Bodies)
				{
					Bodies[BodyIndex].LinearVelocityMps = FVector::ZeroVector;
					Bodies[BodyIndex].AngularVelocityLocalRadPerSec = FVector::ZeroVector;
				}
				continue;
			}
			bool bAllLow = true;
			for (const int32 BodyIndex : Island.Bodies)
			{
				const FCosmVesselRigidBodyState& Body = Bodies[BodyIndex];
				if (Body.GetCenterOfMassVelocityMps().Size() > Options.SleepLinearSpeedMps
					|| Body.AngularVelocityLocalRadPerSec.Size() > Options.SleepAngularSpeedRadPerSec)
				{
					bAllLow = false;
					break;
				}
			}
			double MinTimer = TNumericLimits<double>::Max();
			for (const int32 BodyIndex : Island.Bodies)
			{
				SleepTimerSec[BodyIndex] = bAllLow ? SleepTimerSec[BodyIndex] + StepSec : 0.0;
				MinTimer = FMath::Min(MinTimer, SleepTimerSec[BodyIndex]);
			}
			if (bAllLow && MinTimer >= Options.SleepDelaySec)
			{
				for (const int32 BodyIndex : Island.Bodies)
				{
					BodySleeping[BodyIndex] = true;
					SleepTimerSec[BodyIndex] = FMath::Max(SleepTimerSec[BodyIndex], Options.SleepDelaySec);
					Bodies[BodyIndex].LinearVelocityMps = FVector::ZeroVector;
					Bodies[BodyIndex].AngularVelocityLocalRadPerSec = FVector::ZeroVector;
					SleepAccelSnapshot[BodyIndex] = VectorAt(ExternalAccelWorldMps2, BodyIndex);
					SleepTorqueSnapshot[BodyIndex] = VectorAt(ExternalTorqueLocalNm, BodyIndex);
				}
			}
		}
	}
	for (FCosmMultibodyIsland& Island : Islands)
	{
		bool bAllSleeping = true;
		double MinTimer = TNumericLimits<double>::Max();
		double MaxSpeed = 0.0;
		double MaxSpeedRad = 0.0;
		for (const int32 BodyIndex : Island.Bodies)
		{
			if (!BodySleeping[BodyIndex]) { bAllSleeping = false; }
			MinTimer = FMath::Min(MinTimer, SleepTimerSec[BodyIndex]);
			MaxSpeed = FMath::Max(MaxSpeed, Bodies[BodyIndex].GetCenterOfMassVelocityMps().Size());
			MaxSpeedRad = FMath::Max(MaxSpeedRad, Bodies[BodyIndex].AngularVelocityLocalRadPerSec.Size());
		}
		Island.bSleeping = bAllSleeping && !Island.Bodies.IsEmpty();
		Island.LowMotionSec = Island.Bodies.IsEmpty() ? 0.0 : MinTimer;
		Island.MaxLinearSpeedMps = MaxSpeed;
		Island.MaxAngularSpeedRadPerSec = MaxSpeedRad;
	}
	Result.IslandCount = Islands.Num();
	Result.Islands = Islands;
	int32 SleepingBodies = 0;
	for (int32 I = 0; I < BodyCount; ++I)
	{
		if (BodySleeping[I]) { ++SleepingBodies; }
	}
	Result.SleepingBodyCount = SleepingBodies;

	// 10. System totals.
	double Energy = 0.0;
	FVector LinearMomentum = FVector::ZeroVector;
	FVector AngularMomentum = FVector::ZeroVector;
	for (const FCosmVesselRigidBodyState& Body : Bodies)
	{
		Energy += CosmMultibody::BodyKineticEnergyJ(Body);
		LinearMomentum += Body.MassKg * Body.GetCenterOfMassVelocityMps();
		AngularMomentum += CosmMultibody::BodyAngularMomentumAboutOrigin(Body);
	}
	Result.TotalKineticEnergyJ = Energy;
	Result.TotalLinearMomentumKgmps = LinearMomentum;
	Result.TotalAngularMomentumKgm2ps = AngularMomentum;
}
