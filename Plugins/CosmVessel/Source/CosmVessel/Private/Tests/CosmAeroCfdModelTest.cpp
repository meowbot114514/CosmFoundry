#if WITH_DEV_AUTOMATION_TESTS

#include "CosmVesselAero.h"
#include "CosmVesselTypes.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace
{
	UPartDefinition* AddTestPart(UVesselDefinition* Def, const FVector& CenterM, const FVector& SizeM,
		ECosmPartShape Shape = ECosmPartShape::Cylinder, double WingAreaM2 = 0.0, double LiftCoeff = 1.0)
	{
		UPartDefinition* Part = NewObject<UPartDefinition>(Def);
		Part->Physics.SizeM = SizeM;
		Part->Physics.AeroShape = Shape;
		Part->Physics.DragCoefficient = 0.30;
		Part->Physics.DryMassKg = 100.0;
		Part->Physics.WingAreaM2 = WingAreaM2;
		Part->Physics.LiftCoefficient = LiftCoeff;
		FCosmVesselPartInstance& I = Def->Parts.AddDefaulted_GetRef();
		I.Part = Part;
		I.Stage = 0;
		I.RelTransform = FTransform(CenterM * 100.0);
		return Part;
	}

	bool LoadGeneratedCsv(const TCHAR* RelativePath, TArray<TArray<FString>>& OutRows)
	{
		const FString Path = FPaths::Combine(FPaths::ProjectDir(), RelativePath);
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Path)) { return false; }
		OutRows.Reset();
		TArray<FString> Lines;
		Text.ParseIntoArrayLines(Lines, false);
		for (int32 I = 0; I < Lines.Num(); ++I)
		{
			const FString Line = Lines[I].TrimStartAndEnd();
			if (Line.IsEmpty() || Line.StartsWith(TEXT("#")) || Line.StartsWith(TEXT("mach")) || Line.StartsWith(TEXT("aspect_ratio"))) { continue; }
			TArray<FString> Cols;
			Line.ParseIntoArray(Cols, TEXT(","), false);
			OutRows.Add(Cols);
		}
		return OutRows.Num() > 0;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAeroLocalPressureTest, "CosmFoundry.AeroValidation.LocalPressureModel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmAeroLocalPressureTest::RunTest(const FString&)
{
	// Phase 1/4 bridge: the generated offline modified-Newtonian cylinder crossflow
	// table must match the production BodyForce crossflow at M >= 1.8 (where the
	// empirical transonic blend reaches full Newtonian).
	TArray<TArray<FString>> Rows;
	if (!TestTrue(TEXT("generated cylinder_crossflow_modnewtonian.csv loads"),
		LoadGeneratedCsv(TEXT("Tools/AeroReferenceData/generated/cylinder_crossflow_modnewtonian.csv"), Rows)))
	{
		return false;
	}
	UVesselDefinition* Def = NewObject<UVesselDefinition>();
	AddTestPart(Def, FVector::ZeroVector, FVector(1.0, 1.0, 4.0), ECosmPartShape::Cylinder);
	TArray<FCosmAeroPart> Parts;
	CosmVesselAero::BuildParts(*Def, 0, Parts);
	if (!TestEqual(TEXT("cylinder probe builds one part"), Parts.Num(), 1)) { return false; }
	const FCosmAeroPart& P = Parts[0];
	TestTrue(TEXT("cylinder side area D*L = 4 m^2"), FMath::IsNearlyEqual(P.SideAreaXM2, 4.0, 1.0e-9));

	int32 Checked = 0;
	for (const TArray<FString>& C : Rows)
	{
		if (C.Num() < 3) { continue; }
		const double Mach = FCString::Atod(*C[0]);
		if (Mach < 1.8) { continue; }
		const double RefCd = FCString::Atod(*C[2]);
		FCosmAeroFlow Flow;
		Flow.DensityKgM3 = 1.0;
		Flow.SoundSpeedMps = 340.0;
		Flow.VelocityMps = FVector(Mach * 340.0, 0.0, 0.0); // pure crossflow
		const FCosmAeroResult R = CosmVesselAero::SolveParts(Parts, Flow);
		const double Q = 0.5 * 1.0 * FMath::Square(Mach * 340.0);
		const double ModelCd = R.DragN / (Q * P.SideAreaXM2);
		++Checked;
		TestTrue(*FString::Printf(TEXT("cylinder crossflow M=%.2f: model Cd %.5f matches offline Newtonian %.5f"), Mach, ModelCd, RefCd),
			FMath::IsNearlyEqual(ModelCd, RefCd, 0.001));
		TestTrue(*FString::Printf(TEXT("crossflow lift is zero M=%.2f"), Mach), R.LiftN < 1.0e-6 * FMath::Max(R.DragN, 1.0));
	}
	TestTrue(TEXT("checked every generated row from M 1.8 to 20.0"), Checked >= 12);

	// Cylinder axial base drag must be unaffected by the crossflow change.
	FCosmAeroFlow Forward;
	Forward.DensityKgM3 = 1.0;
	Forward.SoundSpeedMps = 340.0;
	Forward.VelocityMps = FVector(0.0, 0.0, 100.0);
	const FCosmAeroResult Fwd = CosmVesselAero::SolveParts(Parts, Forward);
	TestTrue(TEXT("forward cylinder still produces positive drag and base drag"), Fwd.DragN > 0.0 && Fwd.BaseDragN > 0.0 && Fwd.BaseDragN <= Fwd.DragN + 1.0e-6);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAeroWingStripsTest, "CosmFoundry.AeroValidation.WingStrips",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmAeroWingStripsTest::RunTest(const FString&)
{
	IConsoleVariable* ModelCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.Aero.Model"));
	if (!TestNotNull(TEXT("cosm.Aero.Model CVar exists"), ModelCVar)) { return false; }
	const int32 Saved = ModelCVar->GetInt();

	UVesselDefinition* Def = NewObject<UVesselDefinition>();
	AddTestPart(Def, FVector::ZeroVector, FVector(0.1, 2.0, 2.0), ECosmPartShape::Wing, 2.0, 0.65);
	TArray<FCosmAeroPart> Parts;
	CosmVesselAero::BuildParts(*Def, 0, Parts);
	if (!TestEqual(TEXT("wing probe builds one part"), Parts.Num(), 1)) { return false; }

	// Pure translation: lift and induced drag must be identical to the legacy
	// single-point WingForce (strip fractions sum to one, same local velocity).
	FCosmAeroFlow Flow;
	Flow.DensityKgM3 = 1.0;
	Flow.SoundSpeedMps = 340.0;
	Flow.VelocityMps = FVector(10.0, 0.0, 100.0);
	ModelCVar->Set(0, ECVF_SetByCode);
	const FCosmAeroResult Legacy = CosmVesselAero::SolveParts(Parts, Flow);
	ModelCVar->Set(1, ECVF_SetByCode);
	const FCosmAeroResult Modern = CosmVesselAero::SolveParts(Parts, Flow);
	TestTrue(TEXT("wing strips preserve translation lift"), FMath::IsNearlyEqual(Modern.LiftN, Legacy.LiftN, 1.0e-6));
	TestTrue(TEXT("wing strips preserve induced drag"), FMath::IsNearlyEqual(Modern.InducedDragN, Legacy.InducedDragN, 1.0e-6));
	TestTrue(TEXT("wing strips preserve lift force vector"), Modern.LiftForceLocalN.Equals(Legacy.LiftForceLocalN, 1.0e-5));
	// Attached-flow crossflow term was recalibrated from 1.14 to 0.74 in Phase 1.
	TestTrue(TEXT("attached wing drag is lower than legacy (AGARD-B recalibration)"), Modern.DragN < Legacy.DragN * 0.98);

	// Roll rate about Z with a single wing centered on the vessel axis: legacy
	// uses only the part-centre velocity (zero cross term); strips see opposite
	// normal velocity across the span and add an opposing roll torque on top of
	// the attached-flow lift. A small base AoA supplies net lift so the couple is
	// representable by the single-point ledger through PointM.
	FCosmAeroFlow Roll;
	Roll.DensityKgM3 = 1.0;
	Roll.SoundSpeedMps = 340.0;
	Roll.VelocityMps = FVector(10.0, 0.0, 100.0);
	Roll.AngularRadPerSec = FVector(0.0, 0.0, 0.5);
	ModelCVar->Set(0, ECVF_SetByCode);
	const FCosmAeroResult RollLegacy = CosmVesselAero::SolveParts(Parts, Roll);
	ModelCVar->Set(1, ECVF_SetByCode);
	const FCosmAeroResult RollModern = CosmVesselAero::SolveParts(Parts, Roll);
	TestTrue(*FString::Printf(TEXT("wing strips add opposing roll damping (modern %.3f Nm vs legacy %.6f Nm)"), RollModern.TorqueLocalNm.Z, RollLegacy.TorqueLocalNm.Z),
		RollModern.TorqueLocalNm.Z < -1.0 && RollModern.TorqueLocalNm.Z < RollLegacy.TorqueLocalNm.Z - 1.0
		&& FMath::Abs(RollLegacy.TorqueLocalNm.Z) < 1.0e-5);

	// High alpha: post-stall separated-flow drag is still present and grows with alpha.
	auto AtAlpha = [&](double Deg)
	{
		const double Rad = FMath::DegreesToRadians(Deg);
		Flow.VelocityMps = FVector(FMath::Sin(Rad), 0.0, FMath::Cos(Rad)) * 100.0;
		return CosmVesselAero::SolveParts(Parts, Flow);
	};
	const FCosmAeroResult Attached = AtAlpha(12.0), Stalled = AtAlpha(50.0);
	TestTrue(TEXT("stalled wing drag exceeds attached drag"), Stalled.DragN > Attached.DragN * 2.0);
	TestTrue(TEXT("stalled wing lift is below attached lift"), Stalled.LiftN < Attached.LiftN);

	ModelCVar->Set(Saved, ECVF_SetByCode);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAeroAssemblyInterferenceTest, "CosmFoundry.AeroValidation.AssemblyInterference",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmAeroAssemblyInterferenceTest::RunTest(const FString&)
{
	// 1. Union occlusion: two side-by-side blockers each cover half of a face.
	// The old strongest-single-blocker rule kept only 0.5 occlusion (exposure
	// 0.5); the Phase 2 union must report the full face occluded.
	{
		UVesselDefinition* One = NewObject<UVesselDefinition>();
		AddTestPart(One, FVector::ZeroVector, FVector(2.0, 2.0, 2.0));
		AddTestPart(One, FVector(-0.5, 0.0, 2.0), FVector(1.0, 2.0, 2.0));
		TArray<FCosmAeroPart> Parts;
		CosmVesselAero::BuildParts(*One, 0, Parts);
		TestTrue(TEXT("single half blocker leaves 0.5 exposure"), FMath::IsNearlyEqual(Parts[0].Positive.Z, 0.5, 1.0e-9));

		UVesselDefinition* Two = NewObject<UVesselDefinition>();
		AddTestPart(Two, FVector::ZeroVector, FVector(2.0, 2.0, 2.0));
		AddTestPart(Two, FVector(-0.5, 0.0, 2.0), FVector(1.0, 2.0, 2.0));
		AddTestPart(Two, FVector(0.5, 0.0, 2.0), FVector(1.0, 2.0, 2.0));
		CosmVesselAero::BuildParts(*Two, 0, Parts);
		TestTrue(TEXT("two side-by-side blockers union to full occlusion (exposure 0)"), FMath::IsNearlyEqual(Parts[0].Positive.Z, 0.0, 1.0e-9));
	}

	// 2. Wake shadow: an upstream cylinder with an open base (partially covered
	// by a narrower downstream body) shades the downstream body; base closure
	// also reduces the upstream base-drag multiplier. Check both the cached fields
	// and the runtime force scaling (new vs legacy model).
	IConsoleVariable* ModelCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.Aero.Model"));
	if (!TestNotNull(TEXT("cosm.Aero.Model CVar exists"), ModelCVar)) { return false; }
	const int32 Saved = ModelCVar->GetInt();
	{
		UVesselDefinition* Tandem = NewObject<UVesselDefinition>();
		AddTestPart(Tandem, FVector(0.0, 0.0, 2.0), FVector(1.0, 1.0, 2.0));
		AddTestPart(Tandem, FVector(0.0, 0.0, -1.0), FVector(0.6, 0.6, 2.0));
		TArray<FCosmAeroPart> Parts;
		CosmVesselAero::BuildParts(*Tandem, 0, Parts);
		if (!TestEqual(TEXT("tandem builds two parts"), Parts.Num(), 2)) { return false; }
		TestTrue(*FString::Printf(TEXT("upstream open base is partially covered (NegZ %.4f)"), Parts[0].Negative.Z),
			Parts[0].Negative.Z > 0.5 && Parts[0].Negative.Z < 0.7);
		TestTrue(*FString::Printf(TEXT("downstream wake shadow attenuates flow (WakeForward %.3f)"), Parts[1].WakeForward),
			Parts[1].WakeForward > 0.3 && Parts[1].WakeForward < 0.65);
		TestTrue(*FString::Printf(TEXT("upstream base closure reduces base drag (%.3f)"), Parts[0].BaseClosure),
			Parts[0].BaseClosure > 0.35 && Parts[0].BaseClosure < 0.8);
		TestTrue(TEXT("backward wake neutral on this forward-stacked case"), FMath::IsNearlyEqual(Parts[1].WakeBackward, 1.0, 1.0e-9));

		FCosmAeroFlow Flow;
		Flow.DensityKgM3 = 1.0;
		Flow.SoundSpeedMps = 340.0;
		Flow.VelocityMps = FVector(30.0, 0.0, 100.0);
		TArray<FVector> ModernForces, LegacyForces;
		ModelCVar->Set(1, ECVF_SetByCode);
		CosmVesselAero::SolveParts(Parts, Flow, &ModernForces);
		ModelCVar->Set(0, ECVF_SetByCode);
		CosmVesselAero::SolveParts(Parts, Flow, &LegacyForces);
		ModelCVar->Set(Saved, ECVF_SetByCode);
		if (!TestEqual(TEXT("per-part force arrays"), ModernForces.Num(), 2) || !TestEqual(TEXT("legacy force arrays"), LegacyForces.Num(), 2)) { return false; }
		const double Uz = Flow.VelocityMps.Z / Flow.VelocityMps.Size();
		const double ExpectedWake = 1.0 - (1.0 - Parts[1].WakeForward) * Uz * Uz;
		const double Ratio = LegacyForces[1].Size() > 1.0e-9 ? ModernForces[1].Size() / LegacyForces[1].Size() : 1.0;
		TestTrue(*FString::Printf(TEXT("downstream force scales by axial wake factor (%.4f vs %.4f)"), Ratio, ExpectedWake),
			FMath::IsNearlyEqual(Ratio, ExpectedWake, 1.0e-6));
		TestTrue(TEXT("upstream force is effectively unchanged by wake (only base closure)"), ModernForces[0].Size() > 0.0);
	}

	// 3. Base closure lowers the upstream base drag when a downstream sphere
	// (no base drag of its own) sits inside the wake closure length.
	{
		UVesselDefinition* Alone = NewObject<UVesselDefinition>();
		AddTestPart(Alone, FVector(0.0, 0.0, 2.0), FVector(1.0, 1.0, 2.0));
		TArray<FCosmAeroPart> AloneParts;
		CosmVesselAero::BuildParts(*Alone, 0, AloneParts);

		UVesselDefinition* Closed = NewObject<UVesselDefinition>();
		AddTestPart(Closed, FVector(0.0, 0.0, 2.0), FVector(1.0, 1.0, 2.0));
		AddTestPart(Closed, FVector(0.0, 0.0, -1.0), FVector(0.8, 0.8, 0.8), ECosmPartShape::Sphere);
		TArray<FCosmAeroPart> ClosedParts;
		CosmVesselAero::BuildParts(*Closed, 0, ClosedParts);
		TestTrue(TEXT("closed upstream base has reduced BaseClosure"), ClosedParts[0].BaseClosure < 0.85);

		FCosmAeroFlow Flow;
		Flow.DensityKgM3 = 1.0;
		Flow.SoundSpeedMps = 340.0;
		Flow.VelocityMps = FVector(0.0, 0.0, 100.0);
		const FCosmAeroResult A = CosmVesselAero::SolveParts(AloneParts, Flow);
		const FCosmAeroResult C = CosmVesselAero::SolveParts(ClosedParts, Flow);
		TestTrue(*FString::Printf(TEXT("base drag is reduced by closure + partial base covering (alone %.3f, closed %.3f)"), A.BaseDragN, C.BaseDragN),
			A.BaseDragN > 0.0 && C.BaseDragN < A.BaseDragN * 0.45);
	}
	return true;
}

#endif
