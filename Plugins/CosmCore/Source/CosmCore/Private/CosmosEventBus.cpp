#include "CosmosEventBus.h"

void UCosmosEventBusSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
}

void UCosmosEventBusSubsystem::Deinitialize()
{
	Channels.Empty();
	Super::Deinitialize();
}

void UCosmosEventBusSubsystem::Publish(FName Channel, const FCosmosEvent& Event)
{
	if (FCosmosEventNativeDelegate* Existing = Channels.Find(Channel))
	{
		Existing->Broadcast(Event);
	}
	OnAnyEvent.Broadcast(Event);
}

void UCosmosEventBusSubsystem::PublishSimple(FName Channel, const FVector& LocationUniM, double DoubleValue, int32 IntValue)
{
	FCosmosEvent Event;
	Event.EventName = Channel;
	Event.LocationUniM = LocationUniM;
	Event.DoubleValue = DoubleValue;
	Event.IntValue = IntValue;
	Publish(Channel, Event);
}
