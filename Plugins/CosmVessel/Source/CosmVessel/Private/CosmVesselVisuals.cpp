#include "CosmVesselVisuals.h"

#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

namespace
{
	const FLinearColor DefaultTint(0.65f, 0.66f, 0.68f, 1.0f);

	FLinearColor Clamped(const FLinearColor& Color)
	{
		return FLinearColor(
			FMath::Clamp(Color.R, 0.0f, 1.0f),
			FMath::Clamp(Color.G, 0.0f, 1.0f),
			FMath::Clamp(Color.B, 0.0f, 1.0f),
			FMath::Clamp(Color.A, 0.0f, 1.0f));
	}

	FLinearColor Mix(const FLinearColor& A, const FLinearColor& B, float Alpha)
	{
		return FLinearColor(
			FMath::Lerp(A.R, B.R, Alpha),
			FMath::Lerp(A.G, B.G, Alpha),
			FMath::Lerp(A.B, B.B, Alpha),
			FMath::Lerp(A.A, B.A, Alpha));
	}

	FVector PositiveSize(const FVector& Size)
	{
		return FVector(
			FMath::Max(Size.X, 0.02),
			FMath::Max(Size.Y, 0.02),
			FMath::Max(Size.Z, 0.02));
	}

	UMaterialInterface* LoadTemplate(const TCHAR* Path, TWeakObjectPtr<UMaterialInterface>& Cache)
	{
		if (!Cache.IsValid())
		{
			Cache = LoadObject<UMaterialInterface>(nullptr, Path);
		}
		return Cache.Get();
	}
}

