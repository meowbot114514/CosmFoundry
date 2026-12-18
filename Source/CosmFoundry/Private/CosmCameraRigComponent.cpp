#include "CosmCameraRigComponent.h"

#include "CosmGlobalSurfaceMap.h"
#include "CosmKepler.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetSceneSubsystem.h"
#include "CosmPlanetTypes.h"
#include "CosmSessionSubsystem.h"
#include "CosmTerrainQuad.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselActor.h"
#include "DrawDebugHelpers.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"

namespace
{
	struct FCameraAnchorFrame
	{
		FVector Up;
		FVector East;
		FVector North;
	};

	bool GetCameraAnchorFrame(const AVessel& Vessel, ECosmCameraViewMode Mode, FCameraAnchorFrame& Frame)
	{
		const UWorld* World = Vessel.GetWorld();
		const UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
		FCosmBodyInfo Info;
		if (!Orbit || !Orbit->GetBodyInfo(Vessel.GetVelocityReferenceBody(), Info)
			|| !Info.bHasSurface)
		{
			return false;
		}

		// The controller can run before the pawn catches up to this frame's ephemeris.
		FVector Rel, Velocity;
		if (!Vessel.GetBodyRelativeState(Info.Handle, Rel, Velocity)) { return false; }
		const double Dist = Rel.Size();
		if (Dist < 1.0)
		{
			return false;
		}
		const FVector SurfaceUp = Rel / Dist;
		Frame.Up = SurfaceUp;
		if (Mode == ECosmCameraViewMode::Orbital)
		{
			Frame.Up = FVector::UpVector;
			if (FMath::Abs(FVector::DotProduct(Frame.Up, SurfaceUp)) > 0.995)
			{
				// Near a pole, use a stable tangent to keep yaw well-defined.
				Frame.Up = FVector::CrossProduct(SurfaceUp, FVector::RightVector).GetSafeNormal();
				if (Frame.Up.IsNearlyZero())
				{
					Frame.Up = FVector::ForwardVector;
				}
			}
		}

		const FVector Ref = FMath::Abs(Frame.Up.Z) > 0.9
			? FVector(1.0, 0.0, 0.0) : FVector(0.0, 0.0, 1.0);
		Frame.East = FVector::CrossProduct(Ref, Frame.Up).GetSafeNormal();
		if (Frame.East.IsNearlyZero())
		{
			Frame.East = FVector::CrossProduct(FVector::ForwardVector, Frame.Up).GetSafeNormal();
		}
		Frame.North = FVector::CrossProduct(Frame.Up, Frame.East).GetSafeNormal();
		return true;
	}
}

void UCosmCameraRigComponent::InitializeSpaceView(bool bInLookDown)
{
	EffectiveCameraMode = ECosmCameraViewMode::Free;
	bLookDown = bInLookDown;
}

void UCosmCameraRigComponent::AddLookDelta(double YawDeltaDeg, double PitchDeltaDeg)
{
	CameraYawDeg += YawDeltaDeg;
	CameraPitchDeg = FMath::Clamp(CameraPitchDeg + PitchDeltaDeg, -80.0, 70.0);
}

