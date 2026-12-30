#include "CosmOrbitSubsystem.h"
#include "Performance/CosmLive.h"

#include "CosmArchTrace.h"
#include "Performance/CosmPerf.h"

#include "CosmBodyFrame.h"
#include "CosmBodyRotation.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmTimeSubsystem.h"

namespace
{
	/**
	 * 0 = elements are inertial; 1 = they are authored in the parent's equator
	 * frame. The equator frame is the body's constant axial tilt, not its spin
	 * phase: orbits stay inertial and the surface's own motion is handled by the
	 * corotation switches.
	 */
	static TAutoConsoleVariable<int32> CVarEquatorFrame(
		TEXT("cosm.EquatorFrame"), 0,
		TEXT("Author parent-relative elements in the parent equator plane (constant axial tilt, no spin phase)."),
		ECVF_Default);

	struct FOrbitPerfMetrics
	{
		CosmPerf::FCosmPerfMetricHandle BodyCount = CosmPerf::RegisterMetric(
			TEXT("cosm.orbital.body_count"),
			ECosmPerfMetricType::Gauge, TEXT("count"), TEXT("Orbital"));
		CosmPerf::FCosmPerfMetricHandle RegisterCount = CosmPerf::RegisterMetric(
			TEXT("cosm.orbital.register_body_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Orbital"));
		CosmPerf::FCosmPerfMetricHandle EphemerisUpdateCount = CosmPerf::RegisterMetric(
			TEXT("cosm.orbital.ephemeris_update_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Orbital"));
		CosmPerf::FCosmPerfMetricHandle EphemerisUpdateMs = CosmPerf::RegisterMetric(
			TEXT("cosm.orbital.ephemeris_update_ms"),
			ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Orbital"));
		CosmPerf::FCosmPerfMetricHandle ResolveAllMs = CosmPerf::RegisterMetric(
			TEXT("cosm.orbital.resolve_all_ms"),
			ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Orbital"));
		CosmPerf::FCosmPerfMetricHandle SoiQueryCount = CosmPerf::RegisterMetric(
			TEXT("cosm.orbital.soi_query_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Orbital"));
		CosmPerf::FCosmPerfMetricHandle SoiQueryMs = CosmPerf::RegisterMetric(
			TEXT("cosm.orbital.soi_query_ms"),
			ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Orbital"));
		CosmPerf::FCosmPerfMetricHandle EphemerisQueryCount = CosmPerf::RegisterMetric(
			TEXT("cosm.orbital.ephemeris_query_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Orbital"));
		CosmPerf::FCosmPerfMetricHandle UpdatePositionsCount = CosmPerf::RegisterMetric(
			TEXT("cosm.orbital.update_positions_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Orbital"));
		CosmPerf::FCosmPerfMetricHandle UpdatePositionsMs = CosmPerf::RegisterMetric(
			TEXT("cosm.orbital.update_positions_ms"),
			ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Orbital"));
	};

	FOrbitPerfMetrics& GetOrbitPerfMetrics()
	{
		static FOrbitPerfMetrics Metrics;
		return Metrics;
	}
}

void UCosmOrbitSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Bodies.Empty();
	RootHandle = FCosmBodyHandle();
	NextHandleId = 1;
	UCosmTimeSubsystem* Time = Collection.InitializeDependency<UCosmTimeSubsystem>();
	Time->OnStepAdvanced().AddUObject(this, &UCosmOrbitSubsystem::AdvanceEphemeris);
	Collection.InitializeDependency<UCosmOriginSubsystem>()->SetOrbitDriven(true);
}

void UCosmOrbitSubsystem::Deinitialize()
{
	if (UCosmTimeSubsystem* Time = GetWorld()->GetSubsystem<UCosmTimeSubsystem>())
	{
		Time->OnStepAdvanced().RemoveAll(this);
	}
	EphemerisUpdated.Clear();
	Bodies.Empty();
	Super::Deinitialize();
}

const UCosmOrbitSubsystem::FCosmBodyRecord* UCosmOrbitSubsystem::FindRecord(const FCosmBodyHandle& Handle) const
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
	if (!Rec.Info.ParentHandle.IsValid())
	{
		// Root (star) sits at the universe origin, motionless.
		OutPosM = FVector::ZeroVector;
		OutVelMps = FVector::ZeroVector;
		return;
	}

	const FCosmBodyRecord* Parent = FindRecord(Rec.Info.ParentHandle);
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
	if (!CosmKepler::SolveState(Rec.Elements, Parent->Info.GM, UniverseTimeSec, State))
	{
		OutPosM = ParentPosM;
		OutVelMps = ParentVelMps;
		return;
	}
	if (CVarEquatorFrame.GetValueOnGameThread() != 0)
	{
		// The equator frame is a *constant* tilt of the reference plane: elements
		// are measured from the body's equatorial plane, not from its current
		// spin phase. Orbits therefore stay inertial, and neither a daily phase
		// nor a surface velocity leaks into the state. The body's spin only
		// matters at the surface (sites, air, landing), where the corotation
		// switch owns it.
		const FQuat Tilt = FCosmBodyRotation::Tilt(Parent->Info.AxialTiltDeg);
		if (!Tilt.Equals(FQuat::Identity))
		{
			const FVector RotatedPosM = Tilt.RotateVector(State.PosM);
			OutPosM = ParentPosM + RotatedPosM;
			OutVelMps = ParentVelMps + Tilt.RotateVector(State.VelMps);
			return;
		}
	}
	OutPosM = ParentPosM + State.PosM;
	OutVelMps = ParentVelMps + State.VelMps;
}

void UCosmOrbitSubsystem::ResolveAllPositions(double UniverseTimeSec)
{
	FCosmPerfDurationScope PerfScope(GetOrbitPerfMetrics().ResolveAllMs);
	if (CosmPerf::IsCapturing())
	{
		CosmPerf::SetGauge(GetOrbitPerfMetrics().BodyCount, Bodies.Num());
	}
	for (TPair<int32, FCosmBodyRecord>& Pair : Bodies)
	{
		FCosmBodyInfo& Info = Pair.Value.Info;
		ResolveBodyState(Pair.Value, UniverseTimeSec, Info.UniPosM, Info.UniVelMps);
		Info.UniverseTimeSec = UniverseTimeSec;
	}
}

void UCosmOrbitSubsystem::FeedFrameAnchor(double EndUniverseTimeSec)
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

