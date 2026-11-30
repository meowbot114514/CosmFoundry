#include "CosmNavBallWidget.h"

#include "Brushes/SlateColorBrush.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "CosmManeuverNode.h"
#include "CosmOrbitSubsystem.h"
#include "CosmPlayerController.h"
#include "CosmVesselActor.h"
#include "Engine/World.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"

namespace
{
	constexpr float NavBallSize = 230.0f;
	constexpr float NavBallRadius = 96.0f;

	void DrawPolyline(
		FSlateWindowElementList& Out,
		int32 Layer,
		const FPaintGeometry& Geometry,
		const TArray<FVector2d>& Points,
		const FLinearColor& Color,
		float Thickness = 1.2f)
	{
		if (Points.Num() >= 2)
		{
			FSlateDrawElement::MakeLines(
				Out, Layer, Geometry, Points,
				ESlateDrawEffect::None, Color, true, Thickness);
		}
	}

	void DrawLine(
		FSlateWindowElementList& Out,
		int32 Layer,
		const FPaintGeometry& Geometry,
		const FVector2d& A,
		const FVector2d& B,
		const FLinearColor& Color,
		float Thickness = 1.2f)
	{
		TArray<FVector2d> Points;
		Points.Add(A);
		Points.Add(B);
		DrawPolyline(Out, Layer, Geometry, Points, Color, Thickness);
	}

	void DrawMarker(
		FSlateWindowElementList& Out,
		int32 Layer,
		const FPaintGeometry& Geometry,
		const FVector2d& P,
		const FLinearColor& Color,
		int32 Shape)
	{
		TArray<FVector2d> Lines;
		if (Shape == 0) // circle
		{
			for (int32 I = 0; I <= 12; ++I)
			{
				const double A = 2.0 * UE_DOUBLE_PI * I / 12.0;
				Lines.Add(P + FVector2d(FMath::Cos(A), FMath::Sin(A)) * 5.0);
			}
		}
		else if (Shape == 1) // X
		{
			Lines.Add(P + FVector2d(-4.5, -4.5));
			Lines.Add(P + FVector2d(4.5, 4.5));
			Lines.Add(P + FVector2d(-4.5, 4.5));
			Lines.Add(P + FVector2d(4.5, -4.5));
		}
		else if (Shape == 2) // square
		{
			Lines.Add(P + FVector2d(-4.5, -4.5));
			Lines.Add(P + FVector2d(4.5, -4.5));
			Lines.Add(P + FVector2d(4.5, 4.5));
			Lines.Add(P + FVector2d(-4.5, 4.5));
			Lines.Add(P + FVector2d(-4.5, -4.5));
		}
		else // diamond
		{
			Lines.Add(P + FVector2d(0.0, -5.5));
			Lines.Add(P + FVector2d(5.5, 0.0));
			Lines.Add(P + FVector2d(0.0, 5.5));
			Lines.Add(P + FVector2d(-5.5, 0.0));
			Lines.Add(P + FVector2d(0.0, -5.5));
		}
		DrawPolyline(Out, Layer, Geometry, Lines, Color, 1.4f);
	}
}

void SCosmNavBall::Construct(const FArguments& InArgs)
{
	Controller = InArgs._Controller;
}

FVector2D SCosmNavBall::ComputeDesiredSize(float) const
{
	return FVector2D(NavBallSize, NavBallSize);
}

