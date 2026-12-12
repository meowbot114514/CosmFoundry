#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "CosmFlightFeedbackSubsystem.generated.h"

class AVessel;
class USoundWaveProcedural;
class UAudioComponent;

namespace CosmFlightFeedback
{
	enum class ECue : uint8 { None, Separation, Landing, Impact };

	/** Per-possession edge detector. A first snapshot (including restore) never replays history. */
	struct FSnapshot
	{
		int32 Stage = 0;
		bool bContact = false;
		bool bHard = false;
		FVector EngineDeltaVMps = FVector::ZeroVector;

		ECue TransitionTo(const FSnapshot& Next) const;
	};

	/** Bounded mono cabin mix, generated in short blocks on the game thread. */
	struct FMixer
	{
		static constexpr int32 SampleRate = 24000;
		static constexpr int32 BlockSize = SampleRate / 25;
		void Trigger(ECue Next);
		void Fill(TArrayView<int16> Samples, float Thrust);
		bool IsAudible() const { return Level > 0.0001f || Remaining > 0; }

	private:
		FRandomStream Noise{12967};
		float Level = 0.f;
		float LowPass = 0.f;
		float MotorPhase = 0.f;
		float CuePhase = 0.f;
		ECue Cue = ECue::None;
		int32 Remaining = 0;
		int32 Duration = 0;
	};
}

/** Only the currently piloted vessel drives the cabin channel, regardless of fleet size. */
UCLASS()
class UCosmFlightFeedbackSubsystem final : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual void Deinitialize() override;
	virtual bool DoesSupportWorldType(EWorldType::Type Type) const override;

private:
	void UpdateSound(CosmFlightFeedback::ECue Cue, float Thrust, float DeltaTime);
	void ReleaseSound();

	TWeakObjectPtr<AVessel> Tracked;
	CosmFlightFeedback::FSnapshot Previous;
	CosmFlightFeedback::FMixer Mixer;
	UPROPERTY(Transient) TObjectPtr<USoundWaveProcedural> Stream;
	UPROPERTY(Transient) TObjectPtr<UAudioComponent> Voice;
	float TailSeconds = 0.f;
};
