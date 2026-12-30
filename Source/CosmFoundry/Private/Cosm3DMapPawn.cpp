#include "Cosm3DMapPawn.h"
#include "Performance/CosmLive.h"

#include "CosmArchTrace.h"

#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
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
#include "CosmMapLineComponent.h"
#include "CosmMapOrbitMath.h"
#include "CosmMapOrbitCache.h"
#include "CosmMapSignalDisplay.h"
#include "CosmSignalSubsystem.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetSceneSubsystem.h"
#include "CosmPlanetShellComponent.h"
#include "CosmPlayerController.h"
#include "CosmTelemetry.h"
#include "CosmTelemetrySubsystem.h"
#include "CosmTimeSubsystem.h"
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

		bool Project(const APlayerController& PC, const FVector& WorldCm, FVector2D& OutScreen, bool bRelative = false) const
		{
			if (!FSceneView::ProjectWorldToScreen(WorldCm, ViewRect, ViewProjection, OutScreen)) { return false; }
			if (bRelative) { OutScreen -= FVector2D(ViewRect.Min); }
			return PC.PostProcessWorldToScreen(WorldCm, OutScreen, bRelative);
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
	constexpr double MapMarkerHitRadiusPx = 12.0;
	constexpr float SelectedOrbitWidthPx = 2.5f;
	constexpr FColor BackgroundVesselOrbit(55, 75, 96);
	constexpr FColor SelectedVesselOrbit(255, 210, 58);
	constexpr FColor SelectedSatelliteOrbit(85, 221, 255);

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

	double MapViewHeightPx()
	{
		if (GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport)
		{
			const FIntPoint Size = GEngine->GameViewport->Viewport->GetSizeXY();
			if (Size.Y > 0)
			{
				return static_cast<double>(Size.Y);
			}
		}
		return 900.0;
	}

	double MapCameraDistanceTo(const UCameraComponent* Camera, const FVector& PointCm, double FallbackCm)
	{
		if (!Camera)
		{
			return FMath::Max(FallbackCm, 1.0);
		}
		return FMath::Max(FVector::Dist(Camera->GetComponentLocation(), PointCm), 1.0);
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
	KeyLight->SetIntensity(4.0f);
	KeyLight->SetCastShadows(false);
	// The map is a diagnostic view of solid planets and orbits: matte diffuse
	// shading only. Specular highlights made planet spheres and shells look
	// like glossy marbles, and a camera-mounted point fill lit everything from
	// the viewer position. A deferred-only directional fill keeps the dark
	// hemisphere readable without a camera light or specular highlights.
	KeyLight->SetForwardShadingPriority(1);
	KeyLight->SetSpecularScale(0.0f);
	KeyLight->SetRelativeRotation(FRotator(-52.0f, -38.0f, 0.0f));
	KeyLight->SetVisibility(false);

	FillLight = CreateDefaultSubobject<UDirectionalLightComponent>(TEXT("MapFillLight"));
	FillLight->SetupAttachment(SceneRoot);
	FillLight->SetMobility(EComponentMobility::Movable);
	FillLight->SetIntensity(2.2f);
	FillLight->SetLightColor(FLinearColor(0.55f, 0.68f, 1.0f));
	FillLight->SetCastShadows(false);
	FillLight->SetAtmosphereSunLight(false);
	FillLight->SetForwardShadingPriority(0);
	FillLight->SetSpecularScale(0.0f);
	FillLight->SetRelativeRotation(FRotator(28.0f, 142.0f, 0.0f));
	FillLight->SetVisibility(false);

	LiveOrbitLines = CreateDefaultSubobject<UCosmMapLineComponent>(TEXT("LiveOrbitLines"));
	LiveOrbitLines->SetupAttachment(SceneRoot);

	SignalRouteLines = CreateDefaultSubobject<UCosmMapLineComponent>(TEXT("SignalRouteLines"));
	SignalRouteLines->SetupAttachment(SceneRoot);

	SetActorEnableCollision(false);
}

void ACosm3DMapPawn::OpenMap(APawn* InReturnPawn, const FVector& InAnchorWorldCm)
{
	COSM_ARCH_SCOPE_CAT(TEXT("OpenMap"), TEXT("Map"));
	OrbitCache = MakeShared<FCosmMapOrbitCache>();
	FocusHistory.Reset();
	PickOrbits.Reset();
	PickEvents.Reset();
	PanCm = FVector::ZeroVector;
	ZoomTargetCm = BlendTime = 0.0;
	ReturnPawn = InReturnPawn;
	SelectedVessel.Reset();
	SelectedSwarmId = NAME_None;
	FocusKind = ECosmMapFocusKind::Body;
	FocusVessel.Reset();
	FocusSwarmRecordId = NAME_None;
	LastSignalRouteRefreshSec = -1.0;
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
	SetWorldVisualsHidden(true);
	UpdateBodySpheres();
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
	if (FocusKind == ECosmMapFocusKind::SwarmRecord && !FocusSwarmRecordId.IsNone()
		&& SelectedSwarmId == FocusSwarmRecordId)
	{
		SelectedSwarmId = NAME_None;
	}
	FocusKind = ECosmMapFocusKind::Body;
	FocusVessel.Reset();
	FocusSwarmRecordId = NAME_None;
	FocusHandle = Handle;
	if (bMapActive)
	{
		RefitView();
		UpdateCamera();
	}
}

void ACosm3DMapPawn::SetFocusVessel(AVessel* Vessel)
{
	if (!Vessel || !bMapActive)
	{
		return;
	}
	if (FocusSwarmRecordId.IsNone() && FocusVessel.Get() != Vessel
		&& SelectedSwarmId == FocusSwarmRecordId)
	{
		SelectedSwarmId = NAME_None;
	}
	FocusKind = ECosmMapFocusKind::Vessel;
	FocusVessel = Vessel;
	FocusSwarmRecordId = NAME_None;
	const FCosmBodyHandle Body = Vessel->GetVelocityReferenceBody();
	if (FindBody(Body))
	{
		FocusHandle = Body;
	}
	else if (const UWorld* World = GetWorld())
	{
		if (const UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>())
		{
			const FCosmBodyHandle Soi = Orbit->FindSOIBodyAtTime(
				Vessel->GetUniversePosMeters(), Vessel->GetStateUniverseTimeSec());
			if (FindBody(Soi))
			{
				FocusHandle = Soi;
			}
		}
	}
	SelectedVessel = Vessel;
	RefitView();
	UpdateCamera();
}

AVessel* ACosm3DMapPawn::GetFocusVessel() const
{
	if (FocusKind == ECosmMapFocusKind::Vessel && FocusVessel.IsValid())
	{
		return FocusVessel.Get();
	}
	if (FocusKind == ECosmMapFocusKind::SwarmRecord && !FocusSwarmRecordId.IsNone())
	{
		if (const UWorld* World = GetWorld())
		{
			if (const UCosmVesselSimulationSubsystem* Swarm =
				World->GetSubsystem<UCosmVesselSimulationSubsystem>())
			{
				if (const FCosmVesselRecord* Record = Swarm->FindRecord(FocusSwarmRecordId))
				{
					return Record->ActiveActor.Get();
				}
			}
		}
	}
	return nullptr;
}

FString ACosm3DMapPawn::GetFocusLabel() const
{
	if (FocusKind == ECosmMapFocusKind::Vessel)
	{
		if (const AVessel* Vessel = FocusVessel.Get())
		{
			return FString::Printf(TEXT("%s  [VESSEL]"), *Vessel->GetName());
		}
	}
	if (FocusKind == ECosmMapFocusKind::SwarmRecord && !FocusSwarmRecordId.IsNone())
	{
		return FString::Printf(TEXT("%s  [CRAFT]"), *FocusSwarmRecordId.ToString());
	}
	if (const FCosmBodyInfo* Body = FindBody(FocusHandle))
	{
		return Body->Name.ToString();
	}
	return TEXT("unknown");
}

int32 ACosm3DMapPawn::GetAdaptiveOrbitSegments(
	const FOrbitalElements& Elements, double SurfaceRadiusM, int32 MinSegments, int32 MaxSegments,
	FCosmBodyHandle ParentHandle) const
{
	(void)SurfaceRadiusM;
	if (!ParentHandle.IsValid())
	{
		ParentHandle = FocusHandle;
	}
	const FCosmBodyInfo* Parent = FindBody(ParentHandle);
	const FVector ParentMap = Parent ? BodyMapPos(*Parent) : RootWorldCm;
	const double DistCm = MapCameraDistanceTo(Camera, ParentMap, OrbitDistanceCm);
	return CosmMapOrbit::OrbitSegments(
		Elements.SemiMajorAxisM, Elements.Eccentricity,
		DistCm, MapViewHeightPx(), Camera ? Camera->FieldOfView : 75.0,
		MapScale, MinSegments, MaxSegments);
}

bool ACosm3DMapPawn::IsPlanetPreviewActive(const FCosmBodyHandle& Body) const
{
	for (const TWeakObjectPtr<ACosmPlanetActor>& Weak : MapPreviewPlanets)
	{
		const ACosmPlanetActor* Planet = Weak.Get();
		if (!Planet || !Planet->IsMapPreviewActive())
		{
			continue;
		}
		const UWorld* World = GetWorld();
		const ACosmPlanetActor* Bound = World
			? UCosmPlanetSceneSubsystem::FindPlanet(World, Body) : nullptr;
		if (Bound == Planet)
		{
			return true;
		}
	}
	return false;
}

void ACosm3DMapPawn::CloseMap()
{
	COSM_ARCH_SCOPE_CAT(TEXT("CloseMap"), TEXT("Map"));
	RestorePlanetPreviews();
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
	OrbitCache.Reset();
	PickOrbits.Empty();
	PickEvents.Empty();
	FocusHistory.Empty();
	LiveOrbitLines->SetVisibility(false);
	LiveOrbitLines->ReleaseBatch();
	SignalRouteLines->SetVisibility(false);
	SignalRouteLines->ReleaseBatch();
	LastSignalRouteRefreshSec = -1.0;
	for (const auto& Entry : SwarmBodyOrbitLines)
	{
		Entry.Value->DestroyComponent();
	}
	SwarmBodyOrbitLines.Empty();
	LastSwarmOrbitRevision = MAX_uint64;
	LastSwarmOrbitZoomTier = MIN_int32;
	SetWorldVisualsHidden(false);
	FocusKind = ECosmMapFocusKind::Body;
	FocusVessel.Reset();
	FocusSwarmRecordId = NAME_None;
	SelectedSwarmId = NAME_None;
	SelectedVessel.Reset();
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
	COSM_LIVE(Map);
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
			BlendFrom -= DeltaCm;
			LastWorldOriginCm = World->OriginLocation;
			SetActorLocation(RootWorldCm);
		}
	}

	RefreshBodies();
	UpdateBodySpheres();

	if (FocusKind == ECosmMapFocusKind::Vessel && !FocusVessel.IsValid())
	{
		FocusKind = ECosmMapFocusKind::Body;
		FocusVessel.Reset();
		FocusSwarmRecordId = NAME_None;
	}
	if (FocusKind == ECosmMapFocusKind::SwarmRecord && FocusSwarmRecordId.IsNone())
	{
		FocusKind = ECosmMapFocusKind::Body;
		FocusSwarmRecordId = NAME_None;
	}
	if (!FindBody(FocusHandle))
	{
		FocusKind = ECosmMapFocusKind::Body;
		FocusVessel.Reset();
		FocusSwarmRecordId = NAME_None;
		UWorld* World = GetWorld();
		UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
		FocusHandle = Orbit ? Orbit->GetRootBodyHandle() : FCosmBodyHandle();
		if (!FindBody(FocusHandle) && !Bodies.IsEmpty())
		{
			FocusHandle = Bodies[0].Handle;
		}
	}

	const double Dt = FMath::Clamp(double(DeltaSeconds), 0.0, 0.1);
	BlendTime = FMath::Max(0.0, BlendTime - Dt);
	if (ZoomTargetCm > 0.0)
	{
		const double Error = FMath::Loge(OrbitDistanceCm / ZoomTargetCm);
		OrbitDistanceCm = ZoomTargetCm * FMath::Exp(Error * FMath::Exp(-20.0 * Dt));
		if (FMath::Abs(Error) < 0.001)
		{
			OrbitDistanceCm = ZoomTargetCm;
			ZoomTargetCm = 0.0;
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
	const double Base = ZoomTargetCm > 0.0 ? ZoomTargetCm : OrbitDistanceCm;
	ZoomTargetCm = FMath::Clamp(Base * Factor, GetMinCameraDistanceCm(), MaxDistanceCm);
}

void ACosm3DMapPawn::PanPixels(FVector2D Delta)
{
	if (!Camera || !bMapActive) { return; }
	int32 Width = 0, Height = 0;
	if (APlayerController* PC = Cast<APlayerController>(GetController())) { PC->GetViewportSize(Width, Height); }
	if (Width <= 0) { return; }
	const double Scale = 2.0 * OrbitDistanceCm * FMath::Tan(FMath::DegreesToRadians(Camera->FieldOfView * 0.5)) / Width;
	PanCm += (Camera->GetUpVector() * Delta.Y - Camera->GetRightVector() * Delta.X) * Scale;
}

void ACosm3DMapPawn::SmoothFocus(TFunctionRef<void()> Change)
{
	if (!bMapActive || !Camera) { return; }
	if (FocusHistory.Num() >= 24) { FocusHistory.RemoveAt(0); }
	FocusHistory.Add(FViewBookmark{FocusHandle, FocusVessel, FocusSwarmRecordId, ViewRotation, PanCm, OrbitDistanceCm});
	const FVector Start = Camera->GetComponentLocation();
	Change();
	BlendFrom = Start;
	BlendTime = 0.30;
	UpdateCamera();
}

void ACosm3DMapPawn::CenterOnMapPoint(FVector PositionCm)
{
	SmoothFocus([&] { PanCm = PositionCm - FocusMapPos(); });
}

bool ACosm3DMapPawn::PreviousFocus()
{
	while (!FocusHistory.IsEmpty())
	{
		const FViewBookmark View = FocusHistory.Pop();
		if (!FindBody(View.Body)) { continue; }
		const FVector Start = Camera->GetComponentLocation();
		SetFocusBody(View.Body);
		if (!View.Record.IsNone()) { FocusSwarmRecord(View.Record); }
		else if (View.Vessel.IsValid()) { SetFocusVessel(View.Vessel.Get()); }
		ViewRotation = View.Rotation;
		PanCm = View.Pan;
		OrbitDistanceCm = View.Distance;
		BlendFrom = Start;
		BlendTime = 0.30;
		UpdateCamera();
		return true;
	}
	return false;
}

void ACosm3DMapPawn::CycleFocus(int32 Direction)
{
	if (!bMapActive)
	{
		return;
	}

	RefreshBodies();
	struct FFocusOption
	{
		ECosmMapFocusKind Kind = ECosmMapFocusKind::Body;
		FCosmBodyHandle Body;
		TWeakObjectPtr<AVessel> Vessel;
		FName RecordId;
	};
	TArray<FFocusOption> Options;
	Options.Reserve(Bodies.Num() + 8);
	for (const FCosmBodyInfo& Body : Bodies)
	{
		FFocusOption& Option = Options.AddDefaulted_GetRef();
		Option.Kind = ECosmMapFocusKind::Body;
		Option.Body = Body.Handle;
	}
	TArray<AVessel*> Vessels;
	for (TActorIterator<AVessel> It(GetWorld()); It; ++It)
	{
		if (*It)
		{
			Vessels.Add(*It);
		}
	}
	if (AVessel* ReturnVessel = Cast<AVessel>(ReturnPawn.Get()))
	{
		Vessels.AddUnique(ReturnVessel);
	}
	Vessels.Sort([](const AVessel& A, const AVessel& B)
	{
		return A.GetName() < B.GetName();
	});
	for (AVessel* Vessel : Vessels)
	{
		FFocusOption& Option = Options.AddDefaulted_GetRef();
		Option.Kind = ECosmMapFocusKind::Vessel;
		Option.Vessel = Vessel;
	}
	if (!FocusSwarmRecordId.IsNone())
	{
		bool bAlreadyActive = false;
		if (const UWorld* World = GetWorld())
		{
			if (const UCosmVesselSimulationSubsystem* Swarm =
				World->GetSubsystem<UCosmVesselSimulationSubsystem>())
			{
				if (const FCosmVesselRecord* Record = Swarm->FindRecord(FocusSwarmRecordId))
				{
					bAlreadyActive = Record->ActiveActor.IsValid();
				}
			}
		}
		if (!bAlreadyActive)
		{
			FFocusOption& Option = Options.AddDefaulted_GetRef();
			Option.Kind = ECosmMapFocusKind::SwarmRecord;
			Option.RecordId = FocusSwarmRecordId;
		}
	}
	if (Options.IsEmpty())
	{
		return;
	}

	int32 Index = INDEX_NONE;
	for (int32 OptionIndex = 0; OptionIndex < Options.Num(); ++OptionIndex)
	{
		const FFocusOption& Option = Options[OptionIndex];
		if (Option.Kind != FocusKind)
		{
			continue;
		}
		if (Option.Kind == ECosmMapFocusKind::Body && Option.Body.Handle == FocusHandle.Handle)
		{
			Index = OptionIndex;
			break;
		}
		if (Option.Kind == ECosmMapFocusKind::Vessel && Option.Vessel.Get() == FocusVessel.Get())
		{
			Index = OptionIndex;
			break;
		}
		if (Option.Kind == ECosmMapFocusKind::SwarmRecord && Option.RecordId == FocusSwarmRecordId)
		{
			Index = OptionIndex;
			break;
		}
	}
	const int32 Step = Direction >= 0 ? 1 : -1;
	Index = (Index == INDEX_NONE) ? 0 : (Index + Step + Options.Num()) % Options.Num();
	const FFocusOption& Chosen = Options[Index];
	if (Chosen.Kind == ECosmMapFocusKind::Body)
	{
		FocusKind = ECosmMapFocusKind::Body;
		FocusHandle = Chosen.Body;
		FocusVessel.Reset();
		FocusSwarmRecordId = NAME_None;
		SelectedSwarmId = NAME_None;
		SelectedVessel.Reset();
	}
	else if (Chosen.Kind == ECosmMapFocusKind::Vessel)
	{
		AVessel* Vessel = Chosen.Vessel.Get();
		if (!Vessel)
		{
			return;
		}
		FocusKind = ECosmMapFocusKind::Vessel;
		FocusVessel = Vessel;
		FocusSwarmRecordId = NAME_None;
		SelectedSwarmId = NAME_None;
		SelectedVessel = Vessel;
		const FCosmBodyHandle Body = Vessel->GetVelocityReferenceBody();
		if (FindBody(Body))
		{
			FocusHandle = Body;
		}
	}
	else
	{
		FocusKind = ECosmMapFocusKind::SwarmRecord;
		FocusSwarmRecordId = Chosen.RecordId;
		FocusVessel.Reset();
		SelectedVessel.Reset();
		SelectedSwarmId = Chosen.RecordId;
		if (const UWorld* World = GetWorld())
		{
			if (const UCosmVesselSimulationSubsystem* Swarm =
				World->GetSubsystem<UCosmVesselSimulationSubsystem>())
			{
				if (const FCosmVesselRecord* Record = Swarm->FindRecord(Chosen.RecordId))
				{
					FocusHandle = Record->Body;
					FocusVessel = Record->ActiveActor;
				}
			}
		}
	}
	RefitView();
	UpdateCamera();
}

void ACosm3DMapPawn::RefitView()
{
	PanCm = FVector::ZeroVector;
	ZoomTargetCm = BlendTime = 0.0;
	const double ToMapCm = MapScale * 100.0;
	if (FocusKind != ECosmMapFocusKind::Body)
	{
		FOrbitalElements Elements;
		FCosmBodyHandle ParentHandle = FocusHandle;
		bool bHaveOrbit = false;
		if (FocusKind == ECosmMapFocusKind::Vessel)
		{
			if (AVessel* Vessel = FocusVessel.Get())
			{
				bHaveOrbit = Vessel->GetOrbitElements(Elements, ParentHandle);
				if (!FindBody(ParentHandle))
				{
					ParentHandle = Vessel->GetVelocityReferenceBody();
				}
			}
		}
		else if (!FocusSwarmRecordId.IsNone())
		{
			if (const UWorld* World = GetWorld())
			{
				if (const UCosmVesselSimulationSubsystem* Swarm =
					World->GetSubsystem<UCosmVesselSimulationSubsystem>())
				{
					if (const FCosmVesselRecord* Record = Swarm->FindRecord(FocusSwarmRecordId))
					{
						Elements = Record->Elements;
						ParentHandle = Record->Body;
						bHaveOrbit = true;
					}
				}
			}
		}
		const FCosmBodyInfo* Parent = FindBody(ParentHandle);
		if (Parent)
		{
			FocusHandle = ParentHandle;
			double ExtentM = FMath::Max(Parent->SurfaceRadiusM * 1.1,
				FMath::Max(Parent->VisualRadiusM * 1.1, 1.0));
			if (bHaveOrbit)
			{
				const double A = FMath::Abs(Elements.SemiMajorAxisM);
				const double E = FMath::Clamp(Elements.Eccentricity, 0.0, 4.0);
				const double ApM = A > 0.0 ? A * (1.0 + E) : A * (E + 1.0);
				ExtentM = FMath::Max(ExtentM, ApM * 2.2);
			}
			const double SpanCm = ExtentM * ToMapCm;
			OrbitDistanceCm = FMath::Clamp(FMath::Max(SpanCm * 1.7, 120.0),
				GetMinCameraDistanceCm(), MaxDistanceCm);
			return;
		}
	}

	const FCosmBodyInfo* Focus = FindBody(FocusHandle);
	if (!Focus)
	{
		return;
	}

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

	OrbitDistanceCm = FMath::Clamp(SpanCm * 1.6, GetMinCameraDistanceCm(), MaxDistanceCm);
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

void ACosm3DMapPawn::GetVesselMarkers(
	const APlayerController& PC, TArray<FCosmMapVesselMarker>& OutMarkers) const
{
	OutMarkers.Reset();
	FMapPickProjection Projection;
	if (!bMapActive || !Projection.Read(PC))
	{
		return;
	}
	UWorld* World = GetWorld();
	const double ToMapCm = MapScale * 100.0;
	TSet<const AVessel*> RepresentedActors;
	auto AddMarker = [&](const FVector& PositionM, AVessel* Vessel, FName RecordId)
	{
		FVector2D Screen;
		const FVector WorldCm = RootWorldCm + (PositionM - RootBodyUniM) * ToMapCm;
		if (Projection.Project(PC, WorldCm, Screen)
			&& Screen.X >= Projection.ViewRect.Min.X && Screen.X < Projection.ViewRect.Max.X
			&& Screen.Y >= Projection.ViewRect.Min.Y && Screen.Y < Projection.ViewRect.Max.Y)
		{
			OutMarkers.Add({Screen, Vessel, RecordId});
		}
	};
	if (const auto* Swarm = World->GetSubsystem<UCosmVesselSimulationSubsystem>())
	{
		OutMarkers.Reserve(Swarm->Num() + 8);
		for (const FCosmVesselRecord& Record : Swarm->GetRecords())
		{
			AVessel* Actor = Record.ActiveActor.Get();
			if (Actor)
			{
				RepresentedActors.Add(Actor);
			}
			AddMarker(Actor ? Actor->GetUniversePosMeters() : Record.PositionM, Actor, Record.Id);
		}
	}
	for (TActorIterator<AVessel> It(World); It; ++It)
	{
		if (!RepresentedActors.Contains(*It))
		{
			AddMarker(It->GetUniversePosMeters(), *It, NAME_None);
		}
	}
}

void ACosm3DMapPawn::GetVesselMarkersAtCursor(
	APlayerController& PC, TArray<FCosmMapVesselMarker>& OutMarkers) const
{
	float X = 0.0f;
	float Y = 0.0f;
	if (!PC.GetMousePosition(X, Y))
	{
		OutMarkers.Reset();
		return;
	}
	GetVesselMarkers(PC, OutMarkers);
	const FVector2D Mouse(X, Y);
	OutMarkers.RemoveAll([&](const FCosmMapVesselMarker& Marker)
	{
		return FVector2D::DistSquared(Marker.Screen, Mouse) > FMath::Square(MapMarkerHitRadiusPx);
	});
	OutMarkers.Sort([&](const FCosmMapVesselMarker& A, const FCosmMapVesselMarker& B)
	{
		const double DA = FVector2D::DistSquared(A.Screen, Mouse);
		const double DB = FVector2D::DistSquared(B.Screen, Mouse);
		if (DA != DB)
		{
			return DA < DB;
		}
		const FName KeyA = A.Vessel.IsValid() ? A.Vessel->GetFName() : A.RecordId;
		const FName KeyB = B.Vessel.IsValid() ? B.Vessel->GetFName() : B.RecordId;
		return KeyA.LexicalLess(KeyB);
	});
}

void ACosm3DMapPawn::SelectVessel(AVessel* Vessel)
{
	ClearSelectedSwarm();
	SelectedVessel = Vessel;
}

bool ACosm3DMapPawn::IsVesselOrbitSelected(const AVessel& Vessel) const
{
	if (!SelectedSwarmId.IsNone())
	{
		return false;
	}
	const AActor* Highlighted = SelectedVessel.IsValid()
		? static_cast<const AActor*>(SelectedVessel.Get()) : ReturnPawn.Get();
	return Highlighted == &Vessel;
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
		if (Record.IsActive() || (!bShowAllSwarmOrbits && Record.Id != SelectedSwarmId))
		{
			continue;
		}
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
		SelectedVessel.Reset();
		FocusKind = ECosmMapFocusKind::SwarmRecord;
		FocusSwarmRecordId = Id;
		FocusVessel = Record->ActiveActor;
		FocusHandle = Record->Body;
		RefitView();
		UpdateCamera();
	}
}

void ACosm3DMapPawn::ClearSelectedSwarm()
{
	if (SelectedSwarmId.IsNone() && FocusKind != ECosmMapFocusKind::SwarmRecord)
	{
		return;
	}
	const FName OldId = SelectedSwarmId.IsNone() ? FocusSwarmRecordId : SelectedSwarmId;
	SelectedSwarmId = NAME_None;
	if (FocusKind == ECosmMapFocusKind::SwarmRecord)
	{
		FocusKind = ECosmMapFocusKind::Body;
		FocusVessel.Reset();
		FocusSwarmRecordId = NAME_None;
		if (const UWorld* World = GetWorld())
		{
			if (const UCosmVesselSimulationSubsystem* Swarm =
				World->GetSubsystem<UCosmVesselSimulationSubsystem>())
			{
				if (const FCosmVesselRecord* Record = Swarm->FindRecord(OldId))
				{
					if (FindBody(Record->Body))
					{
						FocusHandle = Record->Body;
					}
				}
			}
		}
	}
	UpdateCamera();
}

void ACosm3DMapPawn::RegisterOrbit(const FOrbitalElements& Elements, const FCosmBodyInfo& Parent,
	AVessel* Vessel, int32 Stage, double StartSec, FColor Color)
{
	FPickOrbit& Orbit = PickOrbits.AddDefaulted_GetRef();
	Orbit.Elements = Elements;
	Orbit.EarliestSec = StartSec + 5.0;
	FCosmMapPick& Pick = Orbit.Source;
	Pick.Vessel = Vessel;
	Pick.Stage = Stage;
	Pick.Color = Color;
	Pick.Parent = Parent.Handle;
	Pick.Label = Stage > 0 ? FString::Printf(TEXT("N%d"), Stage) : GetNameSafe(Vessel);
	Pick.bCanPlace = Stage >= 0 && Elements.SemiMajorAxisM > 0 && Elements.Eccentricity < 1;
	Pick.bCanWarp = Stage == 0;
	if (!Pick.bCanPlace) { return; }
	for (int32 Index = 0; Index < 2; ++Index)
	{
		double Passage = 0.0;
		CosmKepler::FOrbitalState State;
		if (CosmKepler::NextTrueAnomalyTime(Elements, Parent.GM, Index * UE_DOUBLE_PI, Orbit.EarliestSec, Passage)
			&& CosmKepler::SolveState(Elements, Parent.GM, Passage, State))
		{
			RegisterEvent(BodyMapPos(Parent) + State.PosM * (MapScale * 100.0),
				Index ? TEXT("Ap") : TEXT("Pe"), Passage, Color, State.PosM.Size() - Parent.SurfaceRadiusM);
		}
	}
}

void ACosm3DMapPawn::RegisterEvent(FVector Position, FString Name, double TimeSec, FColor Color, double AltitudeM, double WarpLeadSec)
{
	if (PickOrbits.IsEmpty() || PickOrbits.Last().Source.Stage < 0) { return; }
	const FPickOrbit& Orbit = PickOrbits.Last();
	FCosmMapPick& Pick = PickEvents.Add_GetRef(Orbit.Source);
	Pick.Label += TEXT("  ") + Name;
	Pick.bEvent = true;
	Pick.WarpLeadSec = WarpLeadSec;
	Pick.TimeSec = TimeSec;
	Pick.PositionCm = Position;
	Pick.AltitudeM = AltitudeM;
	Pick.Color = Color;
	Pick.bCanPlace &= TimeSec >= Orbit.EarliestSec;
}

// Reuse the projection for every candidate. Refine the closest chord on the actual
// ellipse so gaps between samples never become dead zones at high magnification.
void ACosm3DMapPawn::CollectMapPicks(APlayerController& PC, FVector2D Mouse, TArray<FCosmMapPick>& Out) const
{
	Out.Reset();
	FMapPickProjection Projection;
	if (!bMapActive || !Projection.Read(PC)) { return; }
	auto Add = [&](FCosmMapPick Pick)
	{
		if (!Projection.Project(PC, Pick.PositionCm, Pick.Screen)) { return; }
		Pick.DistancePx = (Pick.Screen - Mouse).Size();
		if (Pick.DistancePx <= (Pick.bEvent ? 12.0 : 9.0)
			&& !IsMapSegmentOccluded(Pick.PositionCm, Pick.PositionCm))
		{
			Out.Add(MoveTemp(Pick));
		}
	};
	for (const FCosmMapPick& Event : PickEvents) { Add(Event); }
	for (const FPickOrbit& Orbit : PickOrbits)
	{
		const FCosmBodyInfo* Parent = FindBody(Orbit.Source.Parent);
		if (!Parent || !Orbit.Source.Vessel.IsValid() || Parent->GM <= 0.0) { continue; }
		const FOrbitalElements& E = Orbit.Elements;
		const int32 Count = Orbit.Source.Stage >= 0 ? 256 : 96;
		auto* Outline = OrbitCache->Ellipse(E, Count);
		if (!Outline) { continue; }
		const auto& Points = Outline->PointsM;
		const FVector Origin = BodyMapPos(*Parent);
		const double Scale = MapScale * 100.0;
		OrbitCache->Project(*Outline, Origin, Scale, Projection.ViewRect, Projection.ViewProjection, false,
			[&](FVector P, FVector2D& Pixel) { return Projection.Project(PC, P, Pixel); });
		const int32 Best = Outline->NearestChord(Mouse, 16.0);
		if (Best < 0) { continue; }
		const FVector Major = (Points[0] - Points[Count / 2]) * 0.5;
		const FVector Minor = Points[Count / 4] + Major * E.Eccentricity;
		auto At = [&](double Angle) { return Major * (FMath::Cos(Angle) - E.Eccentricity) + Minor * FMath::Sin(Angle); };
		auto Error = [&](double Angle)
		{
			FVector2D Pt;
			return Projection.Project(PC, Origin + At(Angle) * Scale, Pt) ? (Pt - Mouse).SizeSquared() : 1.e30;
		};
		double L = TwoPi * Best / Count, R = TwoPi * (Best + 1) / Count;
		for (int32 J = 0; J < 18; ++J)
		{
			const double Third = (R - L) / 3.0;
			if (Error(L + Third) < Error(R - Third)) { R -= Third; } else { L += Third; }
		}
		const FVector Relative = At((L + R) * 0.5);
		FCosmMapPick Pick = Orbit.Source;
		if (!CosmKepler::NextDirectionTime(E, Parent->GM, Relative, Orbit.EarliestSec, Pick.TimeSec)) { continue; }
		Pick.PositionCm = Origin + Relative * Scale;
		Pick.AltitudeM = Relative.Size() - Parent->SurfaceRadiusM;
		Add(Pick);
	}
	const ACosmPlayerController* ControllerPC = Cast<ACosmPlayerController>(&PC);
	const int32 Selected = ControllerPC ? ControllerPC->GetSelectedManeuverStage() : 0;
	auto Score = [Selected](const FCosmMapPick& Pick)
	{
		return Pick.DistancePx - (Pick.bEvent ? 14.0 : 0.0) - (Pick.Stage == Selected ? 2.0 : 0.0);
	};
	Out.StableSort([&](const FCosmMapPick& A, const FCosmMapPick& B) { return Score(A) < Score(B); });
}

bool ACosm3DMapPawn::GetManeuverHandleScreen(APlayerController* PC, FCosmManeuverHandleScreen& Out) const
{
	Out = FCosmManeuverHandleScreen();
	ACosmPlayerController* MapPC = Cast<ACosmPlayerController>(PC);
	if (!bMapActive || !MapPC || !Camera || !SelectedSwarmId.IsNone())
	{
		return false;
	}
	if (const UWorld* World = GetWorld())
	{
		if (const UCosmVesselSimulationSubsystem* Swarm = World->GetSubsystem<UCosmVesselSimulationSubsystem>())
		{
			if (Swarm->Num() > 512)
			{
				return false;
			}
		}
	}
	if (!MapPC->GetMapOverlayFlag(ECosmMapOverlay::ManeuverPreview))
	{
		return false;
	}
	FCosmManeuverNode Node;
	if (!MapPC->GetSelectedManeuverNode(Node) || !Node.bValid)
	{
		return false;
	}
	const FCosmBodyInfo* Parent = FindBody(Node.ParentBody);
	if (!Parent)
	{
		return false;
	}
	FMapPickProjection Projection;
	if (!Projection.Read(*PC))
	{
		return false;
	}
	const double ToMapCm = MapScale * 100.0;
	const FVector NodeWorld = BodyMapPos(*Parent) + Node.BasePosRelM * ToMapCm;
	FVector2D Center;
	if (!Projection.Project(*PC, NodeWorld, Center))
	{
		return false;
	}
	int32 ViewH = 900;
	if (GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport)
	{
		const FIntPoint Size = GEngine->GameViewport->Viewport->GetSizeXY();
		if (Size.Y > 0)
		{
			ViewH = Size.Y;
		}
	}
	const double FovDeg = Camera ? Camera->FieldOfView : 75.0;
	const double DistCm = FMath::Max(FVector::Dist(Camera->GetComponentLocation(), NodeWorld), 1.0);
	const double ScreenRadiusPx = CosmVisualizationMath::ManeuverHandleScreenRadiusPx();
	// Clamp the world-space proxy to a fraction of the camera distance so
	// extreme zoom levels never send handles through the near plane or across
	// the system; the drawn/hit-tested handles keep a constant pixel radius.
	const double HandleLenM = CosmVisualizationMath::ManeuverHandleWorldLengthM(
		DistCm, ViewH, FovDeg, MapScale, ScreenRadiusPx, 0.22);
	const double OrbitRadiusM = FMath::Max(Node.BasePosRelM.Size(), 1.0);
	const double OrbitalSpeedMps = FMath::Max(Node.BaseVelRelM.Size(), 1.0);
	Out.bValid = true;
	Out.NodeWorldCm = NodeWorld;
	Out.Center = Center;
	Out.HandleLengthM = HandleLenM;
	Out.MpsPerPixel = CosmVisualizationMath::ManeuverHandleMpsPerPixel(
		DistCm, ViewH, FovDeg, MapScale, OrbitRadiusM, OrbitalSpeedMps);
	const FVector Axes[3] = { Node.Prograde.GetSafeNormal(), Node.Normal.GetSafeNormal(), Node.Radial.GetSafeNormal() };
	const FVector2D Fallback[3] = { FVector2D(1.0, 0.0), FVector2D(0.55, -0.85), FVector2D(-0.65, -0.75) };
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		const FVector Dir = Axes[Axis].IsNearlyZero() ? FVector::ForwardVector : Axes[Axis];
		FVector2D AxisDir = Fallback[Axis].GetSafeNormal();
		FVector2D Probe;
		if (Projection.Project(*PC, NodeWorld + Dir * (HandleLenM * ToMapCm), Probe))
		{
			const FVector2D ProjectedDir = Probe - Center;
			if (ProjectedDir.SizeSquared() >= 36.0)
			{
				AxisDir = ProjectedDir.GetSafeNormal();
			}
		}
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const int32 Index = Axis * 2 + Side;
			const double Sign = Side == 0 ? 1.0 : -1.0;
			Out.HandleWorldCm[Index] = NodeWorld + Dir * (Sign * HandleLenM * ToMapCm);
			Out.AxisDir[Index] = AxisDir * Sign;
			Out.Handle[Index] = Center + AxisDir * (Sign * ScreenRadiusPx);
		}
	}
	return true;
}

