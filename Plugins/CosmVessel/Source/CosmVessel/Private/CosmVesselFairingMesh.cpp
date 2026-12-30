#include "CosmVesselVisuals.h"

#include "CosmFairing.h"
#include "Engine/StaticMesh.h"
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"

namespace
{
	constexpr float TwoPi = 6.2831853071795864769f;
	constexpr float RingOuterRadius = 50.0f;   // 100 cm unit mesh scaled by diameter in metres
	constexpr float BarrelWallThickness = 3.2f;
	constexpr float SplitHalfGapRad = 0.006f;  // 0.34 degrees each side of every seam
	constexpr float NoseTruncation = 0.955f;

	FVector3f Polar(float Angle, float Radius, float Z)
	{
		return FVector3f(FMath::Cos(Angle) * Radius, FMath::Sin(Angle) * Radius, Z);
	}

	FVector3f RadialDir(float Angle)
	{
		return FVector3f(FMath::Cos(Angle), FMath::Sin(Angle), 0.0f);
	}

	FVector3f TangentDir(float Angle)
	{
		return FVector3f(-FMath::Sin(Angle), FMath::Cos(Angle), 0.0f);
	}

	/** Builds one mesh description with explicit normals, tangents and UVs. */
	struct FFairingMeshBuilder
	{
		FMeshDescription Desc;
		FStaticMeshAttributes Attributes;
		FPolygonGroupID Group;
		TVertexAttributesRef<FVector3f> Positions;
		TVertexInstanceAttributesRef<FVector3f> Normals;
		TVertexInstanceAttributesRef<FVector3f> Tangents;
		TVertexInstanceAttributesRef<float> BinormalSigns;
		TVertexInstanceAttributesRef<FVector2f> UVs;

		FFairingMeshBuilder()
			: Attributes(Desc)
		{
			Desc.SetNumUVChannels(1);
			Attributes.Register();
			Positions = Attributes.GetVertexPositions();
			Normals = Attributes.GetVertexInstanceNormals();
			Tangents = Attributes.GetVertexInstanceTangents();
			BinormalSigns = Attributes.GetVertexInstanceBinormalSigns();
			UVs = Attributes.GetVertexInstanceUVs();
			Group = Desc.CreatePolygonGroup();
			Attributes.GetPolygonGroupMaterialSlotNames()[Group] = FName(TEXT("Default"));
			Desc.ReserveNewVertices(16384);
			Desc.ReserveNewVertexInstances(16384);
			Desc.ReserveNewTriangles(8192);
		}

		void EmitCorner(
			const FVector3f& Pos, const FVector3f& Normal, const FVector3f& UDir,
			const FVector3f& VDir, const FVector2f& UV, FVertexInstanceID& OutId)
		{
			const FVector3f N = Normal.GetSafeNormal(1.0e-6f, FVector3f::UpVector);
			FVector3f T = UDir - N * FVector3f::DotProduct(UDir, N);
			if (!T.Normalize())
			{
				T = FVector3f::CrossProduct(VDir, N).GetSafeNormal();
				if (T.IsNearlyZero())
				{
					T = FVector3f::ForwardVector;
				}
			}
			const FVector3f B = FVector3f::CrossProduct(N, T);
			const float Sign = FVector3f::DotProduct(B, VDir) < 0.0f ? -1.0f : 1.0f;

			const FVertexID V = Desc.CreateVertex();
			Positions[V] = Pos;
			const FVertexInstanceID VI = Desc.CreateVertexInstance(V);
			Normals[VI] = N;
			Tangents[VI] = T;
			BinormalSigns[VI] = Sign;
			UVs[VI] = UV;
			OutId = VI;
		}

		void Tri(
			const FVector3f& P0, const FVector3f& N0, const FVector2f& UV0,
			const FVector3f& P1, const FVector3f& N1, const FVector2f& UV1,
			const FVector3f& P2, const FVector3f& N2, const FVector2f& UV2,
			const FVector3f& UDir, const FVector3f& VDir)
		{
			FVertexInstanceID Ids[3];
			EmitCorner(P0, N0, UDir, VDir, UV0, Ids[0]);
			EmitCorner(P1, N1, UDir, VDir, UV1, Ids[1]);
			EmitCorner(P2, N2, UDir, VDir, UV2, Ids[2]);
			Desc.CreateTriangle(Group, TArrayView<const FVertexInstanceID>(Ids, 3));
		}

