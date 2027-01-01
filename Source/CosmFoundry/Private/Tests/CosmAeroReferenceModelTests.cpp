#if WITH_DEV_AUTOMATION_TESTS

#include "CosmOrbitalTypes.h"
#include "CosmVesselAero.h"
#include "CosmVesselTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

// Reference-model validation inputs from Tools/AeroReferenceData:
//  - hb2_transonic_2025.csv: HB-2 standard model M 0.69-1.39 (CA0, CAf0, Cpb0, CNalpha)
//  - hb2_mach_effects_aedc_tdr64_137.csv: HB-2 Mach effects M 1.5-10.1 (CNalpha, xcp/l, CAf, CAb)
//  - agardb_transonic_2020.csv: AGARD-B wing-body M 0.77/1.0/1.17, alpha -2..12 deg
//    (forebody drag = total measured drag minus base drag from measured base pressure;
//    lift; pitching moment about 50% MAC; Table 11 zero-lift drag vs Mach 0.70-1.20)
// The tests parse the reference tables and probe the production solver (BodyForce,
// WingForce, SolveParts, Preview) with reference-like test articles built from
// production part definitions. The 2026-12-28 model revisions (cone half-angle and
// frustum normal slopes, high-Mach body decay, body/wing transonic hump, WingForce
// sharper stall and transonic CP shift, Preview normal-force slope) are checked against
// the tables; remaining gaps (axial drag / base drag) stay recorded as assertions and
// in Docs/Design/AERO_VALIDATION.md.
namespace
{
	constexpr double RefDensityKgM3 = 1.225;
	constexpr double RefSoundSpeedMps = 340.0;

	UPartDefinition* AddRefPart(UVesselDefinition* Ship, const FVector& CenterM, const FVector& SizeM,
		ECosmPartShape Shape, double MassKg)
	{
		UPartDefinition* Part = NewObject<UPartDefinition>(Ship);
		Part->Physics.SizeM = SizeM;
		Part->Physics.DryMassKg = MassKg;
		Part->Physics.AeroShape = Shape;
		FCosmVesselPartInstance& Instance = Ship->Parts.AddDefaulted_GetRef();
		Instance.Part = Part;
		Instance.Stage = 0;
		Instance.RelTransform = FTransform(CenterM * 100.0);
		return Part;
	}

	bool LoadRefCsv(const TCHAR* FileName, TArray<TArray<FString>>& OutRows)
	{
		const FString Path = FPaths::Combine(FPaths::ProjectDir(), TEXT("Tools/AeroReferenceData"), FileName);
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Path))
		{
			return false;
		}
		OutRows.Reset();
		TArray<FString> Lines;
		Text.ParseIntoArrayLines(Lines, false);
		for (FString Line : Lines)
		{
			Line.TrimStartAndEndInline();
			if (Line.IsEmpty() || Line.StartsWith(TEXT("#")))
			{
				continue;
			}
			TArray<FString> Cols;
			Line.ParseIntoArray(Cols, TEXT(","), false);
			for (FString& Col : Cols)
			{
				Col.TrimStartAndEndInline();
			}
			// Skip the header row; data rows start with a table number or a Mach number.
			if (Cols.Num() < 4 || Cols[0].IsEmpty() || !FChar::IsDigit(Cols[0][0]))
			{
				continue;
			}
			OutRows.Add(Cols);
		}
		return OutRows.Num() > 0;
	}

	// ---------------- HB-2 standard model ----------------
	// 25 deg half-angle cone nose + cylinder + 10 deg flare to a 1.6D base.
	// Total length 4.9D, reference area pi*D^2/4, moment reference 1.95D from the nose.
	// Body +Z points forward (nose tip at z = 4.9D, base at z = 0).
	struct FHB2Geometry
	{
		double D = 1.0;
		double LengthM = 4.9;
		double RefAreaM2 = 0.0;
		double FlareLengthM = 0.0;
		double ConeLengthM = 0.0;
		double CylinderLengthM = 0.0;

		FHB2Geometry()
		{
			RefAreaM2 = UE_DOUBLE_PI * 0.25 * D * D;
			// 10 deg half-angle flare: radius grows from 0.5D to 0.8D.
			FlareLengthM = 0.3 * D / FMath::Tan(FMath::DegreesToRadians(10.0));
			// 25 deg half-angle cone: radius grows from 0 to 0.5D.
			ConeLengthM = 0.5 * D / FMath::Tan(FMath::DegreesToRadians(25.0));
			CylinderLengthM = LengthM - FlareLengthM - ConeLengthM;
		}

		double FlareCenterZM() const { return 0.5 * FlareLengthM; }
		double CylinderCenterZM() const { return FlareLengthM + 0.5 * CylinderLengthM; }
		double ConeCenterZM() const { return FlareLengthM + CylinderLengthM + 0.5 * ConeLengthM; }
	};

	UVesselDefinition* BuildHB2Model(const FHB2Geometry& G)
	{
		UVesselDefinition* Ship = NewObject<UVesselDefinition>();
		// Part order: flare (frustum), cylinder, cone. Masses place the full stack COM at
		// z = 2.976D (x = 1.92D from the nose), close to the 1.95D moment reference.
		UPartDefinition* Flare = AddRefPart(Ship, FVector(0.0, 0.0, G.FlareCenterZM()),
			FVector(1.6 * G.D, 1.6 * G.D, G.FlareLengthM), ECosmPartShape::Cylinder, 14.0);
		Flare->Physics.CollisionProxy = ECosmCollisionProxy::Frustum;
		Flare->Physics.TopDiameterM = 1.0 * G.D;
		AddRefPart(Ship, FVector(0.0, 0.0, G.CylinderCenterZM()),
			FVector(G.D, G.D, G.CylinderLengthM), ECosmPartShape::Cylinder, 56.0);
		AddRefPart(Ship, FVector(0.0, 0.0, G.ConeCenterZM()),
			FVector(G.D, G.D, G.ConeLengthM), ECosmPartShape::Cone, 30.0);
		return Ship;
	}

	struct FHB2Probe
	{
		double CA0 = 0.0;
		double CAf = 0.0;
		double CAb = 0.0;
		double CNalphaPerRad = 0.0;
		double NormalCpZ = 0.0;
		double XcpOverLength = 0.0;
	};

	// Probes the stack at zero lift and at +/-2 deg in the pitch (X-Z) plane. CNalpha uses
	// the small-angle normal force; xcp/l is the normal-force centre of pressure (from the
	// per-part force ledger), not the force-weighted centroid that includes axial drag.
	FHB2Probe ProbeHB2(const TArray<FCosmAeroPart>& Parts, const FHB2Geometry& G, double Mach)
	{
		FHB2Probe Out;
		FCosmAeroFlow Zero;
		Zero.DensityKgM3 = RefDensityKgM3;
		Zero.SoundSpeedMps = RefSoundSpeedMps;
		Zero.VelocityMps = FVector(0.0, 0.0, Mach * Zero.SoundSpeedMps);
		const FCosmAeroResult Axial = CosmVesselAero::SolveParts(Parts, Zero);
		Out.CA0 = Axial.DragN / (Axial.DynamicPressurePa * G.RefAreaM2);
		Out.CAf = (Axial.DragN - Axial.BaseDragN) / (Axial.DynamicPressurePa * G.RefAreaM2);
		Out.CAb = Axial.BaseDragN / (Axial.DynamicPressurePa * G.RefAreaM2);

		const double Alpha = FMath::DegreesToRadians(2.0);
		double LiftSum = 0.0;
		double WeightZ = 0.0, WeightSum = 0.0;
		for (int32 Sign = -1; Sign <= 1; Sign += 2)
		{
			FCosmAeroFlow Flow = Zero;
			Flow.VelocityMps = FVector(Sign * FMath::Sin(Alpha), 0.0, FMath::Cos(Alpha)) * (Mach * Flow.SoundSpeedMps);
			TArray<FVector> ForcesN, PointsM;
			const FCosmAeroResult R = CosmVesselAero::SolveParts(Parts, Flow, &ForcesN, &PointsM);
			LiftSum += R.LiftN;
			const FVector LiftDir = R.LiftDirLocal;
			for (int32 I = 0; I < ForcesN.Num(); ++I)
			{
				const double Normal = ForcesN[I] | LiftDir;
				WeightZ += Normal * PointsM[I].Z;
				WeightSum += Normal;
			}
		}
		Out.CNalphaPerRad = LiftSum / (2.0 * Axial.DynamicPressurePa * G.RefAreaM2 * FMath::Sin(Alpha));
		Out.NormalCpZ = WeightSum > 0.0 ? WeightZ / WeightSum : 0.0;
		Out.XcpOverLength = (G.LengthM - Out.NormalCpZ) / G.LengthM;
		return Out;
	}

	// ---------------- AGARD-B standard model ----------------
	// Theoretical geometry (Damljanovic et al. 2020, Fig. 1):
	//  - body: 3D ogive nose + 5.5D cylinder (L = 8.5D);
	//  - delta wing: span 4D, theoretical root chord 2*sqrt(3)D, Sref = 4*sqrt(3)D^2,
	//    MAC = 4/sqrt(3)D, 50% MAC moment reference, root LE on the hull at x = 4.5D.
	// The 3D tangent-ogive nose is represented by a production Cone part (same length and
	// base diameter), and the delta is split into two exposed half-wing parts.
	struct FAgardBGeometry
	{
		double D = 1.0;
		double BodyLengthM = 8.5;
		double NoseLengthM = 3.0;
		double CylinderLengthM = 5.5;
		double RefAreaM2 = 0.0;
		double SpanM = 4.0;
		double RootChordM = 0.0;
		double MacM = 0.0;
		double WingRootLeAtHullFromNoseM = 4.5;
		double WingApexFromNoseM = 0.0;
		double WingTrailingFromNoseM = 0.0;
		double ExposedRootChordM = 0.0; // root chord at the hull surface (y = 0.5D)
		double MacLeadingFromNoseM = 0.0;
		double Mac25FromNoseM = 0.0; // theoretical delta quarter-chord / mid root chord
		double Mac50FromNoseM = 0.0; // wind-tunnel moment reference
		double WingOriginFromNoseM = 0.0; // exposed root-chord box centre = wing part origin
		double WingOriginZM = 0.0;        // from the base, = wing part origin
		double MomentRefZM = 0.0;         // from the base

		FAgardBGeometry()
		{
			RefAreaM2 = 4.0 * FMath::Sqrt(3.0) * D * D;
			RootChordM = 2.0 * FMath::Sqrt(3.0) * D;
			MacM = 4.0 / FMath::Sqrt(3.0) * D;
			// Delta leading edge (60 deg sweep from the lateral axis): root LE at the hull
			// surface (y = 0.5D) is at x = 4.5D, so the centreline apex is sqrt(3)/2 D ahead.
			WingApexFromNoseM = WingRootLeAtHullFromNoseM - 0.5 * FMath::Sqrt(3.0) * D;
			WingTrailingFromNoseM = WingApexFromNoseM + RootChordM;
			ExposedRootChordM = WingTrailingFromNoseM - WingRootLeAtHullFromNoseM; // 1.5*sqrt(3) D
			MacLeadingFromNoseM = WingTrailingFromNoseM - MacM;
			Mac25FromNoseM = MacLeadingFromNoseM + 0.25 * MacM;
			Mac50FromNoseM = MacLeadingFromNoseM + 0.50 * MacM;
			// A production Wing part is centred on its visible bounding box. The exposed
			// delta root chord runs from the hull junction (x = 4.5D) to the trailing edge
			// (x = 7.098D), so the part origin is at its box centre (43.75% MAC). The
			// theoretical apex-extended box would instead centre at 25% MAC.
			WingOriginFromNoseM = WingRootLeAtHullFromNoseM + 0.5 * ExposedRootChordM;
			WingOriginZM = BodyLengthM - WingOriginFromNoseM;
			MomentRefZM = BodyLengthM - Mac50FromNoseM;
		}

		double AspectRatio() const { return SpanM * SpanM / RefAreaM2; }
		double WingOriginPercentMac() const
		{
			return 100.0 * (WingOriginFromNoseM - MacLeadingFromNoseM) / MacM;
		}
	};

	constexpr double AgardBLiftCoeff = 0.40;

	void AddAgardBWingParts(UVesselDefinition* Ship, const FAgardBGeometry& G, double LiftCoeff, double WingMassKg)
	{
		const double HalfArea = 0.5 * G.RefAreaM2;
		// WingForce derives AR from Dims.Y^2 / WingAreaM2. Each half wing keeps the full-wing
		// AR = 4/sqrt(3) through an equivalent span sqrt(AR * HalfArea) = 2*sqrt(2)D, so the
		// split does not change the lift slope or the induced-drag factor. The chord box is
		// the exposed root chord and the part origin is its centre (43.75% MAC).
		const double EquivalentHalfSpan = FMath::Sqrt(G.AspectRatio() * HalfArea);
		const double HalfY = 0.5 * G.D + 0.5 * EquivalentHalfSpan;
		for (const double Side : {-1.0, 1.0})
		{
			UPartDefinition* Wing = AddRefPart(Ship, FVector(0.0, Side * HalfY, G.WingOriginZM),
				FVector(0.04 * G.D, EquivalentHalfSpan, G.ExposedRootChordM), ECosmPartShape::Wing, WingMassKg);
			Wing->Physics.WingAreaM2 = HalfArea;
			Wing->Physics.LiftCoefficient = LiftCoeff;
		}
	}

	// Complete wing-body article. Masses: nose 5 kg, body 55 kg, two half wings 20 kg each
	// place the full-stack COM at z = 2.943D (x = 5.557D from the nose = 33.27% MAC) once
	// each wing origin sits at its exposed root-chord box centre (z = 2.701D).
	UVesselDefinition* BuildAgardBModel(const FAgardBGeometry& G, double LiftCoeff)
	{
		UVesselDefinition* Ship = NewObject<UVesselDefinition>();
		AddRefPart(Ship, FVector(0.0, 0.0, G.BodyLengthM - 0.5 * G.NoseLengthM),
			FVector(G.D, G.D, G.NoseLengthM), ECosmPartShape::Cone, 5.0);
		AddRefPart(Ship, FVector(0.0, 0.0, 0.5 * G.CylinderLengthM),
			FVector(G.D, G.D, G.CylinderLengthM), ECosmPartShape::Cylinder, 55.0);
		AddAgardBWingParts(Ship, G, LiftCoeff, 20.0);
		return Ship;
	}

	UVesselDefinition* BuildAgardBForebodyModel(const FAgardBGeometry& G)
	{
		UVesselDefinition* Ship = NewObject<UVesselDefinition>();
		AddRefPart(Ship, FVector(0.0, 0.0, G.BodyLengthM - 0.5 * G.NoseLengthM),
			FVector(G.D, G.D, G.NoseLengthM), ECosmPartShape::Cone, 5.0);
		AddRefPart(Ship, FVector(0.0, 0.0, 0.5 * G.CylinderLengthM),
			FVector(G.D, G.D, G.CylinderLengthM), ECosmPartShape::Cylinder, 55.0);
		return Ship;
	}

	UVesselDefinition* BuildAgardBWingsOnlyModel(const FAgardBGeometry& G, double LiftCoeff)
	{
		UVesselDefinition* Ship = NewObject<UVesselDefinition>();
		AddAgardBWingParts(Ship, G, LiftCoeff, 20.0);
		return Ship;
	}

	struct FAgardBProbe
	{
		double CL = 0.0;
		/** Forebody drag CDf = (total drag - base drag) / (q Sref), matching the AGARD-B tables. */
		double CD = 0.0;
		double CDTotal = 0.0;
		double CDBase = 0.0;
		// Pitching moment about the 50% MAC reference point in the reference sign convention:
		// positive = nose-up = centre of pressure forward of the moment reference.
		double CmRef = 0.0;
	};

	FAgardBProbe ProbeAgardB(const TArray<FCosmAeroPart>& Parts, const FAgardBGeometry& G,
		double Mach, double AlphaDeg, bool bBodyOnly = false)
	{
		FCosmAeroFlow Flow;
		Flow.DensityKgM3 = RefDensityKgM3;
		Flow.SoundSpeedMps = RefSoundSpeedMps;
		Flow.CenterM = FVector(0.0, 0.0, G.MomentRefZM);
		const double Alpha = FMath::DegreesToRadians(AlphaDeg);
		Flow.VelocityMps = FVector(FMath::Sin(Alpha), 0.0, FMath::Cos(Alpha)) * (Mach * Flow.SoundSpeedMps);
		const FCosmAeroResult R = CosmVesselAero::SolveParts(Parts, Flow);
		const double Q = R.DynamicPressurePa;
		FAgardBProbe Out;
		// Signed lift coefficient: LiftN is a magnitude, so project the transverse force
		// onto the pitch-plane lift direction (-cos a, 0, sin a). This keeps negative
		// alpha negative for the -2..12 deg linear fits.
		const FVector LiftRef(-FMath::Cos(Alpha), 0.0, FMath::Sin(Alpha));
		Out.CL = (R.LiftForceLocalN | LiftRef) / (Q * G.RefAreaM2);
		Out.CDTotal = R.DragN / (Q * G.RefAreaM2);
		Out.CDBase = R.BaseDragN / (Q * G.RefAreaM2);
		// AGARD-B "forebody drag" excludes the base drag computed from measured base
		// pressure; compare the model's forebody component (DragN - BaseDragN).
		Out.CD = (R.DragN - R.BaseDragN) / (Q * G.RefAreaM2);
		// SolveParts reports torque about +Y for +Z forward coordinates; the wind-tunnel
		// sign is opposite (nose-up positive when the centre of pressure is ahead of the
		// reference point). With 50% MAC as reference, Cm/CL < 0 means a stable article.
		Out.CmRef = bBodyOnly ? 0.0 : -R.TorqueLocalNm.Y / (Q * G.RefAreaM2 * G.MacM);
		return Out;
	}

	struct FLinearFit
	{
		double SlopePerRad = 0.0;
		double Intercept = 0.0;
	};

	FLinearFit FitAgainstAlphaRad(const TArray<double>& AlphasDeg, const TArray<double>& Values)
	{
		double Sx = 0.0, Sy = 0.0, Sxx = 0.0, Sxy = 0.0;
		const int32 N = AlphasDeg.Num();
		for (int32 I = 0; I < N; ++I)
		{
			const double X = FMath::DegreesToRadians(AlphasDeg[I]);
			Sx += X;
			Sy += Values[I];
			Sxx += X * X;
			Sxy += X * Values[I];
		}
		const double Den = N * Sxx - Sx * Sx;
		FLinearFit Out;
		Out.SlopePerRad = (N * Sxy - Sx * Sy) / Den;
		Out.Intercept = (Sy - Out.SlopePerRad * Sx) / N;
		return Out;
	}

	double AgardBLookup(const TArray<TArray<FString>>& Rows, const TCHAR* Coeff, double Mach, double AlphaDeg, bool& bFound)
	{
		for (const TArray<FString>& C : Rows)
		{
			if (C.Num() < 7 || C[0] == TEXT("11") || C[1] != Coeff)
			{
				continue;
			}
			if (FMath::IsNearlyEqual(FCString::Atod(*C[2]), Mach, 1.0e-6)
				&& FMath::IsNearlyEqual(FCString::Atod(*C[3]), AlphaDeg, 1.0e-6))
			{
				bFound = true;
				return FCString::Atod(*C[4]);
			}
		}
		bFound = false;
		return 0.0;
	}

	double AgardBLookupZeroLift(const TArray<TArray<FString>>& Rows, double Mach, bool& bFound)
	{
		for (const TArray<FString>& C : Rows)
		{
			if (C.Num() < 7 || C[0] != TEXT("11") || C[1] != TEXT("zero_lift_forebody_drag"))
			{
				continue;
			}
			if (FMath::IsNearlyEqual(FCString::Atod(*C[2]), Mach, 1.0e-6))
			{
				bFound = true;
				return FCString::Atod(*C[4]);
			}
		}
		bFound = false;
		return 0.0;
	}

	// ---------------- Preview helper ----------------
	// Replicates Preview's 2 deg two-axis probe on an already built part stack at Mach 0.30
	// and returns the centre-of-pressure offset along +Z relative to CenterM for one axis.
	double PreviewAxisOffsetM(const TArray<FCosmAeroPart>& Parts, const FVector& CenterM, const FVector& Axis)
	{
		FCosmAeroFlow Flow;
		Flow.CenterM = CenterM;
		Flow.DensityKgM3 = 1.0;
		Flow.SoundSpeedMps = 340.0;
		const double ProbeRad = FMath::DegreesToRadians(2.0);
		auto Probe = [&](double Sign)
		{
			Flow.VelocityMps = (FVector::UpVector * FMath::Cos(ProbeRad)
				+ Axis * (Sign * FMath::Sin(ProbeRad))) * (Flow.SoundSpeedMps * 0.30);
			return CosmVesselAero::SolveParts(Parts, Flow);
		};
		const FCosmAeroResult Plus = Probe(1.0);
		const FCosmAeroResult Minus = Probe(-1.0);
		const FVector NormalPlus = -Axis * FMath::Cos(ProbeRad) + FVector::UpVector * FMath::Sin(ProbeRad);
		const FVector NormalMinus = Axis * FMath::Cos(ProbeRad) + FVector::UpVector * FMath::Sin(ProbeRad);
		const double Slope = -(((Plus.DragForceLocalN + Plus.LiftForceLocalN) | NormalPlus)
			+ ((Minus.DragForceLocalN + Minus.LiftForceLocalN) | NormalMinus));
		const FVector DT = Plus.TorqueLocalNm - Minus.TorqueLocalNm;
		return (DT | FVector::CrossProduct(FVector::UpVector, Axis)) / Slope;
	}
}

