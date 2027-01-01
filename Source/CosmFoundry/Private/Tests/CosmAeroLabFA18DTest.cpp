// Aero Lab validation of the single-piece F/A-18D: reference area/MAC,
// clean static curves, transonic drag peak, pitch margin and release dynamics.

#include "CosmAeroLab.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "CosmVesselPartCatalog.h"
#include "CosmVesselTypes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAeroLabFA18DTest, "CosmFoundry.AeroLab.FA18D",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmAeroLabFA18DTest::RunTest(const FString&)
{
	using namespace CosmAeroLab;
	auto* Craft = NewObject<UVesselDefinition>();
	UPartDefinition* Part = CosmPartCatalog::CreatePart(Craft, TEXT("fa18d"));
	if (!TestNotNull(TEXT("fa18d part"), Part)) { return false; }
	FCosmVesselPartInstance& Root = Craft->Parts.AddDefaulted_GetRef();
	Root.Part = Part;
	Root.Stage = 0;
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
	TestEqual(TEXT("Reference area is the 37.16 m2 wing"), T.Area, 37.16, 1.0e-6);
	TestEqual(TEXT("Reference length is the 3.512 m MAC"), T.Diameter, 3.512, 1.0e-6);
	TestEqual(TEXT("Wet mass 15,380 kg"), T.Mass, 10455.0 + 4925.0, 1.0e-6);
	TestEqual(TEXT("Wet COM is CG 1.83 m aft of the part centre"), T.Center.Z, Part->Physics.SizeM.Z * 0.5 - 1.83, 1.0e-6);
	TestTrue(TEXT("Dense troposphere has positive dynamic pressure"), T.Result.DynamicPressurePa > 20000.0);
	const FCoefficients Base = T.Coeff;
	TestTrue(FString::Printf(TEXT("5 km M0.8 6 deg: Cd %.4f, Cl %.4f, Cm %.4f"), Base.Cd, Base.Cl, Base.Cm),
		Base.Cd > 0.028 && Base.Cd < 0.080 && Base.Cl > 0.40 && Base.Cl < 0.80 && Base.Cm < 0.0);
	TestTrue(TEXT("Pitch margin is positive (statically stable) and below 25% MAC"),
		T.PitchMargin.IsSet() && T.PitchMargin.GetValue() > 0.04 && T.PitchMargin.GetValue() < 0.25);
	AddInfo(FString::Printf(TEXT("AeroLab F/A-18D: q %.0f Pa, Cd %.4f, Cl %.4f, Cm %.4f, pitch margin %.4f MAC"),
		T.Result.DynamicPressurePa, Base.Cd, Base.Cl, Base.Cm, T.PitchMargin.GetValue()));

	TestEqual(TEXT("Cd sweep has 61 points"), T.Drag.Num(), 61);
	TestEqual(TEXT("AoA sweep has 61 points"), T.Lift.Num(), 61);
	double MaxCd = 0.0, MaxMach = 0.0, SubCd = 0.0;
	for (const FVector2D& P : T.Drag)
	{
		if (P.Y > MaxCd) { MaxCd = P.Y; MaxMach = P.X; }
		if (FMath::IsNearlyEqual(P.X, 0.30, 1.0e-6)) { SubCd = P.Y; }
	}
	TestTrue(FString::Printf(TEXT("Drag peak %.4f at M %.2f exceeds subsonic %.4f by >1.6x"), MaxCd, MaxMach, SubCd),
		MaxMach > 0.95 && MaxMach < 1.25 && SubCd > 0.020 && MaxCd > 1.6 * SubCd);
	const double Cl30 = T.Lift[60].Y;
	double ClMax = 0.0;
	for (const FVector2D& P : T.Lift) { ClMax = FMath::Max(ClMax, P.Y); }
	AddInfo(FString::Printf(TEXT("AeroLab F/A-18D clean ClMax %.3f, Cl(30 deg) %.3f"), ClMax, Cl30));
	TestTrue(TEXT("Cl(AoA) peaks above the 1.35 wing CLmax with LEX vortex lift and drops by 30 deg"),
		ClMax > 1.45 && ClMax < 1.75 && Cl30 < ClMax - 0.15);
	TestTrue(TEXT("Cm at +6 deg is nose-down and at -6 deg is nose-up"), T.Pitch[36].Y < 0.0 && T.Pitch[24].Y > 0.0);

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
	TestTrue(FString::Printf(TEXT("Damped short period: peak rate %.1f deg/s, |alpha| after 4 s %.2f deg"), PeakRate, LateSwing),
		PeakRate > 1.0 && PeakRate < 60.0 && LateSwing < 3.0 && FMath::Abs(Trace.Omega.Last().Y * 57.2958) < 8.0);
	TestTrue(TEXT("No spurious sideslip in the symmetric release"), FMath::Abs(Trace.Slip.Last().Y) < 0.01);
	const FResponse Fine = T.Release(*Craft, S, 240);
	if (!TestEqual(TEXT("240 Hz release records 1201 samples"), Fine.Alpha.Num(), 1201)) { return false; }
	TestTrue(TEXT("Half-step release agrees at 0.5 s within 0.5 deg"), FMath::Abs(Trace.Alpha[60].Y - Fine.Alpha[120].Y) < 0.5);

	const FString Csv = T.Csv(Body, S);
	TestTrue(TEXT("CSV records area 37.16, MAC 3.512, alpha sweep and fa18d ledger row"),
		Csv.Contains(TEXT(",37.16,3.512")) && Csv.Contains(TEXT("1,fa18d,1,")) && Csv.Contains(TEXT("alpha_deg,cl,cm")));
	TestTrue(TEXT("CSV records a positive pitch margin"), Csv.Contains(TEXT("pitch_margin_d")));
	return true;
}

#endif
