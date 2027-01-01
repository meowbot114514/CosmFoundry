#include "CosmChaosVesselBody.h"

#include "CosmVesselTypes.h"
#include "CosmRecovery.h"
#include "CosmSurfaceContact.h"
#include "Components/BoxComponent.h"
#include "ProceduralMeshComponent.h"
#include "PhysicsEngine/BodyInstance.h"
#include "Engine/World.h"
#include "PhysicalMaterials/PhysicalMaterial.h"

namespace
{
	void RefreshCompoundMass(UBoxComponent& Core, const FVector& CenterCm)
	{
		FBodyInstance* Body = Core.GetBodyInstance();
		if (!Body || !Body->IsValidBodyInstance()) { return; }
		// COMNudge on a welded root only shifts the root contribution (1 g).
		// Set the complete body's mass-space translation AFTER Chaos combines
		// the welded boxes, preserving its calculated principal axes.
		Body->UpdateMassProperties();
		FTransform MassFrame = Body->GetMassSpaceLocal();
		MassFrame.SetTranslation(CenterCm);
		Body->SetMassSpaceLocal(MassFrame);
	}
}

ACosmChaosVesselBody::ACosmChaosVesselBody()
{
	PrimaryActorTick.bCanEverTick = false;

	Core = CreateDefaultSubobject<UBoxComponent>(TEXT("ChaosCore"));
	RootComponent = Core;
	Core->SetMobility(EComponentMobility::Movable);
	Core->InitBoxExtent(FVector(1.0, 1.0, 1.0));
	Core->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Core->SetGenerateOverlapEvents(false);
	Core->SetEnableGravity(false);
	Core->SetLinearDamping(0.0f);
	Core->SetAngularDamping(0.0f);
}

