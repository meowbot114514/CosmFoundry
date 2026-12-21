#include "CosmVesselActor.h"

#include "CosmDebris.h"
#include "CosmOrbitSubsystem.h"
#include "CosmVesselAssembler.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"

void AVessel::ApplyContactDamage(const FVector& IncomingMps)
{
	const double SpeedMps = IncomingMps.Size();
	if (SpeedMps <= CrashToleranceMps) { return; }
	LastSplitError.Reset();
	ImpactSpeedMps = SpeedMps;
	PendingImpactFeedback = IncomingMps;
	bImpactDamage = true;
	bStructuralFailure = true;
	// A crash does not erase the hull: the parts that survived decide what it can still
	// do. Thrust and RCS are cut either way (they are what just failed), but a hull with
	// a command module keeps its automation instead of being switched off wholesale.
	const CosmStructure::FCosmSurvivorCapabilities Caps = VesselDefinition
		? CosmStructure::EvaluateSurvivorCapabilities(VesselDefinition->Parts, CurrentStage)
		: CosmStructure::FCosmSurvivorCapabilities();
	CutThrottle();
	StopRcs();
	if (!CanOperateAfterDamage())
	{
		SetAutomationCommand({});
	}
	UE_LOG(LogTemp, Display,
		TEXT("CosmImpact: before fracture command=%d engine=%d rcs=%d power=%d automationCleared=%d"),
		Caps.CommandParts, Caps.EngineParts, Caps.RcsParts, Caps.BatteryParts,
		CanOperateAfterDamage() ? 0 : 1);
	if (GEngine && IsPlayerControlled())
	{
		GEngine->AddOnScreenDebugMessage(-1, 8.0f, FColor::Red,
			FString::Printf(TEXT("IMPACT %.1f m/s exceeded %.1f m/s | Inspect surviving systems"), SpeedMps, CrashToleranceMps));
	}
}

