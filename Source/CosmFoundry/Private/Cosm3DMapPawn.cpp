#include "Cosm3DMapPawn.h"
#include "Performance/CosmLive.h"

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
#include "CosmMapSignalDisplay.h"
#include "CosmSignalSubsystem.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlanetActor.h"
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

	LiveOrbitLines = CreateDefaultSubobject<UCosmMapLineComponent>(TEXT("LiveOrbitLines"));
	LiveOrbitLines->SetupAttachment(SceneRoot);

	SignalRouteLines = CreateDefaultSubobject<UCosmMapLineComponent>(TEXT("SignalRouteLines"));
	SignalRouteLines->SetupAttachment(SceneRoot);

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
	SelectedVessel.Reset();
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
	LiveOrbitLines->SetVisibility(false);
	SignalRouteLines->SetVisibility(false);
	for (const auto& Entry : SwarmBodyOrbitLines)
	{
		Entry.Value->SetVisibility(false);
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
		FocusHandle = Record->Body;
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
	const double FovRad = FMath::DegreesToRadians(FMath::Clamp(FovDeg, 5.0, 170.0));
	const double WorldCmPerPixel = 2.0 * DistCm * FMath::Tan(FovRad * 0.5) / ViewH;
	const double MetersPerPixel = WorldCmPerPixel / (MapScale * 100.0);
	const double HandleLenM = FMath::Max(MetersPerPixel * 68.0, 1.0);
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
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const int32 Index = Axis * 2 + Side;
			const double Sign = Side == 0 ? 1.0 : -1.0;
			const FVector HandleWorld = NodeWorld + Dir * (Sign * HandleLenM * ToMapCm);
			Out.HandleWorldCm[Index] = HandleWorld;
			FVector2D HandleScreen = Center + (Side == 0 ? 1.0 : -1.0) * Fallback[Axis] * 68.0;
			FVector2D Dir2 = Fallback[Axis] * (Side == 0 ? 1.0 : -1.0);
			FVector2D Projected;
			if (Projection.Project(*PC, HandleWorld, Projected))
			{
				HandleScreen = Projected;
				Dir2 = Projected - Center;
				if (Dir2.SizeSquared() < 9.0)
				{
					Dir2 = Fallback[Axis] * (Side == 0 ? 1.0 : -1.0);
				}
			}
			Out.Handle[Index] = HandleScreen;
			Out.AxisDir[Index] = Dir2.GetSafeNormal();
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

	DrawTransferCandidates();
	DrawTransferPlan();
	DrawManeuverNode();
	DrawBodies();
	DrawSwarmOrbits();
	DrawSignalLinks();
	DrawVesselOrbits();
	DrawVizOverlays();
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
	const int32 Segments = FMath::Clamp(OrbitSegments, 64, 160);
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

		// Capture marker near the end of the arc.
		const FVector CapturePos = FMath::Lerp(SelectedDepPos, SelectedArrPos, 0.94);
		DrawDebugSphere(World, CapturePos, GetMapPointSize() * 1.4f, 8,
			FColor(255, 140, 60), false, MapDrawLifeTime, GMapDepth, 1.0f);
		DrawDebugString(World, CapturePos + FVector(0.0, 0.0, 260.0), TEXT("CAPTURE"),
			nullptr, FColor(255, 150, 70), MapDrawLifeTime, true, 0.68f);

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

		// KSP-style draggable P/N/R handles on the selected node.
		if (bSelected)
		{
			FCosmManeuverHandleScreen Gizmo;
			if (GetManeuverHandleScreen(PC, Gizmo) && Gizmo.bValid)
			{
				static const FColor AxisColors[3] = { FColor(90, 255, 130), FColor(200, 125, 255), FColor(90, 170, 255) };
				for (int32 H = 0; H < 6; ++H)
				{
					const int32 Axis = H / 2;
					const bool bHovered = H == HoveredManeuverHandle;
					const FColor C = bHovered ? FColor(255, 255, 255) : AxisColors[Axis];
					const float Width = bHovered ? 2.8f : 1.7f;
					DrawMapLine(World, Gizmo.NodeWorldCm, Gizmo.HandleWorldCm[H], C, Width, true);
					DrawDebugSphere(World, Gizmo.HandleWorldCm[H], GetMapPointSize() * (bHovered ? 1.8f : 1.2f),
						10, C, false, MapDrawLifeTime, GMapDepth, GetMapLineThickness());
					DrawDebugPoint(World, Gizmo.HandleWorldCm[H], GetMapPointSize() * (bHovered ? 1.5f : 1.0f),
						C, false, MapDrawLifeTime, GMapDepth);
				}
				static const TCHAR* AxisNames[3] = { TEXT("PRO"), TEXT("NRM"), TEXT("RAD") };
				const double Values[3] = { Node.ProgradeMps, Node.NormalMps, Node.RadialMps };
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					const FVector LabelPos = (Gizmo.NodeWorldCm + Gizmo.HandleWorldCm[Axis * 2]) * 0.5;
					DrawDebugString(World, LabelPos,
						FString::Printf(TEXT("%s %+.1f m/s"), AxisNames[Axis], Values[Axis]),
						nullptr, AxisColors[Axis], MapDrawLifeTime, true, 0.78f);
				}
				if (HoveredManeuverHandle >= 0)
				{
					DrawDebugString(World, Gizmo.HandleWorldCm[HoveredManeuverHandle] + FVector(0.0, 0.0, 240.0),
						TEXT("DRAG  (Shift fine)"), nullptr, FColor::White, MapDrawLifeTime, true, 0.70f);
				}
			}
		}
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

