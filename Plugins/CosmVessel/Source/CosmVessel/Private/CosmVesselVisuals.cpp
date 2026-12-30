#include "CosmVesselVisuals.h"

#include "CosmFairing.h"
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
	FCosmStyleSpec GetStyleSpec(EStyle Style)
	{
		switch (Style)
		{
		case EStyle::Metal:
			return {Style, FName(TEXT("Cosm.Surface.BareMetal")), FName(TEXT("M_Cosm_BareMetal"))};
		case EStyle::EngineMetal:
			return {Style, FName(TEXT("Cosm.Surface.EngineAlloy")), FName(TEXT("M_Cosm_EngineAlloy"))};
		case EStyle::HeatShield:
			return {Style, FName(TEXT("Cosm.Surface.HeatShield")), FName(TEXT("M_Cosm_HeatShield"))};
		case EStyle::Foil:
			return {Style, FName(TEXT("Cosm.Surface.Foil")), FName(TEXT("M_Cosm_Foil"))};
		case EStyle::Glass:
			return {Style, FName(TEXT("Cosm.Surface.Glass")), FName(TEXT("M_Cosm_Glass"))};
		case EStyle::Solar:
			return {Style, FName(TEXT("Cosm.Surface.Solar")), FName(TEXT("M_Cosm_Solar"))};
		case EStyle::Accent:
			return {Style, FName(TEXT("Cosm.Surface.Accent")), FName(TEXT("M_Cosm_Accent"))};
		case EStyle::Emissive:
			return {Style, FName(TEXT("Cosm.Signal.Emissive")), FName(TEXT("M_Cosm_Emissive"))};
		case EStyle::Painted:
		default:
			return {EStyle::Painted, FName(TEXT("Cosm.Surface.Painted")), FName(TEXT("M_Cosm_Painted"))};
		}
	}

	FLinearColor GetArtColorToken(FName Token, const FLinearColor& Fallback)
	{
		struct FTokenRow
		{
			const TCHAR* Name;
			FColor SRGB;
		};
		static const FTokenRow Rows[] = {
			// Manufactured tokens.
			{TEXT("Hull.CeramicWhite"), FColor(0xD8, 0xD5, 0xCA)},
			{TEXT("Hull.Silver"), FColor(0xA8, 0xB0, 0xB6)},
			{TEXT("Hull.SteelBlue"), FColor(0x59, 0x64, 0x6F)},
			{TEXT("Metal.Gunmetal"), FColor(0x2E, 0x32, 0x38)},
			{TEXT("Metal.ScorchedBronze"), FColor(0x6B, 0x5A, 0x45)},
			{TEXT("Metal.DarkAlloy"), FColor(0x45, 0x4A, 0x50)},
			{TEXT("Shield.Carbon"), FColor(0x4A, 0x3F, 0x35)},
			{TEXT("Foil.Gold"), FColor(0xC9, 0xA3, 0x4E)},
			{TEXT("Solar.DeepBlue"), FColor(0x1B, 0x3A, 0x66)},
			{TEXT("Solar.Frame"), FColor(0x8B, 0x94, 0x9C)},
			{TEXT("Accent.Amber"), FColor(0xE0, 0xA1, 0x26)},
			{TEXT("Status.Green"), FColor(0x65, 0xC7, 0x7A)},
			{TEXT("Signal.Cyan"), FColor(0x58, 0xC7, 0xD8)},
			{TEXT("Rubber.Dark"), FColor(0x1B, 0x1D, 0x21)},
			{TEXT("Glass.Window"), FColor(0x1D, 0x5A, 0x80)},
			// Interaction / signal tokens.
			{TEXT("Signal.Select"), FColor(0xFF, 0xD8, 0x3D)},
			{TEXT("Signal.Hover"), FColor(0x60, 0xD2, 0xFF)},
			{TEXT("Signal.Symmetry"), FColor(0x3B, 0xE8, 0xA6)},
			{TEXT("Signal.Node"), FColor(0x66, 0xFF, 0x80)},
			{TEXT("Signal.GhostAttach"), FColor(0x2C, 0xF2, 0x85)},
			{TEXT("Signal.GhostFree"), FColor(0xFF, 0xB2, 0x38)},
			{TEXT("Signal.GhostInvalid"), FColor(0xFF, 0x3B, 0x2E)},
			{TEXT("Signal.Danger"), FColor(0xD1, 0x4B, 0x2C)},
			{TEXT("Signal.Warning"), FColor(0xE0, 0xA1, 0x26)},
			// Natural/world tokens reserved for planet materials and lookdev.
			{TEXT("World.OceanDeep"), FColor(0x1C, 0x3A, 0x48)},
			{TEXT("World.OceanShelf"), FColor(0x3C, 0x7A, 0x88)},
			{TEXT("World.SandWet"), FColor(0x9B, 0x8D, 0x70)},
			{TEXT("World.SandDry"), FColor(0xB8, 0xA9, 0x87)},
			{TEXT("World.Rock"), FColor(0x6B, 0x68, 0x62)},
			{TEXT("World.RockCliff"), FColor(0x45, 0x48, 0x4B)},
			{TEXT("World.Snow"), FColor(0xD9, 0xDE, 0xE2)},
			{TEXT("World.Ice"), FColor(0xAF, 0xC5, 0xD0)},
			{TEXT("World.Regolith"), FColor(0x8E, 0x97, 0x9E)},
			{TEXT("World.CraterRim"), FColor(0xB2, 0xA6, 0x9A)},
			{TEXT("World.Basalt"), FColor(0x35, 0x37, 0x3A)},
			{TEXT("World.Ash"), FColor(0x5B, 0x51, 0x4A)}
		};
		static TMap<FName, FLinearColor> Tokens;
		if (Tokens.IsEmpty())
		{
			for (const FTokenRow& Row : Rows)
			{
				Tokens.Add(FName(Row.Name), FLinearColor::FromSRGBColor(Row.SRGB));
			}
		}
		if (const FLinearColor* Found = Tokens.Find(Token))
		{
			return *Found;
		}
		return Fallback;
	}

	UStaticMesh* LoadShapeMesh(ECosmPartShape Shape)
	{
		static TWeakObjectPtr<UStaticMesh> Cache[6];
		const int32 Slot = FMath::Clamp(static_cast<int32>(Shape), 0, 5);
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
		case ECosmPartShape::Aircraft:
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
		auto Token = [](const TCHAR* Name)
		{
			return GetArtColorToken(FName(Name));
		};
		if (CosmFairing::IsRing(&Part))
		{
			return Token(TEXT("Hull.Silver"));
		}
		if (CosmFairing::IsSection(&Part))
		{
			return Token(TEXT("Hull.CeramicWhite"));
		}
		const uint32 Hash = GetTypeHash(Part.PartId);
		if (Part.HasEngine())
		{
			if (Part.Tank.CapacityKg > 0.0)
			{
				return Token(TEXT("Hull.CeramicWhite"));
			}
			static const TCHAR* EngineTokens[] = {
				TEXT("Metal.Gunmetal"),
				TEXT("Metal.ScorchedBronze"),
				TEXT("Metal.DarkAlloy")
			};
			return Token(EngineTokens[Hash % UE_ARRAY_COUNT(EngineTokens)]);
		}
		if (Part.bHeatShield)
		{
			return Token(TEXT("Shield.Carbon"));
		}
		if (Part.bIsCommand)
		{
			static const TCHAR* PodTokens[] = {
				TEXT("Hull.CeramicWhite"),
				TEXT("Hull.Silver"),
				TEXT("Hull.CeramicWhite")
			};
			return Token(PodTokens[Hash % UE_ARRAY_COUNT(PodTokens)]);
		}
		if (Part.HasTank())
		{
			static const TCHAR* TankTokens[] = {
				TEXT("Hull.Silver"),
				TEXT("Hull.SteelBlue"),
				TEXT("Hull.CeramicWhite")
			};
			return Token(TankTokens[Hash % UE_ARRAY_COUNT(TankTokens)]);
		}
		if (Part.bSolar)
		{
			return Token(TEXT("Hull.SteelBlue"));
		}
		if (Part.bDecoupler)
		{
			return Token(TEXT("Hull.SteelBlue"));
		}
		if (Part.bFairing)
		{
			return Token(TEXT("Hull.CeramicWhite"));
		}
		if (Part.bParachute)
		{
			return Token(TEXT("Accent.Amber"));
		}
		if (Part.bLandingLeg || Part.bStrut)
		{
			return Token(TEXT("Metal.DarkAlloy"));
		}
		switch (Part.Category)
		{
		case EPartCategory::Wing:
			return Token(TEXT("Hull.Silver"));
		case EPartCategory::Utility:
			return Token(TEXT("Hull.SteelBlue"));
		case EPartCategory::Science:
			return Token(TEXT("Hull.CeramicWhite"));
		case EPartCategory::Structure:
		default:
			return Token(TEXT("Hull.SteelBlue"));
		}
	}

	EStyle ResolveBaseStyle(const UPartDefinition& Part)
	{
		if (CosmFairing::IsRing(&Part))
		{
			return EStyle::Metal;
		}
		if (CosmFairing::IsSection(&Part))
		{
			return EStyle::Painted;
		}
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

	FTransform GetCustomizedBaseTransform(
		const UPartDefinition& Part, const FTransform& InstanceTransform,
		const FCosmPartCustomization* Customization)
	{
		FTransform Out = GetBaseTransform(Part, InstanceTransform);
		if (!Customization || !Part.bLandingLeg || Customization->LegDeployAngleDeg <= 0.01)
		{
			return Out;
		}
		// Swing the whole leg (and its foot layer) around the top pivot (+Z half height).
		const double AngleDeg = FMath::Clamp(Customization->LegDeployAngleDeg, 0.0, 75.0);
		const FQuat Rot = Out.GetRotation();
		const FVector PivotCm(0.0, 0.0, Part.Physics.SizeM.Z * 50.0);
		const FQuat Swing(FVector(0.0, 1.0, 0.0), FMath::DegreesToRadians(AngleDeg));
		const FQuat NewRot = Rot * Swing;
		const FVector NewLoc = Out.GetLocation() + Rot.RotateVector(PivotCm) - NewRot.RotateVector(PivotCm);
		return FTransform(NewRot, NewLoc, Out.GetScale3D());
	}

	void ComposePartLayers(
		const UPartDefinition& Part,
		const FTransform& InstanceTransform,
		TArray<FLayer>& OutLayers,
		const FCosmFairingConfig* FairingConfig,
		const FCosmPartCustomization* Customization)
	{
		OutLayers.Reset();
		if (CosmFairing::IsFairingPart(&Part))
		{
			ComposeFairingLayers(Part, InstanceTransform, FairingConfig, OutLayers);
			if (!OutLayers.IsEmpty())
			{
				return;
			}
		}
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
		Base.Transform = GetCustomizedBaseTransform(Part, InstanceTransform, Customization);
		Base.Color = ResolveBaseColor(Part);
		Base.Style = ResolveBaseStyle(Part);
		Base.bBase = true;
		OutLayers.Add(Base);

		// Engine closure shroud: procedural boattail collar around the top of the
		// engine, connecting visually to the part mounted above it.
		if (Customization && Customization->bClosureShroud && Part.HasEngine())
		{
			const double RadiusM = Part.Physics.SizeM.X * 0.5;
			const double LengthM = Customization->ClosureShroudLengthM > 0.05
				? FMath::Min(Customization->ClosureShroudLengthM, Part.Physics.SizeM.Z)
				: FMath::Min(0.65, FMath::Max(0.20, Part.Physics.SizeM.Z * 0.32));
			if (RadiusM > 0.05 && LengthM > 0.05)
			{
				TArray<FCosmFairingProfileRing> Rings;
				FCosmFairingProfileRing Low; Low.HeightM = 0.0; Low.RadiusM = RadiusM * 0.74;
				FCosmFairingProfileRing Mid; Mid.HeightM = LengthM * 0.55; Mid.RadiusM = RadiusM * 0.93;
				FCosmFairingProfileRing Top; Top.HeightM = LengthM; Top.RadiusM = RadiusM * 1.07;
				Rings.Add(Low); Rings.Add(Mid); Rings.Add(Top);
				if (UStaticMesh* ShroudMesh = GetFairingProfileMesh(Rings, 4))
				{
					const FQuat Rot = Base.Transform.GetRotation();
					const FVector BaseLoc = Base.Transform.GetLocation()
						+ Rot.RotateVector(FVector(0.0, 0.0, (Part.Physics.SizeM.Z * 0.5 - LengthM) * 100.0));
					FLayer Shroud;
					Shroud.Mesh = ShroudMesh;
					Shroud.Transform = FTransform(Rot, BaseLoc, FVector::OneVector);
					Shroud.Color = GetArtColorToken(TEXT("Metal.Gunmetal"), FLinearColor(0.32f, 0.35f, 0.39f, 1.0f));
					Shroud.Style = EStyle::Metal;
					Shroud.bBase = false;
					OutLayers.Add(Shroud);
				}
			}
		}

		if (!Part.Visual.Mesh.IsNull())
		{
			return;
		}

		const FQuat Rotation = Base.Transform.GetRotation();
		const FVector Origin = Base.Transform.GetLocation();
		const FVector Size = PositiveSize(Part.GetVisualScaleM());
		const FLinearColor BaseColor = Base.Color;
		const FLinearColor Dark = Shade(BaseColor, 0.50f);
		const FLinearColor BandColor = Mix(Shade(BaseColor, 0.68f),
			GetArtColorToken(TEXT("Solar.Frame")), 0.28f);
		const FLinearColor DarkMetal = GetArtColorToken(TEXT("Metal.DarkAlloy"));
		const FLinearColor HotMetal = GetArtColorToken(TEXT("Metal.Gunmetal"));
		const FLinearColor Amber = GetArtColorToken(TEXT("Accent.Amber"));
		const FLinearColor WindowBlue = GetArtColorToken(TEXT("Glass.Window"));
		const FLinearColor SolarBlue = GetArtColorToken(TEXT("Solar.DeepBlue"));
		const FLinearColor StatusGreen = GetArtColorToken(TEXT("Status.Green"));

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
				Amber, EStyle::Foil);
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
