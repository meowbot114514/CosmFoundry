#include "CosmVabCatalogView.h"

#include "CosmVesselVisuals.h"
#include "CosmVesselTypes.h"
#include "PreviewScene.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Materials/MaterialInstanceDynamic.h"

FCosmVabCatalogView::FCosmVabCatalogView(const TArray<TObjectPtr<UPartDefinition>>& Parts)
{
	Scene = MakeUnique<FPreviewScene>(FPreviewScene::ConstructionValues().SetEditor(false)
		.SetCreatePhysicsScene(false).ShouldSimulatePhysics(false).SetTransactional(false)
		.SetCreateDefaultLighting(false).SetForceMipsResident(false));
	auto Light = [&](FRotator Direction, float Intensity, FLinearColor Color)
	{
		auto* L = NewObject<UDirectionalLightComponent>();
		L->SetMobility(EComponentMobility::Movable);
		L->SetLightColor(Color);
		L->SetIntensity(Intensity);
		L->SetCastShadows(false);
		Scene->AddComponent(L, FTransform(Direction));
	};
	Light(FRotator(-38, 36, 0), 6.f, FLinearColor(1.f, .94f, .85f));
	Light(FRotator(24, -50, 0), 3.f, FLinearColor(.62f, .79f, 1.f));
	Light(FRotator(-15, 160, 0), 5.f, FLinearColor(.55f, .78f, 1.f));

	const int32 Grid = FMath::Max(1, FMath::CeilToInt(FMath::Sqrt(double(Parts.Num()))));
	const int32 Pixels = FMath::Clamp(4096 / Grid, 1, 192);
	auto MakeCamera = [&](TStrongObjectPtr<UTextureRenderTarget2D>& Target, int32 Size, float Width)
	{
		Target.Reset(NewObject<UTextureRenderTarget2D>());
		Target->ClearColor = FLinearColor::Black;
		Target->InitCustomFormat(Size, Size, PF_B8G8R8A8, false);
		Target->UpdateResourceImmediate(true);
		auto* Capture = NewObject<USceneCaptureComponent2D>();
		Capture->TextureTarget = Target.Get();
		Capture->CaptureSource = ESceneCaptureSource::SCS_FinalColorLDR;
		Capture->ProjectionType = ECameraProjectionMode::Orthographic;
		Capture->OrthoWidth = Width;
		Capture->bCaptureEveryFrame = Capture->bCaptureOnMovement = false;
		Capture->ShowFlags.SetMotionBlur(false);
		Capture->ShowFlags.SetTemporalAA(false);
		Capture->ShowFlags.SetBloom(false);
		Capture->PostProcessSettings.bOverride_AutoExposureBias = true;
		Capture->PostProcessSettings.AutoExposureBias = -1.2f;
		Capture->PostProcessSettings.bOverride_AutoExposureMethod = true;
		Capture->PostProcessSettings.AutoExposureMethod = AEM_Manual;
		Capture->PostProcessSettings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
		Capture->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure = false;
		Scene->AddComponent(Capture, FTransform(FVector(-500, 0, 0)));
		return Capture;
	};
	constexpr double Cell = 200.0;
	Camera = MakeCamera(Atlas, Grid * Pixels, Grid * Cell);
	Detail = MakeCamera(Turntable, 192, Cell);
	Detail->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
	DetailBrush.SetResourceObject(Turntable.Get());
	DetailBrush.DrawAs = ESlateBrushDrawType::Image;

	const FQuat View = FRotator(-17, 34, 0).Quaternion().Inverse();
	for (int32 I = 0; I < Parts.Num(); ++I)
	{
		if (!Parts[I]) { continue; }
		const auto& Part = *Parts[I];
		TArray<CosmVesselVisuals::FLayer> Layers;
		CosmVesselVisuals::ComposePartLayers(Part, FTransform(FQuat::Identity, FVector::ZeroVector,
			Part.GetVisualScaleM()), Layers);
		FBox Bounds(ForceInit);
		for (auto& Layer : Layers)
		{
			if (!Layer.Mesh) { continue; }
			Layer.Transform = Layer.Transform * FTransform(View);
			Bounds += Layer.Mesh->GetBoundingBox().TransformBy(Layer.Transform);
		}
		if (!Bounds.IsValid) { continue; }
		const int32 X = I % Grid, Y = I / Grid;
		auto& Tile = Tiles.Add(Part.PartId);
		Tile.Center = FVector(0, X - .5 * (Grid - 1), .5 * (Grid - 1) - Y) * Cell;
		const double Scale = .88 * Cell / FMath::Max(1., Bounds.GetSize().GetMax());
		Tile.Brush.SetResourceObject(Atlas.Get());
		Tile.Brush.DrawAs = ESlateBrushDrawType::Image;
		Tile.Brush.SetUVRegion(FBox2d(FVector2D(X, Y) / Grid, FVector2D(X + 1, Y + 1) / Grid));
		for (const auto& Layer : Layers)
		{
			if (!Layer.Mesh) { continue; }
			auto* Mesh = NewObject<UStaticMeshComponent>();
			Mesh->SetMobility(EComponentMobility::Movable);
			Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Mesh->SetStaticMesh(Layer.Mesh);
			if (Layer.bBase && !Part.Visual.Material.IsNull())
			{
				Mesh->SetMaterial(0, Part.Visual.Material.LoadSynchronous());
			}
			else if (!Layer.bBase || Part.Visual.Mesh.IsNull())
			{
				Mesh->SetMaterial(0, CosmVesselVisuals::CreateStyleMaterial(Mesh, Layer.Style, Layer.Color));
			}
			FTransform Transform = Layer.Transform;
			Transform.SetLocation(Tile.Center + (Transform.GetLocation() - Bounds.GetCenter()) * Scale);
			Transform.SetScale3D(Transform.GetScale3D() * Scale);
			Scene->AddComponent(Mesh, Transform);
			Tile.Layers.Add(Mesh);
		}
	}
}

