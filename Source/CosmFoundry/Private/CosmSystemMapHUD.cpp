#include "CosmSystemMapHUD.h"
#include "Performance/CosmLive.h"

#include "Camera/PlayerCameraManager.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "EngineUtils.h"

#include "Cosm3DMapPawn.h"
#include "CosmBuildManager.h"
#include "CosmColonyState.h"
#include "CosmColonySubsystem.h"
#include "CosmConstructionSite.h"
#include "CosmKepler.h"
#include "CosmMapSignalDisplay.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlayerController.h"
#include "CosmSignalSubsystem.h"
#include "CosmSpaceSky.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselActor.h"

TArray<ACosmSystemMapHUD::FNightStar> ACosmSystemMapHUD::NightStars;
bool ACosmSystemMapHUD::bNightStarsBuilt = false;

namespace
{
	FString BuildingAbbreviation(const FName& Id)
	{
		const FString Name = Id.ToString();
		if (Name == TEXT("CommandCenter")) { return TEXT("CMD"); }
		if (Name == TEXT("RadarStation")) { return TEXT("RADAR"); }
		if (Name == TEXT("Mine") || Name == TEXT("MetalMine")) { return TEXT("MINE"); }
		if (Name == TEXT("ResearchLab")) { return TEXT("LAB"); }
		if (Name == TEXT("ProductionZone")) { return TEXT("PROD"); }
		if (Name == TEXT("TransportLauncher")) { return TEXT("TRANS"); }
		if (Name == TEXT("LaunchPad")) { return TEXT("PAD"); }
		if (Name == TEXT("Hangar")) { return TEXT("HGR"); }
		if (Name == TEXT("Solar")) { return TEXT("SOLAR"); }
		if (Name == TEXT("WaterExtractor")) { return TEXT("WATER"); }
		return Name.Left(6).ToUpper();
	}

	FLinearColor BuildingColor(const FName& Id)
	{
		const FString Name = Id.ToString();
		if (Name == TEXT("CommandCenter")) { return FLinearColor(0.95f, 0.95f, 1.0f, 1.0f); }
		if (Name == TEXT("RadarStation")) { return FLinearColor(1.0f, 0.25f, 0.20f, 1.0f); }
		if (Name == TEXT("Mine") || Name == TEXT("MetalMine")) { return FLinearColor(1.0f, 0.62f, 0.12f, 1.0f); }
		if (Name == TEXT("ResearchLab")) { return FLinearColor(0.90f, 0.30f, 1.0f, 1.0f); }
		if (Name == TEXT("ProductionZone")) { return FLinearColor(0.95f, 0.90f, 0.20f, 1.0f); }
		if (Name == TEXT("TransportLauncher")) { return FLinearColor(0.20f, 0.85f, 1.0f, 1.0f); }
		if (Name == TEXT("LaunchPad")) { return FLinearColor(0.25f, 1.0f, 0.45f, 1.0f); }
		if (Name == TEXT("Hangar")) { return FLinearColor(0.30f, 0.55f, 1.0f, 1.0f); }
		return FLinearColor(0.70f, 0.85f, 1.0f, 1.0f);
	}
}

ACosmSystemMapHUD::ACosmSystemMapHUD()
{
	// AHUD::Tick ages/removes the DebugTextList populated by DrawDebugString.
	// Without this tick the map labels accumulate forever and appear as dozens
	// of duplicated planet/vessel labels at system zoom.
	PrimaryActorTick.bCanEverTick = true;
}

bool ACosmSystemMapHUD::HitTestColonyBuildingAtScreen(
	const FVector2D& ScreenPos, FCosmBodyHandle& OutBody,
	FVector& OutFocusDir, FString& OutLabel) const
{
	OutBody = FCosmBodyHandle();
	OutFocusDir = FVector::ZeroVector;
	OutLabel.Reset();
	double BestDistance = 16.0;
	for (const FBuildingMarker& Marker : BuildingMarkers)
	{
		const double Distance = FVector2D::Distance(Marker.Screen, ScreenPos);
		if (Distance < BestDistance)
		{
			BestDistance = Distance;
			OutBody = Marker.Body;
			OutFocusDir = Marker.FocusDir;
			OutLabel = Marker.Label;
		}
	}
	return OutBody.IsValid();
}

void ACosmSystemMapHUD::SetMapVisible(bool bInVisible)
{
	bVisible = bInVisible;
}

void ACosmSystemMapHUD::DrawFlightLoads()
{
#if ENABLE_DRAW_DEBUG
	static const auto* Mode = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.Vessel.DrawAero"));
	static const auto* Selected = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.Vessel.AeroPart"));
	if (!Mode || Mode->GetInt() < 3 || !Selected || ScreenW < 480 || ScreenH < 260) { return; }
	auto* PC = GetOwningPlayerController();
	auto* Ship = PC ? Cast<AVessel>(PC->GetPawn()) : nullptr;
	if (!Ship || Ship->IsOnRails() || Ship->IsHidden() || !Ship->GetVesselDefinition()) { return; }
	const int32 Filter = Selected->GetInt();
	const auto& Forces = Ship->GetLastAeroForcesLocalN();
	const auto& Points = Ship->GetLastAeroPointsLocalM();
	const auto& Mass = Ship->GetPartMassStates();
	const auto& Parts = Ship->GetVesselDefinition()->Parts;
	const auto& Aero = Ship->LastAero;
	const bool bFlow = Aero.DynamicPressurePa > 0. && !Ship->IsLandedSleeping()
		&& Points.Num() == Ship->AeroParts.Num() && Forces.Num() == Points.Num();
	const float Mid = ScreenW * .5f;
	const float TextScale = FMath::Clamp(ScreenW / 1460.f, .74f, 1.f);
	const float Top = ScreenH * .17f;
	const FLinearColor Green(.24f, 1.f, .46f);
	const FLinearColor Gold(1.f, .61f, .19f);
	const FLinearColor Panel(.008f, .014f, .02f, .76f);
	const bool Detailed = Mode->GetInt() >= 4 || Filter >= 0;
	DrawTextShadowed(FString::Printf(TEXT("M %.2f   q %.1f kPa    |    %d part%s"), Aero.Mach,
		Aero.DynamicPressurePa * .001, Mass.Num(), Mass.Num() == 1 ? TEXT("") : TEXT("s")), Mid - 107, Top - 36, FLinearColor::White, TextScale, false);
	auto Mark = [&](const FVector& Local, const TCHAR* Label, float Offset, FLinearColor Color)
	{
		FVector2D P;
		if (PC->ProjectWorldLocationToScreen(Ship->GetActorTransform().TransformPositionNoScale(Local * 100.), P, true))
		{
			DrawTextShadowed(Label, P.X + Offset, P.Y - 15, Color, TextScale, false);
		}
	};
	Mark(Ship->GetCenterOfMassLocalM(), TEXT("COM"), 15, Green);
	if (bFlow && !Aero.RawForceLocalN.IsNearlyZero()) { Mark(Aero.CenterOfPressureLocalM, TEXT("CP"), -36, FLinearColor(1.f,.36f,.9f)); }
	if (!Detailed) { return; }

	// Put labels in two lanes, sorted by screen height. Keep the centre clear.
	struct FRow { int32 I, M; FVector2D Pixel; int32 Component = INDEX_NONE; };
	TArray<FRow, TInlineAllocator<32>> Rows;
	int32 M = 0;
	for (int32 I = 0; I < Ship->AeroParts.Num(); ++I)
	{
		const int32 Id = Ship->AeroParts[I].DefinitionIndex;
		if (Filter >= 0 && Id != Filter) { continue; }
		while (M < Mass.Num() && Mass[M].DefinitionIndex < Id) { ++M; }
		if (!Mass.IsValidIndex(M) || Mass[M].DefinitionIndex != Id || !Parts.IsValidIndex(Id) || !Parts[Id].Part) { continue; }
		FVector2D Pixel;
		if (!PC->ProjectWorldLocationToScreen(Ship->GetActorTransform().TransformPositionNoScale(Mass[M].CenterLocalM*100.), Pixel, true)) { continue; }
		Rows.Add(FRow{I,M,Pixel});
	}
	if (bFlow && Rows.Num() == 1 && Ship->AeroParts.Num() == 1 && Filter < 0)
	{
		for (int32 C = 0; C < Aero.AircraftLoads.Num(); ++C)
		{
			const auto& Load = Aero.AircraftLoads[C];
			FVector2D Pixel;
			if (PC->ProjectWorldLocationToScreen(Ship->GetActorTransform().TransformPositionNoScale(Load.PointLocalM*100.), Pixel, true))
			{
				Rows.Add(FRow{0,0,Pixel,C});
			}
		}
	}
	Rows.StableSort([](const FRow& A, const FRow& B){ return A.Pixel.X < B.Pixel.X; });
	const float Step = 43.f * TextScale;
	const int32 MaxRows = FMath::Max(1, FMath::FloorToInt(ScreenH * .64f / Step));
	const int32 Projected = Rows.Num();
	const int32 Visible = FMath::Min(2 * MaxRows, Projected);
	const int32 Left = (Visible + 1) / 2;
	Rows.SetNum(Visible);
	auto ByY = [](const FRow& A, const FRow& B){ return A.Pixel.Y < B.Pixel.Y; };
	if (Visible > 1)
	{
		MakeArrayView(Rows).Left(Left).StableSort(ByY);
		MakeArrayView(Rows).Right(Visible - Left).StableSort(ByY);
	}
	const float Width = FMath::Min(Mid * .66f, 260.f * TextScale);
	const float StartY = .5f * (ScreenH - Step * ((Visible + 1) / 2));
	for (int32 K = 0; K < Visible; ++K)
	{
		const auto& Row = Rows[K];
		const auto& Part = Mass[Row.M];
		const FVector Force = bFlow ? Forces[Row.I] : FVector::ZeroVector;
		const double Torque = bFlow ? FVector::CrossProduct(Points[Row.I] - Ship->GetCenterOfMassLocalM(), Force).Size() : 0.;
		const float X = K >= Left ? Mid * 1.5f : Mid * .5f - Width;
		const float Y = StartY + Step * (K >= Left ? K-Left : K);
		DrawLine(Row.Pixel.X, Row.Pixel.Y, K >= Left ? X : X + Width, Y + Step*.45f, FLinearColor(.36f,.9f,.76f,.54f), 1.f);
		DrawRect(Panel, X, Y, Width, Step - 3);
		if (Row.Component != INDEX_NONE)
		{
			const auto& Load = Aero.AircraftLoads[Row.Component];
			DrawTextShadowed(Load.Name.ToString(), X+6, Y+2, FLinearColor(.5f,.8f,1.f), TextScale, false);
			DrawTextShadowed(FString::Printf(TEXT("%.1f N   AoA %.1f deg"), Load.ForceLocalN.Size(), Load.LocalAoaDeg),
				X+6, Y+Step*.43f, Gold, TextScale, false);
			continue;
		}
		DrawTextShadowed(FString::Printf(TEXT("#%d  %s   %.1f kg"), Part.DefinitionIndex,
			*Parts[Part.DefinitionIndex].Part->PartId.ToString().Left(18), Part.MassKg), X+6,Y+2,Green,TextScale,false);
		DrawTextShadowed(FString::Printf(TEXT("%.1f N    %.1f Nm"), Force.Size(), Torque), X+6,Y+Step*.43f,Gold,TextScale,false);
	}
	if (Visible < Projected || (Filter >= 0 && !Visible))
	{
		DrawTextShadowed(FString::Printf(TEXT("%d/%d visible   cosm.Vessel.AeroPart -1 / index"), Visible, Projected),
			Mid - 160, ScreenH*.84f, Gold, TextScale, false);
	}
#endif
}

