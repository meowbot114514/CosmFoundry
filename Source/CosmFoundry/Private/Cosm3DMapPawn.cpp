#include "Cosm3DMapPawn.h"

#include "CosmArchTrace.h"

#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/Scene.h"
#include "Engine/SkyLight.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "ProceduralMeshComponent.h"
#include "UObject/ConstructorHelpers.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/HUD.h"
#include "UnrealClient.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "EngineUtils.h"
#include "Kismet/GameplayStatics.h"
#include "SceneTypes.h"
#include "SceneView.h"

#include "CosmKepler.h"
#include "CosmBodyVisualActor.h"
#include "CosmLocalMapActor.h"
#include "CosmMapOcclusion.h"
#include "CosmSignal.h"
#include "CosmSignalSubsystem.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmPlayerController.h"
#include "CosmTimeSubsystem.h"
#include "Components/LineBatchComponent.h"
#include "CosmVesselActor.h"
#include "CosmVesselSwarmRenderer.h"
#include "CosmVesselSimulationSubsystem.h"

namespace
{
	constexpr double TwoPi = 2.0 * UE_DOUBLE_PI;

	struct FMapPickProjection
	{
		FIntRect ViewRect;
		FMatrix ViewProjection;

		bool Read(const APlayerController& PC)
		{
			const ULocalPlayer* Player = PC.GetLocalPlayer();
			FSceneViewProjectionData Data;
			if (!Player || !Player->ViewportClient || !Player->GetProjectionData(Player->ViewportClient->Viewport, Data))
			{
				return false;
			}
			ViewRect = Data.GetConstrainedViewRect();
			ViewProjection = Data.ComputeViewProjectionMatrix();
			return true;
		}

		bool Project(const APlayerController& PC, const FVector& WorldCm, FVector2D& OutScreen) const
		{
			return FSceneView::ProjectWorldToScreen(WorldCm, ViewRect, ViewProjection, OutScreen)
				&& PC.PostProcessWorldToScreen(WorldCm, OutScreen, false);
		}
	};

	int32 SwarmOrbitSegments(const FOrbitalElements& Orbit, const FCosmBodyInfo& Body, double ToMapCm, double DistanceCm)
	{
		const double BodyRadius = FMath::Max(Body.SurfaceRadiusM, Body.VisualRadiusM);
		const double OrbitRatio = BodyRadius > 0.0 ? Orbit.SemiMajorAxisM / BodyRadius : 1.0;
		const double ScreenRadius = FMath::Max(Orbit.SemiMajorAxisM * ToMapCm / FMath::Max(DistanceCm, 1.0) * 900.0, 1.0);
		return FMath::Clamp(FMath::RoundToInt(12.0 + 8.0 * FMath::Log2(FMath::Max(OrbitRatio, 1.0))
			+ Orbit.Eccentricity * 24.0 + FMath::Sqrt(ScreenRadius) * 0.5), 16, 96);
	}
	// SDPG_Foreground for markers/labels: they must stay readable even when
	// the projected point is behind a body.
	constexpr uint8 GMapDepth = 1;
	// Orbit curves use SDPG_World so the solid body spheres depth-occlude them.
	// A line passing behind a planet is then hidden instead of painted on top.
	constexpr uint8 GMapOrbitDepth = 0;
	constexpr uint32 SwarmOrbitBatchId = 0x4F52u;

	bool SampleEllipse(const FOrbitalElements& Elements, double ParentGM, double MeanAnomaly,
		CosmKepler::FOrbitalState& OutState)
	{
		FOrbitalElements Sample = Elements;
		Sample.EpochTimeSec = 0.0;
		Sample.MeanAnomalyAtEpoch = MeanAnomaly;
		return CosmKepler::SolveState(Sample, ParentGM, 0.0, OutState);
	}

	bool SampleSwarmOutline(const FOrbitalElements& Elements, double GM, TArrayView<FVector> PointsM)
	{
		if (CosmKepler::SampleEllipseOutline(Elements, PointsM))
		{
			return true;
		}
		// Unbound records use the existing finite anomaly interval for their displayed arc.
		if (!(Elements.SemiMajorAxisM < 0.0 && Elements.Eccentricity > 1.0)
			|| !FMath::IsFinite(Elements.SemiMajorAxisM) || !FMath::IsFinite(Elements.Eccentricity)
			|| !FMath::IsFinite(Elements.InclinationDeg) || !FMath::IsFinite(Elements.AscendingNodeDeg)
			|| !FMath::IsFinite(Elements.ArgPeriapsisDeg))
		{
			return false;
		}
		for (int32 Index = 0; Index < PointsM.Num(); ++Index)
		{
			CosmKepler::FOrbitalState State;
			if (!SampleEllipse(Elements, GM, TwoPi * Index / (PointsM.Num() - 1), State))
			{
				return false;
			}
			PointsM[Index] = State.PosM;
		}
		return true;
	}

	/**
	 * Build the visible part of an unbound conic from a state vector. The
	 * asymptote is clipped by MaxRadiusM (usually the parent SOI), so an escape
	 * trajectory is drawn as a real curve rather than a single vessel point.
	 */
	bool SampleHyperbola(
		const FVector& RelPosM,
		const FVector& RelVelMps,
		double ParentGM,
		double MaxRadiusM,
		int32 Segments,
		TArray<FVector>& OutPoints,
		double& OutEccentricity,
		double& OutVInfMps)
	{
		OutPoints.Reset();
		OutEccentricity = 0.0;
		OutVInfMps = 0.0;
		if (ParentGM <= 0.0 || Segments < 8)
		{
			return false;
		}

		const FVector H = FVector::CrossProduct(RelPosM, RelVelMps);
		const double HMag = H.Size();
		const double R = RelPosM.Size();
		if (HMag < 1.0 || R < 1.0)
		{
			return false;
		}

		const FVector Hhat = H / HMag;
		const FVector EccVec =
			FVector::CrossProduct(RelVelMps, H) / ParentGM
			- RelPosM.GetSafeNormal();
		const double Ecc = EccVec.Size();
		if (Ecc <= 1.000001)
		{
			return false;
		}

		const FVector Phat = EccVec / Ecc;
		const FVector Qhat = FVector::CrossProduct(Hhat, Phat).GetSafeNormal();
		if (Qhat.IsNearlyZero())
		{
			return false;
		}
		const double P = HMag * HMag / ParentGM;
		const double NuInf = FMath::Acos(FMath::Clamp(-1.0 / Ecc, -1.0, 1.0));
		const double NuNow = FMath::Atan2(
			FVector::DotProduct(RelPosM, Qhat),
			FVector::DotProduct(RelPosM, Phat));
		const double SafeMaxR = FMath::Max(MaxRadiusM, R * 1.5);
		const double CosLimit = FMath::Clamp(
			(P / SafeMaxR - 1.0) / Ecc, -1.0, 1.0);
		const double NuLimit = FMath::Min(NuInf * 0.998, FMath::Acos(CosLimit));
		if (NuLimit <= 0.0)
		{
			return false;
		}

		OutEccentricity = Ecc;
		OutVInfMps = FMath::Sqrt(FMath::Max(
			RelVelMps.SizeSquared() - 2.0 * ParentGM / R, 0.0));
		OutPoints.Reserve(Segments + 1);
		for (int32 Index = 0; Index <= Segments; ++Index)
		{
			const double Nu = -NuLimit + (2.0 * NuLimit)
				* static_cast<double>(Index) / Segments;
			const double Radius = P / (1.0 + Ecc * FMath::Cos(Nu));
			if (!FMath::IsFinite(Radius) || Radius <= 0.0)
			{
				continue;
			}
			OutPoints.Add((Phat * FMath::Cos(Nu) + Qhat * FMath::Sin(Nu))
				* Radius);
		}
		return OutPoints.Num() >= 2;
	}

	FColor DimColor(const FColor& Color, float Factor)
	{
		return FColor(
			static_cast<uint8>(FMath::Clamp(Color.R * Factor, 0.0f, 255.0f)),
			static_cast<uint8>(FMath::Clamp(Color.G * Factor, 0.0f, 255.0f)),
			static_cast<uint8>(FMath::Clamp(Color.B * Factor, 0.0f, 255.0f)),
			Color.A);
	}

	FString FormatDurationShort(double Seconds)
	{
		if (Seconds < 60.0)
		{
			return FString::Printf(TEXT("%.0f s"), Seconds);
		}
		if (Seconds < 86400.0)
		{
			return FString::Printf(TEXT("%.1f h"), Seconds / 3600.0);
		}
		return FString::Printf(TEXT("%.1f d"), Seconds / 86400.0);
	}
}

ACosm3DMapPawn::ACosm3DMapPawn()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;

	bUseControllerRotationPitch = false;
	bUseControllerRotationYaw = false;
	bUseControllerRotationRoll = false;

	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("MapRoot"));
	SetRootComponent(SceneRoot);

	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("MapCamera"));
	Camera->SetupAttachment(SceneRoot);
	Camera->bUsePawnControlRotation = false;
	Camera->SetFieldOfView(75.0f);
	// The map scene moves when the focused body moves or when a floating
	// origin rebase happens; motion blur turns that into smeared "ghost"
	// planets. The map is a debug-style view, so render it without blur.
	Camera->PostProcessSettings.bOverride_MotionBlurAmount = true;
	Camera->PostProcessSettings.MotionBlurAmount = 0.0f;
	Camera->PostProcessSettings.bOverride_MotionBlurMax = true;
	Camera->PostProcessSettings.MotionBlurMax = 0.0f;
	// Orbit curves are unlit debug lines. Bloom from a close, bright body
	// sphere was washing the thin vessel orbit out at some zoom/angles; the
	// map is a diagnostic view, so keep it crisp.
	Camera->PostProcessSettings.bOverride_BloomIntensity = true;
	Camera->PostProcessSettings.BloomIntensity = 0.0f;

	// The real world is hidden while the map is open, so the solid bodies need
	// their own lights to read as spheres instead of flat coloured discs.
	KeyLight = CreateDefaultSubobject<UDirectionalLightComponent>(TEXT("MapKeyLight"));
	KeyLight->SetupAttachment(SceneRoot);
	KeyLight->SetMobility(EComponentMobility::Movable);
	KeyLight->SetIntensity(3.2f);
	KeyLight->SetLightColor(FLinearColor(1.0f, 0.97f, 0.92f));
	KeyLight->SetCastShadows(false);
	KeyLight->SetRelativeRotation(FRotator(-52.0f, -38.0f, 0.0f));
	KeyLight->SetVisibility(false);

	SatelliteInstances = CreateDefaultSubobject<UInstancedStaticMeshComponent>(
		TEXT("SatelliteInstances"));
	SatelliteInstances->SetupAttachment(SceneRoot);
	SatelliteInstances->SetMobility(EComponentMobility::Movable);
	SatelliteInstances->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SatelliteInstances->SetGenerateOverlapEvents(false);
	SatelliteInstances->SetCastShadow(false);
	SatelliteInstances->SetVisibility(false);
	if (const UStaticMesh* Plane = LoadObject<UStaticMesh>(
		nullptr, TEXT("/Engine/BasicShapes/Plane.Plane")))
	{
		SatelliteInstances->SetStaticMesh(const_cast<UStaticMesh*>(Plane));
	}

	SatelliteIcons = CreateDefaultSubobject<UInstancedStaticMeshComponent>(
		TEXT("SatelliteIcons"));
	SatelliteIcons->SetupAttachment(SceneRoot);
	SatelliteIcons->SetMobility(EComponentMobility::Movable);
	SatelliteIcons->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SatelliteIcons->SetGenerateOverlapEvents(false);
	SatelliteIcons->SetCastShadow(false);
	SatelliteIcons->SetVisibility(false);
	if (const UStaticMesh* Cone = LoadObject<UStaticMesh>(
		nullptr, TEXT("/Engine/BasicShapes/Cone.Cone")))
	{
		SatelliteIcons->SetStaticMesh(const_cast<UStaticMesh*>(Cone));
	}

	SwarmOrbits = CreateDefaultSubobject<ULineBatchComponent>(
		TEXT("SwarmOrbits"));
	SwarmOrbits->SetupAttachment(SceneRoot);
	SwarmOrbits->SetMobility(EComponentMobility::Movable);
	SwarmOrbits->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SwarmOrbits->SetGenerateOverlapEvents(false);
	SwarmOrbits->SetCastShadow(false);
	SwarmOrbits->SetVisibility(false);

	SignalRouteMesh = CreateDefaultSubobject<UProceduralMeshComponent>(
		TEXT("SignalRouteMesh"));
	SignalRouteMesh->SetupAttachment(SceneRoot);
	SignalRouteMesh->SetMobility(EComponentMobility::Movable);
	SignalRouteMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SignalRouteMesh->SetGenerateOverlapEvents(false);
	SignalRouteMesh->SetCastShadow(false);
	SignalRouteMesh->SetVisibility(false);

	// Fill is a camera-mounted point light: a second directional light would
	// trigger UE's "multiple directional lights" forward-shading warning.
	FillLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("MapFillLight"));
	FillLight->SetupAttachment(Camera);
	FillLight->SetMobility(EComponentMobility::Movable);
	FillLight->SetIntensity(4.0e7f);
	FillLight->SetAttenuationRadius(1.0e9f);
	FillLight->SetLightColor(FLinearColor(0.72f, 0.84f, 1.0f));
	FillLight->SetCastShadows(false);
	FillLight->SetRelativeLocation(FVector::ZeroVector);
	FillLight->SetVisibility(false);

	SetActorEnableCollision(false);
}

