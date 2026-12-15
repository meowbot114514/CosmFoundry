#pragma once

#include "CosmTypes.h"
#include "CosmEvaMotion.h"
#include "GameFramework/Pawn.h"
#include "CosmEvaCharacter.generated.h"

class ACosmPlanetActor;
class AVessel;
class UCapsuleComponent;
class UCameraComponent;
class UPointLightComponent;
class UStaticMeshComponent;
struct FCosmBodyInfo;

/** Shared-world exterior pawn. The ship remains in its original flight or landed state. */
UCLASS()
class ACosmEvaCharacter : public APawn
{
	GENERATED_BODY()

public:
	ACosmEvaCharacter();
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

	void SetMoveInput(const FVector2D& Input);
	void SetPackInput(double Vertical, bool bBrake);
	void RequestJump();
	void ScaleMoveSpeed(double Factor);

	/** A null planet selects orbital flight. Body and Ship must refer to the same epoch. */
	bool InitializeAtHatch(AVessel& Ship, const FCosmBodyInfo& Body, ACosmPlanetActor* Planet);
	FVector GetInitialCameraLook(const FCosmBodyInfo& Body, const AVessel& Ship) const;
	bool IsInSpace() const { return bOrbital; }
	bool CanBoardShip() const;
	FString GetStatus() const;
	ACosmPlanetActor* GetSurfacePlanet() const;
	const FVector& GetSurfaceUp() const { return SurfaceUp; }
	const FVector& GetSurfaceForward() const { return SurfaceForward; }

private:
	void UpdateOrbital();
	void GatherBarriers(const FCosmBodyInfo& Body);
	bool SampleHatch(CosmEva::FMotion& Hatch) const;
	bool IsHatchReachable(const CosmEva::FMotion& Hatch) const;
	void UpdateCamera(const FCosmBodyInfo& Body, const FVector& HeadRelM);
	void UpdateWalking(float DeltaSeconds);
	FVector GetWalkDirection() const;
	void AdvanceJump(double DeltaSeconds, double GravityMps2);
	FVector ResolveCameraPositionWorldCm(const FCosmBodyInfo& Body, const FVector& HeadRelM, const FVector& Look) const;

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
	TWeakObjectPtr<AVessel> DepartedShip;
	FVector HatchLocalM = FVector::ZeroVector;
	TArray<CosmEva::FBarrier> Barriers;
	CosmEva::FMotion Motion;
	double EpochSec = 0.0;
	bool bOrbital = false;
	double PackVertical = 0.0;
	bool bBrakeRequested = false;
	FCosmBodyHandle SurfaceBody;
	// Unit vectors in the body's inertial axes, independent of the UE origin.
	FVector SurfaceUp = FVector::UpVector;
	FVector SurfaceForward = FVector::ForwardVector;
	double GroundRadiusM = 0.0;
	FVector2D MoveInput = FVector2D::ZeroVector;
	double VerticalOffsetM = 0.0;
	double VerticalVelocityMps = 0.0;
	bool bGrounded = true;
	/** Planet actor rotation at the previous walking step, for the spin delta. */
	FQuat SurfaceQuat = FQuat::Identity;
	bool bHasSurfaceQuat = false;
};