void ACosmSystemMapHUD::DrawHUD()
{
	COSM_LIVE(Hud);
	if (bVabHidden)
	{
		return;
	}
	Super::DrawHUD();

	if (!Canvas)
	{
		return;
	}

	ScreenW = Canvas->SizeX;
	ScreenH = Canvas->SizeY;

	if (!bVisible)
	{
		DrawNightSky();
		DrawFlightLoads();
		return;
	}

	ACosmPlayerController* PC = Cast<ACosmPlayerController>(GetOwningPlayerController());
	ACosm3DMapPawn* MapPawn = PC ? PC->GetMapPawn() : nullptr;
	if (!MapPawn)
	{
		return;
	}

	// The map is a mode: hide the placeholder survey/vessel debug text.
	if (GEngine)
	{
		GEngine->ClearOnScreenDebugMessages();
	}

	RefreshBodies();
	FocusHandle = MapPawn->GetFocusHandle();

	DrawBodyOrbits2D();
	DrawColonyMarkers2D();
	DrawVesselMarkers(*MapPawn, *PC);
	DrawManeuverGizmo(*MapPawn, *PC);
	if (PC)
	{
		if (const FCosmMapPick* Pick = PC->GetMapPick())
		{
			const auto* Time = GetWorld()->GetSubsystem<UCosmTimeSubsystem>();
			const double Remaining = Pick->TimeSec - (Time ? Time->GetUniverseTime() : 0.0);
			const FLinearColor Tint = FLinearColor::FromSRGBColor(Pick->Color);
			const float X = Pick->Screen.X, Y = Pick->Screen.Y;
			DrawRect(Tint, X - 2, Y - 2, 4, 4);
			const float Left = FMath::Clamp(X + 14.f, 4.f, FMath::Max(4.f, ScreenW - 270.f));
			const float Top = FMath::Clamp(Y - 39.f, 4.f, FMath::Max(4.f, ScreenH - 48.f));
			const FString Hint = PC->MapPickCount() > 1 ? TEXT("  [Alt+Wheel]") : TEXT("");
			DrawTextShadowed(Pick->Label + Hint, Left, Top, Tint, 0.88f, false);
			DrawTextShadowed(FString::Printf(TEXT("T-%s   Alt %s"), *FormatDuration(FMath::Max(0.0, Remaining)),
				*FormatKm(Pick->AltitudeM)), Left, Top + 16, FLinearColor::White, 0.84f, false);
		}
	}
	DrawInfoPanel();
	DrawTimeBadge();
	DrawTransferPlannerLegend();
	if (MapPawn->AreSignalLinksVisible())
	{
		DrawSignalMarginLegend();
		DrawSignalRouteSummary();
	}
}

void ACosmSystemMapHUD::BuildNightStars()
{
	if (bNightStarsBuilt)
	{
		return;
	}
	bNightStarsBuilt = true;
	NightStars.Reset();
	NightStars.Reserve(6000);

	FRandomStream Rng(0x51A7F13D);
	auto AddStar = [this](const FVector& Dir, const FLinearColor& Color,
		float Size, float Alpha)
	{
		FNightStar Star;
		Star.Dir = Dir.GetSafeNormal();
		Star.Color = Color;
		Star.Size = Size;
		Star.Alpha = FMath::Clamp(Alpha, 0.0f, 1.0f);
		NightStars.Add(Star);
	};

	const FVector N = ACosmSpaceSky::GetGalacticPlaneNormal();
	FVector A = FVector::CrossProduct(N, FVector::UpVector).GetSafeNormal();
	FVector B = FVector::CrossProduct(N, A).GetSafeNormal();
	const FVector Core = ACosmSpaceSky::GetGalacticCoreDirection();
	const FLinearColor Warm(1.0f, 0.82f, 0.58f, 1.0f);
	const FLinearColor Cool(0.58f, 0.70f, 1.0f, 1.0f);

	// Faint band glow blobs first, so the Milky Way reads as a haze rather
	// than a line of isolated dots.
	for (int32 I = 0; I < 650; ++I)
	{
		const double Along = Rng.FRandRange(0.0, 2.0 * UE_DOUBLE_PI);
		const double Lat = (Rng.FRand() + Rng.FRand() + Rng.FRand() - 1.5) * 0.11;
		const FVector Dir = (A * FMath::Cos(Along) + B * FMath::Sin(Along))
			* FMath::Cos(Lat) + N * FMath::Sin(Lat);
		const FLinearColor Color = FMath::Lerp(Cool, Warm, Rng.FRand());
		AddStar(Dir, Color, 3.0f + 2.0f * Rng.FRand(), 0.018f + 0.035f * Rng.FRand());
	}

	// Dense faint stars inside the band.
	for (int32 I = 0; I < 3600; ++I)
	{
		const double Along = Rng.FRandRange(0.0, 2.0 * UE_DOUBLE_PI);
		const double Lat = (Rng.FRand() + Rng.FRand() + Rng.FRand() - 1.5) * 0.12;
		const FVector Dir = (A * FMath::Cos(Along) + B * FMath::Sin(Along))
			* FMath::Cos(Lat) + N * FMath::Sin(Lat);
		const FLinearColor Color = FMath::Lerp(Cool, Warm, Rng.FRand());
		AddStar(Dir, Color, 1.0f, 0.08f + 0.18f * Rng.FRand());
	}

	// Galactic bulge.
	for (int32 I = 0; I < 420; ++I)
	{
		const FVector Dir = (Core
			+ A * (Rng.FRand() - 0.5) * 0.38
			+ B * (Rng.FRand() - 0.5) * 0.38
			+ N * (Rng.FRand() - 0.5) * 0.14).GetSafeNormal();
		AddStar(Dir, FMath::Lerp(Warm, FLinearColor::White, Rng.FRand() * 0.5f),
			2.0f + 2.0f * Rng.FRand(), 0.06f + 0.10f * Rng.FRand());
	}

	// Uniform field.
	for (int32 I = 0; I < 1700; ++I)
	{
		const double Z = Rng.FRandRange(-1.0, 1.0);
		const double Angle = Rng.FRandRange(0.0, 2.0 * UE_DOUBLE_PI);
		const double R = FMath::Sqrt(FMath::Max(0.0, 1.0 - Z * Z));
		const FVector Dir(R * FMath::Cos(Angle), R * FMath::Sin(Angle), Z);
		const float Brightness = FMath::Pow(Rng.FRand(), 2.6f);
		FLinearColor Color = FMath::Lerp(
			FLinearColor(1.0f, 0.68f, 0.45f, 1.0f), Cool, Rng.FRand());
		if (Rng.FRand() < 0.5f)
		{
			Color = FMath::Lerp(Color, FLinearColor::White, 0.6f);
		}
		AddStar(Dir, Color,
			1.0f + (Brightness > 0.75f ? 1.0f : 0.0f),
			0.28f + 0.62f * Brightness);
	}

	// A handful of navigation-grade stars.
	for (int32 I = 0; I < 18; ++I)
	{
		const double Z = Rng.FRandRange(-0.95, 0.95);
		const double Angle = Rng.FRandRange(0.0, 2.0 * UE_DOUBLE_PI);
		const double R = FMath::Sqrt(FMath::Max(0.0, 1.0 - Z * Z));
		const FVector Dir(R * FMath::Cos(Angle), R * FMath::Sin(Angle), Z);
		AddStar(Dir, FMath::Lerp(Cool, FLinearColor::White, Rng.FRand()),
			2.0f + 2.0f * Rng.FRand(), 0.85f);
	}
}

