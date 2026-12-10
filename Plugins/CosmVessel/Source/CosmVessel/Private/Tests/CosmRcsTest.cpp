#if WITH_DEV_AUTOMATION_TESTS

#include "CosmRcs.h"
#include "CosmVesselTypes.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmRcsBalanceTest, "CosmFoundry.Vessel.RcsBalance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmRcsBalanceTest::RunTest(const FString& Parameters)
{
	UVesselDefinition* Design = NewObject<UVesselDefinition>();
	UPartDefinition* Block = NewObject<UPartDefinition>(Design);
	Block->RcsThrustN = 1000.0;
	Block->RcsJetDirections = {FVector::ForwardVector};
	for (int32 I = 0; I < 2; ++I)
	{
		auto& Mount = Design->Parts.AddDefaulted_GetRef();
		Mount.Part = Block;
		Mount.Stage = I;
		Mount.RelTransform.SetTranslation(FVector(0.0, I == 0 ? 100.0 : -200.0, 0.0));
	}
	TArray<FCosmRcsJet> Jets;
	CosmRcs::BuildJets(*Design, 0, Jets);
	const TArray<double> Fuel{1.0, 1.0};
	const auto Raw = CosmRcs::Allocate(Jets, FVector::ZeroVector, FVector::ForwardVector, Fuel, false);
	const auto Balanced = CosmRcs::Allocate(Jets, FVector::ZeroVector, FVector::ForwardVector, Fuel, true);
	TestEqual(TEXT("Both unbalanced jets deliver thrust"), Raw.ForceLocalN.X, 2000.0, 0.001);
	TestEqual(TEXT("Installed moment arms are metres"), Raw.TorqueLocalNm.Z, 1000.0, 0.001);
	TestTrue(TEXT("Balancing keeps translation and removes most residual torque"),
		Balanced.ForceLocalN.X >= 1450.0 && Balanced.TorqueLocalNm.Size() < Raw.TorqueLocalNm.Size() * 0.05);
	const auto Shifted = CosmRcs::Allocate(Jets, FVector(0, -50.0 / 100.0, 0), FVector::ForwardVector, Fuel, true);
	TestEqual(TEXT("Moving the wet center between the jets restores full authority"), Shifted.ForceLocalN.X, 2000.0, 0.01);
	TestTrue(TEXT("Balanced symmetric layout has zero moment"), Shifted.TorqueLocalNm.IsNearlyZero(0.001));
	Design->Parts[1].RelTransform.SetRotation(FQuat(FVector::UpVector, 0.5 * UE_DOUBLE_PI));
	CosmRcs::BuildJets(*Design, 1, Jets);
	TestEqual(TEXT("Separated stage no longer contributes a jet"), Jets.Num(), 1);
	const auto Rotated = CosmRcs::Allocate(Jets, Jets[0].PositionM, FVector::RightVector, Fuel, true);
	TestEqual(TEXT("Local nozzle direction follows its installation"), Rotated.ForceLocalN.Y, 1000.0, 0.001);
	const TArray<double> EmptyStage{1.0, 0.0};
	TestTrue(TEXT("An empty feed stage cannot fire"), CosmRcs::Allocate(Jets, {}, FVector::RightVector, EmptyStage, true).ForceLocalN.IsNearlyZero());
	return true;
}

#endif
