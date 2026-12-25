#include "CosmConstraintSolver.h"

namespace
{
	constexpr double ContactEpsilon = 1.0e-12;

	struct FWorkingPoint
	{
		int32 ManifoldIndex = INDEX_NONE;
		int32 PointIndex = INDEX_NONE;
		int32 ResultIndex = INDEX_NONE;
		int32 FeatureId = INDEX_NONE;
		int32 BodyA = INDEX_NONE;
		int32 BodyB = INDEX_NONE;
		FCosmVesselRigidBodyState* A = nullptr;
		FCosmVesselRigidBodyState* B = nullptr;
		FVector PointLocalM = FVector::ZeroVector;
		FVector PointLocalBM = FVector::ZeroVector;
		FVector Normal = FVector::UpVector;
		FVector T1 = FVector::ForwardVector;
		FVector T2 = FVector::RightVector;
		FVector StaticSurfaceAngularVelocity = FVector::ZeroVector;
		TOptional<FVector> FloorVelocityMps;
		double PlaneOffset = 0.0;
		FCosmContactMaterial Material;
		bool bSoft = false;
		bool bActive = false;
		bool bSliding = false;
		double SeparationM = 0.0;
		double KNormal = 0.0;
		double KTangent1 = 0.0;
		double KTangent2 = 0.0;
		double LambdaNormal = 0.0;
		FVector LambdaTangentWorld = FVector::ZeroVector;
		double RestitutionBias = 0.0;
		double GammaSoft = 0.0;
		double BiasSoft = 0.0;
	};

	FVector PointWorldA(const FWorkingPoint& C)
	{
		return C.A->PositionM + C.A->Attitude.RotateVector(C.PointLocalM);
	}

	double ComputeSeparation(const FWorkingPoint& C)
	{
		const FVector PointA = PointWorldA(C);
		if (!C.B)
		{
			return FVector::DotProduct(PointA, C.Normal) - C.PlaneOffset;
		}
		const FVector PointB = C.B->PositionM + C.B->Attitude.RotateVector(C.PointLocalBM);
		return FVector::DotProduct(PointA - PointB, C.Normal);
	}

	void ComputePointKinematics(
		const FWorkingPoint& C, FVector& OutPointWorldM, FVector& OutPointVelocityMps,
		FVector& OutSurfaceVelocityMps, FVector& OutRelativeVelocityMps)
	{
		OutPointWorldM = PointWorldA(C);
		OutPointVelocityMps = C.A->GetPointVelocityMps(C.PointLocalM);
		if (C.B)
		{
			OutSurfaceVelocityMps = C.B->GetPointVelocityMps(C.PointLocalBM);
		}
		else
		{
			OutSurfaceVelocityMps = C.FloorVelocityMps ? *C.FloorVelocityMps
				: FVector::CrossProduct(C.StaticSurfaceAngularVelocity, OutPointWorldM);
		}
		OutRelativeVelocityMps = OutPointVelocityMps - OutSurfaceVelocityMps;
	}

	double InverseMassAtPoint(
		const FCosmVesselRigidBodyState& Body, const FVector& PointLocalM, const FVector& DirectionWorld)
	{
		const double InvMass = 1.0 / FMath::Max(Body.MassKg, 1.0e-9);
		const FVector DirectionLocal = Body.Attitude.UnrotateVector(DirectionWorld);
		const FVector ArmLocal = PointLocalM - Body.CenterOfMassLocalM;
		const FVector AngularArm = FVector::CrossProduct(ArmLocal, DirectionLocal);
		const FVector Angular = Body.InverseInertiaLocalKgM2.Multiply(AngularArm);
		return InvMass + FVector::DotProduct(AngularArm, Angular);
	}

	double EffectiveInverseMass(const FWorkingPoint& C, const FVector& DirectionWorld)
	{
		double K = InverseMassAtPoint(*C.A, C.PointLocalM, DirectionWorld);
		if (C.B)
		{
			K += InverseMassAtPoint(*C.B, C.PointLocalBM, DirectionWorld);
		}
		return K;
	}

	void MakeTangentBasis(const FVector& Normal, FVector& OutT1, FVector& OutT2)
	{
		FVector T1 = FVector::CrossProduct(Normal, FVector::UpVector);
		if (T1.SizeSquared() < 1.0e-8)
		{
			T1 = FVector::CrossProduct(Normal, FVector::ForwardVector);
		}
		if (T1.SizeSquared() < 1.0e-8)
		{
			T1 = FVector::CrossProduct(Normal, FVector::RightVector);
		}
		OutT1 = T1.GetSafeNormal();
		if (OutT1.IsNearlyZero())
		{
			OutT1 = FVector::ForwardVector;
		}
		OutT2 = FVector::CrossProduct(Normal, OutT1).GetSafeNormal();
		if (OutT2.IsNearlyZero())
		{
			OutT2 = FVector::RightVector;
		}
	}

	void ApplyImpulse(const FWorkingPoint& C, const FVector& ImpulseWorld)
	{
		if (ImpulseWorld.SizeSquared() <= ContactEpsilon * ContactEpsilon)
		{
			return;
		}
		if (C.A)
		{
			C.A->ApplyImpulseAtPointLocal(C.A->Attitude.UnrotateVector(ImpulseWorld), C.PointLocalM);
		}
		if (C.B)
		{
			C.B->ApplyImpulseAtPointLocal(C.B->Attitude.UnrotateVector(-ImpulseWorld), C.PointLocalBM);
		}
	}