void ACosmSystemMapHUD::DrawNightSky()
{
	ACosmPlayerController* PC =
		Cast<ACosmPlayerController>(GetOwningPlayerController());
	if (!PC || PC->IsMapMode() || PC->IsSurveying())
	{
		return;
	}
	APlayerCameraManager* Camera = PC->PlayerCameraManager;
	UWorld* World = GetWorld();
	UCosmOriginSubsystem* Origin = World
		? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!Camera || !Origin || !Orbit)
	{
		return;
	}

	const FVector CameraUniM =
		Origin->ToUniverseM(Camera->GetCameraLocation());
	const FCosmBodyHandle Soi = Orbit->FindSOIBody(CameraUniM);
	FCosmBodyInfo Body;
	if (!Orbit->GetBodyInfo(Soi, Body)
		|| !Body.bHasSurface || Body.AtmosphereTopM <= 0.0)
	{
		return;
	}
	const double AltM =
		(CameraUniM - Body.UniPosM).Size() - Body.SurfaceRadiusM;
	if (AltM > Body.AtmosphereTopM * 1.15)
	{
		// The 3D galaxy dome already renders the sky above the atmosphere.
		return;
	}

	FVector StarUniM;
	if (!Orbit->GetBodyPosition(Orbit->GetRootBodyHandle(), StarUniM))
	{
		return;
	}
	const FVector LocalUp = (CameraUniM - Body.UniPosM).GetSafeNormal();
	const FVector ToStar = (StarUniM - Body.UniPosM).GetSafeNormal();
	const double SunElev = FVector::DotProduct(LocalUp, ToStar);
	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(70, 0.0f, FColor::Cyan,
			FString::Printf(
				TEXT("SKY alt=%.1fkm top=%.0fkm sun=%.2f"),
				AltM / 1000.0, Body.AtmosphereTopM / 1000.0, SunElev));
	}
	if (SunElev > 0.05)
	{
		return;
	}
	// Twilight falloff: stars are fully visible once the sun is below the
	// horizon; alpha fades them out as the local day comes back.
	const float NightAlpha = static_cast<float>(FMath::Clamp(
		(0.05 - SunElev) / 0.18, 0.0, 1.0));

	BuildNightStars();
	if (NightStars.IsEmpty())
	{
		return;
	}

	const FRotator CameraRotation = Camera->GetCameraRotation();
	const FMatrix View = FRotationMatrix(CameraRotation);
	const FVector Forward = View.GetUnitAxis(EAxis::X);
	const FVector Right = View.GetUnitAxis(EAxis::Y);
	const FVector ViewUp = View.GetUnitAxis(EAxis::Z);
	const float HFovRad = FMath::DegreesToRadians(
		FMath::Clamp(Camera->GetFOVAngle(), 1.0f, 170.0f));
	const float TanH = FMath::Tan(HFovRad * 0.5f);
	const float Aspect = static_cast<float>(ScreenW)
		/ FMath::Max(static_cast<float>(ScreenH), 1.0f);
	const float TanV = FMath::Max(TanH / FMath::Max(Aspect, 0.01f), 0.01f);
	const float HalfW = ScreenW * 0.5f;
	const float HalfH = ScreenH * 0.5f;

	for (const FNightStar& Star : NightStars)
	{
		// Stars below the local horizon are hidden by the planet itself.
		if (FVector::DotProduct(Star.Dir, LocalUp) < 0.0)
		{
			continue;
		}
		const float VZ = static_cast<float>(
			FVector::DotProduct(Star.Dir, Forward));
		if (VZ < 0.08f)
		{
			continue;
		}
		const float VX = static_cast<float>(
			FVector::DotProduct(Star.Dir, Right));
		const float VY = static_cast<float>(
			FVector::DotProduct(Star.Dir, ViewUp));
		const float SX = HalfW + (VX / VZ) * HalfW / TanH;
		const float SY = HalfH - (VY / VZ) * HalfH / TanV;
		if (SX < -4.0f || SY < -4.0f
			|| SX > ScreenW + 4.0f || SY > ScreenH + 4.0f)
		{
			continue;
		}

		FLinearColor Color = Star.Color;
		Color.A = Star.Alpha * NightAlpha;
		DrawRect(Color, SX, SY, Star.Size, Star.Size);
	}
}

bool ACosmSystemMapHUD::IsUniverseSegmentHidden(
	const ACosm3DMapPawn* MapPawn,
	const FVector& A,
	const FVector& B) const
{
	if (!MapPawn)
	{
		return false;
	}
	// The HUD is painted after the 3D pass, so it must reproduce the sphere
	// depth test itself. Endpoints plus midpoint keep the common planet
	// occultation case correct without drawing over the disc.
	return MapPawn->IsUniversePointOccluded(A)
		|| MapPawn->IsUniversePointOccluded((A + B) * 0.5)
		|| MapPawn->IsUniversePointOccluded(B);
}

void ACosmSystemMapHUD::DrawBodyOrbits2D()
{
	UWorld* World = GetWorld();
	ACosmPlayerController* PC =
		Cast<ACosmPlayerController>(GetOwningPlayerController());
	ACosm3DMapPawn* MapPawn = PC ? PC->GetMapPawn() : nullptr;
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!World || !MapPawn || !Orbit)
	{
		return;
	}

	for (const FCosmBodyInfo& Body : Bodies)
	{
		if (!Body.ParentHandle.IsValid())
		{
			continue;
		}
		const FCosmBodyInfo* Parent = FindBody(Body.ParentHandle);
		if (!Parent || Parent->GM <= 0.0)
		{
			continue;
		}
		FOrbitalElements Elements;
		if (!Orbit->GetBodyElements(Body.Handle, Elements)
			|| Elements.SemiMajorAxisM <= 0.0
			|| Elements.Eccentricity >= 1.0)
		{
			continue;
		}

		const bool bFocused =
			Body.Handle.Handle == FocusHandle.Handle;
		FLinearColor Color = FLinearColor(Body.MapColor);
		if (!bFocused)
		{
			Color = FLinearColor(
				Color.R * 0.30f, Color.G * 0.30f,
				Color.B * 0.30f, 0.90f);
		}
		else
		{
			Color.A = 1.0f;
		}

		const int32 Segments = MapPawn->GetAdaptiveOrbitSegments(
			Elements, Parent->SurfaceRadiusM, 96, 384, Body.ParentHandle);
		FVector2D Prev = FVector2D::ZeroVector;
		FVector PrevUniM = FVector::ZeroVector;
		bool bHavePrev = false;
		for (int32 Index = 0; Index <= Segments; ++Index)
		{
			FOrbitalElements Sample = Elements;
			Sample.EpochTimeSec = 0.0;
			Sample.MeanAnomalyAtEpoch = 2.0 * UE_DOUBLE_PI
				* static_cast<double>(Index) / Segments;
			CosmKepler::FOrbitalState State;
			if (!CosmKepler::SolveState(
				Sample, Parent->GM, 0.0, State))
			{
				bHavePrev = false;
				continue;
			}
			const FVector UniPosM = Parent->UniPosM + State.PosM;
			FVector2D Screen;
			if (!MapPawn->ProjectUniverseToScreen(UniPosM, Screen))
			{
				bHavePrev = false;
				continue;
			}
			if (bHavePrev
				&& !IsUniverseSegmentHidden(MapPawn, PrevUniM, UniPosM))
			{
				DrawLine(
					Prev.X, Prev.Y, Screen.X, Screen.Y,
					Color, bFocused ? 2.0f : 1.0f);
			}
			Prev = Screen;
			PrevUniM = UniPosM;
			bHavePrev = true;
		}
	}
}

