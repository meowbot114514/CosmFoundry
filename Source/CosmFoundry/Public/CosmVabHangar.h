#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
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

	UStaticMeshComponent* AddMesh(
		FName Name, UStaticMesh* Mesh, const FVector& LocM,
		const FVector& ScaleM, const FLinearColor& Color,
		bool bCastShadow = true);

	void AddLight(const FVector& LocM, float Intensity, float RadiusM,
		const FLinearColor& Color);
};