int32 SCosmNavBall::OnPaint(
	const FPaintArgs& Args,
	const FGeometry& AllottedGeometry,
	const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements,
	int32 LayerId,
	const FWidgetStyle& InWidgetStyle,
	bool bParentEnabled) const
{
	(void)Args;
	(void)MyCullingRect;
	(void)InWidgetStyle;
	(void)bParentEnabled;

	ACosmPlayerController* PC = Controller.Get();
	if (!PC)
	{
		return LayerId;
	}
	AVessel* Vessel = Cast<AVessel>(PC->GetPawn());
	if (!Vessel)
	{
		return LayerId;
	}

	const FVector2D Size = AllottedGeometry.GetLocalSize();
	const FVector2d Center(Size.X * 0.5, Size.Y * 0.5);
	const FPaintGeometry Paint = AllottedGeometry.ToPaintGeometry();

	// The dark backing/border is supplied by the controller's SBorder. Keeping
	// this widget transparent avoids theme-dependent solid-brush fills.
	(void)LayerId;

	// Reference axes in the vessel's local frame. The rocket's nose is local
	// +Z, so +Z is the navball center and +X/+Y provide a stable roll frame.
	FVector Nose = Vessel->GetActorUpVector().GetSafeNormal();
	if (Nose.IsNearlyZero())
	{
		Nose = FVector::UpVector;
	}
	FVector Right = Vessel->GetActorRightVector().GetSafeNormal();
	Right = (Right - Nose * FVector::DotProduct(Right, Nose)).GetSafeNormal();
	if (Right.IsNearlyZero())
	{
		Right = FVector::CrossProduct(Nose, FVector::ForwardVector).GetSafeNormal();
	}
	FVector BallUp = Vessel->GetActorForwardVector().GetSafeNormal();
	BallUp = (BallUp - Nose * FVector::DotProduct(BallUp, Nose)
		- Right * FVector::DotProduct(BallUp, Right)).GetSafeNormal();
	if (BallUp.IsNearlyZero())
	{
		BallUp = FVector::CrossProduct(Right, Nose).GetSafeNormal();
	}

	FVector BodyUp = FVector::UpVector;
	if (UWorld* World = Vessel->GetWorld())
	{
		if (UCosmOrbitSubsystem* Orbit =
			World->GetSubsystem<UCosmOrbitSubsystem>())
		{
			FCosmBodyInfo Info;
			if (Orbit->GetBodyInfo(Orbit->FindSOIBody(
				Vessel->GetUniversePosMeters()), Info))
			{
				const FVector Radial = (Vessel->GetUniversePosMeters()
					- Info.UniPosM).GetSafeNormal();
				if (!Radial.IsNearlyZero())
				{
					BodyUp = Radial;
				}
			}
		}
	}

	// Horizon and pitch ladder.
	const double PitchSin = FMath::Clamp(
		FVector::DotProduct(Nose, BodyUp), -1.0, 1.0);
	const double PitchRad = FMath::Asin(PitchSin);
	const double Ux = FVector::DotProduct(BodyUp, Right);
	const double Uy = FVector::DotProduct(BodyUp, BallUp);
	const double RollRad = (FMath::Abs(Ux) + FMath::Abs(Uy) > 0.001)
		? FMath::Atan2(Ux, Uy) : 0.0;
	FVector2d HorizonDir(-FMath::Sin(RollRad), FMath::Cos(RollRad));
	const double HorizonLen = HorizonDir.Size();
	if (HorizonLen > 1.0e-6)
	{
		HorizonDir /= HorizonLen;
	}
	const FVector2d HorizonNormal(HorizonDir.Y, -HorizonDir.X);
	const double HorizonOffset = FMath::Sin(PitchRad) * NavBallRadius * 0.92;

	const FLinearColor HorizonColor(0.42f, 0.70f, 0.95f, 0.95f);
	const FLinearColor LadderColor(0.28f, 0.48f, 0.68f, 0.75f);
	for (int32 Line = -2; Line <= 2; ++Line)
	{
		if (Line == 0)
		{
			continue;
		}
		const double Off = HorizonOffset + Line * NavBallRadius * 0.22;
		const double Half = NavBallRadius * (0.90 - FMath::Abs(Line) * 0.12);
		const FVector2d A = Center + HorizonNormal * Off - HorizonDir * Half;
		const FVector2d B = Center + HorizonNormal * Off + HorizonDir * Half;
		DrawLine(OutDrawElements, LayerId + 2, Paint, A, B, LadderColor, 1.0f);
	}
	{
		const double Clamped = FMath::Clamp(
			HorizonOffset, -NavBallRadius * 0.86, NavBallRadius * 0.86);
		const FVector2d A = Center + HorizonNormal * Clamped
			- HorizonDir * NavBallRadius * 0.91;
		const FVector2d B = Center + HorizonNormal * Clamped
			+ HorizonDir * NavBallRadius * 0.91;
		DrawLine(OutDrawElements, LayerId + 3, Paint, A, B, HorizonColor, 1.8f);
	}

	// Roll pointer at the ball perimeter.
	const FVector2d RollDir(-FMath::Sin(RollRad), FMath::Cos(RollRad));
	const FVector2d RollPos = Center + RollDir * (NavBallRadius * 0.99);
	const FVector2d RollTangent(-RollDir.Y, RollDir.X);
	TArray<FVector2d> RollPointer;
	RollPointer.Add(RollPos - RollTangent * 5.0 - RollDir * 7.0);
	RollPointer.Add(RollPos + RollTangent * 5.0 - RollDir * 7.0);
	RollPointer.Add(RollPos);
	DrawPolyline(OutDrawElements, LayerId + 3, Paint, RollPointer,
		FLinearColor(0.95f, 0.82f, 0.35f, 1.0f), 1.6f);

	// Fixed nose reticle at the sphere center.
	DrawLine(OutDrawElements, LayerId + 4, Paint,
		Center + FVector2d(-7.0, 0.0), Center + FVector2d(7.0, 0.0),
		FLinearColor(1.0f, 0.95f, 0.55f, 0.95f), 1.4f);
	DrawLine(OutDrawElements, LayerId + 4, Paint,
		Center + FVector2d(0.0, -7.0), Center + FVector2d(0.0, 7.0),
		FLinearColor(1.0f, 0.95f, 0.55f, 0.95f), 1.4f);

	struct FDirectionMarker
	{
		FVector Direction;
		FLinearColor Color;
		int32 Shape = 0;
	};
	TArray<FDirectionMarker> Markers;
	const FVector Prograde = Vessel->GetUniverseVelMps().GetSafeNormal();
	if (!Prograde.IsNearlyZero())
	{
		Markers.Add({ Prograde, FLinearColor(0.30f, 1.0f, 0.45f), 0 });
		Markers.Add({ -Prograde, FLinearColor(0.30f, 1.0f, 0.45f), 1 });
	}
	Markers.Add({ BodyUp, FLinearColor(0.35f, 0.95f, 1.0f), 3 });
	Markers.Add({ -BodyUp, FLinearColor(0.35f, 0.95f, 1.0f), 1 });

	const FVector Normal = FVector::CrossProduct(BodyUp, Prograde).GetSafeNormal();
	if (!Normal.IsNearlyZero())
	{
		Markers.Add({ Normal, FLinearColor(0.78f, 0.55f, 1.0f), 2 });
		Markers.Add({ -Normal, FLinearColor(0.78f, 0.55f, 1.0f), 1 });
	}

	FCosmManeuverNode Node;
	if (PC->GetActiveManeuverNode(Node) && Node.bValid)
	{
		const FVector Burn = Node.DeltaVMps.GetSafeNormal();
		if (!Burn.IsNearlyZero())
		{
			Markers.Add({ Burn, FLinearColor(1.0f, 0.45f, 1.0f), 3 });
			Markers.Add({ -Burn, FLinearColor(1.0f, 0.45f, 1.0f), 1 });
		}
	}

	const FCosmBodyHandle Target = PC->GetNavigationTarget();
	if (Target.IsValid())
	{
		if (UWorld* World = Vessel->GetWorld())
		{
			if (UCosmOrbitSubsystem* Orbit =
				World->GetSubsystem<UCosmOrbitSubsystem>())
			{
				FCosmBodyInfo TargetInfo;
				if (Orbit->GetBodyInfo(Target, TargetInfo))
				{
					const FVector ToTarget = (TargetInfo.UniPosM
						- Vessel->GetUniversePosMeters()).GetSafeNormal();
					if (!ToTarget.IsNearlyZero())
					{
						Markers.Add({ ToTarget, FLinearColor(1.0f, 0.88f, 0.25f), 0 });
						Markers.Add({ -ToTarget, FLinearColor(1.0f, 0.88f, 0.25f), 1 });
					}
				}
			}
		}
	}

	for (const FDirectionMarker& Marker : Markers)
	{
		const double X = FVector::DotProduct(Marker.Direction, Right);
		const double Y = FVector::DotProduct(Marker.Direction, BallUp);
		const double Z = FVector::DotProduct(Marker.Direction, Nose);
		const double Denom = 1.0 + FMath::Max(Z, -0.82);
		FVector2d Offset(X / Denom, -Y / Denom);
		const double Len = Offset.Size();
		if (Len > 0.97)
		{
			Offset *= 0.97 / Len;
		}
		const FVector2d P = Center + Offset * NavBallRadius;
		DrawMarker(OutDrawElements, LayerId + 5, Paint, P,
			Marker.Color, Marker.Shape);
	}

	// Circle outline (draw with lines; a rounded-box brush would cover the
	// markers with its fill and render as a white square on some themes).
	TArray<FVector2d> BallEdge;
	for (int32 I = 0; I <= 64; ++I)
	{
		const double A = 2.0 * UE_DOUBLE_PI * I / 64.0;
		BallEdge.Add(Center
			+ FVector2d(FMath::Cos(A), FMath::Sin(A)) * NavBallRadius);
	}
	DrawPolyline(OutDrawElements, LayerId + 6, Paint, BallEdge,
		FLinearColor(0.35f, 0.62f, 0.90f, 0.95f), 1.8f);
	return LayerId + 7;
}