// Sharp-cone foredrag lookup (TN D-3088 Fig. 13 CSV mirrored in CosmVesselAero.cpp) and
// wake base-drag split: every tabulated angle/Mach node probed through production Cone
// parts; base drag verified against the HB-2/AEDC pressure table and disabled for
// total-Cd shapes (sphere/cube/wing).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAeroConeForedragTest, "CosmFoundry.AeroValidation.ConeForedrag",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmAeroConeForedragTest::RunTest(const FString&)
{
	TArray<TArray<FString>> Rows;
	if (!TestTrue(TEXT("TN D-3088 Fig. 13 cone foredrag CSV loads"), LoadRefCsv(TEXT("cone_foredrag_tn_d3088_fig13.csv"), Rows)))
	{
		return false;
	}
	if (!TestEqual(TEXT("Cone foredrag table has 22 Mach rows (M 0.0-5.0)"), Rows.Num(), 22))
	{
		return false;
	}
	const double Angles[8] = {10.0, 13.3, 15.0, 20.0, 25.0, 30.0, 40.0, 50.0};
	// Table integrity: 9 columns per row, monotonic in cone angle at every Mach.
	for (const TArray<FString>& C : Rows)
	{
		if (!TestEqual(TEXT("Cone foredrag row has mach + 8 angle columns"), C.Num(), 9))
		{
			return false;
		}
		for (int32 Col = 2; Col < 9; ++Col)
		{
			if (!TestTrue(FString::Printf(TEXT("Cone foredrag M=%s increases with half-angle (%s -> %s)"),
				*C[0], *C[Col - 1], *C[Col]), FCString::Atod(*C[Col]) > FCString::Atod(*C[Col - 1])))
			{
				return false;
			}
		}
	}
	auto Probe = [](const TArray<FCosmAeroPart>& Parts, double Mach)
	{
		FCosmAeroFlow Flow;
		Flow.DensityKgM3 = 1.225;
		Flow.SoundSpeedMps = 340.0;
		Flow.VelocityMps = FVector(0.0, 0.0, Mach * Flow.SoundSpeedMps);
		return CosmVesselAero::SolveParts(Parts, Flow);
	};
	auto BuildCone = [](double HalfAngleDeg)
	{
		UVesselDefinition* Ship = NewObject<UVesselDefinition>();
		const double D = 1.0;
		const double L = 0.5 * D / FMath::Tan(FMath::DegreesToRadians(HalfAngleDeg));
		AddRefPart(Ship, FVector::ZeroVector, FVector(D, D, L), ECosmPartShape::Cone, 5.0);
		return Ship;
	};
	double MaxCd[8] = {0.0};
	double PeakMachAt[8] = {0.0};
	double MaxDeviation = 0.0;
	for (int32 Col = 0; Col < 8; ++Col)
	{
		UVesselDefinition* Ship = BuildCone(Angles[Col]);
		TArray<FCosmAeroPart> Parts;
		CosmVesselAero::BuildParts(*Ship, 0, Parts);
		if (!TestTrue(TEXT("Cone probe builds one part with base area pi/4 and base-drag enabled"),
			Parts.Num() == 1 && FMath::IsNearlyEqual(Parts[0].AxialAreaM2, UE_DOUBLE_PI * 0.25, 1.0e-9)
			&& Parts[0].BaseDragScale == 1.0 && Parts[0].bCone))
		{
			return false;
		}
		for (const TArray<FString>& C : Rows)
		{
			const double Mach = FCString::Atod(*C[0]);
			if (Mach <= 0.0)
			{
				continue; // M=0 row only anchors the low-Mach interpolation (zero dynamic pressure)
			}
			const double Expected = FCString::Atod(*C[1 + Col]);
			const FCosmAeroResult R = Probe(Parts, Mach);
			const double QA = R.DynamicPressurePa * Parts[0].AxialAreaM2;
			const double Fore = (R.DragN - R.BaseDragN) / QA;
			const double Base = R.BaseDragN / QA;
			const double Total = R.DragN / QA;
			MaxDeviation = FMath::Max(MaxDeviation, FMath::Abs(Fore - Expected));
			if (Fore > MaxCd[Col]) { MaxCd[Col] = Fore; PeakMachAt[Col] = Mach; }
			if (!TestTrue(FString::Printf(TEXT("Cone %.1f deg M=%.2f: forebody %.4f matches table %.4f (+/-0.002) and total=fore+base"),
				Angles[Col], Mach, Fore, Expected),
				FMath::IsNearlyEqual(Fore, Expected, 2.0e-3) && FMath::IsNearlyEqual(Total, Fore + Base, 1.0e-6)
				&& Base > 0.0))
			{
				return false;
			}
		}
	}
	AddInfo(FString::Printf(TEXT("Cone foredrag lookup: 8 angles x 22 Mach nodes probed, max |model-table| = %.5f"), MaxDeviation));
	// Spot checks against the report ranges and the base-pressure table.
	const double M2Base = 0.122;
	const double M5Base = 0.041;
	AddInfo(FString::Printf(
		TEXT("Cone foredrag peaks: 10deg %.3f@M%.2f, 25deg %.3f@M%.2f, 50deg %.3f@M%.2f | base Cd M2=%.3f M5=%.3f"),
		MaxCd[0], PeakMachAt[0], MaxCd[4], PeakMachAt[4], MaxCd[7], PeakMachAt[7], M2Base, M5Base));
	TestTrue(TEXT("Cone peaks follow the plotted curves: 10 deg ~0.16 at M1.2, 25 deg 0.55-0.59 near M1.3-1.5, 50 deg ~1.26 at M2.5-3.5"),
		MaxCd[0] > 0.15 && MaxCd[0] < 0.17 && PeakMachAt[0] >= 1.1 && PeakMachAt[0] <= 1.3
		&& MaxCd[4] > 0.55 && MaxCd[4] < 0.60 && PeakMachAt[4] >= 1.2 && PeakMachAt[4] <= 1.5
		&& MaxCd[7] > 1.22 && MaxCd[7] < 1.30 && PeakMachAt[7] >= 2.5 && PeakMachAt[7] <= 3.5);
	// Base drag on a single sharp cone: exposed aft base uses -Cpb(M) * A_base.
	UVesselDefinition* M2Ship = BuildCone(25.0);
	TArray<FCosmAeroPart> M2Parts;
	CosmVesselAero::BuildParts(*M2Ship, 0, M2Parts);
	const FCosmAeroResult At2 = Probe(M2Parts, 2.0);
	const double At2QA = At2.DynamicPressurePa * M2Parts[0].AxialAreaM2;
	TestTrue(TEXT("Cone base drag at M2 is -Cpb(2)=0.122 of base area; at M5 it is 0.041"),
		FMath::IsNearlyEqual(At2.BaseDragN / At2QA, M2Base, 1.0e-3)
		&& FMath::IsNearlyEqual(Probe(M2Parts, 5.0).BaseDragN / (Probe(M2Parts, 5.0).DynamicPressurePa * M2Parts[0].AxialAreaM2), M5Base, 1.0e-3));
	// Angles below 10 deg / above 50 deg clamp to the table edges.
	auto ForeAtM1 = [&](double AngleDeg)
	{
		UVesselDefinition* Ship = BuildCone(AngleDeg);
		TArray<FCosmAeroPart> Parts;
		CosmVesselAero::BuildParts(*Ship, 0, Parts);
		const FCosmAeroResult R = Probe(Parts, 1.0);
		return (R.DragN - R.BaseDragN) / (R.DynamicPressurePa * Parts[0].AxialAreaM2);
	};
	const double TenDegM1 = FCString::Atod(*Rows[7][1]);
	const double FiftyDegM1 = FCString::Atod(*Rows[7][8]);
	TestTrue(TEXT("Cone half-angles below 10 deg / above 50 deg clamp to the tabulated 10/50 deg curves"),
		FMath::IsNearlyEqual(ForeAtM1(7.0), TenDegM1, 2.0e-3) && FMath::IsNearlyEqual(ForeAtM1(55.0), FiftyDegM1, 2.0e-3));
	// Sphere/cube use total-Cd nominal coefficients and must not add base drag twice.
	UVesselDefinition* SphereShip = NewObject<UVesselDefinition>();
	AddRefPart(SphereShip, FVector::ZeroVector, FVector(1.0, 1.0, 1.0), ECosmPartShape::Sphere, 5.0);
	TArray<FCosmAeroPart> SphereParts;
	CosmVesselAero::BuildParts(*SphereShip, 0, SphereParts);
	TestTrue(TEXT("Sphere has BaseDragScale=0 and produces no separate BaseDragN"),
		SphereParts.Num() == 1 && SphereParts[0].BaseDragScale == 0.0 && Probe(SphereParts, 2.0).BaseDragN == 0.0);
	return true;
}