void ACosm3DMapPawn::OpenMap(APawn* InReturnPawn, const FVector& InAnchorWorldCm)
{
	COSM_ARCH_SCOPE_CAT(TEXT("OpenMap"), TEXT("Map"));
	ReturnPawn = InReturnPawn;
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	RootWorldCm = InAnchorWorldCm;
	LastWorldOriginCm = World ? World->OriginLocation : FIntVector::ZeroValue;
	SetActorHiddenInGame(false);
	if (USceneComponent* RootComp = GetRootComponent())
	{
		RootComp->SetVisibility(true, true);
	}
	SetActorLocation(RootWorldCm);

	ViewRotation = FRotator(-55.0f, 0.0f, 0.0f);
	bMapActive = true;
	SetActorTickEnabled(true);

	RefreshBodies();

	FocusHandle = Orbit ? Orbit->GetRootBodyHandle() : FCosmBodyHandle();
	if (FindBody(FocusHandle) && Orbit)
	{
		// If the map was opened from a vessel, focus its parent body so the
		// live vessel orbit is visible at a useful scale (a 200 km orbit is
		// invisible when the camera is fitted to the whole star system).
		if (AVessel* Vessel = Cast<AVessel>(ReturnPawn.Get()))
		{
			FOrbitalElements Elements;
			FCosmBodyHandle Parent;
			if (Vessel->GetOrbitElements(Elements, Parent) && FindBody(Parent))
			{
				FocusHandle = Parent;
			}
			else
			{
				const FCosmBodyHandle Soi =
					Orbit->FindSOIBody(Vessel->GetUniversePosMeters());
				if (FindBody(Soi))
				{
					FocusHandle = Soi;
				}
			}
		}
	}
	if (!FindBody(FocusHandle) && !Bodies.IsEmpty())
	{
		FocusHandle = Bodies[0].Handle;
	}

	// A transfer plan may be centered on a different body (for example the
	// star for an interplanetary Hohmann route); focus that center so the
	// planned arc is visible at a useful scale.
	bool bFocusTransferPlan = false;
	if (ACosmPlayerController* PC = Cast<ACosmPlayerController>(GetController()))
	{
		FCosmTransferPlan Plan;
		if (PC->GetActiveTransferPlan(Plan) && FindBody(Plan.CenterBody))
		{
			FocusHandle = Plan.CenterBody;
			bFocusTransferPlan = true;
		}
	}

	if (KeyLight)
	{
		KeyLight->SetVisibility(true);
	}
	if (FillLight)
	{
		FillLight->SetVisibility(true);
	}

	if (!bFocusTransferPlan && Cast<AVessel>(ReturnPawn.Get()))
	{
		FrameVesselOrbit();
	}
	else
	{
		RefitView();
	}
	UpdateCamera();
	UpdateBodySpheres();
	SetWorldVisualsHidden(true);
}

void ACosm3DMapPawn::FrameVesselOrbit()
{
	COSM_ARCH_SCOPE_CAT(TEXT("FrameVesselOrbit"), TEXT("Map"));
	AVessel* Vessel = Cast<AVessel>(ReturnPawn.Get());
	if (!Vessel)
	{
		return;
	}
	FOrbitalElements Elements;
	FCosmBodyHandle Parent;
	if (!Vessel->GetOrbitElements(Elements, Parent) || !FindBody(Parent))
	{
		return;
	}
	const FCosmBodyInfo* ParentInfo = FindBody(Parent);
	if (!ParentInfo)
	{
		return;
	}
	FocusHandle = Parent;
	const double ApM = FMath::Max(
		Elements.SemiMajorAxisM * (1.0 + Elements.Eccentricity), 1.0);
	const double SpanCm = FMath::Max(ApM * 2.2,
		ParentInfo->SurfaceRadiusM * 1.1) * MapScale * 100.0;
	OrbitDistanceCm = FMath::Clamp(
		SpanCm * 1.7, MinDistanceCm, MaxDistanceCm);
	UpdateCamera();
}

void ACosm3DMapPawn::SetFocusBody(const FCosmBodyHandle& Handle)
{
	if (!FindBody(Handle))
	{
		return;
	}
	FocusHandle = Handle;
	if (bMapActive)
	{
		RefitView();
		UpdateCamera();
	}
}

void ACosm3DMapPawn::CloseMap()
{
	COSM_ARCH_SCOPE_CAT(TEXT("CloseMap"), TEXT("Map"));
	for (const TPair<int32, TObjectPtr<UStaticMeshComponent>>& Pair : BodySphereComponents)
	{
		if (Pair.Value)
		{
			Pair.Value->SetVisibility(false, true);
		}
	}
	if (KeyLight)
	{
		KeyLight->SetVisibility(false);
	}
	if (FillLight)
	{
		FillLight->SetVisibility(false);
	}
	SetWorldVisualsHidden(false);
	bMapActive = false;
	SetActorTickEnabled(false);
}

void ACosm3DMapPawn::SetWorldVisualsHidden(bool bHideVisuals)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	if (bHideVisuals)
	{
		HiddenMapActors.Reset();
		auto HideActor = [this](AActor* Actor)
		{
			if (Actor && !Actor->IsHidden())
			{
				Actor->SetActorHiddenInGame(true);
				HiddenMapActors.Add(Actor);
			}
		};
		for (TActorIterator<ACosmPlanetActor> It(World); It; ++It)
		{
			HideActor(*It);
		}
		for (TActorIterator<ACosmBodyVisualActor> It(World); It; ++It)
		{
			HideActor(*It);
			// The sun disc is built at real universe scale (12,000 km radius)
			// while the map camera lives in map-scale space; the camera can be
			// inside it even though it is astronomically far away. Force the
			// scene root off as well, otherwise the disc can fill the whole map
			// with a flat yellow/white overlay and hide every orbit.
			if (USceneComponent* RootComp = It->GetRootComponent())
			{
				RootComp->SetVisibility(false, true);
			}
		}
		for (TActorIterator<ACosmLocalMapActor> It(World); It; ++It)
		{
			HideActor(*It);
		}
		for (TActorIterator<AVessel> It(World); It; ++It)
		{
			HideActor(*It);
		}
		for (TActorIterator<ACosmVesselSwarmRenderer> It(World); It; ++It)
		{
			HideActor(*It);
		}
		// The map background should be black space, not the planet's blue sky.
		// The debug-drawn map is unlit, so hiding sky/atmosphere/lighting is
		// safe and gives a dedicated black backdrop.
		for (TActorIterator<ASkyAtmosphere> It(World); It; ++It)
		{
			HideActor(*It);
		}
		for (TActorIterator<AExponentialHeightFog> It(World); It; ++It)
		{
			HideActor(*It);
		}
		for (TActorIterator<ASkyLight> It(World); It; ++It)
		{
			HideActor(*It);
		}
		for (TActorIterator<ADirectionalLight> It(World); It; ++It)
		{
			HideActor(*It);
		}

		// Fallback for legacy level actors that are not one of the known
		// classes (for example a template sky sphere): hide every remaining
		// visible actor except the map pawn, the HUD and the deep-space galaxy
		// dome. A giant sky/star mesh left visible at map scale is what turns
		// the whole system view yellow and hides the orbit lines.
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			AActor* Actor = *It;
			if (!Actor || Actor == this || Actor->IsHidden()
				|| Actor->IsA<AHUD>()
				|| Actor->ActorHasTag(TEXT("CosmSpaceSky")))
			{
				continue;
			}
			HideActor(Actor);
		}
	}
	else
	{
		for (const TWeakObjectPtr<AActor>& Weak : HiddenMapActors)
		{
			if (AActor* Actor = Weak.Get())
			{
				Actor->SetActorHiddenInGame(false);
				if (Cast<ACosmBodyVisualActor>(Actor))
				{
					if (USceneComponent* RootComp = Actor->GetRootComponent())
					{
						RootComp->SetVisibility(true, true);
					}
				}
			}
		}
		HiddenMapActors.Reset();
	}
}

void ACosm3DMapPawn::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	// Three frames of life: enough that the HUD debug-text list survives a
	// hitched frame, short enough that nothing echoes after the camera or a
	// floating origin moves. (The old fixed 0.1 s left ~7 ghost copies.)
	MapDrawLifeTime = FMath::Max(DeltaSeconds * 3.0f, 0.01f);

	if (!bMapActive)
	{
		return;
	}

	// Only an actual world-origin rebase moves the map root. Following the
	// continuous frame-drag/UniverseOriginM every tick would translate the
	// whole map and leave every short-lived debug line/text as an echo.
	if (UWorld* World = GetWorld())
	{
		if (World->OriginLocation != LastWorldOriginCm)
		{
			const FVector DeltaCm(
				static_cast<double>(World->OriginLocation.X - LastWorldOriginCm.X),
				static_cast<double>(World->OriginLocation.Y - LastWorldOriginCm.Y),
				static_cast<double>(World->OriginLocation.Z - LastWorldOriginCm.Z));
			RootWorldCm -= DeltaCm;
			LastWorldOriginCm = World->OriginLocation;
			SetActorLocation(RootWorldCm);
		}
	}

	RefreshBodies();
	UpdateBodySpheres();

	if (!FindBody(FocusHandle))
	{
		UWorld* World = GetWorld();
		UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
		FocusHandle = Orbit ? Orbit->GetRootBodyHandle() : FCosmBodyHandle();
		if (!FindBody(FocusHandle) && !Bodies.IsEmpty())
		{
			FocusHandle = Bodies[0].Handle;
		}
	}

	UpdateCamera();
	DrawMap();
}

void ACosm3DMapPawn::RotateBy(float DeltaX, float DeltaY)
{
	if (!bMapActive)
	{
		return;
	}

	ViewRotation.Yaw += DeltaX * RotateSensitivity;
	ViewRotation.Pitch = FMath::Clamp(ViewRotation.Pitch - DeltaY * RotateSensitivity, -89.0f, 89.0f);
	ViewRotation.Roll = 0.0f;
}

void ACosm3DMapPawn::ZoomBy(float Steps)
{
	if (!bMapActive || FMath::IsNearlyZero(Steps))
	{
		return;
	}

	const double Factor = FMath::Pow(static_cast<double>(ZoomStepFactor), -static_cast<double>(Steps));
	OrbitDistanceCm = FMath::Clamp(OrbitDistanceCm * Factor, MinDistanceCm, MaxDistanceCm);
}

