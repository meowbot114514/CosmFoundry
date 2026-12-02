#include "CosmOrbitSubsystem.h"

#include "CosmArchTrace.h"

#include "CosmOriginSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmTimeSubsystem.h"
#include "Stats/Stats.h"

void UCosmOrbitSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Bodies.Empty();
	RootHandle = FCosmBodyHandle();
	NextHandleId = 1;
}

void UCosmOrbitSubsystem::Deinitialize()
{
	Bodies.Empty();
	Super::Deinitialize();
}

const FCosmBodyRecord* UCosmOrbitSubsystem::FindRecord(const FCosmBodyHandle& Handle) const
{
	return Handle.IsValid() ? Bodies.Find(Handle.Handle) : nullptr;
}

FVector UCosmOrbitSubsystem::ResolveBodyUniM(const FCosmBodyRecord& Rec, double UniverseTimeSec) const
{
	FVector Pos;
	FVector Vel;
	ResolveBodyState(Rec, UniverseTimeSec, Pos, Vel);
	return Pos;
}

void UCosmOrbitSubsystem::ResolveBodyState(
	const FCosmBodyRecord& Rec,
	double UniverseTimeSec,
	FVector& OutPosM,
	FVector& OutVelMps) const
{
	if (!Rec.Parent.IsValid())
	{
		// Root (star) sits at the universe origin, motionless.
		OutPosM = FVector::ZeroVector;
		OutVelMps = FVector::ZeroVector;
		return;
	}

	const FCosmBodyRecord* Parent = FindRecord(Rec.Parent);
	if (!Parent)
	{
		OutPosM = FVector::ZeroVector;
		OutVelMps = FVector::ZeroVector;
		return;
	}

	FVector ParentPosM;
	FVector ParentVelMps;
	ResolveBodyState(*Parent, UniverseTimeSec, ParentPosM, ParentVelMps);

	CosmKepler::FOrbitalState State;
	if (!CosmKepler::SolveState(Rec.Elements, Parent->GM, UniverseTimeSec, State))
	{
		OutPosM = ParentPosM;
		OutVelMps = ParentVelMps;
		return;
	}
	OutPosM = ParentPosM + State.PosM;
	OutVelMps = ParentVelMps + State.VelMps;
}

void UCosmOrbitSubsystem::ResolveAllPositions(double UniverseTimeSec)
{
	for (TPair<int32, FCosmBodyRecord>& Pair : Bodies)
	{
		ResolveBodyState(
			Pair.Value, UniverseTimeSec,
			Pair.Value.CachedUniM, Pair.Value.CachedUniVelMps);
	}
}

void UCosmOrbitSubsystem::PushToActors()
{
	for (TPair<int32, FCosmBodyRecord>& Pair : Bodies)
	{
		FCosmBodyRecord& R = Pair.Value;
		if (ACosmPlanetActor* Planet = Cast<ACosmPlanetActor>(R.Actor.Get()))
		{
			Planet->SetUniversePosMeters(R.CachedUniM);
		}
	}
}

void UCosmOrbitSubsystem::FeedFrameAnchor()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
	if (!Origin)
	{
		return;
	}

	const AActor* Focus = Origin->GetFocusActor();
	if (!Focus)
	{
		return;
	}

	const FVector FocusUniM = Origin->ToUniverseM(Focus->GetActorLocation());
	const FCosmBodyHandle Soi = FindSOIBody(FocusUniM);
	FVector SoiUniM;
	if (Soi.IsValid() && GetBodyPosition(Soi, SoiUniM))
	{
		Origin->SetFrameBody(Soi, SoiUniM);
	}
}

void UCosmOrbitSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	UWorld* World = GetWorld();
	UCosmTimeSubsystem* Time = World ? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	if (!Time)
	{
		return;
	}

	ResolveAllPositions(Time->GetUniverseTime());
	PushToActors();
	FeedFrameAnchor();

	// Drive the floating origin explicitly, after this frame's planet
	// positions have been pushed and the frame anchor has been fed. Letting
	// the origin's own world-subsystem tick run in registration order (Core
	// before Orbital) made it drag by the previous frame's body motion while
	// the planet actors used the current motion; the residual (the change in
	// orbital velocity per frame) moved the terrain relative to the vessel.
	if (UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>())
	{
		Origin->SetOrbitDriven(true);
		Origin->TickAfterOrbit(DeltaTime);
	}
}

TStatId UCosmOrbitSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCosmOrbitSubsystem, STATGROUP_Tickables);
}