// Published Cd(Mach) tables for the bluff reference shapes Sphere (TN D-8120 Table III
// high-Re continuum + TN D-5600 Fig. 6) and Cube (Holmes 2004 subsonic average + IOP
// 2020 face-area supersonic + Rees 2021 M5 CFD), probed through production BuildParts.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAeroShapeDragTablesTest, "CosmFoundry.AeroValidation.ShapeDragTables",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmAeroShapeDragTablesTest::RunTest(const FString&)
{
	auto BuildSingle = [](ECosmPartShape Shape, const FVector& SizeM)
	{
		UVesselDefinition* Ship = NewObject<UVesselDefinition>();
		AddRefPart(Ship, FVector::ZeroVector, SizeM, Shape, 10.0);
		TArray<FCosmAeroPart> Parts;
		CosmVesselAero::BuildParts(*Ship, 0, Parts);
		return Parts;
	};
	auto SolveAt = [](const TArray<FCosmAeroPart>& Parts, double Mach, const FVector& Dir)
	{
		FCosmAeroFlow Flow;
		Flow.DensityKgM3 = 1.225;
		Flow.SoundSpeedMps = 340.0;
		Flow.VelocityMps = Dir.GetSafeNormal() * (Mach * Flow.SoundSpeedMps);
		return CosmVesselAero::SolveParts(Parts, Flow);
	};
	const TArray<FCosmAeroPart> SphereParts = BuildSingle(ECosmPartShape::Sphere, FVector(1.0, 1.0, 1.0));
	const TArray<FCosmAeroPart> CubeParts = BuildSingle(ECosmPartShape::Cube, FVector(1.0, 1.0, 1.0));
	TestTrue(TEXT("Sphere/Cube reference parts build with table flags and no base drag"),
		SphereParts.Num() == 1 && SphereParts[0].bSphereDrag && !SphereParts[0].bCubeDrag
		&& SphereParts[0].BaseDragScale == 0.0 && CubeParts.Num() == 1 && CubeParts[0].bCubeDrag
		&& !CubeParts[0].bSphereDrag && CubeParts[0].BaseDragScale == 0.0);

	TArray<TArray<FString>> Rows;
	if (!TestTrue(TEXT("Sphere high-Re reference CSV loads"),
		LoadRefCsv(TEXT("sphere_highre_0.3_6.csv"), Rows)))
	{
		return false;
	}
	if (!TestEqual(TEXT("Sphere high-Re CSV has 32 rows (M 0.3-10.49, incl. TN D-5600 M1.9 comparison)"), Rows.Num(), 32))
	{
		return false;
	}
	double SphereMaxDev = 0.0;
	int32 HighMachChecked = 0;
	for (const TArray<FString>& C : Rows)
	{
		const double Mach = FCString::Atod(*C[0]);
		const double Expected = FCString::Atod(*C[1]);
		const bool bTnD5600 = C[2].Contains(TEXT("TN D-5600"));
		if (Mach <= 2.0 + 1.0e-9 && bTnD5600)
		{
			// TN D-5600 Fig. 6 measures ~1.02 at M1.9 while the TN D-8120 continuum
			// fit gives 0.94; both are carried in the CSV (documented 0.08 scatter).
			const FCosmAeroResult R = SolveAt(SphereParts, Mach, FVector::UpVector);
			const double Cd = R.DragN / (R.DynamicPressurePa * SphereParts[0].AxialAreaM2);
			TestTrue(TEXT("Sphere M1.9: TN D-5600 comparison point sits within the documented 0.09 data band"),
				FMath::Abs(Cd - Expected) <= 0.09);
			continue;
		}
		++HighMachChecked;
		const FCosmAeroResult R = SolveAt(SphereParts, Mach, FVector::UpVector);
		const double Cd = R.DragN / (R.DynamicPressurePa * SphereParts[0].AxialAreaM2);
		SphereMaxDev = FMath::Max(SphereMaxDev, FMath::Abs(Cd - Expected));
		// Above M2 the continuation rows are figure readings (+/-0.015) and the Hodges
		// M4.0 0.914 comparison point; the table interpolates the TN D-5600 rows.
		const double Tol = Mach > 2.0 + 1.0e-9 ? 6.0e-3 : 2.0e-3;
		if (!TestTrue(FString::Printf(TEXT("Sphere M=%.2f: model Cd %.4f matches table %.3f (+/-%.3f)"),
			Mach, Cd, Expected, Tol), FMath::IsNearlyEqual(Cd, Expected, Tol)))
		{
			return false;
		}
	}
	TestEqual(TEXT("Sphere high-Re rows checked exactly (TN D-8120 M0.3-2.0 + continuation M>2)"), HighMachChecked, 31);
	// The low-Mach rows of TN D-8120 (M 0.1-0.25) are only in the 2-column table.
	FString TnText;
	const FString TnPath = FPaths::Combine(FPaths::ProjectDir(), TEXT("Tools/AeroReferenceData"),
		TEXT("sphere_tn_d8120_continuum.csv"));
	int32 LowMachRows = 0;
	if (TestTrue(TEXT("TN D-8120 continuum CSV loads"), FFileHelper::LoadFileToString(TnText, *TnPath)))
	{
		TArray<FString> Lines;
		TnText.ParseIntoArrayLines(Lines, false);
		for (FString Line : Lines)
		{
			Line.TrimStartAndEndInline();
			if (Line.IsEmpty() || Line.StartsWith(TEXT("#")) || Line.StartsWith(TEXT("mach"))) { continue; }
			TArray<FString> C;
			Line.ParseIntoArray(C, TEXT(","), false);
			if (C.Num() < 2) { continue; }
			const double Mach = FCString::Atod(*C[0]);
			if (Mach >= 0.3 - 1.0e-9) { continue; }
			const double Expected = FCString::Atod(*C[1]);
			const FCosmAeroResult R = SolveAt(SphereParts, Mach, FVector::UpVector);
			const double Cd = R.DragN / (R.DynamicPressurePa * SphereParts[0].AxialAreaM2);
			SphereMaxDev = FMath::Max(SphereMaxDev, FMath::Abs(Cd - Expected));
			++LowMachRows;
			if (!TestTrue(FString::Printf(TEXT("Sphere M=%.2f low-Mach row: model Cd %.4f matches %.3f (+/-0.002)"),
				Mach, Cd, Expected), FMath::IsNearlyEqual(Cd, Expected, 2.0e-3)))
			{
				return false;
			}
		}
	}
	TestEqual(TEXT("TN D-8120 low-Mach rows checked (M 0.1-0.25)"), LowMachRows, 4);
	AddInfo(FString::Printf(TEXT("Sphere table probe: 31 high-Re CSV rows + 4 low-M rows (M 0.1-10.49), max |model-table| = %.5f"), SphereMaxDev));

	if (!TestTrue(TEXT("Cube supersonic reference CSV loads"),
		LoadRefCsv(TEXT("cube_supersonic_iop_2020.csv"), Rows)))
	{
		return false;
	}
	if (!TestEqual(TEXT("Cube IOP 2020 CSV has 9 Mach rows (M 0.8-3.8)"), Rows.Num(), 9))
	{
		return false;
	}
	double CubeMaxDev = 0.0;
	for (const TArray<FString>& C : Rows)
	{
		const double Mach = FCString::Atod(*C[0]);
		const double Expected = FCString::Atod(*C[2]); // face-area referenced Cx
		const FCosmAeroResult R = SolveAt(CubeParts, Mach, FVector::UpVector);
		const double Cd = R.DragN / (R.DynamicPressurePa * CubeParts[0].AxialAreaM2);
		CubeMaxDev = FMath::Max(CubeMaxDev, FMath::Abs(Cd - Expected));
		if (!TestTrue(FString::Printf(TEXT("Cube M=%.2f: model face-area Cd %.4f matches IOP table %.2f"),
			Mach, Cd, Expected), FMath::IsNearlyEqual(Cd, Expected, 1.5e-3)))
		{
			return false;
		}
	}
	if (!TestTrue(TEXT("Cube M=5 reference CSV loads"), LoadRefCsv(TEXT("cube_m5_rees_2021.csv"), Rows)))
	{
		return false;
	}
	const double M5Expected = FCString::Atod(*Rows[0][3]);
	{
		const FCosmAeroResult R = SolveAt(CubeParts, 5.0, FVector::UpVector);
		const double Cd = R.DragN / (R.DynamicPressurePa * CubeParts[0].AxialAreaM2);
		TestTrue(TEXT("Cube M=5: model face-area 1.620 matches Rees 2021 CFD 1.620-1.623"),
			FMath::IsNearlyEqual(Cd, M5Expected, 5.0e-3));
	}
	AddInfo(FString::Printf(TEXT("Cube table probe: M0.8-3.8 IOP rows + M5 Rees CFD, max |model-table| = %.5f"), CubeMaxDev));

	// Endpoints clamp outside the tabulated range; interpolation stays continuous.
	auto SphereCdAt = [&](double Mach)
	{
		const FCosmAeroResult R = SolveAt(SphereParts, Mach, FVector::UpVector);
		return R.DragN / (R.DynamicPressurePa * SphereParts[0].AxialAreaM2);
	};
	auto CubeCdAt = [&](double Mach)
	{
		const FCosmAeroResult R = SolveAt(CubeParts, Mach, FVector::UpVector);
		return R.DragN / (R.DynamicPressurePa * CubeParts[0].AxialAreaM2);
	};
	TestTrue(TEXT("Sphere table clamps to 0.380 below M0.1 and 0.870 above M10.49"),
		FMath::IsNearlyEqual(SphereCdAt(0.05), 0.380, 1.0e-3) && FMath::IsNearlyEqual(SphereCdAt(20.0), 0.870, 1.0e-3));
	TestTrue(TEXT("Cube table clamps to 1.16 below M0.3 and 1.62 above M5"),
		FMath::IsNearlyEqual(CubeCdAt(0.1), 1.160, 1.0e-3) && FMath::IsNearlyEqual(CubeCdAt(8.0), 1.620, 1.0e-3));
	TestTrue(TEXT("Sphere at M1.05 interpolates 0.745 between M1.0 (0.71) and M1.10 (0.78)"),
		FMath::IsNearlyEqual(SphereCdAt(1.05), 0.745, 1.0e-3));
	TestTrue(TEXT("Cube at M1.05 interpolates between M0.8 (1.77) and M1.15 (2.18)"),
		FMath::IsNearlyEqual(CubeCdAt(1.05), 2.0629, 2.0e-3));

	// A sphere is isotropic: drag stays along the flow at incidence, with no lift.
	{
		const double Alpha = FMath::DegreesToRadians(20.0);
		const double Beta = FMath::DegreesToRadians(15.0);
		const FVector Dir(FMath::Sin(Alpha) * FMath::Cos(Beta), FMath::Sin(Alpha) * FMath::Sin(Beta), FMath::Cos(Alpha));
		const FCosmAeroResult R = SolveAt(SphereParts, 2.0, Dir);
		const double Cd = R.DragN / (R.DynamicPressurePa * SphereParts[0].AxialAreaM2);
		TestTrue(TEXT("Sphere at 20 deg AoA / 15 deg slip: Cd stays 0.94 and lift is zero"),
			FMath::IsNearlyEqual(Cd, 0.94, 2.0e-3) && R.LiftN < 1.0e-6 * R.DragN
			&& (R.DragForceLocalN - R.DragDirLocal * R.DragN).Size() < 1.0e-9 * R.DragN);
	}
	// A cube presents the same face in lateral and reverse flow as in forward flow.
	{
		const double CdForward = CubeCdAt(2.0);
		const FCosmAeroResult Lateral = SolveAt(CubeParts, 2.0, FVector::RightVector);
		const FCosmAeroResult Reverse = SolveAt(CubeParts, 2.0, -FVector::UpVector);
		TestTrue(TEXT("Cube at M2: lateral drag uses Y*Z face area at 2.24 and reverse uses 2.24"),
			FMath::IsNearlyEqual(Lateral.DragN / (Lateral.DynamicPressurePa * 1.0), CdForward, 2.0e-3)
			&& FMath::IsNearlyEqual(Reverse.DragN / (Reverse.DynamicPressurePa * 1.0), CdForward, 2.0e-3));
	}
	return true;
}

// Blunt entry-capsule heat-shield-forward drag: Apollo CM clean configuration.
// Low/transonic points are digitized from NASA TN D-3890 Fig. 5(k)/(l) and Fig. 6(f);
// the supersonic continuation (M >= 4) is cross-checked against the 141-row
// AEDC-TR-67-238 Table III CSV at alpha 170-181 deg (VKF-L low-Re rows excluded).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAeroApolloShieldTest, "CosmFoundry.AeroValidation.ApolloShield",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmAeroApolloShieldTest::RunTest(const FString&)
{
	UVesselDefinition* Ship = NewObject<UVesselDefinition>();
	UPartDefinition* Shield = AddRefPart(Ship, FVector::ZeroVector, FVector(1.8, 1.8, 0.5), ECosmPartShape::Cylinder, 100.0);
	Shield->bHeatShield = true;
	TArray<FCosmAeroPart> Parts;
	CosmVesselAero::BuildParts(*Ship, 0, Parts);
	if (!TestTrue(TEXT("Heat-shield probe builds one round cap with BaseDragScale=1 and nominal ReverseCd 1.28"),
		Parts.Num() == 1 && Parts[0].bHeatShield && Parts[0].bRound && Parts[0].BaseDragScale == 1.0
		&& FMath::IsNearlyEqual(Parts[0].ReverseCd, 1.28, 1.0e-9)))
	{
		return false;
	}
	auto Probe = [&](double Mach, const FVector& Dir)
	{
		FCosmAeroFlow Flow;
		Flow.DensityKgM3 = 1.225;
		Flow.SoundSpeedMps = 340.0;
		Flow.VelocityMps = Dir.GetSafeNormal() * (Mach * Flow.SoundSpeedMps);
		return CosmVesselAero::SolveParts(Parts, Flow);
	};
	auto ReverseCd = [&](double Mach)
	{
		const FCosmAeroResult R = Probe(Mach, -FVector::UpVector);
		return R.DragN / (R.DynamicPressurePa * Parts[0].AxialAreaM2);
	};

	TArray<TArray<FString>> Rows;
	if (!TestTrue(TEXT("TN D-3890 Apollo CM shield-forward CSV loads"),
		LoadRefCsv(TEXT("apollo_cm_cd_shield_forward_tn_d3890.csv"), Rows)))
	{
		return false;
	}
	if (!TestEqual(TEXT("Digitized TN D-3890 CSV holds 12 Mach rows (M 0.2-3.4)"), Rows.Num(), 12))
	{
		return false;
	}
	for (const TArray<FString>& C : Rows)
	{
		const double Mach = FCString::Atod(*C[0]);
		const double Expected = FCString::Atod(*C[1]);
		const double Cd = ReverseCd(Mach);
		if (!TestTrue(FString::Printf(TEXT("Heat shield M=%.2f: model Cd %.4f matches TN D-3890 digitized %.2f (%s)"),
			Mach, Cd, Expected, *C[2]), FMath::IsNearlyEqual(Cd, Expected, 2.0e-3)))
		{
			return false;
		}
	}
	TestTrue(TEXT("Shield table clamps to 0.84 below M0.2 and 1.47 above M20"),
		FMath::IsNearlyEqual(ReverseCd(0.05), 0.84, 2.0e-3) && FMath::IsNearlyEqual(ReverseCd(25.0), 1.47, 2.0e-3));
	TestTrue(TEXT("Shield transonic Cd 1.30 at M1.1 (old 1.28*MachCd gave 2.50) and 0.86 at M0.3 (old 1.30)"),
		FMath::IsNearlyEqual(ReverseCd(1.10), 1.30, 2.0e-3) && FMath::IsNearlyEqual(ReverseCd(0.30), 0.86, 2.0e-3));
	{
		const FCosmAeroResult Forward = Probe(2.0, FVector::UpVector);
		const double MachCd2 = 1.0 + 0.95 * FMath::Exp(-FMath::Square((2.0 - 1.15) / 0.35));
		TestTrue(TEXT("Heat shield apex-forward forebody stays on the Cylinder body law 0.72*MachCd (plus base drag 0.122)"),
			FMath::IsNearlyEqual((Forward.DragN - Forward.BaseDragN) / (Forward.DynamicPressurePa * Parts[0].AxialAreaM2), 0.72 * MachCd2, 2.0e-3)
			&& FMath::IsNearlyEqual(Forward.BaseDragN / (Forward.DynamicPressurePa * Parts[0].AxialAreaM2), 0.122, 2.0e-3));
	}

	FString Text;
	const FString Path = FPaths::Combine(FPaths::ProjectDir(), TEXT("Tools/AeroReferenceData"),
		TEXT("apollo_cm_aedc_tr67_238_tableIII.csv"));
	if (!TestTrue(TEXT("Apollo CM Table III CSV loads"), FFileHelper::LoadFileToString(Text, *Path)))
	{
		return false;
	}
	TArray<FString> Lines;
	Text.ParseIntoArrayLines(Lines, false);
	struct FBin
	{
		double Mach = 0.0;
		double Sum = 0.0;
		int32 Count = 0;
		double Min = 10.0;
		double Max = -10.0;
	};
	TMap<int32, FBin> Bins;
	int32 Alpha180RowChecked = 0;
	double Alpha180Cd = 0.0;
	for (FString Line : Lines)
	{
		Line.TrimStartAndEndInline();
		if (Line.IsEmpty() || Line.StartsWith(TEXT("#")) || Line.StartsWith(TEXT("facility"))) { continue; }
		TArray<FString> C;
		Line.ParseIntoArray(C, TEXT(","), false);
		if (C.Num() < 11) { continue; }
		const FString Facility = C[0].TrimStartAndEnd();
		if (Facility == TEXT("VKF-L")) { continue; } // low-density outlier at M10.15 (-CA 1.77)
		const double Mach = FCString::Atod(*C[2]);
		const double Alpha = FCString::Atod(*C[5]);
		const double NegCA = FCString::Atod(*C[6]);
		if (Alpha < 168.0 || Alpha > 181.0) { continue; }
		if (Mach > 19.8 && Mach < 19.9 && Alpha >= 179.5)
		{
			Alpha180RowChecked = 1;
			Alpha180Cd = NegCA;
		}
		const int32 Key = FMath::RoundToInt(Mach * 100.0);
		FBin& Bin = Bins.FindOrAdd(Key);
		Bin.Mach = Mach;
		Bin.Sum += NegCA;
		Bin.Count += 1;
		Bin.Min = FMath::Min(Bin.Min, NegCA);
		Bin.Max = FMath::Max(Bin.Max, NegCA);
	}
	TestEqual(TEXT("Table III alpha=180 row at M19.83 was found"), Alpha180RowChecked, 1);
	TestTrue(TEXT("Table III M19.83 alpha=180 -CA 1.472 matches model within 0.02"),
		FMath::IsNearlyEqual(Alpha180Cd, 1.472, 2.0e-3) && FMath::IsNearlyEqual(ReverseCd(19.83), Alpha180Cd, 2.0e-2));
	double Worst = 0.0;
	int32 BinsChecked = 0;
	for (const TPair<int32, FBin>& Pair : Bins)
	{
		const FBin& Bin = Pair.Value;
		const double Mean = Bin.Sum / FMath::Max(Bin.Count, 1);
		const double Model = ReverseCd(Bin.Mach);
		Worst = FMath::Max(Worst, FMath::Abs(Model - Mean));
		++BinsChecked;
		if (!TestTrue(FString::Printf(TEXT("Table III M=%.2f: mean -CA %.3f (%.3f-%.3f, %d rows) vs shield table %.3f (+/-0.07)"),
			Bin.Mach, Mean, Bin.Min, Bin.Max, Bin.Count, Model), FMath::Abs(Model - Mean) <= 0.07))
		{
			return false;
		}
	}
	TestTrue(TEXT("Table III cross-check covered at least 10 Mach bins"), BinsChecked >= 10);
	AddInfo(FString::Printf(TEXT("Apollo shield check: 12 TN D-3890 digitized rows (M0.2-3.4) + %d Table III Mach bins (M>=2.08, alpha 168-181 deg), max |model - bin mean| = %.3f (M19.83 alpha180 row %.3f)"),
		BinsChecked, Worst, Alpha180Cd));
	return true;
}

