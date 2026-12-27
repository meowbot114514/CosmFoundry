#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "CosmTypes.h"
#include "CosmLocalMapActor.generated.h"

class ACosmPlanetActor;
struct FCosmLandingSite;

/** Non-rendering east/north/up frame for survey controls. PQS owns all terrain. */
UCLASS()
class COSMFOUNDRY_API ACosmLocalMapActor : public AActor
{
	GENERATED_BODY()
public:
	ACosmLocalMapActor();
	static ACosmPlanetActor* ResolveSite(UWorld* World, const FCosmLandingSite& Site, FCosmBodyHandle& OutBody, FName Expected = NAME_None);
	bool BindSite(const FCosmLandingSite& Site);
	FVector LocalToWorldCm(double X, double Y, double Z) const;
	FVector WorldCmToLocal(const FVector& WorldCm) const;
	double GetGroundZLocal(double X, double Y) const;
	const FString& GetPlanetName() const { return PlanetName; }
	const FString& GetBiomeName() const { return BiomeName; }
	/** Sample the current survey position in the local east/north frame (m). */
	FString GetBiomeNameAt(const FVector& LocalM) const;

private:
	TWeakObjectPtr<ACosmPlanetActor> Planet;
	FCosmBodyHandle Body;
	double RadiusM = 0.0;
	FString PlanetName;
	FString BiomeName;
};
