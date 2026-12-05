#pragma once

#include "CosmTypes.h"
#include "GameFramework/Pawn.h"
#include "CosmEvaCharacter.generated.h"

class ACosmPlanetActor;
class UCapsuleComponent;
class UCameraComponent;
class UPointLightComponent;
class UStaticMeshComponent;
struct FCosmBodyInfo;

/** A temporary on-foot representation on a shared-world planet surface. */
UCLASS()
class ACosmEvaCharacter : public APawn
{
	GENERATED_BODY()

public:
	ACosmEvaCharacter();
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

	void SetMoveInput(const FVector2D& Input);
	void RequestJump();
	void ScaleMoveSpeed(double Factor);

	/** Spawn point in metres from Body's centre, in the system's inertial axes. */
	bool InitializeSurface(ACosmPlanetActor& Planet, const FCosmBodyInfo& Body, const FVector& SpawnRelM);
	ACosmPlanetActor* GetSurfacePlanet() const;
	const FVector& GetSurfaceUp() const { return SurfaceUp; }
	const FVector& GetSurfaceForward() const { return SurfaceForward; }

private:
	void UpdateWalking(float DeltaSeconds);
	FVector GetWalkDirection() const;
	void AdvanceJump(double DeltaSeconds, double GravityMps2);
	FVector GetCameraPositionWorldCm(const FVector& HeadWorldCm, const FVector& Up) const;

	UPROPERTY(VisibleAnywhere, Category = "Character")
	TObjectPtr<UCapsuleComponent> Capsule;
	UPROPERTY(VisibleAnywhere, Category = "Character")
	TObjectPtr<UStaticMeshComponent> BodyMesh;
	UPROPERTY(VisibleAnywhere, Category = "Character")
	TObjectPtr<UCameraComponent> Camera;
	UPROPERTY(VisibleAnywhere, Category = "Character")
	TObjectPtr<UPointLightComponent> SuitLight;

	UPROPERTY(EditAnywhere, Category = "Character")
	double MoveSpeedMps = 7.0;
	UPROPERTY(EditAnywhere, Category = "Character")
	double EyeHeightM = 1.7;
	UPROPERTY(EditAnywhere, Category = "Character")
	double CameraDistanceM = 6.5;
	UPROPERTY(EditAnywhere, Category = "Character")
	double CameraHeightM = 1.6;
	UPROPERTY(EditAnywhere, Category = "Character")
	double CameraSideM = 1.0;
	UPROPERTY(EditAnywhere, Category = "Character")
	double JumpSpeedMps = 5.5;
	UPROPERTY(EditAnywhere, Category = "Character")
	double CapsuleHalfHeightM = 0.9;

	TWeakObjectPtr<ACosmPlanetActor> SurfacePlanet;
	FCosmBodyHandle SurfaceBody;
	// Unit vectors in the body's inertial axes, independent of the UE origin.
	FVector SurfaceUp = FVector::UpVector;
	FVector SurfaceForward = FVector::ForwardVector;
	double GroundRadiusM = 0.0;
	FVector2D MoveInput = FVector2D::ZeroVector;
	double VerticalOffsetM = 0.0;
	double VerticalVelocityMps = 0.0;
	bool bGrounded = true;
};