void ACosmSystemMapHUD::DrawColonyMarkers2D()
{
	UWorld* World = GetWorld();
	ACosmPlayerController* PC =
		Cast<ACosmPlayerController>(GetOwningPlayerController());
	ACosm3DMapPawn* MapPawn = PC ? PC->GetMapPawn() : nullptr;
	UCosmColonySubsystem* Colony = World
		? World->GetSubsystem<UCosmColonySubsystem>() : nullptr;
	if (!MapPawn || !Colony)
	{
		return;
	}
	BuildingMarkers.Reset();
	UCosmBuildManager* Build = World
		? World->GetSubsystem<UCosmBuildManager>() : nullptr;

	float MouseX = 0.0f;
	float MouseY = 0.0f;
	const bool bHaveMouse = GetOwningPlayerController()
		&& GetOwningPlayerController()->GetMousePosition(MouseX, MouseY);
	const FVector2D MousePos(MouseX, MouseY);

	for (const FCosmBodyInfo& Body : Bodies)
	{
		const FName BodyName(*Body.Name.ToString());
		const FCosmColonySummary Summary = Colony->GetBodySummary(BodyName);
		if (!Summary.HasColony())
		{
			continue;
		}

		FVector2D Screen;
		if (!MapPawn->ProjectUniverseToScreen(Body.UniPosM, Screen))
		{
			continue;
		}

		// Ring radius follows the projected body, so the colony badge sits just
		// outside the limb instead of on top of the body label.
		FVector2D LimbScreen;
		double RadiusPx = 6.0;
		double RawRadiusPx = 6.0;
		if (Body.SurfaceRadiusM > 0.0
			&& MapPawn->ProjectUniverseToScreen(
				Body.UniPosM + FVector(0.0, 0.0, Body.SurfaceRadiusM), LimbScreen))
		{
			RawRadiusPx = FVector2D::Distance(Screen, LimbScreen);
			RadiusPx = FMath::Clamp(RawRadiusPx, 5.0, 46.0);
		}

		const bool bHovered = bHaveMouse
			&& FVector2D::DistSquared(Screen, MousePos) <= FMath::Square(RadiusPx + 12.0);
		const FLinearColor RingColor = bHovered
			? FLinearColor(0.55f, 1.0f, 0.70f, 1.0f)
			: FLinearColor(0.20f, 0.95f, 0.55f, 0.82f);

		constexpr int32 Segments = 28;
		const double RingRadius = RadiusPx + 5.0;
		for (int32 Index = 0; Index < Segments; ++Index)
		{
			const double A0 = 2.0 * UE_DOUBLE_PI * Index / Segments;
			const double A1 = 2.0 * UE_DOUBLE_PI * (Index + 1) / Segments;
			DrawLine(
				Screen.X + FMath::Cos(A0) * RingRadius,
				Screen.Y + FMath::Sin(A0) * RingRadius,
				Screen.X + FMath::Cos(A1) * RingRadius,
				Screen.Y + FMath::Sin(A1) * RingRadius,
				RingColor, bHovered ? 2.2f : 1.4f);
		}

		// Small badge to the right of the ring; count is districts, not raw
		// surveyed wilderness entries.
		const double BadgeX = Screen.X + RingRadius + 8.0;
		const double BadgeY = Screen.Y - 7.0;
		DrawRect(RingColor, BadgeX, BadgeY, 4.0f, 14.0f);
		DrawTextShadowed(
			FString::Printf(TEXT("COLONY %dD / %dC"),
				Summary.DistrictCount, Summary.ColonyCount),
			BadgeX + 8.0f, BadgeY - 1.0f, RingColor, 0.78f, false);
		DrawTextShadowed(
			FString::Printf(TEXT("%d surveyed   %d routes"),
				Summary.SurveyedCount, Summary.RouteCount),
			BadgeX + 8.0f, BadgeY + 12.0f,
			FLinearColor(0.62f, 0.82f, 0.70f, 0.92f), 0.70f, false);

		if (bHovered)
		{
			DrawTextShadowed(
				TEXT("CLICK BODY FOR COLONY ACTIONS"),
				BadgeX + 8.0f, BadgeY + 25.0f,
				FLinearColor(0.80f, 0.95f, 0.85f, 0.95f), 0.68f, false);
		}

		// Functional buildings are tiny at system scale. Lay them out as a
		// readable icon ring around the body, connected to their true surface
		// direction so the map still shows where each district sits.
		TArray<ACosmConstructionSite*> BodyBuildings;
		if (Build)
		{
			for (const TObjectPtr<ACosmConstructionSite>& Site : Build->GetPlacedBuildings())
			{
				if (IsValid(Site) && Site->GetAnchorBody().Handle == Body.Handle.Handle)
				{
					BodyBuildings.Add(Site);
				}
			}
		}
		UCosmOriginSubsystem* Origin = World
			? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
		for (int32 Index = 0; Index < BodyBuildings.Num(); ++Index)
		{
			ACosmConstructionSite* Site = BodyBuildings[Index];
			FVector Rel = Site->GetAnchorPositionM();
			if (Rel.IsNearlyZero() && Origin)
			{
				Rel = Origin->ToUniverseM(Site->GetActorLocation()) - Body.UniPosM;
			}
			FVector Dir = Rel.GetSafeNormal();
			if (Dir.IsNearlyZero())
			{
				Dir = FVector(0.0, 0.0, 1.0);
			}
			const FName BuildingId = Site->BuildingDef
				? Site->BuildingDef->BuildingId : NAME_None;
			const FString DisplayName = Site->BuildingDef
				? Site->BuildingDef->DisplayName.ToString()
				: BuildingId.ToString();
			const FLinearColor IconColor = BuildingColor(BuildingId);
			// Buildings are placed at their true surface direction; the icon size
			// and offset scale with the projected body, so zooming the map keeps
			// them attached to the planet instead of a fixed screen ring.
			if (!MapPawn->IsSurfaceDirectionVisible(Body, Dir))
			{
				continue;
			}
			const FVector BuildingUniM = Body.UniPosM + Rel;
			FVector2D SurfaceScreen;
			if (!MapPawn->ProjectUniverseToScreen(BuildingUniM, SurfaceScreen))
			{
				continue;
			}
			FVector2D Radial = SurfaceScreen - Screen;
			if (Radial.SizeSquared() < 1.0)
			{
				Radial = FVector2D(0.0, -1.0);
			}
			Radial.Normalize();
			const FVector2D Tangent(-Radial.Y, Radial.X);
			const double IconSize = FMath::Clamp(RawRadiusPx * 0.20, 4.0, 28.0);
			const double Push = 7.0 + IconSize * 0.5 + (Index % 2) * 7.0;
			const double Fan = (((Index / 2) % 4) - 1.5) * (IconSize + 3.0);
			const FVector2D Icon = SurfaceScreen
				+ Radial * Push + Tangent * Fan;

			DrawLine(SurfaceScreen.X, SurfaceScreen.Y, Icon.X, Icon.Y,
				FLinearColor(IconColor.R, IconColor.G, IconColor.B, 0.45f),
				1.0f);
			DrawRect(IconColor,
				Icon.X - IconSize * 0.5f, Icon.Y - IconSize,
				IconSize, IconSize * 2.0f);
			DrawTextShadowed(BuildingAbbreviation(BuildingId),
				Icon.X + IconSize * 0.8f, Icon.Y - IconSize * 0.7f,
				IconColor, 0.58f, false);

			const bool bIconHovered = bHaveMouse
				&& FVector2D::DistSquared(Icon, MousePos)
					<= FMath::Square(IconSize + 6.0);
			if (bIconHovered)
			{
				DrawTextShadowed(
					FString::Printf(TEXT("%s  ·  CLICK OPEN COLONY"),
						*DisplayName),
					Icon.X + IconSize * 0.8f, Icon.Y + IconSize * 0.7f,
					FLinearColor(1.0f, 0.92f, 0.55f, 1.0f), 0.65f, false);
			}
			FBuildingMarker& Marker = BuildingMarkers.AddDefaulted_GetRef();
			Marker.Screen = Icon;
			Marker.Body = Body.Handle;
			Marker.FocusDir = Dir;
			Marker.Label = DisplayName;
		}
	}
	if (BuildingMarkers.Num() != LastBuildingMarkerCount)
	{
		LastBuildingMarkerCount = BuildingMarkers.Num();
		UE_LOG(LogTemp, Display,
			TEXT("CosmMap: colony building markers=%d"),
			LastBuildingMarkerCount);
	}
}