		/**
		 * Parametric quad: U runs P00 -> P10, V runs P00 -> P01, and the
		 * geometric normal is U x V. Unreal front faces use clockwise winding,
		 * so the triangles are (P00, P01, P11) and (P00, P11, P10).
		 */
		void Quad(
			const FVector3f& P00, const FVector3f& P10, const FVector3f& P11, const FVector3f& P01,
			const FVector3f& N00, const FVector3f& N10, const FVector3f& N11, const FVector3f& N01,
			const FVector2f& UV00, const FVector2f& UV10, const FVector2f& UV11, const FVector2f& UV01)
		{
			const FVector3f UDir = (P10 - P00) + (P11 - P01);
			const FVector3f VDir = (P01 - P00) + (P11 - P10);
			Tri(P00, N00, UV00, P01, N01, UV01, P11, N11, UV11, UDir, VDir);
			Tri(P00, N00, UV00, P11, N11, UV11, P10, N10, UV10, UDir, VDir);
		}

		void QuadFlat(
			const FVector3f& P00, const FVector3f& P10, const FVector3f& P11, const FVector3f& P01,
			const FVector3f& Normal, const FVector2f& UV00, const FVector2f& UV10,
			const FVector2f& UV11, const FVector2f& UV01)
		{
			Quad(P00, P10, P11, P01, Normal, Normal, Normal, Normal, UV00, UV10, UV11, UV01);
		}

		FMeshDescription& Get() { return Desc; }
	};

	FVector2f UV(float U, float V)
	{
		return FVector2f(U, V);
	}

	UStaticMesh* BuildTransientMesh(FFairingMeshBuilder& Builder, const TCHAR* DebugName)
	{
		UStaticMesh* Mesh = NewObject<UStaticMesh>(
			GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UStaticMesh::StaticClass(), FName(DebugName)), RF_Transient);
		if (!Mesh)
		{
			return nullptr;
		}
		TArray<FStaticMaterial> Materials;
		FStaticMaterial& Slot = Materials.AddDefaulted_GetRef();
		Slot.ImportedMaterialSlotName = FName(TEXT("Default"));
		Slot.MaterialSlotName = FName(TEXT("Default"));
		Mesh->SetStaticMaterials(Materials);