	void ApplyPositionImpulseToBody(
		FCosmVesselRigidBodyState& Body, const FVector& PointLocalM, const FVector& ImpulseWorld)
	{
		if (ImpulseWorld.SizeSquared() <= ContactEpsilon * ContactEpsilon)
		{
			return;
		}
		const double SafeMass = FMath::Max(Body.MassKg, 1.0e-9);
		const FVector ImpulseLocal = Body.Attitude.UnrotateVector(ImpulseWorld);
		const FVector ArmLocal = PointLocalM - Body.CenterOfMassLocalM;
		const FVector DeltaOmegaLocal = Body.InverseInertiaLocalKgM2.Multiply(
			FVector::CrossProduct(ArmLocal, ImpulseLocal));
		const FVector DeltaVRefLocal = ImpulseLocal / SafeMass
			- FVector::CrossProduct(DeltaOmegaLocal, Body.CenterOfMassLocalM);
		// Pseudo-time of one second: the impulse is used as a generalized position
		// correction, not as a physical velocity change.
		Body.PositionM += Body.Attitude.RotateVector(DeltaVRefLocal);
		const double Angle = DeltaOmegaLocal.Size();
		if (Angle > ContactEpsilon)
		{
			Body.Attitude = (Body.Attitude * FQuat(DeltaOmegaLocal / Angle, Angle)).GetNormalized();
		}
	}

	void ApplyPositionImpulse(const FWorkingPoint& C, const FVector& ImpulseWorld)
	{
		if (C.A)
		{
			ApplyPositionImpulseToBody(*C.A, C.PointLocalM, ImpulseWorld);
		}
		if (C.B)
		{
			ApplyPositionImpulseToBody(*C.B, C.PointLocalBM, -ImpulseWorld);
		}
	}

	const FCosmCachedContactImpulse* FindCache(
		const TArray<FCosmCachedContactImpulse>& Cache, int32 FeatureId)
	{
		for (const FCosmCachedContactImpulse& Entry : Cache)
		{
			if (Entry.FeatureId == FeatureId)
			{
				return &Entry;
			}
		}
		return nullptr;
	}

	void SetCache(
		TArray<FCosmCachedContactImpulse>& Cache, int32 FeatureId,
		double NormalImpulseNs, const FVector& TangentImpulseWorldNs)
	{
		for (FCosmCachedContactImpulse& Entry : Cache)
		{
			if (Entry.FeatureId == FeatureId)
			{
				Entry.NormalImpulseNs = NormalImpulseNs;
				Entry.TangentImpulseWorldNs = TangentImpulseWorldNs;
				return;
			}
		}
		FCosmCachedContactImpulse Entry;
		Entry.FeatureId = FeatureId;
		Entry.NormalImpulseNs = NormalImpulseNs;
		Entry.TangentImpulseWorldNs = TangentImpulseWorldNs;
		Cache.Add(Entry);
	}

	FVector ExternalAccelAt(const TArray<FVector>& Values, int32 Index)
	{
		return Values.IsValidIndex(Index) ? Values[Index] : FVector::ZeroVector;
	}

	FVector ExternalTorqueAt(const TArray<FVector>& Values, int32 Index)
	{
		return Values.IsValidIndex(Index) ? Values[Index] : FVector::ZeroVector;
	}

	bool AeroDampingAt(const TArray<bool>& Values, int32 Index)
	{
		return Values.IsValidIndex(Index) ? Values[Index] : false;
	}

	/** Shortest-arc rotation vector (axis * angle, angle in [0, pi]) of a quaternion. */
	FVector QuatToRotationVector(const FQuat& QuatIn)
	{
		FQuat Q = QuatIn.GetNormalized();
		if (Q.W < 0.0)
		{
			Q = FQuat(-Q.X, -Q.Y, -Q.Z, -Q.W);
		}
		const double SinHalf = FMath::Sqrt(Q.X * Q.X + Q.Y * Q.Y + Q.Z * Q.Z);
		if (SinHalf < 1.0e-12)
		{
			return FVector(Q.X, Q.Y, Q.Z) * 2.0;
		}
		const double Angle = 2.0 * FMath::Atan2(SinHalf, FMath::Clamp(Q.W, -1.0, 1.0));
		return FVector(Q.X, Q.Y, Q.Z) * (Angle / SinHalf);
	}

	struct FRowWork
	{
		int32 InputIndex = INDEX_NONE;
		FCosmVesselRigidBodyState* A = nullptr;
		FCosmVesselRigidBodyState* B = nullptr;
		FVector AnchorA = FVector::ZeroVector;
		FVector AnchorB = FVector::ZeroVector;
		FVector Axis = FVector::UpVector;
		bool bAngular = false;
		bool bBilateral = true;
		bool bSoft = false;
		bool bValid = false;
		bool bInBlock = false;
		int32 BlockGroup = INDEX_NONE;
		double K = 0.0;
		double Gamma = 0.0;
		double Bias = 0.0;
		double TargetVelocity = 0.0;
		double Lambda = 0.0;
	};

	double RelativeRowVelocity(const FRowWork& R)
	{
		if (R.bAngular)
		{
			const FVector OmegaA = R.A->Attitude.RotateVector(R.A->AngularVelocityLocalRadPerSec);
			const FVector OmegaB = R.B ? R.B->Attitude.RotateVector(R.B->AngularVelocityLocalRadPerSec) : FVector::ZeroVector;
			return FVector::DotProduct(OmegaA - OmegaB, R.Axis);
		}
		const FVector VelA = R.A->GetPointVelocityMps(R.AnchorA);
		const FVector VelB = R.B ? R.B->GetPointVelocityMps(R.AnchorB) : FVector::ZeroVector;
		return FVector::DotProduct(VelA - VelB, R.Axis);
	}

