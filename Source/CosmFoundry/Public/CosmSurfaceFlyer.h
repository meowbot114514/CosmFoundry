#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "CosmVesselTypes.h"
#include "CosmSurfaceFlyer.generated.h"

class USceneComponent;
class UStaticMeshComponent;
class UCameraComponent;
class ACosmLocalMapActor;
class UVesselDefinition;

/**
 * Placeholder atmospheric survey craft for the separate surface world.
 *
 * This is the "vessel" state used by the surface LOD policy: while possessed,
 * the tile world switches to the wider VESSEL streaming profile. It is a
 * free-flying, heightfield-clamped camera craft (no physics/collision), the
 * same placeholder level as the EVA cylinder. A real shuttle/VTOL replaces it
 * in the content phase.
 */
UCLASS()
class COSMFOUNDRY_API ACosmSurfaceFlyer : public APawn
{
	GENERATED_BODY()

public:
	ACosmSurfaceFlyer();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;

	void ScaleSpeed(double Factor);
	double GetFlySpeedMps() const { return FlySpeedMps; }
	void SetVirtualInputs(float Forward, float Right, float Up);

	UPROPERTY(VisibleAnywhere, Category = "Flyer")
	TObjectPtr<USceneComponent> SceneRoot;

	UPROPERTY(VisibleAnywhere, Category = "Flyer")
	TObjectPtr<UStaticMeshComponent> BodyMesh;

	UPROPERTY(VisibleAnywhere, Category = "Flyer")
	TObjectPtr<UCameraComponent> Camera;

	UPROPERTY(Transient)
	TObjectPtr<UVesselDefinition> Design;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> PartMeshes;

	FCosmVesselStats Stats;

protected:
	void InputForward(float Value);
	void InputRight(float Value);
	void InputUp(float Value);
	void BuildDesign();
	ACosmLocalMapActor* ResolveMap();

	UPROPERTY(EditAnywhere, Category = "Flyer")
	double FlySpeedMps = 40.0;

	UPROPERTY(EditAnywhere, Category = "Flyer")
	double MinClearanceM = 2.0;

	UPROPERTY(EditAnywhere, Category = "Flyer")
	double MaxAltitudeAboveGroundM = 100000.0;

	float ForwardInput = 0.0f;
	float RightInput = 0.0f;
	float UpInput = 0.0f;
	float VirtualForward = 0.0f;
	float VirtualRight = 0.0f;
	float VirtualUp = 0.0f;

	TWeakObjectPtr<ACosmLocalMapActor> MapActor;
};
