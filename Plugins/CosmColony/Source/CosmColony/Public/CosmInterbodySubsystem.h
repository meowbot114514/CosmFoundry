#pragma once

#include "CoreMinimal.h"
#include "CosmTileTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "CosmInterbodySubsystem.generated.h"

class UCosmColonySubsystem;

/** A physical manifest. Goods are in inventory units. All epochs are universe seconds. */
USTRUCT()
struct COSMCOLONY_API FCosmInterbodyLoad
{
	GENERATED_BODY()

	UPROPERTY() FGuid FlightId;
	UPROPERTY() FGuid VesselId;
	UPROPERTY() FName FromBody;
	UPROPERTY() FName ToBody;
	UPROPERTY() FCosmTileId From;
	UPROPERTY() FString Design;
	UPROPERTY() TMap<FName, double> Cargo;
	UPROPERTY() TMap<FName, double> BuildCost;
	UPROPERTY() TMap<FName, double> Provisions;
	UPROPERTY() int32 Crew = 0;
	UPROPERTY() int32 Seats = 0;
	UPROPERTY() double PayloadKg = 0.0;
	UPROPERTY() double DepartSec = 0.0;
	UPROPERTY() double FuelKg = 0.0;
	UPROPERTY() double ImportedKg = 0.0;
	UPROPERTY() double ExportedKg = 0.0;
	double FuelSpent(double RemainingKg) const
	{
		// Includes fuel discarded with separated tanks.
		return FMath::Max(0.0, FuelKg + ImportedKg - ExportedKg - RemainingKg);
	}
	/** For recovered hulls only. One delivered outbound hull is consumed per return. */
	UPROPERTY() FGuid OutboundRouteId;
	UPROPERTY() bool bReusable = false;
};

/** One immutable proof per complete physical delivery, including direction and design. */
USTRUCT()
struct COSMCOLONY_API FCosmInterbodyRoute
{
	GENERATED_BODY()

	UPROPERTY() FGuid RouteId;
	UPROPERTY() FCosmInterbodyLoad Proof;
	UPROPERTY() FCosmTileId To;
	UPROPERTY() double DurationSec = 0.0;
	UPROPERTY() double UsedFuelKg = 0.0;
	UPROPERTY() bool bInterplanetary = false;
	UPROPERTY() bool bEnabled = false;
	UPROPERTY() double NextDepartureSec = 0.0;
	UPROPERTY() double NextWindowSec = 0.0;
	UPROPERTY() double DeliveredKg = 0.0;
	UPROPERTY() int32 DeliveredCrew = 0;
	UPROPERTY() int32 Departures = 0;
	UPROPERTY() int32 RecoveredHulls = 0;
	UPROPERTY() TMap<FName, double> Delivered;
	UPROPERTY() FString Status;
};

USTRUCT()
struct COSMCOLONY_API FCosmInterbodyTrip
{
	GENERATED_BODY()

	UPROPERTY() FGuid TripId;
	UPROPERTY() FGuid RouteId;
	UPROPERTY() FCosmInterbodyLoad Load;
	UPROPERTY() FCosmTileId To;
	UPROPERTY() TMap<FName, double> Remaining;
	UPROPERTY() int32 Passengers = 0;
	UPROPERTY() int32 Technicians = 0;
	UPROPERTY() double ArriveSec = 0.0;
	UPROPERTY() double RetrySec = 0.0;
	UPROPERTY() double FuelUsedKg = 0.0;
	UPROPERTY() bool bInterplanetary = false;
	UPROPERTY() FString Status;
};

USTRUCT()
struct COSMCOLONY_API FCosmInterbodySnapshot
{
	GENERATED_BODY()

	UPROPERTY() TArray<FCosmInterbodyRoute> Routes;
	UPROPERTY() TArray<FCosmInterbodyTrip> Trips;
	/** Recent completed background manifests. Totals on the proof remain cumulative. */
	UPROPERTY() TArray<FCosmInterbodyTrip> Receipts;
	UPROPERTY() TArray<FCosmInterbodyLoad> Flights;
	UPROPERTY() FName LoadResource;
	UPROPERTY() double LoadUnits = 0.0;
};

/** Game layer resolves orbital feasibility at the actual dispatch epoch. */
DECLARE_DELEGATE_RetVal_FourParams(bool, FCosmInterbodyWindow,
	const FCosmInterbodyRoute&, double, double&, double&);

UCLASS()
class COSMCOLONY_API UCosmInterbodySubsystem : public UWorldSubsystem
{
	GENERATED_BODY()
public:
	const FCosmInterbodySnapshot& GetState() const { return State; }
	static bool Validate(const FCosmInterbodySnapshot& Snapshot, FString& Error);
	bool Restore(const FCosmInterbodySnapshot& Snapshot, FString& Error);
	bool SetLoad(FName ResourceId, double Units, FString& Error);
	bool SetEnabled(const FGuid& RouteId, bool bEnabled, FString& Error);
	bool Dispatch(const FGuid& RouteId, FString& Error);
	double NextEventSec(double NowSec) const;
	void ProcessEvents(double NowSec);
	FCosmInterbodyWindow Window;

	static double MassKg(const FCosmInterbodyLoad& Load);
	static TMap<FName, double> Supplies(int32 Crew, double DurationSec);
	const FCosmInterbodyLoad* FindFlight(const FGuid& VesselId) const;
	void RecordFlight(const FCosmInterbodyLoad& Load);
	void RecordTransfer(const FGuid& VesselId, double DeltaKg);
	void AbandonFlight(const FGuid& VesselId);
	bool DeliverFlight(const FGuid& VesselId, const FCosmTileId& To, double ArrivalSec,
		double RemainingFuelKg, bool bInterplanetary, bool bCrewAlreadyAdmitted, FString& Error);

private:
	UPROPERTY() FCosmInterbodySnapshot State;
	bool TryDispatch(FCosmInterbodyRoute& Route, double NowSec, bool bManual, FString& Error);
	bool Unload(FCosmInterbodyTrip& Trip, double NowSec);
};
