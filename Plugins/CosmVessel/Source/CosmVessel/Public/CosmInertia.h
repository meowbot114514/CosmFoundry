#pragma once

#include "CoreMinimal.h"

/**
 * Symmetric 3x3 inertia tensor in kg*m^2.
 *
 * Vessel assemblies need off-diagonal terms (products of inertia) as soon as
 * parts are rotated away from the stack axes or docked at an angle: a torque
 * about one axis then accelerates another. The legacy diagonal-only model is
 * kept as a view of this tensor for controllers, HUD and saves.
 */
struct COSMVESSEL_API FCosmInertiaTensor
{
	double XX = 0.0;
	double XY = 0.0;
	double XZ = 0.0;
	double YY = 0.0;
	double YZ = 0.0;
	double ZZ = 0.0;

	static FCosmInertiaTensor FromDiagonal(const FVector& DiagonalKgM2);

	/** Diagonal view used by legacy consumers (controllers, HUD, tests). */
	FVector GetDiagonal() const;

	void Add(const FCosmInertiaTensor& Other);
	void AddScaled(const FCosmInertiaTensor& Other, double Scale);
	FCosmInertiaTensor Scaled(double Scale) const;

	/** R * I * R^T: the same body expressed in axes rotated by Rotation. */
	FCosmInertiaTensor RotatedBy(const FQuat& Rotation) const;

	/** Parallel-axis term m * (|d|^2 * I - d d^T). */
	void AddParallelAxis(double MassKg, const FVector& OffsetM);

	FVector Multiply(const FVector& V) const;

	/**
	 * Symmetric inverse. Eigenvalues are floored at MinEigenvalueKgM2 so a
	 * degenerate (needle-thin or empty) assembly cannot produce an infinite
	 * angular acceleration. Falls back to identity for non-finite input.
	 */
	FCosmInertiaTensor Inverse(double MinEigenvalueKgM2 = 1.0e-3) const;

	bool IsFinite() const;
	bool IsNearlyDiagonal(double Tolerance = 1.0e-9) const;
};