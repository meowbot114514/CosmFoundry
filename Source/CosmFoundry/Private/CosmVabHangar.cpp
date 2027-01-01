#include "CosmVabHangar.h"


#include "Components/PointLightComponent.h"
#include "Components/PostProcessComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetSceneSubsystem.h"

namespace
{
	UStaticMesh* LoadBasicShape(const TCHAR* Name)
	{
		return LoadObject<UStaticMesh>(nullptr, Name);
	}

	UMaterialInterface* LoadBasicMaterial()
	{
		return LoadObject<UMaterialInterface>(
			nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	}
}

ACosmVabHangar::ACosmVabHangar()
{
	PrimaryActorTick.bCanEverTick = true;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	CraftRoot = CreateDefaultSubobject<USceneComponent>(TEXT("CraftRoot"));
	CraftRoot->SetupAttachment(Root);
	// Floor slab top is 0.5 m; the platform is 1 m thick, so the stack root
	// sits at 1.5 m and the lowest engine rests on the platform.
	CraftRoot->SetRelativeLocation(FVector(0.0, 0.0, 150.0));
}

void ACosmVabHangar::BeginPlay()
{
	Super::BeginPlay();
	BuildHangar();
}

void ACosmVabHangar::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	CraneTime += DeltaSeconds;
	if (CraneHook)
	{
		const FVector Base = CraneHookBase;
		CraneHook->SetRelativeLocation(
			Base + FVector(0.0, 0.0, FMath::Sin(CraneTime * 0.6f) * 35.0f));
	}

	if (bHasBodyAnchor)
	{
		UWorld* World = GetWorld();
		UCosmOrbitSubsystem* Orbit = World
			? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
		UCosmOriginSubsystem* Origin = World
			? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
		FCosmBodyInfo Info;
		if (Orbit && Origin && Orbit->GetBodyInfo(AnchorBody, Info))
		{

			const AActor* BodyActor = UCosmPlanetSceneSubsystem::FindPlanet(GetWorld(), AnchorBody);
			const FQuat BodyQuat = BodyActor
				? BodyActor->GetActorQuat() : FQuat::Identity;
			const FRotator Orientation = (BodyQuat * AnchorBodyRelRot).Rotator();
			SetActorLocationAndRotation(
				Origin->ToWorldCm(Info.UniPosM + BodyQuat.RotateVector(AnchorBodyRelPosM)),
				Orientation, false, nullptr, ETeleportType::TeleportPhysics);
			// The pad is 280 m from the root. Keep even tiny spin increments in
			// the transform queried by the flight camera and deck contact code.
			if (!Root->GetRelativeRotation().Equals(Orientation, 1.e-10))
			{
				Root->SetRelativeRotationExact(Orientation, false, nullptr, ETeleportType::TeleportPhysics);
				Root->UpdateComponentToWorld(EUpdateTransformFlags::None, ETeleportType::TeleportPhysics);
			}
		}
	}

	// World-origin rebasing shifts movable components through ApplyWorldOffset,
	// which only retargets a kinematic physics body without moving its pose.
	// Push the deck's current transform straight into Chaos every tick so the
	// next step never sweeps it from the pre-rebase position.
	if (LaunchPadMesh)
	{
		LaunchPadMesh->UpdateComponentToWorld(
			EUpdateTransformFlags::None, ETeleportType::TeleportPhysics);
	}
}

void ACosmVabHangar::SetBodyAnchor(
	const FCosmBodyHandle& Body,
	const FVector& InBodyRelPosM,
	const FQuat& InBodyRelRot)
{
	AnchorBody = Body;
	AnchorBodyRelPosM = InBodyRelPosM;
	AnchorBodyRelRot = InBodyRelRot.GetNormalized();
	bHasBodyAnchor = Body.IsValid();
}

UStaticMeshComponent* ACosmVabHangar::AddMesh(
	FName Name, UStaticMesh* Mesh, const FVector& LocM,
	const FVector& ScaleM, const FLinearColor& Color, bool bCastShadow)
{
	if (!Mesh || !Root)
	{
		return nullptr;
	}

	UStaticMeshComponent* Comp = NewObject<UStaticMeshComponent>(this, Name);
	if (!Comp)
	{
		return nullptr;
	}
	AddInstanceComponent(Comp);
	Comp->SetMobility(EComponentMobility::Movable);
	Comp->SetStaticMesh(Mesh);
	Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Comp->SetGenerateOverlapEvents(false);
	Comp->SetCastShadow(bCastShadow);
	Comp->RegisterComponent();
	Comp->AttachToComponent(Root, FAttachmentTransformRules::KeepRelativeTransform);
	Comp->SetRelativeLocation(LocM * 100.0);
	Comp->SetRelativeScale3D(ScaleM);

	if (UMaterialInterface* Base = LoadBasicMaterial())
	{
		if (UMaterialInstanceDynamic* MID =
			UMaterialInstanceDynamic::Create(Base, Comp))
		{
			MID->SetVectorParameterValue(TEXT("Color"), Color);
			Comp->SetMaterial(0, MID);
		}
	}

	Meshes.Add(Comp);
	return Comp;
}