void ACosmChaosVesselBody::BuildCompound(
	const UVesselDefinition& Definition, int32 CurrentStage,
	double MassKg, const FVector& CenterOfMassLocalM,
	const FVector& WorldLocCm, const FQuat& WorldRot,
	const FVector& WorldVelCmS, const FVector& WorldAngVelRadS,
	const TArray<double>& InPartMassKg)
{
	BuiltMassKg = FMath::Max(MassKg, 1.0);
	BuiltCenterOfMassLocalCm = CenterOfMassLocalM * 100.0;
	SetActorLocationAndRotation(WorldLocCm, WorldRot, false, nullptr, ETeleportType::TeleportPhysics);

	ContactMaterial = NewObject<UPhysicalMaterial>(this, TEXT("CosmChaosContact"));
	// The 2 cm root box carries no useful mass; welded part shapes carry the
	// vessel's mass through their per-part material density.
	ContactMaterial->Density = 0.0001f;
	ContactMaterial->RaiseMassToPower = 1.0f;
	ContactMaterial->Friction = 0.0f;
	ContactMaterial->StaticFriction = 0.0f;
	ContactMaterial->Restitution = 0.0f;
	ContactMaterial->FrictionCombineMode = EFrictionCombineMode::Min;
	ContactMaterial->bOverrideFrictionCombineMode = true;
	ContactMaterial->RestitutionCombineMode = EFrictionCombineMode::Min;
	ContactMaterial->bOverrideRestitutionCombineMode = true;

	Core->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	Core->SetCollisionObjectType(ECC_PhysicsBody);
	Core->SetCollisionResponseToAllChannels(ECR_Block);
	Core->SetGenerateOverlapEvents(false);
	Core->SetPhysMaterialOverride(ContactMaterial);
	Core->SetEnableGravity(false);
	Core->SetLinearDamping(0.0f);
	Core->SetAngularDamping(0.0f);
	Core->SetUseCCD(true);
	Core->OnComponentHit.AddDynamic(this, &ACosmChaosVesselBody::HandleComponentHit);
	// Must be set before the physics state is created so the Chaos shape
	// filter carries ContactNotify and emits hit events for this body.
	Core->SetNotifyRigidBodyCollision(true);
	// The root box only hosts the compound; welded part boxes carry the mass.
	Core->SetMassOverrideInKg(NAME_None, 0.001f, true);
	Core->SetSimulatePhysics(true);
	// The 2 cm root box exists only to own the compound body. Leaving its shape
	// collidable put an invisible collider at the vessel reference origin, which
	// on a rotating pad (or a staged hull whose origin still sits at the old
	// stack base) penetrated the surface and launched the whole body. Disable
	// just the root shape; welded part boxes keep their own collision profiles.
	if (FBodyInstance* CoreBody = Core->GetBodyInstance())
	{
		CoreBody->SetShapeCollisionEnabled(0, ECollisionEnabled::NoCollision);
	}

	ShapeCount = 0;
	ShapeInfos.Reset();
	PartShapes.Reset();
	PartShapeMaterials.Reset();
	auto ApplyContactSettings = [](UPhysicalMaterial* Material, float Density)
	{
		Material->Density = Density;
		// Density encodes the part's actual mass; do not apply the default
		// mass^0.75 correction or the shape masses collapse by ~8x.
		Material->RaiseMassToPower = 1.0f;
		Material->Friction = 0.0f;
		Material->StaticFriction = 0.0f;
		Material->Restitution = 0.0f;
		Material->FrictionCombineMode = EFrictionCombineMode::Min;
		Material->bOverrideFrictionCombineMode = true;
		Material->RestitutionCombineMode = EFrictionCombineMode::Min;
		Material->bOverrideRestitutionCombineMode = true;
	};
	for (int32 PartIndex = 0; PartIndex < Definition.Parts.Num(); ++PartIndex)
	{
		const FCosmVesselPartInstance& Instance = Definition.Parts[PartIndex];
		const UPartDefinition* Part = Instance.Part;
		if (!Part || Instance.Stage < CurrentStage)
		{
			continue;
		}
		const FVector ExtentM = Part->Physics.GetProxyExtentM();
		if (ExtentM.X <= 0.0 && ExtentM.Y <= 0.0 && ExtentM.Z <= 0.0)
		{
			continue;
		}
		FTransform ShapeLocal = Instance.RelTransform;
		FVector ExtentCm(
			FMath::Max(ExtentM.X * 100.0, 1.0),
			FMath::Max(ExtentM.Y * 100.0, 1.0),
			FMath::Max(ExtentM.Z * 100.0, 1.0));
		if (Part->bLandingLeg)
		{
			// Deployed feet reach one leg stroke below the leg proxy box. Extend
			// the rigid shape downward only so the foot carries the hull before
			// the engine bells and the visual feet meet the terrain. A positive
			// customization angle swings the box around its top pivot like the
			// visual leg.
			const double FootCm = CosmRecovery::LegStrokeM * 100.0;
			const FVector BoxCenterLocalCm = CosmDeployedLegBoxCenterLocalM(
				Instance.Customization, ExtentM.Z, CosmRecovery::LegStrokeM) * 100.0;
			const FQuat Rot = Instance.RelTransform.GetRotation().GetNormalized();
			ShapeLocal.SetRotation(Rot * CosmLegDeploySwingQuat(Instance.Customization));
			ShapeLocal.SetLocation(Instance.RelTransform.GetLocation() + Rot.RotateVector(BoxCenterLocalCm));
			ExtentCm.Z += FootCm * 0.5;
		}
		struct FPartShapePiece
		{
			TArray<FVector> PointsM;
			FVector ExtentCm = FVector(1.0, 1.0, 1.0);
			double VolumeLiters = 0.0;
			bool bConvex = false;
		};
		TArray<FPartShapePiece> Pieces;
		double TotalVolumeLiters = 0.0;
		if (Part->Physics.HasHullShapes())
		{
			for (const FCosmCollisionHull& Hull : Part->Physics.HullShapes)
			{
				if (Hull.VerticesM.Num() < 4 || Hull.VolumeM3 <= 0.0)
				{
					continue;
				}
				FPartShapePiece& Piece = Pieces.AddDefaulted_GetRef();
				Piece.bConvex = true;
				Piece.PointsM = Hull.VerticesM;
				Piece.VolumeLiters = Hull.VolumeM3 * 1000.0;
				FVector Min(TNumericLimits<double>::Max(), TNumericLimits<double>::Max(), TNumericLimits<double>::Max());
				FVector Max(-TNumericLimits<double>::Max(), -TNumericLimits<double>::Max(), -TNumericLimits<double>::Max());
				for (const FVector& V : Hull.VerticesM)
				{
					Min = FVector::Min(Min, V);
					Max = FVector::Max(Max, V);
				}
				Piece.ExtentCm = ((Max - Min) * 50.0).ComponentMax(FVector(1.0));
				TotalVolumeLiters += Piece.VolumeLiters;
			}
		}
		else if (Part->Physics.IsEllipsoid() || Part->Physics.IsFrustum())
		{
			FPartShapePiece& Piece = Pieces.AddDefaulted_GetRef();
			Piece.bConvex = true;
			Part->Physics.HullPointsLocalM(Piece.PointsM);
			// A deployed round leg needs the same axial extension as its box
			// proxy. Its centre has already moved down by half the stroke.
			const double StretchZ = Part->bLandingLeg
				? CosmSurfaceContact::LegAxialScale(ExtentM.Z, CosmRecovery::LegStrokeM) : 1.0;
			if (StretchZ != 1.0)
			{
				for (FVector& Point : Piece.PointsM) { Point.Z *= StretchZ; }
			}
			Piece.VolumeLiters = FMath::Max(Part->Physics.VolumeM3() * StretchZ * 1000.0, 1.0);
			Piece.ExtentCm = ExtentCm;
			TotalVolumeLiters = Piece.VolumeLiters;
		}
		if (Pieces.IsEmpty())
		{
			FPartShapePiece& Piece = Pieces.AddDefaulted_GetRef();
			Piece.bConvex = false;
			Piece.ExtentCm = ExtentCm;
			Piece.VolumeLiters = 8.0 * ExtentCm.X * ExtentCm.Y * ExtentCm.Z / 1000.0;
			TotalVolumeLiters = Piece.VolumeLiters;
		}
		const double PartMass = InPartMassKg.IsValidIndex(PartIndex)
			? FMath::Max(InPartMassKg[PartIndex], 0.0) : 0.0;
		for (int32 PieceIndex = 0; PieceIndex < Pieces.Num(); ++PieceIndex)
		{
			const FPartShapePiece& Piece = Pieces[PieceIndex];
			UPrimitiveComponent* Shape = nullptr;
			if (Piece.bConvex)
			{
				// Cook one solid convex hull without rendering triangles. Keep hit ownership per part.
				auto* Hull = NewObject<UProceduralMeshComponent>(this);
				Hull->bUseComplexAsSimpleCollision = false;
				TArray<FVector> Points = Piece.PointsM;
				for (auto& Point : Points) { Point *= 100.; }
				Hull->AddCollisionConvexMesh(Points);
				Shape = Hull;
			}
			else
			{
				auto* Box = NewObject<UBoxComponent>(this);
				Box->SetBoxExtent(Piece.ExtentCm);
				Shape = Box;
			}
			Shape->SetMobility(EComponentMobility::Movable);
			Shape->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
			Shape->SetCollisionObjectType(ECC_PhysicsBody);
			Shape->SetCollisionResponseToAllChannels(ECR_Block);
			// Vessel-vessel contacts are resolved by the analytical capsule
			// subsystem (which has separation grace). Letting Chaos also collide two
			// vessel compounds double-resolves staged hulls that overlap around the
			// decoupler and can explode them apart.
			Shape->SetCollisionResponseToChannel(ECC_PhysicsBody, ECR_Ignore);
			Shape->SetGenerateOverlapEvents(false);
			Shape->SetEnableGravity(false);
			Shape->SetLinearDamping(0.0f);
			Shape->SetAngularDamping(0.0f);
			Shape->SetCanEverAffectNavigation(false);
			Shape->SetupAttachment(Core);
			AddInstanceComponent(Shape);
			Shape->RegisterComponent();
			// Each collision shape carries its share of the part's current mass
			// (dry + fuel) through density, so the Chaos body derives the vessel's
			// real mass, centre of mass and inertia from the mass distribution
			// instead of a single point mass on the 2 cm root box.
			const double MassShare = TotalVolumeLiters > 1.0e-6
				? Piece.VolumeLiters / TotalVolumeLiters : 1.0 / Pieces.Num();
			const float ShapeDensity = Piece.VolumeLiters > 1.0e-6 && PartMass > 0.0
				? static_cast<float>(FMath::Max(PartMass * MassShare / Piece.VolumeLiters, 1.0e-4))
				: 1.0e-4f;
			UPhysicalMaterial* ShapeMaterial = NewObject<UPhysicalMaterial>(this);
			ApplyContactSettings(ShapeMaterial, ShapeDensity);
			PartShapeMaterials.Add(ShapeMaterial);
			Shape->SetPhysMaterialOverride(ShapeMaterial);
			Shape->SetRelativeTransform(FTransform(
				ShapeLocal.GetRotation().GetNormalized(),
				ShapeLocal.GetLocation(),
				FVector::OneVector));
			// Welded shapes keep their own component as the hit owner, so bind here
			// as well as on the root; otherwise contacts resolve to an unbound shape.
			Shape->OnComponentHit.AddDynamic(this, &ACosmChaosVesselBody::HandleComponentHit);
			// Transfer the transformed shape into the simulated root body's compound shape.
			Shape->WeldTo(Core);
			PartShapes.Add(Shape);
			FCosmChaosShapeInfo ShapeInfo;
			ShapeInfo.LocalTransform = FTransform(ShapeLocal.GetRotation().GetNormalized(),
				ShapeLocal.GetLocation(), FVector::OneVector);
			ShapeInfo.ExtentCm = Piece.ExtentCm;
			ShapeInfo.VolumeLiters = Piece.VolumeLiters;
			ShapeInfo.MassShare = MassShare;
			ShapeInfo.PartIndex = PartIndex;
			ShapeInfos.Add(ShapeInfo);
			++ShapeCount;
		}
	}

	// Core contributes only a gram: the welded part boxes carry the full wet
	// mass. Align the simulated centre of mass with the analytic wet centre.
	RefreshCompoundMass(*Core, BuiltCenterOfMassLocalCm);
	Core->SetPhysicsLinearVelocity(WorldVelCmS);
	Core->SetPhysicsAngularVelocityInRadians(WorldAngVelRadS);
	SetPreStepKinematics(WorldVelCmS, WorldAngVelRadS);
}

