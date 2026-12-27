#include "CosmDebris.h"
#include "CosmVesselActor.h"
#include "CosmVesselThermal.h"
#include "CosmBodyFrame.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"

#include "CosmOriginSubsystem.h"
#include "CosmOrbitSubsystem.h"

ACosmDebris::ACosmDebris()
{
	PrimaryActorTick.bCanEverTick = true;

	MeshComp = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("DebrisMesh"));
	SetRootComponent(MeshComp);
	MeshComp->SetMobility(EComponentMobility::Movable);
	MeshComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	MeshComp->SetGenerateOverlapEvents(false);
	MeshComp->SetCanEverAffectNavigation(false);
	MeshComp->SetCastShadow(false);
	MeshComp->SetReceivesDecals(false);

	SetActorEnableCollision(false);
}

void ACosmDebris::InitDebris(
	const FCosmBodyHandle& InBody,
	const FTransform& WorldTransform,
	const FVector& InUniPosM,
	const FVector& InUniVelMps,
	UStaticMesh* InMesh,
	UMaterialInterface* InMaterial,
	const FVector& InWorldScale,
	double InMassKg,
	const UInstancedStaticMeshComponent* SourceInstances)
{
	BodyHandle = InBody;
	UniPosM = InUniPosM;
	UniVelMps = InUniVelMps;
	MassKg = FMath::Max(InMassKg, 1.0);
	UniAttitude = WorldTransform.GetRotation().GetNormalized();
	if (UniAttitude.ContainsNaN())
	{
		UniAttitude = FQuat::Identity;
	}

	// Collision proxy derived from the visible mesh bounds and its world
	// scale: a capsule along local Z. This is what lets detached parts stop
	// the parent craft instead of remaining ghost geometry.
	CapsuleRadiusM = 0.35;
	CapsuleHalfLengthM = 0.0;
	if (InMesh)
	{
		const FBoxSphereBounds Bounds = InMesh->GetBounds();
		const FVector Scale = InWorldScale.GetAbs();
		const double ExtX = FMath::Max(Bounds.BoxExtent.X * Scale.X, 1.0) * 0.01;
		const double ExtY = FMath::Max(Bounds.BoxExtent.Y * Scale.Y, 1.0) * 0.01;
		const double ExtZ = FMath::Max(Bounds.BoxExtent.Z * Scale.Z, 1.0) * 0.01;
		CapsuleRadiusM = FMath::Clamp(FMath::Max(ExtX, ExtY), 0.12, 50.0);
		CapsuleHalfLengthM = FMath::Clamp(ExtZ - CapsuleRadiusM, 0.0, 80.0);
	}
	const double SegmentHalfLen = CapsuleHalfLengthM;
	InertiaKgM2 = FMath::Max(
		0.4 * MassKg * CapsuleRadiusM * CapsuleRadiusM
			+ MassKg * SegmentHalfLen * SegmentHalfLen / 3.0,
		0.05);

	SetActorLocationAndRotation(
		WorldTransform.GetLocation(),
		WorldTransform.GetRotation());
	if (MeshComp)
	{
		if (InMesh)
		{
			MeshComp->SetStaticMesh(InMesh);
			if (InMaterial)
			{
				MeshComp->SetMaterial(0, InMaterial);
			}
			MeshComp->SetWorldScale3D(InWorldScale);
			MeshComp->ClearInstances();
			if (SourceInstances)
			{
				TArray<FTransform> Transforms;
				Transforms.Reserve(SourceInstances->GetInstanceCount());
				for (int32 Index = 0; Index < SourceInstances->GetInstanceCount(); ++Index)
				{
					FTransform Local;
					if (SourceInstances->GetInstanceTransform(Index, Local))
					{
						Transforms.Add(Local);
					}
				}
				MeshComp->AddInstances(Transforms, false, false, false);
			}
			else
			{
				MeshComp->AddInstance(FTransform::Identity);
			}
			MeshComp->SetVisibility(true);
		}
		else
		{
			// A physical fragment without a mesh still exists and coasts; there is
			// simply nothing to draw for it.
			MeshComp->ClearInstances();
			MeshComp->SetVisibility(false);
		}
	}

	// A physical piece inherits its supplied velocity. Ejection impulses
	// belong to the separator, where the opposite impulse is also applied.
	SpinWorldRad = FVector::ZeroVector;
	Age = 0.0;
	SurfaceAge = 0.0;
	CollisionCount = 0;
	bTouchedSurface = false;
	CollisionGraceUntilAgeSec = 0.0;
	IgnoreVessel.Reset();
	SeparationGroup = 0;
	bDebrisActive = true;
}

void ACosmDebris::SetSeparationGrace(double GraceSec, const AVessel* InIgnoreVessel, int32 InGroup)
{
	CollisionGraceUntilAgeSec = Age + FMath::Max(GraceSec, 0.0);
	IgnoreVessel = InIgnoreVessel;
	SeparationGroup = InGroup;
}

