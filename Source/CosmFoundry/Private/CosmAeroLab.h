#pragma once
#include "CosmOrbitalTypes.h"
#include "CosmVesselAero.h"

class SWidget;
class UCosmVabSubsystem;

namespace CosmAeroLab
{
	struct FSettings
	{
		double AltitudeKm = 5., Mach = .8, Alpha = 6., Beta = 0., Roll = 0., Fuel = 100.;
		int32 Stage = 0;
		bool bLimit = true;
	};

	struct FCoefficients
	{
		double Cd = 0., Cl = 0., Cm = 0.;
	};

	struct FResponse
	{
		TArray<FVector2D> Alpha, Slip, Rate;
		TArray<FQuat> Attitude;
		TArray<FVector> Omega;
		bool bStopped = false;
	};

	struct FBaseline
	{
		FString Label;
		TArray<FVector2D> Drag, Lift, Pitch;
		FResponse Response;
	};

	/** Static air-relative probe, body +Z forward. Geometry changes only at separation. */
	struct FTunnel
	{
		TArray<FCosmAeroPart> Parts;
		TArray<FName> Ids;
		TArray<FVector> Forces, Points;
		TArray<int32> Order;
		TArray<FVector2D> Drag, Lift, Pitch;
		FCosmAirSample Air;
		FCosmAeroResult Result;
		FCoefficients Coeff;
		FVector Center = FVector::ZeroVector, Direction = FVector::UpVector;
		FVector Normal = FVector::ForwardVector, PitchAxis = FVector::RightVector;
		double Area = 0., Diameter = 0., Mass = 0.;
		int32 CachedStage = INDEX_NONE;
		bool bLimited = false;
		TOptional<double> PitchMargin;

		// One tunnel per immutable VAB snapshot.
		void Evaluate(const UVesselDefinition& Craft, const FCosmBodyInfo& Body, const FSettings& Input);
		void ReadSample(const FResponse& Trace, int32 Index, const FSettings& Input);
		FResponse Release(const UVesselDefinition& Craft, const FSettings& Input, int32 Hz = 120) const;
		FString Csv(const FCosmBodyInfo& Body, const FSettings& Input) const;
	};
	/** Isolated stepped reference article, built from stock parts without touching VAB history. */
	UVesselDefinition* MakeReducerStack();
	/** Standalone dev window: load all surface bodies from a system file (SampleAir-ready). */
	TArray<FCosmBodyInfo> LoadStandaloneBodies(UObject* Outer, const FString& SystemPath, FString* OutHomeName = nullptr);
	/** Standalone dev window: stock Foundry Launch Vehicle with its pod instruments. */
	UVesselDefinition* MakeStandaloneCraft(UObject* Outer);
	TSharedRef<SWidget> Create(UCosmVabSubsystem& Vab, UVesselDefinition& Craft, TSharedRef<FBaseline> Pin);
	TSharedRef<SWidget> CreateStandalone(UVesselDefinition& Craft, const TArray<FCosmBodyInfo>& Bodies,
		const FString& Title, TSharedRef<FBaseline> Pin, TFunction<void()> OnClose);
}
