#include "CosmColonyViewPawn.h"

#include "Camera/CameraComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "ProceduralMeshComponent.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "CosmColonyState.h"
#include "CosmColonyManagement.h"
#include "CosmCareerSubsystem.h"
#include "CosmInterbodySubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "CosmColonySubsystem.h"
#include "CosmColonyTypes.h"
#include "CosmBuildManager.h"
#include "CosmConstructionSite.h"
#include "CosmHexGrid.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetTypes.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlayerController.h"
#include "GameFramework/PlayerController.h"

ACosmColonyViewPawn::ACosmColonyViewPawn()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;

	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Root->SetMobility(EComponentMobility::Movable);
	SetRootComponent(Root);

	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("ColonyCamera"));
	Camera->SetupAttachment(Root);
	Camera->bUsePawnControlRotation = false;
	Camera->SetFieldOfView(60.0f);
	Camera->PostProcessSettings.bOverride_MotionBlurAmount = true;
	Camera->PostProcessSettings.MotionBlurAmount = 0.0f;
	Camera->PostProcessSettings.bOverride_BloomIntensity = true;
	Camera->PostProcessSettings.BloomIntensity = 0.35f;

	// The colony view can be on the night side; a camera-mounted fill keeps the
	// district lines and the planet readable without touching world lighting.
	FillLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("ColonyFill"));
	FillLight->SetupAttachment(Camera);
	FillLight->SetMobility(EComponentMobility::Movable);
	FillLight->SetIntensity(4.0e7f);
	FillLight->SetAttenuationRadius(1.0e9f);
	FillLight->SetLightColor(FLinearColor(0.70f, 0.82f, 1.0f));
	FillLight->SetCastShadows(false);

	auto MakeGridMesh = [this, Root](const TCHAR* Name)
	{
		UProceduralMeshComponent* Mesh =
			CreateDefaultSubobject<UProceduralMeshComponent>(Name);
		Mesh->SetupAttachment(Root);
		Mesh->SetMobility(EComponentMobility::Movable);
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->SetGenerateOverlapEvents(false);
		Mesh->SetCastShadow(false);
		Mesh->bUseAsyncCooking = false;
		Mesh->SetBoundsScale(8.0f);
		return Mesh;
	};
	GridMesh = MakeGridMesh(TEXT("ColonyGridMesh"));
	StateMesh = MakeGridMesh(TEXT("ColonyStateMesh"));

	SetActorEnableCollision(false);
}

void ACosmColonyViewPawn::Setup(
	ACosmPlanetActor* InPlanet,
	UCosmColonySubsystem* InColony,
	const FCosmBodyHandle& InBody,
	const FVector& InFocusDir)
{
	Planet = InPlanet;
	Colony = InColony;
	BodyHandle = InBody;
	FocusDir = InFocusDir.GetSafeNormal();
	if (FocusDir.IsNearlyZero())
	{
		FocusDir = FVector(0.0, 0.0, 1.0);
	}

	SelectedTile = FCosmTileId();
	if (Colony.IsValid() && Planet.IsValid())
	{
		// Prefer the district under the requested focus direction (map
		// building icon / camera focus); otherwise fall back to the main base.
		const int32 FocusCell = Colony->FindTileAtDir(Planet.Get(), FocusDir);
		if (FocusCell != INDEX_NONE)
		{
			if (const FCosmTileState* FocusState =
				Colony->GetTileState(Planet.Get(), FocusCell))
			{
				if (!FocusState->ColonyId.IsNone())
				{
					if (UCosmHexGrid* Grid = Colony->GetGrid(Planet.Get()))
					{
						SelectedTile = FCosmTileId{
							Grid->GetFrequency(), FocusCell };
					}
				}
			}
		}
		if (!SelectedTile.IsValid())
		{
			if (const FCosmBodyColonyState* Body = Colony->FindBodyState(
				Colony->GetBodyName(Planet.Get())))
			{
				if (!Body->Colonies.IsEmpty() && !Body->Colonies[0].Tiles.IsEmpty())
				{
					SelectedTile = Body->Colonies[0].Tiles[0];
				}
			}
		}
	}
	RoutePath.Reset();
	bRouteMode = false;
	CellOverlayScale.Reset();
	bGridMeshBuilt = false;

	if (Planet.IsValid() && Planet->GetRootComponent())
	{
		GridMesh->AttachToComponent(
			Planet->GetRootComponent(),
			FAttachmentTransformRules::KeepWorldTransform);
		StateMesh->AttachToComponent(
			Planet->GetRootComponent(),
			FAttachmentTransformRules::KeepWorldTransform);
		GridMesh->SetRelativeLocation(FVector::ZeroVector);
		StateMesh->SetRelativeLocation(FVector::ZeroVector);
		GridMesh->SetRelativeRotation(FRotator::ZeroRotator);
		StateMesh->SetRelativeRotation(FRotator::ZeroRotator);
		const FVector ParentScale = Planet->GetActorScale3D();
		const double RadiusCm = FMath::Max(Planet->GetRadiusMeters() * 100.0, 1.0);
		GridMesh->SetRelativeScale3D(FVector(RadiusCm) / ParentScale);
		StateMesh->SetRelativeScale3D(FVector(RadiusCm) / ParentScale);
		GridMesh->SetVisibility(false);
		StateMesh->SetVisibility(false);
	}

	// The engine debug material is unlit and samples vertex color, so the
	// planet-wide grid needs no content asset.
	UMaterialInterface* GridMaterial = LoadObject<UMaterialInterface>(
		nullptr, TEXT("/Engine/EngineDebugMaterials/VertexColorMaterial.VertexColorMaterial"));
	if (!GridMaterial)
	{
		GridMaterial = UMaterial::GetDefaultMaterial(MD_Surface);
	}
	GridMesh->SetMaterial(0, GridMaterial);
	StateMesh->SetMaterial(0, GridMaterial);

	DistanceM = FMath::Max(Planet->GetRadiusMeters() * 1.25, 100000.0);
	ReferenceDistanceM = DistanceM;
	AlignCameraToLocalDirection(FocusDir);
	Status = TEXT("3D colony view  ·  hold the look mouse button to orbit  ·  wheel to zoom  ·  click a district");
	UpdateCamera();
	BuildGridMesh();

	// The default state is the main base view: select the first district and
	// put the controllable camera over its building cluster.
	if (SelectedTile.IsValid() && HasSelectedColony())
	{
		FocusDistrict(SelectedTile, true);
	}
}

void ACosmColonyViewPawn::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	CancelBuildingPlacement();
	Super::EndPlay(EndPlayReason);
}

void ACosmColonyViewPawn::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!Planet.IsValid() || !Camera)
	{
		return;
	}
	UpdateCamera();

	if (bPlacingBuilding)
	{
		UpdateBuildingPreview();
	}

	if (bGridMeshBuilt)
	{
		if (bDistrictFocus)
		{
			// District close-up: the planet-wide tile bands are visual noise and
			// can cover the sky from a low camera; hide them until overview.
			GridMesh->SetVisibility(false, true);
			StateMesh->SetVisibility(false, true);
			return;
		}
		const double NewWidth = GetLodLineWidthM();
		if (!FMath::IsNearlyEqual(NewWidth, GridLineWidthM, 0.01))
		{
			GridLineWidthM = NewWidth;
			RebuildGridMesh(GridLineWidthM);
			RebuildStateMesh();
		}

		// Background survey/claim can change state without a UI action. Refresh
		// the small state mesh at low frequency, never the planet-wide base.
		StateRefreshTimer -= DeltaSeconds;
		if (StateRefreshTimer <= 0.0f)
		{
			StateRefreshTimer = (Layer == ECosmColonyLayer::Supply
				|| Layer == ECosmColonyLayer::Logistics) ? 1.0f : 5.0f;
			RebuildStateMesh();
		}
	}
}