bool ACosmDebris::IsCollisionIgnoredWith(const AVessel& Vessel) const
{
	return Age < CollisionGraceUntilAgeSec && IgnoreVessel.Get() == &Vessel;
}

bool ACosmDebris::IsCollisionIgnoredWith(const ACosmDebris& Other) const
{
	return Age < CollisionGraceUntilAgeSec
		&& Other.Age < Other.CollisionGraceUntilAgeSec
		&& SeparationGroup != 0 && SeparationGroup == Other.SeparationGroup;
}

void ACosmDebris::SyncVisualTransform()
{
	UWorld* World = GetWorld();
	UCosmOriginSubsystem* Origin = World
		? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	if (!Origin)
	{
		return;
	}
	SetActorLocationAndRotation(
		Origin->ToWorldCm(UniPosM), UniAttitude,
		false, nullptr, ETeleportType::TeleportPhysics);
}

void ACosmDebris::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	bDebrisActive = false;
	Super::EndPlay(EndPlayReason);
}

void ACosmDebris::ApplyCollisionImpulse(
	const FVector& ImpulseWorldNs, const FVector& ContactPointUniM)
{
	if (!bDebrisActive || ImpulseWorldNs.ContainsNaN() || ContactPointUniM.ContainsNaN())
	{
		return;
	}
	UniVelMps += ImpulseWorldNs / FMath::Max(MassKg, 1.0);
	const FVector ArmM = ContactPointUniM - UniPosM;
	SpinWorldRad += FVector::CrossProduct(ArmM, ImpulseWorldNs)
		/ FMath::Max(InertiaKgM2, 0.05);
	++CollisionCount;
}

void ACosmDebris::TranslateUniverse(const FVector& DeltaUniM)
{
	if (!bDebrisActive || DeltaUniM.ContainsNaN())
	{
		return;
	}
	UniPosM += DeltaUniM;
}

void ACosmDebris::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!bDebrisActive)
	{
		return;
	}

	UWorld* World = GetWorld();
	UCosmOriginSubsystem* Origin = World
		? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!World || !Origin || !Orbit)
	{
		return;
	}

	TemperatureK = FCosmVesselThermal::CoastK(TemperatureK, 28000.0, 0.82, DeltaSeconds);
	Age += DeltaSeconds;
	if (Age > 240.0)
	{
		Destroy();
		return;
	}

	FCosmBodyInfo Info;
	const FCosmBodyHandle Soi = Orbit->FindSOIBody(UniPosM);
	const bool bHasBody = Orbit->GetBodyInfo(Soi, Info);
	if (bHasBody)
	{
		FVector Accel = Orbit->CalcGravityMps2(UniPosM);
		const double AltM = FVector::Dist(UniPosM, Info.UniPosM)
			- Info.SurfaceRadiusM;
		const double Rho = Info.SampleAir(AltM).DensityKgM3;
		if (Rho > 0.0)
		{
			const FVector Spin = FCosmBodyFrame::AngularVelocityRadPerSec(Info.RotationPeriodSec, Info.AxialTiltDeg);
			const FVector AirVelocityMps = UniVelMps - Info.UniVelMps
				- FCosmBodyFrame::SurfaceVelocityMps(UniPosM, Info.UniPosM, Spin);
			const double Speed = AirVelocityMps.Size();
			// Approximate a tumbling 3 m^2 part at Cd 1.
			const double DragDecel = 0.5 * Rho * Speed * Speed
				* 3.0 * 1.0 / FMath::Max(1.0, MassKg);
			Accel -= AirVelocityMps.GetSafeNormal() * FMath::Min(DragDecel, Speed / FMath::Max(1.e-6, double(DeltaSeconds)));
		}
		UniVelMps += Accel * DeltaSeconds;
		UniPosM += UniVelMps * DeltaSeconds;

		if (AltM < 5.0 && Info.bHasSurface)
		{
			bTouchedSurface = true;
		}
	}

	if (bTouchedSurface)
	{
		SurfaceAge += DeltaSeconds;
		if (SurfaceAge > 3.0)
		{
			Destroy();
			return;
		}
		if (bHasBody)
		{
			UniVelMps = Info.UniVelMps + (UniVelMps - Info.UniVelMps) * FMath::Exp(-6.0 * DeltaSeconds);
		}
	}

	const double Rate = SpinWorldRad.Size();
	if (Rate > UE_DOUBLE_SMALL_NUMBER)
	{
		// World-frame angular velocity: dq/dt = 0.5 * omega * q.
		UniAttitude = (FQuat(SpinWorldRad / Rate, Rate * DeltaSeconds) * UniAttitude).GetNormalized();
	}
	SyncVisualTransform();
}