void ACosmChaosVesselBody::UpdateMassProperties(double MassKg, const FVector& CenterOfMassLocalM,
	const TArray<double>& PartMassKg)
{
	if (!Core)
	{
		return;
	}
	BuiltMassKg = FMath::Max(MassKg, 1.0);
	BuiltCenterOfMassLocalCm = CenterOfMassLocalM * 100.0;
	for (int32 Index = 0; Index < ShapeInfos.Num(); ++Index)
	{
		UPhysicalMaterial* ShapeMaterial = PartShapeMaterials.IsValidIndex(Index)
			? PartShapeMaterials[Index].Get() : nullptr;
		if (!ShapeMaterial)
		{
			continue;
		}
		const FCosmChaosShapeInfo& ShapeInfo = ShapeInfos[Index];
		const double VolumeLiters = ShapeInfo.VolumeLiters;
		const double PartMass = PartMassKg.IsValidIndex(ShapeInfo.PartIndex)
			? FMath::Max(PartMassKg[ShapeInfo.PartIndex], 0.0) : 0.0;
		ShapeMaterial->Density = VolumeLiters > 1.0e-6 && PartMass > 0.0
			? static_cast<float>(FMath::Max(PartMass * ShapeInfo.MassShare / VolumeLiters, 1.0e-4))
			: 1.0e-4f;
	}
	RefreshCompoundMass(*Core, BuiltCenterOfMassLocalCm);
}

