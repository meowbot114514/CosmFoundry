#include "CosmSurfaceAttachment.h"

#include "CosmBodyFrame.h"
#include "CosmBodyRotation.h"

namespace
{
	/** Body-fixed -> universe rotation at the given epoch. */
	FQuat BodyToUniverse(double RotationPeriodSec, double AxialTiltDeg, double UniverseTimeSec)
	{
		return FCosmBodyRotation::Evaluate(RotationPeriodSec, AxialTiltDeg, UniverseTimeSec);
	}
}

FCosmSurfaceAttachment CosmAttachment::Capture(
	FCosmBodyHandle Body, const FCosmInertialState& Inertial,
	double RotationPeriodSec, double AxialTiltDeg, double UniverseTimeSec,
	const FVector& SurfaceRelativeVelMps)
{
	FCosmSurfaceAttachment Attachment;
	Attachment.Body = Body;
	Attachment.CapturedUTSec = UniverseTimeSec;
	const FQuat Spin = BodyToUniverse(RotationPeriodSec, AxialTiltDeg, UniverseTimeSec);
	Attachment.BodyFixedPosM = Spin.UnrotateVector(Inertial.RelPosM);
	Attachment.BodyFixedAttitude = Spin.Inverse() * Inertial.Attitude;
	Attachment.BodyFixedAttitude.Normalize();
	Attachment.SurfaceRelativeVelMps = SurfaceRelativeVelMps;
	return Attachment;
}

CosmAttachment::FCosmInertialState CosmAttachment::Evaluate(
	const FCosmSurfaceAttachment& Attachment,
	double RotationPeriodSec, double AxialTiltDeg, double UniverseTimeSec)
{
	const FQuat Spin = BodyToUniverse(RotationPeriodSec, AxialTiltDeg, UniverseTimeSec);
	const FVector Omega = FCosmBodyFrame::AngularVelocityRadPerSec(
		RotationPeriodSec, AxialTiltDeg);

	FCosmInertialState State;
	State.RelPosM = Spin.RotateVector(Attachment.BodyFixedPosM);
	State.Attitude = Spin * Attachment.BodyFixedAttitude;
	State.Attitude.Normalize();
	// The surface itself moves: a parked vessel still has omega x r, and any
	// surface-relative motion rides on top of that.
	State.RelVelMps = Spin.RotateVector(Attachment.SurfaceRelativeVelMps)
		+ FVector::CrossProduct(Omega, State.RelPosM);
	return State;
}

double CosmAttachment::SurfaceSpeedMps(const FCosmSurfaceAttachment& Attachment)
{
	return Attachment.SurfaceRelativeVelMps.Size();
}
