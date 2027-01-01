#pragma once
#include "CoreMinimal.h"

namespace CosmMachVisuals
{
	struct FEnvelope
	{
		double Mist = 0.;
		double Shock = 0.;
		double AngleRad = 0.;
		bool Visible() const { return Mist + Shock > .005; }
	};

	inline FEnvelope Envelope(double Mach, double Density, double PressurePa)
	{
		FEnvelope Out;
		if (!FMath::IsFinite(Mach) || !FMath::IsFinite(Density) || !FMath::IsFinite(PressurePa)
			|| Mach < .82 || Density <= .01 || PressurePa < 500.) { return Out; }
		const double Air = FMath::SmoothStep(.01, .65, Density) * FMath::SmoothStep(500., 18000., PressurePa);
		Out.Mist = Air * FMath::SmoothStep(.82, .995, Mach) * (1. - FMath::SmoothStep(1.02, 1.29, Mach));
		Out.Shock = FMath::Sqrt(Air) * FMath::SmoothStep(1., 1.16, Mach) * (1. - FMath::SmoothStep(3., 5., Mach));
		if (Mach > 1.) { Out.AngleRad = FMath::Asin(1. / Mach); }
		return Out;
	}
}
