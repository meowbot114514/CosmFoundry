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
 * Third-person explorer for the separate, RimWorld-style surface world.
 *
 * This pawn only exists in the local surface map world. It has no knowledge of
 * planets, orbits or the space world: it walks on the local tile heightfield,
 * jumps with the landing site's gravity, and uses the local map actor for all
 * ground queries.
 *
 * Movement is deliberately heightfield-glued (no CharacterMovement physics):
 * the local map is a generated tile map and a proper EVA/colonist controller
 * (collision, animation, inventory) belongs to the content phase.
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

	/** Shared-world EVA: authoritatively place the character at map-local
	 *  coordinates. The local position is kept in double precision across
	 *  floating-origin rebases. */
	void SetLocalPosition(double X, double Y);

	/** Shared-world EVA: F boards the nearby vessel instead of leaving the
	 *  (nonexistent) surface level. Also enables the suit lamp on the night
	 *  side of an airless moon. */
	void SetBoardVesselHint(bool bEnable);

	UPROPERTY(VisibleAnywhere, Category = "Character")
	TObjectPtr<UCapsuleComponent> Capsule;

	UPROPERTY(VisibleAnywhere, Category = "Character")
	TObjectPtr<UStaticMeshComponent> BodyMesh;

	UPROPERTY(VisibleAnywhere, Category = "Character")
	TObjectPtr<UCameraComponent> Camera;

	UPROPERTY(VisibleAnywhere, Category = "Character")
	TObjectPtr<UPointLightComponent> SuitLight;

protected:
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
	bool bBoardVesselHint = false;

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