void ACosmChaosVesselBody::SetBodyTransformWorld(const FVector& WorldLocCm, const FQuat& WorldRot)
{
	if (!Core)
	{
		return;
	}
	SetActorLocationAndRotation(WorldLocCm, WorldRot, false, nullptr, ETeleportType::TeleportPhysics);
}

void ACosmChaosVesselBody::SetBodyVelocities(const FVector& WorldVelCmS, const FVector& WorldAngVelRadS)
{
	if (!Core)
	{
		return;
	}
	Core->SetPhysicsLinearVelocity(WorldVelCmS);
	Core->SetPhysicsAngularVelocityInRadians(WorldAngVelRadS);
}

void ACosmChaosVesselBody::SetSimulating(bool bEnable)
{
	if (!Core)
	{
		return;
	}
	if (bEnable)
	{
		Core->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		if (!Core->IsSimulatingPhysics())
		{
			Core->SetSimulatePhysics(true);
		}
	}
	else
	{
		if (Core->IsSimulatingPhysics())
		{
			Core->SetSimulatePhysics(false);
		}
		Core->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	}
}

bool ACosmChaosVesselBody::IsBodySimulating() const
{
	return Core && Core->IsSimulatingPhysics();
}

FVector ACosmChaosVesselBody::GetBodyLocationCm() const
{
	return Core ? Core->GetComponentLocation() : FVector::ZeroVector;
}

