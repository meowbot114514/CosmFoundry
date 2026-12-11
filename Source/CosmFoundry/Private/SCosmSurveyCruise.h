#pragma once

#include "CosmSurveyFlight.h"
#include "Widgets/SCompoundWidget.h"

class ACosmSurfaceFlyer;

class SCosmSurveyCruise : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCosmSurveyCruise) {}
		SLATE_ATTRIBUTE(ACosmSurfaceFlyer*, Aircraft)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args);

private:
	TAttribute<ACosmSurfaceFlyer*> Aircraft;
	FCosmSurveyCruise Targets;
};
