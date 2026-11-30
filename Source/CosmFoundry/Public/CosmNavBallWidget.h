#pragma once

#include "CoreMinimal.h"
#include "Widgets/SLeafWidget.h"

class ACosmPlayerController;

/**
 * Compact KSP-style attitude/navball overlay. It is presentation-only: the
 * controller/vessel state is queried each paint so it never owns gameplay
 * state. The body is drawn as a projected hemisphere with a horizon, pitch
 * ladder, fixed nose reticle, and colored orbital-direction markers.
 */
class SCosmNavBall : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SCosmNavBall) {}
		SLATE_ARGUMENT(TWeakObjectPtr<ACosmPlayerController>, Controller)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;
	virtual int32 OnPaint(
		const FPaintArgs& Args,
		const FGeometry& AllottedGeometry,
		const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements,
		int32 LayerId,
		const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override;

private:
	TWeakObjectPtr<ACosmPlayerController> Controller;
};