void ACosmColonyViewPawn::UpdateCamera()
{
	if (!Planet.IsValid() || !Camera)
	{
		return;
	}

	const FVector Center = GetBodyCenterWorldCm();
	const double RadiusCm = FMath::Max(Planet->GetRadiusMeters(), 1.0) * 100.0;

	if (bDistrictFocus && !DistrictFocusWorldCm.IsNearlyZero())
	{
		// Recompute from the current planet transform every tick; the planet
		// keeps moving on its orbit while the colony view is open.
		DistrictFocusWorldCm = GetSurfaceWorldCm(DistrictFocusLocalDir, 25.0);
		const FVector FocusUp =
			(DistrictFocusWorldCm - Center).GetSafeNormal();
		const FVector Ref = FMath::Abs(FocusUp.Z) > 0.9
			? FVector(1.0, 0.0, 0.0) : FVector(0.0, 0.0, 1.0);
		const FVector East = FVector::CrossProduct(FocusUp, Ref).GetSafeNormal();
		const FVector North = FVector::CrossProduct(FocusUp, East).GetSafeNormal();
		const double YawRad = FMath::DegreesToRadians(DistrictYawDeg);
		const double PitchRad = FMath::DegreesToRadians(DistrictPitchDeg);
		const FVector Tangent =
			East * FMath::Cos(YawRad) + North * FMath::Sin(YawRad);
		const FVector ViewDir =
			(FocusUp * FMath::Sin(PitchRad) + Tangent * FMath::Cos(PitchRad))
				.GetSafeNormal();
		const FVector CamPos = DistrictFocusWorldCm
			+ ViewDir * (DistrictDistanceM * 100.0);
		// Surface-relative look: the local radial is screen-up, so the horizon
		// stays level instead of rolling with the planet's north pole.
		const FVector ToFocus =
			(DistrictFocusWorldCm - CamPos).GetSafeNormal();
		SetActorLocation(CamPos, false, nullptr, ETeleportType::TeleportPhysics);
		Camera->SetRelativeLocationAndRotation(FVector::ZeroVector,
			FRotationMatrix::MakeFromXZ(ToFocus, FocusUp).Rotator());
		return;
	}

	const FVector Pole = Planet->GetActorUpVector().GetSafeNormal();
	const FVector Ref = FMath::Abs(Pole.Z) > 0.9
		? FVector(1.0, 0.0, 0.0) : FVector(0.0, 0.0, 1.0);
	const FVector East = FVector::CrossProduct(Pole, Ref).GetSafeNormal();
	const FVector North = FVector::CrossProduct(Pole, East).GetSafeNormal();

	const double YawRad = FMath::DegreesToRadians(YawDeg);
	const double PitchRad = FMath::DegreesToRadians(PitchDeg);
	const FVector Tangent =
		East * FMath::Cos(YawRad) + North * FMath::Sin(YawRad);
	const FVector ViewDir =
		(Pole * FMath::Sin(PitchRad) + Tangent * FMath::Cos(PitchRad))
			.GetSafeNormal();

	// Always orbit the sphere centre: the planet stays centred while the
	// camera can rotate freely and zoom by altitude.
	const FVector CamPos = Center + ViewDir * (RadiusCm + DistanceM * 100.0);
	SetActorLocation(CamPos, false, nullptr, ETeleportType::TeleportPhysics);
	Camera->SetRelativeLocationAndRotation(FVector::ZeroVector,
		(Center - CamPos).Rotation());
}

void ACosmColonyViewPawn::AlignCameraToLocalDirection(const FVector& LocalDir)
{
	if (!Planet.IsValid())
	{
		YawDeg = 0.0;
		PitchDeg = 20.0;
		return;
	}
	const FVector Pole = Planet->GetActorUpVector().GetSafeNormal();
	const FVector Ref = FMath::Abs(Pole.Z) > 0.9
		? FVector(1.0, 0.0, 0.0) : FVector(0.0, 0.0, 1.0);
	const FVector East = FVector::CrossProduct(Pole, Ref).GetSafeNormal();
	const FVector North = FVector::CrossProduct(Pole, East).GetSafeNormal();
	FVector WorldDir =
		Planet->GetActorTransform().TransformVectorNoScale(LocalDir.GetSafeNormal());
	if (WorldDir.IsNearlyZero())
	{
		WorldDir = Pole;
	}
	PitchDeg = FMath::Clamp(
		FMath::RadiansToDegrees(FMath::Asin(
			FMath::Clamp(FVector::DotProduct(WorldDir, Pole), -1.0, 1.0))),
		-85.0, 85.0);
	YawDeg = FMath::RadiansToDegrees(FMath::Atan2(
		FVector::DotProduct(WorldDir, North),
		FVector::DotProduct(WorldDir, East)));
}

FVector ACosmColonyViewPawn::GetCameraDirectionLocal() const
{
	if (!Planet.IsValid() || !Camera)
	{
		return FVector(0.0, 0.0, 1.0);
	}
	const FVector WorldDir =
		(Camera->GetComponentLocation() - GetBodyCenterWorldCm()).GetSafeNormal();
	return Planet->GetActorTransform().InverseTransformVectorNoScale(WorldDir);
}

double ACosmColonyViewPawn::GetLodLineWidthM() const
{
	// Keep the line width in a readable screen-space band as altitude changes.
	if (DistanceM < 150000.0)
	{
		return 250.0;
	}
	if (DistanceM < 500000.0)
	{
		return 700.0;
	}
	if (DistanceM < 1500000.0)
	{
		return 1800.0;
	}
	return 4500.0;
}

FVector ACosmColonyViewPawn::GetSurfaceWorldCm(const FVector& LocalDir, double OffsetM) const
{
	if (!Planet.IsValid() || !Planet->GetPlanetDefinition())
	{
		return FVector::ZeroVector;
	}
	const UPlanetDefinition& Definition = *Planet->GetPlanetDefinition();
	double HeightM = Planet->GetHeightAtDirMeters(LocalDir);
	if (Definition.bHasOcean)
	{
		HeightM = FMath::Max(HeightM, Definition.SeaLevelMeters);
	}
	const double RadiusM = Definition.RadiusMeters + HeightM + OffsetM;
	return GetBodyCenterWorldCm() + Planet->GetActorTransform().TransformVectorNoScale(
		LocalDir.GetSafeNormal() * RadiusM * 100.0);
}

FVector ACosmColonyViewPawn::GetBodyCenterWorldCm() const
{
	return Planet.IsValid() ? Planet->GetActorLocation() : FVector::ZeroVector;
}

void ACosmColonyViewPawn::RebuildOverlay()
{
	RebuildStateMesh();
}

void ACosmColonyViewPawn::AddDirectionQuad(
	TArray<FVector>& Vertices,
	TArray<int32>& Triangles,
	TArray<FVector>& Normals,
	TArray<FLinearColor>& Colors,
	const FVector& A,
	const FVector& B,
	double WidthNorm,
	const FLinearColor& Color)
{
	const FVector Mid = (A + B).GetSafeNormal();
	FVector Side = FVector::CrossProduct(B - A, Mid).GetSafeNormal();
	if (Side.IsNearlyZero())
	{
		Side = FVector::CrossProduct(Mid, FVector::UpVector).GetSafeNormal();
	}
	if (Side.IsNearlyZero())
	{
		return;
	}
	Side *= WidthNorm * 0.5;

	const int32 Base = Vertices.Num();
	Vertices.Add(A - Side);
	Vertices.Add(B - Side);
	Vertices.Add(B + Side);
	Vertices.Add(A + Side);
	for (int32 Index = 0; Index < 4; ++Index)
	{
		Normals.Add(Mid);
		Colors.Add(Color);
	}
	Triangles.Add(Base);
	Triangles.Add(Base + 2);
	Triangles.Add(Base + 1);
	Triangles.Add(Base);
	Triangles.Add(Base + 3);
	Triangles.Add(Base + 2);
}

