#include "CosmVesselActor.h"
#include "CosmFA18DArticulation.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"

// Generated descriptor table (see Tools/PartStudio/generate_fa18d_articulation_table.py).
#include "CosmFA18DArticulation.inl"

namespace
{
	FString FA18DPartPath(const TCHAR* Asset)
	{
		return FString::Printf(TEXT("/Game/CF25/fa18d/%s.%s"), Asset, Asset);
	}

	UStaticMeshComponent* MakeFA18DVisual(AActor* Owner, UStaticMesh* Mesh, USceneComponent* Parent)
	{
		if (!Owner || !Mesh || !Parent) { return nullptr; }
		UStaticMeshComponent* Comp = NewObject<UStaticMeshComponent>(Owner, NAME_None, RF_Transient);
		Comp->SetMobility(EComponentMobility::Movable);
		Comp->SetStaticMesh(Mesh);
		Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Comp->SetGenerateOverlapEvents(false);
		Comp->SetCanEverAffectNavigation(false);
		Comp->SetCastShadow(true);
		Comp->SetupAttachment(Parent);
		Comp->RegisterComponent();
		return Comp;
	}
}

void AVessel::DestroyAircraftArticulationVisuals()
{
	for (UStaticMeshComponent* Comp : AircraftArticulationComps)
	{
		if (IsValid(Comp)) { Comp->DestroyComponent(); }
	}
	AircraftArticulationComps.Reset();
	AircraftArticulationChannels.Reset();
	AircraftArticulationDesc.Reset();
	AircraftArticulationApplied.Reset();
	if (AircraftArticulationRoot)
	{
		AircraftArticulationRoot->DestroyComponent();
		AircraftArticulationRoot = nullptr;
	}
	AircraftArticulationPartMesh.Reset();
	bArticulatedAircraft = false;
}

void AVessel::RebuildAircraftArticulationVisuals()
{
	DestroyAircraftArticulationVisuals();
	if (!bAircraftFCS || !VesselDefinition || !BodyMesh || !GetWorld()
		|| PartMeshPartIndices.Num() != PartMeshes.Num())
	{
		return;
	}
	int32 AircraftPartIndex = INDEX_NONE;
	for (int32 I = 0; I < VesselDefinition->Parts.Num(); ++I)
	{
		const UPartDefinition* Part = VesselDefinition->Parts[I].Part;
		if (Part && Part->Physics.IsAircraft() && Part->Physics.Aircraft.bFlightControlSurfaces)
		{
			AircraftPartIndex = I;
			break;
		}
	}
	if (AircraftPartIndex == INDEX_NONE) { return; }
	int32 BaseMeshIndex = INDEX_NONE;
	for (int32 M = 0; M < PartMeshPartIndices.Num(); ++M)
	{
		if (PartMeshPartIndices[M] == AircraftPartIndex && PartMeshes.IsValidIndex(M) && PartMeshes[M])
		{
			BaseMeshIndex = M;
			break;
		}
	}
	if (BaseMeshIndex == INDEX_NONE) { return; }

	UStaticMesh* BodyOnlyMesh = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/CF25/fa18d/SM_fa18d_body.SM_fa18d_body"));
	if (!BodyOnlyMesh)
	{
		UE_LOG(LogTemp, Warning, TEXT("CosmFA18D: %s missing articulated body mesh; keeping static catalogue mesh"),
			*GetName());
		return;
	}
	UStaticMeshComponent* Base = PartMeshes[BaseMeshIndex];
	const FTransform PartTransform = Base->GetRelativeTransform();
	// The catalogue component carries the non-uniform SizeM scale needed by the
	// unit-cube static mesh.  The articulated root sits directly under BodyMesh
	// with unit scale so all real-metre component transforms stay rigid.
	UStaticMeshComponent* Root = MakeFA18DVisual(this, BodyOnlyMesh, BodyMesh);
	if (!Root) { return; }
	Root->SetRelativeLocationAndRotation(PartTransform.GetLocation(), PartTransform.GetRotation());
	Root->SetRelativeScale3D(FVector(1.0));
	// Keep the catalogue mesh out of the flight render and out of visibility toggles.
	Base->SetStaticMesh(nullptr);
	Base->SetVisibility(false, false);
	AircraftArticulationRoot = Root;
	AircraftArticulationPartMesh = Base;

	AircraftArticulationComps.Reserve(GFA18DComponentCount);
	AircraftArticulationChannels.Reserve(GFA18DComponentCount);
	AircraftArticulationDesc.Reserve(GFA18DComponentCount);
	AircraftArticulationApplied.Reserve(GFA18DComponentCount);
	TArray<int32> CreatedIndex;
	CreatedIndex.Init(INDEX_NONE, GFA18DComponentCount);
	int32 Created = 0;
	for (int32 I = 0; I < GFA18DComponentCount; ++I)
	{
		const CosmFA18DArticulation::FComponentDesc& D = GFA18DComponents[I];
		UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *FA18DPartPath(D.Asset));
		if (!Mesh)
		{
			UE_LOG(LogTemp, Warning, TEXT("CosmFA18D: missing component mesh %s"), D.Asset);
			continue;
		}
		USceneComponent* ParentComp = Root;
		if (D.Parent >= 0 && CreatedIndex.IsValidIndex(D.Parent) && CreatedIndex[D.Parent] != INDEX_NONE)
		{
			ParentComp = AircraftArticulationComps[CreatedIndex[D.Parent]];
		}
		UStaticMeshComponent* Comp = MakeFA18DVisual(this, Mesh, ParentComp);
		if (!Comp) { continue; }
		const FQuat RestQ(D.RestQuat[0], D.RestQuat[1], D.RestQuat[2], D.RestQuat[3]);
		const FTransform Rest(FQuat(RestQ.GetNormalized()), FVector(D.RestLocCm[0], D.RestLocCm[1], D.RestLocCm[2]));
		Comp->SetRelativeTransform(Rest);
		CreatedIndex[I] = AircraftArticulationComps.Num();
		AircraftArticulationComps.Add(Comp);
		AircraftArticulationDesc.Add(I);
		AircraftArticulationApplied.Add(TNumericLimits<double>::Max());
		++Created;
	}
	bArticulatedAircraft = Created > 0;
	UE_LOG(LogTemp, Log, TEXT("CosmFA18D: %s articulated visuals: %d/%d components"),
		*GetName(), Created, GFA18DComponentCount);
	UpdateAircraftArticulationVisuals();
}

