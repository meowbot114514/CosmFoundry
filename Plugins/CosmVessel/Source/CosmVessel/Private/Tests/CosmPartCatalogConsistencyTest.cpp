// Catalog-wide audit: every stock part must keep its rigid-body, visual and
// aerodynamic descriptions consistent with each other. The test builds each
// catalog part through the production catalog and BuildParts, checks the
// frozen physics conventions (box proxy / solid-box inertia except solid
// frusta), and probes the production solver to prove which drag law each part
// actually uses (sharp cone lookup, frustum flare shoulder, engine/parachute
// body Cd, sphere/cube published tables, wing lift, heat-shield reverse).

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include "CosmVesselAero.h"
#include "CosmVesselPartCatalog.h"
#include "CosmVesselTypes.h"

namespace
{
	struct FCatalogAuditRow
	{
		FName Id;
		ECosmPartShape Shape = ECosmPartShape::Cylinder;
		FString Branch;
	};

	bool LoadAuditCsv(const TCHAR* FileName, TArray<TArray<FString>>& OutRows)
	{
		FString Text;
		const FString Path = FPaths::Combine(FPaths::ProjectDir(), TEXT("Tools/AeroReferenceData"), FileName);
		if (!FFileHelper::LoadFileToString(Text, *Path)) { return false; }
		TArray<FString> Lines;
		Text.ParseIntoArrayLines(Lines, false);
		for (FString Line : Lines)
		{
			Line.TrimStartAndEndInline();
			if (Line.IsEmpty() || Line.StartsWith(TEXT("#"))) { continue; }
			TArray<FString> Cols;
			Line.ParseIntoArray(Cols, TEXT(","), false);
			for (FString& Col : Cols) { Col.TrimStartAndEndInline(); }
			if (Cols.Num() < 2 || Cols[0].IsEmpty() || !FChar::IsDigit(Cols[0][0])) { continue; }
			OutRows.Add(Cols);
		}
		return OutRows.Num() > 0;
	}

	double InterpPairs(const TArray<FVector2D>& Pts, double X)
	{
		if (Pts.IsEmpty()) { return 0.0; }
		if (X <= Pts[0].X) { return Pts[0].Y; }
		if (X >= Pts.Last().X) { return Pts.Last().Y; }
		for (int32 I = 1; I < Pts.Num(); ++I)
		{
			if (X <= Pts[I].X)
			{
				const double T = (X - Pts[I - 1].X) / (Pts[I].X - Pts[I - 1].X);
				return FMath::Lerp(Pts[I - 1].Y, Pts[I].Y, T);
			}
		}
		return Pts.Last().Y;
	}

	// Mirrors ConeForedragCd() from the CSV rows so the catalog test checks the
	// production dispatch (angle/Mach clamp + bilinear lookup) end to end.
	double ConeTableAt(const TArray<TArray<FString>>& Rows, double HalfAngleDeg, double Mach)
	{
		static const double Angles[8] = {10.0, 13.3, 15.0, 20.0, 25.0, 30.0, 40.0, 50.0};
		const double Angle = FMath::Clamp(HalfAngleDeg, 10.0, 50.0);
		const double M = FMath::Clamp(Mach, 0.0, 5.0);
		auto RowValue = [&](const TArray<FString>& Row) -> double
		{
			if (Angle <= Angles[0]) { return FCString::Atod(*Row[1]); }
			for (int32 I = 1; I < 8; ++I)
			{
				if (Angle <= Angles[I])
				{
					const double A = FCString::Atod(*Row[I]);
					const double B = FCString::Atod(*Row[I + 1]);
					return FMath::Lerp(A, B, (Angle - Angles[I - 1]) / (Angles[I] - Angles[I - 1]));
				}
			}
			return FCString::Atod(*Row[8]);
		};
		if (M <= FCString::Atod(*Rows[0][0])) { return RowValue(Rows[0]); }
		for (int32 I = 1; I < Rows.Num(); ++I)
		{
			const double M0 = FCString::Atod(*Rows[I - 1][0]);
			const double M1 = FCString::Atod(*Rows[I][0]);
			if (M <= M1)
			{
				return FMath::Lerp(RowValue(Rows[I - 1]), RowValue(Rows[I]), (M - M0) / (M1 - M0));
			}
		}
		return RowValue(Rows.Last());
	}

