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
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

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
		const bool bEllipsoid = Phys.IsEllipsoid();
		const bool bHullShapes = Phys.HasHullShapes();
		const bool bAeroFrustum = Phys.AeroUsesFrustum();

		// ---------- shared metadata / rigid-body conventions ----------
		const FVector SizeM = Phys.SizeM;
		const bool bAircraft = Shape == ECosmPartShape::Aircraft;
		const bool bMeta = Phys.DryMassKg > 0.0 && SizeM.X > 0.0 && SizeM.Y > 0.0 && SizeM.Z > 0.0
			&& Part->Visual.MeshScaleM.Equals(SizeM) && Part->Visual.Shape == Shape
			&& Part->AttachNodes.Num() >= 2 && Part->bConfigMigrated;
		if (!TestTrue(*FString::Printf(TEXT("%s: mass, size, visual scale/shape and attach nodes are aligned"), *Id), bMeta))
		{
			return false;
		}
		if (bAircraft && !TestTrue(*FString::Printf(TEXT("%s: aircraft authors MAC, CG offset and inertia"), *Id),
			Phys.Aircraft.MACM > 0.0 && Phys.Aircraft.ZeroLiftDragAreaM2 > 0.0 && Phys.Aircraft.LiftSlopePerRad > 0.0
			&& Phys.WingAreaM2 > 0.0 && Phys.LiftCoefficient > 0.0 && !Phys.CenterOfMassM.IsZero()
			&& Phys.InertiaDiagKgM2.X > 0.0 && Phys.InertiaDiagKgM2.Y > 0.0 && Phys.InertiaDiagKgM2.Z > 0.0))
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
		if (bFrustum && !bHullShapes)
		{
			// Adapters (aero frustum) and round hull proxies (cylinder/cone/tapered
			// bodies) share the exact frustum COM/inertia convention; a cylinder
			// (TopDiameter == Size) keeps COM at the centre and a taper shifts it
			// towards the wide (-Z) end.
			const bool bTaper = Phys.TopDiameterM < SizeM.X - 1.0e-6;
			if (!TestTrue(*FString::Printf(TEXT("%s: frustum/round hull COM shifts to the wide (-Z) end or stays centred for cylinders, inertia axisymmetric positive"), *Id),
				Phys.TopDiameterM > 0.0 && Phys.TopDiameterM <= SizeM.X + 1.0e-6
				&& (bTaper ? Phys.CenterOfMassM.Z < 0.0 : FMath::Abs(Phys.CenterOfMassM.Z) < 1.0e-9)
				&& FMath::IsNearlyEqual(Phys.CenterOfMassM.X, 0.0) && FMath::IsNearlyEqual(Phys.CenterOfMassM.Y, 0.0)
				&& Top.DiameterM == Phys.TopDiameterM && Bottom.DiameterM == SizeM.X
				&& FMath::IsNearlyEqual(Phys.InertiaDiagKgM2.X, Phys.InertiaDiagKgM2.Y)
				&& Phys.InertiaDiagKgM2.X > 0.0 && Phys.InertiaDiagKgM2.Z > 0.0))
			{
				return false;
			}
		}
		else if (bAircraft)
		{
			// The single-piece aircraft authors its own mass properties about a
			// non-central CG (35% MAC); verify they are finite, positive and
			// distinct from the solid-box fallback.
			if (!TestTrue(*FString::Printf(TEXT("%s: aircraft keeps authored CG/inertia instead of the box fallback"), *Id),
				!Phys.CenterOfMassM.IsZero() && Phys.InertiaDiagKgM2.X > 0.0 && Phys.InertiaDiagKgM2.Y > 0.0
				&& Phys.InertiaDiagKgM2.Z > 0.0 && !Phys.InertiaDiagKgM2.Equals(BoxInertia, 1.0) ))
			{
				return false;
			}
		}
		else if (bEllipsoid)
		{
			// Solid-ellipsoid hull (Sphere parts): COM at origin, I = m/5 * (Rj^2 + Rk^2).
			const FVector EllipsoidInertia = FVector(
				Phys.DryMassKg * (SizeM.Y * SizeM.Y + SizeM.Z * SizeM.Z) / 20.0,
				Phys.DryMassKg * (SizeM.X * SizeM.X + SizeM.Z * SizeM.Z) / 20.0,
				Phys.DryMassKg * (SizeM.X * SizeM.X + SizeM.Y * SizeM.Y) / 20.0);
			if (!TestTrue(*FString::Printf(TEXT("%s: ellipsoid hull keeps COM at origin and the solid-ellipsoid inertia convention"), *Id),
				Phys.CollisionProxy == ECosmCollisionProxy::Sphere
				&& Phys.CenterOfMassM.IsZero()
				&& Phys.GetInertiaDiagKgM2().Equals(EllipsoidInertia, 1.0e-6 * FMath::Max(1.0, EllipsoidInertia.GetMax()))))
			{
				return false;
			}
		}
		else if (bHullShapes)
		{
			if (!TestTrue(*FString::Printf(TEXT("%s: modeled convex hulls are populated with positive volume"), *Id),
				Phys.HullShapes.Num() > 0 && Phys.VolumeM3() > 0.0))
			{
				return false;
			}
			for (const FCosmCollisionHull& Hull : Phys.HullShapes)
			{
				if (!TestTrue(*FString::Printf(TEXT("%s: every collision hull carries vertices and volume"), *Id),
					Hull.VerticesM.Num() >= 4 && Hull.VolumeM3 > 0.0))
				{
					return false;
				}
			}
			// Wing/fin hulls derive COM and inertia from the modeled hull volume.
			if (!TestTrue(*FString::Printf(TEXT("%s: hull-derived COM sits inside the envelope and inertia is not the solid-box fallback"), *Id),
				FMath::Abs(Phys.CenterOfMassM.X) < SizeM.X && FMath::Abs(Phys.CenterOfMassM.Y) < SizeM.Y
				&& FMath::Abs(Phys.CenterOfMassM.Z) < SizeM.Z
				&& Phys.InertiaDiagKgM2.X > 0.0 && Phys.InertiaDiagKgM2.Y > 0.0 && Phys.InertiaDiagKgM2.Z > 0.0
				&& !Phys.GetInertiaDiagKgM2().Equals(BoxInertia, 1.0e-4 * FMath::Max(1.0, BoxInertia.GetMax()))))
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
		const bool bWantSharpCone = Shape == ECosmPartShape::Cone && !bEngine && !Part->bParachute && !bAeroFrustum;
		const double ExpectedBaseDragScale = (Shape == ECosmPartShape::Sphere || Shape == ECosmPartShape::Cube || bWing || bAircraft) ? 0.0 : 1.0;
		if (!TestTrue(*FString::Printf(TEXT("%s: aero flags follow geometry (round/cone/sharp-cone/sphere/cube/base-drag)"), *Id),
			P.bRound == (Shape != ECosmPartShape::Wing && Shape != ECosmPartShape::Cube && !bAircraft)
			&& P.bCone == (Shape == ECosmPartShape::Cone)
			&& P.bSharpCone == bWantSharpCone
			&& P.bSphereDrag == (Shape == ECosmPartShape::Sphere)
			&& P.bCubeDrag == (Shape == ECosmPartShape::Cube)
			&& P.bAircraft == bAircraft
			&& P.bHeatShield == Part->bHeatShield
			&& FMath::IsNearlyEqual(P.BaseDragScale, ExpectedBaseDragScale)
			&& P.WingAreaM2 == FMath::Max(Phys.WingAreaM2, 0.0)
			&& ((!bWing && !bAircraft) ? Phys.WingAreaM2 == 0.0 : (Phys.WingAreaM2 > 0.0 && Phys.LiftCoefficient > 0.0))))
		{
			return false;
		}

		// Silhouette areas follow the modeled mesh overrides when authored, else
		// the actual shape formula (not the bounding rectangle).
		const FVector D = SizeM.ComponentMax(FVector(0.05));
		double ExpectedAxial = (P.bRound ? UE_DOUBLE_PI * 0.25 : 1.0) * D.X * D.Y;
		double ExpectedSideX = D.Y * D.Z;
		double ExpectedSideY = D.X * D.Z;
		if (bAeroFrustum)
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
		if (Phys.AeroAxialAreaM2 > 0.0) { ExpectedAxial = Phys.AeroAxialAreaM2; }
		if (Phys.AeroSideAreaXM2 > 0.0) { ExpectedSideX = Phys.AeroSideAreaXM2; }
		if (Phys.AeroSideAreaYM2 > 0.0) { ExpectedSideY = Phys.AeroSideAreaYM2; }
		if (!TestTrue(*FString::Printf(TEXT("%s: axial and side silhouette areas follow the modeled mesh or physics dimensions"), *Id),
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
		if (bAircraft)
		{
			// Aircraft branch: zero-lift drag is the authored Cd0*S at low Mach, a
			// positive AoA produces +X lift and a restoring (negative +Y) moment.
			FCosmAeroFlow Flow;
			Flow.DensityKgM3 = 1.225;
			Flow.SoundSpeedMps = 340.0;
			Flow.VelocityMps = FVector(0.0, 0.0, 0.3 * 340.0);
			const FCosmAeroResult R0 = CosmVesselAero::SolveParts(Built, Flow);
			const double Q0 = 0.5 * 1.225 * FMath::Square(0.3 * 340.0);
			const double Cd0 = (Phys.Aircraft.ZeroLiftDragAreaM2 + 0.010 * Phys.Aircraft.TailAreaM2) / Phys.WingAreaM2;
			if (!TestTrue(*FString::Printf(TEXT("%s: aircraft zero-lift drag uses Cd0*S (%.5f vs %.5f)"), *Id,
				R0.DragN / (Q0 * Phys.WingAreaM2), Cd0),
				FMath::IsNearlyEqual(R0.DragN / (Q0 * Phys.WingAreaM2), Cd0, 1.0e-4)))
			{
				return false;
			}
			const double Alpha = FMath::DegreesToRadians(10.0);
			Flow.VelocityMps = FVector(-FMath::Sin(Alpha), 0.0, FMath::Cos(Alpha)) * (0.3 * 340.0);
			const FCosmAeroResult R10 = CosmVesselAero::SolveParts(Built, Flow);
			if (!TestTrue(*FString::Printf(TEXT("%s: aircraft at +10 deg makes +X lift and nose-down moment"), *Id),
				R10.LiftForceLocalN.X > 0.0 && R10.TorqueLocalNm.Y < 0.0 && R10.DragN > 0.0))
			{
				return false;
			}
			BranchCounts.FindOrAdd(TEXT("Aircraft"))++;
			continue;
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
		if (bAeroFrustum)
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
	TestTrue(TEXT("Catalog still covers 95 parts (update the audit when the roster changes)"), TotalParts == 95);
	TestEqual(TEXT("Only cfp-000048 (landing leg) is a non-axisymmetric round-flagged part"),
		NonAxisymmetricRound.Num(), 1);
	TestTrue(TEXT("The catalog audit found sharp cones, frusta, engines, parachutes, spheres, cubes, cylinders, wings, shields and the aircraft"),
		BranchCounts.Contains(TEXT("SharpCone")) && BranchCounts.Contains(TEXT("Frustum")) && BranchCounts.Contains(TEXT("Engine"))
		&& BranchCounts.Contains(TEXT("Parachute")) && BranchCounts.Contains(TEXT("SphereTable")) && BranchCounts.Contains(TEXT("CubeTable"))
		&& BranchCounts.Contains(TEXT("CylinderBody")) && BranchCounts.Contains(TEXT("Wing")) && BranchCounts.Contains(TEXT("HeatShield"))
		&& BranchCounts.Contains(TEXT("Aircraft")));
	return true;
}

// Automated three-way check between the actual CF25R GLB triangle meshes,
// the aero reference areas and the rigid convex hulls. Evidence is generated
// by Tools/PartStudio/model_consistency.py from real triangles (rasterised
// silhouette union + convex hull volume). Fails if the catalog drifts from it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmPartModelConsistencyTest,
	"CosmFoundry.Part.ModelConsistency",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmPartModelConsistencyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FString JsonText;
	const FString EvidencePath = FPaths::Combine(
		FPaths::ProjectDir(), TEXT("Art/CF25R/model_consistency_evidence.json"));
	if (!TestTrue(TEXT("Triangle/hull evidence JSON exists (run Tools/PartStudio/model_consistency.py)"),
		FFileHelper::LoadFileToString(JsonText, *EvidencePath)))
	{
		return false;
	}
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
	if (!TestTrue(TEXT("Evidence JSON parses"), FJsonSerializer::Deserialize(Reader, Root) && Root.IsValid()))
	{
		return false;
	}
	const TSet<FString> LandingLegAllow = {
		TEXT("landing_leg"), TEXT("landing_leg_m"), TEXT("landing_leg_xl"), TEXT("cfp-000048") };
	int32 Checked = 0;
	int32 HullParts = 0;
	int32 Failures = 0;
	for (const FName PartId : CosmPartCatalog::GetPartIds())
	{
		const FString Id = PartId.ToString();
		if (!Root->HasField(Id))
		{
			continue;
		}
		const TSharedPtr<FJsonObject>* RowPtr = nullptr;
		if (!Root->TryGetObjectField(Id, RowPtr) || !RowPtr || !RowPtr->IsValid())
		{
			++Failures;
			continue;
		}
		const TSharedPtr<FJsonObject>& Row = *RowPtr;
		UPartDefinition* Part = CosmPartCatalog::CreatePart(GetTransientPackage(), FName(*Id));
		if (!TestTrue(*FString::Printf(TEXT("%s: catalog part exists for model evidence"), *Id), Part != nullptr))
		{
			return false;
		}
		const FCosmPartPhysicsSpec& Phys = Part->Physics;
		// ---- aero reference areas vs actual triangle silhouette union ----
		UVesselDefinition* Ship = NewObject<UVesselDefinition>();
		FCosmVesselPartInstance& Inst = Ship->Parts.AddDefaulted_GetRef();
		Inst.Part = Part;
		Inst.Stage = 0;
		Inst.RelTransform = FTransform::Identity;
		TArray<FCosmAeroPart> Built;
		CosmVesselAero::BuildParts(*Ship, 0, Built);
		if (Built.Num() != 1)
		{
			TestTrue(*FString::Printf(TEXT("%s: BuildParts yields one part"), *Id), false);
			++Failures;
			continue;
		}
		auto CheckArea = [&](const TCHAR* Axis, double Actual, double Expected)
		{
			const double Tol = FMath::Max(0.08 * Expected, 0.01);
			if (!TestTrue(*FString::Printf(TEXT("%s %s ref area %.4f vs triangle %.4f (tol %.4f)"),
				*Id, Axis, Actual, Expected, Tol), FMath::Abs(Actual - Expected) <= Tol))
			{
				++Failures;
			}
		};
		if (!Phys.AeroUsesFrustum())
		{
			CheckArea(TEXT("axial"), Built[0].AxialAreaM2, Row->GetNumberField(TEXT("tri_sil_axial")));
			CheckArea(TEXT("sideX"), Built[0].SideAreaXM2, Row->GetNumberField(TEXT("tri_sil_sideX")));
			CheckArea(TEXT("sideY"), Built[0].SideAreaYM2, Row->GetNumberField(TEXT("tri_sil_sideY")));
		}

		// ---- rigid proxy convex hull vs GLB convex hull volume ----
		const double HullVolume = Row->GetNumberField(TEXT("hull_volume"));
		const double ProxyVolume = Phys.VolumeM3();
		if (HullVolume > 1.0e-9)
		{
			// Multi-hull parts may sum to less than the single GLB convex hull
			// (real concavities are preserved) but must never exceed it by >25%.
			// Landing legs keep the analytic leg/contact proxy by design.
			const double MaxRatio = LandingLegAllow.Contains(Id) ? 2.00 : 1.25;
			const double Ratio = ProxyVolume / HullVolume;
			if (!TestTrue(*FString::Printf(TEXT("%s rigid proxy volume %.5f vs GLB hull %.5f (ratio %.2f, allowed <= %.2f)"),
				*Id, ProxyVolume, HullVolume, Ratio, MaxRatio), Ratio <= MaxRatio && Ratio >= 0.35))
			{
				++Failures;
			}
		}
		if (Phys.HasHullShapes())
		{
			++HullParts;
			double Sum = 0.0;
			for (const FCosmCollisionHull& Hull : Phys.HullShapes)
			{
				Sum += Hull.VolumeM3;
				if (!TestTrue(*FString::Printf(TEXT("%s collision hull has vertices and positive volume"), *Id),
					Hull.VerticesM.Num() >= 4 && Hull.VolumeM3 > 0.0))
				{
					++Failures;
				}
			}
			if (!TestTrue(*FString::Printf(TEXT("%s VolumeM3 equals summed hull volumes"), *Id),
				FMath::IsNearlyEqual(Sum, ProxyVolume, 1.0e-4)))
			{
				++Failures;
			}
		}
		++Checked;
	}
	AddInfo(FString::Printf(TEXT("ModelConsistency: checked %d GLB parts, %d multi/convex-hull parts, %d failures"),
		Checked, HullParts, Failures));
	TestTrue(TEXT("Evidence covers at least 80 modeled parts"), Checked >= 80);
	TestEqual(TEXT("Three-way model/aero/hull consistency failures"), Failures, 0);
	return Failures == 0 && Checked >= 80;
}

#endif