FBox AVessel::GetAircraftArticulationLocalBounds() const
{
	FBox Out(ForceInit);
	if (!AircraftArticulationRoot) { return Out; }
	const FTransform RootT = AircraftArticulationRoot->GetComponentTransform();
	auto AddComp = [&Out, &RootT](UStaticMeshComponent* Comp)
	{
		if (!Comp || !Comp->GetStaticMesh()) { return; }
		const FBox Local = Comp->GetStaticMesh()->GetBounds().GetBox();
		const FTransform Rel = Comp->GetComponentTransform().GetRelativeTransform(RootT);
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			const FVector P((Corner & 1) ? Local.Max.X : Local.Min.X,
				(Corner & 2) ? Local.Max.Y : Local.Min.Y, (Corner & 4) ? Local.Max.Z : Local.Min.Z);
			Out += Rel.TransformPosition(P);
		}
	};
	AddComp(AircraftArticulationRoot);
	for (UStaticMeshComponent* Comp : AircraftArticulationComps) { AddComp(Comp); }
	// Unreal component space is centimetres; the public contract is metres.
	Out.Min *= 0.01;
	Out.Max *= 0.01;
	return Out;
}

double AVessel::GetAircraftVisualSurfaceValue(const TCHAR* ComponentId) const
{
	if (!ComponentId) { return 0.0; }
	for (int32 I = 0; I < AircraftArticulationComps.Num(); ++I)
	{
		if (!AircraftArticulationDesc.IsValidIndex(I) || !AircraftArticulationApplied.IsValidIndex(I)) { continue; }
		const int32 DescIndex = AircraftArticulationDesc[I];
		if (DescIndex < 0 || DescIndex >= GFA18DComponentCount) { continue; }
		if (!GFA18DComponents[DescIndex].Id) { continue; }
		if (FCString::Stricmp(GFA18DComponents[DescIndex].Id, ComponentId) == 0)
		{
			return AircraftArticulationApplied[I];
		}
	}
	return 0.0;
}