		UStaticMesh::FBuildMeshDescriptionsParams Params;
		Params.bFastBuild = true;
		Params.bUseHashAsGuid = false;
		Params.bMarkPackageDirty = false;
		Params.bCommitMeshDescription = false;
		Params.bBuildSimpleCollision = true;
		Params.bAllowCpuAccess = true;
		TArray<const FMeshDescription*> Descriptions;
		Descriptions.Add(&Builder.Get());
		if (!Mesh->BuildFromMeshDescriptions(Descriptions, Params))
		{
			UE_LOG(LogTemp, Warning, TEXT("CosmFairing: failed to build runtime mesh %s"), DebugName);
			return nullptr;
		}
		Mesh->AddToRoot();
		return Mesh;
	}

	// ------------------------------------------------------------------------
	// Barrel petal: cylindrical shell arc from angle a0 to a1, top to bottom.
	// ------------------------------------------------------------------------
	void BuildBarrelPetal(FFairingMeshBuilder& B, int32 Petals, float BaseAngle)
	{
		const float Step = TwoPi / static_cast<float>(Petals);
		const float A0 = BaseAngle + SplitHalfGapRad;
		const float A1 = BaseAngle + Step - SplitHalfGapRad;
		const int32 Segs = FMath::Clamp(FMath::RoundToInt(32.0f / Petals), 6, 18);
		const float OuterR = RingOuterRadius;
		const float InnerR = RingOuterRadius - BarrelWallThickness;
		const float Z0 = -50.0f;
		const float Z1 = 50.0f;
		const float Span = A1 - A0;

		for (int32 I = 0; I < Segs; ++I)
		{
			const float FA = static_cast<float>(I) / Segs;
			const float FB = static_cast<float>(I + 1) / Segs;
			const float A = A0 + Span * FA;
			const float C = A0 + Span * FB;

			// Outer cylindrical wall (smooth radial normals).
			B.Quad(
				Polar(A, OuterR, Z0), Polar(C, OuterR, Z0), Polar(C, OuterR, Z1), Polar(A, OuterR, Z1),
				RadialDir(A), RadialDir(C), RadialDir(C), RadialDir(A),
				UV(FA, 0.0f), UV(FB, 0.0f), UV(FB, 1.0f), UV(FA, 1.0f));

			// Inner cylindrical wall (reversed angular order => inward normal).
			B.Quad(
				Polar(C, InnerR, Z0), Polar(A, InnerR, Z0), Polar(A, InnerR, Z1), Polar(C, InnerR, Z1),
				-RadialDir(C), -RadialDir(A), -RadialDir(A), -RadialDir(C),
				UV(FB, 0.0f), UV(FA, 0.0f), UV(FA, 1.0f), UV(FB, 1.0f));

			// Top annulus (+Z).
			B.QuadFlat(
				Polar(A, InnerR, Z1), Polar(A, OuterR, Z1), Polar(C, OuterR, Z1), Polar(C, InnerR, Z1),
				FVector3f(0.0f, 0.0f, 1.0f),
				UV(0.0f, FA), UV(1.0f, FA), UV(1.0f, FB), UV(0.0f, FB));

			// Bottom annulus (-Z).
			B.QuadFlat(
				Polar(A, OuterR, Z0), Polar(A, InnerR, Z0), Polar(C, InnerR, Z0), Polar(C, OuterR, Z0),
				FVector3f(0.0f, 0.0f, -1.0f),
				UV(0.0f, FA), UV(1.0f, FA), UV(1.0f, FB), UV(0.0f, FB));
		}

		// Split-plane side walls.
		B.QuadFlat(
			Polar(A0, InnerR, Z0), Polar(A0, OuterR, Z0), Polar(A0, OuterR, Z1), Polar(A0, InnerR, Z1),
			-TangentDir(A0), UV(0.0f, 0.0f), UV(1.0f, 0.0f), UV(1.0f, 1.0f), UV(0.0f, 1.0f));
		B.QuadFlat(
			Polar(A1, OuterR, Z0), Polar(A1, InnerR, Z0), Polar(A1, InnerR, Z1), Polar(A1, OuterR, Z1),
			TangentDir(A1), UV(0.0f, 0.0f), UV(1.0f, 0.0f), UV(1.0f, 1.0f), UV(0.0f, 1.0f));
	}

	// ------------------------------------------------------------------------
	// Nose petal: truncated ogive shell from radius 50 cm at z=-50 to a small
	// blunt cap at z=+50, with the same split-plane construction as a barrel.
	// ------------------------------------------------------------------------
	float NoseOuterRadius(float T)
	{
		const float TClamped = FMath::Clamp(T, 0.0f, 1.0f);
		const float Power = FMath::Pow(TClamped, 1.9f) * NoseTruncation;
		return RingOuterRadius * FMath::Pow(FMath::Max(1.0f - Power, 0.0f), 0.60f);
	}

	float NoseInnerRadius(float T)
	{
		const float R = NoseOuterRadius(T);
		return FMath::Max(R - BarrelWallThickness, R * 0.42f);
	}

	float NoseSlope(float T)
	{
		const float E = 0.004f;
		const float T0 = FMath::Clamp(T - E, 0.0f, 1.0f);
		const float T1 = FMath::Clamp(T + E, 0.0f, 1.0f);
		return (NoseOuterRadius(T1) - NoseOuterRadius(T0)) / ((T1 - T0) * 100.0f);
	}

	FVector3f NoseNormal(float T, float Angle)
	{
		const float Slope = NoseSlope(T);
		return FVector3f(
			FMath::Cos(Angle), FMath::Sin(Angle), -Slope).GetSafeNormal();
	}

	FVector3f NoseInnerNormal(float T, float Angle)
	{
		const float Slope = NoseSlope(T);
		return FVector3f(
			-FMath::Cos(Angle), -FMath::Sin(Angle), Slope).GetSafeNormal();
	}

	void BuildNosePetal(FFairingMeshBuilder& B, int32 Petals, float BaseAngle)
	{
		const float Step = TwoPi / static_cast<float>(Petals);
		const float A0 = BaseAngle + SplitHalfGapRad;
		const float A1 = BaseAngle + Step - SplitHalfGapRad;
		const int32 Segs = FMath::Clamp(FMath::RoundToInt(32.0f / Petals), 6, 18);
		const int32 Rows = 14;
		const float Span = A1 - A0;
		const float Z0 = -50.0f;
		const float Z1 = 50.0f;

		auto ZAt = [&](float RowT) { return Z0 + (Z1 - Z0) * RowT; };

		for (int32 I = 0; I < Segs; ++I)
		{
			const float FA = static_cast<float>(I) / Segs;
			const float FB = static_cast<float>(I + 1) / Segs;
			const float A = A0 + Span * FA;
			const float C = A0 + Span * FB;

			for (int32 R = 0; R < Rows; ++R)
			{
				const float T0 = static_cast<float>(R) / Rows;
				const float T1 = static_cast<float>(R + 1) / Rows;
				const float ZA = ZAt(T0);
				const float ZB = ZAt(T1);
				const float RO0 = NoseOuterRadius(T0);
				const float RO1 = NoseOuterRadius(T1);
				const float RI0 = NoseInnerRadius(T0);
				const float RI1 = NoseInnerRadius(T1);

				// Outer surface (smooth normals in theta and along the profile).
				B.Quad(
					Polar(A, RO0, ZA), Polar(C, RO0, ZA), Polar(C, RO1, ZB), Polar(A, RO1, ZB),
					NoseNormal(T0, A), NoseNormal(T0, C), NoseNormal(T1, C), NoseNormal(T1, A),
					UV(FA, T0), UV(FB, T0), UV(FB, T1), UV(FA, T1));

				// Inner surface.
				B.Quad(
					Polar(C, RI0, ZA), Polar(A, RI0, ZA), Polar(A, RI1, ZB), Polar(C, RI1, ZB),
					NoseInnerNormal(T0, C), NoseInnerNormal(T0, A), NoseInnerNormal(T1, A), NoseInnerNormal(T1, C),
					UV(FB, T0), UV(FA, T0), UV(FA, T1), UV(FB, T1));
			}

			// Bottom annulus (-Z).
			B.QuadFlat(
				Polar(A, RingOuterRadius, Z0), Polar(A, NoseInnerRadius(0.0f), Z0),
				Polar(C, NoseInnerRadius(0.0f), Z0), Polar(C, RingOuterRadius, Z0),
				FVector3f(0.0f, 0.0f, -1.0f),
				UV(0.0f, FA), UV(1.0f, FA), UV(1.0f, FB), UV(0.0f, FB));

			// Blunt top cap (+Z).
			const float RTop = NoseOuterRadius(1.0f);
			const float RTopInner = NoseInnerRadius(1.0f);
			B.QuadFlat(
				Polar(A, RTopInner, Z1), Polar(A, RTop, Z1), Polar(C, RTop, Z1), Polar(C, RTopInner, Z1),
				FVector3f(0.0f, 0.0f, 1.0f),
				UV(0.0f, FA), UV(1.0f, FA), UV(1.0f, FB), UV(0.0f, FB));
		}

		// Split-plane side walls following the profile.
		for (int32 R = 0; R < Rows; ++R)
		{
			const float T0 = static_cast<float>(R) / Rows;
			const float T1 = static_cast<float>(R + 1) / Rows;
			const float ZA = ZAt(T0);
			const float ZB = ZAt(T1);
			const float RO0 = NoseOuterRadius(T0);
			const float RO1 = NoseOuterRadius(T1);
			const float RI0 = NoseInnerRadius(T0);
			const float RI1 = NoseInnerRadius(T1);

			// At A0 the outward side normal is -tangent.
			B.QuadFlat(
				Polar(A0, RI0, ZA), Polar(A0, RO0, ZA), Polar(A0, RO1, ZB), Polar(A0, RI1, ZB),
				-TangentDir(A0),
				UV(0.0f, T0), UV(1.0f, T0), UV(1.0f, T1), UV(0.0f, T1));
			// At A1 the outward side normal is +tangent.
			B.QuadFlat(
				Polar(A1, RO0, ZA), Polar(A1, RI0, ZA), Polar(A1, RI1, ZB), Polar(A1, RO1, ZB),
				TangentDir(A1),
				UV(0.0f, T0), UV(1.0f, T0), UV(1.0f, T1), UV(0.0f, T1));
		}
	}

	// ------------------------------------------------------------------------
	// Interface ring: hollow machined ring with raised fastener bosses.
	// ------------------------------------------------------------------------
	void BuildInterfaceRing(FFairingMeshBuilder& B)
	{
		const float OuterR = RingOuterRadius;
		const float InnerR = 37.0f;
		const float ZBottom = -50.0f;
		const float ZShoulder = 32.0f;
		const float ZTop = 50.0f;
		const int32 Segs = 48;
		const int32 BossCount = 12;

		for (int32 I = 0; I < Segs; ++I)
		{
			const float A = TwoPi * static_cast<float>(I) / Segs;
			const float C = TwoPi * static_cast<float>(I + 1) / Segs;
			const float FA = static_cast<float>(I) / Segs;
			const float FB = static_cast<float>(I + 1) / Segs;

			B.Quad(
				Polar(A, OuterR, ZBottom), Polar(C, OuterR, ZBottom),
				Polar(C, OuterR, ZShoulder), Polar(A, OuterR, ZShoulder),
				RadialDir(A), RadialDir(C), RadialDir(C), RadialDir(A),
				UV(FA, 0.0f), UV(FB, 0.0f), UV(FB, 1.0f), UV(FA, 1.0f));

			B.Quad(
				Polar(C, InnerR, ZBottom), Polar(A, InnerR, ZBottom),
				Polar(A, InnerR, ZTop), Polar(C, InnerR, ZTop),
				-RadialDir(C), -RadialDir(A), -RadialDir(A), -RadialDir(C),
				UV(FB, 0.0f), UV(FA, 0.0f), UV(FA, 1.0f), UV(FB, 1.0f));

			B.QuadFlat(
				Polar(A, OuterR, ZBottom), Polar(A, InnerR, ZBottom),
				Polar(C, InnerR, ZBottom), Polar(C, OuterR, ZBottom),
				FVector3f(0.0f, 0.0f, -1.0f),
				UV(0.0f, FA), UV(1.0f, FA), UV(1.0f, FB), UV(0.0f, FB));

			B.QuadFlat(
				Polar(A, InnerR, ZShoulder), Polar(A, OuterR, ZShoulder),
				Polar(C, OuterR, ZShoulder), Polar(C, InnerR, ZShoulder),
				FVector3f(0.0f, 0.0f, 1.0f),
				UV(0.0f, FA), UV(1.0f, FA), UV(1.0f, FB), UV(0.0f, FB));
		}

		// Raised bolt bosses reaching the full ring height (z = +50).
		const float BossHalfAngle = FMath::DegreesToRadians(4.5f);
		const float BossInner = 41.0f;
		const float BossOuter = 49.0f;
		for (int32 I = 0; I < BossCount; ++I)
		{
			const float Center = TwoPi * (static_cast<float>(I) + 0.5f) / BossCount;
			const float A0 = Center - BossHalfAngle;
			const float A1 = Center + BossHalfAngle;
			// Top face.
			B.QuadFlat(
				Polar(A0, BossInner, ZTop), Polar(A0, BossOuter, ZTop),
				Polar(A1, BossOuter, ZTop), Polar(A1, BossInner, ZTop),
				FVector3f(0.0f, 0.0f, 1.0f),
				UV(0.0f, 0.0f), UV(1.0f, 0.0f), UV(1.0f, 0.2f), UV(0.0f, 0.2f));
			// Outer face.
			B.QuadFlat(
				Polar(A0, BossOuter, ZShoulder), Polar(A1, BossOuter, ZShoulder),
				Polar(A1, BossOuter, ZTop), Polar(A0, BossOuter, ZTop),
				RadialDir(Center),
				UV(0.0f, 0.0f), UV(1.0f, 0.0f), UV(1.0f, 1.0f), UV(0.0f, 1.0f));
			// Inner face (reversed for -radial).
			B.QuadFlat(
				Polar(A1, BossInner, ZShoulder), Polar(A0, BossInner, ZShoulder),
				Polar(A0, BossInner, ZTop), Polar(A1, BossInner, ZTop),
				-RadialDir(Center),
				UV(1.0f, 0.0f), UV(0.0f, 0.0f), UV(0.0f, 1.0f), UV(1.0f, 1.0f));
			// Side at A0 (-tangent).
			B.QuadFlat(
				Polar(A0, BossInner, ZShoulder), Polar(A0, BossOuter, ZShoulder),
				Polar(A0, BossOuter, ZTop), Polar(A0, BossInner, ZTop),
				-TangentDir(A0),
				UV(0.0f, 0.0f), UV(1.0f, 0.0f), UV(1.0f, 1.0f), UV(0.0f, 1.0f));
			// Side at A1 (+tangent).
			B.QuadFlat(
				Polar(A1, BossOuter, ZShoulder), Polar(A1, BossInner, ZShoulder),
				Polar(A1, BossInner, ZTop), Polar(A1, BossOuter, ZTop),
				TangentDir(A1),
				UV(0.0f, 0.0f), UV(1.0f, 0.0f), UV(1.0f, 1.0f), UV(0.0f, 1.0f));
		}
	}

	// ------------------------------------------------------------------------
	// Custom vertical fairing profile: lathe shell around the Z axis built from
	// (height, radius) rings in metres.  Mesh coordinates are part-local cm
	// relative to the ring bottom plane (layer uses identity scale).
	// ------------------------------------------------------------------------
	UStaticMesh* BuildProfileMesh(
		const TArray<FCosmFairingProfileRing>& RingsIn, int32 PetalsIn, int32 SinglePetal)
	{
		if (RingsIn.Num() < 2) { return nullptr; }
		TArray<FCosmFairingProfileRing> Rings = RingsIn;
		Rings.Sort([](const FCosmFairingProfileRing& A, const FCosmFairingProfileRing& B)
		{
			return A.HeightM < B.HeightM;
		});
		const int32 Petals = CosmFairing::NormalizePetals(PetalsIn);
		FFairingMeshBuilder B;
		const float Step = TwoPi / static_cast<float>(Petals);
		const float HalfGap = FMath::DegreesToRadians(0.9f);
		const int32 FirstPetal = SinglePetal >= 0 ? FMath::Clamp(SinglePetal, 0, Petals - 1) : 0;
		const int32 LastPetal = SinglePetal >= 0 ? FirstPetal : Petals - 1;
		for (int32 P = FirstPetal; P <= LastPetal; ++P)
		{
			const float BaseA = Step * static_cast<float>(P);
			const float A0 = BaseA + HalfGap;
			const float A1 = BaseA + Step - HalfGap;
			const int32 Segs = FMath::Clamp(FMath::RoundToInt(40.0f / Petals), 6, 24);
			const float Span = A1 - A0;
			for (int32 I = 1; I < Rings.Num(); ++I)
			{
				const double R0 = FMath::Max(Rings[I - 1].RadiusM, 0.0) * 100.0;
				const double R1 = FMath::Max(Rings[I].RadiusM, 0.0) * 100.0;
				const double Z0 = Rings[I - 1].HeightM * 100.0;
				const double Z1 = Rings[I].HeightM * 100.0;
				const double DrDz = (R1 - R0) / FMath::Max(Z1 - Z0, 0.01);
				const double NormalLen = FMath::Sqrt(1.0 + DrDz * DrDz);
				for (int32 S = 0; S < Segs; ++S)
				{
					const float FA = static_cast<float>(S) / Segs;
					const float FB = static_cast<float>(S + 1) / Segs;
					const float A = A0 + Span * FA;
					const float C = A0 + Span * FB;
					auto Pt = [&](float Ang, double Rad, double Z)
					{
						return FVector3f(static_cast<float>(Rad * FMath::Cos(Ang)),
							static_cast<float>(Rad * FMath::Sin(Ang)), static_cast<float>(Z));
					};
					auto Nr = [&](float Ang)
					{
						return FVector3f(static_cast<float>(FMath::Cos(Ang) / NormalLen),
							static_cast<float>(FMath::Sin(Ang) / NormalLen),
							static_cast<float>(-DrDz / NormalLen));
					};
					const float V0 = static_cast<float>((Z0 - Rings[0].HeightM * 100.0) / 100.0);
					const float V1 = static_cast<float>((Z1 - Rings[0].HeightM * 100.0) / 100.0);
					// A zero-radius ring (closed profile) collapses to the axis
					// point; degenerate corner quads produce one valid triangle.
					B.Quad(
						Pt(A, R0, Z0), Pt(C, R0, Z0), Pt(C, R1, Z1), Pt(A, R1, Z1),
						Nr(A), Nr(C), Nr(C), Nr(A),
						UV(FA, V0), UV(FB, V0), UV(FB, V1), UV(FA, V1));
				}
			}
		}
		return BuildTransientMesh(B, TEXT("FairingProfileShell"));
	}

	// Runtime mesh cache. Meshes are rooted, so raw pointers stay valid for
	// the process lifetime and are shared by VAB preview, flight and debris.
	UStaticMesh* GRingMesh = nullptr;
	UStaticMesh* GFullMeshes[2][4] = { { nullptr, nullptr, nullptr, nullptr }, { nullptr, nullptr, nullptr, nullptr } };
	UStaticMesh* GPetalMeshes[2][4] = { { nullptr, nullptr, nullptr, nullptr }, { nullptr, nullptr, nullptr, nullptr } };
	TMap<FString, UStaticMesh*> GProfileMeshes;
	UStaticMesh* GProfileMeshScratch = nullptr;

	int32 RoleIndex(ECosmFairingPartRole Role)
	{
		return Role == ECosmFairingPartRole::Nose ? 1 : 0;
	}

	int32 PetalIndex(int32 Petals)
	{
		switch (CosmFairing::NormalizePetals(Petals))
		{
		case 3: return 1;
		case 4: return 2;
		case 6: return 3;
		default: return 0;
		}
	}

	UStaticMesh* BuildSectionMesh(ECosmFairingPartRole Role, int32 Petals, bool bSinglePetal)
	{
		if (Role != ECosmFairingPartRole::Barrel && Role != ECosmFairingPartRole::Nose)
		{
			return nullptr;
		}
		const int32 Count = CosmFairing::NormalizePetals(Petals);
		FFairingMeshBuilder Builder;
		if (Role == ECosmFairingPartRole::Barrel)
		{
			if (bSinglePetal)
			{
				BuildBarrelPetal(Builder, Count, 0.0f);
			}
			else
			{
				const float Step = TwoPi / static_cast<float>(Count);
				for (int32 K = 0; K < Count; ++K)
				{
					BuildBarrelPetal(Builder, Count, Step * K);
				}
			}
		}
		else
		{
			if (bSinglePetal)
			{
				BuildNosePetal(Builder, Count, 0.0f);
			}
			else
			{
				const float Step = TwoPi / static_cast<float>(Count);
				for (int32 K = 0; K < Count; ++K)
				{
					BuildNosePetal(Builder, Count, Step * K);
				}
			}
		}
		const TCHAR* Name = bSinglePetal
			? (Role == ECosmFairingPartRole::Barrel ? TEXT("FairingBarrelPetal") : TEXT("FairingNosePetal"))
			: (Role == ECosmFairingPartRole::Barrel ? TEXT("FairingBarrelSection") : TEXT("FairingNoseSection"));
		return BuildTransientMesh(Builder, Name);
	}

	UStaticMesh* ResolvePartFallbackMesh(const UPartDefinition& Part)
	{
		if (UStaticMesh* Mesh = Part.Visual.Mesh.LoadSynchronous())
		{
			return Mesh;
		}
		return CosmVesselVisuals::LoadShapeMesh(Part.Visual.Shape);
	}
}

