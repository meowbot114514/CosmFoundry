#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "CosmOrbitalTypes.h"
#include "CosmVabHangar.generated.h"

class UStaticMesh;
class UStaticMeshComponent;
class USceneComponent;
class UPointLightComponent;
class UPostProcessComponent;

/**
 * Procedural VAB hangar. Enclosed room so it can be spawned in orbit without
 * showing the planet through the walls. +Z is the local "up" of the pad.
 */
UCLASS()
class COSMFOUNDRY_API ACosmVabHangar : public AActor
{
	GENERATED_BODY()

public:
	ACosmVabHangar();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

	void BuildHangar();

	/** Number of base/hangar light components (QA/diagnostics). */
	int32 GetLightCount() const { return Lights.Num(); }

	/**
	 * Pin the shed to a body frame. Used by the persistent Equator Base and
	 * by a hangar kept after launch: the planet keeps coasting on rails, so a
	 * static world-space shed would otherwise be left behind within seconds.
	 */
	void SetBodyAnchor(
		const FCosmBodyHandle& Body,
		const FVector& InBodyRelPosM,
		const FQuat& InBodyRelRot);

	/** Ray from body centre onto the pad deck, in metres, independent of mesh LOD. */
	bool PadRadiusAt(FCosmBodyHandle Body, const FQuat& BodyRotation, const FVector& RadialUnit, double& OutRadiusM, FVector* OutNormal = nullptr) const;

	/** Ray from body centre onto the horizontal runway deck, in metres. */
	bool RunwayRadiusAt(FCosmBodyHandle Body, const FQuat& BodyRotation, const FVector& RadialUnit, double& OutRadiusM, FVector* OutNormal = nullptr) const;

	/**
	 * Runway geometry in hangar-local metres: a 900 m paved strip starting at
	 * the apron edge and running along +X away from the open hangar front.
	 * The aircraft spawn point sits RunwaySpawnXM past the hangar origin.
	 */
	static constexpr double RunwayStartXM = 330.0;
	static constexpr double RunwayEndXM = 1230.0;
	static constexpr double RunwayHalfWidthM = 22.5;
	static constexpr double RunwayTopZM = 0.50;
	static constexpr double RunwaySpawnXM = 375.0;

	/** 0 = closed, 1 = open. */
	void SetDoorOpen(float Alpha);
	/** 0 = raised, 1 = lowered by one meter. */
	void SetPlatformLowered(float Alpha);

	USceneComponent* GetCraftRoot() const { return CraftRoot; }
	FVector GetCraftWorldLocation() const;
	FRotator GetHangarRotation() const;

	/** Pad outside the open front, local +X. */
	void GetLaunchPadWorld(
		FVector& OutLoc, FVector& OutUp, FVector& OutForward) const;

	/** Runway spawn point outside the open front, local +X heading. */
	void GetRunwayWorld(
		FVector& OutLoc, FVector& OutUp, FVector& OutHeading) const;

	/** Scale all interior/exterior bay lights (1 = authored base). */
	void SetInteriorLightScale(float Scale);

private:
	UPROPERTY()
	TObjectPtr<USceneComponent> Root;

	UPROPERTY()
	TObjectPtr<USceneComponent> CraftRoot;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> Platform;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> DoorLeft;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> DoorRight;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> CraneHook;

	/** Collidable launch deck; needs an explicit physics teleport after origin shifts. */
	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> LaunchPadMesh;

	UPROPERTY()
	TObjectPtr<UPostProcessComponent> PostProcess;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> Meshes;

	UPROPERTY()
	TArray<TObjectPtr<UPointLightComponent>> Lights;

	TArray<float> LightBaseIntensities;

	FVector DoorLeftClosed = FVector::ZeroVector;
	FVector DoorRightClosed = FVector::ZeroVector;
	FVector PlatformRaised = FVector::ZeroVector;
	FVector CraneHookBase = FVector::ZeroVector;

	bool bBuilt = false;
	float CraneTime = 0.0f;

	FCosmBodyHandle AnchorBody;
	FVector AnchorBodyRelPosM = FVector::ZeroVector;
	FQuat AnchorBodyRelRot = FQuat::Identity;
	bool bHasBodyAnchor = false;

	UStaticMeshComponent* AddMesh(
		FName Name, UStaticMesh* Mesh, const FVector& LocM,
		const FVector& ScaleM, const FLinearColor& Color,
		bool bCastShadow = true);

	void AddLight(const FVector& LocM, float Intensity, float RadiusM,
		const FLinearColor& Color, bool bCastShadows = false);
};