bool UCosmCameraRigComponent::RefreshCameraMode(
	const AVessel& Vessel, const FCosmBodyInfo& Info, double AltitudeM)
{
	bool bClosedOrbit = false;
	UWorld* World = GetWorld();
	UCosmTimeSubsystem* Time = World
		? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	if (Time && Info.GM > 0.0 && Info.bHasSurface)
	{
		FVector RelPos, RelVelocity;
		if (!Vessel.GetBodyRelativeState(Info.Handle, RelPos, RelVelocity)) { return false; }
		FOrbitalElements Elements;
		if (CosmKepler::StateToElements(
			RelPos, RelVelocity, Info.GM,
			Vessel.GetStateUniverseTimeSec(), Elements)
			&& Elements.Eccentricity < 1.0
			&& Elements.SemiMajorAxisM > 0.0)
		{
			const double PeAltitudeM = Elements.SemiMajorAxisM
				* (1.0 - Elements.Eccentricity) - Info.SurfaceRadiusM;
			bClosedOrbit = PeAltitudeM > Info.AtmosphereTopM + 5000.0;
		}
	}
	bLastClosedOrbit = bClosedOrbit;
	const bool bLow = AltitudeM < Info.AtmosphereTopM + 5000.0;
	bLastLowCamera = bLow;

	ECosmCameraViewMode Want = EffectiveCameraMode;
	if (RequestedCameraMode == ECosmCameraViewMode::Auto)
	{
		Want = (bClosedOrbit && !bLow)
			? ECosmCameraViewMode::Orbital : ECosmCameraViewMode::Free;
	}
	else
	{
		Want = RequestedCameraMode;
	}

	if (Want != EffectiveCameraMode)
	{
		EffectiveCameraMode = Want;
		bCameraAnchorValid = false;
		return true;
	}
	return false;
}

void UCosmCameraRigComponent::CycleCameraViewMode()
{
	switch (RequestedCameraMode)
	{
	case ECosmCameraViewMode::Auto:
		RequestedCameraMode = ECosmCameraViewMode::Free;
		break;
	case ECosmCameraViewMode::Free:
		RequestedCameraMode = ECosmCameraViewMode::Orbital;
		break;
	case ECosmCameraViewMode::Orbital:
		RequestedCameraMode = ECosmCameraViewMode::Chase;
		break;
	default:
		RequestedCameraMode = ECosmCameraViewMode::Auto;
		break;
	}

	if (RequestedCameraMode == ECosmCameraViewMode::Auto)
	{
		EffectiveCameraMode = (bLastClosedOrbit && !bLastLowCamera)
			? ECosmCameraViewMode::Orbital : ECosmCameraViewMode::Free;
	}
	else
	{
		EffectiveCameraMode = RequestedCameraMode;
	}
	bCameraAnchorValid = false;
}

void UCosmCameraRigComponent::AimAnchoredCameraAt(const AVessel& Vessel, const FVector& TargetWorldCm)
{
	FCameraAnchorFrame Frame;
	if (!GetCameraAnchorFrame(Vessel, EffectiveCameraMode, Frame))
	{
		return;
	}
	const FVector ToTarget = (TargetWorldCm
		- Vessel.GetActorLocation()).GetSafeNormal();
	if (ToTarget.IsNearlyZero())
	{
		return;
	}
	CameraYawDeg = FMath::RadiansToDegrees(FMath::Atan2(
		FVector::DotProduct(ToTarget, Frame.North),
		FVector::DotProduct(ToTarget, Frame.East)));
	CameraPitchDeg = FMath::Clamp(
		FMath::RadiansToDegrees(FMath::Asin(
			FVector::DotProduct(ToTarget, Frame.Up))),
		-80.0, 70.0);
	bCameraAnchorValid = true;
}