FCosmBodyHandle UCosmOrbitSubsystem::RegisterBody(const FCosmBodySpec& Spec)
{
	COSM_ARCH_SCOPE_CAT(TEXT("RegisterBody"), TEXT("Orbit"));
	FCosmBodyRecord R;
	R.Name = Spec.BodyName;
	R.Parent = Spec.Parent;
	R.Elements = Spec.Elements;
	R.PlanetDef = Spec.PlanetDefinition;
	R.Actor = Spec.PlanetActor;

	if (Spec.GMOverride > 0.0)
	{
		R.GM = Spec.GMOverride;
	}
	else if (Spec.PlanetDefinition)
	{
		R.GM = Spec.PlanetDefinition->GetGM();
	}
	R.SurfaceRadiusM = Spec.PlanetDefinition ? Spec.PlanetDefinition->RadiusMeters : 0.0;
	R.VisualRadiusM = Spec.VisualRadiusM;
	R.MapColor = Spec.MapColor;

	// SOI radius: override > KSP-style a*(mu/muParent)^0.4 > radius fallback.
	if (Spec.SOIRadiusOverrideM > 0.0)
	{
		R.SOIRadiusM = Spec.SOIRadiusOverrideM;
	}
	else if (!Spec.Parent.IsValid())
	{
		R.SOIRadiusM = 1.0e13;
	}
	else if (Spec.PlanetDefinition)
	{
		const FCosmBodyRecord* Parent = FindRecord(Spec.Parent);
		if (Parent && Parent->GM > 0.0 && R.GM > 0.0 && Spec.Elements.SemiMajorAxisM > 0.0)
		{
			R.SOIRadiusM = Spec.Elements.SemiMajorAxisM * FMath::Pow(R.GM / Parent->GM, 0.4);
		}
		else
		{
			R.SOIRadiusM = R.SurfaceRadiusM * 50.0;
		}
	}

	FCosmBodyHandle H;
	H.Handle = NextHandleId++;
	R.Handle = H;
	Bodies.Add(H.Handle, R);

	if (!Spec.Parent.IsValid())
	{
		RootHandle = H;
	}

	// Resolve immediately so world setup can read the position.
	UCosmTimeSubsystem* Time = GetWorld() ? GetWorld()->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	FCosmBodyRecord& Stored = Bodies[H.Handle];
	FVector StoredVel;
	ResolveBodyState(Stored, Time ? Time->GetUniverseTime() : 0.0, Stored.CachedUniM, StoredVel);
	Stored.CachedUniVelMps = StoredVel;
	return H;
}

void UCosmOrbitSubsystem::ClearAllBodies()
{
	Bodies.Empty();
	RootHandle = FCosmBodyHandle();
	NextHandleId = 1;
}

bool UCosmOrbitSubsystem::GetBodyPosition(const FCosmBodyHandle& Handle, FVector& OutUniM) const
{
	if (const FCosmBodyRecord* R = FindRecord(Handle))
	{
		OutUniM = R->CachedUniM;
		return true;
	}
	return false;
}

bool UCosmOrbitSubsystem::GetBodyInfo(const FCosmBodyHandle& Handle, FCosmBodyInfo& OutInfo) const
{
	const FCosmBodyRecord* R = FindRecord(Handle);
	if (!R)
	{
		return false;
	}

	OutInfo.Name = R->Name;
	OutInfo.Handle = R->Handle;
	OutInfo.UniPosM = R->CachedUniM;
	OutInfo.UniVelMps = R->CachedUniVelMps;
	OutInfo.GM = R->GM;
	OutInfo.SOIRadiusM = R->SOIRadiusM;
	OutInfo.SurfaceRadiusM = R->SurfaceRadiusM;
	OutInfo.bHasSurface = R->PlanetDef != nullptr;
	OutInfo.ParentHandle = R->Parent;
	OutInfo.MapColor = R->MapColor;
	OutInfo.AtmosphereTopM = R->PlanetDef ? R->PlanetDef->Atmosphere.TopAltitudeMeters : 0.0;
	OutInfo.AtmosphereDensityKgM3 = R->PlanetDef
		? R->PlanetDef->Atmosphere.SeaLevelDensity : 0.0;
	OutInfo.AtmosphereScaleHeightM = R->PlanetDef
		? FMath::Max(R->PlanetDef->Atmosphere.ScaleHeightMeters, 1.0) : 8500.0;
	if (R->PlanetDef)
	{
		OutInfo.MaxSettledGroundWarpRate =
			R->PlanetDef->MaxSettledGroundWarpRate;
		OutInfo.MaxAtmosphereWarpRate =
			R->PlanetDef->MaxAtmosphereWarpRate;
		OutInfo.MaxSpaceWarpRate = R->PlanetDef->MaxSpaceWarpRate;
		OutInfo.SafeWarpAltitudeM = R->PlanetDef->SafeWarpAltitudeM > 0.0
			? R->PlanetDef->SafeWarpAltitudeM
			: (OutInfo.AtmosphereTopM > 0.0
				? OutInfo.AtmosphereTopM + 10000.0 : 50000.0);
	}
	else
	{
		// The star/root body behaves as deep space for warp purposes.
		OutInfo.MaxSettledGroundWarpRate = 1000.0;
		OutInfo.MaxAtmosphereWarpRate = 4.0;
		OutInfo.MaxSpaceWarpRate = 100000.0;
		OutInfo.SafeWarpAltitudeM = 0.0;
	}
	OutInfo.VisualRadiusM = R->VisualRadiusM;
	return true;
}