void AVessel::UpdateAircraftArticulationVisuals()
{
	if (!bArticulatedAircraft || !AircraftArticulationRoot || AircraftArticulationComps.IsEmpty())
	{
		return;
	}
	const bool bShow = !bFirstPersonCamera;
	if (AircraftArticulationRoot->IsVisible() != bShow)
	{
		AircraftArticulationRoot->SetVisibility(bShow, false);
	}
	if (!bShow) { return; }

	double Ch[CosmFA18DArticulation::Count] = {};
	const FCosmAirframeSystemState& S = AircraftSys;
	Ch[CosmFA18DArticulation::AileronL] = AircraftControl.AileronL;
	Ch[CosmFA18DArticulation::AileronR] = AircraftControl.AileronR;
	Ch[CosmFA18DArticulation::FlapL] = AircraftControl.FlapL;
	Ch[CosmFA18DArticulation::FlapR] = AircraftControl.FlapR;
	Ch[CosmFA18DArticulation::Slat] = AircraftControl.SlatL;
	Ch[CosmFA18DArticulation::StabilatorL] = AircraftControl.StabilatorL;
	Ch[CosmFA18DArticulation::StabilatorR] = AircraftControl.StabilatorR;
	Ch[CosmFA18DArticulation::RudderL] = AircraftControl.RudderL;
	Ch[CosmFA18DArticulation::RudderR] = AircraftControl.RudderR;
	Ch[CosmFA18DArticulation::SpeedBrake] = AircraftControl.SpeedBrakeDeg;
	Ch[CosmFA18DArticulation::Retract] = 1.0 - S.GearPosition;
	Ch[CosmFA18DArticulation::DoorMain] = S.DoorMain;
	Ch[CosmFA18DArticulation::DoorNose] = S.DoorNose;
	Ch[CosmFA18DArticulation::PreDoorMain] = S.PreDoorMain;
	Ch[CosmFA18DArticulation::PreDoorNose] = S.PreDoorNose;
	Ch[CosmFA18DArticulation::Truck] = FMath::Clamp((1.0 - S.GearPosition) + 0.5 * S.OleoCompression, 0.0, 1.0);
	Ch[CosmFA18DArticulation::Oleo] = S.OleoCompression;
	Ch[CosmFA18DArticulation::Steer] = S.NoseSteerDeg;
	Ch[CosmFA18DArticulation::Canopy] = S.Canopy01;
	Ch[CosmFA18DArticulation::Ladder] = S.Ladder01;
	Ch[CosmFA18DArticulation::Hook] = S.Hook01;
	Ch[CosmFA18DArticulation::WingFold] = S.WingFold01;
	Ch[CosmFA18DArticulation::Nozzle] = S.Nozzle01;
	Ch[CosmFA18DArticulation::Rotor] = S.RotorDeg;
	Ch[CosmFA18DArticulation::WheelSpin] = S.WheelDeg;
	Ch[CosmFA18DArticulation::LaunchBarRetract] = 1.0 - S.LaunchBarExtend01;

	for (int32 I = 0; I < AircraftArticulationComps.Num(); ++I)
	{
		UStaticMeshComponent* Comp = AircraftArticulationComps[I];
		const int32 DescIndex = AircraftArticulationDesc[I];
		if (!Comp || !GFA18DComponents[DescIndex].Id) { continue; }
		const CosmFA18DArticulation::FComponentDesc& D = GFA18DComponents[DescIndex];
		const double Value = Ch[D.Channel];
		if (FMath::IsNearlyEqual(Value, AircraftArticulationApplied[I], 1.0e-5)) { continue; }
		AircraftArticulationApplied[I] = Value;
		const FQuat RestQ = FQuat(D.RestQuat[0], D.RestQuat[1], D.RestQuat[2], D.RestQuat[3]).GetNormalized();
		const FVector RestLoc(D.RestLocCm[0], D.RestLocCm[1], D.RestLocCm[2]);
		FQuat NewQ = RestQ;
		FVector NewLoc = RestLoc;
		if (D.bTrans)
		{
			const FVector LocalDelta = FVector(D.TransCm[0], D.TransCm[1], D.TransCm[2]) * Value;
			NewLoc = RestLoc + RestQ.RotateVector(LocalDelta);
		}
		else
		{
			const FVector Axis = FVector(D.Axis[0], D.Axis[1], D.Axis[2]).GetSafeNormal();
			const FQuat LocalDelta(Axis, FMath::DegreesToRadians(D.Gain * Value));
			NewQ = (RestQ * LocalDelta).GetNormalized();
		}
		Comp->SetRelativeLocationAndRotation(NewLoc, NewQ, false, nullptr, ETeleportType::None);
	}
}