void ACosm3DMapPawn::CycleFocus(int32 Direction)
{
	if (!bMapActive)
	{
		return;
	}

	RefreshBodies();
	if (Bodies.IsEmpty())
	{
		return;
	}

	int32 Index = INDEX_NONE;
	for (int32 BodyIndex = 0; BodyIndex < Bodies.Num(); ++BodyIndex)
	{
		if (Bodies[BodyIndex].Handle.Handle == FocusHandle.Handle)
		{
			Index = BodyIndex;
			break;
		}
	}

	const int32 Step = Direction >= 0 ? 1 : -1;
	Index = (Index == INDEX_NONE) ? 0 : (Index + Step + Bodies.Num()) % Bodies.Num();
	FocusHandle = Bodies[Index].Handle;
	RefitView();
}

void ACosm3DMapPawn::RefitView()
{
	const FCosmBodyInfo* Focus = FindBody(FocusHandle);
	if (!Focus)
	{
		return;
	}

	const double ToMapCm = MapScale * 100.0;
	double SpanCm = FMath::Max(Focus->SurfaceRadiusM * 8.0, Focus->VisualRadiusM * 4.0) * ToMapCm;

	if (Focus->ParentHandle.IsValid())
	{
		SpanCm = FMath::Max(SpanCm, Focus->SOIRadiusM * 1.6 * ToMapCm);

		for (const FCosmBodyInfo& Body : Bodies)
		{
			if (!Body.ParentHandle.IsValid() || Body.ParentHandle.Handle != Focus->Handle.Handle)
			{
				continue;
			}
			const double DistanceCm = FVector::Dist(Body.UniPosM, Focus->UniPosM) * ToMapCm;
			const double ChildRadiusCm = FMath::Max(Body.SurfaceRadiusM, Body.VisualRadiusM) * ToMapCm;
			SpanCm = FMath::Max(SpanCm, (DistanceCm + ChildRadiusCm) * 1.25);
		}
	}
	else
	{
		SpanCm = FMath::Max(SpanCm, SystemRadiusCm);
	}

	OrbitDistanceCm = FMath::Clamp(SpanCm * 1.6, MinDistanceCm, MaxDistanceCm);
}

FCosmBodyHandle ACosm3DMapPawn::HitTestBodyAtScreen(APlayerController* PC)
{
	if (!bMapActive || !PC)
	{
		return FCosmBodyHandle();
	}

	float MouseX = 0.0f;
	float MouseY = 0.0f;
	if (!PC->GetMousePosition(MouseX, MouseY))
	{
		return FCosmBodyHandle();
	}

	RefreshBodies();
	const FVector2D MousePos(MouseX, MouseY);
	const FVector CameraRight = Camera->GetRightVector();

	// Hit the solid sphere, not a fixed 45 px radius around its centre.
	double BestScore = 1.0;
	FCosmBodyHandle Best;
	for (const FCosmBodyInfo& Body : Bodies)
	{
		const FVector Center = BodyMapPos(Body);
		FVector2D ScreenPos;
		if (!UGameplayStatics::ProjectWorldToScreen(PC, Center, ScreenPos, true))
		{
			continue;
		}

		const double RadiusCm = GetMapBodyRadiusCm(Body);
		FVector2D EdgePos;
		double ScreenRadius = 12.0;
		if (UGameplayStatics::ProjectWorldToScreen(
			PC, Center + CameraRight * RadiusCm, EdgePos, true))
		{
			ScreenRadius = FMath::Max((EdgePos - ScreenPos).Size(), 8.0);
		}

		const double Score = (ScreenPos - MousePos).Size() / ScreenRadius;
		if (Score <= 1.0 && Score < BestScore)
		{
			BestScore = Score;
			Best = Body.Handle;
		}
	}
	return Best;
}

AVessel* ACosm3DMapPawn::HitTestVesselMarkerAtScreen(
	APlayerController* PC, double RadiusPx) const
{
	if (!bMapActive || !PC || RadiusPx <= 0.0)
	{
		return nullptr;
	}
	float MouseX = 0.0f;
	float MouseY = 0.0f;
	if (!PC->GetMousePosition(MouseX, MouseY))
	{
		return nullptr;
	}
	const FVector2D MousePos(MouseX, MouseY);
	AVessel* Current = Cast<AVessel>(ReturnPawn.Get());
	AVessel* Best = nullptr;
	double BestDistSq = RadiusPx * RadiusPx;
	AVessel* BestOther = nullptr;
	double BestOtherDistSq = RadiusPx * RadiusPx;
	for (TActorIterator<AVessel> It(GetWorld()); It; ++It)
	{
		AVessel* Vessel = *It;
		if (!Vessel)
		{
			continue;
		}
		FVector2D ScreenPos;
		if (!ProjectUniverseToScreen(
			Vessel->GetUniversePosMeters(), ScreenPos))
		{
			continue;
		}
		const double DistSq = FVector2D::DistSquared(ScreenPos, MousePos);
		if (DistSq <= BestDistSq)
		{
			BestDistSq = DistSq;
			Best = Vessel;
		}
		if (Vessel != Current && DistSq <= BestOtherDistSq)
		{
			BestOtherDistSq = DistSq;
			BestOther = Vessel;
		}
	}
	// Two ships sharing an orbit can be a couple of pixels apart. Once the
	// player clicks a cluster, switch to a different ship rather than
	// re-selecting the one already under control.
	return BestOther ? BestOther : Best;
}

bool ACosm3DMapPawn::SelectAtScreen(APlayerController* PC)
{
	COSM_ARCH_SCOPE_CAT(TEXT("SelectAtScreen"), TEXT("Map"));
	const FName SwarmId = HitTestSwarmAtScreen(PC);
	if (!SwarmId.IsNone())
	{
		FocusSwarmRecord(SwarmId);
		return true;
	}
	const FCosmBodyHandle Best = HitTestBodyAtScreen(PC);
	if (Best.IsValid())
	{
		FocusHandle = Best;
		SelectedSwarmId = NAME_None;
		RefitView();
		return true;
	}
	return false;
}

FName ACosm3DMapPawn::HitTestSwarmAtScreen(APlayerController* PC) const
{
	if (!bMapActive || !PC)
	{
		return NAME_None;
	}
	UWorld* World = GetWorld();
	UCosmVesselSimulationSubsystem* Swarm = World
		? World->GetSubsystem<UCosmVesselSimulationSubsystem>() : nullptr;
	if (!Swarm)
	{
		return NAME_None;
	}
	float MouseX = 0.0f;
	float MouseY = 0.0f;
	if (!PC->GetMousePosition(MouseX, MouseY))
	{
		return NAME_None;
	}
	const FVector2D Mouse(MouseX, MouseY);
	double BestDistSq = 24.0 * 24.0;
	FMapPickProjection Projection;
	if (!Projection.Read(*PC))
	{
		return NAME_None;
	}
	FName BestId = NAME_None;
	for (const FCosmVesselRecord& Record : Swarm->GetRecords())
	{
		FVector2D Screen;
		const FVector WorldCm = RootWorldCm + (Record.PositionM - RootBodyUniM) * (MapScale * 100.0);
		if (!Projection.Project(*PC, WorldCm, Screen))
		{
			continue;
		}
		const double DistSq = FVector2D::DistSquared(Screen, Mouse);
		if (DistSq <= BestDistSq)
		{
			BestDistSq = DistSq;
			BestId = Record.Id;
		}
	}
	return BestId;
}

FName ACosm3DMapPawn::HitTestSwarmOrbitAtScreen(APlayerController* PC) const
{
	if (!bMapActive || !PC)
	{
		return NAME_None;
	}
	UWorld* World = GetWorld();
	UCosmVesselSimulationSubsystem* Swarm = World
		? World->GetSubsystem<UCosmVesselSimulationSubsystem>() : nullptr;
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!Swarm || !Orbit)
	{
		return NAME_None;
	}
	float MouseX = 0.0f;
	float MouseY = 0.0f;
	if (!PC->GetMousePosition(MouseX, MouseY))
	{
		return NAME_None;
	}
	const FVector2D Mouse(MouseX, MouseY);
	TArray<FCosmBodyInfo> BodyInfos;
	Orbit->GetAllBodies(BodyInfos);
	TMap<uint32, FCosmBodyInfo> BodyMap;
	for (const FCosmBodyInfo& Info : BodyInfos)
	{
		BodyMap.Add(Info.Handle.Handle, Info);
	}
	double BestDistSq = 10.0 * 10.0;
	FName BestId = NAME_None;
	FMapPickProjection Projection;
	if (!Projection.Read(*PC))
	{
		return NAME_None;
	}
	const double ToMapCm = MapScale * 100.0;
	TArray<FVector, TInlineAllocator<97>> PointsM;
	for (const FCosmVesselRecord& Record : Swarm->GetRecords())
	{
		const FCosmBodyInfo* Body = BodyMap.Find(Record.Body.Handle);
		if (!Body || Body->GM <= 0.0)
		{
			continue;
		}
		FVector2D PrevScreen;
		bool bHavePrev = false;
		PointsM.SetNumUninitialized(SwarmOrbitSegments(Record.Elements, *Body, ToMapCm, OrbitDistanceCm) + 1);
		if (!SampleSwarmOutline(Record.Elements, Body->GM, PointsM))
		{
			continue;
		}
		for (const FVector& PointM : PointsM)
		{
			FVector2D Screen;
			const FVector WorldCm = RootWorldCm + (Body->UniPosM - RootBodyUniM + PointM) * ToMapCm;
			if (!Projection.Project(*PC, WorldCm, Screen))
			{
				bHavePrev = false;
				continue;
			}
			if (bHavePrev)
			{
				const FVector2D AB = Screen - PrevScreen;
				const double LenSq = AB.SizeSquared();
				double T = 0.0;
				if (LenSq > UE_DOUBLE_SMALL_NUMBER)
				{
					T = FMath::Clamp(
						FVector2D::DotProduct(Mouse - PrevScreen, AB) / LenSq,
						0.0, 1.0);
				}
				const FVector2D Closest = PrevScreen + AB * T;
				const double DistSq = FVector2D::DistSquared(Mouse, Closest);
				if (DistSq < BestDistSq)
				{
					BestDistSq = DistSq;
					BestId = Record.Id;
				}
			}
			PrevScreen = Screen;
			bHavePrev = true;
		}
	}
	return BestId;
}

void ACosm3DMapPawn::FocusSwarmRecord(FName Id)
{
	UWorld* World = GetWorld();
	UCosmVesselSimulationSubsystem* Swarm = World
		? World->GetSubsystem<UCosmVesselSimulationSubsystem>() : nullptr;
	if (!Swarm)
	{
		return;
	}
	if (const FCosmVesselRecord* Record = Swarm->FindRecord(Id))
	{
		SelectedSwarmId = Id;
		FocusHandle = Record->Body;
		LastSwarmOrbitRefreshSec = -1.0;
		OrbitDistanceCm = FMath::Clamp(
			FMath::Max(GetFocusRadiusCm() * 1.2, 2.0e4),
			MinDistanceCm, MaxDistanceCm);
		UpdateCamera();
	}
}

void ACosm3DMapPawn::ClearSelectedSwarm()
{
	if (SelectedSwarmId.IsNone())
	{
		return;
	}
	SelectedSwarmId = NAME_None;
	LastSwarmOrbitRefreshSec = -1.0;
	UpdateCamera();
}

