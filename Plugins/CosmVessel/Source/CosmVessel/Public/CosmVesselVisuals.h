#pragma once

#include "CoreMinimal.h"
#include "CosmVesselTypes.h"

class UMaterialInstanceDynamic;
class UMaterialInterface;
class UStaticMesh;

/**
 * Pure visual composition for catalog/demo parts.
 *
 * The physics/aero/attachment data in UPartDefinition is never read or
 * modified here beyond visual dimensions: this module only decides which
 * meshes, colours and material styles describe a part on screen. VAB preview
 * and flight visuals consume the same layer list so the hangar matches the
 * launched craft.
 */
namespace CosmVesselVisuals
{
	enum class EStyle : uint8
	{
		Painted,
		Metal,
		EngineMetal,
		HeatShield,
		Foil,
		Glass,
		Solar,
		Accent,
		Emissive
	};

	struct FLayer
	{
		UStaticMesh* Mesh = nullptr;
		/** Craft/part-local transform in centimetres, scale in metres. */
		FTransform Transform = FTransform::Identity;
		FLinearColor Color = FLinearColor::White;
		EStyle Style = EStyle::Painted;
		bool bBase = false;
	};

	struct FCosmStyleSpec
	{
		EStyle Style = EStyle::Painted;
		FName Token;
		FName MaterialId;
	};

	COSMVESSEL_API UStaticMesh* LoadShapeMesh(ECosmPartShape Shape);
	/**
	 * Fairing kit meshes generated at runtime (cached, transient). Interface
	 * rings are hollow anchor rings; section meshes contain all petals of the
	 * configured count; petal meshes are single released pieces.
	 */
	COSMVESSEL_API UStaticMesh* GetFairingRingMesh();
	COSMVESSEL_API UStaticMesh* GetFairingSectionMesh(ECosmFairingPartRole Role, int32 Petals);
	COSMVESSEL_API UStaticMesh* GetFairingPetalMesh(ECosmFairingPartRole Role, int32 Petals);
	/**
	 * Lofted shell for a custom vertical fairing profile (metres in, local cm
	 * mesh; identity layer scale). SinglePetal >= 0 builds only that one petal
	 * sector (used for jettisoned shroud debris).
	 */
	COSMVESSEL_API UStaticMesh* GetFairingProfileMesh(
		const TArray<FCosmFairingProfileRing>& Rings, int32 Petals, int32 SinglePetal = INDEX_NONE);
	/** Base mesh for any placed part, including configurable fairing kit parts. */
	COSMVESSEL_API UStaticMesh* GetPartBaseMesh(
		const UPartDefinition& Part, const FCosmFairingConfig* FairingConfig = nullptr);
	/** Fairing layer composition (ring + legacy shroud, or a full petal-count section). */
	COSMVESSEL_API void ComposeFairingLayers(
		const UPartDefinition& Part, const FTransform& InstanceTransform,
		const FCosmFairingConfig* FairingConfig, TArray<FLayer>& OutLayers);
	/** Map a legacy EStyle to the ART_DIRECTION token/material id. */
	COSMVESSEL_API FCosmStyleSpec GetStyleSpec(EStyle Style);
	/** Query a palette/signal/world token from ART_DIRECTION.md. */
	COSMVESSEL_API FLinearColor GetArtColorToken(
		FName Token, const FLinearColor& Fallback = FLinearColor(0.5f, 0.5f, 0.5f, 1.0f));
	COSMVESSEL_API bool IsDefaultTint(const FLinearColor& Color);
	COSMVESSEL_API FLinearColor ResolveBaseColor(const UPartDefinition& Part);
	COSMVESSEL_API EStyle ResolveBaseStyle(const UPartDefinition& Part);
	/** Instance transform with the authored pivot correction applied. */
	COSMVESSEL_API FTransform GetBaseTransform(
		const UPartDefinition& Part, const FTransform& InstanceTransform);
	/** Base transform with per-instance customization (landing leg deploy swing). */
	COSMVESSEL_API FTransform GetCustomizedBaseTransform(
		const UPartDefinition& Part, const FTransform& InstanceTransform,
		const FCosmPartCustomization* Customization);
	/**
	 * Build the visual layers for one placed part. Layer 0 is always the base
	 * mesh (custom Visual.Mesh or stock primitive); subsequent layers are
	 * fallback details, optional mounting hardware, fairing profile shells, or
	 * the engine closure shroud.
	 */
	COSMVESSEL_API void ComposePartLayers(
		const UPartDefinition& Part,
		const FTransform& InstanceTransform,
		TArray<FLayer>& OutLayers,
		const FCosmFairingConfig* FairingConfig = nullptr,
		const FCosmPartCustomization* Customization = nullptr);
	COSMVESSEL_API UMaterialInterface* GetStyleTemplate(EStyle Style, bool bForInstancing = false);
	COSMVESSEL_API UMaterialInstanceDynamic* CreateStyleMaterial(
		UObject* Outer, EStyle Style, const FLinearColor& Color, bool bForInstancing = false);
	COSMVESSEL_API FLinearColor Shade(const FLinearColor& Color, float Factor);
	COSMVESSEL_API const TCHAR* StyleLabel(EStyle Style);
}
