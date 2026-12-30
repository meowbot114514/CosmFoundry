#include "CosmAeroLab.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "CosmGameplayScenario.h"
#include "CosmVabSubsystem.h"
#include "CosmChaosVesselBody.h"
#include "CosmVesselPartCatalog.h"
#include "ProceduralMeshComponent.h"
#include "PhysicsEngine/BodySetup.h"
#include "Widgets/Input/SButton.h"
#include "Layout/Children.h"
#include "CosmVesselTypes.h"
#include "UnrealClient.h"
#include "HAL/FileManager.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAeroLabLoads, "CosmFoundry.AeroLab.Loads",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmAeroLabLoads::RunTest(const FString&)
{
	using namespace CosmAeroLab;
	auto* Craft = NewObject<UVesselDefinition>();
	for (int I=0; I<2; ++I)
	{
		auto& Mount = Craft->Parts.AddDefaulted_GetRef();
		auto* Part = NewObject<UPartDefinition>(Craft);
		Mount.Part = Part;
		Mount.Stage = I;
		Mount.RelTransform.SetLocation(FVector(0.,0.,200.*I));
		Part->PartId = I ? TEXT("tank") : TEXT("fin");
		Part->Physics.DryMassKg = 10.;
		Part->Physics.SizeM = I ? FVector(1,1,2) : FVector(.1,2,2);
		Part->Physics.AeroShape = I ? ECosmPartShape::Cylinder : ECosmPartShape::Wing;
		Part->Tank.CapacityKg = I ? 80. : 0.;
		Part->Physics.WingAreaM2 = I ? 0. : 3.;
		Part->Physics.LiftCoefficient = I ? 0. : .6;
	}
	FCosmBodyInfo Home;
	Home.AtmosphereTopM = 100000.;
	Home.AtmosphereScaleHeightM = 9000.;
	Home.AtmosphereDensityKgM3 = 1.;
	Home.SeaTemperatureK = 290.;
	FTunnel T;
	FSettings S;
	S.bLimit = false;
	T.Evaluate(*Craft,Home,S);
	TestEqual(TEXT("Full COM"), T.Center.Z, 1.8, 1.e-7);
	// Compare like-for-like axes and fuel state with the VAB preview.
	auto PreviewSettings = S;
	PreviewSettings.Mach = 0.30;
	PreviewSettings.bLimit = true;
	FTunnel Probe;
	Probe.Evaluate(*Craft, Home, PreviewSettings);
	const auto Pitch = Probe.PitchMargin;
	PreviewSettings.Roll = 90.0;
	Probe.Evaluate(*Craft, Home, PreviewSettings);
	const auto Preview = CosmVesselAero::Preview(*Craft);
	if (!TestTrue(TEXT("Both axes have a normal response"),
		Pitch.IsSet() && Probe.PitchMargin.IsSet() && Preview.bHasPressure)) { return false; }
	TestEqual(TEXT("VAB agrees with the weaker of the two unbounded tunnel probes"),
		Preview.Margin, FMath::Min(Pitch.GetValue(), Probe.PitchMargin.GetValue()), 1.e-6);
	TestEqual(TEXT("Air-relative q"), T.Result.DynamicPressurePa, .5*T.Air.DensityKgM3*FMath::Square(T.Air.SoundSpeedMps*S.Mach),1.e-5);
	TestEqual(TEXT("AoA sweep"),T.Lift.Num(),61);
	TestTrue(TEXT("Transonic sample"),T.Drag.ContainsByPredicate([](const auto& V){return FMath::IsNearlyEqual(V.X,1.05,1.e-6);}));
	const auto Release = T.Release(*Craft,S);
	const auto Fine = T.Release(*Craft,S,240);
	if (!TestTrue(TEXT("Full five-second integration"),Release.Alpha.Num()==601 && Fine.Alpha.Num()==1201)) { return false; }
	TestEqual(TEXT("Initial AoA"),Release.Alpha[0].Y,S.Alpha,1.e-6);
	TestEqual(TEXT("Initial rate"),Release.Rate[0].Y,0.);
	TestTrue(TEXT("Aft fin gives restoring response"),Release.Alpha[1].Y<S.Alpha && Release.Rate[1].Y>0.);
	// Midpoint integrator at 240 Hz vs 480 Hz. The 0.1 s sample sits on the zero crossing
	// of the damped pitch oscillation, so the angle difference is mostly phase error
	// (0.27 deg with the sharper WingForce stall curve, ~4.5% of the 6 deg release).
	TestEqual(TEXT("Half-step convergence at 0.1 s"),Release.Alpha[12].Y,Fine.Alpha[24].Y,.4);
	// With the Phase 1 multi-strip wing, the single-fin test article seeds a tiny
	// yaw/roll mode from quaternion roundoff (the tank ahead of COM is neutrally
	// unstable in yaw); the residual side slip stays below 0.01 deg over 5 s.
	TestTrue(TEXT("No spurious side slip"),FMath::Abs(Release.Slip.Last().Y)<.01);
	const auto C=T.Coeff;
	S.Alpha *= -1.;
	T.Evaluate(*Craft,Home,S);
	TestTrue(TEXT("Signed lift reverses"),C.Cl>0 && FMath::IsNearlyEqual(T.Coeff.Cl,-C.Cl,1.e-6));
	TestEqual(TEXT("Symmetric drag"),T.Coeff.Cd,C.Cd,1.e-6);
	S.Beta=10.; S.Roll=45.; S.Mach=5.; S.Fuel=0.; S.bLimit=true;
	T.Evaluate(*Craft,Home,S);
	TestEqual(TEXT("Dry COM"),T.Center.Z,1.,1.e-7);
	TestTrue(TEXT("Flight cap"),T.bLimited);
	FVector Force=FVector::ZeroVector, Torque=FVector::ZeroVector;
	for (int I:T.Order)
	{
		Force+=T.Forces[I];
		Torque+=FVector::CrossProduct(T.Points[I]-T.Center,T.Forces[I]);
	}
	TestTrue(TEXT("Ledger conserves force"),Force.Equals(T.Result.DragForceLocalN+T.Result.LiftForceLocalN,1.e-5));
	TestTrue(TEXT("Ledger conserves moment"),Torque.Equals(T.Result.TorqueLocalNm,1.e-5));
	const FString Csv = T.Csv(Home,S);
	TestTrue(TEXT("CSV includes current values, part ledger and scans"), Csv.Contains(TEXT("cd,cl,cm,pitch_margin_d"))
		&& Csv.Contains(TEXT("1,fin,1,")) && Csv.Contains(TEXT("alpha_deg,cl,cm")));
	S.Mach = 0.;
	T.Evaluate(*Craft,Home,S);
	TestTrue(TEXT("Stopped flow retains only Mach sweep"),!T.Drag.IsEmpty() && T.Lift.IsEmpty() && !T.PitchMargin.IsSet());
	S.Mach = .8;
	S.Stage=1;
	T.Evaluate(*Craft,Home,S);
	TestTrue(TEXT("Stage discards fin"),T.Parts.Num()==1 && T.Parts[0].DefinitionIndex==1 && Craft->Parts.Num()==2);
	S.AltitudeKm=101.;
	T.Evaluate(*Craft,Home,S);
	TestTrue(TEXT("No vacuum release"),T.Release(*Craft,S).Alpha.IsEmpty());
	TestTrue(TEXT("Vacuum clears previous loads"), T.Drag.IsEmpty() && T.Forces.Num()==1 && T.Forces[0].IsZero() && T.Points.Num()==1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmReducerPhysicsTest,"CosmFoundry.AeroLab.ReducerPhysics",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmReducerPhysicsTest::RunTest(const FString&)
{
	using namespace CosmAeroLab;
	auto* Stack = MakeReducerStack();
	if (!TestNotNull(TEXT("Adapter fixture"),Stack)) { return false; }
	FCosmBodyInfo Body;
	Body.AtmosphereTopM=100000.;
	Body.AtmosphereScaleHeightM=9000.;
	Body.AtmosphereDensityKgM3=1.;
	Body.SeaTemperatureK=288.;
	FSettings Input;
	FTunnel Tunnel;
	Tunnel.Evaluate(*Stack,Body,Input);
	if (!TestEqual(TEXT("Fixture part count"),Tunnel.Parts.Num(),8)) { return false; }
	for (int I : {1,3,5})
	{
		const auto& Mount = Stack->Parts[I];
		const auto& Spec = Mount.Part->Physics;
		if (!TestTrue(TEXT("Frustum and two ports"),Spec.IsFrustum() && Mount.Part->AttachNodes.Num()==2)) { return false; }
		TestEqual(TEXT("Narrow port"),Mount.Part->AttachNodes[0].DiameterM,Stack->Parts[I+1].Part->Physics.SizeM.X);
		TestEqual(TEXT("Wide port"),Mount.Part->AttachNodes[1].DiameterM,Stack->Parts[I-1].Part->Physics.SizeM.X);
		TestEqual(TEXT("Flush upper connection"),Mount.RelTransform.GetLocation().Z + 50.*Spec.SizeM.Z,
			Stack->Parts[I+1].RelTransform.GetLocation().Z - 50.*Stack->Parts[I+1].Part->Physics.SizeM.Z,1.e-6);
		TestTrue(TEXT("Mass moves towards wide end"),Spec.CenterOfMassM.Z<0.);
		const auto Tensor=Spec.GetInertiaDiagKgM2();
		TestTrue(TEXT("Positive axisymmetric tensor"),Tensor.X==Tensor.Y && Tensor.GetMin()>0.);
		// Independent numerical integration of a uniformly filled taper.
		double Sum=0., First=0., Spin=0., Pitch=0.;
		for (int Slice=0;Slice<1000;++Slice)
		{
			const double T=(Slice+.5)*.001;
			const double R2=FMath::Square(.5*FMath::Lerp(Spec.SizeM.X,Spec.TopDiameterM,T));
			const double Z=(T-.5)*Spec.SizeM.Z;
			Sum+=R2;
			First+=Z*R2;
			Spin+=.5*R2*R2;
			Pitch+=R2*(.25*R2+FMath::Square(Z-Spec.CenterOfMassM.Z));
		}
		TestEqual(TEXT("Disk COM"),Spec.CenterOfMassM.Z,First/Sum,1.e-6);
		TestEqual(TEXT("Disk roll inertia"),Tensor.Z/Spec.DryMassKg,Spin/Sum,2.e-6);
		TestEqual(TEXT("Disk pitch inertia"),Tensor.X/Spec.DryMassKg,Pitch/Sum,2.e-6);
		TArray<FVector> Points;
		Spec.FrustumPoints(Points);
		const FVector Axis=FVector(1.,0.,1.).GetSafeNormal();
		double Support=-MAX_dbl;
		for (const auto& P:Points) { Support=FMath::Max(Support,P|Axis); }
		TestEqual(TEXT("Tilt support agrees with rim"),Spec.FrustumSupportM(Axis),Support,1.e-6);
		const auto& Aero=Tunnel.Parts[I];
		TestEqual(TEXT("Projected trapezoid"),Aero.SideAreaXM2,.5*(Spec.SizeM.X+Spec.TopDiameterM)*Spec.SizeM.Z,1.e-6);
		TestEqual(TEXT("Upper tank hides only its own cross section"),Aero.Positive.Z,
			1.-FMath::Square(Spec.TopDiameterM/Spec.SizeM.X),1.e-6);
		TestTrue(TEXT("Side pressure shifts towards wide end"),Tunnel.Points[I].Z<Aero.RelPosM.Z);
	}
	const auto Trace=Tunnel.Release(*Stack,Input);
	if (!TestEqual(TEXT("Reducer run duration"),Trace.Alpha.Num(),601)) { return false; }
	for (int I=1; I<Trace.Alpha.Num(); ++I)
	{
		if (FMath::Abs(Trace.Alpha[I].Y-Trace.Alpha[I-1].Y)>10.)
		{
			AddError(TEXT("Discontinuous pitch trace"));
			return false;
		}
	}
	auto Sample=Tunnel;
	Sample.ReadSample(Trace,336,Input);
	TestTrue(TEXT("Response changes relative flow"),!Sample.Direction.Equals(Tunnel.Direction,1.e-4));
	TestTrue(TEXT("Sampled loads use current attitude"),!Sample.Result.TorqueLocalNm.Equals(Tunnel.Result.TorqueLocalNm,1.e-3));
	for (int Stage=1; Stage<=3; ++Stage)
	{
		const double Before=Tunnel.Mass;
		Input.Stage=Stage;
		Tunnel.Evaluate(*Stack,Body,Input);
		TestTrue(TEXT("Staging refreshes geometry and mass"),Tunnel.Parts.Num()==8-2*Stage && Tunnel.Mass<Before);
		TestEqual(TEXT("Dropped reducer exposes underside"),Tunnel.Parts[0].Negative.Z,1.,1.e-6);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAdapterCompoundTest,"CosmFoundry.Flight.RigidBody.AdapterCompound",
	CosmGameplayTest::GameplayFlags)
bool FCosmAdapterCompoundTest::RunTest(const FString&)
{
	auto* Scenario=new CosmGameplayTest::FGameplayScenario(*this);
	Scenario->AddStep(TEXT("Weld tapered proxies"),[this](ACosmPlayerController& PC)
	{
		for (const TCHAR* Id : {TEXT("adapter_s"),TEXT("adapter"),TEXT("adapter_l")})
		{
			auto* Body=PC.GetWorld()->SpawnActor<ACosmChaosVesselBody>();
			auto* Def=NewObject<UVesselDefinition>(Body);
			auto* Part=CosmPartCatalog::CreatePart(Def,FName(Id));
			Def->Parts.AddDefaulted_GetRef().Part=Part;
			const auto& Spec=Part->Physics;
			Body->BuildCompound(*Def,0,Spec.DryMassKg,Spec.CenterOfMassM,FVector(0,0,20000),
				FQuat::Identity,FVector::ZeroVector,FVector::ZeroVector,{Spec.DryMassKg});
			auto* Hull=Body->FindComponentByClass<UProceduralMeshComponent>();
			TestTrue(TEXT("One convex collision per reducer"),Hull && Hull->GetBodySetup() &&
				Hull->GetBodySetup()->AggGeom.ConvexElems.Num()==1 && Body->GetShapeCount()==1);
			TestEqual(Id,Body->GetBodyMassKg(),Spec.DryMassKg,Spec.DryMassKg*.015);
			Body->UpdateMassProperties(Spec.DryMassKg,Spec.CenterOfMassM,{Spec.DryMassKg});
			TestEqual(TEXT("Refresh preserves shape density"),Body->GetBodyMassKg(),Spec.DryMassKg,Spec.DryMassKg*.015);
			Body->Destroy();
		}
		return true;
	});
	AddCommand(Scenario);
	return true;
}

static bool ClickLabButton(SWidget& Widget, FName Tag)
{
	if (Tag == TEXT("LabPlots") && Widget.GetTag()==Tag)
	{
		const FGeometry& Geo = Widget.GetCachedGeometry();
		const FVector2D P = Geo.LocalToAbsolute(FVector2D(96.+284.*.56,560.));
		const TSet<FKey> Pressed { EKeys::LeftMouseButton };
		return Widget.OnMouseButtonDown(Geo,FPointerEvent(0,P,P,Pressed,EKeys::LeftMouseButton,0.f,FModifierKeysState())).IsEventHandled();
	}
	if (Widget.GetTag() == Tag && Widget.GetType() == TEXT("SButton"))
	{
		static_cast<SButton&>(Widget).SimulateClick();
		return true;
	}
	FChildren* Children = Widget.GetChildren();
	for (int32 I=0; Children && I<Children->Num(); ++I)
	{
		if (ClickLabButton(*Children->GetChildAt(I),Tag)) { return true; }
	}
	return false;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAeroLabView, "CosmFoundry.Rendered.AeroLab",
	CosmGameplayTest::GameplayFlags | EAutomationTestFlags::NonNullRHI)
bool FCosmAeroLabView::RunTest(const FString&)
{
	auto* Scenario = new CosmGameplayTest::FGameplayScenario(*this);
	const bool bPriorMessages = GEngine->bEnableOnScreenDebugMessagesDisplay;
	Scenario->AddStep(TEXT("Open tunnel on current stack"),[this](ACosmPlayerController& PC)
	{
		auto* Vab = PC.GetWorld()->GetSubsystem<UCosmVabSubsystem>();
		if (!TestTrue(TEXT("Enter editor"),Vab->EnterVab(&PC))) return true;
		TestTrue(TEXT("Open connected design"),Vab->OpenAeroLab());
		TestFalse(TEXT("No duplicate lab"),Vab->OpenAeroLab());
		Vab->StartLaunch();
		TestFalse(TEXT("Lab blocks launch"),Vab->IsLaunching());
		return true;
	});
	const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("Screenshots/AeroLab.png"));
	Scenario->AddStep(TEXT("Capture tunnel"),[File,Frames=0](ACosmPlayerController&) mutable
	{
		if (++Frames < 6) return false;
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(File),true);
		FScreenshotRequest::RequestScreenshot(File,true,false);
		return true;
	});
	Scenario->AddStep(TEXT("Switch to catalogue adapters"),[this,Frames=0](ACosmPlayerController& PC) mutable
	{
		if (FScreenshotRequest::IsScreenshotRequested()) { return false; }
		auto* Vab = PC.GetWorld()->GetSubsystem<UCosmVabSubsystem>();
		if (Frames++ == 0)
		{
			TestTrue(TEXT("Run VAB release"),ClickLabButton(*Vab->AeroLabWidget,TEXT("LabRelease")));
			TestTrue(TEXT("Pin VAB curves"),ClickLabButton(*Vab->AeroLabWidget,TEXT("LabHold")));
			TestTrue(TEXT("Pinned a full run"),!Vab->AeroLabBaseline->Drag.IsEmpty() && !Vab->AeroLabBaseline->Response.Alpha.IsEmpty());
			TestTrue(TEXT("Select adapter article"),ClickLabButton(*Vab->AeroLabWidget,TEXT("LabAdapters")));
			return false;
		}
		if (Frames < 6) { return false; }
		TestTrue(TEXT("3D preview"),ClickLabButton(*Vab->AeroLabWidget,TEXT("LabView")));
		const FString Shot = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("Screenshots/AeroLabAdapters.png"));
		FScreenshotRequest::RequestScreenshot(Shot,true,false);
		return true;
	});
	Scenario->AddStep(TEXT("Render mesh and response"),[this,Frames=0](ACosmPlayerController& PC) mutable
	{
		if (FScreenshotRequest::IsScreenshotRequested()) { return false; }
		auto* Vab=PC.GetWorld()->GetSubsystem<UCosmVabSubsystem>();
		if (Frames++ == 0)
		{
			TestTrue(TEXT("Release adapter stack"),ClickLabButton(*Vab->AeroLabWidget,TEXT("LabRelease")));
			TestTrue(TEXT("Export adapter run"),ClickLabButton(*Vab->AeroLabWidget,TEXT("LabExport")));
		}
		if (Frames==17) { TestTrue(TEXT("Scrub release at 2.8 s"),ClickLabButton(*Vab->AeroLabWidget,TEXT("LabPlots"))); }
		if (Frames<28) { return false; }
		const FString Shot=FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("Screenshots/AeroLab3D.png"));
		FScreenshotRequest::RequestScreenshot(Shot,true,false);
		return true;
	});
	Scenario->AddStep(TEXT("Render CFD reference"),[this,Frames=0](ACosmPlayerController& PC) mutable
	{
		if (FScreenshotRequest::IsScreenshotRequested()) { return false; }
		auto* Vab=PC.GetWorld()->GetSubsystem<UCosmVabSubsystem>();
		if (Frames++ == 0)
		{
			TestTrue(TEXT("Open CFD reference"),ClickLabButton(*Vab->AeroLabWidget,TEXT("LabCfd")));
			return false;
		}
		if (Frames < 6) { return false; }
		const FString Shot=FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("Screenshots/AeroLabCfd.png"));
		FScreenshotRequest::RequestScreenshot(Shot,true,false);
		return true;
	});
	Scenario->AddStep(TEXT("Return without editing"),[this,File,bPriorMessages](ACosmPlayerController& PC)
	{
		if (FScreenshotRequest::IsScreenshotRequested()) return false;
		auto* Vab=PC.GetWorld()->GetSubsystem<UCosmVabSubsystem>();
		TestTrue(TEXT("Screenshot saved"),IFileManager::Get().FileSize(*File)>0);
		TestTrue(TEXT("CFD screenshot saved"),IFileManager::Get().FileSize(*(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("Screenshots/AeroLabCfd.png"))))>0);
		TestTrue(TEXT("Lab stayed open"),Vab->IsAeroLabOpen());
		TestTrue(TEXT("Return to VAB design"),ClickLabButton(*Vab->AeroLabWidget,TEXT("LabAdapters")));
		Vab->CloseAeroLab();
		TestEqual(TEXT("Restore debug messages"),bool(GEngine->bEnableOnScreenDebugMessagesDisplay),bPriorMessages);
		TestTrue(TEXT("Return to editor"),!Vab->IsAeroLabOpen() && Vab->IsInVab());
		TestTrue(TEXT("Reopen with pinned baseline"),Vab->OpenAeroLab() && !Vab->AeroLabBaseline->Drag.IsEmpty());
		Vab->CloseAeroLab();
		Vab->NewEmptyCraft();
		TestFalse(TEXT("Empty stack rejected"),Vab->OpenAeroLab());
		Vab->ExitVab(false);
		return true;
	});
	AddCommand(Scenario);
	return true;
}
#endif