bool ACosm3DMapPawn::HitTestManeuverHandleAtScreen(APlayerController* PC, int32& OutHandleIndex,
	FVector2D& OutHandleScreen, FVector2D& OutAxisScreenDir, double& OutMpsPerPixel) const
{
	OutHandleIndex = INDEX_NONE;
	OutHandleScreen = FVector2D::ZeroVector;
	OutAxisScreenDir = FVector2D::ZeroVector;
	OutMpsPerPixel = 0.0;
	FCosmManeuverHandleScreen Gizmo;
	if (!PC || !GetManeuverHandleScreen(PC, Gizmo) || !Gizmo.bValid)
	{
		return false;
	}
	float MouseX = 0.0f;
	float MouseY = 0.0f;
	if (!PC->GetMousePosition(MouseX, MouseY))
	{
		return false;
	}
	const FVector2D Mouse(MouseX, MouseY);
	double BestDistSq = FMath::Square(18.0);
	int32 Best = INDEX_NONE;
	for (int32 I = 0; I < 6; ++I)
	{
		const double DistSq = FVector2D::DistSquared(Gizmo.Handle[I], Mouse);
		if (DistSq < BestDistSq)
		{
			BestDistSq = DistSq;
			Best = I;
		}
	}
	if (Best == INDEX_NONE)
	{
		return false;
	}
	OutHandleIndex = Best;
	OutHandleScreen = Gizmo.Handle[Best];
	OutAxisScreenDir = Gizmo.AxisDir[Best];
	OutMpsPerPixel = Gizmo.MpsPerPixel;
	return true;
}