	void ApplyRowImpulse(const FRowWork& R, double Impulse)
	{
		if (FMath::Abs(Impulse) <= ContactEpsilon || !R.bValid)
		{
			return;
		}
		if (R.bAngular)
		{
			const FVector AxisLocalA = R.A->Attitude.UnrotateVector(R.Axis);
			R.A->AngularVelocityLocalRadPerSec += R.A->InverseInertiaLocalKgM2.Multiply(AxisLocalA * Impulse);
			if (R.B)
			{
				const FVector AxisLocalB = R.B->Attitude.UnrotateVector(R.Axis);
				R.B->AngularVelocityLocalRadPerSec -= R.B->InverseInertiaLocalKgM2.Multiply(AxisLocalB * Impulse);
			}
			return;
		}
		const FVector ImpulseWorld = R.Axis * Impulse;
		R.A->ApplyImpulseAtPointLocal(R.A->Attitude.UnrotateVector(ImpulseWorld), R.AnchorA);
		if (R.B)
		{
			R.B->ApplyImpulseAtPointLocal(R.B->Attitude.UnrotateVector(-ImpulseWorld), R.AnchorB);
		}
	}

	FCosmVesselRigidBodyState* FindBodyCopy(
		TArray<FCosmVesselRigidBodyState*>& UniqueBodies,
		TArray<FCosmVesselRigidBodyState>& Copies,
		FCosmVesselRigidBodyState* Body)
	{
		if (!Body)
		{
			return nullptr;
		}
		for (int32 I = 0; I < UniqueBodies.Num(); ++I)
		{
			if (UniqueBodies[I] == Body)
			{
				return &Copies[I];
			}
		}
		return nullptr;
	}

	/**
	 * Solve a hard bilateral row group as one effective-mass block. For a fixed
	 * joint this is the 6x6 anchor/angular block from the S25/S26 design: it
	 * removes the slow scalar PGS coupling across offset anchors and inertia.
	 */
	bool SolveHardRowBlock(const TArray<int32>& Indices, TArray<FRowWork>& Rows)
	{
		const int32 N = Indices.Num();
		if (N < 2)
		{
			return false;
		}
		TArray<FCosmVesselRigidBodyState*> UniqueBodies;
		for (const int32 RowIndex : Indices)
		{
			const FRowWork& Row = Rows[RowIndex];
			if (!Row.bValid || Row.bSoft || !Row.bBilateral)
			{
				return false;
			}
			if (Row.A && !UniqueBodies.Contains(Row.A))
			{
				UniqueBodies.Add(Row.A);
			}
			if (Row.B && !UniqueBodies.Contains(Row.B))
			{
				UniqueBodies.Add(Row.B);
			}
		}
		if (UniqueBodies.IsEmpty())
		{
			return false;
		}

		TArray<double> Matrix;
		Matrix.SetNumZeroed(N * N);
		TArray<double> Rhs;
		Rhs.SetNumZeroed(N);
		TArray<double> Baseline;
		Baseline.SetNumZeroed(N);
		for (int32 J = 0; J < N; ++J)
		{
			Baseline[J] = RelativeRowVelocity(Rows[Indices[J]]);
		}
		TArray<FCosmVesselRigidBodyState> Copies;
		Copies.SetNum(UniqueBodies.Num());
		for (int32 I = 0; I < N; ++I)
		{
			const FRowWork& Row = Rows[Indices[I]];
			Rhs[I] = -(Baseline[I] - Row.TargetVelocity);
			for (int32 BodyIndex = 0; BodyIndex < UniqueBodies.Num(); ++BodyIndex)
			{
				Copies[BodyIndex] = *UniqueBodies[BodyIndex];
			}
			FRowWork UnitImpulse = Row;
			UnitImpulse.A = FindBodyCopy(UniqueBodies, Copies, Row.A);
			UnitImpulse.B = FindBodyCopy(UniqueBodies, Copies, Row.B);
			ApplyRowImpulse(UnitImpulse, 1.0);
			for (int32 J = 0; J < N; ++J)
			{
				FRowWork Column = Rows[Indices[J]];
				Column.A = FindBodyCopy(UniqueBodies, Copies, Column.A);
				Column.B = FindBodyCopy(UniqueBodies, Copies, Column.B);
				Matrix[J * N + I] = RelativeRowVelocity(Column) - Baseline[J];
			}
		}

		// Gaussian elimination with partial pivoting.
		TArray<double> Delta;
		Delta.SetNumZeroed(N);
		for (int32 Pivot = 0; Pivot < N; ++Pivot)
		{
			int32 Best = Pivot;
			double BestAbs = FMath::Abs(Matrix[Pivot * N + Pivot]);
			for (int32 RowIndex = Pivot + 1; RowIndex < N; ++RowIndex)
			{
				const double Value = FMath::Abs(Matrix[RowIndex * N + Pivot]);
				if (Value > BestAbs)
				{
					BestAbs = Value;
					Best = RowIndex;
				}
			}
			if (BestAbs <= ContactEpsilon)
			{
				return false;
			}
			if (Best != Pivot)
			{
				for (int32 Col = Pivot; Col < N; ++Col)
				{
					Swap(Matrix[Pivot * N + Col], Matrix[Best * N + Col]);
				}
				Swap(Rhs[Pivot], Rhs[Best]);
			}
			const double Diag = Matrix[Pivot * N + Pivot];
			for (int32 RowIndex = Pivot + 1; RowIndex < N; ++RowIndex)
			{
				const double Factor = Matrix[RowIndex * N + Pivot] / Diag;
				if (FMath::Abs(Factor) <= ContactEpsilon)
				{
					continue;
				}
				for (int32 Col = Pivot; Col < N; ++Col)
				{
					Matrix[RowIndex * N + Col] -= Factor * Matrix[Pivot * N + Col];
				}
				Rhs[RowIndex] -= Factor * Rhs[Pivot];
			}
		}
		for (int32 RowIndex = N - 1; RowIndex >= 0; --RowIndex)
		{
			double Sum = Rhs[RowIndex];
			for (int32 Col = RowIndex + 1; Col < N; ++Col)
			{
				Sum -= Matrix[RowIndex * N + Col] * Delta[Col];
			}
			Delta[RowIndex] = Sum / Matrix[RowIndex * N + RowIndex];
		}
		for (int32 I = 0; I < N; ++I)
		{
			FRowWork& Row = Rows[Indices[I]];
			if (FMath::Abs(Delta[I]) > ContactEpsilon)
			{
				ApplyRowImpulse(Row, Delta[I]);
				Row.Lambda += Delta[I];
			}
		}
		return true;
	}
}