// HB-2 transonic and Mach-effects tables versus BodyForce/SolveParts. The reference table is
// parsed from Tools/AeroReferenceData; the test article is the 25 deg cone + cylinder +
// 10 deg flare stack above. CNalpha and xcp/l follow the wind-tunnel data; axial drag now
// splits into cone/shoulder forebody lookup + wake base drag.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAeroHB2TransonicTest, "CosmFoundry.AeroValidation.HB2Transonic",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmAeroHB2TransonicTest::RunTest(const FString&)
{
	TArray<TArray<FString>> Rows;
	if (!TestTrue(TEXT("HB-2 transonic reference CSV loads"), LoadRefCsv(TEXT("hb2_transonic_2025.csv"), Rows)))
	{
		return false;
	}
	if (!TestEqual(TEXT("HB-2 transonic table has 32 rows (2 diameters x 2 balances x 8 Mach points)"), Rows.Num(), 32))
	{
		return false;
	}

	double MinMach = 1.0e9, MaxMach = 0.0;
	double MinRefCNa = 1.0e9, MaxRefCNa = 0.0, SumRefCNa = 0.0;
	double MinRefCA0 = 1.0e9, MaxRefCA0 = 0.0, SumRefCA0 = 0.0;
	double MinRefCAf = 1.0e9, MaxRefCAf = 0.0, MinCpb = 0.0, MaxCpb = -1.0e9, MaxBaseRelation = 0.0;
	for (const TArray<FString>& C : Rows)
	{
		const double M = FCString::Atod(*C[2]);
		const double CA0 = FCString::Atod(*C[3]);
		const double CAf = FCString::Atod(*C[4]);
		const double Cpb = FCString::Atod(*C[5]);
		const double CNa = FCString::Atod(*C[6]);
		MinMach = FMath::Min(MinMach, M);
		MaxMach = FMath::Max(MaxMach, M);
		MinRefCNa = FMath::Min(MinRefCNa, CNa);
		MaxRefCNa = FMath::Max(MaxRefCNa, CNa);
		SumRefCNa += CNa;
		MinRefCA0 = FMath::Min(MinRefCA0, CA0);
		MaxRefCA0 = FMath::Max(MaxRefCA0, CA0);
		SumRefCA0 += CA0;
		MinRefCAf = FMath::Min(MinRefCAf, CAf);
		MaxRefCAf = FMath::Max(MaxRefCAf, CAf);
		MinCpb = FMath::Min(MinCpb, Cpb);
		MaxCpb = FMath::Max(MaxCpb, Cpb);
		// HB-2 base area ratio Sb/Sref = 1.6^2 = 2.56, so CA0 = CAf0 - 2.56*Cpb0.
		MaxBaseRelation = FMath::Max(MaxBaseRelation, FMath::Abs(CA0 - (CAf - 2.56 * Cpb)));
	}
	TestTrue(TEXT("HB-2 transonic table covers M 0.69-1.39"),
		FMath::IsNearlyEqual(MinMach, 0.69, 1.0e-9) && FMath::IsNearlyEqual(MaxMach, 1.39, 1.0e-9));
	TestTrue(TEXT("HB-2 reference CNalpha stays in 4.55-5.53/rad (mean 4.83)"),
		FMath::IsNearlyEqual(MinRefCNa, 4.55, 0.005) && FMath::IsNearlyEqual(MaxRefCNa, 5.53, 0.005)
		&& FMath::IsNearlyEqual(SumRefCNa / Rows.Num(), 4.833, 0.01));
	TestTrue(TEXT("HB-2 reference CA0 stays in 0.705-1.841 (mean 1.289)"),
		FMath::IsNearlyEqual(MinRefCA0, 0.705, 0.002) && FMath::IsNearlyEqual(MaxRefCA0, 1.841, 0.002)
		&& FMath::IsNearlyEqual(SumRefCA0 / Rows.Num(), 1.289, 0.01));
	TestTrue(TEXT("HB-2 reference CA0 closes with CAf0 - 2.56*Cpb0 within read-off tolerance 0.02"),
		MaxBaseRelation < 0.02 && MaxCpb < 0.0 && MinRefCAf < 0.11 && MaxRefCAf > 0.86);
	AddInfo(FString::Printf(
		TEXT("HB2 transonic reference: 32 rows M 0.69-1.39 | CNa %.2f-%.2f/rad mean %.3f | CA0 %.3f-%.3f mean %.3f | CAf %.3f-%.3f | Cpb %.3f..%.3f | max CA0 closure error %.4f"),
		MinRefCNa, MaxRefCNa, SumRefCNa / Rows.Num(), MinRefCA0, MaxRefCA0, SumRefCA0 / Rows.Num(),
		MinRefCAf, MaxRefCAf, MinCpb, MaxCpb, MaxBaseRelation));

	const FHB2Geometry G;
	UVesselDefinition* Ship = BuildHB2Model(G);
	TArray<FCosmAeroPart> Parts;
	CosmVesselAero::BuildParts(*Ship, 0, Parts);
	if (!TestEqual(TEXT("HB-2-like stack builds three parts (flared base, cylinder, cone)"), Parts.Num(), 3))
	{
		return false;
	}
	// Axial exposure of the stacked parts: the cone nose is fully exposed forward, the
	// cylinder is closed on both faces, the flare frustum is partly covered by the body
	// (1 - (1/1.6)^2 = 0.609375) and has an open base.
	TestTrue(TEXT("HB-2-like stack occlusion: cone nose exposed, cylinder closed"),
		FMath::IsNearlyEqual(Parts[2].Positive.Z, 1.0, 1.0e-9) && FMath::IsNearlyEqual(Parts[2].Negative.Z, 0.0, 1.0e-9)
		&& FMath::IsNearlyEqual(Parts[1].Positive.Z, 0.0, 1.0e-9) && FMath::IsNearlyEqual(Parts[1].Negative.Z, 0.0, 1.0e-9));
	TestTrue(TEXT("HB-2-like stack occlusion: frustum shoulder and base exposures"),
		FMath::IsNearlyEqual(Parts[0].TopDiameterM, 1.0, 1.0e-9)
		&& FMath::IsNearlyEqual(Parts[0].Positive.Z, 1.0 - FMath::Square(1.0 / 1.6), 1.0e-9)
		&& FMath::IsNearlyEqual(Parts[0].Negative.Z, 1.0, 1.0e-9));

	double SumModelCNa = 0.0, SumModelCA0 = 0.0, MinRatioCNa = 1.0e9, MaxRatioCNa = 0.0;
	double MinRatioCA0 = 1.0e9, MaxRatioCA0 = 0.0;
	double MinRatioCAf = 1.0e9, MaxRatioCAf = 0.0, MinRatioCAb = 1.0e9, MaxRatioCAb = 0.0;
	double ModelCAfAtM100 = 0.0, RefCAfAtM100 = 0.0, ModelCAbAtM100 = 0.0, RefCAbAtM100 = 0.0;
	double MinModelCNa = 1.0e9, MaxModelCNa = 0.0, MinModelCA0 = 1.0e9, MaxModelCA0 = 0.0;
	double MinModelXcp = 1.0e9, MaxModelXcp = 0.0;
	// Model CA0(M) from the eight Mach stations of the 75 mm / Able Mk18 series, for the
	// transonic rise ratio and peak location.
	const double SeriesMachs[] = {0.70, 0.79, 0.90, 1.00, 1.10, 1.19, 1.28, 1.39};
	double SeriesModelCA0[8];
	double RefCA0AtM100 = 0.0, CNaAtM100 = 0.0, ModelCA0AtM100 = 0.0, ModelXcpAtM100 = 0.0;
	double CNaAtM070 = 0.0, CNaAtM110 = 0.0, CNaAtM139 = 0.0, CA0AtM139 = 0.0;
	for (int32 RowIndex = 0; RowIndex < Rows.Num(); ++RowIndex)
	{
		const TArray<FString>& C = Rows[RowIndex];
		const double Mach = FCString::Atod(*C[2]);
		const double RefCA0 = FCString::Atod(*C[3]);
		const double RefCAf0 = FCString::Atod(*C[4]);
		const double RefCNa = FCString::Atod(*C[6]);
		const double RefCAb = -2.56 * FCString::Atod(*C[5]);
		const FHB2Probe P = ProbeHB2(Parts, G, Mach);
		SumModelCNa += P.CNalphaPerRad;
		SumModelCA0 += P.CA0;
		MinRatioCNa = FMath::Min(MinRatioCNa, P.CNalphaPerRad / RefCNa);
		MaxRatioCNa = FMath::Max(MaxRatioCNa, P.CNalphaPerRad / RefCNa);
		MinRatioCA0 = FMath::Min(MinRatioCA0, P.CA0 / RefCA0);
		MaxRatioCA0 = FMath::Max(MaxRatioCA0, P.CA0 / RefCA0);
		MinRatioCAf = FMath::Min(MinRatioCAf, P.CAf / RefCAf0);
		MaxRatioCAf = FMath::Max(MaxRatioCAf, P.CAf / RefCAf0);
		if (RefCAb > 1.0e-6)
		{
			MinRatioCAb = FMath::Min(MinRatioCAb, P.CAb / RefCAb);
			MaxRatioCAb = FMath::Max(MaxRatioCAb, P.CAb / RefCAb);
		}
		MinModelCNa = FMath::Min(MinModelCNa, P.CNalphaPerRad);
		MaxModelCNa = FMath::Max(MaxModelCNa, P.CNalphaPerRad);
		MinModelCA0 = FMath::Min(MinModelCA0, P.CA0);
		MaxModelCA0 = FMath::Max(MaxModelCA0, P.CA0);
		MinModelXcp = FMath::Min(MinModelXcp, P.XcpOverLength);
		MaxModelXcp = FMath::Max(MaxModelXcp, P.XcpOverLength);
		if (RowIndex < 8)
		{
			SeriesModelCA0[RowIndex] = P.CA0;
		}
		if (FMath::IsNearlyEqual(Mach, 0.70, 1.0e-6)) { CNaAtM070 = P.CNalphaPerRad; }
		if (FMath::IsNearlyEqual(Mach, 1.00, 1.0e-6))
		{
			CNaAtM100 = P.CNalphaPerRad; ModelCA0AtM100 = P.CA0; ModelXcpAtM100 = P.XcpOverLength;
			ModelCAfAtM100 = P.CAf; ModelCAbAtM100 = P.CAb;
			if (RefCA0AtM100 == 0.0)
			{
				RefCA0AtM100 = RefCA0; // first M=1.00 row (75 mm Able Mk18)
				RefCAfAtM100 = RefCAf0; RefCAbAtM100 = RefCAb;
			}
		}
		if (FMath::IsNearlyEqual(Mach, 1.10, 1.0e-6)) { CNaAtM110 = P.CNalphaPerRad; }
		if (FMath::IsNearlyEqual(Mach, 1.39, 1.0e-6)) { CNaAtM139 = P.CNalphaPerRad; CA0AtM139 = P.CA0; }
		AddInfo(FString::Printf(
			TEXT("HB2 M=%.2f (%s %s) | ref CNa=%.2f/rad CA0=%.3f CAf=%.3f CAb=%.3f | model CNa=%.3f/rad CA0=%.3f CAf=%.3f CAb=%.3f xcp/l=%.3f | CNa ratio=%.3f"),
			Mach, *C[0], *C[1], RefCNa, RefCA0, RefCAf0, -2.56 * FCString::Atod(*C[5]),
			P.CNalphaPerRad, P.CA0, P.CAf, P.CAb, P.XcpOverLength, P.CNalphaPerRad / RefCNa));
	}
	const double MeanModelCNa = SumModelCNa / Rows.Num();
	const double MeanModelCA0 = SumModelCA0 / Rows.Num();
	AddInfo(FString::Printf(
		TEXT("HB2 transonic means (32 rows) | ref CNa=%.3f/rad CA0=%.3f | model CNa=%.3f/rad CA0=%.3f xcp/l=%.3f | CNa ratio %.3f-%.3f"),
		SumRefCNa / Rows.Num(), SumRefCA0 / Rows.Num(), MeanModelCNa, MeanModelCA0, ProbeHB2(Parts, G, 1.0).XcpOverLength,
		MinRatioCNa, MaxRatioCNa));

	// Normal-force slope (including the M0.88-0.90 transonic hump) matches the wind-tunnel
	// data; zero-lift drag now combines the Conical forebody lookup, shoulder lookup and
	// wake base-drag pressure table (TN D-3088 Fig. 13 + HB-2 Cpb0/AEDC Fig. 15c).
	TestTrue(TEXT("HB2 transonic: model CNalpha at M=1.00 is 4.83/rad, within 2% of reference 4.78"),
		FMath::IsNearlyEqual(CNaAtM100, 4.827, 0.03) && FMath::IsNearlyEqual(CNaAtM100 / 4.78, 1.0, 0.02));
	TestTrue(TEXT("HB2 transonic: model mean CNalpha matches the 32-row reference mean within 3% (0.98-1.03)"),
		MeanModelCNa / (SumRefCNa / Rows.Num()) > 0.98 && MeanModelCNa / (SumRefCNa / Rows.Num()) < 1.03);
	TestTrue(TEXT("HB2 transonic: every row CNalpha ratio stays in 0.92-1.05 (largest deviation 7.3% at 100 mm M0.79)"),
		MinRatioCNa > 0.92 && MaxRatioCNa < 1.05);
	TestTrue(TEXT("HB2 transonic: model CNalpha reproduces the reference M0.88-0.90 hump (peak 5.47/rad, range 1.17x vs reference 1.22x)"),
		(MaxModelCNa / MinModelCNa) > 1.12 && (MaxModelCNa / MinModelCNa) < 1.25
		&& (MaxRefCNa / MinRefCNa) > 1.18 && MaxModelCNa > 5.4 && MaxModelCNa < 5.6
		&& CNaAtM070 < CNaAtM110 && CNaAtM139 < CNaAtM110);
	TestTrue(TEXT("HB2 transonic drag: model mean CA0 1.313 vs reference mean 1.289 (ratio 1.02)"),
		MeanModelCA0 / (SumRefCA0 / Rows.Num()) > 0.95 && MeanModelCA0 / (SumRefCA0 / Rows.Num()) < 1.08
		&& FMath::IsNearlyEqual(MeanModelCA0, 1.313, 0.03));
	TestTrue(TEXT("HB2 transonic drag: per-row CA0 stays 0.82-1.30x the reference; M=1.00 model 1.325 vs 1.541"),
		MinRatioCA0 > 0.82 && MaxRatioCA0 < 1.30
		&& FMath::IsNearlyEqual(ModelCA0AtM100, 1.325, 0.03) && FMath::IsNearlyEqual(RefCA0AtM100, 1.541, 0.002)
		&& ModelCA0AtM100 / RefCA0AtM100 > 0.80 && ModelCA0AtM100 / RefCA0AtM100 < 0.92);
	TestTrue(TEXT("HB2 transonic drag split at M=1.00: forebody 0.575 (ref 0.647) and base 0.750 (ref 0.893) sum to 1.325"),
		FMath::IsNearlyEqual(ModelCAfAtM100, 0.575, 0.02) && FMath::IsNearlyEqual(ModelCAbAtM100, 0.750, 0.02)
		&& FMath::IsNearlyEqual(ModelCAfAtM100 + ModelCAbAtM100, ModelCA0AtM100, 1.0e-6)
		&& FMath::IsNearlyEqual(RefCAfAtM100, 0.647, 0.002) && FMath::IsNearlyEqual(RefCAbAtM100, 0.893, 0.002));
	TestTrue(TEXT("HB2 transonic drag: base drag follows the averaged HB-2 Cpb0 rows within 0.80-1.26x (diameter/balance scatter); forebody 0.85-3.0x"),
		MinRatioCAb > 0.80 && MaxRatioCAb < 1.26 && FMath::IsNearlyEqual(MinRatioCAb, 0.826, 0.02)
		&& FMath::IsNearlyEqual(MaxRatioCAb, 1.243, 0.03) && MinRatioCAf > 0.85 && MaxRatioCAf < 3.00
		&& MinRatioCA0 > 0.82 && MaxRatioCA0 < 1.30);
	TestTrue(TEXT("HB2 transonic drag: model CA0 level stays 0.80-1.70 across all 32 rows"),
		MinModelCA0 > 0.80 && MaxModelCA0 < 1.70);
	int32 PeakIndex = 0;
	for (int32 I = 1; I < 8; ++I)
	{
		if (SeriesModelCA0[I] > SeriesModelCA0[PeakIndex]) { PeakIndex = I; }
	}
	const double RefRise = 1.833 / 0.759;
	const double ModelRise = SeriesModelCA0[PeakIndex] / SeriesModelCA0[0];
	AddInfo(FString::Printf(
		TEXT("HB2 CA0 Mach shape (75/Able Mk18): model peak at M=%.2f value %.3f rise %.3fx | reference peak at M=1.10 value 1.833 rise %.3fx"),
		SeriesMachs[PeakIndex], SeriesModelCA0[PeakIndex], ModelRise, RefRise));
	TestTrue(TEXT("HB2 drag: model CA0 peaks at M=1.19 (1.639, 1.92x) vs reference M=1.10 peak (1.833, 2.42x)"),
		FMath::IsNearlyEqual(SeriesMachs[PeakIndex], 1.19, 0.06)
		&& FMath::IsNearlyEqual(SeriesModelCA0[PeakIndex], 1.639, 0.03)
		&& ModelRise > 1.75 && ModelRise < 2.10 && RefRise > 2.3
		&& CA0AtM139 < SeriesModelCA0[PeakIndex]);
	TestTrue(TEXT("HB2 transonic: model normal-force CP sits at xcp/l 0.478-0.480 (varies <0.01L across Mach)"),
		MinModelXcp > 0.47 && MaxModelXcp < 0.49 && (MaxModelXcp - MinModelXcp) < 0.01
		&& ModelXcpAtM100 > 0.47 && ModelXcpAtM100 < 0.49);
	AddInfo(FString::Printf(TEXT("HB2 model M=1.00 | CNa=%.4f/rad CA0=%.4f (CAf %.4f CAb %.4f) xcp/l(normal)=%.4f | transonic xcp/l range %.4f-%.4f"),
		CNaAtM100, ModelCA0AtM100, ModelCAfAtM100, ModelCAbAtM100, ModelXcpAtM100, MinModelXcp, MaxModelXcp));

	// AEDC-TDR-64-137 Mach-effects rows (M 1.5-10.1, max-Re points read from Fig. 15).
	TArray<TArray<FString>> MachRows;
	if (!TestTrue(TEXT("HB-2 Mach-effects CSV loads"), LoadRefCsv(TEXT("hb2_mach_effects_aedc_tdr64_137.csv"), MachRows)))
	{
		return false;
	}
	int32 LowMachRows = 0;
	double RefCNaAt15 = 0.0, RefCNaAt101 = 0.0, MinRefXcp = 1.0e9, MaxRefXcp = 0.0;
	double MinXcpGap = 1.0e9, MaxXcpGap = -1.0e9, MaxAbsXcpGap = 0.0;
	double MinSupModelXcp = 1.0e9, MaxSupModelXcp = 0.0;
	double MinSupRatio = 1.0e9, MaxSupRatio = 0.0, MinSupModelCNa = 1.0e9, MaxSupModelCNa = 0.0;
	double MinSupCA0Ratio = 1.0e9, MaxSupCA0Ratio = 0.0, MinSupCAfRatio = 1.0e9, MaxSupCAfRatio = 0.0;
	double MinSupCAbRatio = 1.0e9, MaxSupCAbRatio = 0.0;
	double FirstModelCA0 = 0.0, LastModelCA0 = 0.0, RefCA0At15 = 0.0, RefCA0At101 = 0.0;
	double FirstModelCAf = 0.0, FirstModelCAb = 0.0, FirstRefCAf = 0.0, FirstRefCAb = 0.0;
	double LastModelCAf = 0.0, LastModelCAb = 0.0, LastRefCAf = 0.0, LastRefCAb = 0.0;
	for (const TArray<FString>& C : MachRows)
	{
		if (C.Num() < 8 || C[1].IsEmpty() || C[3].IsEmpty())
		{
			continue; // high-Mach forebody-only rows (M 16.5+) have no CNalpha or xcp
		}
		const double Mach = FCString::Atod(*C[0]);
		const double RefCNa = FCString::Atod(*C[2]);
		const double RefXcp = FCString::Atod(*C[3]);
		const double RefCA0Sum = FCString::Atod(*C[6]);
		const double RefCAbSum = FCString::Atod(*C[5]);
		const double RefCAfSum = RefCA0Sum - RefCAbSum;
		const FHB2Probe P = ProbeHB2(Parts, G, Mach);
		++LowMachRows;
		MinSupRatio = FMath::Min(MinSupRatio, P.CNalphaPerRad / RefCNa);
		MaxSupRatio = FMath::Max(MaxSupRatio, P.CNalphaPerRad / RefCNa);
		MinSupCA0Ratio = FMath::Min(MinSupCA0Ratio, P.CA0 / RefCA0Sum);
		MaxSupCA0Ratio = FMath::Max(MaxSupCA0Ratio, P.CA0 / RefCA0Sum);
		MinSupCAfRatio = FMath::Min(MinSupCAfRatio, P.CAf / RefCAfSum);
		MaxSupCAfRatio = FMath::Max(MaxSupCAfRatio, P.CAf / RefCAfSum);
		if (RefCAbSum > 1.0e-6)
		{
			MinSupCAbRatio = FMath::Min(MinSupCAbRatio, P.CAb / RefCAbSum);
			MaxSupCAbRatio = FMath::Max(MaxSupCAbRatio, P.CAb / RefCAbSum);
		}
		MinSupModelCNa = FMath::Min(MinSupModelCNa, P.CNalphaPerRad);
		MaxSupModelCNa = FMath::Max(MaxSupModelCNa, P.CNalphaPerRad);
		MinRefXcp = FMath::Min(MinRefXcp, RefXcp);
		MaxRefXcp = FMath::Max(MaxRefXcp, RefXcp);
		MinSupModelXcp = FMath::Min(MinSupModelXcp, P.XcpOverLength);
		MaxSupModelXcp = FMath::Max(MaxSupModelXcp, P.XcpOverLength);
		const double XcpGap = RefXcp - P.XcpOverLength;
		MinXcpGap = FMath::Min(MinXcpGap, XcpGap);
		MaxXcpGap = FMath::Max(MaxXcpGap, XcpGap);
		MaxAbsXcpGap = FMath::Max(MaxAbsXcpGap, FMath::Abs(XcpGap));
		if (LowMachRows == 1)
		{
			RefCNaAt15 = RefCNa; RefCA0At15 = RefCA0Sum; FirstModelCA0 = P.CA0;
			FirstModelCAf = P.CAf; FirstModelCAb = P.CAb; FirstRefCAf = RefCAfSum; FirstRefCAb = RefCAbSum;
		}
		if (FMath::IsNearlyEqual(Mach, 10.1, 1.0e-6))
		{
			RefCNaAt101 = RefCNa; RefCA0At101 = RefCA0Sum; LastModelCA0 = P.CA0;
			LastModelCAf = P.CAf; LastModelCAb = P.CAb; LastRefCAf = RefCAfSum; LastRefCAb = RefCAbSum;
		}
		AddInfo(FString::Printf(
			TEXT("HB2 Mach-effects M=%.2f | ref CNa=%.2f/rad xcp/l=%.3f CA0sum=%.3f (CAf %.3f CAb %.3f) | model CNa=%.3f/rad xcp/l=%.3f CA0=%.3f (CAf %.3f CAb %.3f) | CNa ratio=%.3f CA0 ratio=%.3f xcp gap=%+.3f"),
			Mach, RefCNa, RefXcp, RefCA0Sum, RefCAfSum, RefCAbSum, P.CNalphaPerRad, P.XcpOverLength, P.CA0,
			P.CAf, P.CAb, P.CNalphaPerRad / RefCNa, P.CA0 / RefCA0Sum, RefXcp - P.XcpOverLength));
	}
	if (!TestEqual(TEXT("HB-2 Mach-effects table has nine CNalpha/xcp rows (M 1.5-10.1)"), LowMachRows, 9))
	{
		return false;
	}
	AddInfo(FString::Printf(
		TEXT("HB2 Mach-effects summary | ref CNa %.2f->%.2f/rad, xcp/l %.3f-%.3f | model CNa %.3f-%.3f/rad, CNa ratio %.3f-%.3f, xcp/l %.3f-%.3f, xcp gap %+.3f..%+.3fL (max abs %.3fL) | total CA0 model %.3f (M1.5) -> %.3f (M10.1) vs reference CA0 sum %.3f -> %.3f"),
		RefCNaAt15, RefCNaAt101, MinRefXcp, MaxRefXcp, MinSupModelCNa, MaxSupModelCNa, MinSupRatio, MaxSupRatio,
		MinSupModelXcp, MaxSupModelXcp, MinXcpGap, MaxXcpGap, MaxAbsXcpGap, FirstModelCA0, LastModelCA0, RefCA0At15, RefCA0At101));
	TestTrue(TEXT("HB2 supersonic reference: CNalpha falls from 4.55/rad (M1.5) to 2.69/rad (M10.1)"),
		FMath::IsNearlyEqual(RefCNaAt15, 4.555, 0.01) && FMath::IsNearlyEqual(RefCNaAt101, 2.693, 0.01)
		&& RefCNaAt101 / RefCNaAt15 < 0.62);
	TestTrue(TEXT("HB2 Mach-effects: model CNalpha follows the AEDC fall (M1.5 4.70 -> M10.1 2.67/rad; every row within 10%)"),
		FMath::IsNearlyEqual(MaxSupModelCNa, 4.696, 0.05) && FMath::IsNearlyEqual(MinSupModelCNa, 2.674, 0.05)
		&& MaxSupModelCNa > 1.6 * MinSupModelCNa && MinSupRatio > 0.92 && MaxSupRatio < 1.10);
	TestTrue(TEXT("HB2 Mach-effects: model normal-force CP stays at xcp/l 0.47-0.49 and within 0.09L of the AEDC xcp/l at every Mach"),
		MinSupModelXcp > 0.47 && MaxSupModelXcp < 0.49 && MaxAbsXcpGap < 0.09);
	TestTrue(TEXT("HB2 Mach-effects drag: total CA0 falls 1.155 -> 0.575 vs reference 1.155 -> 0.564; every row CA0 ratio 0.90-1.06"),
		FMath::IsNearlyEqual(FirstModelCA0, 1.155, 0.02) && FMath::IsNearlyEqual(LastModelCA0, 0.575, 0.03)
		&& FMath::IsNearlyEqual(RefCA0At101, 0.564, 0.005) && LastModelCA0 < 0.55 * FirstModelCA0
		&& MinSupCA0Ratio > 0.90 && MaxSupCA0Ratio < 1.06);
	TestTrue(TEXT("HB2 Mach-effects drag split: M1.5 CAf/CAb 0.809/0.346 vs 0.810/0.345; M10.1 0.569/0.006 vs 0.558/0.006"),
		FMath::IsNearlyEqual(FirstModelCAf, 0.809, 0.02) && FMath::IsNearlyEqual(FirstModelCAb, 0.346, 0.02)
		&& FMath::IsNearlyEqual(FirstRefCAf, 0.810, 0.005) && FMath::IsNearlyEqual(FirstRefCAb, 0.345, 0.005)
		&& FMath::IsNearlyEqual(LastModelCAf, 0.569, 0.04) && FMath::IsNearlyEqual(LastModelCAb, 0.006, 0.01)
		&& FMath::IsNearlyEqual(LastRefCAf, 0.558, 0.005) && FMath::IsNearlyEqual(LastRefCAb, 0.006, 0.005)
		&& MinSupCAfRatio > 0.82 && MaxSupCAfRatio < 1.08 && MinSupCAbRatio > 0.85 && MaxSupCAbRatio < 1.15);

	// Preview at Mach 0.30 (static margin about the full-stack COM).
	const FCosmStaticStability Stab = CosmVesselAero::Preview(*Ship);
	const double PreviewXcpOverLength = (G.LengthM - Stab.PressureM.Z) / G.LengthM;
	AddInfo(FString::Printf(
		TEXT("HB2 Preview: rocket=%d hasPressure=%d margin=%.3f D COMz=%.4f CPz=%.4f (xcp/l=%.4f) diameter=%.2f"),
		Stab.bRocket ? 1 : 0, Stab.bHasPressure ? 1 : 0, Stab.Margin, Stab.CenterM.Z, Stab.PressureM.Z,
		PreviewXcpOverLength, Stab.DiameterM));
	TestTrue(TEXT("HB2 Preview: rocket=true, pressure point found, diameter 1.6D"),
		Stab.bRocket && Stab.bHasPressure && FMath::IsNearlyEqual(Stab.DiameterM, 1.6, 1.0e-9));
	TestTrue(TEXT("HB2 Preview: stable margin ~0.419 D about COM z=2.976D, CP z=2.305D (xcp/l 0.5295)"),
		FMath::IsNearlyEqual(Stab.CenterM.Z, 2.976, 0.002) && FMath::IsNearlyEqual(Stab.Margin, 0.419, 0.01)
		&& FMath::IsNearlyEqual(Stab.PressureM.Z, 2.305, 0.01));
	TestTrue(TEXT("HB2 Preview: normal-force CP 0.479 and drag-blended Preview CP 0.5295 both fall inside the AEDC range 0.469-0.560 (blend +0.050L)"),
		ModelXcpAtM100 > 0.469 && ModelXcpAtM100 < 0.560 && MaxAbsXcpGap < 0.09
		&& PreviewXcpOverLength > 0.469 && PreviewXcpOverLength < 0.560
		&& (PreviewXcpOverLength - ModelXcpAtM100) > 0.035 && (PreviewXcpOverLength - ModelXcpAtM100) < 0.065);
	return true;
}

