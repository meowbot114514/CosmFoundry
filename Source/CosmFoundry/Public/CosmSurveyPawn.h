#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "CosmSurveyPawn.generated.h"

class USceneComponent;
class UCameraComponent;
class UFloatingPawnMovement;

/**
 * Free-flying near-orbit survey camera for the SPACE world.
 *
 * It starts 400 km above the home world, doubles as the build-mode camera and
 * provides the near-orbit vantage point from which L enters the separate
 * surface map. It never transitions to the ground itself: the surface is a
 * different world, loaded from a teleport/landing record.
 */
UCLASS()
class COSMFOUNDRY_API ACosmSurveyPawn : public APawn
{
	GENERATED_BODY()

public:
	ACosmSurveyPawn();

	UPROPERTY(VisibleAnywhere, Category = "Survey")
	TObjectPtr<USceneComponent> SceneRootComp;

	UPROPERTY(VisibleAnywhere, Category = "Survey")
	TObjectPtr<UCameraComponent> Camera;

	UPROPERTY(VisibleAnywhere, Category = "Survey")
	TObjectPtr<UFloatingPawnMovement> Movement;

	UFUNCTION(BlueprintCallable, Category = "Survey")
	void ScaleFlySpeed(double Factor);

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaTime) override;
	virtual void SetupPlayerInputComponent(class UInputComponent* PlayerInputComponent) override;

protected:
	void MoveForward(float Val);
	void MoveRight(float Val);
	void MoveUp(float Val);
	void UpdateDebugHud();
};