void ACosmColonyViewPawn::AddCellOutline(
	TArray<FVector>& Vertices,
	TArray<int32>& Triangles,
	TArray<FVector>& Normals,
	TArray<FLinearColor>& Colors,
	int32 CellIndex,
	const FLinearColor& Color,
	double WidthScale,
	bool bAddSpokes)
{
	if (!Planet.IsValid() || !Colony.IsValid()
		|| !CellOverlayScale.IsValidIndex(CellIndex))
	{
		return;
	}
	UCosmHexGrid* Grid = Colony->GetGrid(Planet.Get());
	if (!Grid)
	{
		return;
	}
	TArray<FVector> Corners;
	Grid->CopyCorners(CellIndex, Corners);
	if (Corners.Num() < 3)
	{
		return;
	}

	const double RadiusM = FMath::Max(Planet->GetRadiusMeters(), 1.0);
	const double WidthNorm =
		(GridLineWidthM / RadiusM) * FMath::Max(WidthScale, 0.1);
	const double Scale = CellOverlayScale[CellIndex] * 1.00003;
	auto PointAt = [&Corners, Scale](int32 Index)
	{
		return Corners[Index].GetSafeNormal() * Scale;
	};

	for (int32 Index = 0; Index < Corners.Num(); ++Index)
	{
		AddDirectionQuad(
			Vertices, Triangles, Normals, Colors,
			PointAt(Index), PointAt((Index + 1) % Corners.Num()),
			WidthNorm, Color);
	}

	if (bAddSpokes)
	{
		const FVector Center = Grid->GetCenterDir(CellIndex).GetSafeNormal() * Scale;
		for (int32 Index = 0; Index < Corners.Num(); ++Index)
		{
			AddDirectionQuad(
				Vertices, Triangles, Normals, Colors,
				Center, PointAt(Index), WidthNorm * 0.6, Color);
		}
		for (int32 Index = 0; Index < Corners.Num(); ++Index)
		{
			const FVector A = (Center
				+ (PointAt(Index) - Center) * 0.52).GetSafeNormal() * Scale;
			const FVector B = (Center
				+ (PointAt((Index + 1) % Corners.Num()) - Center) * 0.52)
				.GetSafeNormal() * Scale;
			AddDirectionQuad(
				Vertices, Triangles, Normals, Colors,
				A, B, WidthNorm * 0.55, Color);
		}
	}
}

void ACosmColonyViewPawn::BuildGridMesh()
{
	if (!Planet.IsValid() || !Colony.IsValid())
	{
		return;
	}
	UCosmHexGrid* Grid = Colony->GetGrid(Planet.Get());
	if (!Grid || !Grid->IsBuilt())
	{
		return;
	}

	const UPlanetDefinition* Definition = Planet->GetPlanetDefinition();
	const double RadiusM = FMath::Max(Planet->GetRadiusMeters(), 1.0);
	const double OffsetM = FMath::Clamp(RadiusM * 0.0012, 1500.0, 8000.0);
	const int32 CellCount = Grid->GetCellCount();
	CellOverlayScale.SetNum(CellCount);

	const double BuildStartSec = FPlatformTime::Seconds();
	for (int32 CellIndex = 0; CellIndex < CellCount; ++CellIndex)
	{
		const FVector Center = Grid->GetCenterDir(CellIndex).GetSafeNormal();
		double HeightM = Planet->GetHeightAtDirMeters(Center);
		if (Definition && Definition->bHasOcean)
		{
			HeightM = FMath::Max(HeightM, Definition->SeaLevelMeters);
		}
		CellOverlayScale[CellIndex] =
			(RadiusM + HeightM + OffsetM) / RadiusM;
	}
	UE_LOG(LogTemp, Display,
		TEXT("CosmColonyView: sampled %d cells in %.1f ms"),
		CellCount, (FPlatformTime::Seconds() - BuildStartSec) * 1000.0);

	bGridMeshBuilt = true;
	GridLineWidthM = GetLodLineWidthM();
	RebuildGridMesh(GridLineWidthM);
	RebuildStateMesh();
	GridMesh->SetVisibility(true);
	StateMesh->SetVisibility(true);
}

void ACosmColonyViewPawn::RebuildGridMesh(double LineWidthM)
{
	if (!Planet.IsValid() || !Colony.IsValid() || !bGridMeshBuilt)
	{
		return;
	}
	UCosmHexGrid* Grid = Colony->GetGrid(Planet.Get());
	if (!Grid)
	{
		return;
	}

	const double RadiusM = FMath::Max(Planet->GetRadiusMeters(), 1.0);
	const double WidthNorm = FMath::Max(LineWidthM, 1.0) / RadiusM;
	const FLinearColor BaseColor(0.06f, 0.32f, 0.80f, 0.85f);

	TArray<FVector> Vertices;
	TArray<int32> Triangles;
	TArray<FVector> Normals;
	TArray<FLinearColor> Colors;
	TArray<FVector2D> UVs;
	TArray<FProcMeshTangent> Tangents;
	Vertices.Reserve(Grid->GetCellCount() * 12);
	Triangles.Reserve(Grid->GetCellCount() * 36);
	TSet<FIntVector> SeenEdges;
	const double BuildStartSec = FPlatformTime::Seconds();

	for (int32 CellIndex = 0; CellIndex < Grid->GetCellCount(); ++CellIndex)
	{
		TArray<FVector> Corners;
		Grid->CopyCorners(CellIndex, Corners);
		if (Corners.Num() < 3 || !CellOverlayScale.IsValidIndex(CellIndex))
		{
			continue;
		}
		const double Scale = CellOverlayScale[CellIndex];
		for (int32 Index = 0; Index < Corners.Num(); ++Index)
		{
			const FVector A = Corners[Index].GetSafeNormal() * Scale;
			const FVector B = Corners[(Index + 1) % Corners.Num()]
				.GetSafeNormal() * Scale;
			const FVector Mid = (A + B).GetSafeNormal();
			const FIntVector Key(
				FMath::RoundToInt(Mid.X * 1000000.0),
				FMath::RoundToInt(Mid.Y * 1000000.0),
				FMath::RoundToInt(Mid.Z * 1000000.0));
			if (SeenEdges.Contains(Key))
			{
				continue;
			}
			SeenEdges.Add(Key);
			AddDirectionQuad(
				Vertices, Triangles, Normals, Colors, A, B, WidthNorm, BaseColor);
		}
	}

	GridMesh->CreateMeshSection_LinearColor(
		0, Vertices, Triangles, Normals, UVs, Colors, Tangents, false);
	GridMesh->SetVisibility(Vertices.Num() > 0);
	UE_LOG(LogTemp, Display,
		TEXT("CosmColonyView: grid mesh %d quads in %.1f ms (width %.0f m)"),
		Vertices.Num() / 4, (FPlatformTime::Seconds() - BuildStartSec) * 1000.0,
		LineWidthM);
}

void ACosmColonyViewPawn::SetLayer(ECosmColonyLayer InLayer, FName ResourceId)
{
	Layer = InLayer;
	LayerResource = ResourceId;
	RebuildStateMesh();
}