void ACosmSystemMapHUD::DrawVesselMarkers(const ACosm3DMapPawn& MapPawn, const APlayerController& PC)
{
	TArray<FCosmMapVesselMarker> Markers;
	MapPawn.GetVesselMarkers(PC, Markers);
	const auto* CosmPC = Cast<ACosmPlayerController>(&PC);
	const AVessel* Target = CosmPC ? CosmPC->GetNavigationVesselTarget() : nullptr;
	const FName SelectedRecord = MapPawn.GetSelectedSwarmId();
	float MouseX = 0.0f;
	float MouseY = 0.0f;
	const bool bHaveMouse = PC.GetMousePosition(MouseX, MouseY);
	const FVector2D Mouse(MouseX, MouseY);
	const FCosmMapVesselMarker* Hovered = nullptr;
	double HoverDistSq = FMath::Square(12.0);
	for (const FCosmMapVesselMarker& Marker : Markers)
	{
		const FVector2D& P = Marker.Screen;
		DrawRect(FLinearColor(0.42f, 0.63f, 0.82f, 0.93f), P.X - 2.0f, P.Y - 2.0f, 4.0f, 4.0f);
		const double DistSq = FVector2D::DistSquared(P, Mouse);
		if (bHaveMouse && DistSq < HoverDistSq)
		{
			HoverDistSq = DistSq;
			Hovered = &Marker;
		}
	}

	// Paint selected/hovered markers after ordinary points, above the whole map scene.
	for (const FCosmMapVesselMarker& Marker : Markers)
	{
		const AVessel* Ship = Marker.Vessel.Get();
		const bool bSelected = (!SelectedRecord.IsNone() && Marker.RecordId == SelectedRecord)
			|| (Ship && MapPawn.IsVesselOrbitSelected(*Ship));
		const bool bTarget = Ship && Ship == Target;
		if (!bSelected && !bTarget && &Marker != Hovered)
		{
			continue;
		}
		const FVector2D& P = Marker.Screen;
		const FLinearColor Color = bTarget ? FLinearColor(1.0f, 0.35f, 0.35f)
			: bSelected && Ship ? VesselColor : FLinearColor(0.33f, 0.87f, 1.0f);
		const float HalfSize = bSelected ? 5.0f : 4.0f;
		DrawRect(FLinearColor::Black, P.X - HalfSize - 1.0f, P.Y - HalfSize - 1.0f,
			HalfSize * 2.0f + 2.0f, HalfSize * 2.0f + 2.0f);
		DrawRect(Color, P.X - HalfSize, P.Y - HalfSize, HalfSize * 2.0f, HalfSize * 2.0f);
		const FString Name = Ship ? Ship->GetName() : Marker.RecordId.ToString();
		DrawTextShadowed(Name, P.X + HalfSize + 4.0f, P.Y - HalfSize - 11.0f, Color, 0.76f, false);
	}
}

void ACosmSystemMapHUD::DrawSignalMarginLegend()
{
	constexpr int32 Steps = 40;
	constexpr float Width = 120.0f;
	const float X = ScreenW - Width - 36.0f;
	constexpr float Y = 111.0f;
	DrawTextShadowed(TEXT("SIGNAL MARGIN  dB"), X, Y, FLinearColor::White, 0.74f, false);
	for (int32 Index = 0; Index < Steps; ++Index)
	{
		const double Margin = CosmMapSignalDisplay::StrongMarginDb * Index / (Steps - 1);
		DrawRect(FLinearColor(CosmMapSignalDisplay::ColorForMargin(Margin)),
			X + Index * Width / Steps, Y + 16.0f, Width / Steps, 3.0f);
	}
	const FLinearColor TextColor(0.70f, 0.79f, 0.88f);
	DrawTextShadowed(TEXT("0"), X, Y + 22.0f, TextColor, 0.70f, false);
	DrawTextShadowed(TEXT("10"), X + Width * 0.5f - 6.0f, Y + 22.0f, TextColor, 0.70f, false);
	DrawTextShadowed(TEXT("20+"), X + Width - 17.0f, Y + 22.0f, TextColor, 0.70f, false);
}

void ACosmSystemMapHUD::DrawSignalRouteSummary()
{
	const UWorld* World = GetWorld();
	const UCosmSignalSubsystem* Signal = World ? World->GetSubsystem<UCosmSignalSubsystem>() : nullptr;
	if (!Signal || Signal->GetStatuses().IsEmpty())
	{
		return;
	}
	const float Right = ScreenW - 36.0f;
	float Y = 160.0f;
	int32 Shown = 0;
	for (const FCosmSignalStatus& Status : Signal->GetStatuses())
	{
		if (!Status.bConnected || Shown >= 4)
		{
			continue;
		}
		const CosmMapSignalDisplay::FCosmSignalRouteSummary Summary =
			CosmMapSignalDisplay::SummarizeRoute(Status);
		if (!Summary.bValid)
		{
			continue;
		}
		const FString Line = CosmMapSignalDisplay::FormatRouteSummary(Summary);
		const FLinearColor Color = FLinearColor::FromSRGBColor(
			CosmMapSignalDisplay::ColorForMargin(Summary.MinMarginDb));
		const float Width = FMath::Clamp(Line.Len() * 6.4f, 240.0f, 560.0f);
		DrawTextShadowed(Line, FMath::Max(12.0f, Right - Width), Y, Color, 0.68f, false);
		Y += 16.0f;
		++Shown;
	}
	if (Shown > 0)
	{
		DrawTextShadowed(TEXT("SIGNAL ROUTES  relay path / bottleneck hop / min margin"),
			FMath::Max(12.0f, Right - 360.0f), Y - Shown * 16.0f - 14.0f,
			FLinearColor(0.70f, 0.79f, 0.88f), 0.64f, false);
	}
	const TArray<FCosmSignalFlow>& Flows = Signal->GetTrafficFlows();
	const TArray<FCosmSignalAllocation>& Allocations = Signal->GetTrafficAllocations();
	int32 FlowsShown = 0;
	if (!Flows.IsEmpty())
	{
		DrawTextShadowed(TEXT("SIGNAL TRAFFIC  shared bandwidth allocations"),
			FMath::Max(12.0f, Right - 300.0f), Y + 2.0f,
			FLinearColor(0.70f, 0.79f, 0.88f), 0.64f, false);
		Y += 16.0f;
	}
	for (int32 Index = 0; Index < Flows.Num() && Index < Allocations.Num() && FlowsShown < 4; ++Index)
	{
		const FCosmSignalAllocation& Allocation = Allocations[Index];
		const FString Line = CosmMapSignalDisplay::FormatFlowAllocation(Flows[Index], Allocation);
		const FLinearColor Color = Allocation.GrantedBps <= 0.0
			? FLinearColor(1.0f, 0.38f, 0.32f)
			: (Allocation.bDemandLimited ? FLinearColor(0.45f, 0.85f, 1.0f) : FLinearColor(0.55f, 0.95f, 0.65f));
		const float Width = FMath::Clamp(Line.Len() * 6.4f, 220.0f, 420.0f);
		DrawTextShadowed(Line, FMath::Max(12.0f, Right - Width), Y, Color, 0.66f, false);
		Y += 15.0f;
		++FlowsShown;
	}
}

void ACosmSystemMapHUD::DrawTransferPlannerLegend()
{
	const ACosmPlayerController* PC =
		Cast<ACosmPlayerController>(GetOwningPlayerController());
	if (!PC || !PC->HasTransferPlannerPreview())
	{
		return;
	}
	const FString Legend = FString::Printf(
		TEXT("PLANNER  %s  |  %d arcs  |  green selected   cyan pin A   amber pin B   white hover   yellow arrival ghost"),
		*PC->GetTransferPlannerTargetName(), PC->GetTransferCandidates().Num());
	DrawTextShadowed(Legend, 22.0f, ScreenH - 30.0f,
		FLinearColor(0.62f, 0.84f, 1.0f, 0.92f), 0.68f, false);
}

void ACosmSystemMapHUD::RefreshBodies()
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
}