void AVessel::DumpSurvivorState(const TCHAR* Context) const
{
	int32 PartCount = VesselDefinition ? VesselDefinition->Parts.Num() : 0;
	int32 ActiveParts = 0;
	double ActiveDryKg = 0.0;
	if (VesselDefinition)
	{
		for (const FCosmVesselPartInstance& Instance : VesselDefinition->Parts)
		{
			if (!Instance.Part || Instance.Stage < CurrentStage) { continue; }
			++ActiveParts;
			ActiveDryKg += Instance.Part->Physics.DryMassKg;
		}
	}
	TArray<double> PartMassKg;
	GetPartMassKg(PartMassKg);
	double SumPartKg = 0.0;
	for (const double Kg : PartMassKg) { SumPartKg += Kg; }

	const double GravityMps2 = 9.80665;
	const FVector AccelLocal = FVector(0.0, 0.0, LastAppliedThrustN / FMath::Max(GetWetMassKg(), 1.0));

	const CosmStructure::FCosmSurvivorCapabilities Caps = VesselDefinition
		? CosmStructure::EvaluateSurvivorCapabilities(VesselDefinition->Parts, CurrentStage)
		: CosmStructure::FCosmSurvivorCapabilities();
	UE_LOG(LogTemp, Display,
		TEXT("CosmSurvivorCaps %s command=%d engine=%d tank=%d rcs=%d power=%d canFly=%d canSteer=%d"),
		Context ? Context : TEXT("-"), Caps.CommandParts, Caps.EngineParts, Caps.TankParts,
		Caps.RcsParts, Caps.BatteryParts, CanOperateAfterDamage() ? 1 : 0, CanSteerAfterDamage() ? 1 : 0);
	UE_LOG(LogTemp, Display,
		TEXT("CosmSurvivor %s parts=%d(active %d) joints=%d graphParts=%d mass wet=%.1f sumParts=%.1f dry=%.1f thrust=%.0f aero=%d legs=%d fuel=%.1f stage=%d rails=%d manual=%d sleep=%d landed=%d vel=%.1f accelLocal=(%.2f,%.2f,%.2f) g=%.2f"),
		Context ? Context : TEXT("-"),
		PartCount, ActiveParts,
		StructureGraph.Joints.Num(), StructureGraph.NumParts(),
		GetWetMassKg(), SumPartKg, ActiveDryKg, MaxThrustN,
		AeroParts.Num(), LegTipLocalM.Num(), GetTotalActiveFuelKg(), CurrentStage,
		IsOnRails() ? 1 : 0, IsManualControlOverride() ? 1 : 0,
		bLandedSleep ? 1 : 0, 0,
		ManualRelVelMps.Size(), AccelLocal.X, AccelLocal.Y, AccelLocal.Z, GravityMps2);
}
void AVessel::DumpShadowSectionLoads(const TCHAR* Context) const
{
	if (!VesselDefinition || StepForceRecords.IsEmpty())
	{
		return;
	}
	const int32 Num = VesselDefinition->Parts.Num();
	if (Num <= 0 || !StructureGraph.IsValid())
	{
		return;
	}

	// Inputs for the new aggregation: per-part mass and centre, the forces the step
	// actually applied plus weight, the tree from the structure graph.
	TArray<double> MassKg;
	GetPartMassKg(MassKg);
	if (MassKg.Num() != Num) { return; }

	const FVector GravityLocal = StepGravityLocal;
	TArray<FVector> Center;
	TArray<FVector> External;
	TArray<FVector> ExternalTorque;
	TArray<int32> Parent;
	TArray<FVector> Joint;
	TArray<FVector> Axis;
	TArray<FVector> Accel;
	Center.SetNum(Num);
	External.SetNum(Num);
	ExternalTorque.SetNum(Num);
	Parent.SetNum(Num);
	Joint.SetNum(Num);
	Axis.SetNum(Num);
	Accel.SetNum(Num);
	for (int32 I = 0; I < Num; ++I)
	{
		const auto& Mount = VesselDefinition->Parts[I];
		Center[I] = Mount.RelTransform.GetLocation() * 0.01;
		if (Mount.Part) { Center[I] += Mount.RelTransform.GetRotation().RotateVector(Mount.Part->Physics.CenterOfMassM); }
		if (Mount.Stage < CurrentStage) { MassKg[I] = 0.0; }
		External[I] = FVector::ZeroVector;
		ExternalTorque[I] = FVector::ZeroVector;
		Parent[I] = StructureGraph.ParentOf.IsValidIndex(I) ? StructureGraph.ParentOf[I] : INDEX_NONE;
		Joint[I] = Center[I];
		Axis[I] = FVector::UpVector;
		const FVector Arm = Center[I] - StepOriginLocal;
		Accel[I] = StepAccelerationLocal + FVector::CrossProduct(StepAlphaLocal, Arm)
			+ FVector::CrossProduct(StepOmegaLocal, FVector::CrossProduct(StepOmegaLocal, Arm));
	}
	for (const CosmStructure::FCosmPartForceRecord& Record : StepForceRecords)
	{
		if (!External.IsValidIndex(Record.PartIndex)) { continue; }
		External[Record.PartIndex] += Record.ForceLocalN;
		ExternalTorque[Record.PartIndex] += Record.TorqueLocalNm
			+ FVector::CrossProduct(Record.PointLocalM - Center[Record.PartIndex], Record.ForceLocalN);
	}
	for (int32 I = 0; I < Num; ++I)
	{
		External[I] += GravityLocal * MassKg[I];
		const auto& Instance = VesselDefinition->Parts[I];
		if (Instance.Part && Instance.Stage >= CurrentStage)
		{
			const auto& Physics = Instance.Part->Physics;
			const double FuelMass = FMath::Max(0.0, MassKg[I] - Physics.DryMassKg);
			const auto Tensor = FCosmInertiaTensor::FromDiagonal(Physics.GetInertiaDiagKgM2()
				+ Physics.GetInertiaPerKgM2() * FuelMass).RotatedBy(Instance.RelTransform.GetRotation());
			ExternalTorque[I] -= Tensor.Multiply(StepAlphaLocal)
				+ FVector::CrossProduct(StepOmegaLocal, Tensor.Multiply(StepOmegaLocal));
		}
		if (Parent[I] >= 0 && Parent[I] < Num)
		{
			Axis[I] = (Center[Parent[I]] - Center[I]).GetSafeNormal();
			if (Axis[I].IsNearlyZero()) { Axis[I] = FVector::UpVector; }
			Joint[I] = 0.5 * (Center[I] + Center[Parent[I]]);
		}
	}

	CosmStructure::FCosmSectionLoadInput Input;
	Input.MassKg = MassKg;
	Input.CenterLocalM = Center;
	Input.ExternalForceN = External;
	Input.ExternalTorqueNm = ExternalTorque;
	Input.ParentIndex = Parent;
	Input.JointPointLocalM = Joint;
	Input.JointAxisLocal = Axis;
	Input.AccelerationMps2 = Accel;
	TArray<CosmStructure::FCosmSectionLoad> NewLoads;
	CosmStructure::ComputeSectionLoads(Input, NewLoads);

	// The old model, unchanged, for the same joints.
	CosmStructure::FCosmLoadState LegacyState;
	LegacyState.LinearAccelLocalMps2 = FVector(
		0.0, 0.0, LastAppliedThrustN / FMath::Max(GetWetMassKg(), 1.0));
	LegacyState.AngularVelocityLocalRad = ManualAngularVelocityLocalRad;
	LegacyState.AngularAccelLocalRadPerSec2 = FVector(
		LastAttitudeTorqueLocalNm.X / FMath::Max(InertiaDiagonalLocalKgM2.X, 1.0),
		LastAttitudeTorqueLocalNm.Y / FMath::Max(InertiaDiagonalLocalKgM2.Y, 1.0),
		LastAttitudeTorqueLocalNm.Z / FMath::Max(InertiaDiagonalLocalKgM2.Z, 1.0));

	UE_LOG(LogTemp, Display,
		TEXT("CosmShadowLoads %s parts=%d records=%d joints=%d"),
		Context ? Context : TEXT("-"), Num, StepForceRecords.Num(), NewLoads.Num());
	for (const CosmStructure::FCosmSectionLoad& Load : NewLoads)
	{
		if (!VesselDefinition->Parts.IsValidIndex(Load.ChildPartIndex)) { continue; }
		const CosmStructure::FCosmJointLoad Legacy = CosmStructure::ComputeJointLoad(
			StructureGraph, VesselDefinition->Parts, MassKg, Load.ChildPartIndex, LegacyState);
		const double LegacyMagnitudeN = FMath::Sqrt(
			Legacy.AxialN * Legacy.AxialN + Legacy.ShearN * Legacy.ShearN);
		UE_LOG(LogTemp, Display,
			TEXT("CosmShadowLoads joint=%d part=%s new(axial=%.0f shear=%.0f bend=%.0f torsion=%.0f) legacy(axial=%.0f shear=%.0f) ratio=%.2f"),
			Load.ChildPartIndex,
			*VesselDefinition->Parts[Load.ChildPartIndex].Links.InstanceId.ToString(),
			Load.AxialN, Load.ShearN, Load.BendingNm, Load.TorsionNm,
			Legacy.AxialN, Legacy.ShearN,
			NewLoads.Num() > 0 && LegacyMagnitudeN > 1.0
				? FMath::Sqrt(Load.AxialN * Load.AxialN + Load.ShearN * Load.ShearN) / LegacyMagnitudeN
				: 0.0);
	}
}
void AVessel::ResolveStructuralFailure(bool bOverheated, const FVector& ImpactAccelLocalMps2)
{
	UE_LOG(LogTemp, Display,
		TEXT("CosmFractureTrigger %s overheated=%d temp=%.0f limit=%.0f shield=%.2f flux=%.0f impactAccel=%.2f speed=%.2f throttle=%.2f thrust=%.0f mass=%.1f stage=%d parts=%d"),
		*GetName(), bOverheated ? 1 : 0, HeatTempK, HullMaxTemperatureK, HeatShieldCoverage,
		HeatFluxWm2, ImpactAccelLocalMps2.Size(), ManualRelVelMps.Size(),
		Throttle, LastAppliedThrustN, GetWetMassKg(), CurrentStage,
		VesselDefinition ? VesselDefinition->Parts.Num() : 0);
	CutThrottle();
	bStructuralFailure = true;
	// A damaged docking assembly must retain its part indices until the ports release.
	// Command modules stay with the player. Do not modify a shared catalog definition.
	int32 LostIndex = INDEX_NONE;
	double LowestLimit = TNumericLimits<double>::Max();
	const bool bImpact = !ImpactAccelLocalMps2.IsNearlyZero();
	double WorstRatio = 1.0;
	// Loads the failed joint carried, for the report.
	CosmStructure::FCosmJointLoad LostLoad;
	double LostAppliedN = 0.0;
	// Shadow comparison: the new tree aggregation beside the legacy estimate, printed
	// for the failure that is about to happen. Log only - nothing below reads it.
	DumpShadowSectionLoads(TEXT("failure"));
	if (!IsDocked() && VesselDefinition && AeroParts.Num() > 1)
	{
		// Structural load is not just aero pressure: thrust through the stack and
		// the vessel's own rotation both push on the joints. Build the motion
		// state once and let every joint read it.
		CosmStructure::FCosmLoadState LoadState;
		const double MassKg = FMath::Max(GetWetMassKg(), 1.0);
		// The thrust that was actually applied this step, not the throttle as it reads
		// now: CutThrottle above has already zeroed it, so recomputing from Throttle
		// reported a load the craft never produced (and hid the failure cause).
		LoadState.LinearAccelLocalMps2 = bImpact
			? ImpactAccelLocalMps2
			: FVector(0.0, 0.0, LastAppliedThrustN / MassKg);
		LoadState.AngularVelocityLocalRad = ManualAngularVelocityLocalRad;
		LoadState.AngularAccelLocalRadPerSec2 = FVector(
			LastAttitudeTorqueLocalNm.X / FMath::Max(InertiaDiagonalLocalKgM2.X, 1.0),
			LastAttitudeTorqueLocalNm.Y / FMath::Max(InertiaDiagonalLocalKgM2.Y, 1.0),
			LastAttitudeTorqueLocalNm.Z / FMath::Max(InertiaDiagonalLocalKgM2.Z, 1.0));
		TArray<double> PartMassKg;
		GetPartMassKg(PartMassKg);
		for (int32 I = 0; I < PartMassKg.Num(); ++I)
		{
			if (VesselDefinition->Parts[I].Stage < CurrentStage) { PartMassKg[I] = 0.0; }
		}

		int32 Active = 0;
		for (int32 I = 0; I < VesselDefinition->Parts.Num(); ++I)
		{
			const auto& Mount = VesselDefinition->Parts[I];
			if (!Mount.Part || Mount.Stage < CurrentStage) { continue; }
			if (!AeroParts.IsValidIndex(Active)) { break; }
			const auto& Aero = AeroParts[Active++];
			if (Mount.Part->bIsCommand) { continue; }
			if (bImpact && (!StructureGraph.HasPart(I) || StructureGraph.ParentOf[I] == INDEX_NONE
				|| VesselDefinition->Parts[StructureGraph.ParentOf[I]].Stage < CurrentStage)) { continue; }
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
			const double AppliedN = bImpact ? JointLoad.EquivalentN : FMath::Max(LastAero.LoadN, JointLoad.EquivalentN);
			const double Ratio = AppliedN / FMath::Max(1.0, Limit);
			if (bImpact ? Ratio > WorstRatio : (Limit < LowestLimit && Limit < AppliedN))
			{
				if (bImpact)
				{
					TArray<int32> Branch;
					StructureGraph.Subtree(I, Branch);
					if (Branch.ContainsByPredicate([this](int32 Index)
					{
						const auto& Node = VesselDefinition->Parts[Index];
						return Node.Part && Node.Part->bIsCommand;
					})) { continue; }
					WorstRatio = Ratio;
				}
				LowestLimit = Limit;
				LostIndex = I;
				LostLoad = JointLoad;
				LostAppliedN = AppliedN;
			}
		}
	}

	if (bImpact && LostIndex == INDEX_NONE) { return; }
	FString Report = bImpact ? TEXT("IMPACT FRACTURE") : bOverheated ? TEXT("HULL OVERHEAT") : TEXT("JOINT OVERLOAD");
	if (!bOverheated && LostIndex != INDEX_NONE)
	{
		Report += FString::Printf(TEXT(" | %.0f N axial, %.0f N shear, %.0f Nm (applied %.0f N)"),
			LostLoad.AxialN, LostLoad.ShearN, LostLoad.MomentNm, LostAppliedN);
	}
	if (LostIndex != INDEX_NONE)
	{
		const auto Lost = VesselDefinition->Parts[LostIndex];
		if (!bOverheated && StructureGraph.Joints.ContainsByPredicate(
			[](const CosmStructure::FCosmJoint& Joint) { return Joint.bBrace; }))
		{
			auto* Supported = NewObject<UVesselDefinition>(this);
			Supported->Parts = VesselDefinition->Parts;
			if (CosmStructure::RerouteAfterCut(*Supported, LostIndex, CurrentStage))
			{
				VesselDefinition = Supported;
				StructureGraph = CosmStructure::BuildGraph(*Supported, 5.0, CurrentStage);
				UE_LOG(LogTemp, Display, TEXT("CosmFracture: mount failed, branch retained by brace"));
				return;
			}
		}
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
		LostIndices.RemoveAll([this](int32 Index) { return VesselDefinition->Parts[Index].Stage < CurrentStage; });
		if (Orbit.GetBodyInfoAtTime(ManualBody, LastStateUniverseTimeSec, Frame))
		{
			double LostMassKg = 0.0;
			TArray<int32> Spawned;
			TArray<ACosmDebris*> Fragments;
			// Conservation audit: what the hull had before the cut against the survivor
			// plus every fragment it threw off.
			CosmStructure::FCosmMomentumSum MassBefore;
			// Audit in a translating, non-rotating frame centred on the original
			// wet COM. Orbital speed must not dilute the error denominator.
			const FQuat Attitude = GetActorQuat();
			const FVector OriginalCenter = CenterOfMassLocalM;
			const FVector ReferenceV = Frame.UniVelMps + ManualRelVelMps;
			const FVector Spin = ManualAngularVelocityLocalRad;
			const FVector AngularBefore = InertiaTensorLocalKgM2.Multiply(Spin);
			FVector AngularAfter = FVector::ZeroVector;
			double MomentumScale = 0.0;
			MassBefore.AddPiece(GetWetMassKg(), FVector::ZeroVector);
			CosmStructure::FCosmMomentumSum MassAfter;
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
				FTransform Visual = Instance.RelTransform;
				Visual.AddToTranslation(Visual.GetRotation().RotateVector(Instance.Part->GetVisualPivotCm()));
				const FTransform Transform = Visual * GetActorTransform();
				FActorSpawnParameters Params;
				Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
				ACosmDebris* Debris = GetWorld()->SpawnActor<ACosmDebris>(
					ACosmDebris::StaticClass(), Transform, Params);
				if (!Debris)
				{
					continue;
				}
				Fragments.Add(Debris);
				const FQuat Mount = Instance.RelTransform.GetRotation();
				const auto& Physics = Instance.Part->Physics;
				const FVector PartCenter = Instance.RelTransform.GetLocation() * 0.01 + Mount.RotateVector(Physics.CenterOfMassM);
				const FVector Arm = PartCenter - OriginalCenter;
				const double Fuel = GetStageFillFraction(Instance.Stage) * Instance.Part->Tank.CapacityKg;
				const double PartMassKg = Physics.DryMassKg + Fuel;
				const FVector PartV = ReferenceV + Attitude.RotateVector(FVector::CrossProduct(Spin, Arm));
				Debris->InitDebris(ManualBody, Transform, UniPosM + Attitude.RotateVector(PartCenter),
					PartV, Mesh, Instance.Part->Visual.Material.LoadSynchronous(), Transform.GetScale3D(), PartMassKg);
				Debris->SetSpinRad(Attitude.RotateVector(Spin));
				LostMassKg += Debris->GetMassKg();
				const FVector ActualV = Attitude.UnrotateVector(Debris->GetUniverseVelMps() - ReferenceV);
				MassAfter.AddPiece(Debris->GetMassKg(), ActualV);
				MomentumScale += Debris->GetMassKg() * ActualV.Size();
				const auto Tensor = FCosmInertiaTensor::FromDiagonal(Physics.GetInertiaDiagKgM2()
					+ Physics.GetInertiaPerKgM2() * Fuel).RotatedBy(Mount);
				AngularAfter += Tensor.Multiply(Attitude.UnrotateVector(Debris->GetSpinRad()))
					+ FVector::CrossProduct(Arm, Debris->GetMassKg() * ActualV);
				Spawned.Add(Index);
			}
			// A partial detach would leave children connected through a missing parent.
			if (Spawned.Num() != LostIndices.Num())
			{
				for (ACosmDebris* Fragment : Fragments) { Fragment->Destroy(); }
				return;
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
				CosmStructure::PruneLinks(*Survivor);
				VesselDefinition = Survivor;
				// ApplyStats retains the pre-fracture fuel fraction of each stage.
				BuildModularAssembly();
				const FVector SurvivorArm = CenterOfMassLocalM - OriginalCenter;
				const FVector DeltaV = FVector::CrossProduct(Spin, SurvivorArm);
				ManualRelVelMps += Attitude.RotateVector(DeltaV);
				UniVelMps = ManualRelVelMps;
				MassAfter.AddPiece(GetWetMassKg(), DeltaV);
				MomentumScale += GetWetMassKg() * DeltaV.Size();
				AngularAfter += InertiaTensorLocalKgM2.Multiply(ManualAngularVelocityLocalRad)
					+ FVector::CrossProduct(SurvivorArm, GetWetMassKg() * DeltaV);
				const double MassError = FMath::Abs(MassBefore.MassKg - MassAfter.MassKg) / FMath::Max(1.0, MassBefore.MassKg);
				const double LinearError = MassAfter.MomentumKgmps.Size() / FMath::Max(1.0, MomentumScale);
				const double AngularError = (AngularBefore - AngularAfter).Size() / FMath::Max(1.0, AngularBefore.Size());
				LastSplitError = FMath::Max3(MassError, LinearError, AngularError);
				UE_LOG(LogTemp, Display, TEXT("CosmFractureConservation before=%.3f kg after=%.3f kg massErr=%.9g momentumErr=%.9g angularErr=%.9g ok=%d"),
					MassBefore.MassKg, MassAfter.MassKg, MassError, LinearError, AngularError,
					LastSplitError.GetValue() <= 1.e-8 ? 1 : 0);
				DumpSurvivorState(TEXT("post-fracture"));
				SurvivorTraceUntilSec = (GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0) + 20.0;
				SurvivorTraceNextSec = (GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0) + 1.0;
				Report += FString::Printf(TEXT(" | Lost %s and %d attached part(s), %.1f kg"),
					*Lost.Part->PartId.ToString(), FMath::Max(Spawned.Num() - 1, 0), LostMassKg);
			}
		}
	}
	if (bImpact) { UE_LOG(LogTemp, Display, TEXT("CosmFracture: %s %s"), *GetName(), *Report); }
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
	if (!VesselDefinition || IsDocked() || !CanOperateAfterDamage()) { return false; }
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
	CosmStructure::PruneLinks(*Survivor);
	VesselDefinition = Survivor;
	BuildModularAssembly();
	if (GEngine && IsPlayerControlled())
	{
		GEngine->AddOnScreenDebugMessage(-1, 4.0f, FColor::Cyan,
			FString::Printf(TEXT("FAIRING JETTISONED  %d shroud(s) released"), Spawned.Num()));
	}
	return true;
}