bool ACosm3DMapPawn::HitTestManeuverTimeHandleAtScreen(
	APlayerController* PC, FVector2D& OutCenter) const
{
	OutCenter = FVector2D::ZeroVector;
	FCosmManeuverHandleScreen Gizmo;
	if (!PC || !GetManeuverHandleScreen(PC, Gizmo) || !Gizmo.bValid)
	{
		return false;
	}
	float MouseX = 0.0f;
	float MouseY = 0.0f;
	if (!PC->GetMousePosition(MouseX, MouseY))
	{
		return false;
	}
	const FVector2D Mouse(MouseX, MouseY);
	const double HitRadius = CosmVisualizationMath::ManeuverTimeHandleHitRadiusPx();
	if (FVector2D::DistSquared(Mouse, Gizmo.Center) > HitRadius * HitRadius)
	{
		return false;
	}
	OutCenter = Gizmo.Center;
	return true;
}

bool ACosm3DMapPawn::FindManeuverStageTimeAtScreen(
	APlayerController* PC, int32 StageIndex, const FVector2D& ScreenPos,
	double ReferenceTimeSec, double MinTimeSec, double MaxTimeSec,
	double& OutTimeSec, double* OutDistPx) const
{
	OutTimeSec = 0.0;
	if (OutDistPx)
	{
		*OutDistPx = 1.0e9;
	}
	ACosmPlayerController* MapPC = Cast<ACosmPlayerController>(PC);
	if (!bMapActive || !MapPC)
	{
		return false;
	}
	TArray<FCosmManeuverNode> Nodes;
	MapPC->GetManeuverNodeChain(Nodes);
	if (!Nodes.IsValidIndex(StageIndex) || !Nodes[StageIndex].bValid)
	{
		return false;
	}
	const FCosmManeuverNode& Node = Nodes[StageIndex];
	const FCosmBodyInfo* Parent = FindBody(Node.ParentBody);
	const FOrbitalElements& Elements = Node.BaseElements;
	if (!Parent || Parent->GM <= 0.0
		|| Elements.SemiMajorAxisM <= 0.0
		|| Elements.Eccentricity >= 1.0)
	{
		return false;
	}
	const double MeanMotion = FMath::Sqrt(
		Parent->GM / (Elements.SemiMajorAxisM * Elements.SemiMajorAxisM
			* Elements.SemiMajorAxisM));
	if (!(MeanMotion > 0.0))
	{
		return false;
	}
	const double PeriodSec = TwoPi / MeanMotion;
	const FVector ParentMap = BodyMapPos(*Parent);
	const double ToMapCm = MapScale * 100.0;
	const int32 Segments = FMath::Clamp(OrbitSegments * 2, 96, 512);
	FMapPickProjection Projection;
	if (!Projection.Read(*PC)) { return false; }
	auto* Outline = OrbitCache->Ellipse(Elements, Segments, Parent->GM);
	if (!Outline) { return false; }
	OrbitCache->Project(*Outline, ParentMap, ToMapCm, Projection.ViewRect, Projection.ViewProjection, true,
		[&](FVector P, FVector2D& Pixel) { return Projection.Project(*PC, P, Pixel, true); });
	double BestDistSq;
	const int32 BestIndex = Outline->NearestVertex(ScreenPos, BestDistSq);
	if (BestIndex == INDEX_NONE) { return false; }
	const double BestMeanAnomaly = TwoPi * BestIndex / Segments;
	double DeltaM = FMath::Fmod(
		BestMeanAnomaly - Elements.MeanAnomalyAtEpoch, TwoPi);
	if (DeltaM < 0.0)
	{
		DeltaM += TwoPi;
	}
	const double PhaseTimeSec = Elements.EpochTimeSec + DeltaM / MeanMotion;
	OutTimeSec = CosmMapOrbit::ClosestOrbitOccurrence(
		PhaseTimeSec, ReferenceTimeSec, PeriodSec, MinTimeSec, MaxTimeSec);
	if (OutDistPx)
	{
		*OutDistPx = FMath::Sqrt(BestDistSq);
	}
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
	LiveOrbitLines->AppendLine({Start - RootWorldCm, End - RootWorldCm, Color, FMath::Max(PixelWidth, 0.5f)});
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
	const double ToMapCm = MapScale * 100.0;
	if (FocusKind == ECosmMapFocusKind::Vessel)
	{
		if (const AVessel* Vessel = FocusVessel.Get())
		{
			return RootWorldCm + (Vessel->GetUniversePosMeters() - RootBodyUniM) * ToMapCm;
		}
	}
	if (FocusKind == ECosmMapFocusKind::SwarmRecord && !FocusSwarmRecordId.IsNone())
	{
		if (const UWorld* World = GetWorld())
		{
			if (const UCosmVesselSimulationSubsystem* Swarm =
				World->GetSubsystem<UCosmVesselSimulationSubsystem>())
			{
				if (const FCosmVesselRecord* Record = Swarm->FindRecord(FocusSwarmRecordId))
				{
					const FVector PositionM = Record->ActiveActor.IsValid()
						? Record->ActiveActor->GetUniversePosMeters() : Record->PositionM;
					return RootWorldCm + (PositionM - RootBodyUniM) * ToMapCm;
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
	if (FocusKind != ECosmMapFocusKind::Body)
	{
		return 0.0;
	}
	const FCosmBodyInfo* Focus = FindBody(FocusHandle);
	if (!Focus)
	{
		return 0.0;
	}
	const double RadiusM = Focus->SurfaceRadiusM > 0.0
		? Focus->SurfaceRadiusM : Focus->VisualRadiusM;
	return FMath::Max(RadiusM, 1.0) * MapScale * 100.0;
}

double ACosm3DMapPawn::GetMinCameraDistanceCm() const
{
	if (FocusKind == ECosmMapFocusKind::Body)
	{
		return FMath::Max(MinDistanceCm, GetFocusRadiusCm() * 3.0 + 50.0);
	}
	// Vessel focus follows a tiny map-scale marker; allow zooming in close
	// enough to inspect its orbit while keeping a safe minimum.
	return 40.0;
}

void ACosm3DMapPawn::UpdateCamera()
{
	// Never put the camera inside the focused body's solid sphere, and stop
	// zooming at ~3 radii so the maximum zoom still shows the body as a disc
	// with a visible limb instead of filling the whole viewport with its
	// featureless surface. Vessel focus uses its own close-range limit.
	const double MinDistCm = GetMinCameraDistanceCm();
	OrbitDistanceCm = FMath::Clamp(OrbitDistanceCm, MinDistCm, MaxDistanceCm);

	const FVector Target = FocusMapPos() + PanCm;
	FVector CameraLocation = Target - ViewRotation.Vector() * OrbitDistanceCm;
	if (BlendTime > 0.0)
	{
		CameraLocation = FMath::Lerp(CameraLocation, BlendFrom, FMath::SmoothStep(0.0, 0.30, BlendTime));
	}
	{
		// Panning and transitions can also cross the focused body's surface.
		const FCosmBodyInfo* Parent = FindBody(FocusHandle);
		if (Parent && Camera)
		{
			const double RadiusCm = GetMapBodyRadiusCm(*Parent) * 1.02;
			const FVector BodyPos = BodyMapPos(*Parent);
			const FVector Offset = CameraLocation - BodyPos;
			if (Offset.Size() < RadiusCm && RadiusCm > 0.0)
			{
				const FVector Dir = Offset.IsNearlyZero() ? FVector::UpVector : Offset.GetSafeNormal();
				CameraLocation = BodyPos + Dir * RadiusCm;
			}
		}
	}
	Camera->SetWorldLocationAndRotation(CameraLocation, ViewRotation);
}

void ACosm3DMapPawn::DrawMap()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	PickOrbits.Reset();
	PickEvents.Reset();
	LiveOrbitLines->BeginBatch();
	DrawTransferCandidates();
	DrawTransferPlan();
	DrawManeuverNode();
	DrawBodies();
	DrawSwarmOrbits();
	DrawSignalLinks();
	DrawVesselOrbits();
	DrawVizOverlays();
	const int32 Segments = LiveOrbitLines->CommitBatch();
	LiveOrbitLines->SetVisibility(Segments > 0);
	OrbitCache->PublishFrame(Segments);
}

void ACosm3DMapPawn::DrawTransferCandidates()
{
	ACosmPlayerController* PC = Cast<ACosmPlayerController>(GetController());
	UWorld* World = GetWorld();
	if (!PC || !World || !PC->HasTransferPlannerPreview()
		|| !PC->GetMapOverlayFlag(ECosmMapOverlay::TransferArcs))
	{
		return;
	}
	const TArray<FCosmTransferCandidate>& Candidates = PC->GetTransferCandidates();
	const FString SelectedKey = PC->GetTransferPlannerSelectedKey();
	const FString HoveredKey = PC->GetTransferPlannerHoveredKey();
	const TArray<FString>& Pinned = PC->GetTransferPinnedKeys();
	const double ToMapCm = MapScale * 100.0;
	const double ViewH = MapViewHeightPx();
	const double Fov = Camera ? Camera->FieldOfView : 75.0;
	const int32 MaxDraw = FMath::Min(Candidates.Num(), 16);
	auto PinIndexOf = [&Pinned](const FString& Key) -> int32
	{
		for (int32 Index = 0; Index < Pinned.Num() && Index < 2; ++Index)
		{
			if (Pinned[Index] == Key) { return Index; }
		}
		return -1;
	};

	int32 DrawnCount = 0;
	const FCosmTransferCandidate* SelectedCandidate = nullptr;
	const FCosmTransferCandidate* HoveredCandidate = nullptr;
	FVector SelectedDepPos = FVector::ZeroVector;
	FVector SelectedArrPos = FVector::ZeroVector;

	for (int32 Index = 0; Index < MaxDraw; ++Index)
	{
		const FCosmTransferCandidate& Candidate = Candidates[Index];
		if (Candidate.LegPlans.IsEmpty() || !Candidate.LegPlans[0].bValid)
		{
			continue;
		}
		const FCosmTransferPlan& Plan = Candidate.LegPlans[0];
		const FCosmBodyInfo* Center = FindBody(Plan.CenterBody);
		if (!Center)
		{
			continue;
		}
		const bool bSelected = Candidate.Key == SelectedKey;
		const bool bHovered = !bSelected && Candidate.Key == HoveredKey;
		const int32 PinIndex = PinIndexOf(Candidate.Key);
		FColor Color;
		float Width = 1.0f;
		if (bSelected)
		{
			Color = FColor(120, 255, 170);
			Width = 3.0f;
		}
		else if (bHovered)
		{
			Color = FColor(246, 250, 255);
			Width = 2.2f;
		}
		else if (PinIndex == 0)
		{
			Color = FColor(90, 215, 255);
			Width = 1.8f;
		}
		else if (PinIndex == 1)
		{
			Color = FColor(255, 190, 75);
			Width = 1.8f;
		}
		else if (!Candidate.bExecutable)
		{
			Color = FColor(150, 112, 78);
			Width = 0.9f;
		}
		else if (Candidate.Feasibility == ECosmTransferFeasibility::Insufficient)
		{
			Color = FColor(140, 82, 82);
			Width = 0.9f;
		}
		else
		{
			Color = FColor(78, 118, 158);
			Width = 0.9f;
		}
		FColor LineColor = Color;
		if (!bSelected && !bHovered && PinIndex == INDEX_NONE)
		{
			// Background candidates fade so the selected and pinned arcs read clearly.
			LineColor = FColor(Color.R / 2 + 16, Color.G / 2 + 20, Color.B / 2 + 26);
		}

		const double P = FMath::Max(Plan.TransferParameterM, 1.0);
		const double E = FMath::Clamp(Plan.TransferEccentricity, 0.0, 0.999);
		const FVector CenterMap = BodyMapPos(*Center);
		FVector DepPoint = CenterMap + Plan.DepartureRelM * ToMapCm;
		FVector ArrPoint = CenterMap + Plan.ArrivalRelM * ToMapCm;
		const double RepresentativeRadiusM = FMath::Max3(
			Plan.DepartureRelM.Size(), Plan.ArrivalRelM.Size(),
			Plan.TransferSemiMajorM > 0.0 ? Plan.TransferSemiMajorM : 0.0);
		const int32 Segments = CosmMapOrbit::ArcSegments(
			FMath::Abs(Plan.EndTrueAnomalyRad - Plan.StartTrueAnomalyRad),
			RepresentativeRadiusM,
			MapCameraDistanceTo(Camera, CenterMap, OrbitDistanceCm),
			ViewH, Fov, MapScale, 32, 256);
		FVector Prev = FVector::ZeroVector;
		bool bHavePrev = false;
		for (int32 Seg = 0; Seg <= Segments; ++Seg)
		{
			const double Nu = FMath::Lerp(
				Plan.StartTrueAnomalyRad, Plan.EndTrueAnomalyRad,
				static_cast<double>(Seg) / Segments);
			const double Radius = P / (1.0 + E * FMath::Cos(Nu));
			if (!FMath::IsFinite(Radius) || Radius <= 0.0)
			{
				continue;
			}
			const FVector Point = CenterMap
				+ (Plan.PlaneP * FMath::Cos(Nu) + Plan.PlaneQ * FMath::Sin(Nu)) * (Radius * ToMapCm);
			if (Seg == 0)
			{
				DepPoint = Point;
			}
			ArrPoint = Point;
			if (bHavePrev)
			{
				DrawMapLine(World, Prev, Point, LineColor, Width);
			}
			Prev = Point;
			bHavePrev = true;
		}
		++DrawnCount;

		const FVector GhostPos = CenterMap + Plan.ArrivalRelM * ToMapCm;
		const float MarkerSize = bSelected ? GetMapPointSize() * 1.3f
			: (bHovered ? GetMapPointSize() * 1.05f : GetMapPointSize() * 0.7f);
		DrawDebugPoint(World, DepPoint, MarkerSize, Color, false, MapDrawLifeTime, GMapDepth);
		if (bSelected)
		{
			SelectedCandidate = &Candidate;
			SelectedDepPos = DepPoint;
			SelectedArrPos = GhostPos;
			DrawDebugPoint(World, ArrPoint, MarkerSize, FColor(255, 210, 40), false, MapDrawLifeTime, GMapDepth);
			DrawDebugString(World, DepPoint + FVector(0.0, 0.0, 320.0),
				FString::Printf(TEXT("DEPART %s  T+%s"), *Plan.OriginName,
					*FormatDurationShort(Candidate.TimeToWindowSec)),
				nullptr, Color, MapDrawLifeTime, true, 0.9f);
		}
		else if (PinIndex >= 0)
		{
			DrawDebugString(World, DepPoint + FVector(0.0, 0.0, 300.0),
				PinIndex == 0 ? TEXT("PIN A") : TEXT("PIN B"),
				nullptr, Color, MapDrawLifeTime, true, 0.75f);
		}
		else if (bHovered)
		{
			HoveredCandidate = &Candidate;
			DrawDebugString(World, DepPoint + FVector(0.0, 0.0, 300.0),
				FString::Printf(TEXT("PREVIEW  %s  %.2f km/s"),
					*Candidate.CaptureModeLabel, Candidate.TotalDeltaVMps / 1000.0),
				nullptr, Color, MapDrawLifeTime, true, 0.75f);
		}
	}

	if (SelectedCandidate)
	{
		const FCosmTransferCandidate& Candidate = *SelectedCandidate;
		const FCosmTransferPlan& Plan = Candidate.LegPlans[0];
		const FCosmBodyInfo* ArrivalBody = FindBody(Plan.TargetBody);
		const double GhostRadiusCm = ArrivalBody
			? FMath::Max(GetMapBodyRadiusCm(*ArrivalBody) * 1.2, 2000.0)
			: 6000.0;
		const FColor GhostColor(255, 210, 40);
		DrawDebugSphere(World, SelectedArrPos, static_cast<float>(GhostRadiusCm), 16,
			GhostColor, false, MapDrawLifeTime, GMapDepth, 1.4f);
		DrawDebugPoint(World, SelectedArrPos, GetMapPointSize() * 1.6f, GhostColor,
			false, MapDrawLifeTime, GMapDepth);
		DrawDebugString(World, SelectedArrPos + FVector(0.0, 0.0, 540.0),
			FString::Printf(TEXT("ARRIVAL GHOST  %s at T+%s"), *Plan.TargetName,
				*FormatDurationShort(Candidate.TimeToWindowSec + Candidate.TransferDurationSec)),
			nullptr, GhostColor, MapDrawLifeTime, true, 0.84f);

		// Target SOI boundary at the arrival epoch, drawn in the ecliptic plane.
		const double SoiMapCm = Candidate.TargetSOIRadiusM * ToMapCm;
		if (SoiMapCm > GhostRadiusCm * 0.5 && SoiMapCm < MaxDistanceCm * 0.5)
		{
			const FColor SoiColor(255, 196, 84);
			const int32 RingSegments = 48;
			FVector PrevRing = FVector::ZeroVector;
			for (int32 RingIndex = 0; RingIndex <= RingSegments; ++RingIndex)
			{
				const double Angle = 2.0 * UE_DOUBLE_PI * RingIndex / RingSegments;
				const FVector Point = SelectedArrPos
					+ FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0) * SoiMapCm;
				if (RingIndex > 0)
				{
					DrawMapLine(World, PrevRing, Point, SoiColor, 1.0f, true);
				}
				PrevRing = Point;
			}
			DrawDebugString(World, SelectedArrPos + FVector(SoiMapCm, 0.0, 300.0), TEXT("TARGET SOI"),
				nullptr, SoiColor, MapDrawLifeTime, true, 0.62f);
		}

		// Capture marker near the end of the arc and the predicted capture
		// orbit around the target body (ellipse or direct circular insertion).
		const FVector CapturePos = FMath::Lerp(SelectedDepPos, SelectedArrPos, 0.94);
		DrawDebugSphere(World, CapturePos, GetMapPointSize() * 1.4f, 8,
			FColor(255, 140, 60), false, MapDrawLifeTime, GMapDepth, 1.0f);
		DrawDebugString(World, CapturePos + FVector(0.0, 0.0, 260.0), TEXT("CAPTURE"),
			nullptr, FColor(255, 150, 70), MapDrawLifeTime, true, 0.68f);

		const FCosmBodyInfo* ArrivalBodyInfo = FindBody(Plan.TargetBody);
		const double SafeSurfaceM = ArrivalBodyInfo ? ArrivalBodyInfo->SurfaceRadiusM : 0.0;
		const double CapturePeM = FMath::Max(SelectedCandidate->ArrivalPeriapsisM, SafeSurfaceM * 1.02);
		double CaptureApM = FMath::Max(SelectedCandidate->ArrivalApoapsisM, CapturePeM);
		if (SelectedCandidate->CaptureMode == ECosmTransferCaptureMode::DirectCircular)
		{
			CaptureApM = CapturePeM;
		}
		const double CaptureA = 0.5 * (CapturePeM + CaptureApM);
		const double CaptureE = (CaptureApM - CapturePeM) / FMath::Max(CaptureApM + CapturePeM, 1.0);
		const double CaptureB = CaptureA * FMath::Sqrt(FMath::Max(0.0, 1.0 - CaptureE * CaptureE));
		FVector CaptureP = (Plan.PlaneP - Plan.PlaneNormal
			* FVector::DotProduct(Plan.PlaneP, Plan.PlaneNormal)).GetSafeNormal();
		if (CaptureP.IsNearlyZero())
		{
			CaptureP = FVector::ForwardVector;
		}
		const FVector CaptureQ = FVector::CrossProduct(Plan.PlaneNormal, CaptureP).GetSafeNormal();
		if (CaptureA > 1.0 && !CaptureQ.IsNearlyZero()
			&& CaptureApM < MaxDistanceCm / FMath::Max(ToMapCm, 1.0) * 4.0)
		{
			const int32 CaptureSegments = CosmMapOrbit::OrbitSegments(
				CaptureA, CaptureE,
				MapCameraDistanceTo(Camera, SelectedArrPos, OrbitDistanceCm),
				ViewH, Fov, MapScale, 48, 256);
			const FColor CaptureOrbitColor(255, 176, 84);
			FVector PrevCapture = SelectedArrPos;
			bool bHaveCapturePrev = false;
			for (int32 Index = 0; Index <= CaptureSegments; ++Index)
			{
				const double EccAnomaly = 2.0 * UE_DOUBLE_PI
					* static_cast<double>(Index) / CaptureSegments;
				const FVector Point = SelectedArrPos + (CaptureP
					* (CaptureA * FMath::Cos(EccAnomaly) - CaptureA * CaptureE)
					+ CaptureQ * (CaptureB * FMath::Sin(EccAnomaly))) * ToMapCm;
				if (bHaveCapturePrev)
				{
					DrawMapLine(World, PrevCapture, Point, CaptureOrbitColor, 1.7f, true);
				}
				PrevCapture = Point;
				bHaveCapturePrev = true;
			}
			const FVector CapturePePos = SelectedArrPos + CaptureP * (CapturePeM * ToMapCm);
			const FVector CaptureApPos = SelectedArrPos - CaptureP * (CaptureApM * ToMapCm);
			DrawDebugPoint(World, CapturePePos, 5.0f, CaptureOrbitColor, false, MapDrawLifeTime, GMapDepth);
			DrawDebugPoint(World, CaptureApPos, 5.0f, CaptureOrbitColor, false, MapDrawLifeTime, GMapDepth);
			DrawDebugString(World, CapturePePos + FVector(0.0, 0.0, 220.0),
				FString::Printf(TEXT("CAPTURE ORBIT  Pe %s  Ap %s"),
					*FormatKm(CapturePeM - SafeSurfaceM), *FormatKm(CaptureApM - SafeSurfaceM)),
				nullptr, CaptureOrbitColor, MapDrawLifeTime, true, 0.66f);
		}

		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(31, 0.0f, FColor(140, 255, 170),
				FString::Printf(
					TEXT("TRANSFER PREVIEW  %s  |  %s  |  %s  |  T+%s  TOF %s  |  dV %.2f km/s  (%d arcs)"),
					*Plan.TargetName, *Candidate.CaptureModeLabel,
					Candidate.bExecutable ? TEXT("executable") : TEXT("preview-only"),
					*FormatDurationShort(Candidate.TimeToWindowSec),
					*FormatDurationShort(Candidate.TransferDurationSec),
					Candidate.TotalDeltaVMps / 1000.0, DrawnCount));
		}
	}
	else if (HoveredCandidate && GEngine)
	{
		GEngine->AddOnScreenDebugMessage(31, 0.0f, FColor(210, 235, 255),
			FString::Printf(TEXT("TRANSFER PREVIEW  %s  |  %s  |  T+%s  |  dV %.2f km/s  (%d arcs)"),
				*HoveredCandidate->LegPlans[0].TargetName, *HoveredCandidate->CaptureModeLabel,
				*FormatDurationShort(HoveredCandidate->TimeToWindowSec),
				HoveredCandidate->TotalDeltaVMps / 1000.0, DrawnCount));
	}
}

void ACosm3DMapPawn::DrawTransferPlan()
{
	ACosmPlayerController* PC = Cast<ACosmPlayerController>(GetController());
	if (!PC || !PC->GetMapOverlayFlag(ECosmMapOverlay::TransferArcs))
	{
		return;
	}
	if (PC->HasTransferPlannerPreview())
	{
		// The planner draws every candidate arc (selected highlighted) with
		// its own departure, SOI and arrival ghost markers.
		return;
	}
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
	const double ViewH = MapViewHeightPx();
	const double Fov = Camera ? Camera->FieldOfView : 75.0;
	const FColor RouteColor(140, 255, 170);
	const double P = FMath::Max(Plan.TransferParameterM, 1.0);
	const double E = FMath::Clamp(Plan.TransferEccentricity, 0.0, 0.999);
	const double RepresentativeRadiusM = FMath::Max3(
		Plan.DepartureRelM.Size(), Plan.ArrivalRelM.Size(),
		Plan.TransferSemiMajorM > 0.0 ? Plan.TransferSemiMajorM : 0.0);
	const int32 Segments = CosmMapOrbit::ArcSegments(
		FMath::Abs(Plan.EndTrueAnomalyRad - Plan.StartTrueAnomalyRad),
		RepresentativeRadiusM,
		MapCameraDistanceTo(Camera, CenterMap, OrbitDistanceCm),
		ViewH, Fov, MapScale, 32, 512);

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
	if (!PC->GetMapOverlayFlag(ECosmMapOverlay::ManeuverPreview))
	{
		HoveredManeuverHandle = -1;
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

	UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>();
	const double Now = Time ? Time->GetUniverseTime() : 0.0;
	const double ViewH = MapViewHeightPx();
	const double Fov = Camera ? Camera->FieldOfView : 75.0;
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
		const double CamDist = MapCameraDistanceTo(Camera, ParentMap, OrbitDistanceCm);

		if (Node.bResultBound)
		{
			const int32 Segments = CosmMapOrbit::OrbitSegments(
				Node.ResultElements.SemiMajorAxisM, Node.ResultElements.Eccentricity,
				CamDist, ViewH, Fov, MapScale, 64, 512);
			if (const auto* Shape = OrbitCache->Ellipse(Node.ResultElements, Segments, Parent->GM))
			{
				const auto& Points = Shape->PointsM;
				for (int32 Index = 1; Index < Points.Num(); ++Index)
				{
					DrawMapLine(World, ParentMap + Points[Index - 1] * ToMapCm,
						ParentMap + Points[Index] * ToMapCm, OrbitColor, OrbitWidth);
				}
			}
		}
		else
		{
			TArray<FVector> Points;
			double Ecc = 0.0;
			double VInf = 0.0;
			const double MaxRadiusM = Parent->SOIRadiusM > 0.0
				? Parent->SOIRadiusM : Node.ResultPosRelM.Size() * 5.0;
			const CosmMapOrbit::FApsides Aps = CosmMapOrbit::DescribeApsides(
				Node.ResultElements, Parent->SurfaceRadiusM);
			const double PeriM = Aps.bValid ? Aps.PeriapsisRadiusM
				: FMath::Max(Node.ResultPosRelM.Size() * 0.5, 1.0);
			const int32 Segments = CosmMapOrbit::HyperbolaSegments(
				Aps.bValid ? Node.ResultElements.Eccentricity : 1.5,
				PeriM, MaxRadiusM, CamDist, ViewH, Fov, MapScale, 64, 512);
			if (CosmMapOrbit::SampleHyperbola(
				Node.ResultPosRelM, Node.ResultVelRelM, Parent->GM,
				MaxRadiusM, Segments, Points, Ecc, VInf))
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

		RegisterOrbit(Node.ResultElements, *Parent, Cast<AVessel>(ReturnPawn.Get()), NodeIndex + 1,
			FMath::Max(Now, Node.NodeTimeSec), OrbitColor);
		DrawOrbitDetails(World, Node.ResultElements, Node.bResultBound,
			Node.ResultPosRelM, Node.ResultVelRelM,
			FMath::Max(Now, Node.NodeTimeSec), *Parent, OrbitColor,
			bSelected ? 0.86f : 0.72f, FString::Printf(TEXT("N%d "), NodeIndex + 1));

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

		// The draggable P/N/R gizmo is painted by ACosmSystemMapHUD in screen
		// space so zooming the map never blows up its size or label scale.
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

float ACosm3DMapPawn::GetMapLineThickness() const
{
	// Legacy debug lines used by transfer and target indicators are world-space.
	const double DistanceCm = FMath::Max(OrbitDistanceCm, 1.0);
	return static_cast<float>(FMath::Clamp(DistanceCm * 0.0015, 2.0, 5000.0));
}

void ACosm3DMapPawn::DrawOrbitDetails(
	UWorld* World,
	const FOrbitalElements& Elements,
	bool bBound,
	const FVector& StateRelPosM,
	const FVector& StateRelVelMps,
	double StartTimeSec,
	const FCosmBodyInfo& Parent,
	const FColor& Color,
	float LabelScale,
	const FString& Prefix)
{
	if (!World || Parent.GM <= 0.0)
	{
		return;
	}
	UCosmOrbitSubsystem* Orbit = GetWorld() ? GetWorld()->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmTimeSubsystem* Time = GetWorld() ? GetWorld()->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	ACosmPlayerController* PC = Cast<ACosmPlayerController>(GetController());
	const double Now = Time ? Time->GetUniverseTime() : StartTimeSec;
	const double ToMapCm = MapScale * 100.0;
	const FVector ParentMap = BodyMapPos(Parent);
	const double ViewH = MapViewHeightPx();
	const double Fov = Camera ? Camera->FieldOfView : 75.0;
	const double LabelZ = FMath::Max(OrbitDistanceCm * 0.025, 24.0);
	const FColor CaColor(255, 224, 110);
	const FColor EscapeColor(255, 176, 96);
	auto Label = [&](const FVector& Position, const FString& Text, const FColor& TextColor, float Scale)
	{
		DrawDebugString(World, Position + FVector(0.0, 0.0, LabelZ), Text,
			nullptr, TextColor, MapDrawLifeTime, true, Scale);
	};

	// --- apsides of this orbit (actual or predicted) ---------------------
	const CosmMapOrbit::FApsides Aps = CosmMapOrbit::DescribeApsides(
		Elements, Parent.SurfaceRadiusM);
	if (Aps.bValid)
	{
		const FVector PePos = ParentMap + Aps.PeriapsisDir * (Aps.PeriapsisRadiusM * ToMapCm);
		DrawDebugPoint(World, PePos, 5.0f, Color, false, MapDrawLifeTime, GMapDepth);
		Label(PePos, FString::Printf(TEXT("%sPe %s"), *Prefix, *FormatKm(Aps.PeriapsisAltM)),
			Color, LabelScale);
		if (bBound)
		{
			const FVector ApPos = ParentMap + Aps.ApoapsisDir * (Aps.ApoapsisRadiusM * ToMapCm);
			DrawDebugPoint(World, ApPos, 5.0f, Color, false, MapDrawLifeTime, GMapDepth);
			Label(ApPos, FString::Printf(TEXT("%sAp %s"), *Prefix, *FormatKm(Aps.ApoapsisAltM)),
				Color, LabelScale);
		}
	}

	auto HorizonAgainst = [&](const FOrbitalElements& Other) -> double
	{
		double Horizon = 0.0;
		if (!bBound)
		{
			CosmMapOrbit::FEscapeExitState Exit;
			if (CosmMapOrbit::EscapeToRadius(
				Elements, Parent.GM, Parent.SOIRadiusM, StartTimeSec, Exit) && Exit.bValid)
			{
				Horizon = Exit.ExitTimeSec - StartTimeSec;
			}
		}
		if (Horizon <= 0.0)
		{
			Horizon = CosmMapOrbit::ClosestApproachHorizonSec(
				Elements, Other, Parent.GM, StartTimeSec, 600.0, 30.0 * 86400.0);
		}
		if (bBound && Elements.SemiMajorAxisM > 0.0)
		{
			const double Period = 2.0 * UE_DOUBLE_PI * FMath::Sqrt(
				Elements.SemiMajorAxisM * Elements.SemiMajorAxisM
				* Elements.SemiMajorAxisM / Parent.GM);
			Horizon = FMath::Max(Horizon, FMath::Min(Period * 4.0, 30.0 * 86400.0));
		}
		return FMath::Clamp(Horizon, 300.0, 30.0 * 86400.0);
	};

	auto DrawClosestApproach = [&](const CosmMapOrbit::FClosestApproach& Ca, const TCHAR* Tag,
		const FCosmBodyInfo* TargetBody)
	{
		if (!Ca.bValid)
		{
			return;
		}
		const FVector VPos = ParentMap + Ca.VesselRelM * ToMapCm;
		const FVector TPos = ParentMap + Ca.TargetRelM * ToMapCm;
		DrawDebugPoint(World, VPos, 5.0f, CaColor, false, MapDrawLifeTime, GMapDepth);
		DrawDebugPoint(World, TPos, 5.0f, CaColor, false, MapDrawLifeTime, GMapDepth);
		DrawMapLine(World, VPos, TPos, CaColor, 1.2f, true);
		const FString TargetSuffix = TargetBody
			? FString::Printf(TEXT(" (%s)"), *TargetBody->Name.ToString()) : FString();
		RegisterEvent(VPos, FString::Printf(TEXT("%s %s"), Tag, *FormatKm(Ca.DistanceM)),
			Ca.TimeSec, CaColor, Ca.VesselRelM.Size() - Parent.SurfaceRadiusM);
		Label((VPos + TPos) * 0.5,
			FString::Printf(TEXT("%s%s %s%s  T+%s"), *Prefix, Tag, *FormatKm(Ca.DistanceM),
				*TargetSuffix, *FormatDurationShort(FMath::Max(0.0, Ca.TimeSec - Now))),
			CaColor, LabelScale * 0.90f);
	};

	// --- closest approach to the current navigation target ---------------
	auto RegisterNodes = [&](const FOrbitalElements& Target)
	{
		if (!bBound || PickOrbits.IsEmpty() || !PickOrbits.Last().Source.bCanPlace) { return; }
		CosmKepler::FOrbitalState Other;
		if (!CosmKepler::SolveState(Target, Parent.GM, StartTimeSec, Other)) { return; }
		const FVector Normal = FVector::CrossProduct(StateRelPosM, StateRelVelMps).GetSafeNormal();
		const FVector Ref = FVector::CrossProduct(Other.PosM, Other.VelMps).GetSafeNormal();
		const FVector Line = FVector::CrossProduct(Ref, Normal);
		if (Line.SizeSquared() < 1.e-10) { return; }
		const double Inc = FMath::RadiansToDegrees(FMath::Acos(FVector::DotProduct(Normal, Ref)));
		for (int32 Sign : {-1, 1})
		{
			double Passage = 0;
			CosmKepler::FOrbitalState State;
			if (CosmKepler::NextDirectionTime(Elements, Parent.GM, Line * Sign, StartTimeSec + 5.0, Passage)
				&& CosmKepler::SolveState(Elements, Parent.GM, Passage, State))
			{
				const FVector Point = ParentMap + State.PosM * ToMapCm;
				const TCHAR* Tag = FVector::DotProduct(State.VelMps, Ref) > 0 ? TEXT("AN") : TEXT("DN");
				DrawDebugPoint(World, Point, 5.0f, Color, false, MapDrawLifeTime, GMapDepth);
				RegisterEvent(Point, FString::Printf(TEXT("%s %.2f deg"), Tag, Inc), Passage, Color,
					State.PosM.Size() - Parent.SurfaceRadiusM);
			}
		}
	};
	if (PC && Orbit)
	{
		if (AVessel* TargetVessel = PC->GetNavigationVesselTarget())
		{
			FOrbitalElements TargetElements;
			FCosmBodyHandle TargetParent;
			if (TargetVessel != GetFocusVessel()
				&& TargetVessel->GetOrbitElements(TargetElements, TargetParent)
				&& TargetParent.Handle == Parent.Handle.Handle)
			{
				RegisterNodes(TargetElements);
				CosmMapOrbit::FClosestApproach Ca;
				if (OrbitCache->ClosestApproach(
					Elements, TargetElements, Parent.GM, StartTimeSec,
					HorizonAgainst(TargetElements), 160, Ca))
				{
					DrawClosestApproach(Ca, TEXT("TCA"), nullptr);
				}
			}
		}
		else if (const FCosmBodyHandle TargetHandle = PC->GetNavigationTarget(); TargetHandle.IsValid())
		{
			if (const FCosmBodyInfo* TargetBody = FindBody(TargetHandle))
			{
				if (TargetBody->Handle.Handle != Parent.Handle.Handle
					&& TargetBody->ParentHandle.Handle == Parent.Handle.Handle)
				{
					FOrbitalElements TargetElements;
					if (Orbit->GetBodyElements(TargetHandle, TargetElements))
					{
						RegisterNodes(TargetElements);
						CosmMapOrbit::FClosestApproach Ca;
						if (OrbitCache->ClosestApproach(
							Elements, TargetElements, Parent.GM, StartTimeSec,
							HorizonAgainst(TargetElements), 160, Ca))
						{
							DrawClosestApproach(Ca, TEXT("CA"), TargetBody);
						}
					}
				}
			}
		}
	}

	// --- escape: draw the concrete orbit after leaving this SOI ----------
	if (!bBound && Parent.ParentHandle.IsValid() && Orbit)
	{
		CosmMapOrbit::FEscapeExitState Exit;
		if (CosmMapOrbit::EscapeToRadius(
			Elements, Parent.GM, Parent.SOIRadiusM, StartTimeSec, Exit) && Exit.bValid)
		{
			FCosmBodyInfo ParentAtExit, GrandAtExit;
			if (Orbit->GetBodyInfoAtTime(Parent.Handle, Exit.ExitTimeSec, ParentAtExit)
				&& Orbit->GetBodyInfoAtTime(Parent.ParentHandle, Exit.ExitTimeSec, GrandAtExit)
				&& GrandAtExit.GM > 0.0)
			{
				const FVector NewRelPos = (ParentAtExit.UniPosM + Exit.RelPosM) - GrandAtExit.UniPosM;
				const FVector NewRelVel = (ParentAtExit.UniVelMps + Exit.RelVelMps) - GrandAtExit.UniVelMps;
				FOrbitalElements NewElements;
				if (CosmKepler::StateToElements(
					NewRelPos, NewRelVel, GrandAtExit.GM, Exit.ExitTimeSec, NewElements))
				{
					const FCosmBodyInfo* Grand = FindBody(Parent.ParentHandle);
					const FVector GrandMap = Grand ? BodyMapPos(*Grand) : ParentMap;
					const FString GrandName = Grand ? Grand->Name.ToString() : TEXT("parent");
					const FVector ExitMap = ParentMap + Exit.RelPosM * ToMapCm;
					DrawDebugPoint(World, ExitMap, 5.0f, EscapeColor, false, MapDrawLifeTime, GMapDepth);
					RegisterEvent(ExitMap, TEXT("SOI EXIT"), Exit.ExitTimeSec, EscapeColor,
						Exit.RelPosM.Size() - Parent.SurfaceRadiusM, 5.0);
					Label(ExitMap, FString::Printf(TEXT("%sSOI EXIT -> %s  T+%s"), *Prefix, *GrandName,
						*FormatDurationShort(FMath::Max(0.0, Exit.ExitTimeSec - Now))),
						EscapeColor, LabelScale * 0.88f);

					const bool bNewBound = NewElements.SemiMajorAxisM > 0.0
						&& NewElements.Eccentricity < 1.0;
					const double GrandCamDist = MapCameraDistanceTo(Camera, GrandMap, OrbitDistanceCm);
					const double GrandRadiusM = Grand ? Grand->SurfaceRadiusM : GrandAtExit.SurfaceRadiusM;
					const FColor NewColor = bNewBound ? Color : EscapeColor;
					if (bNewBound)
					{
						const int32 Segments = CosmMapOrbit::OrbitSegments(
							NewElements.SemiMajorAxisM, NewElements.Eccentricity,
							GrandCamDist, ViewH, Fov, MapScale, 64, 512);
						if (const auto* Shape = OrbitCache->Ellipse(NewElements, Segments))
						{
							const auto& Points = Shape->PointsM;
							for (int32 Index = 1; Index < Points.Num(); ++Index)
							{
								DrawMapLine(World,
									GrandMap + Points[Index - 1] * ToMapCm,
									GrandMap + Points[Index] * ToMapCm,
									NewColor, 1.8f);
							}
						}
						const CosmMapOrbit::FApsides NewAps = CosmMapOrbit::DescribeApsides(
							NewElements, GrandRadiusM);
						if (NewAps.bValid)
						{
							const FVector PePos = GrandMap + NewAps.PeriapsisDir * (NewAps.PeriapsisRadiusM * ToMapCm);
							const FVector ApPos = GrandMap + NewAps.ApoapsisDir * (NewAps.ApoapsisRadiusM * ToMapCm);
							DrawDebugPoint(World, PePos, 5.0f, NewColor, false, MapDrawLifeTime, GMapDepth);
							DrawDebugPoint(World, ApPos, 5.0f, NewColor, false, MapDrawLifeTime, GMapDepth);
							Label(PePos, FString::Printf(TEXT("%s%s Pe %s"), *Prefix, *GrandName,
								*FormatKm(NewAps.PeriapsisAltM)), NewColor, LabelScale * 0.85f);
							Label(ApPos, FString::Printf(TEXT("%s%s Ap %s"), *Prefix, *GrandName,
								*FormatKm(NewAps.ApoapsisAltM)), NewColor, LabelScale * 0.85f);
						}
					}
					else
					{
						const double MaxR = GrandAtExit.SOIRadiusM > 0.0
							? GrandAtExit.SOIRadiusM : NewRelPos.Size() * 5.0;
						const CosmMapOrbit::FApsides NewAps = CosmMapOrbit::DescribeApsides(
							NewElements, GrandRadiusM);
						const double PeriM = NewAps.bValid ? NewAps.PeriapsisRadiusM
							: FMath::Max(GrandRadiusM, 1.0);
						const int32 Segments = CosmMapOrbit::HyperbolaSegments(
							NewElements.Eccentricity, PeriM, MaxR,
							GrandCamDist, ViewH, Fov, MapScale, 64, 512);
						TArray<FVector> Points;
						double Ecc = 0.0, VInf = 0.0;
						if (CosmMapOrbit::SampleHyperbola(
							NewRelPos, NewRelVel, GrandAtExit.GM, MaxR, Segments,
							Points, Ecc, VInf))
						{
							for (int32 Index = 1; Index < Points.Num(); ++Index)
							{
								DrawMapLine(World,
									GrandMap + Points[Index - 1] * ToMapCm,
									GrandMap + Points[Index] * ToMapCm,
									NewColor, 1.8f);
							}
						}
						if (NewAps.bValid)
						{
							const FVector PePos = GrandMap + NewAps.PeriapsisDir * (NewAps.PeriapsisRadiusM * ToMapCm);
							DrawDebugPoint(World, PePos, 5.0f, NewColor, false, MapDrawLifeTime, GMapDepth);
							Label(PePos, FString::Printf(TEXT("%s%s ESCAPE Pe %s"), *Prefix, *GrandName,
								*FormatKm(NewAps.PeriapsisAltM)), NewColor, LabelScale * 0.85f);
						}
					}

					// Target closest approach on the post-escape orbit.
					if (PC)
					{
						FCosmBodyHandle TargetHandle = PC->GetNavigationTarget();
						if (!TargetHandle.IsValid() && PC->GetNavigationVesselTarget())
						{
							TargetHandle = PC->GetNavigationVesselTarget()->GetVelocityReferenceBody();
						}
						if (const FCosmBodyInfo* TargetBody = FindBody(TargetHandle))
						{
							if (TargetBody->Handle.Handle != GrandAtExit.Handle.Handle
								&& TargetBody->Handle.Handle != Parent.Handle.Handle
								&& TargetBody->ParentHandle.Handle == GrandAtExit.Handle.Handle)
							{
								FOrbitalElements TargetElements;
								if (Orbit->GetBodyElements(TargetHandle, TargetElements))
								{
									CosmMapOrbit::FClosestApproach Ca;
									const double TargetPeriod = TargetElements.SemiMajorAxisM > 0.0
										? 2.0 * UE_DOUBLE_PI * FMath::Sqrt(
											TargetElements.SemiMajorAxisM * TargetElements.SemiMajorAxisM
											* TargetElements.SemiMajorAxisM / GrandAtExit.GM)
										: 86400.0;
									const double Horizon = CosmMapOrbit::ClosestApproachHorizonSec(
										NewElements, TargetElements, GrandAtExit.GM,
										Exit.ExitTimeSec, 600.0, FMath::Max(TargetPeriod * 2.0, 30.0 * 86400.0));
									if (OrbitCache->ClosestApproach(
										NewElements, TargetElements, GrandAtExit.GM,
										Exit.ExitTimeSec, FMath::Clamp(Horizon, 600.0, 60.0 * 86400.0),
										160, Ca))
									{
										const FVector VPos = GrandMap + Ca.VesselRelM * ToMapCm;
										const FVector TPos = GrandMap + Ca.TargetRelM * ToMapCm;
										DrawDebugPoint(World, VPos, 5.0f, CaColor, false, MapDrawLifeTime, GMapDepth);
										DrawDebugPoint(World, TPos, 5.0f, CaColor, false, MapDrawLifeTime, GMapDepth);
										DrawMapLine(World, VPos, TPos, CaColor, 1.2f, true);
										Label((VPos + TPos) * 0.5,
											FString::Printf(TEXT("%sCA %s (%s)  T+%s"), *Prefix,
												*FormatKm(Ca.DistanceM), *TargetBody->Name.ToString(),
												*FormatDurationShort(FMath::Max(0.0, Ca.TimeSec - Now))),
											CaColor, LabelScale * 0.90f);
									}
								}
							}
						}
					}
				}
			}
		}
	}

	// --- encounters with bodies orbiting the same central parent ----------
	if (Orbit && Parent.GM > 0.0)
	{
		for (const FCosmBodyInfo& Body : Bodies)
		{
			if (Body.Handle.Handle == Parent.Handle.Handle
				|| Body.ParentHandle.Handle != Parent.Handle.Handle
				|| Body.GM <= 0.0 || Body.SOIRadiusM <= 0.0)
			{
				continue;
			}
			FOrbitalElements BodyElements;
			if (!Orbit->GetBodyElements(Body.Handle, BodyElements))
			{
				continue;
			}
			CosmMapOrbit::FEncounter Encounter;
			if (!OrbitCache->EncounterWithBody(
				Elements, BodyElements, Parent.GM, StartTimeSec,
				HorizonAgainst(BodyElements), Body.GM,
				Body.SurfaceRadiusM, Body.SOIRadiusM, 128, Encounter))
			{
				continue;
			}
			const FColor EncounterColor = Encounter.bImpact ? FColor(255, 90, 80)
				: (Encounter.bCapture ? FColor(120, 255, 170) : FColor(255, 170, 80));
			const FVector BodyMap = ParentMap + Encounter.TargetRelM * ToMapCm;
			const FVector VesselMap = ParentMap + Encounter.VesselRelM * ToMapCm;
			DrawDebugPoint(World, VesselMap, 5.0f, EncounterColor, false, MapDrawLifeTime, GMapDepth);
			DrawDebugPoint(World, BodyMap, 5.0f, EncounterColor, false, MapDrawLifeTime, GMapDepth);
			DrawMapLine(World, VesselMap, BodyMap, EncounterColor, 1.3f, true);
			const TCHAR* EncounterKind = Encounter.bImpact ? TEXT("IMPACT")
				: (Encounter.bCapture ? TEXT("CAPTURE") : TEXT("FLYBY"));
			// Closest approach is inside the SOI. Bracket its inbound boundary
			// separately, walking backwards from the encounter before bisecting.
			if (!PickOrbits.IsEmpty() && PickOrbits.Last().Source.Stage >= 0)
			{
				auto Outside = [&](double At, CosmKepler::FOrbitalState& Ship, bool& bOutside)
				{
					CosmKepler::FOrbitalState Moon;
					if (!CosmKepler::SolveState(Elements, Parent.GM, At, Ship)
						|| !CosmKepler::SolveState(BodyElements, Parent.GM, At, Moon)) { return false; }
					bOutside = (Ship.PosM - Moon.PosM).Size() > Body.SOIRadiusM;
					return true;
				};
				CosmKepler::FOrbitalState Ship;
				bool bOutside = false;
				double Inside = Encounter.TimeSec;
				for (double Step = 1.0; Inside > StartTimeSec && Step < 1.e10; Step *= 2.0)
				{
					double Before = FMath::Max(StartTimeSec, Inside - Step);
					if (!Outside(Before, Ship, bOutside)) { break; }
					if (!bOutside) { Inside = Before; continue; }
					for (int32 I = 0; I < 48 && Inside - Before > 0.01; ++I)
					{
						const double Mid = (Inside + Before) * 0.5;
						if (!Outside(Mid, Ship, bOutside)) { break; }
						if (bOutside) { Before = Mid; } else { Inside = Mid; }
					}
					if (Inside - Before <= 0.01 && Outside(Before, Ship, bOutside))
					{
						const FVector Entry = ParentMap + Ship.PosM * ToMapCm;
						DrawDebugPoint(World, Entry, 5.0f, EncounterColor, false, MapDrawLifeTime, GMapDepth);
						RegisterEvent(Entry, FString::Printf(TEXT("SOI IN %s"), *Body.Name.ToString()), Before,
							EncounterColor, Ship.PosM.Size() - Parent.SurfaceRadiusM, 5.0);
					}
					break;
				}
			}
			RegisterEvent(VesselMap, FString::Printf(TEXT("%s %s"), EncounterKind, *Body.Name.ToString()),
				Encounter.TimeSec, EncounterColor, Encounter.VesselRelM.Size() - Parent.SurfaceRadiusM, Encounter.bImpact ? 60.0 : 0.0);
			Label(BodyMap + FVector(0.0, 0.0, LabelZ * 0.8),
				FString::Printf(TEXT("%s%s %s  Pe %s  T+%s"), *Prefix, EncounterKind,
					*Body.Name.ToString(), *FormatKm(Encounter.PeriapsisAltM),
					*FormatDurationShort(FMath::Max(0.0, Encounter.TimeSec - Now))),
				EncounterColor, LabelScale * 0.95f);

			// Draw the body-relative flyby / capture conic around the body.
			const double RelCamDist = MapCameraDistanceTo(Camera, BodyMap, OrbitDistanceCm);
			if (Encounter.bCapture)
			{
				const double A = Encounter.RelativeElements.SemiMajorAxisM;
				if (A > 0.0)
				{
					const int32 Segments = CosmMapOrbit::OrbitSegments(
						A, Encounter.Eccentricity, RelCamDist, ViewH, Fov, MapScale, 32, 256);
					if (const auto* Shape = OrbitCache->Ellipse(Encounter.RelativeElements, Segments))
					{
						const auto& RelPoints = Shape->PointsM;
						for (int32 Index = 1; Index < RelPoints.Num(); ++Index)
						{
							DrawMapLine(World,
								BodyMap + RelPoints[Index - 1] * ToMapCm,
								BodyMap + RelPoints[Index] * ToMapCm,
								EncounterColor, 1.6f);
						}
					}
				}
			}
			else
			{
				const double MaxR = FMath::Max(Body.SOIRadiusM, Body.SurfaceRadiusM * 2.0);
				const CosmMapOrbit::FApsides RelAps = CosmMapOrbit::DescribeApsides(
					Encounter.RelativeElements, Body.SurfaceRadiusM);
				const double PeriM = RelAps.bValid ? RelAps.PeriapsisRadiusM
					: FMath::Max(Body.SurfaceRadiusM, 1.0);
				const int32 Segments = CosmMapOrbit::HyperbolaSegments(
					Encounter.Eccentricity, PeriM, MaxR, RelCamDist, ViewH, Fov, MapScale, 32, 256);
				TArray<FVector> RelPoints;
				double Ecc = 0.0, VInf = 0.0;
				if (CosmMapOrbit::SampleHyperbola(
					Encounter.RelPosM, Encounter.RelVelMps, Body.GM, MaxR, Segments,
					RelPoints, Ecc, VInf))
				{
					for (int32 Index = 1; Index < RelPoints.Num(); ++Index)
					{
						DrawMapLine(World,
							BodyMap + RelPoints[Index - 1] * ToMapCm,
							BodyMap + RelPoints[Index] * ToMapCm,
							EncounterColor, 1.6f);
					}
				}
			}
			const CosmMapOrbit::FApsides RelAps = CosmMapOrbit::DescribeApsides(
				Encounter.RelativeElements, Body.SurfaceRadiusM);
			if (RelAps.bValid)
			{
				const FVector PePos = BodyMap + RelAps.PeriapsisDir * (RelAps.PeriapsisRadiusM * ToMapCm);
				DrawDebugPoint(World, PePos, 5.0f, EncounterColor, false, MapDrawLifeTime, GMapDepth);
				Label(PePos, FString::Printf(TEXT("%s%s Pe %s"), *Prefix, *Body.Name.ToString(),
					*FormatKm(RelAps.PeriapsisAltM)), EncounterColor, LabelScale * 0.82f);
			}
		}
	}
}

void ACosm3DMapPawn::DrawVesselOrbits()
{
	UWorld* World = GetWorld();
	const auto* Swarm = World->GetSubsystem<UCosmVesselSimulationSubsystem>();
	ACosmPlayerController* MapPC = Cast<ACosmPlayerController>(GetController());
	if (!MapPC || !MapPC->GetMapOverlayFlag(ECosmMapOverlay::VesselOrbits))
	{
		return;
	}
	const double ToMapCm = MapScale * 100.0;
	TArray<FVector> Points;

	auto AppendOrbit = [&](TConstArrayView<FVector> OrbitPoints, const FCosmBodyInfo& Parent,
		FColor Color, bool bSelected)
	{
		const FVector ParentOffset = (Parent.UniPosM - RootBodyUniM) * ToMapCm;
		for (int32 Index = 1; Index < OrbitPoints.Num(); ++Index)
		{
			LiveOrbitLines->AppendLine({ParentOffset + OrbitPoints[Index - 1] * ToMapCm,
				ParentOffset + OrbitPoints[Index] * ToMapCm, Color, bSelected ? SelectedOrbitWidthPx : 0.0f});
		}
	};

	UCosmTimeSubsystem* OrbitTime = World->GetSubsystem<UCosmTimeSubsystem>();
	const double OrbitNow = OrbitTime ? OrbitTime->GetUniverseTime() : 0.0;
	AVessel* SelectedSwarmActor = nullptr;
	if (const FCosmVesselRecord* Record = Swarm ? Swarm->FindRecord(SelectedSwarmId) : nullptr)
	{
		SelectedSwarmActor = Record->ActiveActor.Get();
		if (!SelectedSwarmActor)
		{
			if (const FCosmBodyInfo* Parent = FindBody(Record->Body))
			{
				const FOrbitalElements& Elements = Record->Elements;
				const bool bBound = Elements.SemiMajorAxisM > 0.0
					&& Elements.Eccentricity < 1.0;
				const FVector ParentMap = BodyMapPos(*Parent);
				const double CamDist = MapCameraDistanceTo(Camera, ParentMap, OrbitDistanceCm);
				const double ViewH = MapViewHeightPx();
				const double Fov = Camera ? Camera->FieldOfView : 75.0;
				CosmKepler::FOrbitalState State;
				const bool bHaveState = CosmKepler::SolveState(
					Elements, Parent->GM, OrbitNow, State);
				if (bBound)
				{
					const int32 Segments = CosmMapOrbit::OrbitSegments(
						Elements.SemiMajorAxisM, Elements.Eccentricity,
						CamDist, ViewH, Fov, MapScale, 64, 512);
					if (const auto* Shape = OrbitCache->Ellipse(Elements, Segments))
					{
						AppendOrbit(Shape->PointsM, *Parent, SelectedSatelliteOrbit, true);
						if (bHaveState)
						{
							RegisterOrbit(Elements, *Parent, nullptr, INDEX_NONE, OrbitNow, SelectedSatelliteOrbit);
							DrawOrbitDetails(World, Elements, true,
								State.PosM, State.VelMps, OrbitNow, *Parent,
								SelectedSatelliteOrbit, 0.86f, FString());
						}
					}
				}
				else if (bHaveState)
				{
					const double MaxRadiusM = Parent->SOIRadiusM > 0.0
						? Parent->SOIRadiusM : State.PosM.Size() * 5.0;
					const CosmMapOrbit::FApsides Aps = CosmMapOrbit::DescribeApsides(
						Elements, Parent->SurfaceRadiusM);
					const double PeriM = Aps.bValid ? Aps.PeriapsisRadiusM
						: FMath::Max(State.PosM.Size() * 0.5, 1.0);
					const int32 Segments = CosmMapOrbit::HyperbolaSegments(
						Elements.Eccentricity, PeriM, MaxRadiusM,
						CamDist, ViewH, Fov, MapScale, 64, 512);
					double Ecc = 0.0, VInf = 0.0;
					if (CosmMapOrbit::SampleHyperbola(
						State.PosM, State.VelMps, Parent->GM, MaxRadiusM,
						Segments, Points, Ecc, VInf))
					{
						AppendOrbit(Points, *Parent, SelectedSatelliteOrbit, true);
						RegisterOrbit(Elements, *Parent, nullptr, INDEX_NONE, OrbitNow, SelectedSatelliteOrbit);
						DrawOrbitDetails(World, Elements, false,
							State.PosM, State.VelMps, OrbitNow, *Parent,
							SelectedSatelliteOrbit, 0.86f, FString());
					}
				}
			}
		}
	}

	UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>();
	const double Now = Time ? Time->GetUniverseTime() : 0.0;
	const double ViewH = MapViewHeightPx();
	const double Fov = Camera ? Camera->FieldOfView : 75.0;
	for (TActorIterator<AVessel> It(World); It; ++It)
	{
		AVessel& Vessel = **It;
		const bool bSelected = &Vessel == SelectedSwarmActor || IsVesselOrbitSelected(Vessel);
		FOrbitalElements Elements;
		FCosmBodyHandle ParentHandle;
		bool bHaveElements = Vessel.GetOrbitElements(Elements, ParentHandle);
		if (!bHaveElements)
		{
			ParentHandle = Vessel.GetVelocityReferenceBody();
		}
		const FCosmBodyInfo* Parent = FindBody(ParentHandle);
		if (!Parent || Parent->GM <= 0.0)
		{
			continue;
		}
		FVector RelPosM, RelVelMps;
		if (!Vessel.GetBodyRelativeState(ParentHandle, RelPosM, RelVelMps))
		{
			if (!bHaveElements)
			{
				continue;
			}
			CosmKepler::FOrbitalState State;
			if (!CosmKepler::SolveState(Elements, Parent->GM, Now, State))
			{
				continue;
			}
			RelPosM = State.PosM;
			RelVelMps = State.VelMps;
		}
		if (!bHaveElements)
		{
			bHaveElements = CosmKepler::StateToElements(
				RelPosM, RelVelMps, Parent->GM, Now, Elements);
			if (!bHaveElements)
			{
				continue;
			}
		}
		const bool bBound = Elements.SemiMajorAxisM > 0.0
			&& Elements.Eccentricity < 1.0;
		const FVector ParentMap = BodyMapPos(*Parent);
		const double CamDist = MapCameraDistanceTo(Camera, ParentMap, OrbitDistanceCm);
		const FCosmMapOrbitCache::FOutline* Shape = nullptr;
		if (bBound)
		{
			const int32 Segments = CosmMapOrbit::OrbitSegments(
				Elements.SemiMajorAxisM, Elements.Eccentricity,
				CamDist, ViewH, Fov, MapScale,
				48, bSelected ? 512 : 160);
			Shape = OrbitCache->Ellipse(Elements, Segments);
			if (!Shape) { continue; }
		}
		else
		{
			const double MaxR = Parent->SOIRadiusM > 0.0
				? Parent->SOIRadiusM : RelPosM.Size() * 5.0;
			const CosmMapOrbit::FApsides Aps = CosmMapOrbit::DescribeApsides(
				Elements, Parent->SurfaceRadiusM);
			const double PeriM = Aps.bValid ? Aps.PeriapsisRadiusM
				: FMath::Max(RelPosM.Size() * 0.5, 1.0);
			const int32 Segments = CosmMapOrbit::HyperbolaSegments(
				Elements.Eccentricity, PeriM, MaxR,
				CamDist, ViewH, Fov, MapScale,
				48, bSelected ? 512 : 160);
			double Eccentricity = 0.0, VInfMps = 0.0;
			if (!CosmMapOrbit::SampleHyperbola(
				RelPosM, RelVelMps, Parent->GM, MaxR, Segments,
				Points, Eccentricity, VInfMps))
			{
				continue;
			}
		}
		const FColor Color = &Vessel == SelectedSwarmActor ? SelectedSatelliteOrbit
			: (bSelected ? SelectedVesselOrbit : BackgroundVesselOrbit);
		AppendOrbit(Shape ? Shape->PointsM : Points, *Parent, Color, bSelected);
		RegisterOrbit(Elements, *Parent, &Vessel, &Vessel == ReturnPawn.Get() ? 0 : INDEX_NONE, Now, Color);

		if (bSelected)
		{
			DrawOrbitDetails(World, Elements, bBound, RelPosM, RelVelMps,
				Now, *Parent, Color, 0.9f, FString());
		}
	}
}

void ACosm3DMapPawn::DrawVizOverlays()
{
	UWorld* World = GetWorld();
	ACosmPlayerController* PC = Cast<ACosmPlayerController>(GetController());
	UCosmTelemetrySubsystem* Telemetry = World ? World->GetSubsystem<UCosmTelemetrySubsystem>() : nullptr;
	if (!World || !PC || !Telemetry)
	{
		return;
	}
	const FCosmMapOverlayFlags Flags = PC->GetMapOverlayFlags();
	AVessel* Ship = PC->GetVizVessel();
	if (!Ship)
	{
		return;
	}
	const FCosmBodyInfo* Parent = FindBody(Ship->GetVelocityReferenceBody());
	if (!Parent)
	{
		return;
	}
	const FCosmVisualizationSnapshot& Snap = Telemetry->GetSnapshot(*PC);
	const double ToMapCm = MapScale * 100.0;
	const FVector ParentMap = BodyMapPos(*Parent);

	// Time cursor marker is always shown when the cursor is parked off "now"
	// (independent of the optional overlay layers below).
	if (Snap.Orbit.bHasCursorPos)
	{
		const FVector CursorMap = ParentMap + Snap.Orbit.CursorPosRelM * ToMapCm;
		DrawDebugSphere(World, CursorMap, GetMapPointSize() * 1.4f, 12, FColor(255, 224, 96), false, MapDrawLifeTime, GMapDepth, GetMapLineThickness());
		DrawDebugString(World, CursorMap + FVector(0.0, 0.0, 280.0),
			FString::Printf(TEXT("TIME CURSOR T%+.1fs  ALT %s"), Snap.CursorRelSec,
				*CosmDisplayUnits::FormatLength(Snap.Series.CursorAltitudeM, Snap.DisplayUnits, 1)),
			nullptr, FColor(255, 232, 140), MapDrawLifeTime, true, 0.72f);
	}
	if (!Flags.bTrail && !Flags.bGroundTrack && !Flags.bSoiRings && !Flags.bTargetVectors && !Flags.bDockPorts)
	{
		return;
	}

	if (Flags.bTrail && Snap.Orbit.TrackPointsRelM.Num() > 1)
	{
		for (int32 I = 1; I < Snap.Orbit.TrackPointsRelM.Num(); ++I)
		{
			DrawMapLine(World, ParentMap + Snap.Orbit.TrackPointsRelM[I - 1] * ToMapCm,
				ParentMap + Snap.Orbit.TrackPointsRelM[I] * ToMapCm, FColor(255, 200, 90), 1.8f);
		}
	}
	if (Flags.bGroundTrack && Snap.Orbit.GroundPointsRelM.Num() > 1)
	{
		for (int32 I = 1; I < Snap.Orbit.GroundPointsRelM.Num(); ++I)
		{
			DrawMapLine(World, ParentMap + Snap.Orbit.GroundPointsRelM[I - 1] * ToMapCm,
				ParentMap + Snap.Orbit.GroundPointsRelM[I] * ToMapCm, FColor(90, 230, 200), 1.8f, true);
		}
	}
	if (Flags.bSoiRings)
	{
		auto DrawSoiRing = [&](const FCosmBodyInfo& Body)
		{
			if (Body.SOIRadiusM <= 0.0)
			{
				return;
			}
			const double RingCm = Body.SOIRadiusM * ToMapCm;
			if (RingCm < 10.0 || RingCm > MaxDistanceCm * 6.0)
			{
				return;
			}
			const FVector Center = BodyMapPos(Body);
			const int32 Segments = 64;
			FVector Prev = Center + FVector(RingCm, 0.0, 0.0);
			for (int32 I = 1; I <= Segments; ++I)
			{
				const double A = TwoPi * I / Segments;
				const FVector P = Center + FVector(FMath::Cos(A) * RingCm, FMath::Sin(A) * RingCm, 0.0);
				DrawMapLine(World, Prev, P, FColor(255, 196, 84), 1.2f, true);
				Prev = P;
			}
		};
		DrawSoiRing(*Parent);
		const FCosmBodyHandle NavTarget = PC->GetNavigationTarget();
		if (NavTarget.IsValid() && NavTarget.Handle != Parent->Handle.Handle)
		{
			if (const FCosmBodyInfo* Target = FindBody(NavTarget))
			{
				DrawSoiRing(*Target);
			}
		}
	}
	if (Flags.bTargetVectors && Snap.Rendezvous.bHasTarget)
	{
		FVector ShipRel, ShipVel;
		if (Ship->GetBodyRelativeState(Parent->Handle, ShipRel, ShipVel))
		{
			const FVector ShipMap = ParentMap + ShipRel * ToMapCm;
			const FVector TargetMap = ParentMap + Snap.Rendezvous.TargetRelM * ToMapCm;
			DrawMapLine(World, ShipMap, TargetMap, FColor(255, 228, 110), 1.8f, true);
			DrawDebugSphere(World, TargetMap, GetMapPointSize() * 1.5f, 12, FColor(255, 90, 80), false, MapDrawLifeTime, GMapDepth, GetMapLineThickness());
			DrawDebugString(World, TargetMap + FVector(0.0, 0.0, 320.0),
				FString::Printf(TEXT("TARGET %s  %.2f km"), *Snap.Rendezvous.TargetName, Snap.Rendezvous.RangeM / 1000.0),
				nullptr, FColor(255, 140, 120), MapDrawLifeTime, true, 0.80f);
			if (Snap.Rendezvous.bHasTca)
			{
				const FVector TcaV = ParentMap + Snap.Rendezvous.TcaVesselRelM * ToMapCm;
				const FVector TcaT = ParentMap + Snap.Rendezvous.TcaTargetRelM * ToMapCm;
				DrawMapLine(World, TcaV, TcaT, FColor(255, 150, 70), 1.4f, true);
				DrawDebugSphere(World, TcaV, GetMapPointSize() * 1.2f, 10, FColor(255, 150, 70), false, MapDrawLifeTime, GMapDepth, GetMapLineThickness());
				DrawDebugString(World, TcaV + FVector(0.0, 0.0, 300.0),
					FString::Printf(TEXT("TCA %s  MISS %.3f km"), *FormatDurationShort(Snap.Rendezvous.TcaSec), Snap.Rendezvous.TcaMinRangeM / 1000.0),
					nullptr, FColor(255, 170, 90), MapDrawLifeTime, true, 0.76f);
			}
		}
	}
	if (Flags.bDockPorts)
	{
		auto DrawPorts = [&](AVessel* Vessel, const FColor& Color, const FString& Label)
		{
			if (!IsValid(Vessel))
			{
				return;
			}
			FVector VRel, VVel;
			if (!Vessel->GetBodyRelativeState(Parent->Handle, VRel, VVel))
			{
				return;
			}
			TArray<FCosmDockingPort> Ports;
			Vessel->GetDockingPorts(Ports);
			const FQuat Q = Vessel->GetActorQuat();
			const double NormalLenCm = FMath::Max(OrbitDistanceCm * 0.06, GetMapPointSize() * 6.0);
			for (const FCosmDockingPort& Port : Ports)
			{
				const FVector PosMap = ParentMap + (VRel + Q.RotateVector(Port.PositionLocalM)) * ToMapCm;
				const FVector NormalMap = Q.RotateVector(Port.NormalLocal).GetSafeNormal();
				DrawDebugSphere(World, PosMap, GetMapPointSize() * 1.1f, 10, Color, false, MapDrawLifeTime, GMapDepth, GetMapLineThickness());
				DrawMapLine(World, PosMap, PosMap + NormalMap * NormalLenCm, Color, 1.6f, true);
				DrawDebugString(World, PosMap + FVector(0.0, 0.0, 180.0),
					FString::Printf(TEXT("%s PORT %s"), *Label, *Port.Size.ToString()), nullptr, Color, MapDrawLifeTime, true, 0.68f);
			}
		};
		DrawPorts(Ship, FColor(255, 210, 90), TEXT("SHIP"));
		DrawPorts(Snap.Rendezvous.TargetVessel.Get(), FColor(255, 110, 100), TEXT("TARGET"));
	}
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

		UWorld* World = GetWorld();
		ACosmPlanetActor* Planet = World
			? UCosmPlanetSceneSubsystem::FindPlanet(World, Body.Handle) : nullptr;
		const bool bDetailed = Planet && Planet->GetPlanetDefinition()
			&& Planet->FarShell && Planet->FarShell->GetMaterial(0) != nullptr;
		if (bDetailed)
		{
			if (!MapPreviewPlanets.Contains(Planet))
			{
				MapPreviewPlanets.Add(Planet);
			}
			const double PlanetRadiusM = FMath::Max(Planet->GetRadiusMeters(), 1.0);
			const double PreviewScale = RadiusCm / (PlanetRadiusM * 100.0);
			Planet->SetMapPreview(true, BodyMapPos(Body), PreviewScale);
			if (Comp)
			{
				Comp->SetVisibility(false, true);
			}
			continue;
		}

		if (!Comp)
		{
			continue;
		}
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

void ACosm3DMapPawn::UpdatePlanetPreviews()
{
	// Kept as a separate hook for callers that only need the shell preview;
	// UpdateBodySpheres toggles planets per body because the fallback sphere and
	// detailed shell are mutually exclusive.
}

void ACosm3DMapPawn::RestorePlanetPreviews()
{
	for (const TWeakObjectPtr<ACosmPlanetActor>& Weak : MapPreviewPlanets)
	{
		if (ACosmPlanetActor* Planet = Weak.Get())
		{
			Planet->SetMapPreview(false, FVector::ZeroVector, 1.0);
		}
	}
	MapPreviewPlanets.Reset();
}

void ACosm3DMapPawn::DrawSwarmOrbits()
{
	const auto* Swarm = GetWorld()->GetSubsystem<UCosmVesselSimulationSubsystem>();
	const double ToMapCm = MapScale * 100.0;
	const int32 ZoomTier = FMath::RoundToInt(FMath::Log2(FMath::Max(OrbitDistanceCm, 1.0)));
	if (Swarm && bShowAllSwarmOrbits && (LastSwarmOrbitRevision != Swarm->GetOrbitRevision()
		|| LastSwarmOrbitZoomTier != ZoomTier || LastSwarmOrbitScale != ToMapCm))
	{
		LastSwarmOrbitRevision = Swarm->GetOrbitRevision();
		LastSwarmOrbitZoomTier = ZoomTier;
		LastSwarmOrbitScale = ToMapCm;
		TMap<int32, TArray<FCosmMapLine>> Builds;
		TArray<FVector, TInlineAllocator<97>> Points;
		for (const FCosmVesselRecord& Record : Swarm->GetRecords())
		{
			const FCosmBodyInfo* Parent = FindBody(Record.Body);
			if (!Parent || Record.IsActive())
			{
				continue;
			}
			const int32 Segments = SwarmOrbitSegments(Record.Elements, *Parent, ToMapCm, OrbitDistanceCm);
			Points.SetNumUninitialized(Segments + 1);
			if (!SampleSwarmOutline(Record.Elements, Parent->GM, Points))
			{
				continue;
			}
			TArray<FCosmMapLine>& Lines = Builds.FindOrAdd(Record.Body.Handle);
			for (int32 Index = 1; Index < Points.Num(); ++Index)
			{
				Lines.Add({Points[Index - 1] * ToMapCm, Points[Index] * ToMapCm,
					BackgroundVesselOrbit});
			}
		}

		for (auto It = SwarmBodyOrbitLines.CreateIterator(); It; ++It)
		{
			if (!Builds.Contains(It.Key()))
			{
				It.Value()->DestroyComponent();
				It.RemoveCurrent();
			}
		}
		for (auto& Entry : Builds)
		{
			TObjectPtr<UCosmMapLineComponent>& Layer = SwarmBodyOrbitLines.FindOrAdd(Entry.Key);
			if (!Layer)
			{
				Layer = NewObject<UCosmMapLineComponent>(this);
				Layer->SetupAttachment(SceneRoot);
				AddInstanceComponent(Layer);
				Layer->RegisterComponent();
			}
			Layer->SetUniformThinLines(MoveTemp(Entry.Value), BackgroundVesselOrbit);
		}
	}

	for (const auto& Entry : SwarmBodyOrbitLines)
	{
		const FCosmBodyInfo* Parent = FindBody(FCosmBodyHandle{Entry.Key});
		const bool bVisible = Swarm && bShowAllSwarmOrbits && Parent;
		Entry.Value->SetVisibility(bVisible);
		if (bVisible)
		{
			Entry.Value->SetWorldLocation(BodyMapPos(*Parent));
		}
	}
}

void ACosm3DMapPawn::DrawSignalLinks()
{
	auto* Signal = GetWorld()->GetSubsystem<UCosmSignalSubsystem>();
	if (!bShowSignalLinks || !Signal || Signal->GetStatuses().IsEmpty())
	{
		SignalRouteLines->SetVisibility(false);
		LastSignalRouteRefreshSec = -1.0;
		return;
	}
	const double NowSec = GetWorld()->GetRealTimeSeconds();
	if (LastSignalRouteRefreshSec >= 0.0 && NowSec - LastSignalRouteRefreshSec < 0.2)
	{
		return;
	}
	LastSignalRouteRefreshSec = NowSec;
	Signal->SyncTerminalPositions();

	const double ToMapCm = MapScale * 100.0;
	TMap<FName, FVector> Positions;
	Positions.Reserve(Signal->GetTerminals().Num());
	for (const FCosmSignalTerminal& Terminal : Signal->GetTerminals())
	{
		Positions.Add(Terminal.Id, (Terminal.PositionM - RootBodyUniM) * ToMapCm);
	}
	TArray<FCosmMapLine> Lines;
	const auto Margins = CosmMapSignalDisplay::CollectActiveLinks(Signal->GetStatuses());
	Lines.Reserve(Margins.Num());
	for (const auto& Entry : Margins)
	{
		const FVector* Start = Positions.Find(Entry.Key.Key);
		const FVector* End = Positions.Find(Entry.Key.Value);
		if (Start && End)
		{
			Lines.Add({*Start, *End, CosmMapSignalDisplay::ColorForMargin(Entry.Value)});
		}
	}
	SignalRouteLines->SetVisibility(!Lines.IsEmpty());
	SignalRouteLines->SetLines(MoveTemp(Lines));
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