	double MachCdAt(double Mach)
	{
		const double Peak = FMath::Exp(-FMath::Square((Mach - 1.15) / 0.35));
		const double High = 0.35 * FMath::Clamp((Mach - 2.0) / 3.0, 0.0, 1.0);
		return 1.0 + 0.95 * Peak + High;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmCatalogConsistencyTest, "CosmFoundry.Part.CatalogConsistency",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmCatalogConsistencyTest::RunTest(const FString&)
{
	TArray<TArray<FString>> ConeRows, SphereRows, CubeRows, CubeM5Rows;
	if (!TestTrue(TEXT("Cone/Sphere/Cube reference CSVs load"),
		LoadAuditCsv(TEXT("cone_foredrag_tn_d3088_fig13.csv"), ConeRows)
		&& LoadAuditCsv(TEXT("sphere_highre_0.3_6.csv"), SphereRows)
		&& LoadAuditCsv(TEXT("cube_supersonic_iop_2020.csv"), CubeRows)
		&& LoadAuditCsv(TEXT("cube_m5_rees_2021.csv"), CubeM5Rows)))
	{
		return false;
	}
	TArray<FVector2D> SpherePts, CubePts;
	for (const TArray<FString>& C : SphereRows)
	{
		const double Mach = FCString::Atod(*C[0]);
		if (Mach <= 2.0001 && C[2].Contains(TEXT("TN D-5600"))) { continue; } // duplicate M1.9 comparison point
		SpherePts.Add(FVector2D(Mach, FCString::Atod(*C[1])));
	}
	SpherePts.Sort([](const FVector2D& A, const FVector2D& B) { return A.X < B.X; });
	CubePts.Add(FVector2D(0.30, 1.16));
	for (const TArray<FString>& C : CubeRows) { CubePts.Add(FVector2D(FCString::Atod(*C[0]), FCString::Atod(*C[2]))); }
	CubePts.Add(FVector2D(5.00, 1.62));
	CubePts.Sort([](const FVector2D& A, const FVector2D& B) { return A.X < B.X; });

	auto Probe = [](const TArray<FCosmAeroPart>& Parts, double Mach, const FVector& Dir)
	{
		FCosmAeroFlow Flow;
		Flow.DensityKgM3 = 1.225;
		Flow.SoundSpeedMps = 340.0;
		Flow.VelocityMps = Dir.GetSafeNormal() * (Mach * Flow.SoundSpeedMps);
		return CosmVesselAero::SolveParts(Parts, Flow);
	};

	UObject* Outer = GetTransientPackage();
	TMap<FString, int32> BranchCounts;
	TArray<FString> NonAxisymmetricRound;
	int32 TotalParts = 0;
	for (const FName PartId : CosmPartCatalog::GetPartIds())
	{
		const FString Id = PartId.ToString();
		UPartDefinition* Part = CosmPartCatalog::CreatePart(Outer, PartId);
		if (!TestNotNull(*FString::Printf(TEXT("%s: catalog creates part"), *Id), Part))
		{
			return false;
		}
		++TotalParts;
		const FCosmPartPhysicsSpec& Phys = Part->Physics;
		const ECosmPartShape Shape = Phys.AeroShape;
		const bool bEngine = Part->HasEngine();
		const bool bFrustum = Phys.IsFrustum();

		// ---------- shared metadata / rigid-body conventions ----------
		const FVector SizeM = Phys.SizeM;
		const bool bMeta = Phys.DryMassKg > 0.0 && SizeM.X > 0.0 && SizeM.Y > 0.0 && SizeM.Z > 0.0
			&& Part->Visual.MeshScaleM.Equals(SizeM) && Part->Visual.Shape == Shape
			&& Part->AttachNodes.Num() >= 2 && Part->bConfigMigrated;
		if (!TestTrue(*FString::Printf(TEXT("%s: mass, size, visual scale/shape and attach nodes are aligned"), *Id), bMeta))
		{
			return false;
		}
		const FCosmAttachNode& Top = Part->AttachNodes[0];
		const FCosmAttachNode& Bottom = Part->AttachNodes[1];
		if (!TestTrue(*FString::Printf(TEXT("%s: top/bottom attach nodes sit at +-half height along Z"), *Id),
			Top.RelativePosM.Equals(FVector(0.0, 0.0, SizeM.Z * 0.5)) && Top.Direction.Equals(FVector::UpVector)
			&& Bottom.RelativePosM.Equals(FVector(0.0, 0.0, -SizeM.Z * 0.5)) && Bottom.Direction.Equals(-FVector::UpVector)))
		{
			return false;
		}
		const FVector BoxInertia = FVector(
			Phys.DryMassKg * (SizeM.Y * SizeM.Y + SizeM.Z * SizeM.Z) / 12.0,
			Phys.DryMassKg * (SizeM.X * SizeM.X + SizeM.Z * SizeM.Z) / 12.0,
			Phys.DryMassKg * (SizeM.X * SizeM.X + SizeM.Y * SizeM.Y) / 12.0);
		if (bFrustum)
		{
			if (!TestTrue(*FString::Printf(TEXT("%s: frustum COM shifts to the wide (-Z) end and inertia is axisymmetric positive"), *Id),
				Phys.TopDiameterM > 0.0 && Phys.TopDiameterM < SizeM.X && Phys.CenterOfMassM.Z < 0.0
				&& FMath::IsNearlyEqual(Phys.CenterOfMassM.X, 0.0) && FMath::IsNearlyEqual(Phys.CenterOfMassM.Y, 0.0)
				&& Top.DiameterM == Phys.TopDiameterM && Bottom.DiameterM == SizeM.X
				&& FMath::IsNearlyEqual(Phys.InertiaDiagKgM2.X, Phys.InertiaDiagKgM2.Y)
				&& Phys.InertiaDiagKgM2.X > 0.0 && Phys.InertiaDiagKgM2.Z > 0.0))
			{
				return false;
			}
		}
		else if (!TestTrue(*FString::Printf(TEXT("%s: box-proxy part keeps COM at origin and the solid-box inertia convention"), *Id),
			Phys.CenterOfMassM.IsZero() && Phys.GetInertiaDiagKgM2().Equals(BoxInertia, 1.0e-6 * FMath::Max(1.0, BoxInertia.GetMax()))))
		{
			return false;
		}

		// ---------- BuildParts dispatch ----------
		UVesselDefinition* Ship = NewObject<UVesselDefinition>();
		FCosmVesselPartInstance& Instance = Ship->Parts.AddDefaulted_GetRef();
		Instance.Part = Part;
		Instance.Stage = 0;
		Instance.RelTransform = FTransform::Identity;
		TArray<FCosmAeroPart> Built;
		CosmVesselAero::BuildParts(*Ship, 0, Built);
		if (!TestEqual(*FString::Printf(TEXT("%s: BuildParts yields one aero part"), *Id), Built.Num(), 1))
		{
			return false;
		}
		const FCosmAeroPart& P = Built[0];
		const bool bWing = Shape == ECosmPartShape::Wing;
		const bool bWantSharpCone = Shape == ECosmPartShape::Cone && !bEngine && !Part->bParachute && !bFrustum;
		const double ExpectedBaseDragScale = (Shape == ECosmPartShape::Sphere || Shape == ECosmPartShape::Cube || bWing) ? 0.0 : 1.0;
		if (!TestTrue(*FString::Printf(TEXT("%s: aero flags follow geometry (round/cone/sharp-cone/sphere/cube/base-drag)"), *Id),
			P.bRound == (Shape != ECosmPartShape::Wing && Shape != ECosmPartShape::Cube)
			&& P.bCone == (Shape == ECosmPartShape::Cone)
			&& P.bSharpCone == bWantSharpCone
			&& P.bSphereDrag == (Shape == ECosmPartShape::Sphere)
			&& P.bCubeDrag == (Shape == ECosmPartShape::Cube)
			&& P.bHeatShield == Part->bHeatShield
			&& FMath::IsNearlyEqual(P.BaseDragScale, ExpectedBaseDragScale)
			&& P.WingAreaM2 == FMath::Max(Phys.WingAreaM2, 0.0)
			&& (!bWing ? Phys.WingAreaM2 == 0.0 : (Phys.WingAreaM2 > 0.0 && Phys.LiftCoefficient > 0.0))))
		{
			return false;
		}

		// Silhouette areas follow the actual shape, not the bounding rectangle.
		const FVector D = SizeM.ComponentMax(FVector(0.05));
		const double ExpectedAxial = (P.bRound ? UE_DOUBLE_PI * 0.25 : 1.0) * D.X * D.Y;
		double ExpectedSideX = D.Y * D.Z;
		double ExpectedSideY = D.X * D.Z;
		if (bFrustum)
		{
			ExpectedSideX = ExpectedSideY = 0.5 * (D.X + Phys.TopDiameterM) * D.Z;
		}
		else if (Shape == ECosmPartShape::Cone)
		{
			ExpectedSideX = 0.5 * D.Y * D.Z;
			ExpectedSideY = 0.5 * D.X * D.Z;
		}
		else if (Shape == ECosmPartShape::Sphere)
		{
			ExpectedSideX = UE_DOUBLE_PI * 0.25 * D.Y * D.Z;
			ExpectedSideY = UE_DOUBLE_PI * 0.25 * D.X * D.Z;
		}
		if (!TestTrue(*FString::Printf(TEXT("%s: axial and side silhouette areas follow the physics dimensions"), *Id),
			FMath::IsNearlyEqual(P.AxialAreaM2, ExpectedAxial, 1.0e-9)
			&& FMath::IsNearlyEqual(P.SideAreaXM2, ExpectedSideX, 1.0e-9)
			&& FMath::IsNearlyEqual(P.SideAreaYM2, ExpectedSideY, 1.0e-9)))
		{
			return false;
		}
		if (P.bRound && !FMath::IsNearlyEqual(SizeM.X, SizeM.Y, 1.0e-6))
		{
			NonAxisymmetricRound.Add(Id);
		}
		if (bWing)
		{
			const double Alpha = FMath::DegreesToRadians(10.0);
			const FCosmAeroResult R = Probe(Built, 0.77, FVector(FMath::Sin(Alpha), 0.0, FMath::Cos(Alpha)));
			if (!TestTrue(*FString::Printf(TEXT("%s: WingForce produces positive lift at 10 deg"), *Id), R.LiftN > 0.0 && P.BaseDragScale == 0.0))
			{
				return false;
			}
			BranchCounts.FindOrAdd(TEXT("Wing"))++;
			continue;
		}

		// ---------- drag law dispatch at fixed Mach probes ----------
		const double TestMachs[2] = {1.0, 2.0};
		if (bFrustum)
		{
			// Flare shoulder with an upper tank of the narrow (TopDiameter) size:
			// exposure = 1 - (D_top/D_base)^2 and the lookup angle is the flare angle.
			UVesselDefinition* Stack = NewObject<UVesselDefinition>();
			FCosmVesselPartInstance& Lower = Stack->Parts.AddDefaulted_GetRef();
			Lower.Part = Part;
			Lower.Stage = 0;
			Lower.RelTransform = FTransform::Identity;
			UPartDefinition* Upper = NewObject<UPartDefinition>(Stack);
			Upper->Physics.SizeM = FVector(Phys.TopDiameterM, Phys.TopDiameterM, 2.0);
			Upper->Physics.DryMassKg = 10.0;
			Upper->Physics.AeroShape = ECosmPartShape::Cylinder;
			FCosmVesselPartInstance& UpperInst = Stack->Parts.AddDefaulted_GetRef();
			UpperInst.Part = Upper;
			UpperInst.Stage = 0;
			UpperInst.RelTransform = FTransform(FQuat::Identity,
				FVector(0.0, 0.0, (0.5 * SizeM.Z + 1.0) * 100.0), FVector::OneVector);
			TArray<FCosmAeroPart> StackParts;
			CosmVesselAero::BuildParts(*Stack, 0, StackParts);
			if (!TestTrue(*FString::Printf(TEXT("%s: frustum shoulder exposure is the open annulus 1-(Dtop/D)^2"), *Id),
				StackParts.Num() == 2 && FMath::IsNearlyEqual(StackParts[0].Positive.Z, 1.0 - FMath::Square(Phys.TopDiameterM / SizeM.X), 1.0e-6)
				&& FMath::IsNearlyEqual(StackParts[0].SideCd, 0.68, 1.0e-9) && FMath::IsNearlyEqual(StackParts[0].ReverseCd, 0.92, 1.0e-9)))
			{
				return false;
			}
			const double FlareDeg = FMath::RadiansToDegrees(FMath::Atan2(0.5 * (SizeM.X - Phys.TopDiameterM), SizeM.Z));
			for (const double Mach : TestMachs)
			{
				FCosmAeroFlow Flow;
				Flow.DensityKgM3 = 1.225;
				Flow.SoundSpeedMps = 340.0;
				Flow.VelocityMps = FVector(0.0, 0.0, Mach * Flow.SoundSpeedMps);
				TArray<FVector> Forces;
				const FCosmAeroResult R = CosmVesselAero::SolveParts(StackParts, Flow, &Forces);
				const double QA = R.DynamicPressurePa * StackParts[0].AxialAreaM2;
				const double Fore = ((Forces[0] | R.DragDirLocal) - R.BaseDragN) / QA;
				const double Expected = StackParts[0].Positive.Z * ConeTableAt(ConeRows, FlareDeg, Mach);
				if (!TestTrue(*FString::Printf(TEXT("%s: frustum M=%.1f uses flare angle %.1f deg x exposed annulus (%.4f vs %.4f)"), *Id, Mach, FlareDeg, Fore, Expected),
					FMath::IsNearlyEqual(Fore, Expected, 3.0e-3)))
				{
					return false;
				}
			}
			BranchCounts.FindOrAdd(TEXT("Frustum"))++;
			continue;
		}

		auto CheckForebody = [&](double Mach, double Expected, const TCHAR* Label) -> bool
		{
			const FCosmAeroResult R = Probe(Built, Mach, FVector::UpVector);
			const double QA = R.DynamicPressurePa * P.AxialAreaM2;
			const double Fore = (R.DragN - R.BaseDragN) / QA;
			return TestTrue(*FString::Printf(TEXT("%s: %s M=%.2f forebody Cd %.4f (expected %.4f)"), *Id, Label, Mach, Fore, Expected),
				FMath::IsNearlyEqual(Fore, Expected, 3.0e-3));
		};

		if (bEngine)
		{
			if (!CheckForebody(1.15, 0.84 * MachCdAt(1.15), TEXT("engine body Cd (0.84*MachCd)"))
				|| !CheckForebody(2.0, 0.84 * MachCdAt(2.0), TEXT("engine body Cd (0.84*MachCd)")))
			{
				return false;
			}
			BranchCounts.FindOrAdd(TEXT("Engine"))++;
		}
		else if (Part->bParachute)
		{
			if (!CheckForebody(0.8, 0.72 * MachCdAt(0.8), TEXT("stowed parachute body Cd (0.72*MachCd)"))
				|| !CheckForebody(1.15, 0.72 * MachCdAt(1.15), TEXT("stowed parachute body Cd (0.72*MachCd)")))
			{
				return false;
			}
			BranchCounts.FindOrAdd(TEXT("Parachute"))++;
		}
		else if (Part->bHeatShield)
		{
			// Blunt capsule heat-shield-forward drag table (Apollo CM TN D-3890 / Table III).
			const double ShieldMachs[] = {1.1, 2.0, 5.0};
			const double ShieldExpected[] = {1.30, 1.47, 1.46};
			bool bShieldOk = P.bRound && FMath::IsNearlyEqual(P.ReverseCd, 1.28, 1.0e-9) && P.BaseDragScale == 1.0;
			for (int32 I = 0; I < 3; ++I)
			{
				const FCosmAeroResult R = Probe(Built, ShieldMachs[I], -FVector::UpVector);
				const double Cd = R.DragN / (R.DynamicPressurePa * P.AxialAreaM2);
				bShieldOk &= FMath::IsNearlyEqual(Cd, ShieldExpected[I], 3.0e-3);
			}
			if (!TestTrue(*FString::Printf(TEXT("%s: heat-shield reverse uses Apollo CM Cd(M) table (1.30/1.47/1.46 at M1.1/2/5)"), *Id), bShieldOk))
			{
				return false;
			}
			BranchCounts.FindOrAdd(TEXT("HeatShield"))++;
		}
		else if (P.bSharpCone)
		{
			const double HalfAngleDeg = FMath::RadiansToDegrees(FMath::Atan2(0.5 * SizeM.X, SizeM.Z));
			for (const double Mach : TestMachs)
			{
				if (!CheckForebody(Mach, ConeTableAt(ConeRows, HalfAngleDeg, Mach), TEXT("sharp-cone TN D-3088 lookup")))
				{
					return false;
				}
			}
			BranchCounts.FindOrAdd(TEXT("SharpCone"))++;
		}
		else if (P.bSphereDrag)
		{
			for (const double Mach : TestMachs)
			{
				if (!CheckForebody(Mach, InterpPairs(SpherePts, Mach), TEXT("sphere TN D-8120/D-5600 table")))
				{
					return false;
				}
			}
			const double Machs[] = {0.3, 1.15, 5.0};
			for (const double Mach : Machs)
			{
				if (!CheckForebody(Mach, InterpPairs(SpherePts, Mach), TEXT("sphere table"))) { return false; }
			}
			BranchCounts.FindOrAdd(TEXT("SphereTable"))++;
		}
		else if (P.bCubeDrag)
		{
			const double Machs[] = {0.8, 1.15, 2.0, 3.0, 5.0};
			for (const double Mach : Machs)
			{
				if (!CheckForebody(Mach, InterpPairs(CubePts, Mach), TEXT("cube Holmes/IOP/Rees table"))) { return false; }
			}
			BranchCounts.FindOrAdd(TEXT("CubeTable"))++;
		}
		else if (Shape == ECosmPartShape::Cylinder)
		{
			if (!CheckForebody(1.15, 0.72 * MachCdAt(1.15), TEXT("cylinder body Cd (0.72*MachCd)"))
				|| !CheckForebody(2.0, 0.72 * MachCdAt(2.0), TEXT("cylinder body Cd (0.72*MachCd)")))
			{
				return false;
			}
			BranchCounts.FindOrAdd(TEXT("CylinderBody"))++;
		}
		else
		{
			AddError(FString::Printf(TEXT("%s: unclassified catalog part (shape label %d)"), *Id, static_cast<int32>(Shape)));
			return false;
		}
	}

	int32 SumBranches = 0;
	FString Summary;
	for (const TPair<FString, int32>& Pair : BranchCounts)
	{
		SumBranches += Pair.Value;
		Summary += FString::Printf(TEXT("%s=%d "), *Pair.Key, Pair.Value);
	}
	AddInfo(FString::Printf(TEXT("Catalog audit: %d parts -> %s"), TotalParts, *Summary.TrimEnd()));
	AddInfo(FString::Printf(TEXT("Catalog audit: non-axisymmetric round-flagged parts: %s"),
		NonAxisymmetricRound.IsEmpty() ? TEXT("none") : *FString::Join(NonAxisymmetricRound, TEXT(", "))));
	TestEqual(TEXT("Every catalog part falls into exactly one aero branch"), SumBranches, TotalParts);
	TestTrue(TEXT("Catalog still covers 94 parts (update the audit when the roster changes)"), TotalParts == 94);
	TestEqual(TEXT("Only cfp-000048 (landing leg) is a non-axisymmetric round-flagged part"),
		NonAxisymmetricRound.Num(), 1);
	TestTrue(TEXT("The catalog audit found sharp cones, frusta, engines, parachutes, spheres, cubes, cylinders, wings and shields"),
		BranchCounts.Contains(TEXT("SharpCone")) && BranchCounts.Contains(TEXT("Frustum")) && BranchCounts.Contains(TEXT("Engine"))
		&& BranchCounts.Contains(TEXT("Parachute")) && BranchCounts.Contains(TEXT("SphereTable")) && BranchCounts.Contains(TEXT("CubeTable"))
		&& BranchCounts.Contains(TEXT("CylinderBody")) && BranchCounts.Contains(TEXT("Wing")) && BranchCounts.Contains(TEXT("HeatShield")));
	return true;
}

#endif