void ACosm3DMapPawn::DrawVesselOrbits()
{
	UWorld* World = GetWorld();
	const auto* Swarm = World->GetSubsystem<UCosmVesselSimulationSubsystem>();
	ACosmPlayerController* MapPC = Cast<ACosmPlayerController>(GetController());
	if (!MapPC || !MapPC->GetMapOverlayFlag(ECosmMapOverlay::VesselOrbits))
	{
		if (LiveOrbitLines)
		{
			LiveOrbitLines->SetLines(TArray<FCosmMapLine>());
			LiveOrbitLines->SetVisibility(false);
		}
		return;
	}
	const double ToMapCm = MapScale * 100.0;
	TArray<FCosmMapLine> Lines;
	TArray<FVector> Points;

	auto AppendOrbit = [&](TConstArrayView<FVector> OrbitPoints, const FCosmBodyInfo& Parent,
		FColor Color, bool bSelected)
	{
		const FVector ParentOffset = (Parent.UniPosM - RootBodyUniM) * ToMapCm;
		for (int32 Index = 1; Index < OrbitPoints.Num(); ++Index)
		{
			Lines.Add({ParentOffset + OrbitPoints[Index - 1] * ToMapCm,
				ParentOffset + OrbitPoints[Index] * ToMapCm, Color, bSelected ? SelectedOrbitWidthPx : 0.0f});
		}
	};

	AVessel* SelectedSwarmActor = nullptr;
	if (const FCosmVesselRecord* Record = Swarm ? Swarm->FindRecord(SelectedSwarmId) : nullptr)
	{
		SelectedSwarmActor = Record->ActiveActor.Get();
		if (!SelectedSwarmActor)
		{
			if (const FCosmBodyInfo* Parent = FindBody(Record->Body))
			{
				Points.SetNumUninitialized(97);
				if (SampleSwarmOutline(Record->Elements, Parent->GM, Points))
				{
					AppendOrbit(Points, *Parent, SelectedSatelliteOrbit, true);
				}
			}
		}
	}

	for (TActorIterator<AVessel> It(World); It; ++It)
	{
		AVessel& Vessel = **It;
		FOrbitalElements Elements;
		FCosmBodyHandle ParentHandle;
		if (!Vessel.GetOrbitElements(Elements, ParentHandle))
		{
			ParentHandle = Vessel.GetVelocityReferenceBody();
		}
		const FCosmBodyInfo* Parent = FindBody(ParentHandle);
		if (!Parent)
		{
			continue;
		}
		const bool bSelected = &Vessel == SelectedSwarmActor || IsVesselOrbitSelected(Vessel);
		Points.SetNumUninitialized(bSelected ? 161 : 49);
		const bool bBound = CosmKepler::SampleEllipseOutline(Elements, Points);
		if (!bBound)
		{
			FVector RelPosM, RelVelMps;
			double Eccentricity, VInfMps;
			if (!Vessel.GetBodyRelativeState(ParentHandle, RelPosM, RelVelMps)
				|| !SampleHyperbola(RelPosM, RelVelMps, Parent->GM, Parent->SOIRadiusM,
					bSelected ? 160 : 48, Points, Eccentricity, VInfMps))
			{
				continue;
			}
		}
		const FColor Color = &Vessel == SelectedSwarmActor ? SelectedSatelliteOrbit
			: (bSelected ? SelectedVesselOrbit : BackgroundVesselOrbit);
		AppendOrbit(Points, *Parent, Color, bSelected);

		if (bSelected && bBound)
		{
			const FVector ParentMap = BodyMapPos(*Parent);
			auto DrawApsis = [&](const FVector& RelativeM, const TCHAR* Tag)
			{
				const FVector Point = ParentMap + RelativeM * ToMapCm;
				DrawDebugPoint(World, Point, 5.0f, Color, false, MapDrawLifeTime, GMapOrbitDepth);
				DrawDebugString(World, Point,
					FString::Printf(TEXT("%s %s"), Tag, *FormatKm(RelativeM.Size() - Parent->SurfaceRadiusM)),
					nullptr, Color, MapDrawLifeTime, true, 0.9f);
			};
			DrawApsis(Points[0], TEXT("Pe"));
			DrawApsis(Points[Points.Num() / 2], TEXT("Ap"));
		}
	}

	LiveOrbitLines->SetVisibility(true);
	LiveOrbitLines->SetLines(MoveTemp(Lines));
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
