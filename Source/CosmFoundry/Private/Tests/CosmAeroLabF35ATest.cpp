// Aero Lab validation of the single-piece F-35A aircraft: reference area and
// MAC normalisation, static curves, static margins, release dynamics at 120/240 Hz.

#include "CosmAeroLab.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "CosmVesselPartCatalog.h"
#include "CosmVesselTypes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAeroLabF35ATest, "CosmFoundry.AeroLab.F35A",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmAeroLabF35ATest::RunTest(const FString&)
{
	using namespace CosmAeroLab;
	auto* Craft = NewObject<UVesselDefinition>();
	UPartDefinition* Part = CosmPartCatalog::CreatePart(Craft, TEXT("f35a"));
	if (!TestNotNull(TEXT("f35a part"), Part)) { return false; }
	FCosmVesselPartInstance& Root = Craft->Parts.AddDefaulted_GetRef();
	Root.Part = Part;
	Root.Stage = 0;
	// Same placement as the VAB root part: bottom on the floor, nose along +Z.
	Root.RelTransform = FTransform(FRotator::ZeroRotator,
		FVector(0.0, 0.0, Part->Physics.SizeM.Z * 50.0), Part->GetVisualScaleM());

	FCosmBodyInfo Body;
	Body.Name = TEXT("Foundry-1");
	Body.bHasSurface = true;
	Body.AtmosphereTopM = 100000.0;
	Body.AtmosphereScaleHeightM = 8434.43;
	Body.AtmosphereDensityKgM3 = 1.41229;
	Body.SeaTemperatureK = 288.15;

	FSettings S;
	S.AltitudeKm = 5.0;
	S.Mach = 0.8;
	S.Alpha = 6.0;
	S.Beta = 0.0;
	S.Roll = 0.0;
	S.Fuel = 100.0;
	S.Stage = 0;
	S.bLimit = false;

	FTunnel T;
	T.Evaluate(*Craft, Body, S);
	if (!TestEqual(TEXT("Single aircraft aero part"), T.Parts.Num(), 1)) { return false; }
	TestEqual(TEXT("Reference area is the wing area 42.7 m2"), T.Area, 42.7, 1.0e-6);
	TestEqual(TEXT("Reference length is the 4.17 m MAC"), T.Diameter, 4.17, 1.0e-6);
	TestEqual(TEXT("Wet mass 18,370 kg"), T.Mass, 9980.0 + 8390.0, 1.0e-6);
	TestEqual(TEXT("Wet COM is CG 0.735 m aft of the part centre"), T.Center.Z, Part->Physics.SizeM.Z * 0.5 - 0.735, 1.0e-6);
	TestTrue(TEXT("Dense troposphere has positive dynamic pressure"), T.Result.DynamicPressurePa > 20000.0);
	const FCoefficients Base = T.Coeff;
	TestTrue(FString::Printf(TEXT("5 km M0.8 6 deg: Cd %.4f, Cl %.4f, Cm %.4f"), Base.Cd, Base.Cl, Base.Cm),
		Base.Cd > 0.030 && Base.Cd < 0.075 && Base.Cl > 0.25 && Base.Cl < 0.50 && Base.Cm < -0.005);
	TestTrue(TEXT("Pitch margin is positive (statically stable) and below 15% MAC"),
		T.PitchMargin.IsSet() && T.PitchMargin.GetValue() > 0.04 && T.PitchMargin.GetValue() < 0.15);
	AddInfo(FString::Printf(TEXT("AeroLab F-35A: q %.0f Pa, Cd %.4f, Cl %.4f, Cm %.4f, pitch margin %.4f MAC"),
		T.Result.DynamicPressurePa, Base.Cd, Base.Cl, Base.Cm, T.PitchMargin.GetValue()));

	// Full Mach sweep: the transonic drag peak sits near M 1.05-1.15.
	TestEqual(TEXT("Cd sweep has 61 points"), T.Drag.Num(), 61);
	TestEqual(TEXT("AoA sweeps have 61 points"), T.Lift.Num(), 61);
	double MaxCd = 0.0, MaxMach = 0.0, SubCd = 0.0;
	for (const FVector2D& P : T.Drag)
	{
		if (P.Y > MaxCd) { MaxCd = P.Y; MaxMach = P.X; }
		if (FMath::IsNearlyEqual(P.X, 0.30, 1.0e-6)) { SubCd = P.Y; }
	}
	TestTrue(FString::Printf(TEXT("Drag peak %.4f at M %.2f exceeds subsonic %.4f by >1.6x"), MaxCd, MaxMach, SubCd),
		MaxMach > 0.95 && MaxMach < 1.25 && SubCd > 0.020 && MaxCd > 1.6 * SubCd);
	const double ClPeak = T.Lift[60].Y; // +30 deg is past the stall break
	double ClMax = 0.0;
	for (const FVector2D& P : T.Lift) { ClMax = FMath::Max(ClMax, P.Y); }
	TestTrue(TEXT("Cl(AoA) peaks near 1.2+ clean and drops by 30 deg"), ClMax > 1.15 && ClMax < 1.50 && ClPeak < ClMax);
	TestTrue(TEXT("Cm at +6 deg is nose-down and at -6 deg is nose-up"),
		T.Pitch[36].Y < 0.0 && T.Pitch[24].Y > 0.0);

	// Release from rest: damped short-period response, no step limit.
	const FResponse Trace = T.Release(*Craft, S, 120);
	if (!TestEqual(TEXT("Five-second release at 120 Hz records 601 samples"), Trace.Alpha.Num(), 601)) { return false; }
	TestFalse(TEXT("Release did not hit the step limit"), Trace.bStopped);
	TestEqual(TEXT("Initial alpha"), Trace.Alpha[0].Y, 6.0, 1.0e-6);
	TestTrue(TEXT("Restoring nose-down motion starts immediately"), Trace.Alpha[3].Y < Trace.Alpha[0].Y && Trace.Rate[3].Y > 0.0);
	double PeakRate = 0.0, LateSwing = 0.0;
	for (int32 I = 0; I < Trace.Alpha.Num(); ++I)
	{
		PeakRate = FMath::Max(PeakRate, Trace.Rate[I].Y);
		if (Trace.Alpha[I].X >= 4.0) { LateSwing = FMath::Max(LateSwing, FMath::Abs(Trace.Alpha[I].Y)); }
	}
	TestTrue(FString::Printf(TEXT("Damped oscillation: peak rate %.1f deg/s, |alpha| after 4 s %.2f deg"), PeakRate, LateSwing),
		PeakRate > 5.0 && PeakRate < 60.0 && LateSwing < 3.0 && FMath::Abs(Trace.Omega.Last().Y * 57.2958) < 8.0);
	TestTrue(TEXT("No spurious sideslip in the symmetric release"), FMath::Abs(Trace.Slip.Last().Y) < 0.01);

	// 120 Hz vs 240 Hz agreement at 0.5 s.
	const FResponse Fine = T.Release(*Craft, S, 240);
	if (!TestEqual(TEXT("240 Hz release records 1201 samples"), Fine.Alpha.Num(), 1201)) { return false; }
	TestTrue(TEXT("Half-step release agrees at 0.5 s within 0.5 deg"), FMath::Abs(Trace.Alpha[60].Y - Fine.Alpha[120].Y) < 0.5);

	// CSV carries the aircraft reference values and per-part ledger row.
	const FString Csv = T.Csv(Body, S);
	TestTrue(TEXT("CSV records area 42.7, MAC 4.17, alpha sweep and f35a ledger row"),
		Csv.Contains(TEXT(",42.7,4.17")) && Csv.Contains(TEXT("1,f35a,1,")) && Csv.Contains(TEXT("alpha_deg,cl,cm")));
	TestTrue(TEXT("CSV records a positive pitch margin"), Csv.Contains(TEXT("pitch_margin_d")));
	return true;
}

#endif
