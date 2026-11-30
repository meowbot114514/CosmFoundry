#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "CosmTypes.h"
#include "CosmosEventBus.generated.h"

/**
 * Lightweight typed event bus. The only sanctioned way for Cosm* systems to
 * talk to each other without hard references.
 *
 * Two faces, one bus:
 *  - C++:  SubscribeNative/UnsubscribeNative - typed, per-channel, zero
 *          reflection overhead. (Dynamic delegates cannot be UFUNCTION
 *          parameters, so the typed API is C++-only.)
 *  - BP :  OnAnyEvent dispatcher fires for EVERY published event; filter by
 *          Event.EventName. Bind like any normal event dispatcher.
 *  - Later: a BlueprintAsyncActionBase "WaitForEvent" node gives BP clean
 *          per-channel async semantics without touching this class again.
 */
DECLARE_MULTICAST_DELEGATE_OneParam(FCosmosEventNativeDelegate, const FCosmosEvent&);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FCosmosEventBPDelegate, const FCosmosEvent&, Event);

UCLASS()
class COSMCORE_API UCosmosEventBusSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	//~ Begin USubsystem
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	//~ End USubsystem

	/** C++ typed per-channel subscription. Keep the returned handle for UnsubscribeNative. */
	FDelegateHandle SubscribeNative(FName Channel, FCosmosEventNativeDelegate::FDelegate Handler)
	{
		return Channels.FindOrAdd(Channel).Add(MoveTemp(Handler));
	}

	void UnsubscribeNative(FName Channel, const FDelegateHandle& Handle)
	{
		if (FCosmosEventNativeDelegate* Existing = Channels.Find(Channel))
		{
			Existing->Remove(Handle);
		}
	}

	/** Blueprint tap: fires for every published event; filter by Event.EventName. */
	UPROPERTY(BlueprintAssignable, Category = "Cosm|Events")
	FCosmosEventBPDelegate OnAnyEvent;

	UFUNCTION(BlueprintCallable, Category = "Cosm|Events")
	void Publish(FName Channel, const FCosmosEvent& Event);

	/** Publish with only a name and a location; covers most use cases. */
	void PublishSimple(FName Channel, const FVector& LocationUniM = FVector::ZeroVector, double DoubleValue = 0.0, int32 IntValue = 0);

private:
	TMap<FName, FCosmosEventNativeDelegate> Channels;
};