bool ACosm3DMapPawn::HitTestOrbitAtScreen(
	APlayerController* PC,
	const FOrbitalElements& Elements,
	const FCosmBodyInfo& Parent,
	double EarliestTimeSec,
	double& OutTimeSec,
	double& OutDistPx) const
{
	OutTimeSec = 0.0;
	OutDistPx = 1.0e9;
	if (!bMapActive || !PC || Parent.GM <= 0.0
		|| Elements.SemiMajorAxisM <= 0.0
		|| Elements.Eccentricity >= 1.0)
	{
		return false;
	}
	const double MeanMotion = FMath::Sqrt(
		Parent.GM / (Elements.SemiMajorAxisM * Elements.SemiMajorAxisM
			* Elements.SemiMajorAxisM));
	if (MeanMotion <= 0.0)
	{
		return false;
	}
	const double PeriodSec = TwoPi / MeanMotion;

	float MouseX = 0.0f;
	float MouseY = 0.0f;
	if (!PC->GetMousePosition(MouseX, MouseY))
	{
		return false;
	}
	const FVector2D MousePos(MouseX, MouseY);
	const FVector ParentMap = BodyMapPos(Parent);
	const double ToMapCm = MapScale * 100.0;
	const int32 Segments = FMath::Clamp(OrbitSegments * 2, 96, 512);

	double BestDistPx = 18.0;
	double BestMeanAnomaly = 0.0;
	bool bHit = false;
	for (int32 Index = 0; Index <= Segments; ++Index)
	{
		const double MeanAnomaly = TwoPi
			* static_cast<double>(Index) / Segments;
		CosmKepler::FOrbitalState State;
		if (!SampleEllipse(Elements, Parent.GM, MeanAnomaly, State))
		{
			break;
		}
		FVector2D ScreenPos;
		if (!UGameplayStatics::ProjectWorldToScreen(
			PC, ParentMap + State.PosM * ToMapCm, ScreenPos, true))
		{
			continue;
		}
		const double DistPx = (ScreenPos - MousePos).Size();
		if (DistPx < BestDistPx)
		{
			BestDistPx = DistPx;
			BestMeanAnomaly = MeanAnomaly;
			bHit = true;
		}
	}
	if (!bHit)
	{
		return false;
	}

	double DeltaM = FMath::Fmod(
		BestMeanAnomaly - Elements.MeanAnomalyAtEpoch, TwoPi);
	if (DeltaM < 0.0)
	{
		DeltaM += TwoPi;
	}
	double NodeTimeSec = Elements.EpochTimeSec + DeltaM / MeanMotion;
	if (NodeTimeSec < EarliestTimeSec && PeriodSec > 1.0)
	{
		const double Delta = EarliestTimeSec - NodeTimeSec;
		NodeTimeSec += FMath::CeilToDouble(Delta / PeriodSec) * PeriodSec;
	}
	OutTimeSec = NodeTimeSec;
	OutDistPx = BestDistPx;
	return true;
}

bool ACosm3DMapPawn::HitTestVesselOrbitAtScreen(
	APlayerController* PC, double& OutNodeTimeSec)
{
	if (!bMapActive || !PC || !ReturnPawn.IsValid())
	{
		return false;
	}
	AVessel* Vessel = Cast<AVessel>(ReturnPawn.Get());
	UWorld* World = GetWorld();
	UCosmTimeSubsystem* Time = World
		? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	if (!Vessel || !World)
	{
		return false;
	}

	FOrbitalElements Elements;
	FCosmBodyHandle ParentHandle;
	if (!Vessel->GetOrbitElements(Elements, ParentHandle))
	{
		return false;
	}
	const FCosmBodyInfo* Parent = FindBody(ParentHandle);
	if (!Parent || Parent->GM <= 0.0)
	{
		return false;
	}
	const double Now = Time ? Time->GetUniverseTime() : 0.0;
	double DistPx = 0.0;
	return HitTestOrbitAtScreen(
		PC, Elements, *Parent, Now + 5.0, OutNodeTimeSec, DistPx);
}

bool ACosm3DMapPawn::HitTestManeuverOrbitAtScreen(
	APlayerController* PC,
	int32& OutStageIndex,
	double& OutNodeTimeSec,
	bool& bOutAppendStage)
{
	OutStageIndex = INDEX_NONE;
	OutNodeTimeSec = 0.0;
	bOutAppendStage = false;
	ACosmPlayerController* MapPC =
		Cast<ACosmPlayerController>(PC);
	if (!MapPC)
	{
		return false;
	}
	TArray<FCosmManeuverNode> Nodes;
	MapPC->GetManeuverNodeChain(Nodes);
	if (Nodes.IsEmpty())
	{
		return false;
	}
	UWorld* World = GetWorld();
	UCosmTimeSubsystem* Time = World
		? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	const double Now = Time ? Time->GetUniverseTime() : 0.0;

	double BestDist = 18.0;
	int32 BestStage = INDEX_NONE;
	double BestTime = 0.0;
	bool bBestAppend = false;

	// Every stage's base orbit: stage 0 is the live vessel orbit, stage n is
	// the previous stage's predicted result orbit.
	for (int32 Index = 0; Index < Nodes.Num(); ++Index)
	{
		if (!Nodes[Index].bValid)
		{
			continue;
		}
		const FCosmBodyInfo* Parent = FindBody(Nodes[Index].ParentBody);
		if (!Parent)
		{
			continue;
		}
		const double Earliest = Index == 0
			? Now + 5.0
			: FMath::Max(Now + 5.0, Nodes[Index - 1].NodeTimeSec + 5.0);
		double TimeSec = 0.0;
		double DistPx = 0.0;
		if (HitTestOrbitAtScreen(
			PC, Nodes[Index].BaseElements, *Parent,
			Earliest, TimeSec, DistPx)
			&& DistPx < BestDist)
		{
			BestDist = DistPx;
			BestStage = Index;
			BestTime = TimeSec;
			bBestAppend = false;
		}
	}

	// The final preview orbit has no following stage yet. Clicking it appends
	// a new stage at that point (click-to-NODE+). Base-orbit hits take
	// priority so a nearly identical final preview does not steal the click.
	const FCosmManeuverNode& Last = Nodes.Last();
	if (BestStage == INDEX_NONE && Last.bResultBound)
	{
		if (const FCosmBodyInfo* Parent = FindBody(Last.ParentBody))
		{
			const double Earliest = FMath::Max(
				Now + 5.0, Last.NodeTimeSec + 5.0);
			double TimeSec = 0.0;
			double DistPx = 0.0;
			if (HitTestOrbitAtScreen(
				PC, Last.ResultElements, *Parent,
				Earliest, TimeSec, DistPx)
				&& DistPx < BestDist)
			{
				BestDist = DistPx;
				BestStage = Nodes.Num();
				BestTime = TimeSec;
				bBestAppend = true;
			}
		}
	}

	if (BestStage == INDEX_NONE)
	{
		return false;
	}
	OutStageIndex = BestStage;
	OutNodeTimeSec = BestTime;
	bOutAppendStage = bBestAppend;
	return true;
}

void ACosm3DMapPawn::RefreshBodies()
{
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!Orbit)
	{
		Bodies.Reset();
		return;
	}

	Orbit->GetAllBodies(Bodies);
	Bodies.Sort([](const FCosmBodyInfo& A, const FCosmBodyInfo& B)
	{
		return A.Handle.Handle < B.Handle.Handle;
	});

	RootBodyUniM = FVector::ZeroVector;
	Orbit->GetBodyPosition(Orbit->GetRootBodyHandle(), RootBodyUniM);

	const double ToMapCm = MapScale * 100.0;
	SystemRadiusCm = 1.0e5;
	for (const FCosmBodyInfo& Body : Bodies)
	{
		if (!Body.ParentHandle.IsValid() || Body.ParentHandle.Handle != Orbit->GetRootBodyHandle().Handle)
		{
			continue;
		}

		double ReachM = FVector::Dist(Body.UniPosM, RootBodyUniM)
			+ FMath::Max(Body.SurfaceRadiusM, Body.VisualRadiusM);

		FOrbitalElements Elements;
		if (Orbit->GetBodyElements(Body.Handle, Elements))
		{
			ReachM = FMath::Max(ReachM, Elements.SemiMajorAxisM * (1.0 + Elements.Eccentricity));
		}
		SystemRadiusCm = FMath::Max(SystemRadiusCm, ReachM * ToMapCm);
	}
}

FVector ACosm3DMapPawn::BodyMapPos(const FCosmBodyInfo& Body) const
{
	return RootWorldCm + (Body.UniPosM - RootBodyUniM) * (MapScale * 100.0);
}

bool ACosm3DMapPawn::ProjectUniverseToScreen(
	const FVector& UniPosM, FVector2D& OutScreen) const
{
	UWorld* World = GetWorld();
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	if (!PC)
	{
		return false;
	}
	const FVector WorldCm = RootWorldCm
		+ (UniPosM - RootBodyUniM) * (MapScale * 100.0);
	return UGameplayStatics::ProjectWorldToScreen(
		PC, WorldCm, OutScreen, false);
}

bool ACosm3DMapPawn::IsSurfaceDirectionVisible(
	const FCosmBodyInfo& Body, const FVector& Dir, double MinDot) const
{
	if (!Camera)
	{
		return true;
	}
	const FVector ToCamera = (Camera->GetComponentLocation() - BodyMapPos(Body))
		.GetSafeNormal();
	return FVector::DotProduct(Dir.GetSafeNormal(), ToCamera) > MinDot;
}

bool ACosm3DMapPawn::IsUniversePointOccluded(const FVector& UniPosM) const
{
	if (!Camera || !bMapActive)
	{
		return false;
	}
	const FVector CameraPos = Camera->GetComponentLocation();
	const FVector PointWorldCm = RootWorldCm
		+ (UniPosM - RootBodyUniM) * (MapScale * 100.0);
	for (const FCosmBodyInfo& Body : Bodies)
	{
		const double RadiusCm = GetMapBodyRadiusCm(Body);
		if (RadiusCm <= 0.0)
		{
			continue;
		}
		if (CosmMapOcclusion::IsPointOccludedBySphere(
			CameraPos, PointWorldCm, BodyMapPos(Body), RadiusCm))
		{
			return true;
		}
	}
	return false;
}

float ACosm3DMapPawn::GetMapLineThickness() const
{
	// Debug lines are in world-space units. A fixed 2.5 cm line disappears
	// once the camera is more than a few metres from it; scale with the orbit
	// distance so one-pixel-plus lines survive the whole system view.
	const double DistanceCm = FMath::Max(OrbitDistanceCm, 1.0);
	return static_cast<float>(FMath::Clamp(DistanceCm * 0.0015, 2.0, 5000.0));
}

float ACosm3DMapPawn::GetMapPointSize() const
{
	// DrawDebugPoint's size is effectively a screen-space sprite size, not a
	// world radius. Scaling it with distance turns the vessel/apsis markers
	// into huge yellow squares that cover the whole system map.
	return 5.0f;
}

bool ACosm3DMapPawn::IsMapSegmentOccluded(
	const FVector& StartWorldCm, const FVector& EndWorldCm) const
{
	if (!Camera)
	{
		return false;
	}
	const FVector CameraPos = Camera->GetComponentLocation();
	for (const FCosmBodyInfo& Body : Bodies)
	{
		const double RadiusCm = GetMapBodyRadiusCm(Body);
		if (RadiusCm <= 0.0)
		{
			continue;
		}
		if (CosmMapOcclusion::IsSegmentOccludedBySphere(
			CameraPos, StartWorldCm, EndWorldCm,
			BodyMapPos(Body), RadiusCm))
		{
			return true;
		}
	}
	return false;
}