namespace CosmVesselVisuals
{
	UStaticMesh* GetFairingRingMesh()
	{
		if (!GRingMesh)
		{
			FFairingMeshBuilder Builder;
			BuildInterfaceRing(Builder);
			GRingMesh = BuildTransientMesh(Builder, TEXT("FairingInterfaceRing"));
		}
		return GRingMesh;
	}

	UStaticMesh* GetFairingSectionMesh(ECosmFairingPartRole Role, int32 Petals)
	{
		if (Role != ECosmFairingPartRole::Barrel && Role != ECosmFairingPartRole::Nose)
		{
			return nullptr;
		}
		const int32 R = RoleIndex(Role);
		const int32 P = PetalIndex(Petals);
		if (!GFullMeshes[R][P])
		{
			GFullMeshes[R][P] = BuildSectionMesh(Role, CosmFairing::NormalizePetals(Petals), false);
		}
		return GFullMeshes[R][P];
	}

	UStaticMesh* GetFairingPetalMesh(ECosmFairingPartRole Role, int32 Petals)
	{
		if (Role != ECosmFairingPartRole::Barrel && Role != ECosmFairingPartRole::Nose)
		{
			return nullptr;
		}
		const int32 R = RoleIndex(Role);
		const int32 P = PetalIndex(Petals);
		if (!GPetalMeshes[R][P])
		{
			GPetalMeshes[R][P] = BuildSectionMesh(Role, CosmFairing::NormalizePetals(Petals), true);
		}
		return GPetalMeshes[R][P];
	}