// AGARD-B transonic wing-body tables versus BodyForce, WingForce, SolveParts and the
// Preview static margin. Table 2-10 give forebody drag (total drag minus base drag),
// lift and pitching moment about 50% MAC at M 0.77/1.0/1.17; Table 11 gives zero-lift
// forebody drag vs Mach. The model is probed with a production-part wing-body article
// of the same theoretical geometry, with the wing part origin at the exposed root-chord
// box centre (43.75% MAC). Lift levels/slopes, transonic CP shift and static margin match
// the table; the drag level and Mach peak remain documented gaps.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAeroAgardBTransonicTest, "CosmFoundry.AeroValidation.AgardBTransonic",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmAeroAgardBTransonicTest::RunTest(const FString&)
{
	TArray<TArray<FString>> Rows;
	if (!TestTrue(TEXT("AGARD-B transonic reference CSV loads"), LoadRefCsv(TEXT("agardb_transonic_2020.csv"), Rows)))
	{
		return false;
	}
	if (!TestEqual(TEXT("AGARD-B transonic table has 146 rows (9 tables x 15 alphas + 11 zero-lift Mach points)"), Rows.Num(), 146))
	{
		return false;
	}

	const double Machs[] = {0.77, 1.00, 1.17};
	const double AlphasDeg[] = {-2.0, -1.0, 0.0, 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0, 9.0, 10.0, 11.0, 12.0};

	// Table integrity: 3 Mach x 3 coefficients x 15 alphas + Table 11.
	int32 ValidRows = 0, ZeroLiftRows = 0, CoeffRows[3] = {0, 0, 0};
	TArray<double> Table11Machs, Table11Values;
	for (const TArray<FString>& C : Rows)
	{
		if (C.Num() < 7)
		{
			continue;
		}
		if (C[0] == TEXT("11"))
		{
			if (C[1] == TEXT("zero_lift_forebody_drag") && C[3].IsEmpty() && !C[2].IsEmpty())
			{
				Table11Machs.Add(FCString::Atod(*C[2]));
				Table11Values.Add(FCString::Atod(*C[4]));
				++ZeroLiftRows;
			}
			continue;
		}
		++ValidRows;
		if (C[1] == TEXT("forebody_drag")) { ++CoeffRows[0]; }
		else if (C[1] == TEXT("lift")) { ++CoeffRows[1]; }
		else if (C[1] == TEXT("pitching_moment")) { ++CoeffRows[2]; }
	}
	TestTrue(TEXT("AGARD-B tables 2-10 hold 45 rows per coefficient (3 Mach x 15 alpha)"),
		ValidRows == 135 && CoeffRows[0] == 45 && CoeffRows[1] == 45 && CoeffRows[2] == 45);
	TestTrue(TEXT("AGARD-B Table 11 holds 11 zero-lift forebody drag rows, Mach in the mach column"),
		ZeroLiftRows == 11 && Table11Machs.Num() == 11 && FMath::IsNearlyEqual(Table11Machs[0], 0.70, 1.0e-9)
		&& FMath::IsNearlyEqual(Table11Machs[10], 1.20, 1.0e-9));

	bool bFound = false;
	const double RefZLDrag070 = AgardBLookupZeroLift(Rows, 0.70, bFound);
	const double RefZLDrag100 = AgardBLookupZeroLift(Rows, 1.00, bFound);
	const double RefZLDrag120 = AgardBLookupZeroLift(Rows, 1.20, bFound);
	TestTrue(TEXT("AGARD-B Table 11 spot values: 0.0127 (M0.70), 0.0204 (M1.00), 0.0298 (M1.20)"),
		FMath::IsNearlyEqual(RefZLDrag070, 0.0127, 1.0e-9) && FMath::IsNearlyEqual(RefZLDrag100, 0.0204, 1.0e-9)
		&& FMath::IsNearlyEqual(RefZLDrag120, 0.0298, 1.0e-9));
	const double RefCL12_077 = AgardBLookup(Rows, TEXT("lift"), 0.77, 12.0, bFound);
	const double RefCD0_077 = AgardBLookup(Rows, TEXT("forebody_drag"), 0.77, 0.0, bFound);
	const double RefCmNeg2_077 = AgardBLookup(Rows, TEXT("pitching_moment"), 0.77, -2.0, bFound);
	TestTrue(TEXT("AGARD-B tables 2-10 spot values: CL 0.641 (M0.77 a12), CDf 0.0127 (M0.77 a0), Cm -0.0148 (M0.77 a-2)"),
		FMath::IsNearlyEqual(RefCL12_077, 0.641, 1.0e-9) && FMath::IsNearlyEqual(RefCD0_077, 0.0127, 1.0e-9)
		&& FMath::IsNearlyEqual(RefCmNeg2_077, -0.0148, 1.0e-9));

	// Reference slopes over alpha -2..12 deg and the implied centre of pressure
	// (xcp/MAC = 0.5 - Cm_alpha/CL_alpha relative to the 50% MAC moment reference).
	const FAgardBGeometry G;
	double RefCLAlpha[3] = {0.0, 0.0, 0.0};
	double RefCmAlpha[3] = {0.0, 0.0, 0.0};
	double RefCpPercentMac[3] = {0.0, 0.0, 0.0};
	double RefMarginPercentMac[3] = {0.0, 0.0, 0.0};
	TArray<double> AlphasArray;
	for (const double A : AlphasDeg) { AlphasArray.Add(A); }
	for (int32 MIndex = 0; MIndex < 3; ++MIndex)
	{
		TArray<double> CLs, Cms;
		for (const double A : AlphasDeg)
		{
			CLs.Add(AgardBLookup(Rows, TEXT("lift"), Machs[MIndex], A, bFound));
			Cms.Add(AgardBLookup(Rows, TEXT("pitching_moment"), Machs[MIndex], A, bFound));
		}
		RefCLAlpha[MIndex] = FitAgainstAlphaRad(AlphasArray, CLs).SlopePerRad;
		RefCmAlpha[MIndex] = FitAgainstAlphaRad(AlphasArray, Cms).SlopePerRad;
		// Positive Cm_alpha at 50% MAC is statically unstable: the CP sits ahead of 50% MAC.
		RefCpPercentMac[MIndex] = 50.0 - 100.0 * RefCmAlpha[MIndex] / RefCLAlpha[MIndex];
		RefMarginPercentMac[MIndex] = -100.0 * RefCmAlpha[MIndex] / RefCLAlpha[MIndex];
		AddInfo(FString::Printf(
			TEXT("AGARDB reference M=%.2f | CL_alpha=%.3f/rad Cm_alpha=%.3f/rad | xcp=%.1f%% MAC | static margin about 50%% MAC = %+.1f%% MAC (%+.3f D)"),
			Machs[MIndex], RefCLAlpha[MIndex], RefCmAlpha[MIndex], RefCpPercentMac[MIndex],
			RefMarginPercentMac[MIndex], RefMarginPercentMac[MIndex] / 100.0 * G.MacM / G.D));
	}
	TestTrue(TEXT("AGARD-B reference lift slope: 3.02 / 3.32 / 3.03 per rad at M 0.77/1.00/1.17"),
		FMath::IsNearlyEqual(RefCLAlpha[0], 3.024, 0.01) && FMath::IsNearlyEqual(RefCLAlpha[1], 3.316, 0.01)
		&& FMath::IsNearlyEqual(RefCLAlpha[2], 3.030, 0.01));
	TestTrue(TEXT("AGARD-B reference pitching-moment slope: +0.52 / +0.30 / +0.27 per rad (unstable about 50% MAC)"),
		FMath::IsNearlyEqual(RefCmAlpha[0], 0.520, 0.01) && FMath::IsNearlyEqual(RefCmAlpha[1], 0.296, 0.01)
		&& FMath::IsNearlyEqual(RefCmAlpha[2], 0.271, 0.01));
	TestTrue(TEXT("AGARD-B reference xcp: 32.8% MAC at M0.77 shifts aft to 41.1% / 41.0% MAC at M1.00/1.17"),
		FMath::IsNearlyEqual(RefCpPercentMac[0], 32.8, 0.2) && FMath::IsNearlyEqual(RefCpPercentMac[1], 41.1, 0.2)
		&& FMath::IsNearlyEqual(RefCpPercentMac[2], 41.0, 0.2));
	TestTrue(TEXT("AGARD-B reference static margin about 50% MAC: -17.2% / -8.9% / -9.0% MAC"),
		FMath::IsNearlyEqual(RefMarginPercentMac[0], -17.2, 0.3) && FMath::IsNearlyEqual(RefMarginPercentMac[1], -8.9, 0.3)
		&& FMath::IsNearlyEqual(RefMarginPercentMac[2], -9.0, 0.3));

	// Test articles.
	UVesselDefinition* Ship = BuildAgardBModel(G, AgardBLiftCoeff);
	TArray<FCosmAeroPart> Parts;
	CosmVesselAero::BuildParts(*Ship, 0, Parts);
	UVesselDefinition* ForebodyShip = BuildAgardBForebodyModel(G);
	TArray<FCosmAeroPart> ForebodyParts;
	CosmVesselAero::BuildParts(*ForebodyShip, 0, ForebodyParts);
	UVesselDefinition* WingShip = BuildAgardBWingsOnlyModel(G, AgardBLiftCoeff);
	TArray<FCosmAeroPart> WingParts;
	CosmVesselAero::BuildParts(*WingShip, 0, WingParts);
	if (!TestTrue(TEXT("AGARD-B test articles build (4 wing-body parts, 2 forebody parts, 2 half wings)"),
		Parts.Num() == 4 && ForebodyParts.Num() == 2 && WingParts.Num() == 2))
	{
		return false;
	}
	TestTrue(TEXT("AGARD-B wing parts keep the full-wing aspect ratio 4/sqrt(3) and total theoretical area 4*sqrt(3)D^2"),
		FMath::IsNearlyEqual(Parts[2].DimsM.Y * Parts[2].DimsM.Y / Parts[2].WingAreaM2, G.AspectRatio(), 1.0e-9)
		&& FMath::IsNearlyEqual(Parts[3].DimsM.Y * Parts[3].DimsM.Y / Parts[3].WingAreaM2, G.AspectRatio(), 1.0e-9)
		&& FMath::IsNearlyEqual(Parts[2].WingAreaM2 + Parts[3].WingAreaM2, G.RefAreaM2, 1.0e-9));
	AddInfo(FString::Printf(
		TEXT("AGARDB geometry: Sref=%.4f D^2 MAC=%.4f D root chord=%.4f D apex x=%.4f D TE x=%.4f D | 50%% MAC x=%.4f D (z=%.4f D) | exposed root chord %.4f D, wing part origin x=%.4f D (z=%.4f D) = %.2f%% MAC"),
		G.RefAreaM2, G.MacM, G.RootChordM, G.WingApexFromNoseM, G.WingTrailingFromNoseM,
		G.Mac50FromNoseM, G.MomentRefZM, G.ExposedRootChordM, G.WingOriginFromNoseM, G.WingOriginZM,
		G.WingOriginPercentMac()));

	// A. Whole-model drag (BodyForce axial/crossflow + WingForce edge drag) against the
	// AGARD-B "forebody drag" tables. In the reference, forebody drag CDf is the total
	// measured drag minus the base drag computed from the measured base pressure; it
	// includes the wing. ProbeAgardB therefore compares (DragN - BaseDragN)/(q Sref) to
	// CDf and reports the model base component separately.
	TArray<double> AlphasPositive = {0.0, 2.0, 4.0, 6.0, 8.0, 10.0, 12.0};
	double ModelCDf0[3] = {0.0, 0.0, 0.0}, ModelCDf12[3] = {0.0, 0.0, 0.0};
	double RefCDf0[3] = {0.0, 0.0, 0.0}, RefCDf12[3] = {0.0, 0.0, 0.0};
	for (int32 MIndex = 0; MIndex < 3; ++MIndex)
	{
		for (const double A : AlphasPositive)
		{
			const FAgardBProbe B = ProbeAgardB(Parts, G, Machs[MIndex], A);
			const double RefCDf = AgardBLookup(Rows, TEXT("forebody_drag"), Machs[MIndex], A, bFound);
			if (FMath::IsNearlyEqual(A, 0.0, 1.0e-9))
			{
				ModelCDf0[MIndex] = B.CD;
				RefCDf0[MIndex] = RefCDf;
			}
			if (FMath::IsNearlyEqual(A, 12.0, 1.0e-9))
			{
				ModelCDf12[MIndex] = B.CD;
				RefCDf12[MIndex] = RefCDf;
			}
			if (FMath::IsNearlyEqual(A, 0.0, 1.0e-9) || FMath::IsNearlyEqual(A, 6.0, 1.0e-9) || FMath::IsNearlyEqual(A, 12.0, 1.0e-9))
			{
				AddInfo(FString::Printf(
					TEXT("AGARDB drag M=%.2f a=%4.1f | ref CDf=%.4f | model forebody CD=%.4f (base %.4f, total %.4f) | ratio=%.2f"),
					Machs[MIndex], A, RefCDf, B.CD, B.CDBase, B.CDTotal, B.CD / RefCDf));
			}
		}
		const FAgardBProbe BodyOnly = ProbeAgardB(ForebodyParts, G, Machs[MIndex], 0.0, true);
		AddInfo(FString::Printf(
			TEXT("AGARDB drag M=%.2f | alpha 0->12 deg: model %.4f->%.4f (%.2fx) | ref %.4f->%.4f (%.1fx) | isolated cone+cylinder forebody CD at a=0 %.4f (%.0f%% of model forebody)"),
			Machs[MIndex], ModelCDf0[MIndex], ModelCDf12[MIndex], ModelCDf12[MIndex] / ModelCDf0[MIndex],
			RefCDf0[MIndex], RefCDf12[MIndex], RefCDf12[MIndex] / RefCDf0[MIndex], BodyOnly.CD, 100.0 * BodyOnly.CD / ModelCDf0[MIndex]));
	}
	// After the cone lookup + base split + revised wing edge drag: zero-lift forebody
	// ratios 1.04 / 1.12 / 0.94 (previously 4.57 / 3.64 / 2.40).
	TestTrue(TEXT("AGARD-B drag: zero-lift forebody drag is 0.0132/0.0229/0.0279 vs reference 0.0127/0.0205/0.0297 (0.94-1.12x)"),
		FMath::IsNearlyEqual(ModelCDf0[0], 0.0132, 0.0015) && FMath::IsNearlyEqual(ModelCDf0[1], 0.0229, 0.0015)
		&& FMath::IsNearlyEqual(ModelCDf0[2], 0.0279, 0.0015)
		&& ModelCDf0[0] / RefCDf0[0] > 0.85 && ModelCDf0[0] / RefCDf0[0] < 1.20
		&& ModelCDf0[1] / RefCDf0[1] > 0.85 && ModelCDf0[1] / RefCDf0[1] < 1.25
		&& ModelCDf0[2] / RefCDf0[2] > 0.85 && ModelCDf0[2] / RefCDf0[2] < 1.20);
	TestTrue(TEXT("AGARD-B drag: model 0->12 deg growth 9.34/7.13/5.76x follows reference 10.9/7.8/5.3x"),
		ModelCDf12[0] / ModelCDf0[0] > 8.5 && ModelCDf12[0] / ModelCDf0[0] < 11.0
		&& ModelCDf12[1] / ModelCDf0[1] > 6.5 && ModelCDf12[1] / ModelCDf0[1] < 8.5
		&& ModelCDf12[2] / ModelCDf0[2] > 5.0 && ModelCDf12[2] / ModelCDf0[2] < 7.0
		&& RefCDf12[0] / RefCDf0[0] > 9.0 && RefCDf12[0] / RefCDf0[0] < 12.0
		&& RefCDf12[2] / RefCDf0[2] > 4.5 && RefCDf12[2] / RefCDf0[2] < 6.0);
	TestTrue(TEXT("AGARD-B drag: model forebody drag at 12 deg is 0.89/1.02/1.03x the reference CDf (was 1.22-1.25x)"),
		FMath::IsNearlyEqual(ModelCDf12[0], 0.1233, 0.003) && FMath::IsNearlyEqual(ModelCDf12[1], 0.1632, 0.003)
		&& FMath::IsNearlyEqual(ModelCDf12[2], 0.1607, 0.003)
		&& ModelCDf12[0] / RefCDf12[0] > 0.85 && ModelCDf12[0] / RefCDf12[0] < 1.05
		&& ModelCDf12[1] / RefCDf12[1] > 0.90 && ModelCDf12[1] / RefCDf12[1] < 1.10
		&& ModelCDf12[2] / RefCDf12[2] > 0.90 && ModelCDf12[2] / RefCDf12[2] < 1.10);
	const FAgardBProbe BodyOnly077 = ProbeAgardB(ForebodyParts, G, 0.77, 0.0, true);
	TestTrue(TEXT("AGARD-B drag: isolated cone+cylinder forebody is 0.0069 at M0.77 (52% of total model forebody; wing edge drag 48%)"),
		FMath::IsNearlyEqual(BodyOnly077.CD, 0.0069, 0.0015) && BodyOnly077.CD / ModelCDf0[0] > 0.45 && BodyOnly077.CD / ModelCDf0[0] < 0.62);

	// Table 11: zero-lift forebody drag vs Mach 0.70-1.20 (11 points).
	double ModelZLPeakCd = 0.0, RefZLPeakCd = 0.0, ModelZLPeakMach = 0.0, RefZLPeakMach = 0.0;
	double ModelZLAt070 = 0.0, ModelZLAt100 = 0.0, ModelZLAt105 = 0.0, RefZLAt105 = 0.0, ModelZLAt120 = 0.0, RefZLAt120 = 0.0;
	double MinZLRatio = 1.0e9, MaxZLRatio = 0.0;
	for (int32 I = 0; I < Table11Machs.Num(); ++I)
	{
		const double M = Table11Machs[I];
		const FAgardBProbe B = ProbeAgardB(Parts, G, M, 0.0);
		const double Ratio = B.CD / Table11Values[I];
		MinZLRatio = FMath::Min(MinZLRatio, Ratio);
		MaxZLRatio = FMath::Max(MaxZLRatio, Ratio);
		if (B.CD > ModelZLPeakCd) { ModelZLPeakCd = B.CD; ModelZLPeakMach = M; }
		if (Table11Values[I] > RefZLPeakCd) { RefZLPeakCd = Table11Values[I]; RefZLPeakMach = M; }
		if (FMath::IsNearlyEqual(M, 0.70, 1.0e-9)) { ModelZLAt070 = B.CD; }
		if (FMath::IsNearlyEqual(M, 1.00, 1.0e-9)) { ModelZLAt100 = B.CD; }
		if (FMath::IsNearlyEqual(M, 1.05, 1.0e-9)) { ModelZLAt105 = B.CD; RefZLAt105 = Table11Values[I]; }
		if (FMath::IsNearlyEqual(M, 1.20, 1.0e-9)) { ModelZLAt120 = B.CD; RefZLAt120 = Table11Values[I]; }
		AddInfo(FString::Printf(
			TEXT("AGARDB Table11 M=%.2f | ref zero-lift CDf=%.4f | model forebody=%.4f (base %.4f, total %.4f) | ratio=%.2f"),
			M, Table11Values[I], B.CD, B.CDBase, B.CDTotal, Ratio));
	}
	AddInfo(FString::Printf(
		TEXT("AGARDB Table11 summary | model peak %.4f at M=%.2f | reference peak %.4f at M=%.2f | model M1.05->1.20 %.4f->%.4f vs ref %.4f->%.4f | ratio range %.2f-%.2f"),
		ModelZLPeakCd, ModelZLPeakMach, RefZLPeakCd, RefZLPeakMach,
		ModelZLAt105, ModelZLAt120, RefZLAt105, RefZLAt120, MinZLRatio, MaxZLRatio));
	TestTrue(TEXT("AGARD-B Table11: model zero-lift forebody at M0.70/M1.00/M1.20 is 0.0115/0.0229/0.0282 (0.90/1.12/0.95x ref) within 1.55x ref everywhere"),
		FMath::IsNearlyEqual(RefZLDrag100, 0.0204, 1.0e-9) && FMath::IsNearlyEqual(RefZLDrag070, 0.0127, 1.0e-9)
		&& FMath::IsNearlyEqual(RefZLDrag120, 0.0298, 1.0e-9)
		&& FMath::IsNearlyEqual(ModelZLAt070, 0.0115, 0.002) && FMath::IsNearlyEqual(ModelZLAt100, 0.0229, 0.002)
		&& FMath::IsNearlyEqual(ModelZLAt120, 0.0282, 0.002)
		&& MinZLRatio > 0.85 && MaxZLRatio < 1.55);
	TestTrue(TEXT("AGARD-B Table11: model drag peak M1.20 (0.0282) follows the reference M1.15 (0.0302) within 0.05 Mach and 0.85-1.10x"),
		FMath::IsNearlyEqual(RefZLPeakMach, 1.15, 1.0e-9)
		&& ModelZLPeakMach >= 1.15 - 1.0e-9 && ModelZLPeakMach <= 1.20 + 1.0e-9
		&& ModelZLPeakCd / RefZLPeakCd > 0.85 && ModelZLPeakCd / RefZLPeakCd < 1.10);
	TestTrue(TEXT("AGARD-B Table11: model zero-lift drag rises from M1.05 to M1.20 like the reference"),
		ModelZLAt120 > ModelZLAt105 && RefZLAt120 > RefZLAt105);

	// B. Wing-body lift, drag and pitching moment (tables 2-10 at alpha -2..12).
	double ModelCLAt2[3] = {0.0, 0.0, 0.0}, RefCLAt2[3] = {0.0, 0.0, 0.0};
	double ModelCLAt12[3] = {0.0, 0.0, 0.0}, RefCLAt12[3] = {0.0, 0.0, 0.0};
	double ModelCLAlpha[3] = {0.0, 0.0, 0.0}, ModelCmAlpha[3] = {0.0, 0.0, 0.0};
	double ModelCpPercentMac[3] = {0.0, 0.0, 0.0}, ModelMarginPercentMac[3] = {0.0, 0.0, 0.0};
	double ModelCmAt12[3] = {0.0, 0.0, 0.0}, RefCmAt12[3] = {0.0, 0.0, 0.0};
	double ModelInitialCLAlpha[3] = {0.0, 0.0, 0.0};
	const double ReportAlphas[] = {0.0, 2.0, 4.0, 6.0, 8.0, 10.0, 12.0};
	for (int32 MIndex = 0; MIndex < 3; ++MIndex)
	{
		TArray<double> CLs, Cms;
		for (const double A : AlphasDeg)
		{
			const FAgardBProbe P = ProbeAgardB(Parts, G, Machs[MIndex], A);
			CLs.Add(P.CL);
			Cms.Add(P.CmRef);
			const double RefCL = AgardBLookup(Rows, TEXT("lift"), Machs[MIndex], A, bFound);
			const double RefCDf = AgardBLookup(Rows, TEXT("forebody_drag"), Machs[MIndex], A, bFound);
			const double RefCm = AgardBLookup(Rows, TEXT("pitching_moment"), Machs[MIndex], A, bFound);
			if (FMath::IsNearlyEqual(A, 2.0, 1.0e-9)) { ModelCLAt2[MIndex] = P.CL; RefCLAt2[MIndex] = RefCL; }
			if (FMath::IsNearlyEqual(A, 12.0, 1.0e-9))
			{
				ModelCLAt12[MIndex] = P.CL; RefCLAt12[MIndex] = RefCL;
				ModelCmAt12[MIndex] = P.CmRef; RefCmAt12[MIndex] = RefCm;
			}
			bool bReport = false;
			for (const double RA : ReportAlphas) { if (FMath::IsNearlyEqual(A, RA, 1.0e-9)) { bReport = true; } }
			if (bReport)
			{
				const double RatioCL = FMath::Abs(RefCL) > 1.0e-6 ? P.CL / RefCL : 0.0;
				AddInfo(FString::Printf(
					TEXT("AGARDB M=%.2f a=%4.1f | ref CL=%.3f CDf=%.4f Cm=%+.4f | model CL=%.3f CD=%.4f Cm=%+.4f | CL ratio=%.3f Cm-Cmref=%+.4f"),
					Machs[MIndex], A, RefCL, RefCDf, RefCm, P.CL, P.CD, P.CmRef, RatioCL, P.CmRef - RefCm));
			}
		}
		ModelCLAlpha[MIndex] = FitAgainstAlphaRad(AlphasArray, CLs).SlopePerRad;
		ModelCmAlpha[MIndex] = FitAgainstAlphaRad(AlphasArray, Cms).SlopePerRad;
		ModelCpPercentMac[MIndex] = 50.0 - 100.0 * ModelCmAlpha[MIndex] / ModelCLAlpha[MIndex];
		ModelMarginPercentMac[MIndex] = -100.0 * ModelCmAlpha[MIndex] / ModelCLAlpha[MIndex];
		AddInfo(FString::Printf(
			TEXT("AGARDB wing-body M=%.2f | model CL_alpha=%.3f/rad (ref %.3f, ratio %.3f) | model Cm_alpha=%+.3f/rad (ref %+.3f) | model xcp=%.1f%% MAC (ref %.1f%%), margin %+.1f%% MAC = %+.3f D (ref %+.1f%% MAC = %+.3f D)"),
			Machs[MIndex], ModelCLAlpha[MIndex], RefCLAlpha[MIndex], ModelCLAlpha[MIndex] / RefCLAlpha[MIndex],
			ModelCmAlpha[MIndex], RefCmAlpha[MIndex], ModelCpPercentMac[MIndex], RefCpPercentMac[MIndex],
			ModelMarginPercentMac[MIndex], ModelMarginPercentMac[MIndex] / 100.0 * G.MacM / G.D,
			RefMarginPercentMac[MIndex], RefMarginPercentMac[MIndex] / 100.0 * G.MacM / G.D));
	}

	// Lift: small-alpha slope, 2 deg and 12 deg levels, and linearity over the table range.
	for (int32 MIndex = 0; MIndex < 3; ++MIndex)
	{
		TestTrue(*FString::Printf(TEXT("AGARD-B lift M=%.2f: CL at 2 deg is within 12%% of the reference (reference CL(2 deg) sits below its linear fit)"), Machs[MIndex]),
			ModelCLAt2[MIndex] / RefCLAt2[MIndex] > 0.88 && ModelCLAt2[MIndex] / RefCLAt2[MIndex] < 1.12);
		TestTrue(*FString::Printf(TEXT("AGARD-B lift M=%.2f: CL at 12 deg is within 8%% of the reference"), Machs[MIndex]),
			ModelCLAt12[MIndex] / RefCLAt12[MIndex] > 0.92 && ModelCLAt12[MIndex] / RefCLAt12[MIndex] < 1.08);
		TestTrue(*FString::Printf(TEXT("AGARD-B lift M=%.2f: model CL(12 deg)/(6*CL(2 deg)) is 0.95-1.06 (linear through 12 deg) and within 0.12 of the reference"), Machs[MIndex]),
			(ModelCLAt12[MIndex] / (6.0 * ModelCLAt2[MIndex])) > 0.95 && (ModelCLAt12[MIndex] / (6.0 * ModelCLAt2[MIndex])) < 1.06
			&& FMath::Abs(ModelCLAt12[MIndex] / (6.0 * ModelCLAt2[MIndex]) - RefCLAt12[MIndex] / (6.0 * RefCLAt2[MIndex])) < 0.12
			&& (RefCLAt12[MIndex] / (6.0 * RefCLAt2[MIndex])) > 0.96);
	}
	TestTrue(TEXT("AGARD-B lift: linear-fit CL_alpha over -2..12 deg is within 8% of the reference at all three Mach numbers"),
		ModelCLAlpha[0] / RefCLAlpha[0] > 0.95 && ModelCLAlpha[0] / RefCLAlpha[0] < 1.08
		&& ModelCLAlpha[1] / RefCLAlpha[1] > 0.95 && ModelCLAlpha[1] / RefCLAlpha[1] < 1.08
		&& ModelCLAlpha[2] / RefCLAlpha[2] > 0.95 && ModelCLAlpha[2] / RefCLAlpha[2] < 1.08);

	// Pitching moment / CP: wing lift acts at the part origin (43.75% MAC for the exposed
	// root-chord box) plus the transonic aft CP shift along the chord; forward body normal
	// force and nose drag moment pull the CP forward. After the drag update the
	// M0.77-1.17 CP, Cm_alpha and 50% MAC margins sit within 2% MAC / 0.05 D.
	for (int32 MIndex = 0; MIndex < 3; ++MIndex)
	{
		TestTrue(*FString::Printf(TEXT("AGARD-B moment M=%.2f: model CP sits within 2.5%% MAC of the reference CP"), Machs[MIndex]),
			FMath::Abs(RefCpPercentMac[MIndex] - ModelCpPercentMac[MIndex]) < 2.5);
	}
	TestTrue(TEXT("AGARD-B moment: model CP 34.7/42.0/40.1% MAC vs reference 32.8/41.1/41.0% MAC"),
		FMath::IsNearlyEqual(ModelCpPercentMac[0], 34.7, 0.6) && FMath::IsNearlyEqual(ModelCpPercentMac[1], 42.0, 0.6)
		&& FMath::IsNearlyEqual(ModelCpPercentMac[2], 40.1, 0.6)
		&& FMath::IsNearlyEqual(RefCpPercentMac[0], 32.8, 0.5) && FMath::IsNearlyEqual(RefCpPercentMac[1], 41.1, 0.5));
	TestTrue(TEXT("AGARD-B moment: model Cm_alpha +0.47/+0.27/+0.31 per rad is 0.85-1.25x the reference"),
		FMath::IsNearlyEqual(ModelCmAlpha[0], 0.473, 0.03) && FMath::IsNearlyEqual(ModelCmAlpha[1], 0.274, 0.03)
		&& FMath::IsNearlyEqual(ModelCmAlpha[2], 0.309, 0.03)
		&& ModelCmAlpha[0] / RefCmAlpha[0] > 0.85 && ModelCmAlpha[0] / RefCmAlpha[0] < 1.00
		&& ModelCmAlpha[1] / RefCmAlpha[1] > 0.85 && ModelCmAlpha[1] / RefCmAlpha[1] < 1.00
		&& ModelCmAlpha[2] / RefCmAlpha[2] > 1.05 && ModelCmAlpha[2] / RefCmAlpha[2] < 1.25);
	TestTrue(TEXT("AGARD-B moment: model Cm at 12 deg is within 0.02 of the reference at all three Machs (0.101/0.061/0.069 vs 0.113/0.067/0.058)"),
		FMath::Abs(ModelCmAt12[0] - RefCmAt12[0]) < 0.02 && FMath::Abs(ModelCmAt12[1] - RefCmAt12[1]) < 0.02
		&& FMath::Abs(ModelCmAt12[2] - RefCmAt12[2]) < 0.02 && RefCmAt12[0] > 0.11 && RefCmAt12[1] > 0.06);
	TestTrue(TEXT("AGARD-B moment: static margin about 50% MAC is -0.354/-0.184/-0.228 D vs reference -0.397/-0.206/-0.207 D (within 0.05 D)"),
		FMath::IsNearlyEqual(ModelMarginPercentMac[0] / 100.0 * G.MacM, -0.354, 0.03)
		&& FMath::IsNearlyEqual(ModelMarginPercentMac[1] / 100.0 * G.MacM, -0.184, 0.03)
		&& FMath::IsNearlyEqual(ModelMarginPercentMac[2] / 100.0 * G.MacM, -0.228, 0.03)
		&& FMath::IsNearlyEqual(RefMarginPercentMac[0] / 100.0 * G.MacM, -0.397, 0.01)
		&& FMath::IsNearlyEqual(RefMarginPercentMac[1] / 100.0 * G.MacM, -0.206, 0.01)
		&& FMath::Abs(ModelMarginPercentMac[2] / 100.0 * G.MacM - RefMarginPercentMac[2] / 100.0 * G.MacM) < 0.05);

	// C. Isolated WingForce lift slope at small incidence vs the analytic formula and the
	// reference wing-body CL_alpha. The wings-only probe uses +/-0.5 deg where the stall
	// factor 2U/(1+U^12) is within 0.1% of its tangent value.
	for (int32 MIndex = 0; MIndex < 3; ++MIndex)
	{
		const double Mach = Machs[MIndex];
		const FAgardBProbe WingPlus = ProbeAgardB(WingParts, G, Mach, 0.5, true);
		const FAgardBProbe WingMinus = ProbeAgardB(WingParts, G, Mach, -0.5, true);
		const double WingSlope = (WingPlus.CL - WingMinus.CL) / (2.0 * FMath::Sin(FMath::DegreesToRadians(0.5)));
		const double LiftScale = (2.0 * G.AspectRatio() / (G.AspectRatio() + 2.0)) / FMath::Sqrt(1.0 + 0.18 * Mach * Mach)
			* (1.0 + 0.15 * FMath::Exp(-FMath::Square((Mach - 1.02) / 0.16)));
		const double ExpectedSlope = AgardBLiftCoeff * LiftScale * (2.0 / 0.285);
		const FAgardBProbe FullPlus = ProbeAgardB(Parts, G, Mach, 0.5);
		const FAgardBProbe FullMinus = ProbeAgardB(Parts, G, Mach, -0.5);
		const double FullInitialSlope = (FullPlus.CL - FullMinus.CL) / (2.0 * FMath::Sin(FMath::DegreesToRadians(0.5)));
		ModelInitialCLAlpha[MIndex] = FullInitialSlope;
		AddInfo(FString::Printf(
			TEXT("AGARDB WingForce M=%.2f | wing-only CL_alpha=%.3f/rad (analytic %.3f, diff %.1f%%) | full model initial CL_alpha=%.3f/rad vs reference fit %.3f/rad (ratio %.3f)"),
			Mach, WingSlope, ExpectedSlope, 100.0 * (WingSlope / ExpectedSlope - 1.0), FullInitialSlope,
			RefCLAlpha[MIndex], FullInitialSlope / RefCLAlpha[MIndex]));
		TestTrue(*FString::Printf(TEXT("WingForce M=%.2f: wing-only lift slope matches LiftCoeff * LiftScale * 7.018/rad within 1%%"), Mach),
			FMath::IsNearlyEqual(WingSlope, ExpectedSlope, 0.01 * ExpectedSlope));
	}
	TestTrue(TEXT("AGARD-B lift: full initial lift slope matches the reference fit within 3% at all three Mach numbers"),
		ModelInitialCLAlpha[0] / RefCLAlpha[0] > 0.97 && ModelInitialCLAlpha[0] / RefCLAlpha[0] < 1.03
		&& ModelInitialCLAlpha[1] / RefCLAlpha[1] > 0.97 && ModelInitialCLAlpha[1] / RefCLAlpha[1] < 1.03
		&& ModelInitialCLAlpha[2] / RefCLAlpha[2] > 0.97 && ModelInitialCLAlpha[2] / RefCLAlpha[2] < 1.03);
	TestTrue(TEXT("AGARD-B lift: WingForce transonic lift-slope hump reproduces the reference CL_alpha peak at M1.00"),
		RefCLAlpha[1] > RefCLAlpha[0] && RefCLAlpha[1] > RefCLAlpha[2]
		&& ModelInitialCLAlpha[1] > ModelInitialCLAlpha[0] && ModelInitialCLAlpha[1] > ModelInitialCLAlpha[2]);

	return true;
}

