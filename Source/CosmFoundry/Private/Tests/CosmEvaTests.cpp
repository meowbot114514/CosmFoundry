#if WITH_DEV_AUTOMATION_TESTS

#include "CosmEvaCharacter.h"
#include "CosmEvaMotion.h"
#include "CosmGameplayScenario.h"
#include "CosmOriginSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "InputKeyEventArgs.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmEvaMotionTest, "CosmFoundry.EVA.OrbitalMotion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmEvaMotionTest::RunTest(const FString& Parameters)
{
	const FVector Spin(0, 0, 0.2);
	const FVector Velocity = CosmEva::VelocityAtHatch(FVector(0, 3000, 0), Spin, FVector(4, 0, 0));
	TestTrue(TEXT("The hatch inherits tangential velocity"), Velocity.Equals(FVector(0, 3000.8, 0), 1.e-9));

	FCosmBodyInfo From, To;
	From.UniPosM = FVector(1.e9, -3.e8, 7.e7);
	From.UniVelMps = FVector(34221, -21554, 80);
	To.UniPosM = FVector(-3.e8, 2.e8, 4.e7);
	To.UniVelMps = FVector(6261, 3554, -5);
	CosmEva::FMotion Suit{FVector(1200000, 0, 0), Velocity};
	const FVector BeforeM = From.UniPosM + Suit.PositionM;
	const FVector BeforeMps = From.UniVelMps + Suit.VelocityMps;
	Suit.ChangeParent(From, To);
	TestTrue(TEXT("SOI change preserves inertial position"), (To.UniPosM + Suit.PositionM).Equals(BeforeM, 1.e-6));
	TestTrue(TEXT("SOI change preserves inertial velocity"), (To.UniVelMps + Suit.VelocityMps).Equals(BeforeMps, 1.e-8));

	const double OrbitRadiusM = 2200000.0;
	const double GM = 4.e13;
	CosmEva::FMotion Free{FVector(OrbitRadiusM, 0, 0), FVector(0, FMath::Sqrt(GM / OrbitRadiusM), 0)};
	Free.Advance(30.0, GM, FVector::ZeroVector);
	TestTrue(TEXT("A coasting suit retains orbit without controller input"),
		FMath::Abs(Free.PositionM.Size() - OrbitRadiusM) < 0.01);
	TestTrue(TEXT("An accessible slow hatch permits boarding"), CosmEva::CanBoard(2.5, 1.5));
	TestFalse(TEXT("A remote hatch rejects boarding"), CosmEva::CanBoard(2.51, 0.0));
	TestFalse(TEXT("A fast crossing rejects boarding"), CosmEva::CanBoard(0.1, 1.51));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmEvaObstacleTest, "CosmFoundry.EVA.CapsuleSweep",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmEvaObstacleTest::RunTest(const FString& Parameters)
{
	const FVector Up = FVector::UpVector;
	const FQuat Tilt(Up, 0.37);
	const FVector Side = Tilt.RotateVector(FVector::RightVector);
	const FVector Base(10000000, -7000, 2000);
	const TArray<CosmEva::FBarrier> Wall = { {Base, Tilt, FVector(8, 0.1, 2)} };
	const FVector Start = Base + Side * 5.0;
	const FVector End = Base - Side * 5.0;
	TestFalse(TEXT("Blocked hatch location rejected"), CosmEva::IsClear(Wall, Base, Up, 0.35, 0.9));
	TestTrue(TEXT("Free point beside the wall"), CosmEva::IsClear(Wall, Start, Up, 0.35, 0.9));
	const auto Hit = CosmEva::Sweep(Wall, Start, End, Up, 0.35, 0.9);
	TestTrue(TEXT("A long step cannot pass through a thin rotated wall"), FMath::IsNearlyEqual(Hit.Fraction, 0.455, 1.e-6));
	TestTrue(TEXT("The contact normal points to the walking side"), Hit.Normal.Equals(Side, 1.e-6));
	TestEqual(TEXT("Walk under an overhead obstacle"),
		CosmEva::Sweep(Wall, Start - Up * 3.1, End - Up * 3.1, Up, 0.35, 0.9).Fraction, 1.0);

	const FVector Translation(100, 200, 300);
	const TArray<CosmEva::FBarrier> Ship = { {Base + Translation, Tilt, FVector(8, 0.1, 2), Translation} };
	TestTrue(TEXT("Moving-hull sweep uses relative coordinates"),
		FMath::IsNearlyEqual(CosmEva::Sweep(Ship, Start, End + Translation, Up, 0.35, 0.9, 1.0).Fraction, Hit.Fraction, 1.e-6));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmEvaOrbitRoundTrip, "CosmFoundry.Baseline.OrbitalEva", CosmGameplayTest::GameplayFlags)
bool FCosmEvaOrbitRoundTrip::RunTest(const FString& Parameters)
{
	using namespace CosmGameplayTest;
	auto* Scenario = new FGameplayScenario(*this);
	const auto Ship = MakeShared<TWeakObjectPtr<AVessel>>();
	const auto Exterior = MakeShared<TWeakObjectPtr<ACosmEvaCharacter>>();
	Scenario->AddStep(TEXT("exiting from a coasting vessel"), [this, Ship, Exterior](ACosmPlayerController& Controller)
	{
		auto* Vessel = CastChecked<AVessel>(Controller.GetPawn());
		*Ship = Vessel;
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, *Controller.GetWorld(), Home)) { return true; }
		const double RadiusM = Home.SurfaceRadiusM + 200000.0;
		Vessel->CutThrottle();
		if (!TestTrue(TEXT("Start in a stable parking orbit"), Vessel->ForceRailsStateAround(Home.Handle,
			Home.UniPosM + FVector(RadiusM, 0, 0), FVector(0, FMath::Sqrt(Home.GM / RadiusM), 0)))) { return true; }
		InvokeAction(*this, Controller, TEXT("EnterSurfaceEva"));
		TestTrue(TEXT("Vessel yaw does not trigger orbital EVA"), Controller.GetPawn() == Vessel);
		InvokeAction(*this, Controller, TEXT("RequestEva"));
		*Exterior = Cast<ACosmEvaCharacter>(Controller.GetPawn());
		TestTrue(TEXT("Player possesses the suit in vacuum"), Exterior->IsValid() && Exterior->Get()->IsInSpace());
		return true;
	});
	Scenario->AddStep(TEXT("returning through the hatch"), [this, Ship, Exterior](ACosmPlayerController& Controller)
	{
		if (!TestTrue(TEXT("Orbital EVA retains control"), Exterior->IsValid() && Controller.GetPawn() == Exterior->Get())) { return true; }
		const auto* Origin = Controller.GetWorld()->GetSubsystem<UCosmOriginSubsystem>();
		TestTrue(TEXT("Suit is the floating origin focus"), Origin->GetFocusActor() == Exterior->Get());
		TestEqual(TEXT("Shared clock at 1x"), Controller.GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->GetEffectiveWarpRate(), 1.0);
		TestTrue(TEXT("The suit remained beside the moving hatch"), Exterior->Get()->CanBoardShip());
		InvokeAction(*this, Controller, TEXT("ReturnToSurveyPawn"));
		TestTrue(TEXT("Control and focus transfer back together"), Ship->IsValid() && Controller.GetPawn() == Ship->Get()
			&& Origin->GetFocusActor() == Ship->Get() && !Exterior->IsValid());
		return true;
	});
	Scenario->AddStep(TEXT("thrusting away from the hatch"), [this, Exterior](ACosmPlayerController& Controller)
	{
		InvokeAction(*this, Controller, TEXT("RequestEva"));
		*Exterior = Cast<ACosmEvaCharacter>(Controller.GetPawn());
		if (!TestTrue(TEXT("Repeated egress starts within the hatch window"), Exterior->IsValid()
			&& Exterior->Get()->CanBoardShip())) { return true; }
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::S, IE_Pressed, 1.0f));
		return true;
	});
	Scenario->AddStep(TEXT("rejecting unsafe boarding"), [this, Ship, Exterior](ACosmPlayerController& Controller)
	{
		if (!TestTrue(TEXT("The suit remains active in free flight"), Exterior->IsValid())) { return true; }
		if (Exterior->Get()->CanBoardShip()) { return false; }
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::S, IE_Released, 0.0f));
		InvokeAction(*this, Controller, TEXT("ReturnToSurveyPawn"));
		TestTrue(TEXT("Failed boarding leaves the suit controlled"), Controller.GetPawn() == Exterior->Get());
		Controller.PrepareForWorldRestore();
		TestTrue(TEXT("World restore recovers the pilot even outside boarding range"),
			Controller.GetPawn() == Ship->Get() && !Exterior->IsValid());
		return true;
	});
	AddCommand(Scenario);
	return true;
}

#endif