FCosmVabCatalogView::~FCosmVabCatalogView() = default;

const FSlateBrush* FCosmVabCatalogView::Image(FName PartId) const
{
	if (PartId == Displayed && !Displayed.IsNone()) { return &DetailBrush; }
	const auto* Tile = Tiles.Find(PartId);
	return Tile ? &Tile->Brush : nullptr;
}

void FCosmVabCatalogView::Hover(FName PartId, bool bEnter)
{
	if (!bEnter && Hovered != PartId) { return; }
	Hovered = bEnter ? PartId : NAME_None;
	Displayed = NAME_None;
	HoverTime = FPlatformTime::Seconds();
}

void FCosmVabCatalogView::Tick(double Now)
{
	// Let asynchronously loaded meshes and shaders settle, then leave the atlas static.
	if (Frame < 24 && (++Frame == 1 || Frame == 6 || Frame == 24))
	{
		Scene->GetWorld()->SendAllEndOfFrameUpdates();
		Camera->CaptureScene();
	}
	if (Hovered.IsNone() || Now - HoverTime < .25 || Now - LastCapture < 1. / 24.) { return; }
	auto* Tile = Tiles.Find(Hovered);
	if (!Tile) { return; }
	if (Displayed != Hovered)
	{
		Detail->ClearShowOnlyComponents();
		for (auto* Mesh : Tile->Layers) { Detail->ShowOnlyComponent(Mesh); }
		Displayed = Hovered;
	}
	const FQuat Rotation(FRotator(-17, 0, 0).Quaternion().UnrotateVector(FVector::UpVector),
		FMath::DegreesToRadians((Now - HoverTime - .25) * 36.0));
	Detail->SetWorldLocationAndRotation(Tile->Center - Rotation.GetAxisX() * 500., Rotation);
	Scene->GetWorld()->SendAllEndOfFrameUpdates();
	Detail->CaptureScene();
	LastCapture = Now;
}