// NACA TN 3300 (Bromm 1954) supersonic AGARD-B reference: CL_alpha decay,
// drag-due-to-lift factor K = dCD/dCL^2, lift-dependent drag polar and
// zero-lift forebody drag at M 1.62 / 1.94 / 2.41. The production WingForce
// must use the supersonic lift-slope decay and Ackeret-derived drag floor
// without disturbing the transonic M0.77-1.20 calibration above.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAeroAgardBSupersonicTest, "CosmFoundry.AeroValidation.AgardBSupersonic",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmAeroAgardBSupersonicTest::RunTest(const FString&)
{
	TArray<TArray<FString>> Rows;
	if (!TestTrue(TEXT("AGARD-B supersonic TN 3300 reference CSV loads"),
		LoadRefCsv(TEXT("agardb_supersonic_tn3300_1954.csv"), Rows)))
	{
		return false;
	}
	if (!TestEqual(TEXT("AGARD-B supersonic table has 3 Mach rows (1.62 / 1.94 / 2.41)"), Rows.Num(), 3))
	{
		return false;
	}
	struct FSupRef { double Mach = 0.0, CLa = 0.0, CD0 = 0.0, K = 0.0, LDMax = 0.0, Xcp = 0.0; };
	TArray<FSupRef> Refs;
	for (const TArray<FString>& C : Rows)
	{
		if (C.Num() < 7) { continue; }
		FSupRef R;
		R.Mach = FCString::Atod(*C[0]);
		R.CLa = FCString::Atod(*C[1]);
		R.CD0 = FCString::Atod(*C[3]);
		R.K = FCString::Atod(*C[4]);
		R.LDMax = FCString::Atod(*C[5]);
		R.Xcp = FCString::Atod(*C[6]);
		Refs.Add(R);
	}
	if (!TestEqual(TEXT("AGARD-B supersonic rows parsed"), Refs.Num(), 3)) { return false; }
	TestTrue(TEXT("TN 3300 spot values: M1.62 CLa 2.64, K 0.35, L/Dmax 4.85; M2.41 CLa 1.95, K 0.62, L/Dmax 4.20"),
		FMath::IsNearlyEqual(Refs[0].Mach, 1.62, 1.0e-6) && FMath::IsNearlyEqual(Refs[0].CLa, 2.64, 1.0e-9)
		&& FMath::IsNearlyEqual(Refs[0].K, 0.35, 1.0e-9) && FMath::IsNearlyEqual(Refs[0].LDMax, 4.85, 1.0e-9)
		&& FMath::IsNearlyEqual(Refs[2].Mach, 2.41, 1.0e-6) && FMath::IsNearlyEqual(Refs[2].CLa, 1.95, 1.0e-9)
		&& FMath::IsNearlyEqual(Refs[2].K, 0.62, 1.0e-9) && FMath::IsNearlyEqual(Refs[2].LDMax, 4.20, 1.0e-9));

	const FAgardBGeometry G;
	UVesselDefinition* Ship = BuildAgardBModel(G, AgardBLiftCoeff);
	TArray<FCosmAeroPart> Parts;
	CosmVesselAero::BuildParts(*Ship, 0, Parts);
	if (!TestEqual(TEXT("AGARD-B supersonic article builds (cone + cylinder + two half wings)"), Parts.Num(), 4))
	{
		return false;
	}

	double ModelCLa[3] = {0.0, 0.0, 0.0};
	double ModelK[3] = {0.0, 0.0, 0.0};
	double ModelCD0[3] = {0.0, 0.0, 0.0};
	double ModelLDMax[3] = {0.0, 0.0, 0.0};
	double ModelCD12[3] = {0.0, 0.0, 0.0};
	for (int32 I = 0; I < 3; ++I)
	{
		const FSupRef& R = Refs[I];
		// Lift-curve slope from a -2..2 deg least-squares fit (radians).
		TArray<double> Alphas, CLs, CDSquaredX, CDValues;
		const double FitAlphas[] = {-2.0, -1.0, 0.0, 1.0, 2.0};
		for (const double A : FitAlphas)
		{
			const FAgardBProbe P = ProbeAgardB(Parts, G, R.Mach, A);
			Alphas.Add(A);
			CLs.Add(P.CL);
		}
		ModelCLa[I] = FitAgainstAlphaRad(Alphas, CLs).SlopePerRad;

		// Drag polar fit CD = CD0 + K * CL^2 over alpha 0..6 deg (attached flow).
		double Sx = 0.0, Sy = 0.0, Sxx = 0.0, Sxy = 0.0;
		int32 N = 0;
		for (double A = 0.0; A <= 6.0 + 1.0e-9; A += 1.0)
		{
			const FAgardBProbe P = ProbeAgardB(Parts, G, R.Mach, A);
			const double X = P.CL * P.CL;
			Sx += X; Sy += P.CD; Sxx += X * X; Sxy += X * P.CD; ++N;
			if (FMath::IsNearlyEqual(A, 6.0, 1.0e-9))
			{
				ModelCD12[I] = P.CD;
				for (double AScan = 0.0; AScan <= 10.0 + 1.0e-9; AScan += 0.25)
				{
					const FAgardBProbe Q = ProbeAgardB(Parts, G, R.Mach, AScan);
					if (Q.CL > 0.02) { ModelLDMax[I] = FMath::Max(ModelLDMax[I], Q.CL / FMath::Max(Q.CD, 1.0e-9)); }
				}
			}
		}
		const double Den = N * Sxx - Sx * Sx;
		const double Slope = Den > 1.0e-12 ? (N * Sxy - Sx * Sy) / Den : 0.0;
		const double Intercept = (Sy - Slope * Sx) / FMath::Max(N, 1);
		ModelK[I] = Slope;
		ModelCD0[I] = Intercept;
		AddInfo(FString::Printf(
			TEXT("AGARDB supersonic M=%.2f | CLa model %.3f vs ref %.3f (%.3fx) | K model %.3f vs ref %.3f (%.3fx) | CD0 model %.4f vs ref %.4f | L/Dmax model %.2f vs ref %.2f | CD(6deg) %.4f"),
			R.Mach, ModelCLa[I], R.CLa, ModelCLa[I] / R.CLa, ModelK[I], R.K, ModelK[I] / R.K,
			ModelCD0[I], R.CD0, ModelLDMax[I], R.LDMax, ModelCD12[I]));
		TestTrue(*FString::Printf(TEXT("AGARD-B supersonic M=%.2f: CL_alpha within 10%% of TN 3300 (%.3f vs %.3f)"),
			R.Mach, ModelCLa[I], R.CLa),
			ModelCLa[I] / R.CLa > 0.90 && ModelCLa[I] / R.CLa < 1.10);
		TestTrue(*FString::Printf(TEXT("AGARD-B supersonic M=%.2f: drag-due-to-lift K within 18%% of TN 3300 (%.3f vs %.3f)"),
			R.Mach, ModelK[I], R.K),
			ModelK[I] / R.K > 0.82 && ModelK[I] / R.K < 1.18);
		TestTrue(*FString::Printf(TEXT("AGARD-B supersonic M=%.2f: zero-lift forebody CD within 35%% of TN 3300 (%.4f vs %.4f)"),
			R.Mach, ModelCD0[I], R.CD0),
			ModelCD0[I] / R.CD0 > 0.65 && ModelCD0[I] / R.CD0 < 1.35);
		TestTrue(*FString::Printf(TEXT("AGARD-B supersonic M=%.2f: best L/D within 30%% of TN 3300 (%.2f vs %.2f)"),
			R.Mach, ModelLDMax[I], R.LDMax),
			ModelLDMax[I] / R.LDMax > 0.70 && ModelLDMax[I] / R.LDMax < 1.30);
	}
	// Lift-slope decay from M1.62 to M2.41 and lift-drag growth are the key
	// supersonic physics: TN 3300 gives 1.95/2.64 = 0.739 and 0.62/0.35 = 1.77.
	TestTrue(FString::Printf(TEXT("AGARD-B supersonic CL_alpha decays 1.62->2.41 by factor %.3f (ref 0.739)"),
		ModelCLa[2] / ModelCLa[0]),
		ModelCLa[2] / ModelCLa[0] > 0.70 && ModelCLa[2] / ModelCLa[0] < 0.78);
	TestTrue(FString::Printf(TEXT("AGARD-B supersonic K grows 1.62->2.41 by factor %.3f (ref 1.77)"),
		ModelK[2] / ModelK[0]),
		ModelK[2] / ModelK[0] > 1.50 && ModelK[2] / ModelK[0] < 2.00 && ModelK[2] > ModelK[1] && ModelK[1] > ModelK[0]);
	return true;
}