	// Use the authoritative focus position at the resolved epoch when available;
	// the actor transform still holds the previous frame's (high-warp stale) pose.
	FVector FocusUniM;
	if (!Origin->GetFocusActor() || !Origin->ResolveFocusUniverseAt(EndUniverseTimeSec, FocusUniM))
	{
		return;
	}
	const FCosmBodyHandle Soi = FindSOIBody(FocusUniM);
	FCosmBodyInfo SoiInfo;
	if (Soi.IsValid() && GetBodyInfo(Soi, SoiInfo))
	{
		// Feed the body's spin so frame drag can hold a body-fixed offset. The
		// lever arm covers the surface, atmosphere and a small margin; outside it
		// (high orbits, SOI boundary, stars) the origin falls back to translation.
		const FQuat BodyQuat = ACosmPlanetActor::IsRotationEnabled()
			? FCosmBodyRotation::Evaluate(SoiInfo.RotationPeriodSec, SoiInfo.AxialTiltDeg,
				SoiInfo.UniverseTimeSec)
			: FQuat::Identity;
		const double LeverCapM = SoiInfo.bHasSurface
			? SoiInfo.SurfaceRadiusM + FMath::Max(SoiInfo.AtmosphereTopM, 50000.0) + 25000.0
			: 0.0;
		Origin->SetFrameBody(Soi, SoiInfo.UniPosM, BodyQuat, LeverCapM);
	}
}

void UCosmOrbitSubsystem::AdvanceEphemeris(const FCosmSimulationStep& Step)
{
	COSM_LIVE(Orbit);
	FCosmPerfDurationScope PerfScope(GetOrbitPerfMetrics().EphemerisUpdateMs);
	if (CosmPerf::IsCapturing())
	{
		CosmPerf::AddCounter(GetOrbitPerfMetrics().EphemerisUpdateCount);
	}
	ResolveAllPositions(Step.EndUniverseTimeSec);
	FeedFrameAnchor(Step.EndUniverseTimeSec);
	if (UCosmOriginSubsystem* Origin = GetWorld()->GetSubsystem<UCosmOriginSubsystem>())
	{
		Origin->TickAfterOrbit(Step.RealDeltaTimeSec, Step.EndUniverseTimeSec);
	}
	// Scene subscribers map terrain and its collision into the finalized world frame.
	EphemerisUpdated.Broadcast();
}

FCosmBodyHandle UCosmOrbitSubsystem::RegisterBody(const FCosmBodySpec& Spec)
{
	COSM_ARCH_SCOPE_CAT(TEXT("RegisterBody"), TEXT("Orbit"));
	if (CosmPerf::IsCapturing())
	{
		CosmPerf::AddCounter(GetOrbitPerfMetrics().RegisterCount);
	}
	FCosmBodyRecord Record;
	Record.Elements = Spec.Elements;
	FCosmBodyInfo& Info = Record.Info;
	Info.Name = Spec.BodyName;
	Info.ParentHandle = Spec.Parent;
	Info.GM = Spec.GM;
	Info.bHasSurface = Spec.bHasSurface;
	Info.SurfaceRadiusM = Spec.SurfaceRadiusM;
	Info.VisualRadiusM = Spec.VisualRadiusM;
	Info.MapColor = Spec.MapColor;
	Info.AtmosphereTopM = Spec.AtmosphereTopM;
	Info.AtmosphereDensityKgM3 = Spec.AtmosphereDensityKgM3;
	Info.SeaTemperatureK = Spec.SeaTemperatureK;
	Info.SeaLevelM = Spec.SeaLevelM;
	Info.AtmosphereScaleHeightM = FMath::Max(Spec.AtmosphereScaleHeightM, 1.0);
	Info.MaxSettledGroundWarpRate = Spec.MaxSettledGroundWarpRate;
	Info.MaxAtmosphereWarpRate = Spec.MaxAtmosphereWarpRate;
	Info.MaxSpaceWarpRate = Spec.MaxSpaceWarpRate;
	Info.SafeWarpAltitudeM = Spec.SafeWarpAltitudeM;
	Info.RotationPeriodSec = Spec.RotationPeriodSec;
	Info.AxialTiltDeg = Spec.AxialTiltDeg;
	if (Info.bHasSurface && Info.SafeWarpAltitudeM <= 0.0)
	{
		Info.SafeWarpAltitudeM = Info.AtmosphereTopM > 0.0 ? Info.AtmosphereTopM + 10000.0 : 50000.0;
	}

	// Explicit values take precedence over the patched-conic default.
	if (Spec.SOIRadiusOverrideM > 0.0)
	{
		Info.SOIRadiusM = Spec.SOIRadiusOverrideM;
	}
	else if (!Spec.Parent.IsValid())
	{
		Info.SOIRadiusM = 1.0e13;
	}
	else if (Spec.bHasSurface)
	{
		const FCosmBodyRecord* Parent = FindRecord(Spec.Parent);
		Info.SOIRadiusM = Parent && Parent->Info.GM > 0.0 && Info.GM > 0.0 && Spec.Elements.SemiMajorAxisM > 0.0
			? Spec.Elements.SemiMajorAxisM * FMath::Pow(Info.GM / Parent->Info.GM, 0.4)
			: Info.SurfaceRadiusM * 50.0;
	}

	FCosmBodyHandle Handle;
	Handle.Handle = NextHandleId++;
	Info.Handle = Handle;
	if (!Spec.Parent.IsValid())
	{
		RootHandle = Handle;
	}

	// World setup can query a newly registered body before the first tick.
	const UCosmTimeSubsystem* Time = GetWorld() ? GetWorld()->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	Info.UniverseTimeSec = Time ? Time->GetUniverseTime() : 0.0;
	ResolveBodyState(Record, Info.UniverseTimeSec, Info.UniPosM, Info.UniVelMps);
	Bodies.Add(Handle.Handle, MoveTemp(Record));
	if (CosmPerf::IsCapturing())
	{
		CosmPerf::SetGauge(GetOrbitPerfMetrics().BodyCount, Bodies.Num());
	}
	return Handle;
}

void UCosmOrbitSubsystem::ClearAllBodies()
{
	Bodies.Empty();
	RootHandle = FCosmBodyHandle();
	NextHandleId = 1;
	if (CosmPerf::IsCapturing())
	{
		CosmPerf::SetGauge(GetOrbitPerfMetrics().BodyCount, 0.0);
	}
}

bool UCosmOrbitSubsystem::GetBodyPosition(const FCosmBodyHandle& Handle, FVector& OutUniM) const
{
	if (const FCosmBodyRecord* R = FindRecord(Handle))
	{
		OutUniM = R->Info.UniPosM;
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

	OutInfo = R->Info;
	return true;
}

static TAutoConsoleVariable<int32> CVarSolarEphemerisCache(
	TEXT("cosm.SolarEphemerisCache"), 1,
	TEXT("Frame-local ephemeris cache shared by the fleet solar settlement."),
	ECVF_Default);

static FCosmEphemerisKey MakeEphemerisKey(const FCosmBodyHandle& Handle, double UniverseTimeSec)
{
	FCosmEphemerisKey Key;
	Key.BodyId = Handle.Handle;
	// Exact time bits: a coarse bucket would reuse another instant's ephemeris
	// and can flip a sample inside the penumbra.
	FMemory::Memcpy(&Key.TimeBits, &UniverseTimeSec, sizeof(Key.TimeBits));
	return Key;
}

void UCosmOrbitSubsystem::BeginEphemerisCache()
{
	EphemerisCache.Reset();
	bEphemerisCacheActive = true;
}

void UCosmOrbitSubsystem::EndEphemerisCache()
{
	bEphemerisCacheActive = false;
	EphemerisCache.Reset();
}

bool UCosmOrbitSubsystem::GetBodyInfoAtTime(
	const FCosmBodyHandle& Handle, double UniverseTimeSec, FCosmBodyInfo& OutInfo) const
{
	if (CosmPerf::IsCapturing())
	{
		CosmPerf::AddCounter(GetOrbitPerfMetrics().EphemerisQueryCount);
	}
	++EphemerisQueries;

	const bool bUseCache = bEphemerisCacheActive
		&& CVarSolarEphemerisCache.GetValueOnGameThread() != 0;
	if (bUseCache)
	{
		const FCosmEphemerisKey Key = MakeEphemerisKey(Handle, UniverseTimeSec);
		if (const FCosmBodyInfo* Cached = EphemerisCache.Find(Key))
		{
			++EphemerisCacheHits;
			OutInfo = *Cached;
			return true;
		}
	}

	const FCosmBodyRecord* Record = FindRecord(Handle);
	if (!Record)
	{
		return false;
	}
	OutInfo = Record->Info;
	if (OutInfo.UniverseTimeSec != UniverseTimeSec)
	{
		ResolveBodyState(*Record, UniverseTimeSec, OutInfo.UniPosM, OutInfo.UniVelMps);
		OutInfo.UniverseTimeSec = UniverseTimeSec;
	}
	if (bUseCache)
	{
		EphemerisCache.Add(MakeEphemerisKey(Handle, UniverseTimeSec), OutInfo);
	}
	return true;
}

void UCosmOrbitSubsystem::GetAllBodies(TArray<FCosmBodyInfo>& OutInfos) const
{
	OutInfos.Reset();
	OutInfos.Reserve(Bodies.Num());
	for (const auto& Pair : Bodies)
	{
		OutInfos.Add(Pair.Value.Info);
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
		if (Pair.Value.Info.Name == BodyName)
		{
			Pair.Value.Elements = Elements;
			return true;
		}
	}
	return false;
}

FCosmBodyHandle UCosmOrbitSubsystem::FindSOIBody(const FVector& UniPosM) const
{
	return FindSOIBodyInternal(UniPosM, {});
}

FCosmBodyHandle UCosmOrbitSubsystem::FindSOIBodyAtTime(const FVector& UniPosM, double UniverseTimeSec) const
{
	return FindSOIBodyInternal(UniPosM, UniverseTimeSec);
}

FCosmBodyHandle UCosmOrbitSubsystem::FindSOIBodyInternal(
	const FVector& UniPosM, TOptional<double> UniverseTimeSec) const
{
	COSM_ARCH_SCOPE_CAT(TEXT("FindSOIBody"), TEXT("Orbit"));
	FCosmPerfDurationScope PerfScope(GetOrbitPerfMetrics().SoiQueryMs);
	if (CosmPerf::IsCapturing())
	{
		CosmPerf::AddCounter(GetOrbitPerfMetrics().SoiQueryCount);
	}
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
			const FCosmBodyRecord& Record = Pair.Value;
			const FCosmBodyInfo& Info = Record.Info;
			if (Info.ParentHandle != Current || Info.SOIRadiusM <= 0.0 || Info.SOIRadiusM >= BestSOI)
			{
				continue;
			}
			const FVector Centre = UniverseTimeSec.IsSet() && UniverseTimeSec.GetValue() != Info.UniverseTimeSec
				? ResolveBodyUniM(Record, UniverseTimeSec.GetValue()) : Info.UniPosM;
			if (FVector::DistSquared(UniPosM, Centre) < FMath::Square(Info.SOIRadiusM))
			{
				BestSOI = Info.SOIRadiusM;
				Next = Info.Handle;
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
	if (!R || R->Info.GM <= 0.0)
	{
		return FVector::ZeroVector;
	}

	const FVector ToBody = R->Info.UniPosM - UniPosM;
	const double D2 = ToBody.SquaredLength();
	if (D2 < 1.0)
	{
		return FVector::ZeroVector;
	}

	const double D = FMath::Sqrt(D2);
	return ToBody * (R->Info.GM / (D2 * D));
}

void UCosmOrbitSubsystem::UpdatePositionsNow()
{
	COSM_ARCH_SCOPE_CAT(TEXT("UpdatePositionsNow"), TEXT("Orbit"));
	FCosmPerfDurationScope PerfScope(GetOrbitPerfMetrics().UpdatePositionsMs);
	if (CosmPerf::IsCapturing())
	{
		CosmPerf::AddCounter(GetOrbitPerfMetrics().UpdatePositionsCount);
	}
	UWorld* World = GetWorld();
	UCosmTimeSubsystem* Time = World ? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	ResolveAllPositions(Time ? Time->GetUniverseTime() : 0.0);
	EphemerisUpdated.Broadcast();
}