void ACosmSystemMapHUD::DrawInfoPanel()
{
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmTimeSubsystem* Time = World ? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	if (!GEngine || !Orbit)
	{
		return;
	}

	const FCosmBodyInfo* Focus = FindBody(FocusHandle);
	if (!Focus)
	{
		return;
	}
	ACosmPlayerController* InfoPC = Cast<ACosmPlayerController>(GetOwningPlayerController());
	ACosm3DMapPawn* FocusMapPawn = InfoPC ? InfoPC->GetMapPawn() : nullptr;

	const float PanelX = 22.0f;
	const float PanelY = 20.0f;
	const float PanelW = 410.0f;
	const float PanelH = 470.0f;

	DrawRect(PanelColor, PanelX, PanelY, PanelW, PanelH);
	DrawRect(FLinearColor(0.30f, 0.55f, 0.85f, 0.60f), PanelX, PanelY, PanelW, 2.0f);
	DrawRect(FLinearColor(0.30f, 0.55f, 0.85f, 0.18f), PanelX, PanelY + PanelH - 1.0f, PanelW, 1.0f);

	const FLinearColor Dim(0.55f, 0.67f, 0.80f, 1.0f);
	const FLinearColor ValueColor(0.88f, 0.93f, 1.0f, 1.0f);
	const FLinearColor Accent = FLinearColor::FromSRGBColor(Focus->MapColor);

	float Y = PanelY + 12.0f;
	DrawTextShadowed(TEXT("3D SYSTEM MAP"), PanelX + 16.0f, Y, FLinearColor::White, 1.18f, true);
	Y += 30.0f;

	FCosmBodyInfo RootInfo;
	FString SystemName = TEXT("Foundry");
	if (Orbit->GetBodyInfo(Orbit->GetRootBodyHandle(), RootInfo))
	{
		SystemName = RootInfo.Name.ToString();
	}
	DrawTextShadowed(
		FString::Printf(TEXT("%s system  |  %d bodies"), *SystemName, Bodies.Num()),
		PanelX + 16.0f, Y, Dim, 0.90f, false);
	Y += 22.0f;
	DrawRect(FLinearColor(0.30f, 0.55f, 0.85f, 0.25f), PanelX + 16.0f, Y, PanelW - 32.0f, 1.0f);
	Y += 10.0f;

	DrawTextShadowed(TEXT("FOCUS"), PanelX + 16.0f, Y, Dim, 0.80f, false);
	Y += 17.0f;
	const FString FocusName = FocusMapPawn ? FocusMapPawn->GetFocusLabel() : Focus->Name.ToString();
	DrawTextShadowed(FocusName, PanelX + 16.0f, Y, Accent, 1.10f, false);
	Y += 24.0f;
	if (FocusMapPawn && FocusMapPawn->IsFocusVessel())
	{
		DrawTextShadowed(FString::Printf(TEXT("Reference body: %s"), *Focus->Name.ToString()),
			PanelX + 16.0f, Y, ValueColor, 0.86f, false);
		Y += 18.0f;
	}

	DrawTextShadowed(
		Focus->SurfaceRadiusM > 0.0
			? FString::Printf(TEXT("%s  |  R %s"), *BodyTypeLabel(*Focus), *FormatKm(Focus->SurfaceRadiusM))
			: FString::Printf(TEXT("%s  |  no surface"), *BodyTypeLabel(*Focus)),
		PanelX + 16.0f, Y, ValueColor, 0.88f, false);
	Y += 18.0f;

	const double SurfaceGravity = Focus->SurfaceRadiusM > 0.0
		? Focus->GM / (Focus->SurfaceRadiusM * Focus->SurfaceRadiusM)
		: 0.0;
	DrawTextShadowed(
		FString::Printf(TEXT("GM %.3e  |  g %.2f m/s^2"), Focus->GM, SurfaceGravity),
		PanelX + 16.0f, Y, ValueColor, 0.88f, false);
	Y += 18.0f;

	const FString SOIText = Focus->SOIRadiusM > 0.0 ? FormatKm(Focus->SOIRadiusM) : TEXT("n/a");
	const FString AtmoText = Focus->AtmosphereTopM > 0.0
		? FString::Printf(TEXT("Atmo %s"), *FormatKm(Focus->AtmosphereTopM))
		: TEXT("Airless");
	DrawTextShadowed(
		FString::Printf(TEXT("SOI %s  |  %s"), *SOIText, *AtmoText),
		PanelX + 16.0f, Y, ValueColor, 0.88f, false);
	Y += 18.0f;

	FOrbitalElements Elements;
	if (Focus->ParentHandle.IsValid() && Orbit->GetBodyElements(Focus->Handle, Elements))
	{
		DrawTextShadowed(
			FString::Printf(TEXT("a %s  |  e %.3f  |  i %.2f deg"),
				*FormatKm(Elements.SemiMajorAxisM), Elements.Eccentricity, Elements.InclinationDeg),
			PanelX + 16.0f, Y, ValueColor, 0.88f, false);
		Y += 18.0f;

		if (const FCosmBodyInfo* Parent = FindBody(Focus->ParentHandle))
		{
			if (Parent->GM > 0.0)
			{
				const double A3 = Elements.SemiMajorAxisM * Elements.SemiMajorAxisM * Elements.SemiMajorAxisM;
				const double PeriodSec = 2.0 * UE_DOUBLE_PI * FMath::Sqrt(A3 / Parent->GM);
				DrawTextShadowed(
					FString::Printf(TEXT("Period %s"), *FormatDuration(PeriodSec)),
					PanelX + 16.0f, Y, ValueColor, 0.88f, false);
				Y += 18.0f;
			}
		}
	}

	Y += 4.0f;

	UCosmColonySubsystem* Colony = World
		? World->GetSubsystem<UCosmColonySubsystem>() : nullptr;
	const FCosmColonySummary FocusColony = Colony
		? Colony->GetBodySummary(FName(*Focus->Name.ToString()))
		: FCosmColonySummary();
	if (FocusColony.HasColony())
	{
		DrawTextShadowed(TEXT("COLONY"), PanelX + 16.0f, Y, Dim, 0.80f, false);
		Y += 17.0f;
		DrawTextShadowed(
			FString::Printf(TEXT("%d colonies  |  %d districts  |  %d surveyed"),
				FocusColony.ColonyCount, FocusColony.DistrictCount,
				FocusColony.SurveyedCount),
			PanelX + 16.0f, Y, FLinearColor(0.55f, 1.0f, 0.70f, 1.0f), 0.86f, false);
		Y += 17.0f;
		DrawTextShadowed(
			FString::Printf(TEXT("%d buildings  |  %d routes  |  survey sim %s"),
				FocusColony.BuildingCount, FocusColony.RouteCount,
				*FormatTime(FocusColony.SimulatedUniverseSec)),
			PanelX + 16.0f, Y, ValueColor, 0.84f, false);
		Y += 18.0f;
	}

	DrawRect(FLinearColor(0.30f, 0.55f, 0.85f, 0.25f), PanelX + 16.0f, Y, PanelW - 32.0f, 1.0f);
	Y += 10.0f;

	TArray<AVessel*> MapVessels;
	for (TActorIterator<AVessel> It(World); It; ++It)
	{
		if (*It)
		{
			MapVessels.Add(*It);
		}
	}
	AVessel* ControlledMapVessel = nullptr;
	AVessel* TargetMapVessel = nullptr;
	if (ACosmPlayerController* CosmPC =
		Cast<ACosmPlayerController>(GetOwningPlayerController()))
	{
		TargetMapVessel = CosmPC->GetNavigationVesselTarget();
		if (ACosm3DMapPawn* MapPawn =
			Cast<ACosm3DMapPawn>(CosmPC->GetPawn()))
		{
			ControlledMapVessel = Cast<AVessel>(MapPawn->GetReturnPawn());
		}
	}
	FString VesselNames;
	for (int32 Index = 0; Index < MapVessels.Num() && Index < 4; ++Index)
	{
		if (Index > 0)
		{
			VesselNames += TEXT(", ");
		}
		VesselNames += MapVessels[Index]->GetName();
		if (MapVessels[Index] == ControlledMapVessel)
		{
			VesselNames += TEXT(" *");
		}
		if (MapVessels[Index] == TargetMapVessel)
		{
			VesselNames += TEXT(" [TARGET]");
		}
	}
	DrawTextShadowed(
		FString::Printf(TEXT("VESSELS %d"), MapVessels.Num()),
		PanelX + 16.0f, Y, Dim, 0.80f, false);
	Y += 17.0f;
	if (!VesselNames.IsEmpty())
	{
		DrawTextShadowed(
			VesselNames, PanelX + 16.0f, Y, ValueColor, 0.82f, false);
		Y += 16.0f;
	}

	AVessel* Vessel = nullptr;
	if (FocusMapPawn && FocusMapPawn->IsFocusVessel())
	{
		Vessel = FocusMapPawn->GetFocusVessel();
	}
	if (!Vessel && FocusMapPawn)
	{
		// Fallback when focusing a data-only craft or when the map has no
		// vessel focus: show the vessel that opened the map.
		Vessel = Cast<AVessel>(FocusMapPawn->GetReturnPawn());
	}
	if (!Vessel && World)
	{
		// Map HUD fallback: show the possessed/first vessel only when the map
		// was not opened from a vessel (dev/diagnostics).
		for (TActorIterator<AVessel> It(World); It; ++It)
		{
			if (It->IsPlayerControlled())
			{
				Vessel = *It;
				break;
			}
		}
	}

	if (Vessel)
	{
		FOrbitalElements VesselElements;
		FCosmBodyHandle VesselParentHandle;
		const bool bVesselOrbit = Vessel->GetOrbitElements(VesselElements, VesselParentHandle);
		const FCosmBodyInfo* VesselParent = bVesselOrbit ? FindBody(VesselParentHandle) : nullptr;

		FString AltitudeText = TEXT("n/a");
		if (VesselParent)
		{
			const double AltitudeM = FVector::Dist(Vessel->GetUniversePosMeters(), VesselParent->UniPosM)
				- VesselParent->SurfaceRadiusM;
			AltitudeText = FormatKm(AltitudeM);
		}

		DrawTextShadowed(
			FString::Printf(TEXT("Alt %s  |  orb %.0f m/s  surf %.0f m/s"), *AltitudeText,
				Vessel->GetOrbitalSpeedMps(), Vessel->GetSurfaceSpeedMps()),
			PanelX + 16.0f, Y, ValueColor, 0.88f, false);
		Y += 18.0f;

		DrawTextShadowed(
			FString::Printf(TEXT("Throttle %.0f%%  |  SAS %s  |  %s"),
				Vessel->GetThrottle() * 100.0, *Vessel->GetSasModeName(),
				Vessel->IsOnRails() ? TEXT("RAILS") : TEXT("MANUAL")),
			PanelX + 16.0f, Y,
			Vessel->IsSasEnabled() ? FColor(110, 225, 255) : ValueColor,
			0.86f, false);
		Y += 18.0f;

		if (bVesselOrbit && VesselParent)
		{
			const bool bHyperbolic = VesselElements.SemiMajorAxisM < 0.0
				|| VesselElements.Eccentricity >= 1.0;
			const double PeM = VesselElements.SemiMajorAxisM
				* (1.0 - VesselElements.Eccentricity)
				- VesselParent->SurfaceRadiusM;
			if (bHyperbolic)
			{
				DrawTextShadowed(
					FString::Printf(
						TEXT("Pe %s  |  e %.3f  (escape)"),
						*FormatKm(PeM),
						VesselElements.Eccentricity),
					PanelX + 16.0f, Y, VesselColor, 0.88f, false);
				Y += 18.0f;
			}
			else
			{
				const double ApM = VesselElements.SemiMajorAxisM
					* (1.0 + VesselElements.Eccentricity)
					- VesselParent->SurfaceRadiusM;
				DrawTextShadowed(
					FString::Printf(TEXT("Pe %s  |  Ap %s"), *FormatKm(PeM), *FormatKm(ApM)),
					PanelX + 16.0f, Y, VesselColor, 0.88f, false);
				Y += 18.0f;

				const double A3 = VesselElements.SemiMajorAxisM * VesselElements.SemiMajorAxisM
					* VesselElements.SemiMajorAxisM;
				const double PeriodSec = 2.0 * UE_DOUBLE_PI * FMath::Sqrt(A3 / FMath::Max(VesselParent->GM, 1.0));
				DrawTextShadowed(
					FString::Printf(TEXT("e %.3f  |  T %s"), VesselElements.Eccentricity, *FormatDuration(PeriodSec)),
					PanelX + 16.0f, Y, ValueColor, 0.88f, false);
				Y += 18.0f;
			}
		}
		else
		{
			DrawTextShadowed(TEXT("Suborbital / escape trajectory"), PanelX + 16.0f, Y, VesselColor, 0.88f, false);
			Y += 18.0f;
		}
	}
	else
	{
		DrawTextShadowed(TEXT("No vessel in this universe"), PanelX + 16.0f, Y, Dim, 0.88f, false);
		Y += 18.0f;
	}

	if (Time)
	{
		DrawTextShadowed(
			FString::Printf(TEXT("Universe time  %s"), *FormatTime(Time->GetUniverseTime())),
			PanelX + 16.0f, Y, Dim, 0.82f, false);
	}

	const ACosmPlayerController* PC =
		Cast<ACosmPlayerController>(GetOwningPlayerController());
	const TCHAR* DragButton = (PC && PC->IsLeftMouseLook())
		? TEXT("LMB") : TEXT("RMB");
	const float ControlsY = PanelY + PanelH - 60.0f;
	DrawRect(FLinearColor(0.30f, 0.55f, 0.85f, 0.25f), PanelX + 16.0f, ControlsY - 10.0f, PanelW - 32.0f, 1.0f);
	DrawTextShadowed(FString::Printf(
		TEXT("%s drag  rotate    WHEEL  zoom    [ ] swap drag"),
		DragButton), PanelX + 16.0f, ControlsY, Dim, 0.82f, false);
	DrawTextShadowed(TEXT("LMB menu   MMB pan   hub drag: time   RMB hub: edit"), PanelX + 16.0f, ControlsY + 17.0f, Dim, 0.82f, false);
	DrawTextShadowed(TEXT("TAB cycle focus (body / vessel)  R refit  M close"), PanelX + 16.0f, ControlsY + 34.0f, Dim, 0.82f, false);
	DrawTextShadowed(TEXT("W/S throttle  Space stage  T SAS  Z manual"), PanelX + 16.0f, ControlsY + 51.0f, Dim, 0.82f, false);
}