void ACosmVabHangar::AddLight(
	const FVector& LocM, float Intensity, float RadiusM,
	const FLinearColor& Color, bool bCastShadows)
{
	UPointLightComponent* Light = NewObject<UPointLightComponent>(this);
	if (!Light)
	{
		return;
	}
	AddInstanceComponent(Light);
	Light->SetMobility(EComponentMobility::Movable);
	Light->RegisterComponent();
	Light->AttachToComponent(Root, FAttachmentTransformRules::KeepRelativeTransform);
	Light->SetRelativeLocation(LocM * 100.0);
	Light->SetIntensity(Intensity);
	Light->SetAttenuationRadius(RadiusM * 100.0f);
	Light->SetLightColor(Color);
	Light->SetCastShadows(bCastShadows);
	Lights.Add(Light);
	LightBaseIntensities.Add(Intensity);
}

void ACosmVabHangar::BuildHangar()
{
	if (bBuilt)
	{
		return;
	}
	bBuilt = true;

	UStaticMesh* Cube = LoadBasicShape(TEXT("/Engine/BasicShapes/Cube.Cube"));
	UStaticMesh* Cylinder = LoadBasicShape(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	UStaticMesh* Sphere = LoadBasicShape(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	if (!Cube)
	{
		return;
	}
	if (!Sphere)
	{
		Sphere = Cube;
	}

	const FLinearColor FloorColor(0.045f, 0.055f, 0.065f, 1.0f);
	const FLinearColor WallColor(0.085f, 0.115f, 0.150f, 1.0f);
	const FLinearColor CeilingColor(0.055f, 0.065f, 0.080f, 1.0f);
	const FLinearColor PlatformColor(0.24f, 0.26f, 0.28f, 1.0f);
	const FLinearColor GridColor(0.04f, 0.42f, 0.62f, 1.0f);
	const FLinearColor DoorColor(0.30f, 0.18f, 0.055f, 1.0f);
	const FLinearColor CraneColor(0.55f, 0.42f, 0.06f, 1.0f);
	const FLinearColor CatwalkColor(0.16f, 0.18f, 0.20f, 1.0f);

	// Room: X = depth (door at +X), Y = width, Z = up. All values in metres.
	// A very large bay: 400 x 300 x 200 m, enough for any catalog stack and
	// for future multi-stage heavy lifters. The floor sits on the planet
	// surface; the apron outside the door continues onto the ground.
	AddMesh(TEXT("Floor"), Cube, FVector(0, 0, 0.25), FVector(400, 300, 0.5), FloorColor);
	AddMesh(TEXT("Ceiling"), Cube, FVector(0, 0, 200.25), FVector(400, 300, 0.5), CeilingColor);
	AddMesh(TEXT("BackWall"), Cube, FVector(-200, 0, 100), FVector(0.8, 300, 200), WallColor);
	AddMesh(TEXT("LeftWall"), Cube, FVector(0, -150, 100), FVector(400, 0.8, 200), WallColor);
	AddMesh(TEXT("RightWall"), Cube, FVector(0, 150, 100), FVector(400, 0.8, 200), WallColor);

	// The floor slab bottom is at local Z=0 (the mapped terrain point) and
	// the apron continues at the same level. A deep foundation follows the
	// curved terrain down at the edges so the bay reads as planted, not
	// floating.
	AddMesh(TEXT("Foundation"), Cube, FVector(0, 0, -25), FVector(400, 300, 50),
		FLinearColor(0.035f, 0.040f, 0.048f, 1.0f));
	AddMesh(TEXT("ApronFoundation"), Cube, FVector(300, 0, -25), FVector(200, 300, 50),
		FLinearColor(0.035f, 0.040f, 0.048f, 1.0f));

	// ---- grounded plinth -------------------------------------------------
	// The bay sits on a terraced concrete plinth. Each step gets wider and
	// deeper so the 400 m slab reads as planted in the terrain rather than a
	// box hovering over the curved surface.
	AddMesh(TEXT("PlinthStep1"), Cube, FVector(0, 0, -5),
		FVector(424, 324, 10), FLinearColor(0.075f, 0.080f, 0.088f, 1.0f));
	AddMesh(TEXT("PlinthStep2"), Cube, FVector(0, 0, -16),
		FVector(448, 348, 12), FLinearColor(0.055f, 0.060f, 0.068f, 1.0f));
	AddMesh(TEXT("PlinthStep3"), Cube, FVector(0, 0, -32),
		FVector(472, 372, 20), FLinearColor(0.042f, 0.046f, 0.052f, 1.0f));
	AddMesh(TEXT("PlinthSkirt"), Cube, FVector(0, 0, -48),
		FVector(486, 386, 14), FLinearColor(0.030f, 0.034f, 0.040f, 1.0f));

	// Corner buttresses anchor the plinth visually at the four corners.
	for (int32 CornerX = -1; CornerX <= 1; CornerX += 2)
	{
		for (int32 CornerY = -1; CornerY <= 1; CornerY += 2)
		{
			const FString Name = FString::Printf(
				TEXT("PlinthButtress_%d_%d"), CornerX, CornerY);
			AddMesh(*Name, Cube,
				FVector(198.0 * CornerX, 138.0 * CornerY, -22),
				FVector(18, 18, 44),
				FLinearColor(0.070f, 0.075f, 0.082f, 1.0f));
		}
	}

	// A broad concrete pad merges the building footprint with the local
	// terrain. The real PQS ground remains visible beyond its edge.
	AddMesh(TEXT("GroundedApron"), Cylinder, FVector(0, 0, 0.05),
		FVector(520, 520, 0.30),
		FLinearColor(0.115f, 0.118f, 0.122f, 1.0f));
	AddMesh(TEXT("ApronGravel"), Cylinder, FVector(0, 0, -0.15),
		FVector(560, 560, 0.25),
		FLinearColor(0.085f, 0.086f, 0.090f, 1.0f));

	// Front is deliberately open: a 300 m wide x 200 m tall mouth facing the
	// planet surface, framed by two columns and a header. This is a hangar,
	// not a sealed box; the pad apron continues outside.
	AddMesh(TEXT("FrontColumnL"), Cube,
		FVector(199, -148, 100), FVector(4, 4, 200), WallColor);
	AddMesh(TEXT("FrontColumnR"), Cube,
		FVector(199, 148, 100), FVector(4, 4, 200), WallColor);
	AddMesh(TEXT("FrontHeader"), Cube,
		FVector(199, 0, 198), FVector(4, 300, 4), WallColor);
	AddMesh(TEXT("FrontHeaderStripe"), Cube,
		FVector(196.5, 0, 190), FVector(0.5, 300, 2),
		FLinearColor(0.55f, 0.42f, 0.06f, 1.0f), false);

	// Two sliding blast doors. They start parked at the outer edges so the
	// default VAB view keeps the open-front read; LAUNCH slides them the rest
	// of the way out while the platform lowers.
	DoorLeft = AddMesh(TEXT("DoorLeft"), Cube,
		FVector(198.8, -235, 100), FVector(1.5, 130, 200),
		DoorColor);
	DoorRight = AddMesh(TEXT("DoorRight"), Cube,
		FVector(198.8, 235, 100), FVector(1.5, 130, 200),
		DoorColor);
	for (int32 Side = -1; Side <= 1; Side += 2)
	{
		const double Y = 235.0 * Side;
		AddMesh(*FString::Printf(TEXT("DoorRibA%d"), Side), Cube,
			FVector(197.6, Y - 45.0 * Side, 100), FVector(0.5, 5, 196),
			FLinearColor(0.42f, 0.26f, 0.08f, 1.0f), false);
		AddMesh(*FString::Printf(TEXT("DoorRibB%d"), Side), Cube,
			FVector(197.6, Y + 45.0 * Side, 100), FVector(0.5, 5, 196),
			FLinearColor(0.42f, 0.26f, 0.08f, 1.0f), false);
		AddMesh(*FString::Printf(TEXT("DoorHazard%d"), Side), Cube,
			FVector(197.4, Y, 12), FVector(0.35, 128, 4),
			FLinearColor(0.72f, 0.55f, 0.06f, 1.0f), false);
	}
	if (DoorLeft)
	{
		DoorLeftClosed = DoorLeft->GetRelativeLocation();
	}
	if (DoorRight)
	{
		DoorRightClosed = DoorRight->GetRelativeLocation();
	}

	// Build platform.
	Platform = AddMesh(TEXT("Platform"), Cylinder,
		FVector(0, 0, 1.0), FVector(40, 40, 1.0), PlatformColor);
	if (Platform)
	{
		PlatformRaised = Platform->GetRelativeLocation();
	}
	// Platform trim, center cross and hazard ring read the lift table as a
	// machined surface instead of an untextured disc.
	AddMesh(TEXT("PlatformRim"), Cylinder, FVector(0, 0, 1.52),
		FVector(41.5, 41.5, 0.06),
		FLinearColor(0.55f, 0.42f, 0.08f, 1.0f), false);
	AddMesh(TEXT("PlatformCenterA"), Cube, FVector(0, 0, 1.56),
		FVector(24, 0.5, 0.03), FLinearColor(0.70f, 0.58f, 0.12f, 1.0f),
		false);
	AddMesh(TEXT("PlatformCenterB"), Cube, FVector(0, 0, 1.56),
		FVector(0.5, 24, 0.03), FLinearColor(0.70f, 0.58f, 0.12f, 1.0f),
		false);
	for (int32 Mark = 0; Mark < 12; ++Mark)
	{
		const double Angle = 2.0 * UE_DOUBLE_PI * Mark / 12.0;
		AddMesh(*FString::Printf(TEXT("PlatformHazard%d"), Mark), Cube,
			FVector(FMath::Cos(Angle) * 19.0, FMath::Sin(Angle) * 19.0, 1.54),
			FVector(2.0, 0.9, 0.04),
			FLinearColor(0.72f, 0.55f, 0.06f, 1.0f), false);
	}

	// 25 m floor grid.
	for (int32 I = -6; I <= 6; ++I)
	{
		const float Y = static_cast<float>(I) * 25.0f;
		AddMesh(*FString::Printf(TEXT("GridX%d"), I), Cube,
			FVector(0, Y, 0.515), FVector(380, 0.10, 0.03), GridColor, false);
	}
	for (int32 I = -8; I <= 8; ++I)
	{
		const float X = static_cast<float>(I) * 25.0f;
		AddMesh(*FString::Printf(TEXT("GridY%d"), I), Cube,
			FVector(X, 0, 0.515), FVector(0.10, 280, 0.03), GridColor, false);
	}

	// Catwalks along the side walls.
	for (int32 Side = -1; Side <= 1; Side += 2)
	{
		const float Y = 145.0f * static_cast<float>(Side);
		AddMesh(*FString::Printf(TEXT("CatwalkA%d"), Side), Cube,
			FVector(0, Y, 60.0), FVector(360, 4.0, 0.4), CatwalkColor);
		AddMesh(*FString::Printf(TEXT("CatwalkB%d"), Side), Cube,
			FVector(0, Y, 130.0), FVector(360, 4.0, 0.4), CatwalkColor);
		AddMesh(*FString::Printf(TEXT("RailA%d"), Side), Cube,
			FVector(0, Y + 1.6f * Side, 61.5), FVector(360, 0.10, 1.6),
			FLinearColor(0.55f, 0.42f, 0.06f, 1.0f), false);
		AddMesh(*FString::Printf(TEXT("RailB%d"), Side), Cube,
			FVector(0, Y + 1.6f * Side, 131.5), FVector(360, 0.10, 1.6),
			FLinearColor(0.55f, 0.42f, 0.06f, 1.0f), false);
	}

	// Overhead crane and hook.
	AddMesh(TEXT("CraneBeam"), Cube,
		FVector(0, 0, 190.0), FVector(1.2, 290, 1.2), CraneColor);
	AddMesh(TEXT("CraneTrolley"), Cube,
		FVector(0, 0, 187.5), FVector(4.0, 4.0, 2.5), CraneColor);
	AddMesh(TEXT("CraneLine"), Cylinder,
		FVector(0, 0, 178.0), FVector(0.18, 0.18, 18.0),
		FLinearColor(0.35f, 0.35f, 0.35f, 1.0f), false);
	CraneHook = AddMesh(TEXT("CraneHook"), Cube,
		FVector(0, 0, 168.0), FVector(2.0, 1.0, 1.4), CraneColor);
	if (CraneHook)
	{
		CraneHookBase = CraneHook->GetRelativeLocation();
	}

	// A blue "control room" strip on the back wall breaks up the flat wall.
	AddMesh(TEXT("ControlStrip"), Cube,
		FVector(-199.5, 0, 120.0), FVector(0.2, 100, 6.0),
		FLinearColor(0.05f, 0.35f, 0.65f, 1.0f), false);

	// Concrete threshold between the hangar floor and the real planet ground.
	// The outdoor area beyond the apron is the actual PQS/local terrain; it
	// is not covered by a static fake plane.
	AddMesh(TEXT("Apron"), Cube,
		FVector(300, 0, 0.24), FVector(200, 300, 0.5),
		FLinearColor(0.20f, 0.20f, 0.21f, 1.0f));
	AddMesh(TEXT("ApronLineL"), Cube,
		FVector(330, -55, 0.505), FVector(120, 0.4, 0.04),
		FLinearColor(0.55f, 0.42f, 0.08f, 1.0f), false);
	AddMesh(TEXT("ApronLineR"), Cube,
		FVector(330, 55, 0.505), FVector(120, 0.4, 0.04),
		FLinearColor(0.55f, 0.42f, 0.08f, 1.0f), false);

	// Launch pad outside the open front. The rocket is moved here on LAUNCH
	// and held by the launch clamp until thrust exceeds weight. The deck mesh
	// also owns a real Chaos collision body so PQS/ground and pad collision agree.
	if (UStaticMeshComponent* PadMesh = AddMesh(TEXT("LaunchPad"), Cylinder,
		FVector(280, 0, 0.5), FVector(60, 60, 1.0),
		FLinearColor(0.16f, 0.17f, 0.19f, 1.0f)))
	{
		PadMesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		PadMesh->SetCollisionProfileName(TEXT("BlockAll"));
		PadMesh->SetGenerateOverlapEvents(false);
		PadMesh->ComponentTags.AddUnique(TEXT("CosmLaunchDeck"));
		PadMesh->SetNotifyRigidBodyCollision(true);
		LaunchPadMesh = PadMesh;
	}
	AddMesh(TEXT("LaunchPadMarkA"), Cube,
		FVector(280, 0, 1.02), FVector(2, 40, 0.04),
		FLinearColor(0.60f, 0.45f, 0.08f, 1.0f), false);
	AddMesh(TEXT("LaunchPadMarkB"), Cube,
		FVector(280, 0, 1.02), FVector(40, 2, 0.04),
		FLinearColor(0.60f, 0.45f, 0.08f, 1.0f), false);

	// Flame trench, hold-down clamps and a service access ring. These are the
	// ground-contact cues that make the pad read as supporting the rocket. The
	// clamp arms sit against the booster tank and release when thrust > weight.
	AddMesh(TEXT("FlameTrench"), Cylinder, FVector(280, 0, 0.72),
		FVector(22, 22, 0.35), FLinearColor(0.025f, 0.026f, 0.030f, 1.0f),
		false);
	for (int32 Clamp = 0; Clamp < 4; ++Clamp)
	{
		const double Angle = UE_DOUBLE_PI * 0.5 * Clamp + UE_DOUBLE_PI * 0.25;
		AddMesh(*FString::Printf(TEXT("HoldDownClamp%d"), Clamp), Cube,
			FVector(280 + FMath::Cos(Angle) * 2.15,
				FMath::Sin(Angle) * 2.15, 2.9),
			FVector(1.2, 1.0, 3.8),
			FLinearColor(0.32f, 0.33f, 0.35f, 1.0f));
	}
	AddMesh(TEXT("PadCurb"), Cylinder, FVector(280, 0, 0.62),
		FVector(63, 63, 0.16),
		FLinearColor(0.42f, 0.40f, 0.34f, 1.0f), false);
	// ---- runway ----------------------------------------------------------
	// A 900 m paved strip leaves the apron edge along local +X, so a horizontal
	// aircraft lifts off away from the hangar. The flat deck top sits at
	// RunwayTopZM; ACosmVabHangar::RunwayRadiusAt exposes the same plane to
	// CosmFlightSurface::SampleFloor for wheels, EVA and landings.
	const double RStart = RunwayStartXM;
	const double REnd = RunwayEndXM;
	const double RHalfW = RunwayHalfWidthM;
	const double RMid = 0.5 * (RStart + REnd);
	const double RLen = REnd - RStart;
	const double RTop = RunwayTopZM;
	const FLinearColor RunwaySlabColor(0.055f, 0.058f, 0.064f, 1.0f);
	const FLinearColor RunwayShoulderColor(0.14f, 0.145f, 0.155f, 1.0f);
	const FLinearColor RunwayPaint(0.86f, 0.87f, 0.89f, 1.0f);
	const FLinearColor RunwayLightWarm(1.0f, 0.86f, 0.36f, 1.0f);
	const FLinearColor RunwayLightGreen(0.25f, 1.0f, 0.45f, 1.0f);
	const FLinearColor RunwayLightRed(1.0f, 0.22f, 0.16f, 1.0f);
	AddMesh(TEXT("Runway"), Cube, FVector(RMid, 0.0, RTop - 0.5),
		FVector(RLen, 2.0 * RHalfW, 1.0), RunwaySlabColor);
	AddMesh(TEXT("RunwayShoulderL"), Cube, FVector(RMid, -(RHalfW + 2.0), RTop - 0.75),
		FVector(RLen + 2.0, 4.0, 1.5), RunwayShoulderColor);
	AddMesh(TEXT("RunwayShoulderR"), Cube, FVector(RMid, RHalfW + 2.0, RTop - 0.75),
		FVector(RLen + 2.0, 4.0, 1.5), RunwayShoulderColor);
	AddMesh(TEXT("RunwayFoundation"), Cube, FVector(RMid, 0.0, RTop - 25.5),
		FVector(RLen - 4.0, 2.0 * RHalfW - 3.0, 50.0),
		FLinearColor(0.035f, 0.038f, 0.044f, 1.0f));
	const double MarkZ = RTop + 0.02;
	// Edge stripes.
	AddMesh(TEXT("RunwayEdgeL"), Cube, FVector(RMid, -(RHalfW - 1.0), MarkZ),
		FVector(RLen - 12.0, 0.8, 0.04), RunwayPaint, false);
	AddMesh(TEXT("RunwayEdgeR"), Cube, FVector(RMid, RHalfW - 1.0, MarkZ),
		FVector(RLen - 12.0, 0.8, 0.04), RunwayPaint, false);
	// Centerline dashes.
	for (int32 Dash = 0; Dash < 14; ++Dash)
	{
		AddMesh(*FString::Printf(TEXT("RunwayCenterDash%02d"), Dash), Cube,
			FVector(RStart + 34.0 + Dash * 62.0, 0.0, MarkZ),
			FVector(30.0, 0.9, 0.04), RunwayPaint, false);
	}
	// Threshold piano keys at both ends and aiming-point blocks.
	for (int32 End = 0; End < 2; ++End)
	{
		const double X = End == 0 ? RStart + 28.0 : REnd - 28.0;
		for (int32 Side = -1; Side <= 1; Side += 2)
		{
			for (int32 Key = 0; Key < 5; ++Key)
			{
				AddMesh(*FString::Printf(TEXT("RunwayThreshold%d_%d_%d"), End, Side, Key), Cube,
					FVector(X, Side * (2.2 + Key * 3.8), MarkZ),
					FVector(32.0, 1.8, 0.04), RunwayPaint, false);
			}
		}
	}
	for (int32 End = 0; End < 2; ++End)
	{
		const double X = End == 0 ? RStart + 210.0 : REnd - 210.0;
		for (int32 Side = -1; Side <= 1; Side += 2)
		{
			AddMesh(*FString::Printf(TEXT("RunwayAim%d_%d"), End, Side), Cube,
				FVector(X, Side * 5.2, MarkZ), FVector(26.0, 2.8, 0.04),
				RunwayPaint, false);
		}
	}
	// Edge lights every 60 m, green threshold bar at the spawn end and red at
	// the far end (emissive-looking painted boxes, no dynamic lights per lamp).
	for (int32 Lamp = 0; Lamp <= 14; ++Lamp)
	{
		const double X = RStart + 20.0 + Lamp * 60.0;
		for (int32 Side = -1; Side <= 1; Side += 2)
		{
			AddMesh(*FString::Printf(TEXT("RunwayEdgeLamp%d_%d"), Lamp, Side), Cube,
				FVector(X, Side * (RHalfW + 1.2), RTop + 0.22),
				FVector(0.6, 0.6, 0.44), RunwayLightWarm, false);
		}
	}
	for (int32 Lamp = 0; Lamp <= 10; ++Lamp)
	{
		const double Y = -20.0 + Lamp * 4.0;
		AddMesh(*FString::Printf(TEXT("RunwayThresholdLampA%d"), Lamp), Cube,
			FVector(RStart + 3.0, Y, RTop + 0.22), FVector(0.6, 0.6, 0.44),
			RunwayLightGreen, false);
		AddMesh(*FString::Printf(TEXT("RunwayThresholdLampB%d"), Lamp), Cube,
			FVector(REnd - 3.0, Y, RTop + 0.22), FVector(0.6, 0.6, 0.44),
			RunwayLightRed, false);
	}
	AddLight(FVector(RunwaySpawnXM, 0.0, 11.0), 320000.0f, 190.0f,
		FLinearColor(1.0f, 0.94f, 0.82f, 1.0f));
	AddLight(FVector(RMid, 0.0, 11.0), 300000.0f, 220.0f,
		FLinearColor(1.0f, 0.94f, 0.82f, 1.0f));

	// Ceiling light fixtures. Emissive boxes give the bay a visible lighting
	// layout even when the star is on the far side of the planet.
	const FLinearColor FixtureColor(0.95f, 0.93f, 0.84f, 1.0f);
	for (int32 X = -1; X <= 1; ++X)
	{
		for (int32 Y = -2; Y <= 2; ++Y)
		{
			AddMesh(*FString::Printf(TEXT("CeilingFixture_%d_%d"), X, Y), Cube,
				FVector(X * 95.0, Y * 70.0, 196.5),
				FVector(10, 3.2, 0.6), FixtureColor, false);
		}
	}
	AddMesh(TEXT("CeilingSpine"), Cube, FVector(0, 0, 197.0),
		FVector(360, 1.2, 0.4), FLinearColor(0.28f, 0.30f, 0.34f, 1.0f),
		false);
	for (int32 Side = -1; Side <= 1; Side += 2)
	{
		for (int32 Strip = 0; Strip < 3; ++Strip)
		{
			const float Z = 34.0f + Strip * 55.0f;
			AddMesh(*FString::Printf(TEXT("WallStrip_%d_%d"), Side, Strip), Cube,
				FVector(0.0, Side * 149.4, Z), FVector(340, 0.35, 2.4),
				FLinearColor(0.80f, 0.88f, 1.0f, 1.0f), false);
		}
	}

	AddLight(FVector(-100, -100, 170), 1000000.0f, 280.0f,
		FLinearColor(1.0f, 0.95f, 0.86f, 1.0f));
	AddLight(FVector(-100, 100, 170), 1000000.0f, 280.0f,
		FLinearColor(1.0f, 0.95f, 0.86f, 1.0f));
	AddLight(FVector(100, -100, 170), 800000.0f, 280.0f,
		FLinearColor(0.86f, 0.92f, 1.0f, 1.0f));
	AddLight(FVector(100, 100, 170), 800000.0f, 280.0f,
		FLinearColor(0.86f, 0.92f, 1.0f, 1.0f));
	AddLight(FVector(0, 0, 195), 700000.0f, 250.0f,
		FLinearColor(0.80f, 0.90f, 1.0f, 1.0f));
	// Low, wide interior fill: without these the 200 m bay reads black from
	// the open front and from the exterior camera.
	AddLight(FVector(0, 0, 60), 550000.0f, 220.0f,
		FLinearColor(1.0f, 0.96f, 0.90f, 1.0f));
	AddLight(FVector(0, 0, 20), 260000.0f, 140.0f,
		FLinearColor(1.0f, 0.97f, 0.92f, 1.0f));
	// Close neutral studio key/fill around the build table so authored part
	// colours stay readable regardless of the star angle at the bay entrance.
	AddLight(FVector(9, -8, 9), 150000.0f, 28.0f,
		FLinearColor(1.0f, 0.97f, 0.93f, 1.0f));
	AddLight(FVector(-8, 7, 7), 120000.0f, 28.0f,
		FLinearColor(0.90f, 0.95f, 1.0f, 1.0f));
	AddLight(FVector(0, 0, 12), 100000.0f, 30.0f,
		FLinearColor(1.0f, 0.98f, 0.95f, 1.0f));
	AddLight(FVector(0, -25, 35), 350000.0f, 120.0f,
		FLinearColor(1.0f, 0.96f, 0.90f, 1.0f));
	AddLight(FVector(0, 25, 35), 350000.0f, 120.0f,
		FLinearColor(1.0f, 0.97f, 0.92f, 1.0f));
	AddLight(FVector(-95, -140, 190), 300000.0f, 120.0f,
		FLinearColor(0.92f, 0.96f, 1.0f, 1.0f));
	AddLight(FVector(-95, 140, 190), 300000.0f, 120.0f,
		FLinearColor(0.92f, 0.96f, 1.0f, 1.0f));
	AddLight(FVector(95, -140, 190), 300000.0f, 120.0f,
		FLinearColor(0.92f, 0.96f, 1.0f, 1.0f));
	AddLight(FVector(95, 140, 190), 300000.0f, 120.0f,
		FLinearColor(0.92f, 0.96f, 1.0f, 1.0f));
	AddLight(FVector(-196, 0, 90), 260000.0f, 130.0f,
		FLinearColor(0.72f, 0.84f, 1.0f, 1.0f));
	AddLight(FVector(0, -145, 90), 240000.0f, 120.0f,
		FLinearColor(0.86f, 0.92f, 1.0f, 1.0f));
	AddLight(FVector(0, 145, 90), 240000.0f, 120.0f,
		FLinearColor(1.0f, 0.95f, 0.88f, 1.0f));
	AddLight(FVector(260, -60, 25), 200000.0f, 100.0f,
		FLinearColor(1.0f, 0.94f, 0.82f, 1.0f));
	AddLight(FVector(260, 60, 25), 200000.0f, 100.0f,
		FLinearColor(1.0f, 0.94f, 0.82f, 1.0f));

	// ---- base / launch-pad lighting -----------------------------------
	// Four floodlight masts around the pad plus a high area light keep the
	// base readable at night. The lights are intentionally always on; during
	// the day they add only a small warm fill.
	const FLinearColor FloodColor(1.0f, 0.92f, 0.78f, 1.0f);
	const FLinearColor MastColor(0.10f, 0.11f, 0.12f, 1.0f);
	const FLinearColor LampColor(1.0f, 0.94f, 0.80f, 1.0f);
	const FVector MastOffsets[4] = {
		FVector(235.0, -45.0, 0.0),
		FVector(235.0, 45.0, 0.0),
		FVector(325.0, -45.0, 0.0),
		FVector(325.0, 45.0, 0.0)
	};
	for (int32 Index = 0; Index < 4; ++Index)
	{
		const FVector& Base = MastOffsets[Index];
		AddMesh(*FString::Printf(TEXT("PadFloodMast_%d"), Index), Cylinder,
			Base + FVector(0.0, 0.0, 13.0), FVector(0.35, 0.35, 26.0),
			MastColor, false);
		AddMesh(*FString::Printf(TEXT("PadFloodHead_%d"), Index), Cube,
			Base + FVector(0.0, 0.0, 26.2), FVector(1.4, 0.8, 0.5),
			LampColor, false);
		AddLight(Base + FVector(0.0, 0.0, 27.0),
			420000.0f, 180.0f, FloodColor);
	}
	// High, wide pad fill.
	AddLight(FVector(280, 0, 42), 600000.0f, 280.0f, FloodColor);
	// Low front apron wash so the hangar face and pad edge read from outside.
	AddLight(FVector(205, -35, 10), 260000.0f, 110.0f,
		FLinearColor(1.0f, 0.90f, 0.76f, 1.0f));
	AddLight(FVector(205, 35, 10), 260000.0f, 110.0f,
		FLinearColor(1.0f, 0.90f, 0.76f, 1.0f));
	// Parking aprons beside the pad (the demo source craft starts here).
	AddLight(FVector(280, 320, 12), 300000.0f, 150.0f, FloodColor);
	AddLight(FVector(280, -320, 12), 300000.0f, 150.0f, FloodColor);
	AddLight(FVector(500, 120, 14), 300000.0f, 160.0f, FloodColor);

	// Red obstruction beacon on the bay roof. Keep it above the ceiling slab:
	// the light used to sit 52 m up inside the bay directly over the pad and
	// tinted the parked craft red, hiding its authored colours.
	AddMesh(TEXT("BaseBeacon"), Sphere, FVector(0.0, 0.0, 201.2),
		FVector(0.8, 0.8, 0.8), FLinearColor(0.8f, 0.06f, 0.04f, 1.0f),
		false);
	AddLight(FVector(0.0, 0.0, 201.6), 120000.0f, 60.0f,
		FLinearColor(1.0f, 0.05f, 0.03f, 1.0f));

	// Exposure is handled by the player controller's global Cosm post
	// process while the VAB is active. A local manual-exposure volume made
	// the open hangar read as a black frame on some drivers, so it is not
	// used here.
}

void ACosmVabHangar::SetDoorOpen(float Alpha)
{
	const float T = FMath::Clamp(Alpha, 0.0f, 1.0f);
	if (DoorLeft)
	{
		DoorLeft->SetRelativeLocation(
			DoorLeftClosed + FVector(0.0, -5000.0 * T, 0.0));
	}
	if (DoorRight)
	{
		DoorRight->SetRelativeLocation(
			DoorRightClosed + FVector(0.0, 5000.0 * T, 0.0));
	}
}

void ACosmVabHangar::SetPlatformLowered(float Alpha)
{
	const float T = FMath::Clamp(Alpha, 0.0f, 1.0f);
	const float LowerCm = 80.0f * T;
	if (Platform)
	{
		Platform->SetRelativeLocation(
			PlatformRaised + FVector(0.0, 0.0, -LowerCm));
	}
	// The stack rides the lift table: keeping CraftRoot fixed made the rocket
	// hover while the platform dropped away under it.
	if (CraftRoot)
	{
		CraftRoot->SetRelativeLocation(
			FVector(0.0, 0.0, 150.0 - LowerCm));
	}
}

FVector ACosmVabHangar::GetCraftWorldLocation() const
{
	return CraftRoot ? CraftRoot->GetComponentLocation() : GetActorLocation();
}

FRotator ACosmVabHangar::GetHangarRotation() const
{
	return GetActorRotation();
}

bool ACosmVabHangar::PadRadiusAt(FCosmBodyHandle Body, const FQuat& BodyRotation, const FVector& RadialUnit, double& OutRadiusM, FVector* OutNormal) const
{
	if (!bHasBodyAnchor || Body != AnchorBody || IsHidden()) { return false; }
	const FVector Ray = BodyRotation.UnrotateVector(RadialUnit);
	const FVector Normal = AnchorBodyRelRot.GetAxisZ();
	const double Denom = Ray | Normal;
	if (Denom < 0.99) { return false; }
	const FVector Deck = AnchorBodyRelPosM + AnchorBodyRelRot.RotateVector(FVector(280.0, 0.0, 1.0));
	const double RadiusM = (Deck | Normal) / Denom;
	if (FVector::DistSquared(Deck, Ray * RadiusM) > FMath::Square(30.0)) { return false; }
	OutRadiusM = RadiusM;
	if (OutNormal) { *OutNormal = BodyRotation.RotateVector(Normal); }
	return true;
}

void ACosmVabHangar::GetLaunchPadWorld(
	FVector& OutLoc, FVector& OutUp, FVector& OutForward) const
{
	const FTransform T = GetActorTransform();
	OutLoc = T.TransformPosition(FVector(28000.0, 0.0, 100.0));
	OutUp = T.GetUnitAxis(EAxis::Z);
	// Face the rocket back toward the open front so the default chase camera
	// looks past the vehicle at the hangar instead of away from it.
	OutForward = -T.GetUnitAxis(EAxis::X);
}

bool ACosmVabHangar::RunwayRadiusAt(FCosmBodyHandle Body, const FQuat& BodyRotation,
	const FVector& RadialUnit, double& OutRadiusM, FVector* OutNormal) const
{
	if (!bHasBodyAnchor || Body != AnchorBody || IsHidden()) { return false; }
	const FVector Radial = RadialUnit.GetSafeNormal();
	if (Radial.IsNearlyZero()) { return false; }
	const FVector Ray = BodyRotation.UnrotateVector(Radial);
	const FVector LocalRay = AnchorBodyRelRot.UnrotateVector(Ray);
	if (LocalRay.Z <= 0.2) { return false; }
	const FVector LocalOrigin = -AnchorBodyRelRot.UnrotateVector(AnchorBodyRelPosM);
	const double T = (RunwayTopZM - LocalOrigin.Z) / LocalRay.Z;
	if (!FMath::IsFinite(T) || T <= 0.0) { return false; }
	const double LocalX = LocalOrigin.X + LocalRay.X * T;
	const double LocalY = LocalOrigin.Y + LocalRay.Y * T;
	if (LocalX < RunwayStartXM || LocalX > RunwayEndXM
		|| FMath::Abs(LocalY) > RunwayHalfWidthM)
	{
		return false;
	}
	OutRadiusM = T;
	if (OutNormal)
	{
		*OutNormal = BodyRotation.RotateVector(AnchorBodyRelRot.GetAxisZ());
	}
	return true;
}

void ACosmVabHangar::GetRunwayWorld(
	FVector& OutLoc, FVector& OutUp, FVector& OutHeading) const
{
	const FTransform T = GetActorTransform();
	OutLoc = T.TransformPosition(FVector(RunwaySpawnXM * 100.0, 0.0, RunwayTopZM * 100.0));
	OutUp = T.GetUnitAxis(EAxis::Z);
	OutHeading = T.GetUnitAxis(EAxis::X);
}

void ACosmVabHangar::SetInteriorLightScale(float Scale)
{
	const float S = FMath::Max(Scale, 0.0f);
	for (int32 I = 0; I < Lights.Num(); ++I)
	{
		if (Lights[I] && LightBaseIntensities.IsValidIndex(I))
		{
			Lights[I]->SetIntensity(LightBaseIntensities[I] * S);
		}
	}
}