void UCosmCameraRigComponent::UpdateAnchoredCamera(AVessel& Vessel)
{
	if (!UsesAnchoredCamera())
	{
		return;
	}
	FCameraAnchorFrame Frame;
	if (!GetCameraAnchorFrame(Vessel, EffectiveCameraMode, Frame))
	{
		return;
	}
	UWorld* World = GetWorld();
	const FVector& AnchorUp = Frame.Up;
	const FVector& East = Frame.East;
	const FVector& North = Frame.North;

	if (!bCameraAnchorValid)
	{
		FVector Forward0 = Vessel.GetControlRotation().Vector();
		Forward0 = (Forward0 - AnchorUp * FVector::DotProduct(Forward0, AnchorUp))
			.GetSafeNormal();
		if (Forward0.IsNearlyZero())
		{
			Forward0 = Vessel.GetUniverseVelMps();
			Forward0 = (Forward0 - AnchorUp * FVector::DotProduct(Forward0, AnchorUp))
				.GetSafeNormal();
		}
		if (Forward0.IsNearlyZero())
		{
			Forward0 = East;
		}
		CameraYawDeg = FMath::RadiansToDegrees(
			FMath::Atan2(
				FVector::DotProduct(Forward0, North),
				FVector::DotProduct(Forward0, East)));
		CameraPitchDeg = bLookDown ? -86.0 : -15.0;
		bCameraAnchorValid = true;
	}

	const double Yaw = FMath::DegreesToRadians(CameraYawDeg);
	const double Pitch = FMath::DegreesToRadians(CameraPitchDeg);
	FVector Forward = East * FMath::Cos(Yaw) + North * FMath::Sin(Yaw);
	FVector ViewDir = (Forward * FMath::Cos(Pitch)
		+ AnchorUp * FMath::Sin(Pitch)).GetSafeNormal();
	FRotator ViewRot = FRotationMatrix::MakeFromXZ(ViewDir, AnchorUp).Rotator();
	if (AController* VesselController = Vessel.GetController())
	{
		VesselController->SetControlRotation(ViewRot);
	}
	else
	{
		CastChecked<AController>(GetOwner())->SetControlRotation(ViewRot);
	}
	Vessel.SetAnchoredCameraRotation(ViewRot);

	static double LastCamLogTime = -100.0;
	if (World && World->GetTimeSeconds() - LastCamLogTime > 0.5)
	{
		LastCamLogTime = World->GetTimeSeconds();
		UE_LOG(LogTemp, Display,
			TEXT("CosmCam: mode=%d yaw=%.1f pitch=%.1f up=(%.2f,%.2f,%.2f)"),
			static_cast<int32>(EffectiveCameraMode), CameraYawDeg, CameraPitchDeg,
			ViewRot.Vector().X, ViewRot.Vector().Y, ViewRot.Vector().Z);
	}
}