void ACosm3DMapPawn::DrawMapLine(
	UWorld* World,
	const FVector& Start,
	const FVector& End,
	const FColor& Color,
	float PixelWidth,
	bool bIgnoreOcclusion) const
{
	if (!World)
	{
		return;
	}
	// Depth-tested debug lines still leak through the solid body meshes on
	// some renderer paths. Clip against the body spheres explicitly so an
	// orbit behind a planet is never painted across the disc.
	if (!bIgnoreOcclusion && IsMapSegmentOccluded(Start, End))
	{
		return;
	}
	const FVector CameraPos = Camera
		? Camera->GetComponentLocation() : FVector::ZeroVector;
	const double DistCm = FMath::Max(
		FVector::Dist(CameraPos, (Start + End) * 0.5), 1.0);
	double ViewH = 900.0;
	if (GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport)
	{
		const FIntPoint Size = GEngine->GameViewport->Viewport->GetSizeXY();
		if (Size.Y > 0)
		{
			ViewH = static_cast<double>(Size.Y);
		}
	}
	const double FOVDeg = Camera ? Camera->FieldOfView : 75.0;
	const double FOVRad = FMath::DegreesToRadians(FOVDeg);
	const double WorldPerPixel = 2.0 * DistCm * FMath::Tan(FOVRad * 0.5) / ViewH;
	const double Thickness = FMath::Clamp(
		WorldPerPixel * static_cast<double>(FMath::Max(PixelWidth, 0.5f)),
		0.5, 1.0e9);
	DrawDebugLine(World, Start, End, Color, false, MapDrawLifeTime,
		GMapOrbitDepth, static_cast<float>(Thickness));
}

double ACosm3DMapPawn::GetMapBodyRadiusCm(const FCosmBodyInfo& Body) const
{
	const double RadiusM = Body.SurfaceRadiusM > 0.0
		? Body.SurfaceRadiusM : Body.VisualRadiusM;
	const double TrueRadiusCm =
		FMath::Max(RadiusM, 1.0) * MapScale * 100.0;

	// Keep a small readable marker at system zoom while preserving true scale
	// when the camera is close. Previously a true-radius sphere at 3e8 cm was
	// sub-pixel, so planets disappeared and only labels remained.
	const FVector CameraPos = Camera
		? Camera->GetComponentLocation() : FVector::ZeroVector;
	const double DistanceCm = FMath::Max(
		FVector::Dist(CameraPos, BodyMapPos(Body)), 1.0);
	// Minimum ~5 px screen radius: at system zoom the true radius is far below
	// one pixel, which used to leave only floating labels with no planet.
	// There is deliberately NO maximum clamp: at close range the body keeps its
	// true map radius. Capping it to a fraction of the camera distance made the
	// planet shrink while zooming in and gave it the wrong thickness at max zoom.
	const double MinRadiusCm = DistanceCm * 0.010;
	return FMath::Max(TrueRadiusCm, MinRadiusCm);
}

FVector ACosm3DMapPawn::FocusMapPos() const
{
	if (!SelectedSwarmId.IsNone())
	{
		if (const UWorld* World = GetWorld())
		{
			if (const UCosmVesselSimulationSubsystem* Swarm =
				World->GetSubsystem<UCosmVesselSimulationSubsystem>())
			{
				if (const FCosmVesselRecord* Record =
					Swarm->FindRecord(SelectedSwarmId))
				{
					return RootWorldCm
						+ (Record->PositionM - RootBodyUniM) * (MapScale * 100.0);
				}
			}
		}
	}
	if (const FCosmBodyInfo* Focus = FindBody(FocusHandle))
	{
		return BodyMapPos(*Focus);
	}
	return RootWorldCm;
}

const FCosmBodyInfo* ACosm3DMapPawn::FindBody(const FCosmBodyHandle& Handle) const
{
	if (!Handle.IsValid())
	{
		return nullptr;
	}
	for (const FCosmBodyInfo& Body : Bodies)
	{
		if (Body.Handle.Handle == Handle.Handle)
		{
			return &Body;
		}
	}
	return nullptr;
}

double ACosm3DMapPawn::GetFocusRadiusCm() const
{
	const FCosmBodyInfo* Focus = FindBody(FocusHandle);
	if (!Focus)
	{
		return 0.0;
	}
	const double RadiusM = Focus->SurfaceRadiusM > 0.0
		? Focus->SurfaceRadiusM : Focus->VisualRadiusM;
	return FMath::Max(RadiusM, 1.0) * MapScale * 100.0;
}

void ACosm3DMapPawn::UpdateCamera()
{
	// Never put the camera inside the focused body's solid sphere, and stop
	// zooming at ~3 radii so the maximum zoom still shows the body as a disc
	// with a visible limb instead of filling the whole viewport with its
	// featureless surface.
	const double MinDistCm = FMath::Max(
		MinDistanceCm, GetFocusRadiusCm() * 3.0 + 50.0);
	OrbitDistanceCm = FMath::Clamp(OrbitDistanceCm, MinDistCm, MaxDistanceCm);

	const FVector Target = FocusMapPos();
	const FVector CameraLocation = Target - ViewRotation.Vector() * OrbitDistanceCm;
	Camera->SetWorldLocationAndRotation(CameraLocation, ViewRotation);
}

void ACosm3DMapPawn::DrawMap()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	DrawOrbits();
	DrawTransferPlan();
	DrawManeuverNode();
	DrawVessel();
	DrawBodies();
	DrawSatellitePoints();
	DrawSwarmOrbits();
	DrawSignalLinks();
}

void ACosm3DMapPawn::DrawSatellitePoints()
{
	UWorld* World = GetWorld();
	if (!World || !SatelliteInstances)
	{
		return;
	}
	UCosmVesselSimulationSubsystem* Swarm =
		World->GetSubsystem<UCosmVesselSimulationSubsystem>();
	if (!Swarm || Swarm->Num() == 0)
	{
		SatelliteInstances->SetVisibility(false);
		SatelliteInstances->ClearInstances();
		if (SatelliteIcons)
		{
			SatelliteIcons->SetVisibility(false);
			SatelliteIcons->ClearInstances();
		}
		LastSatellitePointCount = 0;
		return;
	}
	const double NowSec = World->GetTimeSeconds();
	if (LastSatellitePointCount == Swarm->Num()
		&& LastSatellitePointRefreshSec >= 0.0
		&& NowSec - LastSatellitePointRefreshSec < 1.0)
	{
		return;
	}
	LastSatellitePointRefreshSec = NowSec;
	LastSatellitePointCount = Swarm->Num();
	SatelliteInstances->SetVisibility(true);
	const float PointSizeCm = FMath::Max(
		GetMapLineThickness() * 0.35f
		* (Swarm->Num() > 2000 ? 0.65f : 1.0f), 1.5f);
	const FVector Scale(PointSizeCm / 100.0f);
	TArray<FTransform> Transforms;
	TArray<FTransform> IconTransforms;
	Transforms.Reserve(Swarm->Num());
	for (const FCosmVesselRecord& Record : Swarm->GetRecords())
	{
		const FVector Point = RootWorldCm
			+ (Record.PositionM - RootBodyUniM) * (MapScale * 100.0);
		Transforms.Emplace(FQuat::Identity, Point, Scale);
		if (Record.Id == SelectedSwarmId)
		{
			IconTransforms.Emplace(
				FQuat::Identity, Point, Scale * 5.0f);
			DrawDebugPoint(
				World, Point, GetMapPointSize() * 2.5f,
				FColor(80, 240, 255), false, MapDrawLifeTime, GMapDepth);
		}
		else if (Record.IsActive())
		{
			IconTransforms.Emplace(
				FQuat::Identity, Point, Scale * 2.4f);
		}
	}
	if (SatelliteInstances->GetInstanceCount() == Transforms.Num())
	{
		SatelliteInstances->BatchUpdateInstancesTransforms(0, Transforms, true, true, true);
	}
	else
	{
		SatelliteInstances->ClearInstances();
		SatelliteInstances->AddInstances(Transforms, false, true);
	}
	if (SatelliteIcons)
	{
		SatelliteIcons->ClearInstances();
		SatelliteIcons->SetVisibility(!IconTransforms.IsEmpty());
		if (!IconTransforms.IsEmpty())
		{
			SatelliteIcons->AddInstances(IconTransforms, false, true);
		}
	}
}

void ACosm3DMapPawn::DrawOrbits()
{
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!World || !Orbit)
	{
		return;
	}

	const double ToMapCm = MapScale * 100.0;

	for (const FCosmBodyInfo& Body : Bodies)
	{
		if (!Body.ParentHandle.IsValid())
		{
			continue;
		}

		const FCosmBodyInfo* Parent = FindBody(Body.ParentHandle);
		if (!Parent)
		{
			continue;
		}

		FOrbitalElements Elements;
		if (!Orbit->GetBodyElements(Body.Handle, Elements))
		{
			continue;
		}

		const bool bFocused = Body.Handle.Handle == FocusHandle.Handle;
		const FColor Color = bFocused ? Body.MapColor : DimColor(Body.MapColor, 0.55f);
		const int32 Segments = FMath::Clamp(
			OrbitSegments * (Elements.Eccentricity > 0.4 ? 2 : 1), 48, 512);

		const FVector ParentMap = BodyMapPos(*Parent);
		FVector Prev = FVector::ZeroVector;
		for (int32 Index = 0; Index <= Segments; ++Index)
		{
			CosmKepler::FOrbitalState State;
			const double MeanAnomaly = TwoPi * static_cast<double>(Index) / Segments;
			if (!SampleEllipse(Elements, Parent->GM, MeanAnomaly, State))
			{
				break;
			}

			const FVector Point = ParentMap + State.PosM * ToMapCm;
			if (Index > 0)
			{
				DrawMapLine(World, Prev, Point, Color, bFocused ? 2.4f : 1.7f);
			}
			Prev = Point;
		}
	}
}

void ACosm3DMapPawn::DrawTransferPlan()
{
	ACosmPlayerController* PC = Cast<ACosmPlayerController>(GetController());
	FCosmTransferPlan Plan;
	if (!PC || !PC->GetActiveTransferPlan(Plan) || !Plan.bValid)
	{
		return;
	}
	UWorld* World = GetWorld();
	const FCosmBodyInfo* Center = FindBody(Plan.CenterBody);
	if (!World || !Center)
	{
		return;
	}

	const double ToMapCm = MapScale * 100.0;
	const FVector CenterMap = BodyMapPos(*Center);
	const FColor RouteColor(140, 255, 170);
	const int32 Segments = FMath::Clamp(OrbitSegments * 2, 96, 512);
	const double P = FMath::Max(Plan.TransferParameterM, 1.0);
	const double E = FMath::Clamp(Plan.TransferEccentricity, 0.0, 0.999);

	FVector Prev = FVector::ZeroVector;
	FVector DeparturePoint = CenterMap;
	FVector ArrivalPoint = CenterMap;
	for (int32 Index = 0; Index <= Segments; ++Index)
	{
		const double Nu = FMath::Lerp(
			Plan.StartTrueAnomalyRad, Plan.EndTrueAnomalyRad,
			static_cast<double>(Index) / Segments);
		const double Radius = P / (1.0 + E * FMath::Cos(Nu));
		if (!FMath::IsFinite(Radius) || Radius <= 0.0)
		{
			continue;
		}
		const FVector Point = CenterMap
			+ (Plan.PlaneP * FMath::Cos(Nu) + Plan.PlaneQ * FMath::Sin(Nu))
				* (Radius * ToMapCm);
		if (Index == 0)
		{
			DeparturePoint = Point;
		}
		ArrivalPoint = Point;
		if (Index > 0)
		{
			DrawMapLine(World, Prev, Point, RouteColor, 2.5f);
		}
		if (Index % 24 == 0)
		{
			DrawDebugPoint(World, Point, GetMapPointSize() * 0.8f, RouteColor, false, MapDrawLifeTime, GMapDepth);
		}
		Prev = Point;
	}

	DrawDebugPoint(World, DeparturePoint, GetMapPointSize() * 1.3f, RouteColor, false, MapDrawLifeTime, GMapDepth);
	DrawDebugPoint(World, ArrivalPoint, GetMapPointSize() * 1.3f, FColor(255, 210, 40), false, MapDrawLifeTime, GMapDepth);
	DrawDebugString(World, DeparturePoint + FVector(0.0, 0.0, 300.0),
		FString::Printf(TEXT("DEPART %s"), *Plan.OriginName),
		nullptr, RouteColor, MapDrawLifeTime, true, 0.85f);
	DrawDebugString(World, ArrivalPoint + FVector(0.0, 0.0, 300.0),
		FString::Printf(TEXT("ARRIVE %s  %s"),
			*Plan.TargetName, *FormatKm(Plan.TargetRadiusM)),
		nullptr, FColor(255, 210, 40), MapDrawLifeTime, true, 0.85f);

	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(
			31, 0.0f, RouteColor,
			FString::Printf(
				TEXT("TRANSFER PLOT  %s -> %s  window +%s  dv %.2f km/s  e %.2f"),
				*Plan.OriginName, *Plan.TargetName,
				*FormatDurationShort(Plan.TimeToWindowSec),
				Plan.DeltaVMps / 1000.0, Plan.TransferEccentricity));
	}
}