void CosmAddFixedJointRows(
	TArray<FCosmConstraintRow>& Rows, int32 BodyA, int32 BodyB,
	const FVector& AnchorLocalAM, const FVector& AnchorLocalBM,
	int32 BlockGroup)
{
	const FVector Axes[3] = { FVector::ForwardVector, FVector::RightVector, FVector::UpVector };
	for (const FVector& Axis : Axes)
	{
		FCosmConstraintRow Linear;
		Linear.BodyA = BodyA;
		Linear.BodyB = BodyB;
		Linear.AnchorLocalAM = AnchorLocalAM;
		Linear.AnchorLocalBM = AnchorLocalBM;
		Linear.AxisWorld = Axis;
		Linear.bAngular = false;
		Linear.bBilateral = true;
		Linear.BlockGroup = BlockGroup;
		Rows.Add(Linear);
	}
	for (const FVector& Axis : Axes)
	{
		FCosmConstraintRow Angular;
		Angular.BodyA = BodyA;
		Angular.BodyB = BodyB;
		Angular.AxisWorld = Axis;
		Angular.bAngular = true;
		Angular.bBilateral = true;
		Angular.BlockGroup = BlockGroup;
		Rows.Add(Angular);
	}
}

const FCosmCachedContactImpulse* FCosmConstraintSolverCache::Find(int32 FeatureId) const
{
	return FindCache(Contacts, FeatureId);
}

void FCosmConstraintSolverCache::Set(
	int32 FeatureId, double NormalImpulseNs, const FVector& TangentImpulseWorldNs)
{
	SetCache(Contacts, FeatureId, NormalImpulseNs, TangentImpulseWorldNs);
}

void FCosmConstraintSolver::Reset()
{
	Options = FCosmConstraintSolverOptions();
}