void UCosmCameraRigComponent::DrawSurfaceSiteMarker(const AVessel& Vessel) const
{
	UWorld* World = GetWorld();
	if (!World || !GEngine)
	{
		return;
	}
	UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
	UGameInstance* GameInstance = World->GetGameInstance();
	UCosmSessionSubsystem* Session = GameInstance
		? GameInstance->GetSubsystem<UCosmSessionSubsystem>() : nullptr;
	if (!Orbit || !Origin || !Session || !Session->Landing.bValid)
	{
		return;
	}

	const FVector UniPosM = Vessel.GetUniversePosMeters();
	const FCosmBodyHandle Soi = Orbit->FindSOIBody(UniPosM);
	FCosmBodyInfo Info;
	if (!Orbit->GetBodyInfo(Soi, Info) || !Info.bHasSurface)
	{
		return;
	}
	if (Info.Name.ToString() != Session->Landing.PlanetName)
	{
		return;
	}
	ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(GetWorld(), Soi);
	UPlanetDefinition* Definition = Planet ? Planet->GetPlanetDefinition() : nullptr;
	if (!Planet || !Definition)
	{
		return;
	}

	const double DistanceM = FVector::Dist(UniPosM, Info.UniPosM);
	const double AltitudeM = DistanceM - Info.SurfaceRadiusM;
	if (AltitudeM > 1000000.0 || AltitudeM < 0.0)
	{
		return;
	}

	const FCosmLandingSite& Site = Session->Landing;
	const FVector SiteDir = Site.Direction.GetSafeNormal();
	const FString HexCellName = Planet->GetSurfaceMap()
		? Planet->GetSurfaceMap()->FindHexCellNameAtDir(SiteDir)
		: FString();
	const double SiteHeightM = FMath::Max(
		Planet->GetHeightAtDirMeters(SiteDir), Definition->SeaLevelMeters);
	const FVector SiteUniM = Info.UniPosM
		+ Planet->GetActorQuat().RotateVector(SiteDir) * (Info.SurfaceRadiusM + SiteHeightM);
	const FVector SiteWorldCm = Origin->ToWorldCm(SiteUniM);
	const FVector Up = Planet->GetActorQuat().RotateVector(SiteDir);
	const double MarkerRadiusCm = FMath::Max(
		Site.TileSizeM > 0.0 ? Site.TileSizeM * 0.05 : 5000.0, 2000.0) * 100.0;

	// Known ground site beacon: a small ring + a short vertical mast. Scale the
	// debug line thickness with altitude: 100 m thick lines are useful from
	// orbit, but near the ground the camera sits inside the marker and the
	// screen turns solid cyan. Below 15 km the HUD text is enough.
	const bool bDrawWorldMarker = AltitudeM > 50000.0;
	const float MarkerThickness = static_cast<float>(
		FMath::Clamp(AltitudeM * 0.02, 20.0, 4000.0));
	if (bDrawWorldMarker)
	{
		if (AltitudeM > 2000.0)
		{
			DrawDebugSphere(World, SiteWorldCm, MarkerRadiusCm, 24,
				FColor(40, 240, 255), false, 0.0f, 0, MarkerThickness);
		}
		DrawDebugLine(World, SiteWorldCm, SiteWorldCm + Up * 300000.0,
			FColor(40, 240, 255), false, 0.0f, 0, MarkerThickness);
	}

	// Global large-tile boundary, drawn on the actual sphere. This is the same
	// tile ID the ground HUD shows, so the orbit view is mappable.
	if (bDrawWorldMarker && Site.TileLevel > 0 && Site.TileSizeM > 0.0)
	{
		const uint8 Face = static_cast<uint8>(FMath::Clamp(Site.TileFace, 0, 5));
		const int32 Level = FMath::Clamp(Site.TileLevel, 0, 24);
		const uint32 Side = 1u << Level;
		const uint32 X = static_cast<uint32>(FMath::Clamp(Site.TileX, 0, static_cast<int32>(Side) - 1));
		const uint32 Y = static_cast<uint32>(FMath::Clamp(Site.TileY, 0, static_cast<int32>(Side) - 1));
		const double U0 = static_cast<double>(X) / Side;
		const double U1 = static_cast<double>(X + 1) / Side;
		const double V0 = static_cast<double>(Y) / Side;
		const double V1 = static_cast<double>(Y + 1) / Side;

		auto CornerWorld = [&](double U, double V)
		{
			const FVector Dir = CosmQuadDir(Face, U, V);
			const double Height = FMath::Max(
				Planet->GetHeightAtDirMeters(Dir), Definition->SeaLevelMeters);
			return Origin->ToWorldCm(
				Info.UniPosM + Planet->GetActorQuat().RotateVector(Dir) * (Info.SurfaceRadiusM + Height));
		};
		const FVector C00 = CornerWorld(U0, V0);
		const FVector C10 = CornerWorld(U1, V0);
		const FVector C11 = CornerWorld(U1, V1);
		const FVector C01 = CornerWorld(U0, V1);
		const FColor TileColor(80, 180, 255);
		DrawDebugLine(World, C00, C10, TileColor, false, 0.0f, 0, MarkerThickness);
		DrawDebugLine(World, C10, C11, TileColor, false, 0.0f, 0, MarkerThickness);
		DrawDebugLine(World, C11, C01, TileColor, false, 0.0f, 0, MarkerThickness);
		DrawDebugLine(World, C01, C00, TileColor, false, 0.0f, 0, MarkerThickness);

		FCosmQuadId Quad(Face, static_cast<uint8>(Level), X, Y);
		const FString Label = FString::Printf(TEXT("%s  %s  %s"),
			*Site.PlanetName, *CosmSurfaceTiles::QuadName(Quad),
			*HexCellName);
		DrawDebugString(World, SiteWorldCm + Up * 1000000.0,
			Label, nullptr, FColor::White, 0.0f, true, 2.0f);
	}

	GEngine->AddOnScreenDebugMessage(
		9, 0.0f, FColor(90, 220, 255),
		FString::Printf(
			TEXT("SITE %s  tile %s  hex %s  dist %.0f km  ground %.0f m  alt %.0f km"),
			*Site.PlanetName, *Site.TileName, *HexCellName,
			FVector::Dist(UniPosM, SiteUniM) / 1000.0,
			SiteHeightM, AltitudeM / 1000.0));
}
