#include "CosmVabPawn.h"

#include "Camera/CameraComponent.h"
#include "Framework/Application/SlateApplication.h"

ACosmVabPawn::ACosmVabPawn()
{
	PrimaryActorTick.bCanEverTick = true;

	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	SetRootComponent(Camera);
	Camera->SetFieldOfView(60.0f);
	Camera->bUsePawnControlRotation = false;

	AutoPossessPlayer = EAutoReceiveInput::Disabled;
	bUseControllerRotationPitch = false;
	bUseControllerRotationYaw = false;
	bUseControllerRotationRoll = false;
	SetActorEnableCollision(false);
}

void ACosmVabPawn::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (!FSlateApplication::IsInitialized())
	{
		UpdateCamera();
		return;
	}

	const TSet<FKey>& Buttons = FSlateApplication::Get().GetPressedMouseButtons();
	const bool bRight = Buttons.Contains(EKeys::RightMouseButton);
	const bool bMiddle = Buttons.Contains(EKeys::MiddleMouseButton);

	if (bRight || bMiddle)
	{
		const FVector2D Cursor = FSlateApplication::Get().GetCursorPos();
		if (!bOrbiting && !bPanning)
		{
			LastCursor = Cursor;
			bOrbiting = bRight;
			bPanning = bMiddle && !bRight;
		}
		else
		{
			const FVector2D Delta = Cursor - LastCursor;
			LastCursor = Cursor;
			if (bOrbiting)
			{
				Orbit(static_cast<float>(Delta.X), static_cast<float>(Delta.Y));
			}
			else
			{
				Pan(static_cast<float>(Delta.X), static_cast<float>(Delta.Y));
			}
		}
	}
	else
	{
		bOrbiting = false;
		bPanning = false;
	}

	UpdateCamera();
}

void ACosmVabPawn::FocusOn(const FVector& WorldCenter, float RadiusCm)
{
	Focus = WorldCenter;
	ClampFocus();
	Distance = FMath::Clamp(RadiusCm * 2.0f, 500.0f, MaxDistanceCm);
	UpdateCamera();
}

void ACosmVabPawn::SetInteriorBounds(
	const FVector& InCenter, float InMaxFocusRadiusCm, float InMaxDistanceCm)
{
	InteriorCenter = InCenter;
	MaxFocusRadiusCm = FMath::Max(
		bFreeCamera ? 100000.0f : InMaxFocusRadiusCm, 1000.0f);
	MaxDistanceCm = FMath::Max(
		bFreeCamera ? 100000.0f : InMaxDistanceCm, 1000.0f);
	if (!bFreeCamera)
	{
		ClampFocus();
		Distance = FMath::Min(Distance, MaxDistanceCm);
	}
	UpdateCamera();
}

void ACosmVabPawn::SetFreeCamera(bool bFree)
{
	bFreeCamera = bFree;
	if (bFreeCamera)
	{
		MaxFocusRadiusCm = 100000.0f;
		MaxDistanceCm = 100000.0f;
	}
	else
	{
		MaxFocusRadiusCm = 6000.0f;
		MaxDistanceCm = 8000.0f;
		ClampFocus();
		Distance = FMath::Min(Distance, MaxDistanceCm);
	}
	UpdateCamera();
}

void ACosmVabPawn::ClampFocus()
{
	if (bFreeCamera)
	{
		return;
	}
	FVector Local = BaseRotation.UnrotateVector(Focus - InteriorCenter);
	Local.X = FMath::Clamp(Local.X, -MaxFocusRadiusCm, MaxFocusRadiusCm);
	Local.Y = FMath::Clamp(Local.Y, -MaxFocusRadiusCm, MaxFocusRadiusCm);
	Local.Z = FMath::Clamp(Local.Z, 1000.0f, 12000.0f);
	Focus = InteriorCenter + BaseRotation.RotateVector(Local);
}

void ACosmVabPawn::Orbit(float DeltaX, float DeltaY)
{
	Yaw += DeltaX * 0.25f;
	Pitch = FMath::Clamp(Pitch - DeltaY * 0.25f, -80.0f, 25.0f);
}

void ACosmVabPawn::Pan(float DeltaX, float DeltaY)
{
	const FRotator Rot = GetWorldRotation();
	const FVector Right = FRotationMatrix(Rot).GetUnitAxis(EAxis::Y);
	const FVector Up = FRotationMatrix(Rot).GetUnitAxis(EAxis::Z);
	const float Scale = Distance / 900.0f;
	Focus -= Right * DeltaX * Scale;
	Focus += Up * DeltaY * Scale;
	ClampFocus();
}

void ACosmVabPawn::Zoom(float Steps)
{
	Distance *= FMath::Pow(1.18f, -Steps);
	Distance = FMath::Clamp(Distance, 300.0f, MaxDistanceCm);
}

FRotator ACosmVabPawn::GetWorldRotation() const
{
	const FRotator LocalRot(Pitch, Yaw, 0.0f);
	return (BaseRotation.Quaternion() * LocalRot.Quaternion()).Rotator();
}

void ACosmVabPawn::UpdateCamera()
{
	ClampFocus();
	const FRotator OrbitRot = GetWorldRotation();
	FVector CamLoc = Focus - OrbitRot.Vector() * Distance;

	// Normal editing keeps the eye inside the bay. Free-camera diagnostics
	// intentionally skip this clamp so the exterior ground can be inspected.
	if (!bFreeCamera)
	{
		FVector Local = BaseRotation.UnrotateVector(CamLoc - InteriorCenter);
		Local.X = FMath::Clamp(Local.X, -19500.0f, 19500.0f);
		Local.Y = FMath::Clamp(Local.Y, -14500.0f, 14500.0f);
		Local.Z = FMath::Clamp(Local.Z, 500.0f, 19500.0f);
		CamLoc = InteriorCenter + BaseRotation.RotateVector(Local);
	}

	const FVector ToFocus = (Focus - CamLoc).GetSafeNormal();
	const FVector Up = BaseRotation.RotateVector(FVector::UpVector);
	FRotator CamRot = OrbitRot;
	if (!ToFocus.IsNearlyZero()
		&& FVector::CrossProduct(ToFocus, Up).SizeSquared() > 1.0e-4)
	{
		CamRot = FRotationMatrix::MakeFromXZ(ToFocus, Up).Rotator();
	}
	SetActorLocationAndRotation(CamLoc, CamRot);
}