void UCosmOrbitSubsystem::GetAllBodies(TArray<FCosmBodyInfo>& OutInfos) const
{
	OutInfos.Reset();
	OutInfos.Reserve(Bodies.Num());
	for (const TPair<int32, FCosmBodyRecord>& Pair : Bodies)
	{
		FCosmBodyInfo Info;
		if (GetBodyInfo(Pair.Value.Handle, Info))
		{
			OutInfos.Add(MoveTemp(Info));
		}
	}
}

bool UCosmOrbitSubsystem::GetBodyElements(const FCosmBodyHandle& Handle, FOrbitalElements& OutElements) const
{
	const FCosmBodyRecord* R = FindRecord(Handle);
	if (!R)
	{
		return false;
	}
	OutElements = R->Elements;
	return true;
}

bool UCosmOrbitSubsystem::SetBodyElementsByName(
	const FName& BodyName, const FOrbitalElements& Elements)
{
	if (BodyName.IsNone())
	{
		return false;
	}
	for (TPair<int32, FCosmBodyRecord>& Pair : Bodies)
	{
		if (Pair.Value.Name == BodyName)
		{
			Pair.Value.Elements = Elements;
			return true;
		}
	}
	return false;
}

AActor* UCosmOrbitSubsystem::GetBodyActor(const FCosmBodyHandle& Handle) const
{
	const FCosmBodyRecord* R = FindRecord(Handle);
	return R ? R->Actor.Get() : nullptr;
}

FCosmBodyHandle UCosmOrbitSubsystem::FindSOIBody(const FVector& UniPosM) const
{
	COSM_ARCH_SCOPE_CAT(TEXT("FindSOIBody"), TEXT("Orbit"));
	if (Bodies.IsEmpty() || !RootHandle.IsValid())
	{
		return FCosmBodyHandle();
	}

	// Descend into the smallest SOI sphere containing the point.
	FCosmBodyHandle Current = RootHandle;
	bool bDescended = true;
	while (bDescended)
	{
		bDescended = false;
		double BestSOI = TNumericLimits<double>::Max();
		FCosmBodyHandle Next;

		for (const TPair<int32, FCosmBodyRecord>& Pair : Bodies)
		{
			const FCosmBodyRecord& R = Pair.Value;
			if (!R.Parent.IsValid() || R.Parent.Handle != Current.Handle)
			{
				continue;
			}
			const double Dist = FVector::Dist(UniPosM, R.CachedUniM);
			if (R.SOIRadiusM > 0.0 && Dist < R.SOIRadiusM && R.SOIRadiusM < BestSOI)
			{
				BestSOI = R.SOIRadiusM;
				Next = R.Handle;
			}
		}

		if (Next.IsValid())
		{
			Current = Next;
			bDescended = true;
		}
	}
	return Current;
}

FVector UCosmOrbitSubsystem::CalcGravityMps2(const FVector& UniPosM) const
{
	const FCosmBodyHandle Soi = FindSOIBody(UniPosM);
	const FCosmBodyRecord* R = FindRecord(Soi);
	if (!R || R->GM <= 0.0)
	{
		return FVector::ZeroVector;
	}

	const FVector ToBody = R->CachedUniM - UniPosM;
	const double D2 = ToBody.SquaredLength();
	if (D2 < 1.0)
	{
		return FVector::ZeroVector;
	}

	const double D = FMath::Sqrt(D2);
	return ToBody * (R->GM / (D2 * D));
}

void UCosmOrbitSubsystem::UpdatePositionsNow()
{
	COSM_ARCH_SCOPE_CAT(TEXT("UpdatePositionsNow"), TEXT("Orbit"));
	UWorld* World = GetWorld();
	UCosmTimeSubsystem* Time = World ? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	ResolveAllPositions(Time ? Time->GetUniverseTime() : 0.0);
	PushToActors();
}
