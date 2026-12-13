#include "CosmInertia.h"

namespace
{
	/** Row-major rotation matrix for a unit quaternion. */
	void QuatToMatrix(const FQuat& Rotation, double R[3][3])
	{
		const FQuat Q = Rotation.GetNormalized();
		const double X = Q.X;
		const double Y = Q.Y;
		const double Z = Q.Z;
		const double W = Q.W;
		R[0][0] = 1.0 - 2.0 * (Y * Y + Z * Z);
		R[0][1] = 2.0 * (X * Y - Z * W);
		R[0][2] = 2.0 * (X * Z + Y * W);
		R[1][0] = 2.0 * (X * Y + Z * W);
		R[1][1] = 1.0 - 2.0 * (X * X + Z * Z);
		R[1][2] = 2.0 * (Y * Z - X * W);
		R[2][0] = 2.0 * (X * Z - Y * W);
		R[2][1] = 2.0 * (Y * Z + X * W);
		R[2][2] = 1.0 - 2.0 * (X * X + Y * Y);
	}

	void ToMatrix(const FCosmInertiaTensor& Tensor, double A[3][3])
	{
		A[0][0] = Tensor.XX;
		A[0][1] = Tensor.XY;
		A[0][2] = Tensor.XZ;
		A[1][0] = Tensor.XY;
		A[1][1] = Tensor.YY;
		A[1][2] = Tensor.YZ;
		A[2][0] = Tensor.XZ;
		A[2][1] = Tensor.YZ;
		A[2][2] = Tensor.ZZ;
	}

	FCosmInertiaTensor FromMatrix(const double A[3][3])
	{
		FCosmInertiaTensor Tensor;
		Tensor.XX = 0.5 * (A[0][0] + A[0][0]);
		Tensor.YY = 0.5 * (A[1][1] + A[1][1]);
		Tensor.ZZ = 0.5 * (A[2][2] + A[2][2]);
		Tensor.XY = 0.5 * (A[0][1] + A[1][0]);
		Tensor.XZ = 0.5 * (A[0][2] + A[2][0]);
		Tensor.YZ = 0.5 * (A[1][2] + A[2][1]);
		return Tensor;
	}
}

FCosmInertiaTensor FCosmInertiaTensor::FromDiagonal(const FVector& DiagonalKgM2)
{
	FCosmInertiaTensor Tensor;
	Tensor.XX = DiagonalKgM2.X;
	Tensor.YY = DiagonalKgM2.Y;
	Tensor.ZZ = DiagonalKgM2.Z;
	return Tensor;
}

FVector FCosmInertiaTensor::GetDiagonal() const
{
	return FVector(XX, YY, ZZ);
}

void FCosmInertiaTensor::Add(const FCosmInertiaTensor& Other)
{
	XX += Other.XX;
	XY += Other.XY;
	XZ += Other.XZ;
	YY += Other.YY;
	YZ += Other.YZ;
	ZZ += Other.ZZ;
}

void FCosmInertiaTensor::AddScaled(const FCosmInertiaTensor& Other, double Scale)
{
	XX += Other.XX * Scale;
	XY += Other.XY * Scale;
	XZ += Other.XZ * Scale;
	YY += Other.YY * Scale;
	YZ += Other.YZ * Scale;
	ZZ += Other.ZZ * Scale;
}

FCosmInertiaTensor FCosmInertiaTensor::Scaled(double Scale) const
{
	FCosmInertiaTensor Tensor;
	Tensor.XX = XX * Scale;
	Tensor.XY = XY * Scale;
	Tensor.XZ = XZ * Scale;
	Tensor.YY = YY * Scale;
	Tensor.YZ = YZ * Scale;
	Tensor.ZZ = ZZ * Scale;
	return Tensor;
}

FCosmInertiaTensor FCosmInertiaTensor::RotatedBy(const FQuat& Rotation) const
{
	double R[3][3];
	QuatToMatrix(Rotation, R);
	double A[3][3];
	ToMatrix(*this, A);

	double RA[3][3];
	for (int32 I = 0; I < 3; ++I)
	{
		for (int32 J = 0; J < 3; ++J)
		{
			RA[I][J] = R[I][0] * A[0][J] + R[I][1] * A[1][J] + R[I][2] * A[2][J];
		}
	}
	double Out[3][3];
	for (int32 I = 0; I < 3; ++I)
	{
		for (int32 J = 0; J < 3; ++J)
		{
			Out[I][J] = RA[I][0] * R[J][0] + RA[I][1] * R[J][1] + RA[I][2] * R[J][2];
		}
	}
	return FromMatrix(Out);
}

