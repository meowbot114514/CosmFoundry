#include "CosmContact.h"

namespace
{
	FCosmContactManifold MakeEmptyManifold(int32 BodyA, int32 BodyB)
	{
		FCosmContactManifold Out;
		Out.BodyA = BodyA;
		Out.BodyB = BodyB;
		return Out;
	}

	FCosmPlane NormalizePlane(const FCosmPlane& Plane)
	{
		const FVector Normal = Plane.Normal.GetSafeNormal();
		if (Normal.IsNearlyZero())
		{
			return FCosmPlane();
		}
		return FCosmPlane{ Normal, Plane.Offset };
	}
}

FCosmContactMaterial CosmContact::CombineMaterials(
	const FCosmContactMaterial& A, const FCosmContactMaterial& B)
{
	FCosmContactMaterial Out;
	Out.FrictionStatic = FMath::Sqrt(FMath::Max(A.FrictionStatic, 0.0) * FMath::Max(B.FrictionStatic, 0.0));
	Out.FrictionDynamic = FMath::Sqrt(FMath::Max(A.FrictionDynamic, 0.0) * FMath::Max(B.FrictionDynamic, 0.0));
	Out.Restitution = FMath::Min(FMath::Max(A.Restitution, 0.0), FMath::Max(B.Restitution, 0.0));
	if (A.IsSoft() && B.IsSoft())
	{
		Out.StiffnessNPerM = FMath::Min(A.StiffnessNPerM, B.StiffnessNPerM);
		Out.DampingNsPerM = FMath::Min(A.DampingNsPerM, B.DampingNsPerM);
	}
	return Out;
}

FCosmContactManifold CosmContact::MakeSpherePlaneManifold(
	int32 BodyA, const FVector& CenterWorldM, const FQuat& Attitude,
	double RadiusM, const FCosmPlane& InPlane, const FCosmContactMaterial& Material,
	int32 BaseFeatureId)
{
	FCosmContactManifold Out = MakeEmptyManifold(BodyA, INDEX_NONE);
	const FCosmPlane Plane = NormalizePlane(InPlane);
	Out.Normal = Plane.Normal;
	Out.PlaneOffset = Plane.Offset;
	Out.Material = Material;
	if (RadiusM <= 0.0 || !FMath::IsFinite(RadiusM))
	{
		return Out;
	}
	const double Separation = FVector::DotProduct(CenterWorldM, Plane.Normal) - RadiusM - Plane.Offset;
	if (Separation > GenerationSlopM)
	{
		return Out;
	}
	FCosmContactPoint Point;
	Point.FeatureId = BaseFeatureId;
	Point.InitialSeparationM = Separation;
	// The contact point on the sphere lies toward the plane, opposite the normal.
	const FQuat SafeAttitude = Attitude.GetNormalized();
	Point.PointLocalM = SafeAttitude.UnrotateVector(-Plane.Normal * RadiusM);
	Out.Points.Add(Point);
	return Out;
}

FCosmContactManifold CosmContact::MakeBoxPlaneManifold(
	int32 BodyA, const FVector& CenterWorldM, const FQuat& Attitude,
	const FVector& HalfExtentM, const FCosmPlane& InPlane, const FCosmContactMaterial& Material,
	int32 BaseFeatureId)
{
	FCosmContactManifold Out = MakeEmptyManifold(BodyA, INDEX_NONE);
	const FCosmPlane Plane = NormalizePlane(InPlane);
	Out.Normal = Plane.Normal;
	Out.PlaneOffset = Plane.Offset;
	Out.Material = Material;
	const FVector Extent = HalfExtentM.GetAbs();
	if (Extent.IsNearlyZero() || Extent.ContainsNaN())
	{
		return Out;
	}
	const FQuat SafeAttitude = Attitude.GetNormalized();

	struct FCandidate
	{
		int32 VertexIndex = 0;
		double Separation = 0.0;
		FVector LocalPoint = FVector::ZeroVector;
	};
	TArray<FCandidate, TInlineAllocator<8>> Candidates;
	for (int32 Ix = 0; Ix < 2; ++Ix)
	{
		for (int32 Iy = 0; Iy < 2; ++Iy)
		{
			for (int32 Iz = 0; Iz < 2; ++Iz)
			{
				const int32 VertexIndex = Ix + Iy * 2 + Iz * 4;
				const FVector LocalPoint(
					Ix ? Extent.X : -Extent.X,
					Iy ? Extent.Y : -Extent.Y,
					Iz ? Extent.Z : -Extent.Z);
				const FVector WorldPoint = CenterWorldM + SafeAttitude.RotateVector(LocalPoint);
				const double Separation = FVector::DotProduct(WorldPoint, Plane.Normal) - Plane.Offset;
				if (Separation <= GenerationSlopM)
				{
					Candidates.Add(FCandidate{ VertexIndex, Separation, LocalPoint });
				}
			}
		}
	}
	Candidates.Sort([](const FCandidate& A, const FCandidate& B)
	{
		if (!FMath::IsNearlyEqual(A.Separation, B.Separation, 1.0e-12))
		{
			return A.Separation < B.Separation;
		}
		return A.VertexIndex < B.VertexIndex;
	});
	const int32 Count = FMath::Min(Candidates.Num(), MaxManifoldPoints);
	Out.Points.Reserve(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const FCandidate& Candidate = Candidates[Index];
		FCosmContactPoint Point;
		Point.FeatureId = BaseFeatureId + Candidate.VertexIndex;
		Point.PointLocalM = Candidate.LocalPoint;
		Point.InitialSeparationM = Candidate.Separation;
		Out.Points.Add(Point);
	}
	return Out;
}