namespace CosmVesselVisuals
{
	UStaticMesh* LoadShapeMesh(ECosmPartShape Shape)
	{
		static TWeakObjectPtr<UStaticMesh> Cache[5];
		const int32 Slot = FMath::Clamp(static_cast<int32>(Shape), 0, 4);
		if (UStaticMesh* Cached = Cache[Slot].Get())
		{
			return Cached;
		}
		const TCHAR* Path = TEXT("/Engine/BasicShapes/Cylinder.Cylinder");
		switch (Shape)
		{
		case ECosmPartShape::Cone:
			Path = TEXT("/Engine/BasicShapes/Cone.Cone");
			break;
		case ECosmPartShape::Cube:
		case ECosmPartShape::Wing:
			Path = TEXT("/Engine/BasicShapes/Cube.Cube");
			break;
		case ECosmPartShape::Sphere:
			Path = TEXT("/Engine/BasicShapes/Sphere.Sphere");
			break;
		case ECosmPartShape::Cylinder:
		default:
			break;
		}
		UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, Path);
		Cache[Slot] = Mesh;
		return Mesh;
	}

	bool IsDefaultTint(const FLinearColor& Color)
	{
		return Color.Equals(DefaultTint, 0.01f);
	}

	FLinearColor ResolveBaseColor(const UPartDefinition& Part)
	{
		if (!IsDefaultTint(Part.Visual.Tint))
		{
			return Part.Visual.Tint;
		}
		const uint32 Hash = GetTypeHash(Part.PartId);
		if (Part.HasEngine())
		{
			if (Part.Tank.CapacityKg > 0.0)
			{
				return FLinearColor(0.80f, 0.80f, 0.77f, 1.0f);
			}
			static const FLinearColor EngineColors[] = {
				FLinearColor(0.28f, 0.30f, 0.34f, 1.0f),
				FLinearColor(0.32f, 0.31f, 0.30f, 1.0f),
				FLinearColor(0.25f, 0.28f, 0.31f, 1.0f)
			};
			return EngineColors[Hash % UE_ARRAY_COUNT(EngineColors)];
		}
		if (Part.bHeatShield)
		{
			return FLinearColor(0.42f, 0.30f, 0.20f, 1.0f);
		}
		if (Part.bIsCommand)
		{
			static const FLinearColor PodColors[] = {
				FLinearColor(0.84f, 0.86f, 0.88f, 1.0f),
				FLinearColor(0.80f, 0.83f, 0.86f, 1.0f),
				FLinearColor(0.86f, 0.84f, 0.80f, 1.0f)
			};
			return PodColors[Hash % UE_ARRAY_COUNT(PodColors)];
		}
		if (Part.HasTank())
		{
			static const FLinearColor TankColors[] = {
				FLinearColor(0.72f, 0.74f, 0.77f, 1.0f),
				FLinearColor(0.62f, 0.68f, 0.75f, 1.0f),
				FLinearColor(0.78f, 0.78f, 0.74f, 1.0f),
				FLinearColor(0.54f, 0.63f, 0.72f, 1.0f)
			};
			return TankColors[Hash % UE_ARRAY_COUNT(TankColors)];
		}
		if (Part.bSolar)
		{
			return FLinearColor(0.22f, 0.32f, 0.48f, 1.0f);
		}
		if (Part.bDecoupler)
		{
			return FLinearColor(0.62f, 0.58f, 0.50f, 1.0f);
		}
		if (Part.bFairing)
		{
			return FLinearColor(0.78f, 0.80f, 0.82f, 1.0f);
		}
		if (Part.bParachute)
		{
			return FLinearColor(0.75f, 0.42f, 0.24f, 1.0f);
		}
		if (Part.bLandingLeg || Part.bStrut)
		{
			return FLinearColor(0.40f, 0.43f, 0.47f, 1.0f);
		}
		switch (Part.Category)
		{
		case EPartCategory::Wing:
			return FLinearColor(0.58f, 0.61f, 0.65f, 1.0f);
		case EPartCategory::Utility:
			if (Part.BatteryEC > 0.0)
			{
				return FLinearColor(0.36f, 0.46f, 0.40f, 1.0f);
			}
			return FLinearColor(0.40f, 0.52f, 0.60f, 1.0f);
		case EPartCategory::Science:
			return FLinearColor(0.80f, 0.84f, 0.86f, 1.0f);
		case EPartCategory::Structure:
		default:
			return FLinearColor(0.56f, 0.59f, 0.63f, 1.0f);
		}
	}

	EStyle ResolveBaseStyle(const UPartDefinition& Part)
	{
		if (Part.bHeatShield)
		{
			return EStyle::HeatShield;
		}
		if (Part.HasEngine())
		{
			return Part.Tank.CapacityKg > 0.0 ? EStyle::Painted : EStyle::Metal;
		}
		if (Part.bSolar)
		{
			return EStyle::Solar;
		}
		if (Part.bParachute)
		{
			return EStyle::Foil;
		}
		if (Part.bDecoupler || Part.bFairing || Part.bIsCommand
			|| Part.Category == EPartCategory::FuelTank || Part.Category == EPartCategory::Wing)
		{
			return EStyle::Painted;
		}
		return EStyle::Metal;
	}

	FTransform GetBaseTransform(const UPartDefinition& Part, const FTransform& InstanceTransform)
	{
		FTransform Out = InstanceTransform;
		const FVector PivotCm = Part.GetVisualPivotCm();
		if (!PivotCm.IsNearlyZero())
		{
			Out.AddToTranslation(InstanceTransform.GetRotation().RotateVector(PivotCm));
		}
		return Out;
	}

	void ComposePartLayers(
		const UPartDefinition& Part,
		const FTransform& InstanceTransform,
		TArray<FLayer>& OutLayers)
	{
		OutLayers.Reset();
		UStaticMesh* Mesh = Part.Visual.Mesh.LoadSynchronous();
		if (!Mesh)
		{
			Mesh = LoadShapeMesh(Part.Visual.Shape);
		}
		if (!Mesh)
		{
			return;
		}

		FLayer Base;
		Base.Mesh = Mesh;
		Base.Transform = GetBaseTransform(Part, InstanceTransform);
		Base.Color = ResolveBaseColor(Part);
		Base.Style = ResolveBaseStyle(Part);
		Base.bBase = true;
		OutLayers.Add(Base);

		if (!Part.Visual.Mesh.IsNull())
		{
			return;
		}

		const FQuat Rotation = InstanceTransform.GetRotation();
		const FVector Origin = Base.Transform.GetLocation();
		const FVector Size = PositiveSize(Part.GetVisualScaleM());
		const FLinearColor BaseColor = Base.Color;
		const FLinearColor Dark = Shade(BaseColor, 0.50f);
		const FLinearColor BandColor = Mix(Shade(BaseColor, 0.68f), FLinearColor(0.72f, 0.76f, 0.82f, 1.0f), 0.28f);
		const FLinearColor DarkMetal(0.16f, 0.17f, 0.20f, 1.0f);
		const FLinearColor HotMetal(0.09f, 0.09f, 0.11f, 1.0f);
		const FLinearColor Amber(0.95f, 0.62f, 0.12f, 1.0f);
		const FLinearColor WindowBlue(0.10f, 0.42f, 0.68f, 1.0f);
		const FLinearColor SolarBlue(0.06f, 0.20f, 0.46f, 1.0f);
		const FLinearColor StatusGreen(0.16f, 0.90f, 0.38f, 1.0f);

		auto AddLayer = [&OutLayers, &Rotation, &Origin](
			ECosmPartShape Shape,
			const FVector& OffsetM,
			const FVector& ScaleM,
			const FLinearColor& Color,
			EStyle Style,
			const FQuat& LocalRotation = FQuat::Identity)
		{
			UStaticMesh* LayerMesh = LoadShapeMesh(Shape);
			if (!LayerMesh)
			{
				return;
			}
			FLayer Layer;
			Layer.Mesh = LayerMesh;
			Layer.Transform = FTransform(
				Rotation * LocalRotation,
				Origin + Rotation.RotateVector(OffsetM * 100.0),
				PositiveSize(ScaleM));
			Layer.Color = Color;
			Layer.Style = Style;
			Layer.bBase = false;
			OutLayers.Add(Layer);
		};

		if (Part.bHeatShield)
		{
			AddLayer(ECosmPartShape::Cylinder,
				FVector(0.0, 0.0, -Size.Z * 0.42),
				FVector(Size.X * 0.98, Size.Y * 0.98, FMath::Max(0.05, Size.Z * 0.16)),
				HotMetal, EStyle::HeatShield);
		}

		if (Part.HasEngine())
		{
			const bool bSRB = Part.Tank.CapacityKg > 0.0;
			const double BandHeight = FMath::Clamp(Size.Z * 0.035, 0.05, 0.12);
			if (bSRB)
			{
				AddLayer(ECosmPartShape::Cylinder,
					FVector(0.0, 0.0, Size.Z * 0.34),
					FVector(Size.X * 1.03, Size.Y * 1.03, BandHeight),
					BandColor, EStyle::Metal);
				AddLayer(ECosmPartShape::Cylinder,
					FVector(0.0, 0.0, -Size.Z * 0.34),
					FVector(Size.X * 1.03, Size.Y * 1.03, BandHeight),
					BandColor, EStyle::Metal);
				AddLayer(ECosmPartShape::Cylinder,
					FVector(0.0, 0.0, -Size.Z * 0.44),
					FVector(Size.X * 0.82, Size.Y * 0.82, Size.Z * 0.16),
					HotMetal, EStyle::EngineMetal);
			}
			else
			{
				AddLayer(ECosmPartShape::Cylinder,
					FVector(0.0, 0.0, -Size.Z * 0.43),
					FVector(Size.X * 0.74, Size.Y * 0.74, Size.Z * 0.22),
					HotMetal, EStyle::HeatShield);
				AddLayer(ECosmPartShape::Cylinder,
					FVector(0.0, 0.0, Size.Z * 0.34),
					FVector(Size.X * 0.78, Size.Y * 0.78, Size.Z * 0.10),
					DarkMetal, EStyle::EngineMetal);
			}
		}
		else if (Part.HasTank() && !Part.bDecoupler && !Part.bFairing && !Part.bStrut
			&& Part.Category == EPartCategory::FuelTank
			&& Part.Visual.Shape == ECosmPartShape::Cylinder)
		{
			const double BandHeight = FMath::Clamp(Size.Z * 0.035, 0.045, 0.11);
			AddLayer(ECosmPartShape::Cylinder,
				FVector(0.0, 0.0, Size.Z * 0.37),
				FVector(Size.X * 1.035, Size.Y * 1.035, BandHeight),
				BandColor, EStyle::Metal);
			AddLayer(ECosmPartShape::Cylinder,
				FVector(0.0, 0.0, -Size.Z * 0.37),
				FVector(Size.X * 1.035, Size.Y * 1.035, BandHeight),
				BandColor, EStyle::Metal);
		}

		if (Part.bIsCommand && !Part.HasEngine())
		{
			const double WindowZ = Part.Visual.Shape == ECosmPartShape::Sphere
				? Size.Z * 0.04 : Size.Z * 0.10;
			AddLayer(ECosmPartShape::Cylinder,
				FVector(0.0, 0.0, WindowZ),
				FVector(Size.X * 1.02, Size.Y * 1.02, FMath::Max(0.06, Size.Z * 0.09)),
				WindowBlue, EStyle::Glass);
			AddLayer(ECosmPartShape::Cube,
				FVector(Size.X * 0.43, 0.0, Size.Z * 0.02),
				FVector(Size.X * 0.10, Size.Y * 0.30, Size.Z * 0.24),
				DarkMetal, EStyle::Metal);
			AddLayer(ECosmPartShape::Cylinder,
				FVector(0.0, 0.0, -Size.Z * 0.40),
				FVector(Size.X * 0.84, Size.Y * 0.84, FMath::Max(0.04, Size.Z * 0.06)),
				Dark, EStyle::Metal);
		}

		if (Part.bDecoupler)
		{
			AddLayer(ECosmPartShape::Cylinder,
				FVector::ZeroVector,
				FVector(Size.X * 1.08, Size.Y * 1.08, FMath::Max(0.07, Size.Z * 0.34)),
				Amber, EStyle::Accent);
			AddLayer(ECosmPartShape::Cylinder,
				FVector::ZeroVector,
				FVector(Size.X * 1.10, Size.Y * 1.10, FMath::Max(0.03, Size.Z * 0.10)),
				HotMetal, EStyle::Metal);
		}

		if (Part.bFairing)
		{
			AddLayer(ECosmPartShape::Cylinder,
				FVector(0.0, 0.0, -Size.Z * 0.38),
				FVector(Size.X * 1.02, Size.Y * 1.02, FMath::Max(0.05, Size.Z * 0.06)),
				Amber, EStyle::Accent);
		}

		if (Part.bParachute)
		{
			AddLayer(ECosmPartShape::Cylinder,
				FVector(0.0, 0.0, Size.Z * 0.16),
				FVector(Size.X * 0.82, Size.Y * 0.82, FMath::Max(0.06, Size.Z * 0.22)),
				FLinearColor(0.88f, 0.40f, 0.16f, 1.0f), EStyle::Foil);
		}

		if (Part.bSolar)
		{
			AddLayer(ECosmPartShape::Cube,
				FVector(0.0, 0.0, Size.Z * 0.5 + 0.007),
				FVector(Size.X * 0.86, Size.Y * 0.86, 0.014),
				SolarBlue, EStyle::Solar);
			AddLayer(ECosmPartShape::Cube,
				FVector(0.0, 0.0, Size.Z * 0.5 + 0.010),
				FVector(Size.X * 0.06, Size.Y * 0.86, 0.016),
				DarkMetal, EStyle::Metal);
		}

		if (Part.bLandingLeg)
		{
			AddLayer(ECosmPartShape::Cylinder,
				FVector(0.0, 0.0, -Size.Z * 0.5 - 0.03),
				FVector(Size.X * 0.95, Size.Y * 0.95, 0.06),
				DarkMetal, EStyle::Metal);
		}

		if (Part.BatteryEC > 0.0 && !Part.bIsCommand && !Part.bSolar)
		{
			AddLayer(ECosmPartShape::Cube,
				FVector(0.0, 0.0, Size.Z * 0.5 + 0.007),
				FVector(Size.X * 0.45, Size.Y * 0.12, 0.014),
				StatusGreen, EStyle::Emissive);
		}

		if (!Part.DockingSize.IsNone())
		{
			AddLayer(ECosmPartShape::Cylinder,
				FVector(0.0, 0.0, Size.Z * 0.45),
				FVector(Size.X * 0.90, Size.Y * 0.90, FMath::Max(0.04, Size.Z * 0.08)),
				Amber, EStyle::Accent);
		}

		if (Part.Category == EPartCategory::Wing)
		{
			AddLayer(ECosmPartShape::Cube,
				FVector(0.0, 0.0, Size.Z * 0.42),
				FVector(Size.X * 1.02, Size.Y * 0.96, FMath::Max(0.03, Size.Z * 0.07)),
				Shade(BaseColor, 0.55f), EStyle::Metal);
		}
	}

	UMaterialInterface* GetStyleTemplate(EStyle Style, bool bForInstancing)
	{
		static TWeakObjectPtr<UMaterialInterface> Basic;
		static TWeakObjectPtr<UMaterialInterface> Emissive;
		const bool bUseEmissive =
			Style == EStyle::Glass || Style == EStyle::Solar || Style == EStyle::Emissive;
		// The engine emissive helper material is authored without the
		// InstancedStaticMeshes usage flag. Batches fall back to the lit shape
		// material (still tinted) instead of triggering a missing-usage warning;
		// single-mesh highlights, ghosts and flight details keep the emissive look.
		if (bUseEmissive && !bForInstancing)
		{
			return LoadTemplate(
				TEXT("/Engine/EngineMaterials/EmissiveMeshMaterial.EmissiveMeshMaterial"), Emissive);
		}
		return LoadTemplate(
			TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"), Basic);
	}

	UMaterialInstanceDynamic* CreateStyleMaterial(
		UObject* Outer, EStyle Style, const FLinearColor& Color, bool bForInstancing)
	{
		UMaterialInterface* Template = GetStyleTemplate(Style, bForInstancing);
		if (!Template)
		{
			return nullptr;
		}
		UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(Template, Outer);
		if (!Material)
		{
			return nullptr;
		}
		FLinearColor Final = Clamped(Color);
		switch (Style)
		{
		case EStyle::EngineMetal:
			Final = Shade(Final, 0.82f);
			break;
		case EStyle::HeatShield:
			Final = Shade(Final, 0.62f);
			break;
		case EStyle::Metal:
			Final = Shade(Final, 0.92f);
			break;
		default:
			break;
		}
		Material->SetVectorParameterValue(TEXT("Color"), Final);
		return Material;
	}

	FLinearColor Shade(const FLinearColor& Color, float Factor)
	{
		return Clamped(FLinearColor(
			Color.R * Factor, Color.G * Factor, Color.B * Factor, Color.A));
	}

	const TCHAR* StyleLabel(EStyle Style)
	{
		switch (Style)
		{
		case EStyle::Metal: return TEXT("Metal");
		case EStyle::EngineMetal: return TEXT("EngineMetal");
		case EStyle::HeatShield: return TEXT("HeatShield");
		case EStyle::Foil: return TEXT("Foil");
		case EStyle::Glass: return TEXT("Glass");
		case EStyle::Solar: return TEXT("Solar");
		case EStyle::Accent: return TEXT("Accent");
		case EStyle::Emissive: return TEXT("Emissive");
		case EStyle::Painted:
		default: return TEXT("Painted");
		}
	}
}