void ACosmSystemMapHUD::DrawManeuverGizmo(const ACosm3DMapPawn& MapPawn, const APlayerController& PC)
{
	ACosmPlayerController* CosmPC = Cast<ACosmPlayerController>(const_cast<APlayerController*>(&PC));
	if (!CosmPC || !CosmPC->GetMapOverlayFlag(ECosmMapOverlay::ManeuverPreview))
	{
		return;
	}
	FCosmManeuverNode Node;
	if (!CosmPC->GetSelectedManeuverNode(Node) || !Node.bValid)
	{
		return;
	}
	FCosmManeuverHandleScreen Gizmo;
	if (!MapPawn.GetManeuverHandleScreen(const_cast<APlayerController*>(&PC), Gizmo) || !Gizmo.bValid)
	{
		return;
	}
	if (Gizmo.Center.X < -120.0 || Gizmo.Center.Y < -120.0
		|| Gizmo.Center.X > ScreenW + 120.0 || Gizmo.Center.Y > ScreenH + 120.0)
	{
		return;
	}

	static const FLinearColor AxisColors[3] = {
		FLinearColor(0.35f, 1.0f, 0.51f, 1.0f),
		FLinearColor(0.78f, 0.49f, 1.0f, 1.0f),
		FLinearColor(0.35f, 0.67f, 1.0f, 1.0f) };
	static const TCHAR* AxisNames[3] = { TEXT("PRO"), TEXT("NRM"), TEXT("RAD") };
	const int32 Hovered = MapPawn.GetHoveredManeuverHandle();
	const bool bTimeActive = CosmPC->IsManeuverTimeDragging();
	const bool bTimeHovered = bTimeActive || MapPawn.IsManeuverTimeHandleHovered();

	// Center hub ring: press and drag along the orbit to scrub T+/T-.
	const double RingRadius = CosmVisualizationMath::ManeuverTimeHandleScreenRadiusPx();
	const FLinearColor TimeColor = bTimeActive
		? FLinearColor(1.0f, 0.78f, 0.28f, 1.0f)
		: (bTimeHovered ? FLinearColor::White : FLinearColor(0.84f, 0.68f, 1.0f, 0.72f));
	const int32 RingSegments = 24;
	for (int32 S = 0; S < RingSegments; ++S)
	{
		const double A0 = 2.0 * UE_DOUBLE_PI * S / RingSegments;
		const double A1 = 2.0 * UE_DOUBLE_PI * (S + 1) / RingSegments;
		DrawLine(Gizmo.Center.X + FMath::Cos(A0) * RingRadius,
			Gizmo.Center.Y + FMath::Sin(A0) * RingRadius,
			Gizmo.Center.X + FMath::Cos(A1) * RingRadius,
			Gizmo.Center.Y + FMath::Sin(A1) * RingRadius,
			TimeColor, bTimeActive ? 2.8f : (bTimeHovered ? 2.2f : 1.3f));
	}
	for (int32 H = 0; H < 6; ++H)
	{
		const int32 Axis = H / 2;
		const bool bHovered = H == Hovered;
		const FLinearColor Color = bHovered ? FLinearColor::White : AxisColors[Axis];
		DrawLine(Gizmo.Center.X, Gizmo.Center.Y,
			Gizmo.Handle[H].X, Gizmo.Handle[H].Y, Color, bHovered ? 2.6f : 1.7f);
		const float Box = bHovered ? 9.0f : 6.0f;
		DrawRect(Color, Gizmo.Handle[H].X - Box * 0.5f, Gizmo.Handle[H].Y - Box * 0.5f, Box, Box);
	}
	DrawRect(bTimeActive ? TimeColor : FLinearColor(1.0f, 1.0f, 1.0f, 0.95f),
		Gizmo.Center.X - 3.0f, Gizmo.Center.Y - 3.0f, 6.0f, 6.0f);

	double NodeEtaSec = 0.0;
	if (UWorld* World = GetWorld())
	{
		if (const UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>())
		{
			NodeEtaSec = FMath::Max(0.0, Node.NodeTimeSec - Time->GetUniverseTime());
		}
	}
	FString TimeText = FString::Printf(TEXT("T+ %s"), *FormatDuration(NodeEtaSec));
	if (bTimeActive)
	{
		TimeText += TEXT("   DRAG T+/T-   ESC CANCEL");
	}
	else if (bTimeHovered)
	{
		TimeText += TEXT("   DRAG T+/T- ALONG ORBIT");
	}
	const float TimeLabelX = static_cast<float>(FMath::Clamp(
		Gizmo.Center.X + RingRadius + 8.0, 8.0,
		FMath::Max(8.0, ScreenW - (bTimeHovered ? 320.0 : 140.0))));
	const float TimeLabelY = static_cast<float>(FMath::Clamp(
		Gizmo.Center.Y - 7.0, 8.0, FMath::Max(8.0, ScreenH - 24.0)));
	DrawTextShadowed(TimeText, TimeLabelX, TimeLabelY,
		bTimeActive ? FLinearColor(1.0f, 0.82f, 0.34f, 1.0f)
			: (bTimeHovered ? FLinearColor::White
				: FLinearColor(0.84f, 0.78f, 1.0f, 0.86f)),
		bTimeHovered ? 0.76f : 0.68f, false);

	const double Values[3] = { Node.ProgradeMps, Node.NormalMps, Node.RadialMps };
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		// Anchor the label near the positive handle, clamped to the viewport.
		const FVector2D HandlePos = Gizmo.Handle[Axis * 2];
		const double MidX = (Gizmo.Center.X + HandlePos.X) * 0.5 + 10.0;
		const double MidY = (Gizmo.Center.Y + HandlePos.Y) * 0.5 - 9.0;
		const float LabelX = static_cast<float>(FMath::Clamp(MidX, 8.0, FMath::Max(8.0, ScreenW - 150.0)));
		const float LabelY = static_cast<float>(FMath::Clamp(MidY, 8.0, FMath::Max(8.0, ScreenH - 24.0)));
		DrawTextShadowed(FString::Printf(TEXT("%s %+.1f m/s"), AxisNames[Axis], Values[Axis]),
			LabelX, LabelY, AxisColors[Axis], 0.74f, false);
	}
	if (CosmPC->IsManeuverHandleDragging())
	{
		float X, Y;
		if (CosmPC->GetMousePosition(X, Y))
		{
			DrawTextShadowed(FString::Printf(TEXT("%+.2f m/s"), CosmPC->GetMapDragDelta()),
				FMath::Clamp(X + 14.f, 4.f, ScreenW - 120.f), FMath::Max(4.f, Y - 19.f), FLinearColor::White, 0.84f, false);
		}
	}
	else if (Hovered >= 0)
	{
		const float HoverX = static_cast<float>(FMath::Clamp(
			Gizmo.Handle[Hovered].X + 12.0, 8.0, FMath::Max(8.0, ScreenW - 150.0)));
		const float HoverY = static_cast<float>(FMath::Clamp(
			Gizmo.Handle[Hovered].Y + 10.0, 8.0, FMath::Max(8.0, ScreenH - 24.0)));
		DrawTextShadowed(TEXT("DRAG / WHEEL  (Shift fine)"), HoverX, HoverY,
			FLinearColor::White, 0.68f, false);
	}
}

