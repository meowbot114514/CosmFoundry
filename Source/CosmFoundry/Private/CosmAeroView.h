#pragma once
#include "CosmAeroLab.h"
#include "Styling/SlateBrush.h"

class FPreviewScene;
class USceneCaptureComponent2D;
class UStaticMeshComponent;
class UTextureRenderTarget2D;

namespace CosmAeroLab
{
/** An isolated, non-simulating preview world. Camera axes also project the overlay. */
class FArticleView
{
public:
	FArticleView();
	~FArticleView();
	void Build(const UVesselDefinition& Craft, const FTunnel& T);
	void SetPose(const FQuat& Rotation);
	void Orbit(double Dx, double Dy);
	void Capture();
	FVector2D Vector(const FVector& D) const;
	FVector2D Position(const FVector& P) const;
	bool Ready() const { return !Meshes.IsEmpty(); }
	FSlateBrush Brush;
private:
	TUniquePtr<FPreviewScene> Scene;
	TStrongObjectPtr<UTextureRenderTarget2D> Target;
	USceneCaptureComponent2D* Camera = nullptr;
	TArray<UStaticMeshComponent*> Meshes;
	FVector Center = FVector::ZeroVector;
	FVector Right = FVector::UpVector, Up = FVector::ForwardVector;
	double Azimuth = 23., Elevation = -18., WidthM = 10.;
	FQuat Pose = FQuat::Identity;
	int32 Warmup = 0;
	bool bDirty = false;
};
}
