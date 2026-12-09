#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "CosmOrbitalTypes.h"
#include "CosmSystemMapHUD.generated.h"

class AVessel;

/**
 * 2D overlay for the interactive 3D system map.
 *
 * The map itself is drawn in world space by ACosm3DMapPawn (orbits, SOI
 * spheres, markers, vessel trajectory). This HUD only paints the focus/vessel
 * readout, time-warp badge and control hints, so the 3D view stays unobstructed.
 */
UCLASS()
class COSMFOUNDRY_API ACosmSystemMapHUD : public AHUD
{
	GENERATED_BODY()

public:
	ACosmSystemMapHUD();

	virtual void DrawHUD() override;

	UFUNCTION(BlueprintCallable, Category = "Cosm|Map")
	void SetMapVisible(bool bInVisible);

	/** Hide the screen-space night sky and map overlay while the VAB owns the view. */
	void SetVabHidden(bool bInHidden) { bVabHidden = bInHidden; }

	UFUNCTION(BlueprintPure, Category = "Cosm|Map")
	bool IsMapVisible() const { return bVisible; }

	/** Hit-test a functional-building icon drawn around a planet. */
	bool HitTestColonyBuildingAtScreen(
		const FVector2D& ScreenPos, FCosmBodyHandle& OutBody,
		FVector& OutFocusDir, FString& OutLabel) const;

	UPROPERTY(EditAnywhere, Category = "Map|Style")
	FLinearColor PanelColor = FLinearColor(0.020f, 0.032f, 0.052f, 0.86f);

	UPROPERTY(EditAnywhere, Category = "Map|Style")
	FLinearColor VesselColor = FLinearColor(1.0f, 0.82f, 0.16f, 1.0f);

protected:
	bool bVabHidden = false;
	struct FNightStar
	{
		FVector Dir = FVector::ZeroVector;
		FLinearColor Color = FLinearColor::White;
		float Size = 1.0f;
		float Alpha = 1.0f;
	};

	void RefreshBodies();
	void DrawInfoPanel();
	void DrawTimeBadge();
	void DrawNightSky();
	void DrawBodyOrbits2D();
	void DrawColonyMarkers2D();
	void DrawVesselOrbit2D();
	void DrawVesselOrbit2DFor(AVessel& Vessel, const FLinearColor& Color);
	/** 2D fallback line: true when a solid body sphere covers this 3D segment. */
	bool IsUniverseSegmentHidden(
		const class ACosm3DMapPawn* MapPawn,
		const FVector& A,
		const FVector& B) const;
	void BuildNightStars();
	void DrawTextShadowed(const FString& Text, float X, float Y, const FLinearColor& Color, float Scale, bool bLarge);

	const FCosmBodyInfo* FindBody(const FCosmBodyHandle& Handle) const;
	FString BodyTypeLabel(const FCosmBodyInfo& Body) const;
	FString FormatKm(double Meters) const;
	FString FormatDuration(double Seconds) const;
	FString FormatTime(double Seconds) const;

	TArray<FCosmBodyInfo> Bodies;
	FCosmBodyHandle FocusHandle;
	int32 ScreenW = 1920;
	int32 ScreenH = 1080;
	bool bVisible = false;

	struct FBuildingMarker
	{
		FVector2D Screen = FVector2D::ZeroVector;
		FCosmBodyHandle Body;
		FVector FocusDir = FVector::ZeroVector;
		FString Label;
	};
	TArray<FBuildingMarker> BuildingMarkers;
	int32 LastBuildingMarkerCount = -1;

	static TArray<FNightStar> NightStars;
	static bool bNightStarsBuilt;
};