FQuat ACosmChaosVesselBody::GetBodyRotation() const
{
	return Core ? Core->GetComponentQuat() : FQuat::Identity;
}

FVector ACosmChaosVesselBody::GetBodyLinearVelocityCmS() const
{
	return Core ? Core->GetPhysicsLinearVelocity() : FVector::ZeroVector;
}

FVector ACosmChaosVesselBody::GetBodyAngularVelocityRadS() const
{
	return Core ? Core->GetPhysicsAngularVelocityInRadians() : FVector::ZeroVector;
}

FVector ACosmChaosVesselBody::GetCenterOfMassWorldCm() const
{
	return Core ? Core->GetCenterOfMass() : FVector::ZeroVector;
}

double ACosmChaosVesselBody::GetBodyMassKg() const
{
	return Core ? static_cast<double>(Core->GetMass()) : 0.0;
}

void ACosmChaosVesselBody::AddAccelerationCmS2(const FVector& AccelCmS2)
{
	if (Core)
	{
		Core->AddForce(AccelCmS2, NAME_None, true);
	}
}

void ACosmChaosVesselBody::AddForceAtWorldCm(const FVector& ForceKgCmS2, const FVector& WorldPointCm)
{
	if (Core)
	{
		Core->AddForceAtLocation(ForceKgCmS2, WorldPointCm);
	}
}

void ACosmChaosVesselBody::AddAngularAccelerationRadS2(const FVector& AngAccelRadS2)
{
	if (Core)
	{
		Core->AddTorqueInRadians(AngAccelRadS2, NAME_None, true);
	}
}

void ACosmChaosVesselBody::HandleComponentHit(UPrimitiveComponent* HitComponent, AActor* OtherActor,
	UPrimitiveComponent* OtherComp, FVector NormalImpulse, const FHitResult& Hit)
{
	if (OtherActor == this)
	{
		return;
	}
	FCosmChaosBodyHit Event;
	Event.PointWorldCm = Hit.ImpactPoint;
	Event.NormalWorld = Hit.ImpactNormal.IsNearlyZero() ? FVector::UpVector : Hit.ImpactNormal.GetSafeNormal();
	Event.NormalImpulse = Event.NormalWorld * FMath::Abs(FVector::DotProduct(NormalImpulse, Event.NormalWorld));
	Event.PreStepVelCmS = PreStepVelCmS;
	Event.PreStepAngVelRadS = PreStepAngVelRadS;
	const int32 ShapeIndex = PartShapes.IndexOfByKey(HitComponent);
	Event.PartIndex = ShapeInfos.IsValidIndex(ShapeIndex) ? ShapeInfos[ShapeIndex].PartIndex : INDEX_NONE;
	PendingHits.Add(Event);
}

void ACosmChaosVesselBody::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (Core)
	{
		Core->OnComponentHit.RemoveDynamic(this, &ACosmChaosVesselBody::HandleComponentHit);
	}
	Super::EndPlay(EndPlayReason);
}
