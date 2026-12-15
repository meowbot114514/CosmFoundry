#include "CosmVesselActor.h"

#include "CosmDebris.h"
#include "CosmOrbitSubsystem.h"
#include "CosmVesselAssembler.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"

void AVessel::ApplyContactDamage(const FVector& IncomingMps)
{
	const double SpeedMps = IncomingMps.Size();
	if (bImpactDamage || SpeedMps <= CrashToleranceMps) { return; }
	ImpactSpeedMps = SpeedMps;
	bImpactDamage = true;
	bStructuralFailure = true;
	CutThrottle();
	StopRcs();
	SetAutomationCommand({});
	if (GEngine && IsPlayerControlled())
	{
		GEngine->AddOnScreenDebugMessage(-1, 8.0f, FColor::Red,
			FString::Printf(TEXT("IMPACT %.1f m/s exceeded %.1f m/s | Hull disabled"), SpeedMps, CrashToleranceMps));
	}
}

void AVessel::ResolveStructuralFailure(bool bOverheated)
{
	CutThrottle();
	bStructuralFailure = true;
	// A damaged docking assembly must retain its part indices until the ports release.
	// Command modules stay with the player. Do not modify a shared catalog definition.
	int32 LostIndex = INDEX_NONE;
	double LowestLimit = TNumericLimits<double>::Max();
	// Loads the failed joint carried, for the report.
	CosmStructure::FCosmJointLoad LostLoad;
	double LostAppliedN = 0.0;
	if (!IsDocked() && VesselDefinition && AeroParts.Num() > 1)
	{
		// Structural load is not just aero pressure: thrust through the stack and
		// the vessel's own rotation both push on the joints. Build the motion
		// state once and let every joint read it.
		CosmStructure::FCosmLoadState LoadState;
		const double MassKg = FMath::Max(GetWetMassKg(), 1.0);
		LoadState.LinearAccelLocalMps2 = FVector(0.0, 0.0, Throttle * MaxThrustN / MassKg);
		LoadState.AngularVelocityLocalRad = ManualAngularVelocityLocalRad;
		LoadState.AngularAccelLocalRadPerSec2 = FVector(
			LastAttitudeTorqueLocalNm.X / FMath::Max(InertiaDiagonalLocalKgM2.X, 1.0),
			LastAttitudeTorqueLocalNm.Y / FMath::Max(InertiaDiagonalLocalKgM2.Y, 1.0),
			LastAttitudeTorqueLocalNm.Z / FMath::Max(InertiaDiagonalLocalKgM2.Z, 1.0));
		TArray<double> PartMassKg;
		GetPartMassKg(PartMassKg);

		int32 Active = 0;
		for (int32 I = 0; I < VesselDefinition->Parts.Num(); ++I)
		{
			const auto& Mount = VesselDefinition->Parts[I];
			if (!Mount.Part || Mount.Stage < CurrentStage) { continue; }
			const auto& Aero = AeroParts[Active++];
			if (Mount.Part->bIsCommand) { continue; }
			if (bOverheated)
			{
				const double Limit = Mount.Part->MaxTemperatureK;
				if (Limit < LowestLimit && Limit < HeatTempK)
				{
					LowestLimit = Limit;
					LostIndex = I;
				}
				continue;
			}
			const double Limit = Aero.JointStrengthN * (bStrutsEnabled ? 2.6 : 1.0);
			const CosmStructure::FCosmJointLoad JointLoad = CosmStructure::ComputeJointLoad(
				StructureGraph, VesselDefinition->Parts, PartMassKg, I, LoadState);
			const double AppliedN = FMath::Max(LastAero.LoadN, JointLoad.EquivalentN);
			if (Limit < LowestLimit && Limit < AppliedN)
			{
				LowestLimit = Limit;
				LostIndex = I;
				LostLoad = JointLoad;
				LostAppliedN = AppliedN;
			}
		}
	}

	FString Report = bOverheated ? TEXT("HULL OVERHEAT") : TEXT("JOINT OVERLOAD");
	if (!bOverheated && LostIndex != INDEX_NONE)
	{
		Report += FString::Printf(TEXT(" | %.0f N axial, %.0f N shear, %.0f Nm (applied %.0f N)"),
			LostLoad.AxialN, LostLoad.ShearN, LostLoad.MomentNm, LostAppliedN);
	}
	if (LostIndex != INDEX_NONE)
	{
		const auto Lost = VesselDefinition->Parts[LostIndex];
		const auto& Orbit = *GetWorld()->GetSubsystem<UCosmOrbitSubsystem>();
		FCosmBodyInfo Frame;
		// The failed joint carries the whole branch above it. Cutting only the
		// part the joint was measured on would leave its children floating with
		// no connection, so take the subtree and let it go as one piece of debris
		// per part.
		TArray<int32> LostIndices;
		if (StructureGraph.IsValid() && StructureGraph.HasPart(LostIndex)
			&& StructureGraph.ParentOf[LostIndex] != INDEX_NONE)
		{
			StructureGraph.Subtree(LostIndex, LostIndices);
		}
		else
		{
			LostIndices.Add(LostIndex);
		}
		if (Orbit.GetBodyInfoAtTime(ManualBody, LastStateUniverseTimeSec, Frame))
		{
			double LostMassKg = 0.0;
			TArray<int32> Spawned;
			for (const int32 Index : LostIndices)
			{
				if (!VesselDefinition->Parts.IsValidIndex(Index))
				{
					continue;
				}
				const FCosmVesselPartInstance& Instance = VesselDefinition->Parts[Index];
				UStaticMesh* Mesh = Instance.Part ? CosmVesselAssembler::GetPartMesh(*Instance.Part) : nullptr;
				if (!Mesh)
				{
					continue;
				}
				const FTransform Transform = Instance.RelTransform * GetActorTransform();
				FActorSpawnParameters Params;
				Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
				ACosmDebris* Debris = GetWorld()->SpawnActor<ACosmDebris>(
					ACosmDebris::StaticClass(), Transform, Params);
				if (!Debris)
				{
					continue;
				}
				const FVector OffsetM = GetActorQuat().RotateVector(Instance.RelTransform.GetLocation() / 100.0);
				const FVector OffsetVelocityMps = FVector::CrossProduct(
					GetActorQuat().RotateVector(ManualAngularVelocityLocalRad), OffsetM);
				const double PartMassKg = Instance.Part->DryMassKg
					+ GetStageFillFraction(Instance.Stage) * Instance.Part->Tank.CapacityKg;
				Debris->InitDebris(ManualBody, Transform, UniPosM + OffsetM,
					Frame.UniVelMps + ManualRelVelMps + OffsetVelocityMps,
					Mesh, nullptr, Transform.GetScale3D(), PartMassKg);
				LostMassKg += PartMassKg;
				Spawned.Add(Index);
			}
			if (!Spawned.IsEmpty())
			{
				UVesselDefinition* Survivor = NewObject<UVesselDefinition>(this);
				Survivor->Parts = VesselDefinition->Parts;
				Spawned.Sort([](int32 A, int32 B) { return A > B; });
				for (const int32 Index : Spawned)
				{
					Survivor->Parts.RemoveAt(Index);
				}
				VesselDefinition = Survivor;
				// ApplyStats retains the pre-fracture fuel fraction of each stage.
				BuildModularAssembly();
				Report += FString::Printf(TEXT(" | Lost %s and %d attached part(s), %.1f kg"),
					*Lost.Part->PartId.ToString(), FMath::Max(Spawned.Num() - 1, 0), LostMassKg);
			}
		}
	}
	if (GEngine && IsPlayerControlled()) { GEngine->AddOnScreenDebugMessage(-1, 6.0f, FColor::Red, Report); }
}