FCosmContactStepResult FCosmConstraintSolver::Step(
	double StepSec,
	TArray<FCosmVesselRigidBodyState*>& Bodies,
	TArray<FCosmContactManifold>& Manifolds,
	const TArray<FVector>& ExternalAccelWorldMps2,
	const TArray<FVector>& ExternalTorqueLocalNm,
	const TArray<bool>& bApplyAeroDamping,
	FCosmConstraintSolverCache* Cache,
	TArray<FCosmConstraintRow>* Rows)
{
	FCosmContactStepResult Result;
	if (!(StepSec > 0.0) || !FMath::IsFinite(StepSec))
	{
		return Result;
	}
	TArray<double> RowLambda;
	if (Rows)
	{
		RowLambda.SetNum(Rows->Num());
		for (int32 I = 0; I < Rows->Num(); ++I)
		{
			FCosmConstraintRow& Row = (*Rows)[I];
			RowLambda[I] = Row.bBilateral ? Row.AccumulatedImpulseNs : FMath::Max(0.0, Row.AccumulatedImpulseNs);
		}
	}
	const int32 Substeps = FMath::Clamp(Options.SubstepsPerStep, 1, 16);
	const int32 VelocityIterations = FMath::Max(Options.VelocityIterations, 1);
	const int32 PositionIterations = FMath::Max(Options.PositionIterations, 0);
	const double H = StepSec / static_cast<double>(Substeps);
	Result.Substeps = Substeps;
	Result.VelocityIterations = VelocityIterations;

	// Flatten every manifold point into a step result slot so callers can map
	// impulses back to their own part/feature records.
	TArray<int32> ManifoldPointOffsets;
	ManifoldPointOffsets.SetNum(Manifolds.Num());
	int32 TotalPoints = 0;
	for (int32 M = 0; M < Manifolds.Num(); ++M)
	{
		ManifoldPointOffsets[M] = TotalPoints;
		const FCosmContactManifold& Manifold = Manifolds[M];
		for (int32 P = 0; P < Manifold.Points.Num(); ++P)
		{
			FCosmContactPointResult PointResult;
			PointResult.ManifoldIndex = M;
			PointResult.PointIndex = P;
			PointResult.FeatureId = Manifold.Points[P].FeatureId;
			PointResult.PointLocalM = Manifold.Points[P].PointLocalM;
			PointResult.PointLocalBM = Manifold.Points[P].PointLocalBM;
			Result.PointResults.Add(PointResult);
			++TotalPoints;
		}
	}

	TArray<FCosmCachedContactImpulse> CurrentCache;
	if (Cache)
	{
		CurrentCache = Cache->Contacts;
	}

	for (int32 Substep = 0; Substep < Substeps; ++Substep)
	{
		// 1. External acceleration predicts reference-origin velocity for this substep.
		for (int32 BodyIndex = 0; BodyIndex < Bodies.Num(); ++BodyIndex)
		{
			if (FCosmVesselRigidBodyState* Body = Bodies[BodyIndex])
			{
				Body->LinearVelocityMps += ExternalAccelAt(ExternalAccelWorldMps2, BodyIndex) * H;
			}
		}

		// 1b. Build generic scalar rows (joints/closed loops) for this substep.
		TArray<FRowWork> RowWorks;
		if (Rows)
		{
			RowWorks.SetNum(Rows->Num());
			for (int32 I = 0; I < Rows->Num(); ++I)
			{
				const FCosmConstraintRow& Row = (*Rows)[I];
				FRowWork& Work = RowWorks[I];
				Work.InputIndex = I;
				if (!Bodies.IsValidIndex(Row.BodyA) || !Bodies[Row.BodyA])
				{
					continue;
				}
				if (Row.BodyB != INDEX_NONE
					&& (!Bodies.IsValidIndex(Row.BodyB) || !Bodies[Row.BodyB]))
				{
					continue;
				}
				const FVector Axis = Row.AxisWorld.GetSafeNormal();
				if (Axis.IsNearlyZero())
				{
					continue;
				}
				Work.A = Bodies[Row.BodyA];
				Work.B = Row.BodyB != INDEX_NONE ? Bodies[Row.BodyB] : nullptr;
				Work.AnchorA = Row.AnchorLocalAM;
				Work.AnchorB = Row.AnchorLocalBM;
				Work.Axis = Axis;
				Work.bAngular = Row.bAngular;
				Work.bBilateral = Row.bBilateral;
				Work.bSoft = Row.IsSoft();
				Work.BlockGroup = Row.BlockGroup;
				Work.TargetVelocity = Row.TargetVelocityMps;
				if (Row.bAngular)
				{
					const FVector AxisLocalA = Work.A->Attitude.UnrotateVector(Axis);
					Work.K = FVector::DotProduct(AxisLocalA,
						Work.A->InverseInertiaLocalKgM2.Multiply(AxisLocalA));
					if (Work.B)
					{
						const FVector AxisLocalB = Work.B->Attitude.UnrotateVector(Axis);
						Work.K += FVector::DotProduct(AxisLocalB,
							Work.B->InverseInertiaLocalKgM2.Multiply(AxisLocalB));
					}
				}
				else
				{
					Work.K = InverseMassAtPoint(*Work.A, Work.AnchorA, Axis);
					if (Work.B)
					{
						Work.K += InverseMassAtPoint(*Work.B, Work.AnchorB, Axis);
					}
				}
				if (Work.K <= ContactEpsilon)
				{
					continue;
				}
				if (Work.bSoft)
				{
					const double Stiffness = FMath::Max(Row.StiffnessNPerM, 0.0);
					const double Damping = FMath::Max(Row.DampingNsPerM, 1.0e-9);
					double PositionError = Row.PositionErrorM;
					if (!Work.bAngular && Row.bUseAnchorPositionError)
					{
						const FVector PointA = Work.A->PositionM + Work.A->Attitude.RotateVector(Work.AnchorA);
						FVector PointB = FVector::ZeroVector;
						if (Work.B)
						{
							PointB = Work.B->PositionM + Work.B->Attitude.RotateVector(Work.AnchorB);
						}
						PositionError = FVector::DotProduct(PointA - PointB, Axis) - Row.PositionErrorOffsetM;
					}
					else if (Work.bAngular && Row.bUseRelativeRotationError)
					{
						const FQuat Rest = Row.RestRelativeRotation.GetNormalized();
						FQuat Deviation = Work.A->Attitude.GetNormalized() * Rest;
						if (Work.B)
						{
							Deviation = Deviation * Work.B->Attitude.GetNormalized().Inverse();
						}
						PositionError = FVector::DotProduct(QuatToRotationVector(Deviation), Axis);
					}
					Work.Gamma = 1.0 / (H * Damping);
					Work.Bias = (Stiffness / Damping) * PositionError;
				}
				Work.Lambda = RowLambda.IsValidIndex(I) ? RowLambda[I] : 0.0;
				Work.bValid = true;
				if (Options.bWarmStart && FMath::Abs(Work.Lambda) > ContactEpsilon)
				{
					ApplyRowImpulse(Work, Work.Lambda);
				}
			}
		}
		TArray<int32> BlockGroupIds;
		TArray<TArray<int32>> BlockGroups;
		for (int32 RowIndex = 0; RowIndex < RowWorks.Num(); ++RowIndex)
		{
			FRowWork& Row = RowWorks[RowIndex];
			if (!Row.bValid || Row.bSoft || !Row.bBilateral || Row.BlockGroup < 0)
			{
				continue;
			}
			int32 GroupIndex = BlockGroupIds.IndexOfByKey(Row.BlockGroup);
			if (GroupIndex == INDEX_NONE)
			{
				GroupIndex = BlockGroupIds.Add(Row.BlockGroup);
				BlockGroups.AddDefaulted();
			}
			BlockGroups[GroupIndex].Add(RowIndex);
		}
		for (TArray<int32>& Group : BlockGroups)
		{
			if (Group.Num() >= 2)
			{
				for (const int32 RowIndex : Group)
				{
					RowWorks[RowIndex].bInBlock = true;
				}
			}
		}

		// 2. Build active contact rows and record pre-impulse contact events.
		TArray<FWorkingPoint> Work;
		Work.Reserve(TotalPoints);
		for (int32 M = 0; M < Manifolds.Num(); ++M)
		{
			const FCosmContactManifold& Manifold = Manifolds[M];
			if (!Bodies.IsValidIndex(Manifold.BodyA) || !Bodies[Manifold.BodyA])
			{
				continue;
			}
			if (Manifold.BodyB != INDEX_NONE
				&& (!Bodies.IsValidIndex(Manifold.BodyB) || !Bodies[Manifold.BodyB]))
			{
				continue;
			}
			const FVector Normal = Manifold.Normal.GetSafeNormal();
			if (Normal.IsNearlyZero())
			{
				continue;
			}
			const int32 Offset = ManifoldPointOffsets[M];
			for (int32 P = 0; P < Manifold.Points.Num(); ++P)
			{
				const FCosmContactPoint& Point = Manifold.Points[P];
				FWorkingPoint C;
				C.ManifoldIndex = M;
				C.PointIndex = P;
				C.ResultIndex = Offset + P;
				C.FeatureId = Point.FeatureId;
				C.BodyA = Manifold.BodyA;
				C.BodyB = Manifold.BodyB;
				C.A = Bodies[Manifold.BodyA];
				C.B = Manifold.BodyB != INDEX_NONE ? Bodies[Manifold.BodyB] : nullptr;
				C.PointLocalM = Point.PointLocalM;
				C.PointLocalBM = Point.PointLocalBM;
				C.Normal = Normal;
				C.StaticSurfaceAngularVelocity = Manifold.StaticSurfaceAngularVelocity;
				C.PlaneOffset = Manifold.PlaneOffset;
				C.Material = Manifold.Material;
				C.bSoft = Manifold.IsSoft();
				if (!C.B && C.bSoft && Manifold.SampleFloor)
				{
					FVector Floor, Velocity;
					if (!Manifold.SampleFloor(PointWorldA(C), Substep * H, Floor, C.Normal, Velocity)) { continue; }
					C.PlaneOffset = Floor | C.Normal;
					C.FloorVelocityMps = Velocity;
				}
				C.SeparationM = ComputeSeparation(C);
				C.bActive = C.bSoft
					? (C.SeparationM < 0.0)
					: (C.SeparationM <= Options.HardContactMarginM);
				if (!C.bActive)
				{
					continue;
				}
				C.KNormal = EffectiveInverseMass(C, C.Normal);
				if (C.KNormal <= ContactEpsilon)
				{
					continue;
				}
				MakeTangentBasis(C.Normal, C.T1, C.T2);
				C.KTangent1 = EffectiveInverseMass(C, C.T1);
				C.KTangent2 = EffectiveInverseMass(C, C.T2);

				FVector PointWorld, PointVelocity, SurfaceVelocity, RelativeVelocity;
				ComputePointKinematics(
					C, PointWorld, PointVelocity, SurfaceVelocity, RelativeVelocity);
				const double Vn0 = FVector::DotProduct(RelativeVelocity, C.Normal);
				C.RestitutionBias = (!C.bSoft
					&& C.Material.Restitution > 0.0
					&& Vn0 < -Options.RestitutionVelocityThresholdMps)
					? C.Material.Restitution * Vn0
					: 0.0;
				if (C.bSoft)
				{
					const double Stiffness = FMath::Max(C.Material.StiffnessNPerM, 0.0);
					const double Damping = FMath::Max(C.Material.DampingNsPerM, 1.0e-9);
					C.GammaSoft = 1.0 / (H * Damping);
					C.BiasSoft = (Stiffness / Damping) * C.SeparationM;
				}
				const FVector Tangential0 = RelativeVelocity - C.Normal * Vn0;
				C.bSliding = Tangential0.Size() > Options.StaticFrictionVelocityThresholdMps;

				if (Result.PointResults.IsValidIndex(C.ResultIndex))
				{
					FCosmContactPointResult& PointResult = Result.PointResults[C.ResultIndex];
					if (!PointResult.bHadContact)
					{
						FCosmContactEvent Event;
						Event.ManifoldIndex = M;
						Event.PointIndex = P;
						Event.FeatureId = C.FeatureId;
						Event.BodyA = C.BodyA;
						Event.BodyB = C.BodyB;
						Event.Substep = Substep;
						Event.Normal = C.Normal;
						Event.PointWorldM = PointWorld;
						Event.PointVelocityWorldMps = PointVelocity;
						Event.SurfaceVelocityWorldMps = SurfaceVelocity;
						Event.RelativeVelocityWorldMps = RelativeVelocity;
						Event.BodyReferenceVelocityWorldMps = C.A->LinearVelocityMps;
						Event.SeparationM = C.SeparationM;
						Result.Events.Add(Event);
						PointResult.bHadContact = true;
					}
				}
				Result.MaxPenetrationM = FMath::Max(Result.MaxPenetrationM, FMath::Max(0.0, -C.SeparationM));

				if (Options.bWarmStart)
				{
					if (const FCosmCachedContactImpulse* Cached = FindCache(CurrentCache, C.FeatureId))
					{
						const double WarmN = FMath::Max(Cached->NormalImpulseNs, 0.0);
						if (WarmN > 0.0 || !Cached->TangentImpulseWorldNs.IsNearlyZero())
						{
							FVector WarmT = Cached->TangentImpulseWorldNs;
							WarmT -= C.Normal * FVector::DotProduct(WarmT, C.Normal);
							const double MuMax = FMath::Max(C.Material.FrictionStatic, C.Material.FrictionDynamic);
							const double MaxT = MuMax * WarmN;
							if (MaxT <= 0.0)
							{
								WarmT = FVector::ZeroVector;
							}
							else if (WarmT.SizeSquared() > MaxT * MaxT)
							{
								WarmT = WarmT.GetSafeNormal() * MaxT;
							}
							if (WarmN > 0.0 || !WarmT.IsNearlyZero())
							{
								ApplyImpulse(C, C.Normal * WarmN + WarmT);
								C.LambdaNormal = WarmN;
								C.LambdaTangentWorld = WarmT;
							}
						}
					}
				}
				Work.Add(C);
			}
		}
		Result.MaxActiveContactPoints = FMath::Max(Result.MaxActiveContactPoints, Work.Num());

		// 3. Sequential impulses: hard block rows first, then scalar rows, then contacts.
		for (int32 Iteration = 0; Iteration < VelocityIterations; ++Iteration)
		{
			for (TArray<int32>& Group : BlockGroups)
			{
				if (Group.Num() >= 2 && RowWorks.IsValidIndex(Group[0]) && RowWorks[Group[0]].bInBlock)
				{
					if (!SolveHardRowBlock(Group, RowWorks))
					{
						for (const int32 RowIndex : Group)
						{
							RowWorks[RowIndex].bInBlock = false;
						}
					}
				}
			}
			for (FRowWork& Row : RowWorks)
			{
				if (!Row.bValid || Row.bInBlock)
				{
					continue;
				}
				const double V = RelativeRowVelocity(Row);
				double Delta = 0.0;
				if (Row.bSoft)
				{
					const double Denom = Row.K + Row.Gamma;
					if (Denom > ContactEpsilon)
					{
						Delta = -(V + Row.Bias + Row.Gamma * Row.Lambda) / Denom;
					}
				}
				else
				{
					Delta = -(V - Row.TargetVelocity) / Row.K;
				}
				double NewLambda = Row.Lambda + Delta;
				if (!Row.bBilateral)
				{
					NewLambda = FMath::Max(0.0, NewLambda);
				}
				const double Applied = NewLambda - Row.Lambda;
				if (FMath::Abs(Applied) > ContactEpsilon)
				{
					ApplyRowImpulse(Row, Applied);
					Row.Lambda = NewLambda;
				}
			}
			for (FWorkingPoint& C : Work)
			{
				FVector PointWorld, PointVelocity, SurfaceVelocity, RelativeVelocity;
				ComputePointKinematics(
					C, PointWorld, PointVelocity, SurfaceVelocity, RelativeVelocity);
				const double Vn = FVector::DotProduct(RelativeVelocity, C.Normal);
				double Delta = 0.0;
				if (C.bSoft)
				{
					const double Denom = C.KNormal + C.GammaSoft;
					if (Denom > ContactEpsilon)
					{
						Delta = -(Vn + C.BiasSoft + C.GammaSoft * C.LambdaNormal) / Denom;
					}
				}
				else
				{
					Delta = -(Vn + C.RestitutionBias) / C.KNormal;
				}
				const double NewLambda = FMath::Max(0.0, C.LambdaNormal + Delta);
				const double AppliedNormal = NewLambda - C.LambdaNormal;
				if (FMath::Abs(AppliedNormal) > ContactEpsilon)
				{
					ApplyImpulse(C, C.Normal * AppliedNormal);
					C.LambdaNormal = NewLambda;
				}
				if (C.LambdaNormal <= 0.0)
				{
					if (!C.LambdaTangentWorld.IsNearlyZero())
					{
						ApplyImpulse(C, -C.LambdaTangentWorld);
						C.LambdaTangentWorld = FVector::ZeroVector;
					}
					continue;
				}

				const double MuStatic = FMath::Max(C.Material.FrictionStatic, 0.0);
				const double MuDynamic = FMath::Max(C.Material.FrictionDynamic, 0.0);
				if (MuStatic <= 0.0 && MuDynamic <= 0.0)
				{
					if (!C.LambdaTangentWorld.IsNearlyZero())
					{
						ApplyImpulse(C, -C.LambdaTangentWorld);
						C.LambdaTangentWorld = FVector::ZeroVector;
					}
					continue;
				}
				ComputePointKinematics(
					C, PointWorld, PointVelocity, SurfaceVelocity, RelativeVelocity);
				const FVector TangentialBefore = RelativeVelocity
					- C.Normal * FVector::DotProduct(RelativeVelocity, C.Normal);
				if (TangentialBefore.Size() > Options.StaticFrictionVelocityThresholdMps)
				{
					C.bSliding = true;
				}
				const double Mu = C.bSliding ? MuDynamic : MuStatic;
				if (Mu <= 0.0)
				{
					if (!C.LambdaTangentWorld.IsNearlyZero())
					{
						ApplyImpulse(C, -C.LambdaTangentWorld);
						C.LambdaTangentWorld = FVector::ZeroVector;
					}
					continue;
				}

				double L1 = FVector::DotProduct(C.LambdaTangentWorld, C.T1);
				double L2 = FVector::DotProduct(C.LambdaTangentWorld, C.T2);
				if (C.KTangent1 > ContactEpsilon)
				{
					ComputePointKinematics(
						C, PointWorld, PointVelocity, SurfaceVelocity, RelativeVelocity);
					const double V1 = FVector::DotProduct(RelativeVelocity, C.T1);
					const double D1 = -V1 / C.KTangent1;
					if (FMath::Abs(D1) > ContactEpsilon)
					{
						ApplyImpulse(C, C.T1 * D1);
						L1 += D1;
					}
				}
				if (C.KTangent2 > ContactEpsilon)
				{
					ComputePointKinematics(
						C, PointWorld, PointVelocity, SurfaceVelocity, RelativeVelocity);
					const double V2 = FVector::DotProduct(RelativeVelocity, C.T2);
					const double D2 = -V2 / C.KTangent2;
					if (FMath::Abs(D2) > ContactEpsilon)
					{
						ApplyImpulse(C, C.T2 * D2);
						L2 += D2;
					}
				}
				const double Limit = Mu * C.LambdaNormal;
				const double Magnitude = FMath::Sqrt(L1 * L1 + L2 * L2);
				if (Magnitude > Limit && Magnitude > ContactEpsilon)
				{
					const double Scale = Limit / Magnitude;
					const double NewL1 = L1 * Scale;
					const double NewL2 = L2 * Scale;
					const FVector Correction = C.T1 * (NewL1 - L1) + C.T2 * (NewL2 - L2);
					ApplyImpulse(C, Correction);
					L1 = NewL1;
					L2 = NewL2;
				}
				C.LambdaTangentWorld = C.T1 * L1 + C.T2 * L2;
			}
		}

		// Record impulses applied in this substep and the final residual.
		for (const FRowWork& Row : RowWorks)
		{
			if (!Row.bValid || !RowLambda.IsValidIndex(Row.InputIndex))
			{
				continue;
			}
			RowLambda[Row.InputIndex] = Row.Lambda;
			const double V = RelativeRowVelocity(Row);
			const double Residual = Row.bSoft
				? V + Row.Bias + Row.Gamma * Row.Lambda
				: V - Row.TargetVelocity;
			Result.MaxResidualMps = FMath::Max(Result.MaxResidualMps, FMath::Abs(Residual));
		}
		for (const FWorkingPoint& C : Work)
		{
			if (Result.PointResults.IsValidIndex(C.ResultIndex))
			{
				FCosmContactPointResult& PointResult = Result.PointResults[C.ResultIndex];
				PointResult.TotalNormalImpulseNs += C.LambdaNormal;
				PointResult.TotalNormalImpulseWorldNs += C.Normal * C.LambdaNormal;
				PointResult.TotalTangentImpulseWorldNs += C.LambdaTangentWorld;
				Result.TotalNormalImpulseNs += C.LambdaNormal;
			}
			FVector PointWorld, PointVelocity, SurfaceVelocity, RelativeVelocity;
			ComputePointKinematics(C, PointWorld, PointVelocity, SurfaceVelocity, RelativeVelocity);
			const double Vn = FVector::DotProduct(RelativeVelocity, C.Normal);
			const double Residual = C.bSoft
				? Vn + C.BiasSoft + C.GammaSoft * C.LambdaNormal
				: Vn + C.RestitutionBias;
			Result.MaxResidualMps = FMath::Max(Result.MaxResidualMps, FMath::Abs(Residual));
		}

		// 4. Integrate reference-origin positions, then external torque/gyro/attitude.
		for (int32 BodyIndex = 0; BodyIndex < Bodies.Num(); ++BodyIndex)
		{
			if (FCosmVesselRigidBodyState* Body = Bodies[BodyIndex])
			{
				Body->PositionM += Body->LinearVelocityMps * H;
			}
		}
		for (int32 BodyIndex = 0; BodyIndex < Bodies.Num(); ++BodyIndex)
		{
			if (FCosmVesselRigidBodyState* Body = Bodies[BodyIndex])
			{
				const FQuat AttitudeBefore = Body->Attitude;
				const FVector OmegaBefore = Body->AngularVelocityLocalRadPerSec;
				Body->AdvanceRotation(
					ExternalTorqueAt(ExternalTorqueLocalNm, BodyIndex),
					AeroDampingAt(bApplyAeroDamping, BodyIndex), H);
				if (!Body->CenterOfMassLocalM.IsNearlyZero())
				{
					// A pure couple changes omega about the centre of mass, not
					// about the reference origin. LinearVelocityMps is the
					// reference-origin velocity (v_com - w x c), so remove the
					// offset-velocity change or the hull visibly pivots around
					// the old stage origin instead of its current mass centre.
					const FVector OffsetBefore = AttitudeBefore.RotateVector(
						FVector::CrossProduct(OmegaBefore, Body->CenterOfMassLocalM));
					const FVector OffsetAfter = Body->Attitude.RotateVector(
						FVector::CrossProduct(Body->AngularVelocityLocalRadPerSec, Body->CenterOfMassLocalM));
					Body->LinearVelocityMps += OffsetBefore - OffsetAfter;
				}
			}
		}

		// 5. Hard-contact position correction (NGS/split impulse style). Only
		// positions/attitudes change; physical velocities stay untouched.
		for (int32 PosIteration = 0; PosIteration < PositionIterations; ++PosIteration)
		{
			for (int32 M = 0; M < Manifolds.Num(); ++M)
			{
				const FCosmContactManifold& Manifold = Manifolds[M];
				if (Manifold.IsSoft())
				{
					continue;
				}
				if (!Bodies.IsValidIndex(Manifold.BodyA) || !Bodies[Manifold.BodyA])
				{
					continue;
				}
				if (Manifold.BodyB != INDEX_NONE
					&& (!Bodies.IsValidIndex(Manifold.BodyB) || !Bodies[Manifold.BodyB]))
				{
					continue;
				}
				const FVector Normal = Manifold.Normal.GetSafeNormal();
				if (Normal.IsNearlyZero())
				{
					continue;
				}
				for (const FCosmContactPoint& Point : Manifold.Points)
				{
					FWorkingPoint C;
					C.BodyA = Manifold.BodyA;
					C.BodyB = Manifold.BodyB;
					C.A = Bodies[Manifold.BodyA];
					C.B = Manifold.BodyB != INDEX_NONE ? Bodies[Manifold.BodyB] : nullptr;
					C.PointLocalM = Point.PointLocalM;
					C.PointLocalBM = Point.PointLocalBM;
					C.Normal = Normal;
					C.PlaneOffset = Manifold.PlaneOffset;
					const double Separation = ComputeSeparation(C);
					const double Penetration = -Separation - Options.PenetrationSlopM;
					if (Penetration <= 0.0)
					{
						continue;
					}
					const double K = EffectiveInverseMass(C, Normal);
					if (K <= ContactEpsilon)
					{
						continue;
					}
					const double CorrectionM = FMath::Min(
						Penetration * FMath::Clamp(Options.PositionCorrectionBeta, 0.0, 1.0),
						Options.MaxPositionCorrectionM);
					if (CorrectionM <= 0.0)
					{
						continue;
					}
					ApplyPositionImpulse(C, Normal * (CorrectionM / K));
				}
			}
		}

		// 6. Cache only contacts active in the last substep; stale contacts drop out.
		TArray<FCosmCachedContactImpulse> NextCache;
		for (const FWorkingPoint& C : Work)
		{
			SetCache(NextCache, C.FeatureId, C.LambdaNormal, C.LambdaTangentWorld);
		}
		CurrentCache = MoveTemp(NextCache);
	}

	if (Cache)
	{
		Cache->Contacts = MoveTemp(CurrentCache);
	}
	if (Rows)
	{
		for (int32 I = 0; I < Rows->Num() && RowLambda.IsValidIndex(I); ++I)
		{
			(*Rows)[I].AccumulatedImpulseNs = RowLambda[I];
		}
	}
	int32 ActivePoints = 0;
	for (const FCosmContactPointResult& PointResult : Result.PointResults)
	{
		if (PointResult.bHadContact)
		{
			++ActivePoints;
		}
	}
	Result.ActiveContactPoints = ActivePoints;
	return Result;
}