FCosmContactManifold CosmContact::MakeSphereSphereManifold(
	int32 BodyA, const FVector& CenterAWorldM, const FQuat& AttitudeA, double RadiusA,
	int32 BodyB, const FVector& CenterBWorldM, const FQuat& AttitudeB, double RadiusB,
	const FCosmContactMaterial& Material, int32 BaseFeatureId)
{
	FCosmContactManifold Out = MakeEmptyManifold(BodyA, BodyB);
	Out.Material = Material;
	if (RadiusA <= 0.0 || RadiusB <= 0.0 || !FMath::IsFinite(RadiusA) || !FMath::IsFinite(RadiusB))
	{
		return Out;
	}
	const FVector Delta = CenterAWorldM - CenterBWorldM;
	const double Distance = Delta.Size();
	const double Separation = Distance - RadiusA - RadiusB;
	if (Separation > GenerationSlopM)
	{
		return Out;
	}
	Out.Normal = Distance > 1.0e-9 ? Delta / Distance : FVector::UpVector;
	const FVector PointAWorld = CenterAWorldM - Out.Normal * RadiusA;
	const FVector PointBWorld = CenterBWorldM + Out.Normal * RadiusB;
	FCosmContactPoint Point;
	Point.FeatureId = BaseFeatureId;
	Point.InitialSeparationM = Separation;
	Point.PointLocalM = AttitudeA.GetNormalized().UnrotateVector(PointAWorld - CenterAWorldM);
	Point.PointLocalBM = AttitudeB.GetNormalized().UnrotateVector(PointBWorld - CenterBWorldM);
	Out.Points.Add(Point);
	return Out;
}

FCosmContactManifold CosmContact::MakeSphereBoxManifold(
	int32 BodyA, const FVector& SphereCenterWorldM, const FQuat& SphereAttitude, double RadiusM,
	int32 BodyB, const FVector& BoxCenterWorldM, const FQuat& BoxAttitude, const FVector& BoxHalfExtentM,
	const FCosmContactMaterial& Material, int32 BaseFeatureId)
{
	FCosmContactManifold Out = MakeEmptyManifold(BodyA, BodyB);
	Out.Material = Material;
	const FVector Extent = BoxHalfExtentM.GetAbs();
	if (RadiusM <= 0.0 || Extent.IsNearlyZero() || Extent.ContainsNaN())
	{
		return Out;
	}
	const FQuat SafeSphereAttitude = SphereAttitude.GetNormalized();
	const FQuat SafeBoxAttitude = BoxAttitude.GetNormalized();
	const FVector CenterInBox = SafeBoxAttitude.UnrotateVector(SphereCenterWorldM - BoxCenterWorldM);

	double Separation = 0.0;
	FVector NormalWorld = FVector::UpVector;
	FVector PointOnBoxLocal = FVector::ZeroVector;
	FVector PointOnSphereWorld = FVector::ZeroVector;

	const FVector Closest(
		FMath::Clamp(CenterInBox.X, -Extent.X, Extent.X),
		FMath::Clamp(CenterInBox.Y, -Extent.Y, Extent.Y),
		FMath::Clamp(CenterInBox.Z, -Extent.Z, Extent.Z));
	const FVector Outside = CenterInBox - Closest;
	const double OutsideDistance = Outside.Size();
	if (OutsideDistance > 1.0e-9)
	{
		Separation = OutsideDistance - RadiusM;
		if (Separation > GenerationSlopM)
		{
			return Out;
		}
		PointOnBoxLocal = Closest;
		const FVector NormalBox = Outside / OutsideDistance;
		NormalWorld = SafeBoxAttitude.RotateVector(NormalBox);
		PointOnSphereWorld = SphereCenterWorldM - NormalWorld * RadiusM;
	}
	else
	{
		// Sphere center is inside the box: pick the nearest face to exit through.
		double BestDistance = TNumericLimits<double>::Max();
		int32 BestAxis = 0;
		double BestSign = 1.0;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const double PositiveGap = Extent[Axis] - CenterInBox[Axis];
			const double NegativeGap = CenterInBox[Axis] + Extent[Axis];
			if (PositiveGap < BestDistance)
			{
				BestDistance = FMath::Max(PositiveGap, 0.0);
				BestAxis = Axis;
				BestSign = 1.0;
			}
			if (NegativeGap < BestDistance)
			{
				BestDistance = FMath::Max(NegativeGap, 0.0);
				BestAxis = Axis;
				BestSign = -1.0;
			}
		}
		Separation = BestDistance - RadiusM;
		if (Separation > GenerationSlopM)
		{
			return Out;
		}
		FVector NormalBox = FVector::ZeroVector;
		NormalBox[BestAxis] = BestSign;
		NormalWorld = SafeBoxAttitude.RotateVector(NormalBox);
		PointOnBoxLocal = CenterInBox;
		PointOnBoxLocal[BestAxis] = BestSign * Extent[BestAxis];
		PointOnSphereWorld = SphereCenterWorldM + NormalWorld * RadiusM;
	}

	Out.Normal = NormalWorld;
	FCosmContactPoint Point;
	Point.FeatureId = BaseFeatureId;
	Point.InitialSeparationM = Separation;
	Point.PointLocalM = SafeSphereAttitude.UnrotateVector(PointOnSphereWorld - SphereCenterWorldM);
	Point.PointLocalBM = PointOnBoxLocal;
	Out.Points.Add(Point);
	return Out;
}