void ACosmColonyViewPawn::RebuildStateMesh()
{
	if (!Planet.IsValid() || !Colony.IsValid() || !bGridMeshBuilt)
	{
		return;
	}
	if (bDistrictFocus)
	{
		StateMesh->SetVisibility(false, true);
		return;
	}
	UCosmHexGrid* Grid = Colony->GetGrid(Planet.Get());
	if (!Grid)
	{
		return;
	}

	TArray<FVector> Vertices;
	TArray<int32> Triangles;
	TArray<FVector> Normals;
	TArray<FLinearColor> Colors;
	TArray<FVector2D> UVs;
	TArray<FProcMeshTangent> Tangents;

	const FLinearColor ClaimedColor(0.08f, 1.0f, 0.42f, 1.0f);
	const FLinearColor SurveyColor(0.25f, 0.85f, 1.0f, 0.95f);
	const FLinearColor SelectedColor(1.0f, 0.65f, 0.05f, 1.0f);
	const FLinearColor RouteColor(0.05f, 0.95f, 1.0f, 0.95f);

	if (const FCosmBodyColonyState* Body = Colony->FindBodyState(
		Colony->GetBodyName(Planet.Get())))
	{
		const auto* Program = GetGameInstance() ? GetGameInstance()->GetSubsystem<UCosmCareerSubsystem>() : nullptr;
		const FLinearColor Red(1.0f, 0.05f, 0.09f);
		const FLinearColor Violet(0.8f, 0.16f, 1.0f);
		for (const auto& Pair : Body->Tiles)
		{
			const auto& Tile = Pair.Value;
			const bool bClaimed = !Tile.ColonyId.IsNone();
			FLinearColor Color = bClaimed ? ClaimedColor : SurveyColor;
			if (Layer == ECosmColonyLayer::Nature || (!bClaimed && !Tile.bSurveyed)) { continue; }
			if (Layer == ECosmColonyLayer::Minerals)
			{
				if (Program && !Program->IsSurveyed(Body->BodyName, Pair.Key)) { continue; }
				FCosmTileAttributes Info;
				if (!Colony->GetTileAttributes(Planet.Get(), Pair.Key.CellIndex, Info)) { continue; }
				int32 Rank = 0;
				for (const auto& Deposit : Info.Deposits)
				{
					const double* Left = Tile.DepositRemaining.Find(Deposit.ResourceId);
					if ((Left ? *Left : Deposit.ReserveUnits) <= 0.0) { continue; }
					const int32 Value = Deposit.ResourceId == TEXT("RareMinerals") ? 3 :
						Deposit.ResourceId == TEXT("Metal") ? 2 : Deposit.ResourceId == TEXT("Water") ? 1 : 0;
					Rank = FMath::Max(Rank, Value);
				}
				if (!Rank) { continue; }
				Color = Rank == 3 ? Violet : Rank == 2 ? FLinearColor(1.0f, 0.26f, 0.06f) : SurveyColor;
			}
			else if (Layer == ECosmColonyLayer::Supply)
			{
				if (!bClaimed) { continue; }
				FCosmColonyDashboardView Data;
				Colony->GetColonyDashboardView(Planet.Get(), Pair.Key.CellIndex, Data);
				const auto* Flow = Data.ResourceFlows.FindByPredicate(
					[this](const auto& Item) { return Item.ResourceId == LayerResource; });
				const auto Report = FCosmSupplyReadout::From(Flow ? *Flow : FCosmResourceFlowView(),
					Tile.ProjectDemand.FindRef(LayerResource));
				if (Report.IsShort()) { Color = Red; }
				else if (Report.RunwaySec >= 0.0) { Color = FLinearColor(1.0f, 0.45f, 0.06f); }
				else if (!Flow || Flow->Available <= 0.0) { continue; }
			}
			else if (Layer == ECosmColonyLayer::Logistics)
			{
				if (!bClaimed) { continue; }
				const bool bDelayed = Body->FreightLanes.ContainsByPredicate([&](const auto& Lane)
				{
					return Lane.From == Pair.Key && Lane.LastBlockReason != ECosmBlockReason::None;
				});
				const bool bFreight = Body->FreightLanes.ContainsByPredicate([&](const auto& Lane)
				{
					return Lane.From == Pair.Key || Lane.To == Pair.Key;
				});
				Color = bDelayed ? Red : bFreight ? Violet : SurveyColor;
				if (const auto* Lines = GetWorld()->GetSubsystem<UCosmInterbodySubsystem>())
				{
					for (const auto& Route : Lines->GetState().Routes)
					{
						if ((Route.Proof.FromBody == Body->BodyName && Route.Proof.From == Pair.Key)
							|| (Route.Proof.ToBody == Body->BodyName && Route.To == Pair.Key))
						{
							Color = bDelayed ? Red : Violet;
						}
					}
				}
			}
			AddCellOutline(Vertices, Triangles, Normals, Colors, Pair.Key.CellIndex, Color,
				bClaimed ? 2.4 : 1.7, Layer != ECosmColonyLayer::Districts);
		}

		for (const FCosmRoute& Route : Body->Routes)
		{
			if (!Route.bEnabled || (Layer != ECosmColonyLayer::Logistics
				&& Layer != ECosmColonyLayer::Districts && !bRouteMode))
			{
				continue;
			}
			for (int32 Index = 0; Index + 1 < Route.Path.Num(); ++Index)
			{
				const int32 A = Route.Path[Index].CellIndex;
				const int32 B = Route.Path[Index + 1].CellIndex;
				if (!CellOverlayScale.IsValidIndex(A)
					|| !CellOverlayScale.IsValidIndex(B))
				{
					continue;
				}
				const FVector PA = Grid->GetCenterDir(A).GetSafeNormal()
					* CellOverlayScale[A] * 1.00004;
				const FVector PB = Grid->GetCenterDir(B).GetSafeNormal()
					* CellOverlayScale[B] * 1.00004;
				AddDirectionQuad(
					Vertices, Triangles, Normals, Colors, PA, PB,
					(GridLineWidthM / FMath::Max(Planet->GetRadiusMeters(), 1.0))
						* 1.8,
					RouteColor);
			}
		}
	}

	if (SelectedTile.IsValid() && CellOverlayScale.IsValidIndex(SelectedTile.CellIndex))
	{
		AddCellOutline(
			Vertices, Triangles, Normals, Colors,
			SelectedTile.CellIndex, SelectedColor, 4.4, true);
	}

	for (int32 Index = 0; Index + 1 < RoutePath.Num(); ++Index)
	{
		const int32 A = RoutePath[Index].CellIndex;
		const int32 B = RoutePath[Index + 1].CellIndex;
		if (!CellOverlayScale.IsValidIndex(A)
			|| !CellOverlayScale.IsValidIndex(B))
		{
			continue;
		}
		const FVector PA = Grid->GetCenterDir(A).GetSafeNormal()
			* CellOverlayScale[A] * 1.00005;
		const FVector PB = Grid->GetCenterDir(B).GetSafeNormal()
			* CellOverlayScale[B] * 1.00005;
		AddDirectionQuad(
			Vertices, Triangles, Normals, Colors, PA, PB,
			(GridLineWidthM / FMath::Max(Planet->GetRadiusMeters(), 1.0)) * 2.2,
			FLinearColor::White);
	}

	// Building markers keep functional buildings readable at planet scale.
	if (UCosmBuildManager* Build = Layer == ECosmColonyLayer::Districts && GetWorld()
		? GetWorld()->GetSubsystem<UCosmBuildManager>() : nullptr)
	{
		const double RadiusM = FMath::Max(Planet->GetRadiusMeters(), 1.0);
		const double WidthNorm = GridLineWidthM / RadiusM;
		const double LenNorm = WidthNorm * 3.0;
		auto MarkerColor = [](FName BuildingId) -> FLinearColor
		{
			if (BuildingId == TEXT("CommandCenter")) return FLinearColor::White;
			if (BuildingId == TEXT("Mine") || BuildingId == TEXT("MetalMine"))
				return FLinearColor(1.0f, 0.45f, 0.08f, 1.0f);
			if (BuildingId == TEXT("ResearchLab"))
				return FLinearColor(0.95f, 0.15f, 1.0f, 1.0f);
			if (BuildingId == TEXT("ProductionZone"))
				return FLinearColor(1.0f, 0.85f, 0.10f, 1.0f);
			if (BuildingId == TEXT("TransportLauncher"))
				return FLinearColor(0.10f, 0.95f, 1.0f, 1.0f);
			if (BuildingId == TEXT("LaunchPad"))
				return FLinearColor(0.15f, 1.0f, 0.35f, 1.0f);
			if (BuildingId == TEXT("Hangar"))
				return FLinearColor(0.30f, 0.55f, 1.0f, 1.0f);
			if (BuildingId == TEXT("RadarStation"))
				return FLinearColor(1.0f, 0.20f, 0.25f, 1.0f);
			return FLinearColor(0.85f, 0.85f, 0.85f, 1.0f);
		};

		for (const ACosmConstructionSite* Site : Build->GetPlacedBuildings())
		{
			if (!IsValid(Site) || !Site->BuildingDef
				|| Site->State != EConstructionState::Active
				|| (Site->GetAnchorBody().IsValid() && Site->GetAnchorBody().Handle != BodyHandle.Handle))
			{
				continue;
			}
			const int32 Cell = Site->GetTileId().CellIndex;
			if (!CellOverlayScale.IsValidIndex(Cell))
			{
				continue;
			}
			const FVector SiteLocal = Planet->GetActorTransform()
				.InverseTransformPosition(Site->GetActorLocation()).GetSafeNormal();
			const FVector Up = SiteLocal.IsNearlyZero()
				? Grid->GetCenterDir(Cell).GetSafeNormal() : SiteLocal;
			const FVector Ref = FMath::Abs(Up.Z) > 0.9
				? FVector(1.0, 0.0, 0.0) : FVector(0.0, 0.0, 1.0);
			const FVector East = FVector::CrossProduct(Up, Ref).GetSafeNormal();
			const FVector North = FVector::CrossProduct(Up, East).GetSafeNormal();
			const double Scale = CellOverlayScale[Cell] * 1.00008;
			auto P = [Scale](const FVector& Dir)
			{
				return Dir.GetSafeNormal() * Scale;
			};
			const FLinearColor Color = MarkerColor(Site->BuildingDef->BuildingId);
			AddDirectionQuad(
				Vertices, Triangles, Normals, Colors,
				P(Up + East * LenNorm), P(Up - East * LenNorm),
				WidthNorm * 2.2, Color);
			AddDirectionQuad(
				Vertices, Triangles, Normals, Colors,
				P(Up + North * LenNorm), P(Up - North * LenNorm),
				WidthNorm * 2.2, Color);
		}
	}

	if (Vertices.IsEmpty())
	{
		StateMesh->ClearMeshSection(0);
		StateMesh->SetVisibility(false);
		return;
	}
	StateMesh->CreateMeshSection_LinearColor(
		0, Vertices, Triangles, Normals, UVs, Colors, Tangents, false);
	StateMesh->SetVisibility(true);
}