	UStaticMesh* GetFairingProfileMesh(
		const TArray<FCosmFairingProfileRing>& Rings, int32 Petals, int32 SinglePetal)
	{
		if (Rings.Num() < 2)
		{
			return nullptr;
		}
		const int32 NormPetals = CosmFairing::NormalizePetals(Petals);
		FString Key = FString::Printf(TEXT("p%d"), NormPetals);
		if (SinglePetal >= 0)
		{
			Key += FString::Printf(TEXT("s%d"), FMath::Clamp(SinglePetal, 0, NormPetals - 1));
		}
		for (const FCosmFairingProfileRing& R : Rings)
		{
			Key += FString::Printf(TEXT("|%.3f:%.3f"), R.HeightM, R.RadiusM);
		}
		if (UStaticMesh** Found = GProfileMeshes.Find(Key))
		{
			return *Found;
		}
		UStaticMesh* Mesh = BuildProfileMesh(Rings, NormPetals, SinglePetal);
		if (Mesh)
		{
			GProfileMeshes.Add(Key, Mesh);
		}
		return Mesh;
	}

	UStaticMesh* GetPartBaseMesh(const UPartDefinition& Part, const FCosmFairingConfig* FairingConfig)
	{
		const int32 Petals = FairingConfig ? CosmFairing::NormalizePetals(FairingConfig->Petals) : 2;
		if (CosmFairing::IsRing(&Part))
		{
			if (UStaticMesh* Mesh = GetFairingRingMesh())
			{
				return Mesh;
			}
		}
		else if (CosmFairing::IsSection(&Part))
		{
			if (UStaticMesh* Mesh = GetFairingSectionMesh(Part.FairingRole, Petals))
			{
				return Mesh;
			}
		}
		return ResolvePartFallbackMesh(Part);
	}

