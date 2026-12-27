#include "CosmAeroLab.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "CosmGameplayScenario.h"
#include "CosmVabSubsystem.h"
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
	TestEqual(TEXT("Air-relative q"), T.Result.DynamicPressurePa, .5*T.Air.DensityKgM3*FMath::Square(T.Air.SoundSpeedMps*S.Mach),1.e-5);
	TestEqual(TEXT("AoA sweep"),T.Lift.Num(),61);
	TestTrue(TEXT("Transonic sample"),T.Drag.ContainsByPredicate([](const auto& V){return FMath::IsNearlyEqual(V.X,1.05,1.e-6);}));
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
	TestTrue(TEXT("Vacuum clears previous loads"), T.Drag.IsEmpty() && T.Forces.Num()==1 && T.Forces[0].IsZero() && T.Points.Num()==1);
	return true;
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
	Scenario->AddStep(TEXT("Return without editing"),[this,File,bPriorMessages](ACosmPlayerController& PC)
	{
		if (FScreenshotRequest::IsScreenshotRequested()) return false;
		auto* Vab=PC.GetWorld()->GetSubsystem<UCosmVabSubsystem>();
		TestTrue(TEXT("Screenshot saved"),IFileManager::Get().FileSize(*File)>0);
		TestTrue(TEXT("Lab stayed open"),Vab->IsAeroLabOpen());
		Vab->CloseAeroLab();
		TestEqual(TEXT("Restore debug messages"),bool(GEngine->bEnableOnScreenDebugMessagesDisplay),bPriorMessages);
		TestTrue(TEXT("Return to editor"),!Vab->IsAeroLabOpen() && Vab->IsInVab());
		Vab->NewEmptyCraft();
		TestFalse(TEXT("Empty stack rejected"),Vab->OpenAeroLab());
		Vab->ExitVab(false);
		return true;
	});
	AddCommand(Scenario);
	return true;
}
#endif