bool AVessel::HasFairing() const
{
	if (!VesselDefinition) { return false; }
	for (const FCosmVesselPartInstance& Instance : VesselDefinition->Parts)
	{
		if (Instance.Part && Instance.Part->bFairing && Instance.Stage >= CurrentStage) { return true; }
	}
	return false;
}

bool AVessel::JettisonFairings()
{
	if (!VesselDefinition || IsDocked() || HasImpactDamage()) { return false; }
	UWorld* World = GetWorld();
	if (!World) { return false; }
	UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	// Frame velocity is a nicety: without it the shroud still leaves with the
	// vessel's own body-relative velocity (tests and bare worlds have no bodies).
	FCosmBodyInfo Frame;
	const bool bHaveFrame = Orbit
		&& Orbit->GetBodyInfoAtTime(ManualBody, LastStateUniverseTimeSec, Frame);

	TArray<int32> FairingIndices;
	for (int32 Index = 0; Index < VesselDefinition->Parts.Num(); ++Index)
	{
		const FCosmVesselPartInstance& Instance = VesselDefinition->Parts[Index];
		if (Instance.Part && Instance.Part->bFairing && Instance.Stage >= CurrentStage)
		{
			FairingIndices.Add(Index);
		}
	}
	if (FairingIndices.IsEmpty()) { return false; }

	// Spawn every shroud as debris before touching the definition, so a failed
	// spawn leaves the vessel intact and the event can be retried.
	TArray<ACosmDebris*> Spawned;
	for (const int32 Index : FairingIndices)
	{
		const FCosmVesselPartInstance& Instance = VesselDefinition->Parts[Index];
		UStaticMesh* Mesh = CosmVesselAssembler::GetPartMesh(*Instance.Part);
		if (!Mesh) { continue; }
		const FTransform Transform = Instance.RelTransform * GetActorTransform();
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ACosmDebris* Debris = World->SpawnActor<ACosmDebris>(ACosmDebris::StaticClass(), Transform, Params);
		if (!Debris)
		{
			for (ACosmDebris* Already : Spawned) { if (Already) { Already->Destroy(); } }
			return false;
		}
		// The two halves leave sideways, never along the stack axis.
		const FVector OffsetM = GetActorQuat().RotateVector(Instance.RelTransform.GetLocation() / 100.0);
		const FVector Radial = FVector(OffsetM.X, OffsetM.Y, 0.0).GetSafeNormal();
		const FVector SideDir = Radial.IsNearlyZero() ? GetActorRightVector() : Radial;
		const FVector SeparationMps = SideDir * 4.0
			+ FVector::CrossProduct(GetActorQuat().RotateVector(ManualAngularVelocityLocalRad), OffsetM);
		const double MassKg = FMath::Max(Instance.Part->Physics.DryMassKg, 0.1);
		Debris->InitDebris(ManualBody, Transform, UniPosM + OffsetM,
			(bHaveFrame ? Frame.UniVelMps : FVector::ZeroVector) + ManualRelVelMps + SeparationMps, Mesh, nullptr,
			Transform.GetScale3D(), MassKg);
		Spawned.Add(Debris);
	}
	if (Spawned.IsEmpty()) { return false; }

	UVesselDefinition* Survivor = NewObject<UVesselDefinition>(this);
	Survivor->Parts = VesselDefinition->Parts;
	for (int32 Index = FairingIndices.Num() - 1; Index >= 0; --Index)
	{
		Survivor->Parts.RemoveAt(FairingIndices[Index]);
	}
	VesselDefinition = Survivor;
	BuildModularAssembly();
	if (GEngine && IsPlayerControlled())
	{
		GEngine->AddOnScreenDebugMessage(-1, 4.0f, FColor::Cyan,
			FString::Printf(TEXT("FAIRING JETTISONED  %d shroud(s) released"), Spawned.Num()));
	}
	return true;
}