void ACosm3DMapPawn::DrawManeuverNode()
{
	// Swarm orbit inspection must not leave maneuver-stage highlights behind.
	if (!SelectedSwarmId.IsNone())
	{
		return;
	}
	if (const UWorld* World = GetWorld())
	{
		if (const UCosmVesselSimulationSubsystem* Swarm =
			World->GetSubsystem<UCosmVesselSimulationSubsystem>())
		{
			// In the 10k map the stage orbits are indistinguishable from the
			// swarm and previously left persistent blue overlays.  Keep the
			// swarm view clean; node editing remains available below 512.
			if (Swarm->Num() > 512)
			{
				return;
			}
		}
	}
	ACosmPlayerController* PC = Cast<ACosmPlayerController>(GetController());
	if (!PC)
	{
		return;
	}
	TArray<FCosmManeuverNode> Nodes;
	PC->GetManeuverNodeChain(Nodes);
	if (Nodes.IsEmpty())
	{
		return;
	}
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	const double ToMapCm = MapScale * 100.0;
	const FColor ActiveNodeColor(205, 145, 255);
	const FColor ActiveResultColor(165, 115, 255);
	const FColor ChainColor(120, 90, 175);
	const FColor ChainResultColor(95, 72, 140);
	const FColor SelectedColor(120, 230, 255);
	const FColor SelectedResultColor(70, 170, 215);
	const FColor NextColor(120, 255, 170);
	const FColor NextResultColor(70, 195, 120);
	const int32 SelectedStage = PC->GetSelectedManeuverStage();

	for (int32 NodeIndex = 0; NodeIndex < Nodes.Num(); ++NodeIndex)
	{
		const FCosmManeuverNode& Node = Nodes[NodeIndex];
		if (!Node.bValid)
		{
			continue;
		}
		const FCosmBodyInfo* Parent = FindBody(Node.ParentBody);
		if (!Parent)
		{
			continue;
		}
		const bool bSelected = NodeIndex == SelectedStage;
		const bool bNext = NodeIndex == 0;
		const bool bActive = NodeIndex == Nodes.Num() - 1;
		const FColor MarkerColor = bSelected ? SelectedColor
			: (bNext ? NextColor
				: (bActive ? ActiveNodeColor : ChainColor));
		const FColor OrbitColor = bSelected ? SelectedResultColor
			: (bNext ? NextResultColor
				: (bActive ? ActiveResultColor : ChainResultColor));
		const float OrbitWidth = bSelected ? 2.4f
			: (bNext ? 2.0f : (bActive ? 1.8f : 1.2f));
		const FVector ParentMap = BodyMapPos(*Parent);

		if (Node.bResultBound)
		{
			const int32 Segments = FMath::Clamp(OrbitSegments, 64, 512);
			FVector Prev = FVector::ZeroVector;
			for (int32 Index = 0; Index <= Segments; ++Index)
			{
				CosmKepler::FOrbitalState State;
				const double MeanAnomaly = TwoPi
					* static_cast<double>(Index) / Segments;
				if (!SampleEllipse(
					Node.ResultElements, Parent->GM,
					MeanAnomaly, State))
				{
					break;
				}
				const FVector Point = ParentMap + State.PosM * ToMapCm;
				if (Index > 0)
				{
					DrawMapLine(World, Prev, Point, OrbitColor, OrbitWidth);
				}
				Prev = Point;
			}
		}
		else
		{
			TArray<FVector> Points;
			double Ecc = 0.0;
			double VInf = 0.0;
			if (SampleHyperbola(
				Node.ResultPosRelM, Node.ResultVelRelM, Parent->GM,
				Parent->SOIRadiusM > 0.0
					? Parent->SOIRadiusM
					: Node.ResultPosRelM.Size() * 5.0,
				FMath::Clamp(OrbitSegments * 2, 96, 512),
				Points, Ecc, VInf))
			{
				for (int32 Index = 1; Index < Points.Num(); ++Index)
				{
					DrawMapLine(World,
						ParentMap + Points[Index - 1] * ToMapCm,
						ParentMap + Points[Index] * ToMapCm,
						bActive ? FColor(255, 150, 90) : ChainResultColor,
						OrbitWidth);
				}
			}
		}

		const FVector NodeMap = ParentMap + Node.BasePosRelM * ToMapCm;
		DrawDebugSphere(World, NodeMap,
			GetMapPointSize() * (bSelected ? 1.8f : (bActive ? 1.5f : 1.0f)),
			12, MarkerColor, false, MapDrawLifeTime, GMapDepth,
			GetMapLineThickness());
		DrawDebugPoint(World, NodeMap, GetMapPointSize(),
			MarkerColor, false, MapDrawLifeTime, GMapDepth);
		DrawDebugString(World, NodeMap + FVector(0.0, 0.0, 350.0),
			FString::Printf(
				TEXT("%s %d  dV %.0f m/s\nP %.0f  N %.0f  R %.0f"),
				bSelected ? TEXT("EDIT")
					: (bNext ? TEXT("NEXT") : TEXT("NODE")),
				NodeIndex + 1, Node.DeltaVMps.Size(),
				Node.ProgradeMps, Node.NormalMps, Node.RadialMps),
			nullptr, MarkerColor, MapDrawLifeTime,
			true, bSelected ? 0.9f : (bNext ? 0.85f : 0.70f));
	}

	if (GEngine)
	{
		const FCosmManeuverNode& Active = Nodes.Last();
		GEngine->AddOnScreenDebugMessage(
			32, 0.0f, ActiveNodeColor,
			FString::Printf(
				TEXT("MANEUVER  stage %d/%d  %s"),
				Nodes.Num(), Nodes.Num(), *Active.Status));
	}
}

void ACosm3DMapPawn::DrawVessel()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	AVessel* Vessel = Cast<AVessel>(ReturnPawn.Get());
	if (!Vessel)
	{
		// The map was opened from EVA/aircraft; do not draw an unrelated demo
		// vessel's orbit as if it were the player's route.
		return;
	}

	const FColor VesselColor(255, 210, 40);
	const double ToMapCm = MapScale * 100.0;

	FOrbitalElements Elements;
	FCosmBodyHandle ParentHandle;
	if (Vessel->GetOrbitElements(Elements, ParentHandle)
		&& Elements.SemiMajorAxisM > 0.0
		&& Elements.Eccentricity < 1.0)
	{
		if (const FCosmBodyInfo* Parent = FindBody(ParentHandle))
		{
			const FVector ParentMap = BodyMapPos(*Parent);
			const int32 Segments = FMath::Clamp(OrbitSegments, 48, 512);
			FVector Prev = FVector::ZeroVector;
			for (int32 Index = 0; Index <= Segments; ++Index)
			{
				CosmKepler::FOrbitalState State;
				const double MeanAnomaly = TwoPi * static_cast<double>(Index) / Segments;
				if (!SampleEllipse(Elements, Parent->GM, MeanAnomaly, State))
				{
					break;
				}

				const FVector Point = ParentMap + State.PosM * ToMapCm;
				if (Index > 0)
				{
					DrawMapLine(World, Prev, Point, VesselColor, 2.2f);
				}
				// Edge-on circles collapse to a line that can disappear behind
				// the body silhouette. The dots are depth-tested too, so a
				// planet still hides the part of the ring behind it.
				const int32 DotStride = FMath::Max(Segments / 64, 1);
				if (Index % DotStride == 0)
				{
					DrawDebugPoint(World, Point,
						GetMapPointSize() * 0.45f, VesselColor,
						false, MapDrawLifeTime, GMapOrbitDepth);
				}
				Prev = Point;
			}

			auto DrawApsis = [&](double MeanAnomaly, const TCHAR* Tag)
			{
				CosmKepler::FOrbitalState State;
				if (!SampleEllipse(Elements, Parent->GM, MeanAnomaly, State))
				{
					return;
				}

				const double AltitudeM = State.PosM.Size() - Parent->SurfaceRadiusM;
				const FVector Point = ParentMap + State.PosM * ToMapCm;
				DrawDebugPoint(World, Point, GetMapPointSize() * 0.8f, VesselColor, false, MapDrawLifeTime, GMapDepth);
				DrawDebugString(World, Point,
					FString::Printf(TEXT("%s %s"), Tag, *FormatKm(AltitudeM)),
					nullptr, VesselColor, MapDrawLifeTime, true, 0.9f);
			};

			DrawApsis(0.0, TEXT("Pe"));
			DrawApsis(UE_DOUBLE_PI, TEXT("Ap"));

			if (GEngine)
			{
				const double PeM = Elements.SemiMajorAxisM
					* (1.0 - Elements.Eccentricity) - Parent->SurfaceRadiusM;
				const double ApM = Elements.SemiMajorAxisM
					* (1.0 + Elements.Eccentricity) - Parent->SurfaceRadiusM;
				GEngine->AddOnScreenDebugMessage(
					30, 0.0f, VesselColor,
					FString::Printf(
						TEXT("VESSEL LIVE ORBIT  %s  Pe %s  Ap %s  e %.3f"),
						*Parent->Name.ToString(), *FormatKm(PeM), *FormatKm(ApM),
						Elements.Eccentricity));
			}
		}
	}
	else
	{
		UWorld* World2 = GetWorld();
		UCosmOrbitSubsystem* Orbit = World2
			? World2->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
		const FCosmBodyHandle EscapeParentHandle = Orbit
			? Orbit->FindSOIBody(Vessel->GetUniversePosMeters())
			: FCosmBodyHandle();
		const FCosmBodyInfo* Parent = FindBody(EscapeParentHandle);
		bool bDrewHyperbola = false;
		double Ecc = 0.0;
		double VInf = 0.0;

		if (Parent && Orbit)
		{
			const FVector RelPos = Vessel->GetUniversePosMeters() - Parent->UniPosM;
			const FVector RelVel = Vessel->GetUniverseVelMps();
			TArray<FVector> Points;
			const double MaxR = Parent->SOIRadiusM > 0.0
				? Parent->SOIRadiusM : RelPos.Size() * 6.0;
			if (SampleHyperbola(RelPos, RelVel, Parent->GM, MaxR,
				FMath::Clamp(OrbitSegments * 2, 96, 512), Points, Ecc, VInf))
			{
				const FVector ParentMap = BodyMapPos(*Parent);
				const FColor EscapeColor(255, 110, 55);
				for (int32 Index = 1; Index < Points.Num(); ++Index)
				{
					DrawMapLine(World2,
						ParentMap + Points[Index - 1] * ToMapCm,
						ParentMap + Points[Index] * ToMapCm,
						EscapeColor, 2.0f);
					DrawDebugLine(World2,
						ParentMap + Points[Index - 1] * ToMapCm,
						ParentMap + Points[Index] * ToMapCm,
						FColor(140, 70, 35), false, MapDrawLifeTime,
						GMapDepth, 1.0f);
				}
				bDrewHyperbola = true;

				if (GEngine)
				{
					GEngine->AddOnScreenDebugMessage(
						30, 0.0f, EscapeColor,
						FString::Printf(
							TEXT("VESSEL ESCAPE  %s  e %.3f  vInf %.0f m/s  (hyperbolic route)"),
							*Parent->Name.ToString(), Ecc, VInf));
				}
			}
		}

		if (!bDrewHyperbola && GEngine)
		{
			GEngine->AddOnScreenDebugMessage(
				30, 0.0f, VesselColor,
				TEXT("VESSEL LIVE ORBIT  radial/unbound trajectory (no conic)"));
		}
	}

	const FVector VesselMap = RootWorldCm
		+ (Vessel->GetUniversePosMeters() - RootBodyUniM) * ToMapCm;
	DrawDebugPoint(World, VesselMap, GetMapPointSize(), VesselColor, false, MapDrawLifeTime, GMapDepth);
	DrawDebugString(World, VesselMap + FVector(0.0, 0.0, 300.0), TEXT("VESSEL"), nullptr, VesselColor, MapDrawLifeTime, true, 0.9f);
}

