#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "CosmSurfaceCharacter.generated.h"

class UCapsuleComponent;
class UStaticMeshComponent;
class UCameraComponent;
class UPointLightComponent;
class ACosmLocalMapActor;

/**
 * Third-person walking pawn for the local surface world. The shared-world
 * EVA pawn reuses its input, jump and camera calculations with its own terrain.
 */
UCLASS()
class COSMFOUNDRY_API ACosmSurfaceCharacter : public APawn
{
	GENERATED_BODY()

public:
	ACosmSurfaceCharacter();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;

	void ScaleMoveSpeed(double Factor);
	void SetVirtualMoveInput(float Forward, float Right);
	void RequestJump();

	UPROPERTY(VisibleAnywhere, Category = "Character")
	TObjectPtr<UCapsuleComponent> Capsule;

	UPROPERTY(VisibleAnywhere, Category = "Character")
	TObjectPtr<UStaticMeshComponent> BodyMesh;

	UPROPERTY(VisibleAnywhere, Category = "Character")
	TObjectPtr<UCameraComponent> Camera;

	UPROPERTY(VisibleAnywhere, Category = "Character")
	TObjectPtr<UPointLightComponent> SuitLight;

protected:
	virtual void UpdateWalking(float DeltaSeconds);
	FVector GetWalkDirection(const FVector& Up, const FVector& FallbackForward) const;
	void AdvanceJump(double DeltaSeconds, double GravityMps2);
	FVector GetCameraPositionWorldCm(const FVector& HeadWorldCm, const FVector& Up) const;

	void InputForward(float Value);
	void InputRight(float Value);
	void InputJump();
	void UpdateDebugHud(
		int32 TileX,
		int32 TileY,
		const FString& TerrainName,
		const FString& ResourceName,
		double ElevationM,
		double SoilDepthM,
		const FName& Bedrock,
		double Rockiness);

	ACosmLocalMapActor* ResolveMap();

	UPROPERTY(EditAnywhere, Category = "Character")
	double MoveSpeedMps = 7.0;

	UPROPERTY(EditAnywhere, Category = "Character")
	double EyeHeightM = 1.7;

	UPROPERTY(EditAnywhere, Category = "Character")
	double CameraDistanceM = 6.5;

	UPROPERTY(EditAnywhere, Category = "Character")
	double CameraHeightM = 1.6;

	/** Shoulder offset so the placeholder body does not cover the view center. */
	UPROPERTY(EditAnywhere, Category = "Character")
	double CameraSideM = 1.0;

	UPROPERTY(EditAnywhere, Category = "Character")
	double JumpSpeedMps = 5.5;

	UPROPERTY(EditAnywhere, Category = "Character")
	double CapsuleHalfHeightM = 0.9;

	TWeakObjectPtr<ACosmLocalMapActor> MapActor;

	double VerticalOffsetM = 0.0;
	double VerticalVelocityMps = 0.0;
	bool bGrounded = true;

	/** Authoritative position in the local map's tangent plane. Keeping this
	 *  here avoids feeding world-space origin rebases back into the character
	 *  and running away when the map anchor moves by a large shift. */
	double LocalXM = 0.0;
	double LocalYM = 0.0;
	bool bLocalPositionValid = false;

	float ForwardInput = 0.0f;
	float RightInput = 0.0f;
	float VirtualForward = 0.0f;
	float VirtualRight = 0.0f;
};