void FCosmInertiaTensor::AddParallelAxis(double MassKg, const FVector& OffsetM)
{
	if (MassKg <= 0.0)
	{
		return;
	}
	const double D2 = OffsetM.SizeSquared();
	XX += MassKg * (D2 - OffsetM.X * OffsetM.X);
	YY += MassKg * (D2 - OffsetM.Y * OffsetM.Y);
	ZZ += MassKg * (D2 - OffsetM.Z * OffsetM.Z);
	XY -= MassKg * OffsetM.X * OffsetM.Y;
	XZ -= MassKg * OffsetM.X * OffsetM.Z;
	YZ -= MassKg * OffsetM.Y * OffsetM.Z;
}

FVector FCosmInertiaTensor::Multiply(const FVector& V) const
{
	return FVector(
		XX * V.X + XY * V.Y + XZ * V.Z,
		XY * V.X + YY * V.Y + YZ * V.Z,
		XZ * V.X + YZ * V.Y + ZZ * V.Z);
}

FCosmInertiaTensor FCosmInertiaTensor::Inverse(double MinEigenvalueKgM2) const
{
	if (!IsFinite())
	{
		return FromDiagonal(FVector(1.0, 1.0, 1.0));
	}

	// Jacobi eigen-decomposition of the symmetric tensor.
	double A[3][3];
	ToMatrix(*this, A);
	double V[3][3] = {{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}};

	const double Scale = FMath::Abs(A[0][0]) + FMath::Abs(A[1][1]) + FMath::Abs(A[2][2]) + 1.0;
	for (int32 Sweep = 0; Sweep < 24; ++Sweep)
	{
		int32 P = 0;
		int32 Q = 1;
		double Largest = FMath::Abs(A[0][1]);
		if (FMath::Abs(A[0][2]) > Largest)
		{
			P = 0;
			Q = 2;
			Largest = FMath::Abs(A[0][2]);
		}
		if (FMath::Abs(A[1][2]) > Largest)
		{
			P = 1;
			Q = 2;
			Largest = FMath::Abs(A[1][2]);
		}
		if (Largest <= 1.0e-14 * Scale)
		{
			break;
		}

		const double Theta = 0.5 * FMath::Atan2(2.0 * A[P][Q], A[Q][Q] - A[P][P]);
		const double C = FMath::Cos(Theta);
		const double S = FMath::Sin(Theta);
		for (int32 K = 0; K < 3; ++K)
		{
			const double Kp = A[K][P];
			const double Kq = A[K][Q];
			A[K][P] = C * Kp - S * Kq;
			A[K][Q] = S * Kp + C * Kq;
		}
		for (int32 K = 0; K < 3; ++K)
		{
			const double Pk = A[P][K];
			const double Qk = A[Q][K];
			A[P][K] = C * Pk - S * Qk;
			A[Q][K] = S * Pk + C * Qk;
		}
		for (int32 K = 0; K < 3; ++K)
		{
			const double Vp = V[K][P];
			const double Vq = V[K][Q];
			V[K][P] = C * Vp - S * Vq;
			V[K][Q] = S * Vp + C * Vq;
		}
	}

	const double Floor = FMath::Max(MinEigenvalueKgM2, 1.0e-6);
	double Inv[3][3] = {{0.0, 0.0, 0.0}, {0.0, 0.0, 0.0}, {0.0, 0.0, 0.0}};
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		const double Lambda = FMath::Max(A[Axis][Axis], Floor);
		const double W = 1.0 / Lambda;
		for (int32 I = 0; I < 3; ++I)
		{
			for (int32 J = 0; J < 3; ++J)
			{
				Inv[I][J] += W * V[I][Axis] * V[J][Axis];
			}
		}
	}
	return FromMatrix(Inv);
}

bool FCosmInertiaTensor::IsFinite() const
{
	return FMath::IsFinite(XX) && FMath::IsFinite(XY) && FMath::IsFinite(XZ)
		&& FMath::IsFinite(YY) && FMath::IsFinite(YZ) && FMath::IsFinite(ZZ);
}

bool FCosmInertiaTensor::IsNearlyDiagonal(double Tolerance) const
{
	return FMath::Abs(XY) <= Tolerance && FMath::Abs(XZ) <= Tolerance
		&& FMath::Abs(YZ) <= Tolerance;
}