	void ComposeFairingLayers(
		const UPartDefinition& Part, const FTransform& InstanceTransform,
		const FCosmFairingConfig* FairingConfig, TArray<FLayer>& OutLayers)
	{
		// A null config means "no instance data" (generic composition / tests):
		// render the modern bare ring rather than an implicit legacy shroud.
		FCosmFairingConfig DefaultConfig;
		DefaultConfig.Version = 1;
		const FCosmFairingConfig& Config = FairingConfig ? *FairingConfig : DefaultConfig;
		const int32 Petals = CosmFairing::NormalizePetals(Config.Petals);
		const FLinearColor White = GetArtColorToken(TEXT("Hull.CeramicWhite"));

		if (CosmFairing::IsSection(&Part))
		{
			UStaticMesh* Mesh = GetFairingSectionMesh(Part.FairingRole, Petals);
			if (!Mesh)
			{
				return; // ComposePartLayers falls back to the stock primitive.
			}
			FLayer Base;
			Base.Mesh = Mesh;
			Base.Transform = GetBaseTransform(Part, InstanceTransform);
			Base.Color = ResolveBaseColor(Part);
			Base.Style = ResolveBaseStyle(Part);
			Base.bBase = true;
			OutLayers.Add(Base);
			return;
		}

		if (!CosmFairing::IsRing(&Part))
		{
			return;
		}
		UStaticMesh* RingMesh = GetFairingRingMesh();
		if (!RingMesh)
		{
			return;
		}
		FLayer Base;
		Base.Mesh = RingMesh;
		Base.Transform = GetBaseTransform(Part, InstanceTransform);
		Base.Color = ResolveBaseColor(Part);
		Base.Style = ResolveBaseStyle(Part);
		Base.bBase = true;
		OutLayers.Add(Base);

		// Amber index band around the ring body (shared with the legacy test
		// expectation of one detail layer on a bare interface ring).
		const double DiameterM = Part.Physics.SizeM.X;
		const double RingHeightM = Part.Physics.SizeM.Z;
		if (UStaticMesh* Cylinder = LoadShapeMesh(ECosmPartShape::Cylinder))
		{
			FLayer Band;
			Band.Mesh = Cylinder;
			Band.Transform = FTransform(
				Base.Transform.GetRotation(),
				Base.Transform.GetLocation() + Base.Transform.GetRotation().RotateVector(
					FVector(0.0, 0.0, -RingHeightM * 0.24 * 100.0)),
				FVector(DiameterM * 1.018, DiameterM * 1.018, FMath::Max(RingHeightM * 0.14, 0.02)));
			Band.Color = GetArtColorToken(TEXT("Accent.Amber"));
			Band.Style = EStyle::Accent;
			Band.bBase = false;
			OutLayers.Add(Band);
		}

		if (CosmFairing::HasCustomProfile(Config))
		{
			// Custom vertical profile: lofted shell above the ring, built from
			// the mouse-edited (height, radius) ring list. Replaces the stacked
			// kit / legacy shroud while it is active.
			if (UStaticMesh* ProfileMesh = GetFairingProfileMesh(Config.Profile, Petals))
			{
				const FQuat RingRotation = Base.Transform.GetRotation();
				FLayer Shell;
				Shell.Mesh = ProfileMesh;
				Shell.Transform = FTransform(
					RingRotation,
					Base.Transform.GetLocation() + RingRotation.RotateVector(FVector(0.0, 0.0, -RingHeightM * 50.0)),
					FVector::OneVector);
				Shell.Color = White;
				Shell.Style = EStyle::Painted;
				Shell.bBase = false;
				OutLayers.Add(Shell);
			}
			return;
		}
		if (!CosmFairing::IsLegacyShroudActive(&Part, Config))
		{
			return;
		}
		// Old crafts expected a complete shroud above the interface ring. Keep
		// that shape as detail layers until the player stacks explicit sections.
		float BarrelHeightM = 0.0f;
		float NoseHeightM = 0.0f;
		CosmFairing::GetLegacyShroudSectionHeightsM(Part, BarrelHeightM, NoseHeightM);
		const FQuat RingRotation = Base.Transform.GetRotation();
		const FVector RingOrigin = Base.Transform.GetLocation();

		auto AddLegacySection = [&](ECosmFairingPartRole Role, double HeightM, double CenterAboveRingCm)
		{
			UStaticMesh* Mesh = GetFairingSectionMesh(Role, Petals);
			if (!Mesh || HeightM <= 0.0)
			{
				return;
			}
			FLayer Layer;
			Layer.Mesh = Mesh;
			Layer.Transform = FTransform(
				RingRotation,
				RingOrigin + RingRotation.RotateVector(FVector(0.0, 0.0, CenterAboveRingCm)),
				FVector(DiameterM, DiameterM, HeightM));
			Layer.Color = White;
			Layer.Style = EStyle::Painted;
			Layer.bBase = false;
			OutLayers.Add(Layer);
		};

		AddLegacySection(
			ECosmFairingPartRole::Barrel, BarrelHeightM,
			(RingHeightM * 0.5 + BarrelHeightM * 0.5) * 100.0);
		AddLegacySection(
			ECosmFairingPartRole::Nose, NoseHeightM,
			(RingHeightM * 0.5 + BarrelHeightM + NoseHeightM * 0.5) * 100.0);
	}
}
