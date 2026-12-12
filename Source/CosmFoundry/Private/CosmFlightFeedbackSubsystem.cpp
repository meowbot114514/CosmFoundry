#include "CosmFlightFeedbackSubsystem.h"

#include "Components/AudioComponent.h"
#include "CosmFlightSurface.h"
#include "CosmPlayMenuSubsystem.h"
#include "CosmVesselActor.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundWaveProcedural.h"

namespace CosmFlightFeedback
{
	static TAutoConsoleVariable<int32> EnableSound(TEXT("cosm.FlightSound"), 1,
		TEXT("Cabin engine, staging and contact sounds (0 off, 1 on)."));

	ECue FSnapshot::TransitionTo(const FSnapshot& Next) const
	{
		if (Next.bContact && !bContact) { return Next.bHard ? ECue::Impact : ECue::Landing; }
		return Next.Stage > Stage ? ECue::Separation : ECue::None;
	}

	void FMixer::Trigger(ECue Next)
	{
		if (Next == ECue::None) { return; }
		Cue = Next;
		CuePhase = 0.f;
		Duration = SampleRate * (Next == ECue::Impact ? 6 : 3) / 10;
		Remaining = Duration;
	}

	void FMixer::Fill(TArrayView<int16> Samples, float Thrust)
	{
		const float Target = FMath::Clamp(Thrust, 0.f, 1.f);
		constexpr float Step = 2.f * UE_PI / SampleRate;
		for (int16& Sample : Samples)
		{
			// Smooth thrust over several milliseconds and filter combustion noise.
			Level += (Target - Level) * 0.003f;
			const float White = Noise.FRand() * 2.f - 1.f;
			LowPass += 0.13f * (White - LowPass);
			MotorPhase += Step * (44.f + 30.f * Level);
			if (MotorPhase >= 2.f * UE_PI) { MotorPhase -= 2.f * UE_PI; }
			float Output = Level * (0.12f * FMath::Sin(MotorPhase) + 0.31f * LowPass);
			if (Remaining > 0)
			{
				const float Amplitude = static_cast<float>(Remaining) / Duration;
				const float Attack = FMath::Min(1.f, (Duration - Remaining) / 96.f);
				const bool bCrash = Cue == ECue::Impact;
				const bool bStage = Cue == ECue::Separation;
				const float Tone = bStage ? 132.f : bCrash ? 43.f : 280.f;
				CuePhase += Step * Tone * (1.f + 0.4f * Amplitude);
				const float NoiseMix = bStage ? White * 0.19f : bCrash ? LowPass * 0.33f : 0.f;
				Output += Attack * Amplitude * Amplitude * (NoiseMix + 0.20f * FMath::Sin(CuePhase));
				--Remaining;
			}
			Sample = static_cast<int16>(FMath::Clamp(Output, -1.f, 1.f) * 32767.f);
		}
	}
}

bool UCosmFlightFeedbackSubsystem::DoesSupportWorldType(EWorldType::Type Type) const
{
	return Type == EWorldType::Game || Type == EWorldType::PIE;
}

TStatId UCosmFlightFeedbackSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCosmFlightFeedbackSubsystem, STATGROUP_Tickables);
}

