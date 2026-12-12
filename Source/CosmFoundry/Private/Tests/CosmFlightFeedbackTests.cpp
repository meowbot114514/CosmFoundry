#if WITH_DEV_AUTOMATION_TESTS

#include "CosmFlightFeedbackSubsystem.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmFeedbackTransitions, "CosmFoundry.Feedback.Transitions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmFeedbackTransitions::RunTest(const FString& Parameters)
{
	using namespace CosmFlightFeedback;
	const FSnapshot First{0, false, false};
	const FSnapshot NextStage{1, false, false};
	const FSnapshot Landed{1, true, false};
	const FSnapshot Impact{1, true, true};
	TestTrue(TEXT("Only a forward stage transition fires"), First.TransitionTo(NextStage) == ECue::Separation);
	TestTrue(TEXT("Repeated frame stays silent"), NextStage.TransitionTo(NextStage) == ECue::None);
	TestTrue(TEXT("New launch is not a separation"), NextStage.TransitionTo(First) == ECue::None);
	TestTrue(TEXT("Soft contact chimes once"), NextStage.TransitionTo(Landed) == ECue::Landing);
	TestTrue(TEXT("Impact overrides stage feedback"), First.TransitionTo(Impact) == ECue::Impact);
	TestTrue(TEXT("Restored crash remains quiet"), Impact.TransitionTo(Impact) == ECue::None);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmFeedbackMixer, "CosmFoundry.Feedback.PcmEnvelope",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmFeedbackMixer::RunTest(const FString& Parameters)
{
	using namespace CosmFlightFeedback;
	FMixer Mixer;
	int16 Block[FMixer::BlockSize];
	const auto Peak = [&]()
	{
		int32 Result = 0;
		for (int16 Sample : Block) { Result = FMath::Max(Result, FMath::Abs(static_cast<int32>(Sample))); }
		return Result;
	};
	Mixer.Fill(MakeArrayView(Block), 0.f);
	TestEqual(TEXT("Unpowered coast is digital silence"), Peak(), 0);
	Mixer.Fill(MakeArrayView(Block), 1.f);
	TestTrue(TEXT("Under thrust the cabin channel has energy"), Peak() > 1000);
	Mixer.Trigger(ECue::Impact);
	Mixer.Fill(MakeArrayView(Block), 1.f);
	TestTrue(TEXT("Combined voice has headroom"), Peak() > 1000 && Peak() < 32767);
	for (int32 I = 0; I < 18; ++I) { Mixer.Fill(MakeArrayView(Block), 0.f); }
	TestFalse(TEXT("The release tail finishes"), Mixer.IsAudible());
	TestEqual(TEXT("No steady audio after cutoff"), Peak(), 0);
	for (ECue Cue : { ECue::Separation, ECue::Landing, ECue::Impact })
	{
		Mixer.Trigger(Cue);
		Mixer.Fill(MakeArrayView(Block), 0.f);
		TestTrue(TEXT("Each one-shot plays even with the motor off"), Peak() > 1000);
	}
	return true;
}

#endif