void ACosmSystemMapHUD::DrawTimeBadge()
{
	UWorld* World = GetWorld();
	UCosmTimeSubsystem* Time = World ? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	if (!Time || !GEngine)
	{
		return;
	}

	const double Warp = Time->GetEffectiveWarpRate();
	const double RequestedWarp = Time->GetRequestedWarpRate();
	const FString TimeText = FString::Printf(TEXT("T+ %s"), *FormatTime(Time->GetUniverseTime()));
	FString WarpText = Warp >= 1.0
		? FString::Printf(TEXT("TIME WARP  x%.0f"), Warp)
		: FString::Printf(TEXT("TIME WARP  x%.1f"), Warp);
	if (Time->IsWarpLocked() && FMath::Abs(RequestedWarp - Warp) > 0.01)
	{
		WarpText += FString::Printf(TEXT("  (queued x%.0f)"), RequestedWarp);
	}
	else if (Warp < RequestedWarp - 0.01)
	{
		WarpText += FString::Printf(TEXT("  (safety x%.0f)"), Warp);
	}

	const ACosmPlayerController* PC =
		Cast<ACosmPlayerController>(GetOwningPlayerController());
	const double Fps = PC ? PC->GetSmoothedFps() : 0.0;

	const float BoxW = 246.0f;
	const float BoxH = Fps > 0.0 ? 78.0f : 58.0f;
	const float X = ScreenW - BoxW - 22.0f;
	const float Y = 20.0f;

	DrawRect(PanelColor, X, Y, BoxW, BoxH);
	DrawRect(FLinearColor(0.85f, 0.68f, 0.25f, 0.65f), X, Y, BoxW, 2.0f);
	DrawTextShadowed(TimeText, X + 14.0f, Y + 9.0f, FLinearColor::White, 1.0f, false);
	DrawTextShadowed(WarpText, X + 14.0f, Y + 31.0f, FLinearColor(0.85f, 0.78f, 0.55f, 1.0f), 0.86f, false);
	if (Fps > 0.0)
	{
		DrawTextShadowed(
			FString::Printf(TEXT("FPS %.0f   %.1f ms"), Fps, 1000.0 / Fps),
			X + 14.0f, Y + 53.0f, FLinearColor(0.62f, 0.88f, 0.68f, 1.0f),
			0.82f, false);
	}
}

const FCosmBodyInfo* ACosmSystemMapHUD::FindBody(const FCosmBodyHandle& Handle) const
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

FString ACosmSystemMapHUD::BodyTypeLabel(const FCosmBodyInfo& Body) const
{
	if (!Body.ParentHandle.IsValid())
	{
		return TEXT("Star");
	}
	if (!Body.bHasSurface)
	{
		return TEXT("Small body");
	}
	const FCosmBodyInfo* Parent = FindBody(Body.ParentHandle);
	if (Parent && Parent->ParentHandle.IsValid())
	{
		return TEXT("Moon");
	}
	return TEXT("Planet");
}

FString ACosmSystemMapHUD::FormatKm(double Meters) const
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

FString ACosmSystemMapHUD::FormatDuration(double Seconds) const
{
	if (Seconds >= 86400.0)
	{
		return FString::Printf(TEXT("%.2f d"), Seconds / 86400.0);
	}
	if (Seconds >= 3600.0)
	{
		return FString::Printf(TEXT("%.1f h"), Seconds / 3600.0);
	}
	if (Seconds >= 60.0)
	{
		return FString::Printf(TEXT("%.1f min"), Seconds / 60.0);
	}
	return FString::Printf(TEXT("%.0f s"), Seconds);
}

FString ACosmSystemMapHUD::FormatTime(double Seconds) const
{
	if (Seconds >= 86400.0)
	{
		return FString::Printf(TEXT("%.2f d"), Seconds / 86400.0);
	}
	if (Seconds >= 3600.0)
	{
		return FString::Printf(TEXT("%.1f h"), Seconds / 3600.0);
	}
	return FString::Printf(TEXT("%.0f s"), Seconds);
}

void ACosmSystemMapHUD::DrawTextShadowed(const FString& Text, float X, float Y, const FLinearColor& Color, float Scale, bool bLarge)
{
	if (!GEngine || Text.IsEmpty())
	{
		return;
	}

	UFont* Font = bLarge ? GEngine->GetLargeFont() : GEngine->GetMediumFont();
	if (!Font)
	{
		return;
	}

	DrawText(Text, FLinearColor(0.0f, 0.0f, 0.0f, 0.85f), X + 1.0f, Y + 1.0f, Font, Scale, false);
	DrawText(Text, Color, X, Y, Font, Scale, false);
}