void ACosm3DMapPawn::UpdateBodySpheres()
{
	if (!bMapActive)
	{
		return;
	}

	UStaticMesh* SphereMesh = LoadObject<UStaticMesh>(
		nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	UMaterialInterface* BaseMaterial = LoadObject<UMaterialInterface>(
		nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	if (!BaseMaterial)
	{
		// Fallback when the engine basic-shape material is unavailable: unlit
		// but still opaque, so orbit lines are depth-occluded correctly.
		BaseMaterial = LoadObject<UMaterialInterface>(
			nullptr, TEXT("/Engine/ArtTools/RenderToTexture/Materials/Debug/M_Emissive_Color.M_Emissive_Color"));
	}
	if (!SphereMesh)
	{
		return;
	}

	const double NativeRadius = FMath::Max(
		SphereMesh->GetBounds().SphereRadius, 1.0);

	for (const FCosmBodyInfo& Body : Bodies)
	{
		const int32 Key = static_cast<int32>(Body.Handle.Handle);
		TObjectPtr<UStaticMeshComponent>& CompPtr =
			BodySphereComponents.FindOrAdd(Key);
		if (!CompPtr)
		{
			UStaticMeshComponent* Comp = NewObject<UStaticMeshComponent>(this);
			// Attach to the map root so a floating-origin rebase moves the
			// spheres together with the map pawn/camera in the same frame.
			// Unattached components ignore the actor shift and would jump by
			// the rebase delta, leaving a temporal-AA ghost behind.
			Comp->SetupAttachment(GetRootComponent());
			Comp->SetMobility(EComponentMobility::Movable);
			Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Comp->SetGenerateOverlapEvents(false);
			Comp->SetCastShadow(false);
			Comp->SetStaticMesh(SphereMesh);
			if (BaseMaterial)
			{
				Comp->SetMaterial(0, BaseMaterial);
			}
			AddInstanceComponent(Comp);
			Comp->RegisterComponent();
			CompPtr = Comp;
		}

		UStaticMeshComponent* Comp = CompPtr.Get();
		if (!Comp)
		{
			continue;
		}

		const double RadiusCm = GetMapBodyRadiusCm(Body);
		const double Scale = RadiusCm / NativeRadius;
		Comp->SetWorldLocation(BodyMapPos(Body));
		Comp->SetWorldScale3D(FVector(Scale));
		Comp->SetVisibility(true, true);

		UMaterialInstanceDynamic* MID =
			Cast<UMaterialInstanceDynamic>(Comp->GetMaterial(0));
		if (!MID)
		{
			MID = Comp->CreateAndSetMaterialInstanceDynamic(0);
		}
		if (MID)
		{
			const FLinearColor BodyColor(Body.MapColor);
			MID->SetVectorParameterValue(TEXT("Color"), BodyColor);
			MID->SetVectorParameterValue(TEXT("BaseColor"), BodyColor);
		}
	}
}

void ACosm3DMapPawn::DrawSwarmOrbits()
{
	UWorld* World = GetWorld();
	if (!World || !SwarmOrbits)
	{
		return;
	}
	UCosmVesselSimulationSubsystem* Swarm =
		World->GetSubsystem<UCosmVesselSimulationSubsystem>();
	UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	if (!Swarm || !Orbit || Swarm->Num() == 0)
	{
		SwarmOrbits->SetVisibility(false);
		SwarmOrbits->ClearBatch(0);
		SwarmOrbits->ClearBatch(SwarmOrbitBatchId);
		if (LastSwarmOrbitRevision == MAX_uint64)
		{
			return;
		}
		LastSwarmOrbitRevision = MAX_uint64;
		for (UProceduralMeshComponent* Mesh : SwarmBodyOrbitMeshes)
		{
			if (Mesh)
			{
				Mesh->ClearAllMeshSections();
				Mesh->SetVisibility(false);
			}
		}
		return;
	}
	TArray<FCosmBodyInfo> BodyInfos;
	Orbit->GetAllBodies(BodyInfos);
	TMap<uint32, FCosmBodyInfo> BodyMap;
	for (const FCosmBodyInfo& Info : BodyInfos)
	{
		BodyMap.Add(Info.Handle.Handle, Info);
	}

	// Parent-local ribbons stay valid until an orbit or its display detail changes.
	const int32 ZoomTier = FMath::RoundToInt(
		FMath::Log2(FMath::Max(OrbitDistanceCm, 1.0)));
	if (bShowAllSwarmOrbits && (LastSwarmOrbitRevision != Swarm->GetOrbitRevision()
		|| LastSwarmOrbitZoomTier != ZoomTier))
	{
		LastSwarmOrbitZoomTier = ZoomTier;
		for (UProceduralMeshComponent* Mesh : SwarmBodyOrbitMeshes)
		{
			if (Mesh)
			{
				Mesh->ClearAllMeshSections();
				Mesh->DestroyComponent();
			}
		}
		SwarmBodyOrbitMeshes.Reset();
		SwarmBodyOrbitHandles.Reset();
		LastSwarmOrbitRevision = Swarm->GetOrbitRevision();

		struct FBodyOrbitBuild
		{
			TArray<FVector> Vertices;
			TArray<int32> Triangles;
			TArray<FVector> Normals;
			TArray<FVector2D> UVs;
			TArray<FLinearColor> Colors;
		};
		TMap<uint32, FBodyOrbitBuild> Builds;
		const double ToMapCm = MapScale * 100.0;
		const float Thick = FMath::Max(GetMapLineThickness() * 0.035f, 0.2f);
		const FLinearColor DimColor(0.10f, 0.20f, 0.28f, 1.0f);
		int32 TotalOrbitSegments = 0;
		int32 MaxOrbitSegments = 0;
		TArray<FVector, TInlineAllocator<97>> PointsM;
		for (const FCosmVesselRecord& Record : Swarm->GetRecords())
		{
			const FCosmBodyInfo* Body = BodyMap.Find(Record.Body.Handle);
			if (!Body || Body->GM <= 0.0)
			{
				continue;
			}
			const int32 Segments = SwarmOrbitSegments(Record.Elements, *Body, ToMapCm, OrbitDistanceCm);
			PointsM.SetNumUninitialized(Segments + 1);
			if (!SampleSwarmOutline(Record.Elements, Body->GM, PointsM))
			{
				continue;
			}
			TotalOrbitSegments += Segments;
			MaxOrbitSegments = FMath::Max(MaxOrbitSegments, Segments);
			FBodyOrbitBuild& Build = Builds.FindOrAdd(Record.Body.Handle);
			for (int32 Index = 0; Index < Segments; ++Index)
			{
				const FVector P0 = PointsM[Index] * ToMapCm;
				const FVector P1 = PointsM[Index + 1] * ToMapCm;
				const FVector Dir = (P1 - P0).GetSafeNormal();
				FVector Side = FVector::CrossProduct(Dir, FVector::UpVector);
				if (Side.IsNearlyZero())
				{
					Side = FVector::RightVector;
				}
				Side = Side.GetSafeNormal() * Thick;
				const int32 Base = Build.Vertices.Num();
				Build.Vertices.Add(P0 + Side);
				Build.Vertices.Add(P0 - Side);
				Build.Vertices.Add(P1 + Side);
				Build.Vertices.Add(P1 - Side);
				for (int32 N = 0; N < 4; ++N)
				{
					Build.Normals.Add(FVector::UpVector);
					Build.UVs.Add(FVector2D::ZeroVector);
					Build.Colors.Add(DimColor);
				}
				Build.Triangles.Add(Base + 0);
				Build.Triangles.Add(Base + 1);
				Build.Triangles.Add(Base + 2);
				Build.Triangles.Add(Base + 2);
				Build.Triangles.Add(Base + 1);
				Build.Triangles.Add(Base + 3);
			}
		}
		for (const TPair<uint32, FBodyOrbitBuild>& Pair : Builds)
		{
			UProceduralMeshComponent* Mesh =
				NewObject<UProceduralMeshComponent>(this);
			Mesh->SetupAttachment(SceneRoot);
			Mesh->SetMobility(EComponentMobility::Movable);
			Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Mesh->SetGenerateOverlapEvents(false);
			Mesh->SetCastShadow(false);
			Mesh->RegisterComponent();
			AddInstanceComponent(Mesh);
			TArray<FProcMeshTangent> Tangents;
			Mesh->CreateMeshSection_LinearColor(
				0, Pair.Value.Vertices, Pair.Value.Triangles,
				Pair.Value.Normals, Pair.Value.UVs, Pair.Value.Colors,
				Tangents, false);
			if (GEngine && GEngine->DebugMeshMaterial)
			{
				Mesh->SetMaterial(0, GEngine->DebugMeshMaterial);
			}
			Mesh->SetVisibility(bShowAllSwarmOrbits);
			SwarmBodyOrbitHandles.Add(Pair.Key);
			SwarmBodyOrbitMeshes.Add(Mesh);
		}
		UE_LOG(LogTemp, Display,
			TEXT("CosmOrbit: records=%d bodies=%d segments=%d max=%d"),
			Swarm->Num(), Builds.Num(),
			TotalOrbitSegments, MaxOrbitSegments);
	}

	for (int32 Index = 0; Index < SwarmBodyOrbitHandles.Num(); ++Index)
	{
		UProceduralMeshComponent* Mesh = SwarmBodyOrbitMeshes[Index];
		const FCosmBodyInfo* Body = BodyMap.Find(SwarmBodyOrbitHandles[Index]);
		if (Mesh && Body)
		{
			Mesh->SetWorldLocation(BodyMapPos(*Body));
			Mesh->SetVisibility(bShowAllSwarmOrbits && bMapActive);
		}
	}

	SwarmOrbits->SetVisibility(true);
	SwarmOrbits->ClearBatch(0);
	SwarmOrbits->ClearBatch(SwarmOrbitBatchId);
	const double ToMapCm = MapScale * 100.0;
	const float Thick = FMath::Max(GetMapLineThickness() * 0.035f, 0.2f);
	const float SelectedThick = FMath::Max(GetMapLineThickness() * 0.12f, 0.5f);
	if (SelectedSwarmId != NAME_None)
	{
		if (const FCosmVesselRecord* Record = Swarm->FindRecord(SelectedSwarmId))
		{
			if (const FCosmBodyInfo* Body = BodyMap.Find(Record->Body.Handle))
			{
				const FVector ParentMap = BodyMapPos(*Body);
				const int32 Segments = 64;
				FVector Prev = FVector::ZeroVector;
				for (int32 Index = 0; Index <= Segments; ++Index)
				{
					CosmKepler::FOrbitalState State;
					const double M = TwoPi * static_cast<double>(Index) / Segments;
					if (!SampleEllipse(Record->Elements, Body->GM, M, State))
					{
						break;
					}
					const FVector Point = ParentMap + State.PosM * ToMapCm;
					if (Index > 0)
					{
						SwarmOrbits->DrawLine(
							Prev, Point, FColor(80, 240, 255),
							GMapOrbitDepth, SelectedThick, 0.0f, SwarmOrbitBatchId);
					}
					Prev = Point;
				}
			}
		}
	}
	for (TActorIterator<AVessel> It(World); It; ++It)
	{
		FOrbitalElements Elements;
		FCosmBodyHandle ParentHandle;
		if (!It->GetOrbitElements(Elements, ParentHandle))
		{
			continue;
		}
		const FCosmBodyInfo* Body = BodyMap.Find(ParentHandle.Handle);
		if (!Body || Body->GM <= 0.0)
		{
			continue;
		}
		const FVector ParentMap = BodyMapPos(*Body);
		constexpr int32 Segments = 48;
		FVector Prev = FVector::ZeroVector;
		for (int32 Index = 0; Index <= Segments; ++Index)
		{
			CosmKepler::FOrbitalState State;
			const double M = TwoPi * static_cast<double>(Index) / Segments;
			if (!SampleEllipse(Elements, Body->GM, M, State))
			{
				break;
			}
			const FVector Point = ParentMap + State.PosM * ToMapCm;
			if (Index > 0)
			{
				SwarmOrbits->DrawLine(
					Prev, Point, FColor(55, 95, 125),
					GMapOrbitDepth, Thick * 0.8f, 0.0f, SwarmOrbitBatchId);
			}
			Prev = Point;
		}
	}
}
void ACosm3DMapPawn::DrawSignalLinks()
{
	if (!bShowSignalLinks)
	{
		if (SignalRouteMesh && SignalRouteMesh->IsVisible())
		{
			SignalRouteMesh->SetVisibility(false);
			LastSignalRouteMeshSec = -1.0;
		}
		return;
	}
	UWorld* World = GetWorld();
	UCosmSignalSubsystem* Signal = World
		? World->GetSubsystem<UCosmSignalSubsystem>() : nullptr;
	if (!World || !Signal)
	{
		return;
	}
	const TArray<FCosmSignalTerminal>& Routed = Signal->GetRoutedTerminals();
	const TArray<FCosmSignalTerminal>& Terminals =
		Routed.IsEmpty() ? Signal->GetTerminals() : Routed;
	const TArray<FCosmSignalBody>& SignalBodies = Signal->GetBodies();
	const TArray<FCosmSignalTerminal>& AllTerminals = Signal->GetTerminals();
	const bool bLargeSignalGraph = AllTerminals.Num() > 512;
	if (bLargeSignalGraph && SignalRouteMesh)
	{
		const double NowSec = World->GetTimeSeconds();
		if (LastSignalRouteMeshSec >= 0.0 && NowSec - LastSignalRouteMeshSec < 1.0)
		{
			return;
		}
		LastSignalRouteMeshSec = NowSec;
	}
	else if (SignalRouteMesh)
	{
		SignalRouteMesh->SetVisibility(false);
		LastSignalRouteMeshSec = -1.0;
	}
	if (Terminals.Num() < 2)
	{
		return;
	}
	// Refresh positions immediately before drawing or rebuilding the cached mesh.
	Signal->SyncTerminalPositions();

	TSet<TPair<FName, FName>> RouteEdges;
	TSet<FName> VisibleTerminalIds;
	for (const FCosmSignalTerminal& Terminal : Terminals)
	{
		VisibleTerminalIds.Add(Terminal.Id);
	}
	for (const FCosmSignalStatus& Status : Signal->GetStatuses())
	{
		if (!Status.bConnected
			|| (!bLargeSignalGraph
				&& !VisibleTerminalIds.Contains(Status.TerminalId)))
		{
			continue;
		}
		for (int32 Index = 0; Index + 1 < Status.Route.Path.Num(); ++Index)
		{
			const FName& A = Status.Route.Path[Index];
			const FName& B = Status.Route.Path[Index + 1];
			RouteEdges.Add({A, B});
		}
	}

	auto ToMap = [this](const FVector& UniPosM)
	{
		return RootWorldCm
			+ (UniPosM - RootBodyUniM) * (MapScale * 100.0);
	};

	if (bLargeSignalGraph && SignalRouteMesh)
	{
		TMap<FName, FVector> Positions;
		for (const FCosmSignalTerminal& Terminal : AllTerminals)
		{
			Positions.Add(Terminal.Id, ToMap(Terminal.PositionM));
		}
		TArray<FVector> Vertices;
		TArray<int32> Triangles;
		TArray<FVector> Normals;
		TArray<FVector2D> UVs;
		TArray<FLinearColor> Colors;
		TArray<FProcMeshTangent> Tangents;
		const float Width = FMath::Max(GetMapLineThickness() * 0.12f, 0.5f);
		const FLinearColor Color(0.12f, 1.0f, 0.42f, 1.0f);
		for (const TPair<FName, FName>& Edge : RouteEdges)
		{
			const FVector* A = Positions.Find(Edge.Key);
			const FVector* B = Positions.Find(Edge.Value);
			if (!A || !B)
			{
				continue;
			}
			const FVector Dir = (*B - *A).GetSafeNormal();
			FVector Side = FVector::CrossProduct(Dir, FVector::UpVector);
			if (Side.IsNearlyZero())
			{
				Side = FVector::RightVector;
			}
			Side = Side.GetSafeNormal() * Width;
			const int32 Base = Vertices.Num();
			Vertices.Add(*A + Side);
			Vertices.Add(*A - Side);
			Vertices.Add(*B + Side);
			Vertices.Add(*B - Side);
			for (int32 N = 0; N < 4; ++N)
			{
				Normals.Add(FVector::UpVector);
				UVs.Add(FVector2D::ZeroVector);
				Colors.Add(Color);
			}
			Triangles.Add(Base + 0);
			Triangles.Add(Base + 1);
			Triangles.Add(Base + 2);
			Triangles.Add(Base + 2);
			Triangles.Add(Base + 1);
			Triangles.Add(Base + 3);
		}
		SignalRouteMesh->ClearAllMeshSections();
		if (!Vertices.IsEmpty())
		{
			SignalRouteMesh->SetVisibility(true);
			SignalRouteMesh->CreateMeshSection_LinearColor(
				0, Vertices, Triangles, Normals, UVs, Colors, Tangents, false);
			if (GEngine && GEngine->DebugMeshMaterial)
			{
				SignalRouteMesh->SetMaterial(0, GEngine->DebugMeshMaterial);
			}
		}
		else
		{
			SignalRouteMesh->SetVisibility(false);
		}
		return;
	}
	int32 DrawnLines = 0;
	constexpr int32 MaxNetworkLines = 900;
	// Same screen-space DrawMapLine path as the orbit lines; scale the pixel
	// width with map zoom so the network stays readable at system scale.
	const float ZoomWidth = FMath::Clamp(
		static_cast<float>(OrbitDistanceCm / 2.0e6), 0.7f, 2.4f);
	const bool bDense = Terminals.Num() > 64;
	const float NetworkWidth = (bDense ? 0.55f : 1.1f) * ZoomWidth;
	const float RouteWidth = 2.6f * ZoomWidth;
	const float BlockedWidth = (bDense ? 0.8f : 1.4f) * ZoomWidth;
	const FColor NetworkColor = bDense
		? FColor(18, 58, 86) : FColor(30, 135, 225);
	const FColor BlockedColor = bDense
		? FColor(92, 28, 22) : FColor(240, 55, 38);
	for (int32 A = 0; A < Terminals.Num(); ++A)
	{
		for (int32 B = A + 1; B < Terminals.Num(); ++B)
		{
			const FCosmSignalLink Link = CosmSignal::EvaluateLink(
				Terminals[A], Terminals[B], SignalBodies);
			if (!Link.bValid && !Link.bOccluded)
			{
				continue;
			}
			// The auto DSNs sit at every body's +X point; their pairwise
			// occlusion diagnostics are visually noisy and do not represent a
			// useful route. Keep manual stations (RADAR_*) and vessel links.
			const bool bBothAutoDsn =
				Terminals[A].Id.ToString().StartsWith(TEXT("DSN_"))
				&& Terminals[B].Id.ToString().StartsWith(TEXT("DSN_"));
			if (Link.bOccluded && bBothAutoDsn)
			{
				continue;
			}
			const bool bRoute = RouteEdges.Contains({Terminals[A].Id, Terminals[B].Id})
				|| RouteEdges.Contains({Terminals[B].Id, Terminals[A].Id});
			if (!bRoute && DrawnLines >= MaxNetworkLines)
			{
				continue;
			}
			const FVector Start = ToMap(Terminals[A].PositionM);
			const FVector End = ToMap(Terminals[B].PositionM);
			if (Link.bOccluded)
			{
				// Split the blocked link into small pieces and let the map
				// occlusion test discard the part behind the body. A single
				// straight red line would visibly cut through the planet.
				constexpr int32 SegmentCount = 32;
				for (int32 Index = 0; Index < SegmentCount; Index += 2)
				{
					const FVector SegmentA = FMath::Lerp(
						Start, End,
						static_cast<double>(Index) / SegmentCount);
					const FVector SegmentB = FMath::Lerp(
						Start, End,
						static_cast<double>(Index + 1) / SegmentCount);
					DrawMapLine(World, SegmentA, SegmentB,
						BlockedColor, BlockedWidth);
				}
				++DrawnLines;
				continue;
			}
			if (bRoute)
			{
				DrawMapLine(World, Start, End,
					FColor(30, 255, 120), RouteWidth, true);
			}
			else
			{
				DrawMapLine(World, Start, End,
					NetworkColor, NetworkWidth, true);
			}
			++DrawnLines;
		}
	}
	if (DrawnLines != LastSignalLineCount)
	{
		LastSignalLineCount = DrawnLines;
		UE_LOG(LogTemp, Display,
			TEXT("CosmMap: signal terminals=%d lines=%d"),
			Terminals.Num(), DrawnLines);
	}
}

void ACosm3DMapPawn::DrawBodies()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	int32 BodyIndex = 0;
	for (const FCosmBodyInfo& Body : Bodies)
	{
		const FVector Position = BodyMapPos(Body);
		const bool bFocus = Body.Handle.Handle == FocusHandle.Handle;
		const FColor Color = Body.MapColor;

		// The solid sphere component owns the body silhouette and depth. Only
		// the name label remains in the debug layer, offset above the limb.
		// Stagger the label height a little so moons clustered around a planet
		// stay readable at system zoom instead of writing over each other.
		const double RadiusCm = GetMapBodyRadiusCm(Body);
		const double LabelOffsetCm = RadiusCm
			+ FMath::Max(OrbitDistanceCm * 0.02, 50.0)
			+ OrbitDistanceCm * 0.018 * static_cast<double>(BodyIndex % 3);
		++BodyIndex;

		const FColor LabelColor = bFocus ? FColor::White : Color;
		DrawDebugString(World, Position + FVector(0.0, 0.0, LabelOffsetCm),
			Body.Name.ToString(), nullptr, LabelColor, MapDrawLifeTime, true, 1.0f);

		const ACosmPlayerController* PC =
			Cast<ACosmPlayerController>(GetController());
		if (PC && PC->GetNavigationTarget().Handle == Body.Handle.Handle)
		{
			const FColor TargetColor(120, 255, 170);
			DrawDebugSphere(World, Position, RadiusCm * 1.08, 24,
				TargetColor, false, MapDrawLifeTime, GMapDepth, GetMapLineThickness());
			DrawDebugString(World,
				Position + FVector(0.0, 0.0, LabelOffsetCm * 0.55),
				TEXT("TARGET"), nullptr, TargetColor, MapDrawLifeTime, true, 0.85f);
		}
	}
}

FString ACosm3DMapPawn::FormatKm(double Meters) const
{
	const double Km = Meters / 1000.0;
	const double AbsKm = FMath::Abs(Km);
	if (AbsKm >= 1.0e6)
	{
		return FString::Printf(TEXT("%.2fM km"), Km / 1.0e6);
	}
	if (AbsKm >= 1.0e4)
	{
		return FString::Printf(TEXT("%.0fk km"), Km / 1.0e3);
	}
	if (AbsKm >= 1.0e3)
	{
		return FString::Printf(TEXT("%.1fk km"), Km / 1.0e3);
	}
	if (AbsKm >= 1.0)
	{
		return FString::Printf(TEXT("%.0f km"), Km);
	}
	return FString::Printf(TEXT("%.0f m"), Meters);
}