void ACosmColonyViewPawn::RotateBy(float DeltaX, float DeltaY)
{
	// Use the same look sensitivity / Y inversion as the vessel surface view,
	// so switching between flight and colony view keeps one mouse feel.
	float Sensitivity = 0.65f;
	bool bInvertY = true;
	if (const ACosmPlayerController* PC =
		Cast<ACosmPlayerController>(GetController()))
	{
		Sensitivity = static_cast<float>(PC->GetLookSensitivity());
		bInvertY = PC->IsLookYInverted();
	}
	// The colony orbit is deliberately slower than vessel look. Sensitivity
	// also follows zoom: fine control close to the surface, faster overview.
	Sensitivity *= 0.45f;
	const double Reference = bDistrictFocus
		? DistrictReferenceDistanceM : ReferenceDistanceM;
	const double CurrentDistance = bDistrictFocus
		? DistrictDistanceM : DistanceM;
	const double ZoomScale = FMath::Clamp(
		CurrentDistance / FMath::Max(Reference, 1.0), 0.12, 2.5);
	Sensitivity *= static_cast<float>(ZoomScale);

	constexpr float MaxLookStepPx = 90.0f;
	DeltaX = FMath::Clamp(DeltaX, -MaxLookStepPx, MaxLookStepPx);
	DeltaY = FMath::Clamp(DeltaY, -MaxLookStepPx, MaxLookStepPx);

	double& ActiveYaw = bDistrictFocus ? DistrictYawDeg : YawDeg;
	double& ActivePitch = bDistrictFocus ? DistrictPitchDeg : PitchDeg;
	ActiveYaw += DeltaX * Sensitivity;
	ActivePitch = FMath::Clamp(
		ActivePitch + DeltaY * Sensitivity * (bInvertY ? 1.0 : -1.0),
		bDistrictFocus ? 8.0 : -85.0, 85.0);
	UpdateCamera();
	if (!bDistrictFocus)
	{
		FocusDir = GetCameraDirectionLocal();
	}
	RebuildOverlay();
}

void ACosmColonyViewPawn::ZoomBy(float Steps)
{
	if (bDistrictFocus)
	{
		DistrictDistanceM = FMath::Clamp(
			DistrictDistanceM * FMath::Pow(0.82, static_cast<double>(Steps)),
			800.0, 120000.0);
	}
	else
	{
		DistanceM = FMath::Clamp(
			DistanceM * FMath::Pow(0.82, static_cast<double>(Steps)),
			50000.0, 5000000.0);
	}
	UpdateCamera();
	RebuildOverlay();
}

void ACosmColonyViewPawn::SetViewDirection(const FVector& LocalDir)
{
	if (bPlacingBuilding)
	{
		CancelBuildingPlacement();
	}
	bDistrictFocus = false;
	if (bGridMeshBuilt)
	{
		GridMesh->SetVisibility(true, true);
		StateMesh->SetVisibility(true, true);
	}
	AlignCameraToLocalDirection(LocalDir);
	UpdateCamera();
	RebuildOverlay();
}

void ACosmColonyViewPawn::SetViewDistance(double InDistanceM)
{
	if (bPlacingBuilding)
	{
		CancelBuildingPlacement();
	}
	bDistrictFocus = false;
	if (bGridMeshBuilt)
	{
		GridMesh->SetVisibility(true, true);
		StateMesh->SetVisibility(true, true);
	}
	DistanceM = FMath::Clamp(InDistanceM, 50000.0, 5000000.0);
	const double NewWidth = GetLodLineWidthM();
	if (!FMath::IsNearlyEqual(NewWidth, GridLineWidthM, 0.01))
	{
		GridLineWidthM = NewWidth;
		if (bGridMeshBuilt)
		{
			RebuildGridMesh(GridLineWidthM);
		}
	}
	UpdateCamera();
	RebuildStateMesh();
}

bool ACosmColonyViewPawn::HasSelectedColony() const
{
	if (!Planet.IsValid() || !Colony.IsValid() || !SelectedTile.IsValid())
	{
		return false;
	}
	const FCosmTileState* Tile =
		Colony->GetTileState(Planet.Get(), SelectedTile.CellIndex);
	return Tile && !Tile->ColonyId.IsNone();
}

bool ACosmColonyViewPawn::FocusSelectedColony()
{
	if (!HasSelectedColony())
	{
		return false;
	}
	return FocusDistrict(SelectedTile);
}

