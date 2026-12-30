#include "CosmAeroView.h"
#include "CosmVesselVisuals.h"
#include "PreviewScene.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/DirectionalLightComponent.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace CosmAeroLab
{
FArticleView::FArticleView()
{
	Scene = MakeUnique<FPreviewScene>(FPreviewScene::ConstructionValues().SetEditor(false)
		.SetCreatePhysicsScene(false).ShouldSimulatePhysics(false).SetTransactional(false)
		.SetCreateDefaultLighting(false).SetForceMipsResident(false));
	auto Light = [&](FRotator Rotation,float Brightness,FLinearColor Color)
	{
		auto* L = NewObject<UDirectionalLightComponent>();
		L->SetMobility(EComponentMobility::Movable);
		L->SetIntensity(Brightness);
		L->SetLightColor(Color);
		L->SetCastShadows(false);
		Scene->AddComponent(L,FTransform(Rotation));
	};
	Light(FRotator(-35.,52.,0.),5.f,FLinearColor(1.f,.93f,.81f));
	Light(FRotator(30.,-130.,0.),3.f,FLinearColor(.45f,.7f,1.f));
	Light(FRotator(-10.,150.,0.),1.6f,FLinearColor::White);
	Target.Reset(NewObject<UTextureRenderTarget2D>());
	Target->ClearColor = FLinearColor::Black;
	Target->InitCustomFormat(880,440,PF_B8G8R8A8,false);
	Target->UpdateResourceImmediate(true);
	Brush.SetResourceObject(Target.Get());
	Brush.DrawAs = ESlateBrushDrawType::Image;
	Camera = NewObject<USceneCaptureComponent2D>();
	Camera->TextureTarget = Target.Get();
	Camera->CaptureSource = ESceneCaptureSource::SCS_FinalColorLDR;
	Camera->ProjectionType = ECameraProjectionMode::Orthographic;
	Camera->bCaptureEveryFrame = false;
	Camera->bCaptureOnMovement = false;
	Camera->ShowFlags.SetMotionBlur(false);
	Camera->ShowFlags.SetTemporalAA(false);
	Camera->PostProcessSettings.bOverride_AutoExposureMethod = true;
	Camera->PostProcessSettings.AutoExposureMethod = AEM_Manual;
	Camera->PostProcessSettings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
	Camera->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure = false;
	Camera->PostProcessSettings.bOverride_AutoExposureBias = true;
	Camera->PostProcessSettings.AutoExposureBias = -.75f;
	Scene->AddComponent(Camera,FTransform::Identity);
}

FArticleView::~FArticleView() = default;

void FArticleView::Build(const UVesselDefinition& Craft, const FTunnel& T)
{
	for (auto* Mesh : Meshes) { Scene->RemoveComponent(Mesh); }
	Meshes.Reset();
	// Keep huge imported assemblies on the batched 2D path.
	if (T.Parts.Num()>512) { return; }
	FBox Bounds(ForceInit);
	for (const auto& P : T.Parts)
	{
		const auto& Inst = Craft.Parts[P.DefinitionIndex];
		TArray<CosmVesselVisuals::FLayer> Layers;
		CosmVesselVisuals::ComposePartLayers(*Inst.Part, Inst.RelTransform, Layers, &Inst.Fairing, &Inst.Customization);
		for (const auto& Layer : Layers)
		{
			if (!Layer.Mesh) { continue; }
			auto* Mesh = NewObject<UStaticMeshComponent>();
			Mesh->SetMobility(EComponentMobility::Movable);
			Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Mesh->SetStaticMesh(Layer.Mesh);
			if (Layer.bBase && !Inst.Part->Visual.Material.IsNull())
			{
				Mesh->SetMaterial(0,Inst.Part->Visual.Material.LoadSynchronous());
			}
			else if (!Layer.bBase || Inst.Part->Visual.Mesh.IsNull())
			{
				Mesh->SetMaterial(0,CosmVesselVisuals::CreateStyleMaterial(Mesh,Layer.Style,Layer.Color));
			}
			Scene->AddComponent(Mesh,Layer.Transform);
			Meshes.Add(Mesh);
			Bounds += Mesh->Bounds.GetBox();
		}
	}
	if (!Ready()) { return; }
	Center = Bounds.GetCenter()*.01;
	Warmup = 20;
	Orbit(0,0);
}

FVector2D FArticleView::Vector(const FVector& D) const
{
	return FVector2D(D | Right,-(D | Up));
}

FVector2D FArticleView::Position(const FVector& P) const
{
	return FVector2D(505,258)+Vector(P-Center)*(440./WidthM);
}

void FArticleView::SetPose(const FQuat& Rotation)
{
	Pose = Rotation;
	Orbit(0,0);
}

void FArticleView::Orbit(double Dx, double Dy)
{
	Azimuth = FMath::Fmod(Azimuth+Dx,360.);
	Elevation = FMath::Clamp(Elevation+Dy,-80.,80.);
	Up = FVector::ForwardVector.RotateAngleAxis(Azimuth,FVector::UpVector);
	Right = Pose.UnrotateVector(FVector::UpVector.RotateAngleAxis(Elevation,Up));
	Up = Pose.UnrotateVector(Up);
	const FQuat Rotation = FRotationMatrix::MakeFromYZ(Right,Up).ToQuat();
	double Span = .1;
	for (const auto* Mesh : Meshes)
	{
		const auto& B = Mesh->Bounds;
		const FVector2D Offset = Vector(B.Origin*.01-Center);
		Span = FMath::Max3(Span,FMath::Abs(Offset.X)+.01*(Right.GetAbs()|B.BoxExtent),
			2.*(FMath::Abs(Offset.Y)+.01*(Up.GetAbs()|B.BoxExtent)));
	}
	WidthM = Span*2.35;
	Camera->OrthoWidth = WidthM*100.;
	Camera->SetWorldLocationAndRotation((Center-Rotation.GetAxisX()*WidthM*2.)*100.,Rotation);
	bDirty = true;
}

void FArticleView::Capture()
{
	if (!Ready()) { return; }
	// Recapture after async mesh and material setup, then only on camera changes.
	if (Warmup > 0 && (--Warmup==16 || Warmup==10 || Warmup==0)) { bDirty=true; }
	if (!bDirty) { return; }
	Scene->GetWorld()->SendAllEndOfFrameUpdates();
	Camera->CaptureScene();
	bDirty = false;
}
}