void UCosmFlightFeedbackSubsystem::Tick(float DeltaTime)
{
	using namespace CosmFlightFeedback;
	UWorld* World = GetWorld();
	const auto* PC = World->GetFirstPlayerController();
	AVessel* Ship = PC && PC->IsLocalController() ? Cast<AVessel>(PC->GetPawn()) : nullptr;
	if (!Ship)
	{
		Tracked.Reset();
		if (Voice) { ReleaseSound(); }
		return;
	}

	const auto& Contact = Ship->GetLastTerrainContactMps();
	FSnapshot Next{Ship->GetCurrentStage(), Contact.IsSet(), false, Ship->GetEngineDeltaVMps()};
	const bool bNewShip = Tracked.Get() != Ship;
	if (bNewShip)
	{
		if (Voice) { ReleaseSound(); }
		Tracked = Ship;
		Previous = Next;
	}
	if (Contact && !Previous.bContact)
	{
		FVector Position, Velocity;
		Next.bHard = Ship->HasImpactDamage()
			|| !Ship->GetBodyRelativeState(Ship->GetVelocityReferenceBody(), Position, Velocity)
			|| !CosmFlightSurface::IsSoftContact(Position.GetSafeNormal(), *Contact);
	}

	const ECue Cue = Previous.TransitionTo(Next);
	// Engine delta-v is integrated from actual thrust. Opening the throttle
	// with a dry tank or coasting on rails must not create a sustained rumble.
	const bool bBurning = !Next.EngineDeltaVMps.Equals(Previous.EngineDeltaVMps, 1.e-8);
	Previous = Next;
	if (Cue == ECue::Separation && GEngine)
	{
		GEngine->AddOnScreenDebugMessage(177, 2.0f, FColor(120, 215, 255),
			FString::Printf(TEXT("ACTIVE STAGE %d   |   %.1f kg in stage   |   %.1f kg total propellant"),
				Next.Stage, Ship->GetCurrentStageFuelKg(), Ship->GetTotalActiveFuelKg()));
	}
	if (!Voice && !bBurning && Cue == ECue::None) { return; }
	UpdateSound(Cue, bBurning ? static_cast<float>(Ship->GetThrottle()) : 0.f, DeltaTime);
}

void UCosmFlightFeedbackSubsystem::UpdateSound(CosmFlightFeedback::ECue Cue, float Thrust, float DeltaTime)
{
	using namespace CosmFlightFeedback;
	const auto* Game = GetWorld()->GetGameInstance();
	const auto* Menu = Game ? Game->GetSubsystem<UCosmPlayMenuSubsystem>() : nullptr;
	if (!EnableSound.GetValueOnGameThread() || !GEngine || !GEngine->UseSound()
		|| !GetWorld()->AllowAudioPlayback() || !GetWorld()->GetAudioDeviceRaw()
		|| (Menu && Menu->GetVolume() <= 0.f))
	{
		if (Voice) { ReleaseSound(); }
		return;
	}

	const bool bStarting = !Voice;
	if (bStarting)
	{
		Stream = NewObject<USoundWaveProcedural>(this);
		Stream->SetSampleRate(FMixer::SampleRate);
		Stream->NumChannels = 1;
		Stream->Duration = INDEFINITELY_LOOPING_DURATION;
		Voice = UGameplayStatics::CreateSound2D(this, Stream, 1.f, 1.f, 0.f, nullptr, false, false);
		if (!Voice) { Stream = nullptr; return; }
		Voice->bIsUISound = false;
	}
	Mixer.Trigger(Cue);
	// Also retire the voice if the device stops consuming queued audio.
	if (Cue != ECue::None) { TailSeconds = 0.95f; }
	else if (Thrust > 0.f) { TailSeconds = FMath::Max(TailSeconds - DeltaTime, 0.40f); }
	else if ((TailSeconds -= DeltaTime) <= 0.f)
	{
		ReleaseSound();
		return;
	}
	// Never enqueue more than three 40 ms blocks, including on muted devices.
	constexpr int32 BlockBytes = FMixer::BlockSize * sizeof(int16);
	const int32 Pending = FMath::Max(0, Stream->GetAvailableAudioByteCount());
	for (int32 Buffered = Pending; Buffered <= 2 * BlockBytes; Buffered += BlockBytes)
	{
		int16 Block[FMixer::BlockSize];
		Mixer.Fill(MakeArrayView(Block), Thrust);
		Stream->QueueAudio(reinterpret_cast<const uint8*>(Block), BlockBytes);
	}
	if (bStarting) { Voice->Play(); }
}

void UCosmFlightFeedbackSubsystem::ReleaseSound()
{
	if (IsValid(Voice))
	{
		Voice->Stop();
		Voice->DestroyComponent();
	}
	Voice = nullptr;
	Stream = nullptr;
	Mixer = CosmFlightFeedback::FMixer{};
	TailSeconds = 0.f;
}

void UCosmFlightFeedbackSubsystem::Deinitialize()
{
	ReleaseSound();
	Super::Deinitialize();
}