bool ACosmColonyViewPawn::FocusDistrict(
	const FCosmTileId& Tile, bool bInitialView)
{
	if (!Planet.IsValid() || !Colony.IsValid() || !Tile.IsValid())
	{
		return false;
	}
	SelectedTile = Tile;
	if (!HasSelectedColony())
	{
		return false;
	}
	const FCosmBodyColonyState* Body = Colony->FindBodyState(
		Colony->GetBodyName(Planet.Get()));
	UCosmHexGrid* Grid = Colony->GetGrid(Planet.Get());
	if (!Body || !Grid)
	{
		return false;
	}

	FVector Center = FVector::ZeroVector;
	int32 Count = 0;
	const FCosmColony* SelectedColony = nullptr;
	for (const FCosmColony& ColonyState : Body->Colonies)
	{
		if (ColonyState.Tiles.Contains(SelectedTile))
		{
			SelectedColony = &ColonyState;
			break;
		}
	}

	if (SelectedColony)
	{
		// Prefer the actual building positions: a mixed-use district can have
		// its whole compound offset from the tile centre.
		if (const UCosmBuildManager* Build = GetWorld()
			? GetWorld()->GetSubsystem<UCosmBuildManager>() : nullptr)
		{
			for (const ACosmConstructionSite* Site : Build->GetPlacedBuildings())
			{
				if (!IsValid(Site) || !Site->BuildingDef
					|| Site->State != EConstructionState::Active
					|| Site->GetTileId() != SelectedTile
					|| (Site->GetAnchorBody().IsValid() && Site->GetAnchorBody().Handle != BodyHandle.Handle))
				{
					continue;
				}
				const FVector Local = Planet->GetActorTransform()
					.InverseTransformPosition(Site->GetActorLocation()).GetSafeNormal();
				if (!Local.IsNearlyZero())
				{
					Center += Local;
					++Count;
				}
			}
		}
	}
	if (Count == 0)
	{
		Center = Grid->GetCenterDir(SelectedTile.CellIndex).GetSafeNormal();
	}
	else
	{
		Center = Center.GetSafeNormal();
	}

	// The controllable camera orbits a point just above the district surface,
	// always looking at the building cluster rather than the planet centre.
	DistrictFocusLocalDir = Center;
	DistrictFocusWorldCm = GetSurfaceWorldCm(DistrictFocusLocalDir, 25.0);
	DistrictDistanceM = bInitialView ? 1600.0 : 1400.0;
	DistrictReferenceDistanceM = DistrictDistanceM;
	AlignCameraToLocalDirection(Center);
	DistrictYawDeg = YawDeg;
	DistrictPitchDeg = 55.0;
	bDistrictFocus = true;
	UpdateCamera();
	if (GridMesh)
	{
		GridMesh->SetVisibility(false, true);
	}
	if (StateMesh)
	{
		StateMesh->SetVisibility(false, true);
	}
	Status = FString::Printf(
		TEXT("District H%d  ·  %d building(s)  ·  orbit / wheel  ·  Q or BACK TO TILES"),
		SelectedTile.CellIndex, Count);
	UE_LOG(LogTemp, Display,
		TEXT("CosmColonyView: district focus H%d anchors=%d distance=%.0fm tiles=hidden surface_up=1"),
		SelectedTile.CellIndex, Count, DistrictDistanceM);
	return true;
}

void ACosmColonyViewPawn::FocusPlanetOverview()
{
	if (!Planet.IsValid())
	{
		return;
	}
	if (bPlacingBuilding)
	{
		CancelBuildingPlacement();
	}
	if (bDistrictFocus)
	{
		FocusDir = DistrictFocusLocalDir.GetSafeNormal();
	}
	bDistrictFocus = false;
	DistanceM = FMath::Max(Planet->GetRadiusMeters() * 1.25, 100000.0);
	ReferenceDistanceM = DistanceM;
	AlignCameraToLocalDirection(FocusDir);
	UpdateCamera();
	if (bGridMeshBuilt)
	{
		GridMesh->SetVisibility(true, true);
		StateMesh->SetVisibility(true, true);
	}
	RebuildOverlay();
	Status = TEXT("Planet overview  ·  click a district, then AIM AT COLONY to inspect  ·  R for district view");
	UE_LOG(LogTemp, Display,
		TEXT("CosmColonyView: planet overview tiles=visible"));
}

UBuildingDefinition* ACosmColonyViewPawn::ResolvePlacementDefinition(FName BuildingId)
{
	const auto* Template = Colony->GetBuildingDefinition(BuildingId);
	const auto* Tile = Colony->GetTileState(Planet.Get(), SelectedTile.CellIndex);
	const auto* Settlement = Tile ? Colony->FindColony(Planet.Get(), Tile->ColonyId) : nullptr;
	const bool bIndustry = Settlement && Settlement->bIndustrialEconomy;
	UBuildingDefinition* Definition = Template
		? (bIndustry ? DuplicateObject<UBuildingDefinition>(Template, GetWorld()) : const_cast<UBuildingDefinition*>(Template))
		: UCosmBuildManager::CreateStockBuilding(GetWorld(), BuildingId);
	if (bIndustry && Definition)
	{
		double Duration = 0.0;
		Definition->BuildCost = UCosmColonySubsystem::IndustryCost(*Definition, 0, Duration);
		Definition->BuildTimeSec = Duration;
	}
	return Definition;
}