// Static-margin Preview validation on both reference articles: internal consistency with an
// independent replica of the 2 deg probe, snapshot of the current margin/COM, and the gap
// against the reference-implied CP and static margin about the same centre of mass.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAeroStaticMarginPreviewTest, "CosmFoundry.AeroValidation.StaticMarginPreview",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmAeroStaticMarginPreviewTest::RunTest(const FString&)
{
	// ---------------- HB-2 ----------------
	const FHB2Geometry HG;
	UVesselDefinition* HShip = BuildHB2Model(HG);
	TArray<FCosmAeroPart> HParts;
	CosmVesselAero::BuildParts(*HShip, 0, HParts);
	const FCosmStaticStability HStab = CosmVesselAero::Preview(*HShip);
	const double HExpectedComZ = (14.0 * HG.FlareCenterZM() + 56.0 * HG.CylinderCenterZM() + 30.0 * HG.ConeCenterZM()) / 100.0;
	const double HNormalXcp = ProbeHB2(HParts, HG, 1.0).XcpOverLength;
	const double HPreviewXcp = (HG.LengthM - HStab.PressureM.Z) / HG.LengthM;
	const double HPitchOffset = PreviewAxisOffsetM(HParts, HStab.CenterM, FVector::ForwardVector);
	const double HYawOffset = PreviewAxisOffsetM(HParts, HStab.CenterM, FVector::RightVector);
	AddInfo(FString::Printf(
		TEXT("HB2 Preview validation: COMz=%.4f (formula %.4f) margin=%.4f D CPz=%.4f (xcp/l=%.4f) pitch/yaw offset %.4f/%.4f | normal-force CP xcp/l at M1.0 %.4f"),
		HStab.CenterM.Z, HExpectedComZ, HStab.Margin, HStab.PressureM.Z, HPreviewXcp, HPitchOffset, HYawOffset, HNormalXcp));
	TestTrue(TEXT("HB2 Preview: COM, CP and margin match the mass distribution and internal relation Margin = (COM - CP)/D"),
		HStab.bRocket && HStab.bHasPressure
		&& FMath::IsNearlyEqual(HStab.CenterM.Z, HExpectedComZ, 1.0e-9)
		&& FMath::IsNearlyEqual(HStab.PressureM.Z - HStab.CenterM.Z, HPitchOffset, 1.0e-6)
		&& FMath::IsNearlyEqual(HStab.Margin, (HStab.CenterM.Z - HStab.PressureM.Z) / HStab.DiameterM, 1.0e-9)
		&& FMath::IsNearlyEqual(HPitchOffset, HYawOffset, 1.0e-9));
	TestTrue(TEXT("HB2 Preview: margin 0.419 D, COM z 2.976D, CP z 2.305D (xcp/l 0.5295)"),
		FMath::IsNearlyEqual(HStab.Margin, 0.419, 0.01) && FMath::IsNearlyEqual(HStab.CenterM.Z, 2.976, 0.002)
		&& FMath::IsNearlyEqual(HStab.PressureM.Z, 2.305, 0.01) && FMath::IsNearlyEqual(HPreviewXcp, 0.5295, 0.005));
	// Preview removes the drag-vector rotation from the lift slope, but the moment
	// difference still includes the physical moment of the tilted drag along the body.
	// After the axial/base-drag update this leaves a +0.050L aft shift of the effective
	// CP relative to the pure normal-force CP, keeping both inside the AEDC range.
	TestTrue(TEXT("HB2 Preview: drag-moment blend shifts the effective CP +0.050L aft of the pure normal-force CP"),
		(HPreviewXcp - HNormalXcp) > 0.035 && (HPreviewXcp - HNormalXcp) < 0.065);
	TestTrue(TEXT("HB2 Preview: normal-force CP 0.479 and Preview CP 0.5295 both fall inside the AEDC xcp/l range 0.469-0.560"),
		HNormalXcp > 0.469 && HNormalXcp < 0.560 && HPreviewXcp > 0.469 && HPreviewXcp < 0.560);

	// ---------------- AGARD-B ----------------
	const FAgardBGeometry G;
	UVesselDefinition* AShip = BuildAgardBModel(G, AgardBLiftCoeff);
	TArray<FCosmAeroPart> AParts;
	CosmVesselAero::BuildParts(*AShip, 0, AParts);
	const FCosmStaticStability AStab = CosmVesselAero::Preview(*AShip);
	// Masses: nose 5 kg at z=7D, body 55 kg at z=2.75D, two wings 20 kg each at their origin.
	const double AExpectedComZ = (5.0 * (G.BodyLengthM - 0.5 * G.NoseLengthM) + 55.0 * 0.5 * G.CylinderLengthM
		+ 40.0 * G.WingOriginZM) / 100.0;
	const double AExpectedComX = G.BodyLengthM - AExpectedComZ;
	const double AComPercentMac = 100.0 * (AExpectedComX - G.MacLeadingFromNoseM) / G.MacM;
	const double APitchOffset = PreviewAxisOffsetM(AParts, AStab.CenterM, FVector::ForwardVector);
	const double AYawOffset = PreviewAxisOffsetM(AParts, AStab.CenterM, FVector::RightVector);
	const double APitchMargin = -APitchOffset / AStab.DiameterM;
	const double AYawMargin = -AYawOffset / AStab.DiameterM;
	const double APitchCpZ = AStab.CenterM.Z + APitchOffset;
	const double APitchXcp = G.BodyLengthM - APitchCpZ;
	const double APitchCpPercentMac = 100.0 * (APitchXcp - G.MacLeadingFromNoseM) / G.MacM;
	const double ASelectedOffset = AYawMargin < APitchMargin ? AYawOffset : APitchOffset;
	const double AMinMargin = FMath::Min(APitchMargin, AYawMargin);
	const double APreviewXcp = G.BodyLengthM - AStab.PressureM.Z;
	const double APreviewCpPercentMac = 100.0 * (APreviewXcp - G.MacLeadingFromNoseM) / G.MacM;
	// Reference CP (% MAC) at M 0.77/1.00/1.17 from the transonic table (see AgardBTransonic).
	const double RefCpPercent[3] = {32.8, 41.1, 41.0};
	double RefMarginD[3] = {0.0, 0.0, 0.0};
	for (int32 I = 0; I < 3; ++I)
	{
		RefMarginD[I] = (RefCpPercent[I] - AComPercentMac) / 100.0 * G.MacM / G.D;
	}
	AddInfo(FString::Printf(
		TEXT("AGARDB Preview validation: COMz=%.4f (formula %.4f, x=%.4fD = %.2f%% MAC) | pitch axis: CP z=%.4f (x=%.4fD = %.2f%% MAC), offset %+.4f D, margin %+.4f D | yaw axis: offset %+.4f D, margin %+.4f D | Preview margin=%+.4f D CPz=%.4f (x=%.4fD = %.2f%% MAC) diameter=%.2f"),
		AStab.CenterM.Z, AExpectedComZ, AExpectedComX, AComPercentMac,
		APitchCpZ, APitchXcp, APitchCpPercentMac, APitchOffset, APitchMargin,
		AYawOffset, AYawMargin, AStab.Margin, AStab.PressureM.Z, APreviewXcp, APreviewCpPercentMac, AStab.DiameterM));
	AddInfo(FString::Printf(
		TEXT("AGARDB Preview vs reference: pitch-axis model xcp=%.2f%% MAC (margin about COM %+.4f D) | reference xcp %.1f/%.1f/%.1f%% MAC at M 0.77/1.00/1.17 -> reference-implied margin about this COM %+.3f/%+.3f/%+.3f D"),
		APitchCpPercentMac, APitchMargin, RefCpPercent[0], RefCpPercent[1], RefCpPercent[2],
		RefMarginD[0], RefMarginD[1], RefMarginD[2]));
	TestTrue(TEXT("AGARD-B Preview: winged body is not a rocket, pressure point found, diameter 1.0D"),
		!AStab.bRocket && AStab.bHasPressure && FMath::IsNearlyEqual(AStab.DiameterM, 1.0, 1.0e-9));
	TestTrue(TEXT("AGARD-B Preview: COM matches the mass distribution; Margin is the lower of pitch and yaw axes and matches its replica"),
		FMath::IsNearlyEqual(AStab.CenterM.Z, AExpectedComZ, 1.0e-9)
		&& FMath::IsNearlyEqual(AStab.PressureM.Z - AStab.CenterM.Z, ASelectedOffset, 1.0e-6)
		&& FMath::IsNearlyEqual(AStab.Margin, AMinMargin, 1.0e-9)
		&& FMath::IsNearlyEqual(AStab.Margin, (AStab.CenterM.Z - AStab.PressureM.Z) / AStab.DiameterM, 1.0e-9));
	// Pitch axis (Axis = ForwardVector X): wing lift at the part origin (43.75% MAC)
	// dominates the slope; the forward nose normal force and drag moment move the CP to
	// 35.79% MAC, giving a small positive margin of +0.058D about the 33.27% MAC COM.
	// Yaw axis (Axis = RightVector Y): WingForce produces almost no side force for flow
	// along the span and there is no vertical fin, so the nose side force leaves the
	// article directionally unstable by ~3.57D. Preview reports the lower (yaw) margin,
	// which dominates the single scalar even though the wind-tunnel Cm table is a
	// pitch-plane quantity.
	TestTrue(TEXT("AGARD-B Preview: pitch-axis CP ~35.8% MAC with margin ~+0.058 D; yaw-axis margin ~-3.57 D is the value Preview returns"),
		FMath::IsNearlyEqual(APitchCpPercentMac, 35.8, 0.5) && APitchMargin > 0.02 && APitchMargin < 0.08
		&& AYawMargin < -3.4 && AYawMargin > -3.8
		&& FMath::IsNearlyEqual(AStab.Margin, AYawMargin, 1.0e-9) && AStab.Margin < APitchMargin - 3.0);
	TestTrue(TEXT("AGARD-B Preview: pitch-axis CP within 3.5% MAC at M0.77 and within 8% MAC at M1.00/1.17 of the transonic reference CP"),
		FMath::Abs(RefCpPercent[0] - APitchCpPercentMac) < 3.5
		&& FMath::Abs(RefCpPercent[1] - APitchCpPercentMac) < 8.0
		&& FMath::Abs(RefCpPercent[2] - APitchCpPercentMac) < 8.0);
	TestTrue(TEXT("AGARD-B Preview: pitch-axis margin +0.058 D lies within 0.07 D (M0.77) and 0.13 D (M1.00/1.17) of the reference-implied margin about this COM (-0.011/+0.181/+0.178 D)"),
		RefMarginD[0] > -0.05 && RefMarginD[0] < 0.05 && RefMarginD[1] > 0.12 && RefMarginD[2] > 0.12
		&& FMath::Abs(APitchMargin - RefMarginD[0]) < 0.07
		&& FMath::Abs(APitchMargin - RefMarginD[1]) < 0.13
		&& FMath::Abs(APitchMargin - RefMarginD[2]) < 0.13);
	return true;
}

#endif