bool ACosmColonyViewPawn::BeginBuildingPlacement(FName BuildingId)
{
	if (!Planet.IsValid() || !Colony.IsValid())
	{
		return false;
	}
	if (!bDistrictFocus || !HasSelectedColony())
	{
		Status = TEXT("AIM AT COLONY first: buildings are placed in district close-up");
		return false;
	}

	UBuildingDefinition* Definition = ResolvePlacementDefinition(BuildingId);
	if (!Definition)
	{
		Status = FString::Printf(TEXT("Unknown building '%s'"),
			*BuildingId.ToString());
		return false;
	}

	if (PlacementGhost)
	{
		PlacementGhost->Destroy();
		PlacementGhost = nullptr;
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride =
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	PlacementGhost = GetWorld()->SpawnActor<ACosmConstructionSite>(
		ACosmConstructionSite::StaticClass(), Params);
	if (!PlacementGhost)
	{
		Status = TEXT("Could not create building ghost");
		return false;
	}
	PlacementGhost->InitFromDefinition(Definition, true);
	PlacementGhost->SetActorEnableCollision(false);
	PlacementGhost->SetActorHiddenInGame(false);
	PlacementDefinition = Definition;
	PlacementBuildingId = BuildingId;
	bPlacingBuilding = true;
	bPlacementValid = false;
	PlacementError.Reset();
	UE_LOG(LogTemp, Display,
		TEXT("CosmColonyBuild: begin %s district=%d ghost=%s"),
		*BuildingId.ToString(), SelectedTile.CellIndex,
		PlacementGhost ? TEXT("yes") : TEXT("no"));
	UpdateBuildingPreview();
	return true;
}

void ACosmColonyViewPawn::CancelBuildingPlacement()
{
	if (PlacementGhost)
	{
		PlacementGhost->Destroy();
		PlacementGhost = nullptr;
	}
	const bool bWasPlacing = bPlacingBuilding;
	bPlacingBuilding = false;
	bPlacementValid = false;
	PlacementBuildingId = NAME_None;
	PlacementDefinition = nullptr;
	PlacementError.Reset();
	if (bWasPlacing && bDistrictFocus)
	{
		Status = TEXT("Building placement cancelled");
	}
}

bool ACosmColonyViewPawn::TracePlacement(
	APlayerController* PC, FCosmTileId& OutTile,
	FCosmTileAttributes& OutAttributes, FVector& OutRelM,
	FString& OutError)
{
	OutError.Reset();
	if (!PC || !Planet.IsValid() || !Colony.IsValid()
		|| !PlacementDefinition)
	{
		OutError = TEXT("Placement is unavailable");
		return false;
	}
	float MouseX = 0.0f;
	float MouseY = 0.0f;
	if (!PC->GetMousePosition(MouseX, MouseY))
	{
		OutError = TEXT("Move the cursor over the district");
		return false;
	}
	FVector Origin;
	FVector Direction;
	if (!PC->DeprojectScreenPositionToWorld(MouseX, MouseY, Origin, Direction))
	{
		OutError = TEXT("Could not trace the district");
		return false;
	}
	const FVector Center = GetBodyCenterWorldCm();
	const double RadiusCm = FMath::Max(Planet->GetRadiusMeters(), 1.0) * 100.0;
	const FVector L = Origin - Center;
	const double A = FVector::DotProduct(Direction, Direction);
	const double B = 2.0 * FVector::DotProduct(L, Direction);
	const double C = FVector::DotProduct(L, L) - RadiusCm * RadiusCm;
	const double Disc = B * B - 4.0 * A * C;
	if (Disc < 0.0 || FMath::IsNearlyZero(A))
	{
		OutError = TEXT("Aim at the district surface");
		return false;
	}
	const double T = (-B - FMath::Sqrt(Disc)) / (2.0 * A);
	if (T <= 0.0)
	{
		OutError = TEXT("Aim at the district surface");
		return false;
	}
	const FVector Hit = Origin + Direction * T;
	const FVector LocalDir = Planet->GetActorTransform().InverseTransformVectorNoScale(Hit - Center).GetSafeNormal();
	UCosmHexGrid* Grid = Colony->GetGrid(Planet.Get());
	const int32 CellIndex = Colony->FindTileAtDir(Planet.Get(), LocalDir);
	if (!Grid || CellIndex == INDEX_NONE)
	{
		OutError = TEXT("No district under the cursor");
		return false;
	}
	if (!SelectedTile.IsValid() || CellIndex != SelectedTile.CellIndex)
	{
		OutError = TEXT("Place buildings inside the focused district");
		return false;
	}
	if (!Colony->GetTileAttributes(Planet.Get(), CellIndex, OutAttributes))
	{
		OutError = TEXT("District attributes are unavailable");
		return false;
	}
	FString Error;
	if (!Colony->ValidateBuildingPlacement(
		Planet.Get(), CellIndex, *PlacementDefinition, Error))
	{
		OutError = MoveTemp(Error);
		return false;
	}
	if (!Colony->CanAffordBuilding(
		Planet.Get(), CellIndex, *PlacementDefinition, Error))
	{
		OutError = MoveTemp(Error);
		return false;
	}

	const FVector WorldPos = GetSurfaceWorldCm(
		LocalDir, PlacementDefinition->FootprintM.Z * 0.5);
	const FVector CandidateRelM = Planet->GetActorTransform().InverseTransformVectorNoScale(WorldPos - Center) / 100.0;
	const double SpacingM = FMath::Max(PlacementDefinition->MinSpacingM, 0.0);
	if (SpacingM > 0.0)
	{
		if (const UCosmBuildManager* Build = GetWorld()
			? GetWorld()->GetSubsystem<UCosmBuildManager>() : nullptr)
		{
			for (const ACosmConstructionSite* Site : Build->GetPlacedBuildings())
			{
				if (!IsValid(Site) || Site->GetTileId() != SelectedTile
					|| (Site->GetAnchorBody().IsValid() && Site->GetAnchorBody().Handle != BodyHandle.Handle))
				{
					continue;
				}
				const double SpacingDistanceM = FVector::Dist(
					Site->GetAnchorPositionM(), CandidateRelM);
				if (SpacingDistanceM < SpacingM)
				{
					OutError = FString::Printf(
						TEXT("Too close to an existing building (%.0f m spacing)"),
						SpacingM);
					return false;
				}
			}
		}
	}

	OutTile = FCosmTileId{ Grid->GetFrequency(), CellIndex };
	OutRelM = CandidateRelM;
	return true;
}

bool ACosmColonyViewPawn::UpdateBuildingPreview()
{
	if (!bPlacingBuilding || !PlacementGhost || !PlacementDefinition)
	{
		return false;
	}
	APlayerController* PC = GetWorld()
		? GetWorld()->GetFirstPlayerController() : nullptr;
	FCosmTileId Tile;
	FCosmTileAttributes Attributes;
	FVector RelM;
	FString Error;
	const bool bValid = TracePlacement(
		PC, Tile, Attributes, RelM, Error);
	if (!bValid)
	{
		bPlacementValid = false;
		PlacementError = Error;
		PlacementGhost->SetActorHiddenInGame(true);
		Status = FString::Printf(TEXT("%s  ·  %s"),
			*PlacementBuildingId.ToString(), *Error);
		return false;
	}

	bPlacementValid = true;
	PlacementError.Reset();
	PlacementTile = Tile;
	PlacementAttributes = Attributes;
	PlacementRelM = RelM;
	const FVector OffsetCm = Planet->GetActorTransform().TransformVectorNoScale(RelM * 100.0);
	const FVector WorldPos = GetBodyCenterWorldCm() + OffsetCm;
	const FVector Up = OffsetCm.GetSafeNormal();
	PlacementGhost->SetActorHiddenInGame(false);
	PlacementGhost->SetActorLocationAndRotation(
		WorldPos, FRotationMatrix::MakeFromZ(Up).Rotator());
	Status = FString::Printf(TEXT("Place %s  ·  %.1f s"),
		*PlacementDefinition->DisplayName.ToString(), PlacementDefinition->BuildTimeSec);
	for (const auto& Input : PlacementDefinition->BuildCost)
	{
		Status += FString::Printf(TEXT("  ·  %g %s"), Input.Value, *Input.Key.ToString());
	}
	Status += TEXT("\nClick to build  ·  Esc cancel");
	return true;
}

bool ACosmColonyViewPawn::ConfirmBuildingPlacement(APlayerController* PC)
{
	if (!bPlacingBuilding || !PlacementGhost || !PlacementDefinition
		|| !Planet.IsValid() || !Colony.IsValid())
	{
		return false;
	}
	// Re-trace at click time; the ghost may be one frame behind the cursor.
	if (!UpdateBuildingPreview() || !bPlacementValid)
	{
		Status = PlacementError.IsEmpty()
			? TEXT("Cannot place this building here") : PlacementError;
		return false;
	}
	return CommitBuildingPlacement(
		PlacementDefinition, PlacementTile,
		PlacementAttributes, PlacementRelM);
}

bool ACosmColonyViewPawn::CommitBuildingPlacement(
	UBuildingDefinition* Definition, const FCosmTileId& Tile,
	const FCosmTileAttributes& Attributes, const FVector& RelM)
{
	if (!Definition || !Planet.IsValid() || !Colony.IsValid()
		|| !Tile.IsValid())
	{
		return false;
	}
	const FGuid BuildingId = FGuid::NewGuid();
	const FVector OffsetCm = Planet->GetActorTransform().TransformVectorNoScale(RelM * 100.0);
	const FVector WorldPos = GetBodyCenterWorldCm() + OffsetCm;
	const FTransform Transform(FRotationMatrix::MakeFromZ(OffsetCm.GetSafeNormal()).Rotator(), WorldPos);

	// Allocate the actor before settlement and finish spawning only on success.
	ACosmConstructionSite* Site = GetWorld()->SpawnActorDeferred<ACosmConstructionSite>(
		ACosmConstructionSite::StaticClass(), Transform, nullptr, nullptr,
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!Site)
	{
		Status = TEXT("Could not spawn the building");
		return false;
	}
	FName AssignedColony;
	FString Error;
	if (!Colony->SubmitBuildingPlacement(
		Planet.Get(), Tile.CellIndex, BuildingId,
		*Definition, AssignedColony, Error))
	{
		Site->Destroy();
		Status = Error;
		return false;
	}
	if (!Definition->bFoundsColony && !AssignedColony.IsNone())
	{
		Colony->RecordDelegationVerification(Colony->GetBodyName(Planet.Get()),
			ECosmDelegationDomain::Construction, AssignedColony, BuildingId);
	}
	Site->FinishSpawning(Transform);
	Site->InitFromDefinition(Definition, true);
	Site->SetSurfaceAnchor(BodyHandle, RelM);
	Site->SetTile(Tile, Attributes);
	Site->ConfirmPlacement(BuildingId);
	Site->Tags.Add(TEXT("CosmColonyBuilding"));
	if (UCosmBuildManager* Build = GetWorld()
		? GetWorld()->GetSubsystem<UCosmBuildManager>() : nullptr)
	{
		Build->RegisterBuilding(Site);
	}
	SelectedTile = Tile;
	Status = FString::Printf(
		TEXT("Queued %s in district H%d  ·  click to place another  ·  Esc cancel"),
		*Definition->DisplayName.ToString(), Tile.CellIndex);
	UE_LOG(LogTemp, Display,
		TEXT("CosmColonyBuild: placed %s id=%s district=%d"),
		*Definition->BuildingId.ToString(),
		*BuildingId.ToString(), Tile.CellIndex);
	RebuildOverlay();
	return true;
}

bool ACosmColonyViewPawn::PlaceBuildingInFocusedDistrict(
	FName BuildingId, float YawOffsetDeg, float RadiusFraction)
{
	if (!bDistrictFocus || !SelectedTile.IsValid()
		|| !Planet.IsValid() || !Colony.IsValid())
	{
		Status = TEXT("AIM AT COLONY first");
		return false;
	}
	UBuildingDefinition* Definition = ResolvePlacementDefinition(BuildingId);
	UCosmHexGrid* Grid = Colony->GetGrid(Planet.Get());
	FCosmTileAttributes Attributes;
	if (!Definition || !Grid
		|| !Colony->GetTileAttributes(
			Planet.Get(), SelectedTile.CellIndex, Attributes))
	{
		Status = TEXT("District building data is unavailable");
		return false;
	}

	FVector Center = Grid->GetCenterDir(SelectedTile.CellIndex).GetSafeNormal();
	FVector Ref = FMath::Abs(Center.Z) > 0.9
		? FVector(1.0, 0.0, 0.0) : FVector(0.0, 0.0, 1.0);
	FVector East = FVector::CrossProduct(Center, Ref).GetSafeNormal();
	FVector North = FVector::CrossProduct(Center, East).GetSafeNormal();
	const double YawRad = FMath::DegreesToRadians(YawOffsetDeg);
	FVector Tangent = East * FMath::Cos(YawRad) + North * FMath::Sin(YawRad);
	const double TileRadiusM = FMath::Sqrt(
		FMath::Max(Attributes.AreaM2, 1.0) / UE_DOUBLE_PI);
	const double OffsetM = FMath::Clamp(
		TileRadiusM * 0.22 * RadiusFraction, 25.0, 2500.0);
	const double SurfaceR = Planet->GetRadiusMeters()
		+ FMath::Max(Planet->GetHeightAtDirMeters(Center), 0.0);
	FVector LocalDir = (Center + Tangent * (OffsetM / SurfaceR))
		.GetSafeNormal();
	const FVector WorldPos = GetSurfaceWorldCm(
		LocalDir, Definition->FootprintM.Z * 0.5);
	const FVector RelM = Planet->GetActorTransform().InverseTransformVectorNoScale(WorldPos - GetBodyCenterWorldCm()) / 100.0;

	FString Error;
	if (!Colony->ValidateBuildingPlacement(
		Planet.Get(), SelectedTile.CellIndex, *Definition, Error)
		|| !Colony->CanAffordBuilding(
			Planet.Get(), SelectedTile.CellIndex, *Definition, Error))
	{
		Status = Error;
		return false;
	}
	return CommitBuildingPlacement(
		Definition, SelectedTile, Attributes, RelM);
}

bool ACosmColonyViewPawn::SelectAtScreen(APlayerController* PC)
{
	if (!PC || !Planet.IsValid() || !Colony.IsValid())
	{
		return false;
	}
	if (bPlacingBuilding)
	{
		return ConfirmBuildingPlacement(PC);
	}
	float MouseX = 0.0f;
	float MouseY = 0.0f;
	if (!PC->GetMousePosition(MouseX, MouseY))
	{
		return false;
	}
	FVector Origin;
	FVector Direction;
	if (!PC->DeprojectScreenPositionToWorld(MouseX, MouseY, Origin, Direction))
	{
		return false;
	}

	const FVector Center = GetBodyCenterWorldCm();
	const double RadiusCm = FMath::Max(Planet->GetRadiusMeters(), 1.0) * 100.0;
	const FVector L = Origin - Center;
	const double A = FVector::DotProduct(Direction, Direction);
	const double B = 2.0 * FVector::DotProduct(L, Direction);
	const double C = FVector::DotProduct(L, L) - RadiusCm * RadiusCm;
	const double Disc = B * B - 4.0 * A * C;
	if (Disc < 0.0 || FMath::IsNearlyZero(A))
	{
		Status = TEXT("Click on the planet to select a district");
		return false;
	}
	const double T = (-B - FMath::Sqrt(Disc)) / (2.0 * A);
	if (T <= 0.0)
	{
		return false;
	}
	const FVector Hit = Origin + Direction * T;
	const FVector LocalDir = Planet->GetActorTransform().InverseTransformVectorNoScale(Hit - Center).GetSafeNormal();

	UCosmHexGrid* Grid = Colony->GetGrid(Planet.Get());
	const int32 CellIndex = Colony->FindTileAtDir(Planet.Get(), LocalDir);
	if (!Grid || CellIndex == INDEX_NONE)
	{
		return false;
	}
	const FCosmTileId Tile{ Grid->GetFrequency(), CellIndex };
	if (bRouteMode)
	{
		AppendRouteTile(Tile);
	}
	else
	{
		SelectedTile = Tile;
		const FCosmTileState* SelectedState =
			Colony->GetTileState(Planet.Get(), CellIndex);
		Status = FString::Printf(
			TEXT("Selected district H%d  ·  AIM AT COLONY to focus its buildings"),
			CellIndex);
		UE_LOG(LogTemp, Display, TEXT("CosmColonyView: selected H%d claimed=%d"),
			CellIndex, SelectedState && !SelectedState->ColonyId.IsNone() ? 1 : 0);
		// Selection only. Entering the close-up is an explicit AIM AT COLONY
		// action so the user can inspect/compare districts from the tile view.
	}
	RebuildOverlay();
	return true;
}

void ACosmColonyViewPawn::AppendRouteTile(const FCosmTileId& Tile)
{
	if (!Colony.IsValid() || !Planet.IsValid())
	{
		return;
	}
	UCosmHexGrid* Grid = Colony->GetGrid(Planet.Get());
	if (!Grid)
	{
		return;
	}
	if (RoutePath.IsEmpty())
	{
		if (!Colony->GetTileState(Planet.Get(), Tile.CellIndex))
		{
			Status = TEXT("Route must start in a claimed district");
			return;
		}
		RoutePath.Add(Tile);
		SelectedTile = Tile;
		Status = FString::Printf(TEXT("Route start H%d  ·  click adjacent districts"), Tile.CellIndex);
		RebuildOverlay();
		return;
	}

	const FCosmTileId& Last = RoutePath.Last();
	bool bAdjacent = false;
	for (int32 Slot = 0; Slot < Grid->GetNeighborCount(Last.CellIndex); ++Slot)
	{
		bAdjacent |= Grid->GetNeighbor(Last.CellIndex, Slot) == Tile.CellIndex;
	}
	if (!bAdjacent)
	{
		Status = TEXT("Next district must be adjacent");
		return;
	}
	if (RoutePath.Contains(Tile))
	{
		Status = TEXT("District is already in this route");
		return;
	}
	RoutePath.Add(Tile);
	SelectedTile = Tile;
	Status = FString::Printf(TEXT("Route length %d  ·  confirm when done"), RoutePath.Num());
	RebuildOverlay();
}

void ACosmColonyViewPawn::SetRouteMode(bool bEnabled)
{
	bRouteMode = bEnabled;
	RoutePath.Reset();
	Status = bRouteMode
		? TEXT("Route mode: click a claimed start district")
		: TEXT("Route mode off");
	RebuildOverlay();
}

void ACosmColonyViewPawn::ClearRoutePath()
{
	RoutePath.Reset();
	Status = TEXT("Route path cleared");
	RebuildOverlay();
}

bool ACosmColonyViewPawn::ConfirmRoute(FString& OutError)
{
	OutError.Reset();
	if (!Colony.IsValid() || !Planet.IsValid())
	{
		OutError = TEXT("No colony view target");
		return false;
	}
	if (RoutePath.Num() < 2)
	{
		OutError = TEXT("A route needs at least two districts");
		return false;
	}
	FGuid RouteId;
	if (!Colony->CreateRoute(Planet.Get(), RoutePath, RouteId, OutError))
	{
		Status = OutError;
		return false;
	}
	Status = FString::Printf(TEXT("Route created (%d districts)"), RoutePath.Num());
	RoutePath.Reset();
	bRouteMode = false;
	RebuildOverlay();
	return true;
}

void ACosmColonyViewPawn::SetSelectedTile(const FCosmTileId& Tile)
{
	SelectedTile = Tile;
	RebuildOverlay();
}
