#include "CosmVesselActor.h"
#include "HAL/IConsoleManager.h"
#include "CosmPlanetActor.h"
#include "EngineUtils.h"
#include "Performance/CosmLive.h"

#include "CosmArchTrace.h"
#include "CosmAttitude.h"
// Trajectory trace for comparing flight profiles between builds: one line every two
// seconds with the numbers that decide heating, loads and guidance.
static TAutoConsoleVariable<int32> CVarProfileTrace(
	TEXT("cosm.Vessel.ProfileTrace"), 0,
	TEXT("1 = log altitude, speed, dynamic pressure and thrust every two seconds of flight."),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarHeatDamage(
	TEXT("cosm.Vessel.HeatDamage"), 1,
	TEXT("1 = local overheat can break mounts and disable a hull. 0 keeps heating and ablation."),
	ECVF_Default);

#include "Camera/CameraComponent.h"
#include "Camera/CameraTypes.h"
#include "Components/BoxComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "CosmCheats.h"
#include "CosmDebris.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "CosmKepler.h"
#include "CosmRecovery.h"
#include "CosmSurfaceContact.h"
#include "CosmBodyFrame.h"
#include "CosmOriginSubsystem.h"
#include "CosmOrbitSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmosEventBus.h"
#include "CosmVesselAssembler.h"
#include "CosmVesselPartCatalog.h"
#include "CosmVesselDynamics.h"
#include "Performance/CosmPerf.h"

namespace
{
	/**
	 * Fine-tuning multiplier on strict actuator authority. Reaction wheels are
	 * already sized to the hull's inertia in RebuildActuatorCache, so the default
	 * is 1: the strict path is meant to be flown on its real hardware, with
	 * power, propellant and momentum limits all enforced.
	 */
	static TAutoConsoleVariable<int32> CVarActuatorAssist(
		TEXT("cosm.ActuatorAssist"), 1,
		TEXT("Multiplier on available actuator torque when ActuatorAuthority is strict."),
		ECVF_Default);

	/**
	 * 0 = with SAS off, releasing the attitude keys leaves angular momentum
	 * coasting; reaction wheels, RCS and engine gimbals only respond while the
	 * pilot holds an input. 1 = the former two-second release damper.
	 */
	static TAutoConsoleVariable<int32> CVarSasOffReleaseDamping(
		TEXT("cosm.SasOffDamping"), 0,
		TEXT("1 = actively damp residual spin after releasing attitude input with SAS off; 0 = coast and keep momentum."),
		ECVF_Default);

	// Strict-mode reaction wheel sizing, expressed in the hull's own inertia
	// frame. See RebuildActuatorCache for why a wheel must scale with the hull.
	constexpr double CosmWheelSizingAngularAccelRadPerSec2 = 6.0;
	constexpr double CosmWheelSizingRateRadPerSec = 1.0;

	/** 0 = a resting vessel keeps zero velocity; 1 = it rides the spinning surface. */
	static TAutoConsoleVariable<int32> CVarSurfaceCorotation(
		TEXT("cosm.SurfaceCorotation"), 1,
		TEXT("Landed vessels inherit the planet surface velocity (omega x r) when rotation is on."),
		ECVF_Default);

	/**
	 * 0 = legacy synthetic SAS assist, 1 = strict gimbal/RCS/wheel authority.
	 * Strict is the default: reaction wheels are sized to the hull in
	 * RebuildActuatorCache, so power, propellant and momentum limits are all
	 * enforced without the arcade response the legacy path fakes.
	 */
	static TAutoConsoleVariable<int32> CVarActuatorAuthority(
		TEXT("cosm.ActuatorAuthority"), 1,
		TEXT("Use gimbal/RCS/reaction-wheel authority for SAS instead of the synthetic assist."),
		ECVF_Default);

	/**
	 * Audit trail for the strict actuator path. Splits a failed slew into its
	 * three causes: no demand, no authority, or authority the vessel ignores.
	 */
	static TAutoConsoleVariable<int32> CVarActuatorTrace(
		TEXT("cosm.ActuatorTrace"), 0,
		TEXT("Log per-second torque demand, authority and achieved tilt while SAS runs."),
		ECVF_Default);

	/** 1 = fixed 120 Hz manual steps with render interpolation; 0 = legacy tail-step integration. */
	static TAutoConsoleVariable<int32> CVarRigidBodyFixedStep(
		TEXT("cosm.RigidBody.FixedStep"), 1,
		TEXT("Use the fixed 120 Hz manual step accumulator and render interpolation (S24)."),
		ECVF_Default);

	/** 1 = S25 sequential-impulse terrain contact solver; 0 = legacy spring/gear contact. */
	static TAutoConsoleVariable<int32> CVarRigidBodySolver(
		TEXT("cosm.RigidBody.Solver"), 1,
		TEXT("Use the S25 sequential-impulse contact/constraint solver for manual terrain contact."),
		ECVF_Default);

	/** Solver substeps per 1/120 s manual step (clamped 1..4). */
	static TAutoConsoleVariable<int32> CVarRigidBodySubsteps(
		TEXT("cosm.RigidBody.Substeps"), 2,
		TEXT("Solver substeps per 1/120 s manual step (1..4); default 2 (240 Hz equivalent)."),
		ECVF_Default);

	/**
	 * 1 = lower-hull support points sampled from the part collision proxies and
	 * real terrain normals; 0 = legacy single radial belly plane.
	 */
	static TAutoConsoleVariable<int32> CVarContactMultiPointHull(
		TEXT("cosm.Contact.MultiPointHull"), 1,
		TEXT("Use multipoint hull contact sampled against the terrain normal when landing without legs."),
		ECVF_Default);

	/**
	 * 1 = near-surface landing/takeoff uses a real Chaos rigid-body compound
	 * colliding with the PQS collision meshes / pad; 0 = legacy analytic contact.
	 */
	static TAutoConsoleVariable<int32> CVarChaosSurfacePhysics(
		TEXT("cosm.Chaos.SurfacePhysics"), 1,
		TEXT("Use Chaos rigid-body compound for near-surface vessel/ground collision."),
		ECVF_Default);

	/**
	 * 1 = a separated vessel stage stays on the manual rigid-body integrator
	 * (gravity, inertia, collisions, near-surface Chaos compound) while it is
	 * within DetachedPhysicsRangeM of the player and warp is at most 4x.
	 * 0 = legacy behaviour: non-piloted children drop to rails on their first tick.
	 */
	static TAutoConsoleVariable<int32> CVarDetachedRigidBody(
		TEXT("cosm.Vessel.DetachedRigidBody"), 1,
		TEXT("Keep separated stages on the manual rigid-body integrator near the player."),
		ECVF_Default);

	constexpr double DetachedPhysicsRangeM = 5000.0;

	/** Build lower-hull contact proxy corners and averaged part contact materials. */
	void BuildHullContactCache(
		const UVesselDefinition& Definition, int32 CurrentStage,
		TArray<FVector>& OutCorners, FCosmContactMaterial& OutHull, FCosmContactMaterial& OutLegs)
	{
		OutCorners.Reset();
		OutHull = FCosmContactMaterial();
		OutLegs = FCosmContactMaterial();
		OutCorners.Reserve(Definition.Parts.Num() * 4);
		double HullFrictionStatic = 0.0, HullFrictionDynamic = 0.0, HullRestitution = 0.0;
		double LegFrictionStatic = 0.0, LegFrictionDynamic = 0.0, LegRestitution = 0.0;
		int32 HullParts = 0, LegParts = 0;
		for (const FCosmVesselPartInstance& Instance : Definition.Parts)
		{
			const UPartDefinition* Part = Instance.Part;
			if (!Part || Instance.Stage < CurrentStage)
			{
				continue;
			}
			const FCosmPartPhysicsSpec& Physics = Part->Physics;
			if (Part->bLandingLeg)
			{
				++LegParts;
				LegFrictionStatic += FMath::Max(Physics.ContactFrictionStatic, 0.0);
				LegFrictionDynamic += FMath::Max(Physics.ContactFrictionDynamic, 0.0);
				LegRestitution += FMath::Max(Physics.ContactRestitution, 0.0);
				continue;
			}
			++HullParts;
			HullFrictionStatic += FMath::Max(Physics.ContactFrictionStatic, 0.0);
			HullFrictionDynamic += FMath::Max(Physics.ContactFrictionDynamic, 0.0);
			HullRestitution += FMath::Max(Physics.ContactRestitution, 0.0);

			// Oriented collision-proxy corners in vessel-local metres.
			const FVector Center = Instance.RelTransform.GetLocation() * 0.01;
			const FQuat Rotation = Instance.RelTransform.GetRotation().GetNormalized();
			if (Physics.IsHullShaped())
			{
				TArray<FVector> HullPoints;
				Physics.HullPointsLocalM(HullPoints);
				for (const FVector& Point : HullPoints) { OutCorners.Add(Center + Rotation.RotateVector(Point)); }
				continue;
			}
			const FVector AxisX = Rotation.GetAxisX();
			const FVector AxisY = Rotation.GetAxisY();
			const FVector AxisZ = Rotation.GetAxisZ();
			const FVector Extent = Physics.GetProxyExtentM();
			for (int32 SignX = -1; SignX <= 1; SignX += 2)
			{
				for (int32 SignY = -1; SignY <= 1; SignY += 2)
				{
					for (int32 SignZ = -1; SignZ <= 1; SignZ += 2)
					{
						OutCorners.Add(Center
							+ AxisX * (Extent.X * SignX)
							+ AxisY * (Extent.Y * SignY)
							+ AxisZ * (Extent.Z * SignZ));
					}
				}
			}
		}
		if (HullParts > 0)
		{
			OutHull.FrictionStatic = HullFrictionStatic / HullParts;
			OutHull.FrictionDynamic = HullFrictionDynamic / HullParts;
			OutHull.Restitution = HullRestitution / HullParts;
		}
		if (LegParts > 0)
		{
			OutLegs.FrictionStatic = LegFrictionStatic / LegParts;
			OutLegs.FrictionDynamic = LegFrictionDynamic / LegParts;
			OutLegs.Restitution = LegRestitution / LegParts;
		}

		if (OutCorners.IsEmpty())
		{
			OutCorners.Add(FVector::ZeroVector);
		}
	}

	/**
	 * Pick up to eight lower-hull support corners for the current terrain
	 * normal (world Up): corners minimizing dot(corner, normal) over a narrow
	 * cone around Up. The cone spans the hull footprint when upright and follows
	 * the lower flank when tilted/lying, without pulling tall upper corners in.
	 */
	void SelectHullSupportPoints(
		const TArray<FVector>& Corners, const FVector& NormalWorld, const FQuat& Attitude,
		double MarginM, TArray<FVector>& OutPoints)
	{
		OutPoints.Reset();
		if (Corners.IsEmpty())
		{
			return;
		}
		const FVector Normal = NormalWorld.GetSafeNormal();
		// Keep the historical 0.5 m visual clearance margin: the contact plane
		// sits MarginM below the collision proxy corners along the hull's local
		// down axis (fixed in the vessel frame so attitude jitter cannot pump
		// lateral contact motion).
		const FVector MarginOffsetLocal(0.0, 0.0, -FMath::Max(MarginM, 0.0));
		FVector T1 = FVector::CrossProduct(Normal, FVector::ForwardVector);
		if (T1.SizeSquared() < 1.0e-6)
		{
			T1 = FVector::CrossProduct(Normal, FVector::RightVector);
		}
		T1.Normalize();
		const FVector T2 = FVector::CrossProduct(Normal, T1).GetSafeNormal();
		static const FVector2D ConeOffsets[] = {
			FVector2D(0.22, 0.22),
			FVector2D(0.22, -0.22),
			FVector2D(-0.22, 0.22),
			FVector2D(-0.22, -0.22)
		};
		constexpr int32 MaxHullContactPoints = 8;
		for (const FVector2D& Offset : ConeOffsets)
		{
			if (OutPoints.Num() >= MaxHullContactPoints)
			{
				break;
			}
			const FVector DirectionWorld = (Normal + T1 * Offset.X + T2 * Offset.Y).GetSafeNormal();
			const FVector DirectionLocal = Attitude.UnrotateVector(DirectionWorld);
			int32 BestIndex = INDEX_NONE;
			double BestScore = TNumericLimits<double>::Max();
			for (int32 Index = 0; Index < Corners.Num(); ++Index)
			{
				const double Score = FVector::DotProduct(Corners[Index], DirectionLocal);
				if (Score < BestScore)
				{
					BestScore = Score;
					BestIndex = Index;
				}
			}
			if (BestIndex == INDEX_NONE)
			{
				continue;
			}
			const FVector Candidate = Corners[BestIndex] - MarginOffsetLocal;
			bool bDuplicate = false;
			for (const FVector& Existing : OutPoints)
			{
				if (FVector::DistSquared(Existing, Candidate) < FMath::Square(0.08))
				{
					bDuplicate = true;
					break;
				}
			}
			if (!bDuplicate)
			{
				OutPoints.Add(Candidate);
			}
		}
		if (OutPoints.IsEmpty())
		{
			OutPoints.Add(Corners[0] - MarginOffsetLocal);
		}
		// Keep FeatureId -> corner mapping stable across frames for warm starts.
		OutPoints.Sort([](const FVector& A, const FVector& B)
		{
			if (A.X != B.X) { return A.X < B.X; }
			if (A.Y != B.Y) { return A.Y < B.Y; }
			return A.Z < B.Z;
		});
	}

	struct FVesselPerfMetrics
	{
		CosmPerf::FCosmPerfMetricHandle TickMs = CosmPerf::RegisterMetric(
			TEXT("cosm.vessel.tick_ms"),
			ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Vessel"));
		CosmPerf::FCosmPerfMetricHandle TickCount = CosmPerf::RegisterMetric(
			TEXT("cosm.vessel.tick_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Vessel"));
		CosmPerf::FCosmPerfMetricHandle RailsUpdateMs = CosmPerf::RegisterMetric(
			TEXT("cosm.vessel.rails_update_ms"),
			ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Vessel"));
		CosmPerf::FCosmPerfMetricHandle RailsUpdateCount = CosmPerf::RegisterMetric(
			TEXT("cosm.vessel.rails_update_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Vessel"));
		CosmPerf::FCosmPerfMetricHandle ManualIntegrationMs = CosmPerf::RegisterMetric(
			TEXT("cosm.vessel.manual_integration_ms"),
			ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Vessel"));
		CosmPerf::FCosmPerfMetricHandle ManualIntegrationCount = CosmPerf::RegisterMetric(
			TEXT("cosm.vessel.manual_integration_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Vessel"));
		CosmPerf::FCosmPerfMetricHandle ManualSubsteps = CosmPerf::RegisterMetric(
			TEXT("cosm.vessel.manual_substeps"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Vessel"));
		CosmPerf::FCosmPerfMetricHandle LedgerRows = CosmPerf::RegisterMetric(
			TEXT("cosm.physics.ledger_rows"),
			ECosmPerfMetricType::Gauge, TEXT("rows"), TEXT("Physics"));
		CosmPerf::FCosmPerfMetricHandle LedgerForceN = CosmPerf::RegisterMetric(
			TEXT("cosm.physics.ledger_force_n"),
			ECosmPerfMetricType::Gauge, TEXT("N"), TEXT("Physics"));
		CosmPerf::FCosmPerfMetricHandle LedgerTorqueNm = CosmPerf::RegisterMetric(
			TEXT("cosm.physics.ledger_torque_nm"),
			ECosmPerfMetricType::Gauge, TEXT("N*m"), TEXT("Physics"));
		CosmPerf::FCosmPerfMetricHandle ContactImpulseNs = CosmPerf::RegisterMetric(
			TEXT("cosm.physics.contact_impulse_ns"),
			ECosmPerfMetricType::Gauge, TEXT("Ns"), TEXT("Physics"));
		CosmPerf::FCosmPerfMetricHandle ActiveBodies = CosmPerf::RegisterMetric(
			TEXT("cosm.physics.bodies"),
			ECosmPerfMetricType::Gauge, TEXT("count"), TEXT("Physics"));
		CosmPerf::FCosmPerfMetricHandle ActiveIslands = CosmPerf::RegisterMetric(
			TEXT("cosm.physics.islands"),
			ECosmPerfMetricType::Gauge, TEXT("count"), TEXT("Physics"));
		CosmPerf::FCosmPerfMetricHandle LoadedLegs = CosmPerf::RegisterMetric(
			TEXT("cosm.physics.contact_legs"),
			ECosmPerfMetricType::Gauge, TEXT("count"), TEXT("Physics"));
		CosmPerf::FCosmPerfMetricHandle ContactCount = CosmPerf::RegisterMetric(
			TEXT("cosm.physics.contacts"),
			ECosmPerfMetricType::Gauge, TEXT("count"), TEXT("Physics"));
		CosmPerf::FCosmPerfMetricHandle ConstraintRows = CosmPerf::RegisterMetric(
			TEXT("cosm.physics.constraint_rows"),
			ECosmPerfMetricType::Gauge, TEXT("rows"), TEXT("Physics"));
		CosmPerf::FCosmPerfMetricHandle SolverIterations = CosmPerf::RegisterMetric(
			TEXT("cosm.physics.solver_iterations"),
			ECosmPerfMetricType::Gauge, TEXT("count"), TEXT("Physics"));
		CosmPerf::FCosmPerfMetricHandle SolverResidual = CosmPerf::RegisterMetric(
			TEXT("cosm.physics.solver_residual"),
			ECosmPerfMetricType::Gauge, TEXT("m/s"), TEXT("Physics"));
		CosmPerf::FCosmPerfMetricHandle MaxPenetrationM = CosmPerf::RegisterMetric(
			TEXT("cosm.physics.max_penetration_m"),
			ECosmPerfMetricType::Gauge, TEXT("m"), TEXT("Physics"));
		CosmPerf::FCosmPerfMetricHandle MaxJointUtilization = CosmPerf::RegisterMetric(
			TEXT("cosm.physics.max_joint_utilization"),
			ECosmPerfMetricType::Gauge, TEXT("ratio"), TEXT("Physics"));
		CosmPerf::FCosmPerfMetricHandle SasUpdateMs = CosmPerf::RegisterMetric(
			TEXT("cosm.vessel.sas_update_ms"),
			ECosmPerfMetricType::Duration, TEXT("ms"), TEXT("Vessel"));
		CosmPerf::FCosmPerfMetricHandle SasUpdateCount = CosmPerf::RegisterMetric(
			TEXT("cosm.vessel.sas_update_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Vessel"));
		CosmPerf::FCosmPerfMetricHandle StageEventCount = CosmPerf::RegisterMetric(
			TEXT("cosm.vessel.stage_event_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Vessel"));
		CosmPerf::FCosmPerfMetricHandle ModeTransitionCount = CosmPerf::RegisterMetric(
			TEXT("cosm.vessel.mode_transition_count"),
			ECosmPerfMetricType::Counter, TEXT("count"), TEXT("Vessel"));
		CosmPerf::FCosmPerfMetricHandle RailsEvent = CosmPerf::RegisterMetric(
			TEXT("cosm.vessel.mode_rails_event"),
			ECosmPerfMetricType::Event, TEXT("event"), TEXT("Vessel"));
		CosmPerf::FCosmPerfMetricHandle ManualEvent = CosmPerf::RegisterMetric(
			TEXT("cosm.vessel.mode_manual_event"),
			ECosmPerfMetricType::Event, TEXT("event"), TEXT("Vessel"));
	};

	FVesselPerfMetrics& GetVesselPerfMetrics()
	{
		static FVesselPerfMetrics Metrics;
		return Metrics;
	}
}

AVessel::AVessel()
{
	PrimaryActorTick.bCanEverTick = true;

	Tags.Add(TEXT("CosmSurfaceVessel"));

	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);
	SceneRoot->SetMobility(EComponentMobility::Movable);

	BodyMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("BodyMesh"));
	BodyMesh->SetupAttachment(SceneRoot);
	BodyMesh->SetMobility(EComponentMobility::Movable);

	CameraBoom = CreateDefaultSubobject<USpringArmComponent>(TEXT("CameraBoom"));
	// Attach to the unscaled root. Attaching to BodyMesh (scale 2,2,6) scaled
	// the boom to ~72 m up / 24 m back at ground level, putting the view inside
	// hills and making the rocket disappear.
	CameraBoom->SetupAttachment(SceneRoot);
	CameraBoom->TargetArmLength = 5000.0f;
	CameraBoom->SocketOffset = FVector(0.0, 0.0, 800.0);
	// The anchored camera writes a roll-free rotator whose screen-up is the
	// surface radial (Free) or celestial north (Orbital). The boom must keep
	// that control-rotation roll: bInheritRoll=false silently flattened it and
	// made the planet sit diagonally on screen. Vessel-body roll is not used
	// here because the boom follows control rotation, not actor rotation.
	CameraBoom->bUsePawnControlRotation = true;
	CameraBoom->bDoCollisionTest = false;
	CameraBoom->bInheritPitch = true;
	CameraBoom->bInheritYaw = true;
	CameraBoom->bInheritRoll = true;
	CameraBoom->bEnableCameraLag = false;

	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("VesselCamera"));
	Camera->SetupAttachment(CameraBoom);
	Camera->bUsePawnControlRotation = false;
	Camera->SetRelativeLocation(FVector::ZeroVector);
	Camera->SetRelativeRotation(FRotator::ZeroRotator);
	Camera->SetFieldOfView(70.0f);

	// No camera-mounted fill light: the ship and its surroundings must be lit
	// by the scene's sun/sky/fill rig only. A point light parented to the camera
	// lit nearby hull and terrain from the viewer position and read as an
	// unwanted headlight attached to the vessel.
}

void AVessel::BeginPlay()
{
	Super::BeginPlay();
	if (!PersistentId.IsValid())
	{
		PersistentId = FGuid::NewGuid();
	}

	if (!VesselDefinition)
	{
		VesselDefinition = CosmVesselAssembler::CreateDemoRocket(this);
	}

	if (VesselDefinition && BodyMesh)
	{
		// The physics body is a compact hidden sphere at the root; the modular
		// parts are visual-only children so staging can remove them without
		// rebuilding the rigid body.
		if (UStaticMesh* Sphere = LoadObject<UStaticMesh>(
			nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere")))
		{
			BodyMesh->SetStaticMesh(Sphere);
		}
		BodyMesh->SetRelativeScale3D(FVector(1.0));
		BodyMesh->SetVisibility(false, false);
		BodyMesh->SetCollisionProfileName(TEXT("NoCollision"));
		// Orbital flight is integrated in double precision and placed with
		// SetActorLocation; Chaos is not used because it does not support world
		// origin rebasing (FPhysScene_Chaos::SupportsOriginShifting() == false).
		BodyMesh->SetSimulatePhysics(false);
		BodyMesh->SetEnableGravity(false);
		BodyMesh->SetMassOverrideInKg(NAME_None, FMath::Max(DryMassKg, 1.0), true);
		BodyMesh->SetLinearDamping(0.0f);
		BodyMesh->SetAngularDamping(0.35f);

		BuildModularAssembly();
		return;
	}

	// Fallback: content-free single cube.
	UStaticMesh* Mesh = MeshOverride.LoadSynchronous();
	if (!Mesh)
	{
		Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	}
	if (Mesh)
	{
		BodyMesh->SetStaticMesh(Mesh);
	}
	BodyMesh->SetWorldScale3D(MeshScaleM);
	BodyMesh->SetCollisionProfileName(TEXT("NoCollision"));
	BodyMesh->SetSimulatePhysics(false);
	BodyMesh->SetEnableGravity(false);
	BodyMesh->SetMassOverrideInKg(NAME_None, DryMassKg, true);
	BodyMesh->SetLinearDamping(0.0f);
	BodyMesh->SetAngularDamping(0.35f);
	bLastPerfOnRails = bOnRails;
}

void AVessel::RestoreFlightState(int32 Stage, double InFuelKg)
{
	if (!VesselDefinition)
	{
		return;
	}

	int32 MaxStage = 0;
	for (const FCosmVesselPartInstance& Instance : VesselDefinition->Parts)
	{
		MaxStage = FMath::Max(MaxStage, Instance.Stage);
	}
	CurrentStage = FMath::Clamp(Stage, 0, MaxStage);
	BuildModularAssembly();

	// Legacy scalar handoff: distribute the total active fuel across the
	// remaining stages proportionally to their capacity. New handoffs carry the
	// per-stage array and call RestoreStageFuelState instead.
	double TotalCapacity = 0.0;
	for (int32 Index = CurrentStage; Index < Stats.StageFuelCapacityKg.Num(); ++Index)
	{
		TotalCapacity += Stats.StageFuelCapacityKg[Index];
	}
	const double Ratio = TotalCapacity > 0.0
		? FMath::Clamp(InFuelKg / TotalCapacity, 0.0, 1.0) : 0.0;
	for (int32 Index = 0; Index < StageFuelKg.Num(); ++Index)
	{
		const double Cap = Stats.StageFuelCapacityKg.IsValidIndex(Index)
			? Stats.StageFuelCapacityKg[Index] : 0.0;
		StageFuelKg[Index] = Index >= CurrentStage ? Cap * Ratio : 0.0;
	}
	FuelKg = GetTotalActiveFuelKg();
	UpdatePhysicsMass();
}

void AVessel::RestoreStageFuelState(
	int32 Stage,
	const TArray<double>& InStageFuelKg)
{
	if (!VesselDefinition)
	{
		return;
	}
	int32 MaxStage = 0;
	for (const FCosmVesselPartInstance& Instance : VesselDefinition->Parts)
	{
		MaxStage = FMath::Max(MaxStage, Instance.Stage);
	}
	CurrentStage = FMath::Clamp(Stage, 0, MaxStage);
	BuildModularAssembly();

	const int32 Count = FMath::Max(
		Stats.StageFuelCapacityKg.Num(), InStageFuelKg.Num());
	StageFuelKg.SetNum(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const double Cap = Stats.StageFuelCapacityKg.IsValidIndex(Index)
			? Stats.StageFuelCapacityKg[Index] : 0.0;
		const double Value = InStageFuelKg.IsValidIndex(Index)
			? InStageFuelKg[Index] : 0.0;
		StageFuelKg[Index] = FMath::Clamp(Value, 0.0, Cap);
	}
	FuelKg = GetTotalActiveFuelKg();
	UpdatePhysicsMass();
}

FCosmVesselSteeringState AVessel::CaptureSteeringState() const
{
	FCosmVesselSteeringState State;
	State.Throttle = Throttle;
	State.SasMode = static_cast<uint8>(SasMode);
	State.SasHoldRotation = SasHoldRotation;
	State.SasNodeDirection = SasNodeDirection;
	State.bSasTargetValid = bSasTargetValid;
	State.ManualAngularVelocityLocalRad = ManualBodyState.AngularVelocityLocalRadPerSec;
	State.GuidanceDirection = AutomationCommand.GuidanceDirection;
	State.GuidanceThrottleAxis = AutomationCommand.ThrottleAxis;
	State.GuidanceThrottleTarget = AutomationCommand.ThrottleTarget;
	State.GuidanceAlignmentAxis = AutomationCommand.AlignmentAxis;
	State.EngineDeltaVMps = EngineDeltaVMps;
	State.RcsTranslation = RcsTranslation;
	State.RcsRemainingSec = RcsRemainingSec;
	State.bBalanceRcs = bBalanceRcs;
	State.GimbalDeflectionRad = EngineGimbalDeflectionRad;
	State.WheelMomentumNms = WheelMomentumNms;
	State.bRcsEnabled = bRcsEnabled;
	return State;
}

FCosmVesselRuntimeState AVessel::CaptureRuntimeState() const
{
	FCosmVesselRuntimeState State;
	static_cast<FCosmVesselSteeringState&>(State) = CaptureSteeringState();
	State.CurrentStage = CurrentStage;
	State.StageFuelKg = StageFuelKg;
	State.Systems = CaptureSystemsState();
	State.bLandedSleep = bLandedSleep;
	State.bStrutsEnabled = bStrutsEnabled;
	State.bStructuralFailure = bStructuralFailure;
	State.HeatFluxWm2 = HeatFluxWm2;
	State.HeatTempK = HeatTempK;
	State.ActorRotation = GetActorRotation();
	return State;
}

void AVessel::RestoreSteeringState(const FCosmVesselSteeringState& State)
{
	Throttle = FMath::Clamp(State.Throttle, 0.0, 1.0);
	SasMode = static_cast<ECosmVesselSasMode>(State.SasMode);
	SasHoldRotation = State.SasHoldRotation;
	SasNodeDirection = State.SasNodeDirection;
	bSasTargetValid = State.bSasTargetValid;
	ManualBodyState.AngularVelocityLocalRadPerSec = State.ManualAngularVelocityLocalRad;
	SetAutomationCommand({State.GuidanceDirection, State.GuidanceThrottleAxis, State.GuidanceThrottleTarget, State.GuidanceAlignmentAxis});
	EngineDeltaVMps = State.EngineDeltaVMps;
	RcsTranslation = State.RcsTranslation;
	RcsRemainingSec = State.RcsRemainingSec;
	bBalanceRcs = State.bBalanceRcs;
	// Held pilot translation is transient input, never part of a saved command.
	RcsTranslationInput = FVector::ZeroVector;
	bRcsEnabled = State.bRcsEnabled;
	SasLastProgradeDirection = FVector::ZeroVector;
	EngineGimbalDeflectionRad = State.GimbalDeflectionRad.ContainsNaN()
		? FVector::ZeroVector : State.GimbalDeflectionRad.GetClampedToMaxSize(
			FMath::Tan(FMath::Min(FMath::Max(CachedGimbalRangeRad, 0.0), 1.4)));
	WheelMomentumNms = State.WheelMomentumNms.ContainsNaN()
		? FVector::ZeroVector : State.WheelMomentumNms.GetClampedToMaxSize(CachedWheelMomentumNms);
}

void AVessel::ApplyRuntimeState(const FCosmVesselRuntimeState& State)
{
	if (!VesselDefinition)
	{
		return;
	}
	RestoreStageFuelState(State.CurrentStage, State.StageFuelKg);
	RestoreSteeringState(State);
	RestoreSystemsState(State.Systems);
	bLandedSleep = State.bLandedSleep;
	bStrutsEnabled = State.bStrutsEnabled;
	bStructuralFailure = State.bStructuralFailure;
	HeatFluxWm2 = State.HeatFluxWm2;
	if (State.Systems.ThermalParts.IsEmpty()) { HeatTempK = State.HeatTempK; }
	SetActorRotation(State.ActorRotation);
	ManualBodyState.Attitude = State.ActorRotation.Quaternion().GetNormalized();
	PrevManualAttitude = ManualBodyState.Attitude;
	LastPublishedAttitude = GetActorQuat();
	bManualAttitudeValid = true;
	UpdatePhysicsMass();
	ResetManualClockAndInterpolation();
}

void AVessel::RefillAllStageFuel()
{
	StageFuelKg.SetNum(Stats.StageFuelCapacityKg.Num());
	for (int32 Index = 0; Index < StageFuelKg.Num(); ++Index)
	{
		StageFuelKg[Index] = Stats.StageFuelCapacityKg[Index];
	}
	FuelKg = GetTotalActiveFuelKg();
	UpdatePhysicsMass();
}

double AVessel::GetCurrentStageFuelKg() const
{
	return StageFuelKg.IsValidIndex(CurrentStage)
		? StageFuelKg[CurrentStage] : 0.0;
}

double AVessel::GetCurrentStageFuelCapacityKg() const
{
	return Stats.StageFuelCapacityKg.IsValidIndex(CurrentStage)
		? Stats.StageFuelCapacityKg[CurrentStage] : 0.0;
}

void AVessel::ApplyVabConfig(const FCosmVabConfig& Config)
{
	UVesselDefinition* Definition =
		CosmVesselAssembler::CreateCatalogRocket(this, Config);
	if (!Definition)
	{
		return;
	}
	ResetHullSystems();
	VesselDefinition = Definition;
	bStrutsEnabled = Config.StrutCount > 0;
	// A design applied from the VAB is a fresh, fully fuelled stack. Without
	// rewinding the stage, applying while a jettisoned stage was current
	// rebuilt only the surviving upper stage.
	CurrentStage = 0;
	StageFuelKg.Reset();
	ManualBodyState.AngularVelocityLocalRadPerSec = FVector::ZeroVector;
	ThrustTorqueLocalNm = FVector::ZeroVector;
	BuildModularAssembly();
	FuelKg = FuelCapacityKg;
	UpdatePhysicsMass();
	if (GEngine)
	{
		const FCosmVesselStats& S = Stats;
		GEngine->AddOnScreenDebugMessage(
			-1, 4.0f, FColor(120, 220, 255),
			FString::Printf(
				TEXT("VAB APPLIED  %s  mass %.0f kg  thrust %.0f kN  TWR %.2f  dV %.0f m/s"),
				*Config.CraftName, S.WetMassKg, S.MaxThrustN / 1000.0,
				S.LaunchTWR, S.DeltaVMps));
	}
}

void AVessel::ApplyCraftDefinition(UVesselDefinition* InDefinition)
{
	if (!InDefinition)
	{
		return;
	}
	ResetHullSystems();
	VesselDefinition = InDefinition;
	// A fresh hull has not burned any shield yet.
	AblatedMassKg = 0.0;
	StopRcs();
	LastRcsOutput = {};
	bRcsEnabled = true;
	SasLastProgradeDirection = FVector::ZeroVector;
	bStrutsEnabled = false;
	CurrentStage = 0;
	StageFuelKg.Reset();
	Throttle = 0.0;
	ThrottleRate = 0.0;
	HeatTempK = 300.0;
	ManualBodyState.AngularVelocityLocalRadPerSec = FVector::ZeroVector;
	ThrustTorqueLocalNm = FVector::ZeroVector;
	BuildModularAssembly();
	FuelKg = FuelCapacityKg;
	UpdatePhysicsMass();
	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(
			-1, 5.0f, FColor(120, 240, 255),
			FString::Printf(
				TEXT("VAB CRAFT  %d parts  %.0f kg  %.0f kN  dV %.0f m/s"),
				Stats.PartCount, Stats.WetMassKg,
				Stats.MaxThrustN / 1000.0, Stats.DeltaVMps));
	}
}

void AVessel::BuildModularAssembly(bool bStageReleased)
{
	if (!VesselDefinition || !BodyMesh)
	{
		return;
	}
	ManualContactCache.Reset();
	bChaosAssemblyDirty = true;
	if (!bStageReleased)
	{
		DestroyAircraftArticulationVisuals();
		bAircraftSystemsNeedReset = true;
	}

	// Templates may be shared by multiple vessels. Only migrate a private copy.
	if (!CosmStructure::HasLinks(*VesselDefinition))
	{
		UVesselDefinition* Runtime = NewObject<UVesselDefinition>(this);
		Runtime->Parts = VesselDefinition->Parts;
		CosmStructure::MaterializeLegacy(*Runtime);
		VesselDefinition = Runtime;
	}
	if (bStageReleased)
	{
		// Reset flex to the authored rest positions before refreshing the spring
		// state. The surviving visuals stay registered and keep their visibility.
		for (int32 Index = 0; Index < PartMeshes.Num(); ++Index)
		{
			if (PartMeshes[Index] && PartStages[Index] >= CurrentStage)
			{
				PartMeshes[Index]->SetRelativeLocation(PartBaseRelCm[Index]);
			}
		}
		if (PartMeshPartIndices.Num() != PartMeshes.Num())
		{
			PartMeshPartIndices.Init(INDEX_NONE, PartMeshes.Num());
		}
		CosmVesselAssembler::RemoveReleasedVisuals(
			CurrentStage, PartMeshes, PartStages, &PartMeshPartIndices);
		for (auto It = EngineMeshByPart.CreateIterator(); It; ++It)
		{
			if (!It.Value().Mesh.IsValid()) { It.RemoveCurrent(); }
		}
	}
	else
	{
		for (UStaticMeshComponent* Mesh : PartMeshes)
		{
			if (Mesh)
			{
				CosmVesselAssembler::DestroyPartVisualTree(Mesh);
			}
		}
		PartMeshes.Reset();
		PartStages.Reset();
		PartMeshPartIndices.Reset();
		TArray<UStaticMeshComponent*> NewMeshes;
		CosmVesselAssembler::BuildPartVisuals(
			this, BodyMesh, *VesselDefinition, CurrentStage, NewMeshes, PartStages,
			&PartMeshPartIndices, &EngineMeshByPart);
		for (UStaticMeshComponent* Mesh : NewMeshes)
		{
			Mesh->SetVisibility(!bFirstPersonCamera);
			PartMeshes.Add(Mesh);
		}
	}
	// The force ledger can outlive a fracture until the next solver step.
	// Never retain old exhaust instances across an assembly change.
	EnginePlumes.Reset();
	RcsPlumes.Reset();
	RcsGlow.Reset();
	LastRcsStepFraction = 0.0;
	PartBaseRelCm.Reset();
	PartBaseRelTransforms.Reset();
	for (const TObjectPtr<UStaticMeshComponent>& Mesh : PartMeshes)
	{
		if (Mesh)
		{
			PartBaseRelCm.Add(Mesh->GetRelativeLocation());
			PartBaseRelTransforms.Add(Mesh->GetRelativeTransform());
		}
		else
		{
			PartBaseRelCm.Add(FVector::ZeroVector);
			PartBaseRelTransforms.Add(FTransform::Identity);
		}
	}
	PartFlexOffsetCm.Init(FVector::ZeroVector, PartBaseRelCm.Num());
	PartFlexVelCm.Init(FVector::ZeroVector, PartBaseRelCm.Num());
	AeroParts.Reset();
	AeroForcesLocalN.Reset();
	AeroPointsLocalM.Reset();
	LastAero = FCosmAeroResult();
	UpdateFlightVapor(false);
	// A brand-new hull starts with a full battery; later assemblies (staging,
	// docking, fracture) keep the current fill fraction. Without this a freshly
	// spawned pod had 0 EC, which gated SAS and every actuator behind charge.
	const double BusFill = ElectricalBus.IsInstalled() ? ElectricalBus.FillFraction() : 1.0;
	ElectricalBus.Configure(*VesselDefinition, CurrentStage, BusFill);
	double LowestZ = TNumericLimits<double>::Max();
	CrashToleranceMps = 8.0;

	CosmVesselAero::BuildParts(*VesselDefinition, CurrentStage, AeroParts);
	for (const FCosmAeroPart& P : AeroParts)
	{
		const auto& Instance = VesselDefinition->Parts[P.DefinitionIndex];
		const UPartDefinition* Part = Instance.Part;
		// Contact follows the collision proxy, independent of visual assets.
		double BottomM = P.RelPosM.Z - (Part->Physics.IsHullShaped()
			? Part->Physics.HullSupportM(P.Orientation.UnrotateVector(-FVector::UpVector))
			: Part->Physics.GetProxyExtentM().Z);
		if (Part->bLandingLeg)
		{
			const FVector FootLocalM = CosmDeployedLegFootLocalM(
				Instance.Customization, Part->Physics.GetProxyExtentM().Z, CosmRecovery::LegStrokeM);
			BottomM = FMath::Min(BottomM, P.RelPosM.Z + P.Orientation.RotateVector(FootLocalM).Z);
		}
		if (BottomM < LowestZ)
		{
			LowestZ = BottomM;
			CrashToleranceMps = FMath::Max(0.0, Part->CrashToleranceMps);
		}
	}

	// Clearance is measured from the flight root to the lowest active part and is
	// driven by the physics collision proxy, so a visual swap cannot move it.
	GroundContactClearanceM = CosmVesselAssembler::ComputeGroundContactClearanceM(
		*VesselDefinition, CurrentStage);

	UE_LOG(LogTemp, Display,
		TEXT("CosmVessel: assembled '%s' stage=%d parts=%d meshes=%d"),
		*GetName(), CurrentStage,
		VesselDefinition->Parts.Num(), PartMeshes.Num());
	if (bStageReleased)
	{
		PartModules.RemoveAll([this](UCosmPartModule* Module)
		{
			if (!Module)
			{
				return true;
			}
			Module->OnStage(CurrentStage);
			return !Module->GetState().bActive;
		});
	}
	else
	{
		RebuildPartModules();
	}
	ApplyStats();
	if (bAircraftSystemsNeedReset)
	{
		ResetAircraftSystemsState();
		bAircraftSystemsNeedReset = false;
	}
	RebuildAircraftArticulationVisuals();
	RebuildAircraftGearVisuals();
	UpdateCameraStructureCenter();
}

void AVessel::RebuildPartModules()
{
	PartModules.Reset();
	if (!VesselDefinition)
	{
		return;
	}
	for (const FCosmVesselPartInstance& Instance : VesselDefinition->Parts)
	{
		if (!Instance.Part || Instance.Stage < CurrentStage)
		{
			continue;
		}
		if (UCosmPartModule* Module = CosmPartModules::CreateForPart(
			this, Instance.Part, Instance.Stage, Instance.Links.InstanceId))
		{
			PartModules.Add(Module);
		}
	}
}

void AVessel::GetPartMassKg(TArray<double>& OutMassKg) const
{
	OutMassKg.Reset();
	if (!VesselDefinition)
	{
		return;
	}
	OutMassKg.Reserve(VesselDefinition->Parts.Num());
	for (const FCosmVesselPartInstance& Instance : VesselDefinition->Parts)
	{
		double Mass = 0.0;
		// Only attached hardware contributes mass and structural loads. Parts
		// on already-jettisoned stages are no longer part of the active hull.
		if (Instance.Part && Instance.Stage >= CurrentStage)
		{
			const double Fuel = Instance.Part->Tank.CapacityKg > 0.0
				? GetStageFillFraction(Instance.Stage) * Instance.Part->Tank.CapacityKg : 0.0;
			Mass = FMath::Max(Instance.Part->Physics.DryMassKg - Thermal.LostKg(OutMassKg.Num()), 0.0) + FMath::Max(Fuel, 0.0);
		}
		OutMassKg.Add(Mass + (OutMassKg.Num() == PayloadMount ? PayloadMassKg : 0.0));
	}
}

TArray<FCosmPartState> AVessel::GetPartStates() const{
	TArray<FCosmPartState> States;
	States.Reserve(PartModules.Num());
	for (const TObjectPtr<UCosmPartModule>& Module : PartModules)
	{
		if (Module)
		{
			States.Add(Module->GetState());
		}
	}
	return States;
}

TArray<FCosmDecouplerLink> AVessel::GetDecouplerLinks() const
{
	return VesselDefinition
		? CosmVesselAssembler::BuildDecouplerLinks(*VesselDefinition)
		: TArray<FCosmDecouplerLink>();
}

void AVessel::ApplyStats()
{
	if (!VesselDefinition)
	{
		return;
	}

	const FCosmVesselStats OldStats = Stats;
	const TArray<double> OldStageFuel = StageFuelKg;
	Stats = CosmVesselAssembler::ComputeStats(*VesselDefinition, CurrentStage);
	CosmRcs::BuildJets(*VesselDefinition, CurrentStage, RcsJets);

	DryMassKg = Stats.DryMassKg + PayloadMassKg;
	FuelCapacityKg = Stats.FuelCapacityKg;
	MaxThrustN = Stats.StageThrustN.IsValidIndex(CurrentStage)
		? Stats.StageThrustN[CurrentStage] : 0.0;
	IspSec = Stats.StageIspSec.IsValidIndex(CurrentStage)
		? Stats.StageIspSec[CurrentStage] : 300.0;

	const int32 Count = FMath::Max(
		Stats.StageFuelCapacityKg.Num(), StageFuelKg.Num());
	StageFuelKg.SetNum(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const double NewCap = Stats.StageFuelCapacityKg.IsValidIndex(Index)
			? Stats.StageFuelCapacityKg[Index] : 0.0;
		const double OldCap = OldStats.StageFuelCapacityKg.IsValidIndex(Index)
			? OldStats.StageFuelCapacityKg[Index] : 0.0;
		const double OldValue = OldStageFuel.IsValidIndex(Index)
			? OldStageFuel[Index] : 0.0;
		// A fresh assembly (VAB apply or first spawn) has no previous fuel
		// array; treat that as a full load instead of an empty tank.
		const double Ratio = OldStageFuel.Num() == 0
			? 1.0
			: (OldCap > 0.0
				? FMath::Clamp(OldValue / OldCap, 0.0, 1.0) : 1.0);
		StageFuelKg[Index] = (Index >= CurrentStage ? NewCap * Ratio : 0.0);
	}
	FuelKg = GetTotalActiveFuelKg();
	Thermal.Configure(*VesselDefinition, AeroParts, Thermal.Parts());
	RefreshThermalGauges();
	BuildMassDistributions();
	RebuildRecoveryCache();
	RebuildActuatorCache();
	UpdatePhysicsMass();
	// Contact topology follows every assembly change, so fracture and any other
	// subtree cut work from the parts that are actually bolted together.
	StructureGraph = CosmStructure::BuildGraph(*VesselDefinition, 5.0, CurrentStage);
	EnsureJointDamageTopology();
	bHasCommandPart = CosmStructure::EvaluateSurvivorCapabilities(VesselDefinition->Parts, CurrentStage).CanFly();
	if (!CanOperateAfterDamage()) { CutThrottle(); StopRcs(); SetAutomationCommand({}); }
}

void FCosmMassDistribution::Add(double AddedMassKg, const FVector& AddedCenterM, const FCosmInertiaTensor& AddedInertiaKgM2)
{
	if (AddedMassKg <= 0.0)
	{
		return;
	}
	const double CombinedMassKg = MassKg + AddedMassKg;
	const FVector D = AddedCenterM - CenterM;
	// Parallel-axis theorem about the new centre. For two rigid bodies the
	// reduced mass is m1*m2/(m1+m2), which keeps a light child from pretending
	// to carry the whole parent's offset.
	const double ReducedMassKg = MassKg > 0.0
		? MassKg * AddedMassKg / CombinedMassKg : 0.0;
	InertiaKgM2.Add(AddedInertiaKgM2);
	InertiaKgM2.AddParallelAxis(ReducedMassKg, D);
	CenterM += D * (AddedMassKg / CombinedMassKg);
	MassKg = CombinedMassKg;
}

double AVessel::GetStageFillFraction(int32 Stage) const
{
	const double Capacity = Stats.StageFuelCapacityKg.IsValidIndex(Stage) ? Stats.StageFuelCapacityKg[Stage] : 0.0;
	return Capacity > 0.0 && StageFuelKg.IsValidIndex(Stage)
		? FMath::Clamp(StageFuelKg[Stage] / Capacity, 0.0, 1.0) : 0.0;
}

const TArray<FCosmPartMassState>& AVessel::GetPartMassStates() const
{
	if (bPartMassStatesDirty)
	{
		PartMassStates.Reset(Stats.PartCount);
		if (VesselDefinition)
		{
			for (int32 Index = 0; Index < VesselDefinition->Parts.Num(); ++Index)
			{
				const FCosmVesselPartInstance& Instance = VesselDefinition->Parts[Index];
				const UPartDefinition* Part = Instance.Part;
				if (Part && Instance.Stage >= CurrentStage)
				{
					FCosmPartMassState& State = PartMassStates.AddDefaulted_GetRef();
					State.DefinitionIndex = Index;
					State.CenterLocalM = Instance.RelTransform.GetLocation() / 100.0
						+ Instance.RelTransform.GetRotation().RotateVector(Part->Physics.CenterOfMassM);
					State.FuelKg = GetStageFillFraction(Instance.Stage) * FMath::Max(Part->Tank.CapacityKg, 0.0);
					State.MassKg = FMath::Max(Part->Physics.DryMassKg - Thermal.LostKg(Index), 0.0) + State.FuelKg;
					if (Index == PayloadMount) { State.MassKg += PayloadMassKg; }
				}
			}
		}
		bPartMassStatesDirty = false;
	}
	return PartMassStates;
}

void AVessel::SetPayloadMassKg(double MassKg)
{
	if (!FMath::IsFinite(MassKg) || MassKg < 0.0 || MassKg == PayloadMassKg || !VesselDefinition) { return; }
	PayloadMassKg = MassKg;
	DryMassKg = Stats.DryMassKg + PayloadMassKg;
	BuildMassDistributions();
	UpdatePhysicsMass();
	if (DockHost.IsValid()) { DockHost->UpdatePhysicsMass(); }
}

void AVessel::BuildMassDistributions()
{
	DryMassDistribution = {};
	PayloadMount = INDEX_NONE;
	if (PayloadMassKg > 0.0)
	{
		for (int32 I = 0; I < VesselDefinition->Parts.Num(); ++I)
		{
			const auto& Candidate = VesselDefinition->Parts[I];
			if (!Candidate.Part || Candidate.Stage < CurrentStage) { continue; }
			if (PayloadMount == INDEX_NONE || (Candidate.Part->bIsCommand
				&& (!VesselDefinition->Parts[PayloadMount].Part->bIsCommand
					|| Candidate.Stage > VesselDefinition->Parts[PayloadMount].Stage)))
			{
				PayloadMount = I;
			}
		}
	}
	StageFuelDistributions.Init(FCosmMassDistribution(), Stats.StageFuelCapacityKg.Num());
	FVector ThrustFirstMomentNm = FVector::ZeroVector;
	for (int32 PartIndex = 0; PartIndex < VesselDefinition->Parts.Num(); ++PartIndex)
	{
		const FCosmVesselPartInstance& Instance = VesselDefinition->Parts[PartIndex];
		const UPartDefinition* Part = Instance.Part;
		if (!Part || Instance.Stage < CurrentStage)
		{
			continue;
		}
		const FTransform& Transform = Instance.RelTransform;
		const FVector MountM = Transform.GetLocation() / 100.0;
		const FVector CenterM = MountM
			+ Transform.GetRotation().RotateVector(Part->Physics.CenterOfMassM);
		// Part-local diagonal inertia from the physics configuration, rotated
		// into the vessel frame. Off-axis installs therefore contribute
		// products of inertia instead of being flattened to a diagonal.
		const double LostKg = Thermal.LostKg(PartIndex);
		const FVector PartInertiaKgM2 = Part->Physics.GetInertiaDiagKgM2() - Part->Physics.GetInertiaPerKgM2() * LostKg;
		const FCosmInertiaTensor PartTensor = FCosmInertiaTensor::FromDiagonal(PartInertiaKgM2)
			.RotatedBy(Transform.GetRotation());
		const double PartMassKg = FMath::Max(Part->Physics.DryMassKg - LostKg, 0.0);
		DryMassDistribution.Add(PartMassKg, CenterM, PartTensor);
		if (PayloadMount != INDEX_NONE && &Instance == &VesselDefinition->Parts[PayloadMount])
		{
			DryMassDistribution.Add(PayloadMassKg, CenterM, FCosmInertiaTensor::FromDiagonal(
				Part->Physics.GetInertiaPerKgM2() * PayloadMassKg).RotatedBy(Transform.GetRotation()));
		}
		if (StageFuelDistributions.IsValidIndex(Instance.Stage))
		{
			const double Capacity = Part->Tank.CapacityKg;
			// Fuel shares the tank's shape: per-kg inertia from the physics
			// configuration, so a zero-dry-mass tank still stores fuel inertia.
			const FCosmInertiaTensor FuelTensor = FCosmInertiaTensor::FromDiagonal(
				Part->Physics.GetInertiaPerKgM2() * Capacity).RotatedBy(Transform.GetRotation());
			StageFuelDistributions[Instance.Stage].Add(Capacity, CenterM, FuelTensor);
		}
		if (Instance.Stage == CurrentStage)
		{
			// Thrust acts at the engine mount (or the integrated nozzle pivot for
			// a single-piece aircraft), not at the part origin.
			ThrustFirstMomentNm += GetEnginePivotLocalM(PartIndex)
				* FMath::Max(Part->Engine.MaxThrustN, 0.0);
		}
	}
	StageThrustCenterLocalM = MaxThrustN > 0.0 ? ThrustFirstMomentNm / MaxThrustN : FVector::ZeroVector;
}

void AVessel::UpdatePhysicsMass()
{
	// All tanks on a stage share the saved fill fraction. Both mass and
	// inertia about that fuel group's centre scale linearly with its fill.
	FCosmMassDistribution Wet = DryMassDistribution;
	for (int32 Stage = CurrentStage; Stage < StageFuelDistributions.Num(); ++Stage)
	{
		const FCosmMassDistribution& Fuel = StageFuelDistributions[Stage];
		const double Fill = GetStageFillFraction(Stage);
		Wet.Add(Fuel.MassKg * Fill, Fuel.CenterM, Fuel.InertiaKgM2.Scaled(Fill));
	}
	IncludeDockedMass(Wet);
	CenterOfMassLocalM = Wet.CenterM;
	InertiaTensorLocalKgM2 = Wet.InertiaKgM2;
	// Filtered inverse: needle-thin or empty assemblies get a bounded response
	// instead of an infinite angular acceleration.
	InverseInertiaTensorLocalKgM2 = InertiaTensorLocalKgM2.Inverse();
	InertiaDiagonalLocalKgM2 = InertiaTensorLocalKgM2.GetDiagonal().ComponentMax(FVector(1.0));
	ManualBodyState.MassKg = FMath::Max(Wet.MassKg, 1.0);
	ManualBodyState.CenterOfMassLocalM = CenterOfMassLocalM;
	ManualBodyState.InertiaLocalKgM2 = InertiaTensorLocalKgM2;
	ManualBodyState.InverseInertiaLocalKgM2 = InverseInertiaTensorLocalKgM2;
	bPartMassStatesDirty = true;
	// Wheel torque/momentum ceilings follow the live mass distribution, not
	// only the assembly snapshot, so staging and propellant burn scale the
	// reaction-wheel authority to the hull it is actually steering.
	RefreshActuatorLimits();

	if (!BodyMesh)
	{
		return;
	}
	const double MassKg = GetWetMassKg();
	if (FMath::Abs(MassKg - LastMassUpdateKg) > 0.25)
	{
		BodyMesh->SetMassOverrideInKg(NAME_None, MassKg, true);
		LastMassUpdateKg = MassKg;
	}
}

FQuat AVessel::GetPhysicsAttitude() const
{
	// On rails the actor rotation is the attitude; there is no manual solver state.
	if (bOnRails || !bManualAttitudeValid)
	{
		return GetActorQuat();
	}
	// Pick up an external SetActorRotation without letting our own interpolated
	// render transform overwrite the authoritative physics attitude.
	const FQuat ActorQ = GetActorQuat();
	if (!LastPublishedAttitude.Equals(ActorQ, 1.0e-4))
	{
		return ActorQ;
	}
	return ManualBodyState.Attitude;
}

FVector AVessel::GetPhysicsUpVector() const
{
	return GetPhysicsAttitude().RotateVector(FVector::UpVector);
}

void AVessel::AdoptExternalActorAttitude()
{
	if (bOnRails)
	{
		return;
	}
	const FQuat ActorQ = GetActorQuat();
	if (!bManualAttitudeValid || !LastPublishedAttitude.Equals(ActorQ, 1.0e-4))
	{
		ManualBodyState.Attitude = ActorQ.GetNormalized();
		PrevManualAttitude = ManualBodyState.Attitude;
		LastPublishedAttitude = ManualBodyState.Attitude;
		bManualAttitudeValid = true;
	}
}

void AVessel::ResetManualClockAndInterpolation()
{
	ManualStepClock.Reset();
	ManualRenderAlpha = 0.0;
	PrevManualRelPosM = ManualBodyState.PositionM;
	PrevManualAttitude = ManualBodyState.Attitude;
	LastTickUniverseTimeSec = LastStateUniverseTimeSec;
}

void AVessel::PublishManualRenderTransform(double Alpha)
{
	UWorld* World = GetWorld();
	UCosmOriginSubsystem* Origin = World
		? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	if (!Origin)
	{
		return;
	}
	const double T = FMath::Clamp(Alpha, 0.0, 1.0);
	const double ExtrapSec = T * ManualStepClock.StepSec;
	// The fixed-step state is the last completed step (t_n); the universe and
	// planet scene already render at t_n + accumulator. Extrapolate the last
	// step's body-relative pose by the remaining fraction and evaluate the
	// parent body centre at the same render epoch, so a parked hull does not
	// trail the pad by one step of the body's orbital velocity.
	const FVector RenderRelPosM = ManualBodyState.PositionM
		+ (ManualBodyState.PositionM - PrevManualRelPosM) * T;
	FVector RenderUniPosM = UniPosM + (RenderRelPosM - ManualBodyState.PositionM);
	if (World)
	{
		if (const UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>())
		{
			const double RenderEpochSec = LastStateUniverseTimeSec + ExtrapSec;
			FCosmBodyInfo RenderBody;
			if (Orbit->GetBodyInfoAtTime(ManualBody, RenderEpochSec, RenderBody))
			{
				RenderUniPosM = RenderBody.UniPosM + RenderRelPosM;
			}
		}
	}
	FQuat RenderAttitude = ManualBodyState.Attitude;
	if (T > 0.0)
	{
		FQuat StepDelta = PrevManualAttitude.Inverse() * ManualBodyState.Attitude;
		if (StepDelta.W < 0.0)
		{
			StepDelta = FQuat(-StepDelta.X, -StepDelta.Y, -StepDelta.Z, -StepDelta.W);
		}
		const double StepAngle = StepDelta.GetAngle();
		if (StepAngle > UE_DOUBLE_SMALL_NUMBER)
		{
			const FVector Axis = StepDelta.GetRotationAxis();
			RenderAttitude = (ManualBodyState.Attitude * FQuat(Axis, StepAngle * T)).GetNormalized();
		}
	}
	SetActorLocation(Origin->ToWorldCm(RenderUniPosM));
	SetActorRotation(RenderAttitude);
	LastPublishedAttitude = GetActorQuat();
}

void AVessel::RebuildActuatorCache()
{
	CachedGimbalRangeRad = 0.0;
	CachedGimbalRateRadPerSec = 0.0;
	InstalledWheelTorqueNm = 0.0;
	InstalledWheelMomentumNms = 0.0;
	StageEngineIndices.Reset();
	GimbalMeshIndices.Reset();
	bAirBreathingStage = false;
	if (!VesselDefinition)
	{
		return;
	}
	for (const FCosmVesselPartInstance& Instance : VesselDefinition->Parts)
	{
		const UPartDefinition* Part = Instance.Part;
		if (!Part || Instance.Stage < CurrentStage)
		{
			continue;
		}
		if (Instance.Stage == CurrentStage && Part->Engine.MaxThrustN > 0.0)
		{
			StageEngineIndices.Add(static_cast<int32>(&Instance - VesselDefinition->Parts.GetData()));
			bAirBreathingStage |= Part->Engine.bAirBreathing;
		}
		if (Instance.Stage == CurrentStage && Part->Engine.MaxThrustN > 0.0 && Part->Engine.GimbalRangeDeg > 0.0)
		{
			CachedGimbalRangeRad = FMath::Max(CachedGimbalRangeRad,
				FMath::DegreesToRadians(Part->Engine.GimbalRangeDeg));
			const double RateDeg = Part->Engine.GimbalRateDegPerSec > 0.0
				? Part->Engine.GimbalRateDegPerSec : 8.0;
			CachedGimbalRateRadPerSec = FMath::Max(CachedGimbalRateRadPerSec,
				FMath::DegreesToRadians(RateDeg));
		}
		if (Part->ReactionWheelTorqueNm > 0.0)
		{
			InstalledWheelTorqueNm += Part->ReactionWheelTorqueNm;
			InstalledWheelMomentumNms += FMath::Max(Part->ReactionWheelMomentumNms, 0.0);
		}
		if (CVarActuatorTrace.GetValueOnGameThread() != 0)
		{
			UE_LOG(LogTemp, Warning,
				TEXT("CosmActuatorCache: part %s stage=%d/%d thrust=%.0f gimbalDeg=%.2f wheelNm=%.0f wheelCap=%.0f jetDirs=%d"),
				*Part->GetName(), Instance.Stage, CurrentStage, Part->Engine.MaxThrustN,
				Part->Engine.GimbalRangeDeg, Part->ReactionWheelTorqueNm,
				Part->ReactionWheelMomentumNms, Part->RcsJetDirections.Num());
		}
	}
	if (CVarActuatorTrace.GetValueOnGameThread() != 0)
	{
		UE_LOG(LogTemp, Warning,
			TEXT("CosmActuatorCache: %s parts=%d gimbalDeg=%.2f gimbalRateDeg=%.1f wheelNm=%.0f wheelCap=%.0f"),
			*GetName(), VesselDefinition->Parts.Num(),
			FMath::RadiansToDegrees(CachedGimbalRangeRad),
			FMath::RadiansToDegrees(CachedGimbalRateRadPerSec), InstalledWheelTorqueNm,
			InstalledWheelMomentumNms);
	}
	for (int32 MeshIndex = 0; MeshIndex < PartMeshPartIndices.Num(); ++MeshIndex)
	{
		const int32 Index = PartMeshPartIndices[MeshIndex];
		if (!VesselDefinition->Parts.IsValidIndex(Index)) { continue; }
		const auto& Mount = VesselDefinition->Parts[Index];
		// Single-piece aircraft keep the nozzle inside the airframe mesh; rotating
		// the whole mesh would roll the entire aircraft instead of the nozzle.
		if (Mount.Part && Mount.Stage >= CurrentStage && Mount.Part->Engine.MaxThrustN > 0.0
			&& Mount.Part->Engine.GimbalRangeDeg > 0.0 && !Mount.Part->Physics.IsAircraft())
		{
			GimbalMeshIndices.Add(MeshIndex);
		}
	}
}

void AVessel::RefreshActuatorLimits()
{
	CachedWheelTorqueNm = InstalledWheelTorqueNm;
	CachedWheelMomentumNms = InstalledWheelMomentumNms;
	if (CachedGimbalRangeRad <= 0.0)
	{
		EngineGimbalDeflectionRad = FVector::ZeroVector;
	}
	else if (EngineGimbalDeflectionRad.SizeSquared() > FMath::Square(CachedGimbalRangeRad))
	{
		EngineGimbalDeflectionRad = EngineGimbalDeflectionRad.GetClampedToMaxSize(CachedGimbalRangeRad);
	}
	// Reaction wheels are sized to the hull they steer. A wheel rated in
	// isolation saturates in milliseconds on a heavy stack, and a saturated
	// rotor produces no torque in any direction - including the one that would
	// desaturate it - so the attitude loop seizes until the slow momentum bleed
	// clears it. The installed wheel set is therefore rated for the craft's own
	// inertia: 6 rad/s^2 of angular acceleration and 1 rad/s of stored slew,
	// which is 6% of the legacy synthetic response (100 rad/s^2). Catalog
	// numbers stay as a floor for very light hulls.
	const double HullInertiaKgM2 = InertiaDiagonalLocalKgM2.GetAbsMax();
	if (CachedWheelTorqueNm > 0.0 && HullInertiaKgM2 > 0.0)
	{
		CachedWheelTorqueNm = FMath::Max(CachedWheelTorqueNm,
			HullInertiaKgM2 * CosmWheelSizingAngularAccelRadPerSec2);
		// Single-piece aircraft have no separate control-surface actuator in
		// the catalog; their command ring also stands in for sustained trim
		// authority (holding rotation on takeoff and pitch trim in a climb).
		// Four times the stored slew keeps that torque available for several
		// seconds without touching the torque cap or ordinary rockets.
		const double MomentumScale = bAircraftCraft ? 4.0 : 1.0;
		CachedWheelMomentumNms = FMath::Max(CachedWheelMomentumNms,
			HullInertiaKgM2 * CosmWheelSizingRateRadPerSec * MomentumScale);
	}
	WheelMomentumNms = WheelMomentumNms.GetClampedToMaxSize(CachedWheelMomentumNms);
}

bool AVessel::DeployParachutes()
{
	if (bBurnedOut || ChutePhase == CosmRecovery::ECosmChutePhase::Main || ParachuteAreaM2 <= 0.0
		|| Thermal.bChuteTooHot || LastAero.DynamicPressurePa > CosmRecovery::MaxChuteDynamicPressurePa)
	{
		return false;
	}
	// Each pull opens the next canopy: the drogue first, the main on the second
	// press. Automatic deployment runs the same state machine from altitude.
	const CosmRecovery::ECosmChutePhase Next =
		ChutePhase == CosmRecovery::ECosmChutePhase::Stowed
			? CosmRecovery::ECosmChutePhase::Drogue
			: CosmRecovery::ECosmChutePhase::Main;
	ChutePhase = Next;
	ChutePhaseSec = 0.0;
	if (GEngine && IsPlayerControlled())
	{
		GEngine->AddOnScreenDebugMessage(-1, 4.0f, FColor::Cyan,
			Next == CosmRecovery::ECosmChutePhase::Drogue
				? FString::Printf(TEXT("DROGUE DEPLOYED  %.0f m2"),
					ParachuteAreaM2 * CosmRecovery::DrogueAreaFraction)
				: FString::Printf(TEXT("MAIN CHUTE DEPLOYED  %.0f m2"), ParachuteAreaM2));
	}
	return true;
}

double AVessel::RecoveryAltitudeM(const FCosmBodyInfo& Body, double DatumAltitudeM) const
{
	const double GroundM = bGroundContactValid && GroundContactBody == Body.Handle
		? GroundContactRadiusM - Body.SurfaceRadiusM : Body.SeaLevelM;
	return DatumAltitudeM - GroundM - GetGroundContactReachM();
}

void AVessel::AdvanceChuteDeployment(
	double AltitudeAglM, double VerticalSpeedMps, double DynamicPressurePa, double DeltaSeconds)
{
	if (bBurnedOut || ParachuteAreaM2 <= 0.0 || Thermal.bChuteTooHot || DeltaSeconds <= 0.0)
	{
		return;
	}
	ChutePhaseSec += DeltaSeconds;
	const CosmRecovery::ECosmChutePhase Next = CosmRecovery::NextChutePhase(
		ChutePhase, AltitudeAglM, VerticalSpeedMps, DynamicPressurePa, ChutePhaseSec);
	if (Next != ChutePhase)
	{
		ChutePhase = Next;
		ChutePhaseSec = 0.0;
		if (GEngine && IsPlayerControlled())
		{
			GEngine->AddOnScreenDebugMessage(-1, 4.0f, FColor::Cyan,
				Next == CosmRecovery::ECosmChutePhase::Drogue
					? TEXT("CHUTE: drogue out") : TEXT("CHUTE: main out"));
		}
	}
}

double AVessel::GetEffectiveParachuteAreaM2() const
{
	return CosmRecovery::ChuteAreaM2(ChutePhase, ParachuteAreaM2, ChutePhaseSec);
}

void AVessel::RebuildRecoveryCache()
{
	ParachuteAreaM2 = 0.0;
	ActiveLegCount = 0;
	LegTipLocalM.Reset();
	LegTipPartIndex.Reset();
	bAircraftCraft = false;
	bAircraftGear = false;
	bAircraftFCS = false;
	AircraftGearStancePitchRad = 0.0;
	AircraftGearRollingFriction = 0.04;
	AircraftGearBrakeFriction = 0.35;
	AircraftGearWheelRadiusM = 0.28;
	AircraftGearPointsLocalM.Reset();
	AircraftGearUpLocalM.Reset();
	AircraftGearAxleLocalM.Reset();
	AircraftGearStrutLengthM.Reset();
	// Distance from the reference origin down to the lowest non-leg hull proxy.
	// A surviving staged hull keeps its origin at the old stack base, so all of
	// its active parts sit ABOVE the origin and this value is legitimately
	// negative; clamping it to zero made analytic contact treat the empty origin
	// as a belly collider metres below the actual engines.
	BellyClearanceM = -TNumericLimits<double>::Max();
	if (VesselDefinition)
	{
		for (const FCosmVesselPartInstance& Instance : VesselDefinition->Parts)
		{
			const UPartDefinition* Part = Instance.Part;
			if (!Part || Instance.Stage < CurrentStage)
			{
				continue;
			}
			if (Part->bParachute)
			{
				ParachuteAreaM2 += FMath::Max(Part->ParachuteDragAreaM2, 0.0);
			}
			if (Part->Physics.IsAircraft())
			{
				bAircraftCraft = true;
				const FCosmPartAircraftSpec& Ac = Part->Physics.Aircraft;
				if (Ac.bFlightControlSurfaces) { bAircraftFCS = true; }
				AircraftGearRollingFriction = FMath::Max(0.0, Ac.LandingGearRollingFriction);
				AircraftGearBrakeFriction = FMath::Max(0.0, Ac.LandingGearBrakeFriction);
				AircraftGearWheelRadiusM = FMath::Clamp(Ac.LandingGearWheelRadiusM, 0.05, 1.5);
				if (!Ac.LandingGearPointsM.IsEmpty())
				{
					bAircraftGear = true;
					const TArray<FVector>& Points = Ac.LandingGearPointsM;
					int32 NoseIndex = 0;
					for (int32 Index = 1; Index < Points.Num(); ++Index)
					{
						if (Points[Index].Z > Points[NoseIndex].Z) { NoseIndex = Index; }
					}
					FVector MainSum = FVector::ZeroVector;
					int32 MainCount = 0;
					for (int32 Index = 0; Index < Points.Num(); ++Index)
					{
						if (Index == NoseIndex) { continue; }
						MainSum += Points[Index];
						++MainCount;
					}
					if (MainCount > 0)
					{
						const FVector Main = MainSum / static_cast<double>(MainCount);
						const double DeltaZ = Points[NoseIndex].Z - Main.Z;
						if (DeltaZ > 0.1)
						{
							// Flat-ground stance: nose and main wheels share one height.
							// tan(theta) = (X_main - X_nose) / (Z_nose - Z_main), nose-up > 0.
							AircraftGearStancePitchRad = FMath::Clamp(
								FMath::Atan2(Main.X - Points[NoseIndex].X, DeltaZ), -0.35, 0.35);
						}
					}
					const int32 PartIndex = static_cast<int32>(&Instance - VesselDefinition->Parts.GetData());
					const FQuat PartRot = Instance.RelTransform.GetRotation().GetNormalized();
					const FVector PartUp = PartRot.GetAxisX();
					const FVector PartAxle = PartRot.GetAxisY();
					for (const FVector& Point : Points)
					{
						const FVector Tip = Instance.RelTransform.GetLocation() * 0.01
							+ PartRot.RotateVector(Point);
						LegTipLocalM.Add(Tip);
						LegTipPartIndex.Add(PartIndex);
						++ActiveLegCount;
						if (!AircraftGearPointsLocalM.Contains(Tip))
						{
							AircraftGearPointsLocalM.Add(Tip);
							AircraftGearUpLocalM.Add(PartUp);
							AircraftGearAxleLocalM.Add(PartAxle);
							// Nose gear (forward of the wing) has the longer strut.
							AircraftGearStrutLengthM.Add(Point.Z > 2.0 ? 1.00 : 0.60);
						}
					}
				}
			}
			if (Part->bLandingLeg)
			{
				++ActiveLegCount;
				// The leg swings around its top pivot; customization angle 0 keeps
				// the original straight foot position along -Z.
				const FVector FootLocalM = CosmDeployedLegFootLocalM(
					Instance.Customization, Part->Physics.GetProxyExtentM().Z, CosmRecovery::LegStrokeM);
				const FVector Tip = Instance.RelTransform.GetLocation() * 0.01
					+ Instance.RelTransform.GetRotation().RotateVector(FootLocalM);
				LegTipLocalM.Add(Tip);
				LegTipPartIndex.Add(&Instance - VesselDefinition->Parts.GetData());
			}
			else
			{
				const FVector Axis = Instance.RelTransform.GetRotation().UnrotateVector(FVector::UpVector);
				const double HalfHeight = Part->Physics.IsHullShaped()
					? Part->Physics.HullSupportM(-Axis) : (Axis.GetAbs() | Part->Physics.GetProxyExtentM());
				BellyClearanceM = FMath::Max(BellyClearanceM, HalfHeight - Instance.RelTransform.GetLocation().Z * 0.01);
			}
		}
	}
	if (BellyClearanceM < -1.0e30)
	{
		BellyClearanceM = 0.0;
	}
	if (ParachuteAreaM2 <= 0.0)
	{
		ChutePhase = CosmRecovery::ECosmChutePhase::Stowed;
		ChutePhaseSec = 0.0;
	}
	if (VesselDefinition)
	{
		BuildHullContactCache(*VesselDefinition, CurrentStage,
			HullContactCornersLocalM, HullContactMaterial, LegContactMaterial);
		double LowestCornerZ = TNumericLimits<double>::Max();
		for (const FVector& Corner : HullContactCornersLocalM)
		{
			LowestCornerZ = FMath::Min(LowestCornerZ, Corner.Z);
		}
		if (LowestCornerZ == TNumericLimits<double>::Max()) { LowestCornerZ = 0.0; }
		HullContactMarginM = FMath::Max(0.0, GroundContactClearanceM + LowestCornerZ);
		SelectHullSupportPoints(HullContactCornersLocalM, FVector::UpVector, FQuat::Identity,
			0.0, HullContactPointsLocalM);
	}
	else
	{
		HullContactCornersLocalM.Reset();
		HullContactPointsLocalM.Reset();
		HullContactPointsLocalM.Add(FVector::ZeroVector);
		HullContactMarginM = 0.0;
		HullContactMaterial = FCosmContactMaterial();
		LegContactMaterial = FCosmContactMaterial();
	}
}

void AVessel::RefreshThermalGauges()
{
	HeatTempK = Thermal.CriticalK;
	HullMaxTemperatureK = Thermal.LimitK;
	HeatShieldCoverage = Thermal.ShieldCoverage();
	HeatFluxWm2 = Thermal.PeakFluxWm2;
	AblatedMassKg = Thermal.TotalLossKg;
}

void AVessel::RebuildThermalMass()
{
	BuildMassDistributions();
	UpdatePhysicsMass();
	// The host caches the combined centre and inertia using the guest's live moments.
	if (AVessel* Host = DockHost.Get()) { Host->UpdatePhysicsMass(); }
}

void AVessel::RestoreThermal(const TArray<FCosmPartHeat>& Parts, double LegacyK, double LegacyLossKg)
{
	if (!VesselDefinition) { return; }
	Thermal.Configure(*VesselDefinition, AeroParts, Parts, LegacyK, LegacyLossKg);
	RefreshThermalGauges();
	RebuildThermalMass();
}

void AVessel::ApplyAblation(double FluxWm2, double DeltaSeconds)
{
	if (DeltaSeconds <= 0.0 || !FMath::IsFinite(FluxWm2) || !VesselDefinition) { return; }
	Thermal.Ablate(FluxWm2, DeltaSeconds);
	if (Thermal.TotalLossKg != AblatedMassKg)
	{
		RefreshThermalGauges();
		RebuildThermalMass();
	}
}

void AVessel::AdvanceThermal(const FCosmAirSample& Air, const FVector& AirRelativeLocalMps, double ElapsedSec)
{
	FCosmAeroFlow Flow;
	Flow.VelocityMps = AirRelativeLocalMps;
	AdvanceThermalFlow(Air, Flow, GetPhysicsAttitude(), ElapsedSec);
}

void AVessel::AdvanceThermalFlow(const FCosmAirSample& Air, const FCosmAeroFlow& Flow, const FQuat& Attitude, double ElapsedSec)
{
	if (!VesselDefinition || ElapsedSec <= 0.0) { return; }
	ThermalFailureDelaySec = FMath::Max(0.0, ThermalFailureDelaySec - ElapsedSec);
	// Sample eclipse geometry at most every quarter of a universe second in
	// normal flight. Re-evaluate the air and local attitude every physics step.
	FCosmThermalEnvironment Environment = FCosmThermalEnvironment::FromAir(Air);
	const double Epoch = LastStateUniverseTimeSec;
	if (LastSunSampleSec < 0.0 || Epoch < LastSunSampleSec || Epoch - LastSunSampleSec >= 0.25
		|| FVector::DistSquared(UniPosM, LastSunSamplePosM) > FMath::Square(10000.0))
	{
		if (const UCosmOrbitSubsystem* Orbit = GetWorld() ? GetWorld()->GetSubsystem<UCosmOrbitSubsystem>() : nullptr)
		{
			SunSampleWorld = FCosmThermalEnvironment::Sample(*Orbit, UniPosM, FQuat::Identity, Epoch, Air);
			LastSunSampleSec = Epoch;
			LastSunSamplePosM = UniPosM;
		}
	}
	Environment.ToSunLocal = Attitude.UnrotateVector(SunSampleWorld.ToSunLocal);
	Environment.SolarFluxWm2 = SunSampleWorld.SolarFluxWm2;
	Thermal.StepFlow(AeroParts, StructureGraph, Air, Flow, Environment, ElapsedSec, StageFuelKg);
	const bool bBurned = Thermal.TotalLossKg != AblatedMassKg;
	RefreshThermalGauges();
	if (bBurned)
	{
		RebuildThermalMass();
	}
}

bool AVessel::TryThermalFailure()
{
	if (bBurnedOut || ThermalFailureDelaySec > 0.0 || HeatTempK <= HullMaxTemperatureK
		|| CVarHeatDamage.GetValueOnGameThread() == 0 || !VesselDefinition || IsDocked()) { return false; }
	// Permit another cut after the assembly settles. A promoted brace can
	// retain the part but cannot insulate it from continued overheating.
	ThermalFailureDelaySec = 1.0;
	ResolveStructuralFailure(true);
	return true;
}

FCosmActuatorAuthority AVessel::BuildActuatorAuthority() const
{
	FCosmActuatorInputs Inputs;
	Inputs.ThrustN = LastHostEngineThrustN;
	Inputs.ThrustArmM = StageThrustCenterLocalM - CenterOfMassLocalM;
	Inputs.GimbalRangeRad = CachedGimbalRangeRad;
	if (bRcsEnabled)
	{
		Inputs.Jets = RcsJets;
	}
	Inputs.CenterOfMassM = CenterOfMassLocalM;
	Inputs.StageFuelKg = StageFuelKg;
	Inputs.CurrentStage = CurrentStage;
	Inputs.WheelTorqueNm = CachedWheelTorqueNm;
	Inputs.WheelMomentumCapacityNms = CachedWheelMomentumNms;
	Inputs.WheelMomentumNms = WheelMomentumNms;
	Inputs.bPowered = HasElectricalPower();
	return CosmActuators::ComputeAuthority(Inputs);
}

void AVessel::AttachSignalTestAntenna()
{
	if (bHasSignalTestAntenna || !SceneRoot)
	{
		return;
	}
	const UPartDefinition* Mast = CosmPartCatalog::CreatePart(this, TEXT("antenna_omni"));
	UStaticMesh* Mesh = Mast ? Mast->Visual.Mesh.LoadSynchronous() : nullptr;
	const bool bAuthoredMast = Mesh != nullptr;
	if (!Mesh) { Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder")); }
	if (!Mesh) { return; }
	USceneComponent* AttachParent = SceneRoot.Get();
	UStaticMeshComponent* Antenna = NewObject<UStaticMeshComponent>(
		this, TEXT("SignalTestAntenna"));
	Antenna->SetMobility(EComponentMobility::Movable);
	Antenna->SetStaticMesh(Mesh);
	Antenna->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Antenna->SetGenerateOverlapEvents(false);
	Antenna->SetCastShadow(true);
	Antenna->RegisterComponent();
	Antenna->AttachToComponent(
		AttachParent, FAttachmentTransformRules::KeepRelativeTransform);
	// A small cyan dish/mast on the side of the stock rocket; visual only, it
	// never enters UVesselDefinition, mass, staging or the VAB part count.
	Antenna->SetRelativeLocation(bAuthoredMast ? FVector(0.0, 92.0, 300.0) : FVector(0.0, 220.0, 300.0));
	Antenna->SetRelativeScale3D(FVector(0.28, 0.28, 1.6));
	if (bAuthoredMast)
	{
		Antenna->SetMaterial(0, Mast->Visual.Material.LoadSynchronous());
	}
	else if (UMaterialInterface* Base = LoadObject<UMaterialInterface>(
		nullptr,
		TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")))
	{
		if (UMaterialInstanceDynamic* MID =
			UMaterialInstanceDynamic::Create(Base, Antenna))
		{
			MID->SetVectorParameterValue(
				TEXT("Color"), FLinearColor(0.10f, 0.78f, 1.0f, 1.0f));
			Antenna->SetMaterial(0, MID);
		}
	}
	SignalTestAntennaMesh = Antenna;
	bHasSignalTestAntenna = true;
}

FCosmAntennaSpec AVessel::GetSignalTestAntennaSpec() const
{
	FCosmAntennaSpec Spec;
	Spec.Band = TEXT("X");
	Spec.FrequencyHz = 8.4e9;
	Spec.TxPowerW = 100.0;
	Spec.TxGainDbi = 35.0;
	Spec.RxGainDbi = 35.0;
	Spec.NoiseFigureDb = 2.0;
	Spec.BandwidthHz = 5.0e6;
	Spec.RequiredSnrDb = 3.0;
	Spec.bCanRelay = true;
	Spec.MaxRangeM = 5.0e9;
	return Spec;
}

void AVessel::InitializeInUniverse(
	const FVector& InUniPosM, const FVector& InUniVelMps,
	double InStateTimeSec)
{
	UniPosM = InUniPosM;
	UniVelMps = InUniVelMps;

	UWorld* World = GetWorld();
	UCosmTimeSubsystem* Time = World
		? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	LastStateUniverseTimeSec = InStateTimeSec >= 0.0
		? InStateTimeSec
		: (Time ? Time->GetUniverseTime() : 0.0);
	LastElectricalEpochSec = LastStateUniverseTimeSec;
	SyncManualFrameFromUniverse();

	if (World)
	{
		if (UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>())
		{
			SetActorLocation(Origin->ToWorldCm(UniPosM));
		}
	}
}

void AVessel::SetDeepSpacePointMass(bool bEnabled)
{
	COSM_ARCH_SCOPE_CAT(TEXT("SetDeepSpacePointMass"), TEXT("Vessel"));
	if (bDeepSpacePointMass == bEnabled)
	{
		return;
	}
	bDeepSpacePointMass = bEnabled;

	// The orbit is analytic while point-mass; collision and rigid-body physics
	// are removed. The mesh stays visible as the point marker so the camera and
	// the player keep their spatial reference during a high-warp coast.
	if (BodyMesh)
	{
		BodyMesh->SetSimulatePhysics(false);
	}
	SetActorEnableCollision(!bEnabled);
	if (bEnabled)
	{
		RcsPlumes.Reset();
		EnginePlumes.Reset();
	}
}

static TAutoConsoleVariable<int32> CVarCosmDrawAero(TEXT("cosm.Vessel.DrawAero"), 0,
		TEXT("Show aerodynamic directions at the force-weighted centre: 1 = cyan drag/yellow lift, 2 = aircraft components, 3 = part forces and mass centres, 4 = detailed part vectors."));

void AVessel::Tick(float DeltaTime)
{
	COSM_LIVE(Vessel);
	Super::Tick(DeltaTime);
	FCosmPerfDurationScope PerfTick(GetVesselPerfMetrics().TickMs);
	CosmPerf::AddCounter(GetVesselPerfMetrics().TickCount);
	// After a fracture, follow the surviving hull for a while: the reported symptom is
	// that it stops behaving like a body, and one snapshot cannot show that.
	const double TraceNowSec = GetWorld() ? GetWorld()->GetTimeSeconds() : -1.0;
	if (SurvivorTraceUntilSec > 0.0 && TraceNowSec >= SurvivorTraceNextSec)
	{
		if (TraceNowSec > SurvivorTraceUntilSec)
		{
			SurvivorTraceUntilSec = -1.0;
		}
		else
		{
			SurvivorTraceNextSec = TraceNowSec + 1.0;
			DumpSurvivorState(TEXT("trace"));
		}
	}

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
	UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>();
	if (!Origin || !Orbit || !Time)
	{
		return;
	}

	if (DockHost.IsValid())
	{
		const double PreviousEpoch = LastTickUniverseTimeSec;
		UpdateFlightVapor(false);
		FollowDockHost();
		FCosmBodyInfo DockBody;
		if (PreviousEpoch >= 0.0 && Orbit->GetBodyInfoAtTime(GetVelocityReferenceBody(), GetStateUniverseTimeSec(), DockBody))
		{
			const FVector R = UniPosM - DockBody.UniPosM;
			BodyAngularVelocity = DockHost->BodyAngularVelocity;
			const FVector AirVel = CVarSurfaceCorotation.GetValueOnGameThread() != 0
				? UniVelMps - FVector::CrossProduct(BodyAngularVelocity, R) : UniVelMps;
			const auto Air = DockBody.SampleAir(R.Size() - DockBody.SurfaceRadiusM);
			const FQuat Attitude = GetPhysicsAttitude();
			const double Elapsed = GetStateUniverseTimeSec() - PreviousEpoch;
			if (DockHost->IsOnRails() && Elapsed > 0.0)
			{
				AdvanceOrbitalThermal(*Orbit, DockHost->RailsParent, DockHost->RailsElements, PreviousEpoch, Elapsed);
			}
			else
			{
				const auto Flow = MakeAeroFlow(Air, AirVel, Attitude, CenterOfMassLocalM, GetWetMassKg(), 0.0);
				AdvanceThermalFlow(Air, Flow, Attitude, Elapsed);
			}
		}
		LastTickUniverseTimeSec = GetStateUniverseTimeSec();
		AdvanceElectricalBus(Time->GetUniverseTime());
		const double DockVisualTimeSec = World->GetTimeSeconds();
		if (DockHost->IsOnRails() || DockHost->GetThrottle() <= 0.0)
		{
			EnginePlumes.Reset();
		}
		else
		{
			UpdateEngineVisuals(DockVisualTimeSec);
		}
		if (RcsGlow.IsEmpty() || !bRcsEnabled)
		{
			RcsPlumes.Reset();
		}
		else
		{
			UpdateRcsVisuals(DockVisualTimeSec);
		}
		return;
	}

	if (bLastPerfOnRails != bOnRails)
	{
		bLastPerfOnRails = bOnRails;
		CosmPerf::AddCounter(GetVesselPerfMetrics().ModeTransitionCount);
		CosmPerf::AddEvent(bOnRails
			? GetVesselPerfMetrics().RailsEvent
			: GetVesselPerfMetrics().ManualEvent);
	}

	if (CosmCheats::bInfiniteFuel)
	{
		for (int32 Index = 0; Index < StageFuelKg.Num(); ++Index)
		{
			StageFuelKg[Index] = Stats.StageFuelCapacityKg.IsValidIndex(Index)
				? Stats.StageFuelCapacityKg[Index] : 0.0;
		}
		FuelKg = GetTotalActiveFuelKg();
		UpdatePhysicsMass();
	}

	// Resolve the player and automation inputs once before integrating fuel and thrust.
	const double AuxiliaryThrottle = AutomationCommand.ThrottleAxis != 0.0f
		? AutomationCommand.ThrottleAxis : VirtualThrottleAxis;
	Throttle = AutomationCommand.ThrottleTarget ? FMath::Clamp(*AutomationCommand.ThrottleTarget, 0.0, 1.0) : FMath::Clamp(
		Throttle + (ThrottleRate + AuxiliaryThrottle)
			* static_cast<double>(DeltaTime) * 0.8,
		0.0, 1.0);
	if (!CanOperateAfterDamage()) { CutThrottle(); StopRcs(); SetAutomationCommand({}); }
	// Universe state is authoritative; the actor transform is only a view of it.
	// (Rails write UniPosM in AdvanceRails, manual flight writes it in the
	// integrator. Never read it back from the UE origin-shifted transform.)

	// SOI + altitude above its surface.
	const double StateTimeSec = LastStateUniverseTimeSec >= 0.0 ? LastStateUniverseTimeSec : Time->GetUniverseTime();
	SoiBody = Orbit->FindSOIBodyAtTime(UniPosM, StateTimeSec);
	FCosmBodyInfo Info;
	const bool bHasBody = Orbit->GetBodyInfoAtTime(SoiBody, StateTimeSec, Info);
	const double SurfaceR = bHasBody ? Info.SurfaceRadiusM : 0.0;
	const double AtmTop = bHasBody ? Info.AtmosphereTopM : 0.0;
	// Keep the body spin authoritative on every tick, including the first tick
	// of a newly staged hull (the scene subsystem only pushes spin once per
	// frame to actors already present). A zero spin on a rotating pad made the
	// first ground-contact sample see the whole surface velocity as a crash.
	const IConsoleVariable* RotationCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.PlanetRotation"));
	const bool bPlanetSpinEnabled = !RotationCVar || RotationCVar->GetInt() != 0;
	BodyAngularVelocity = (bPlanetSpinEnabled && bHasBody
		&& FMath::Abs(Info.RotationPeriodSec) > UE_KINDA_SMALL_NUMBER)
		? FCosmBodyFrame::AngularVelocityRadPerSec(Info.RotationPeriodSec, Info.AxialTiltDeg)
		: FVector::ZeroVector;
	// Altitude is measured at the wet centre of mass for a manual body: a
	// surviving staged parent keeps its reference origin at the old stack base.
	const double AltM = bHasBody
		? (bOnRails
			? FVector::Dist(UniPosM, Info.UniPosM)
			: (ManualBodyState.PositionM
				+ ManualBodyState.Attitude.RotateVector(CenterOfMassLocalM)).Size())
			- SurfaceR
		: 0.0;
	const bool bPlayerControlled = IsPlayerControlled();
	if (!bPlayerControlled)
	{
		// Held translation is pilot input only; EVA, map view and vessel
		// switches must never leave the previous hull thrusting sideways.
		RcsTranslationInput = FVector::ZeroVector;
	}

	// A detached stage landing away from the player still needs a ground plane:
	// the player controller only feeds contact to its own vessel. Sample the
	// planet surface here while a background manual body is near the ground so
	// the analytic contact path and the near-surface Chaos compound can engage.
	if (!bOnRails && !bPlayerControlled && !bLandedSleep && ManualBody.IsValid())
	{
		FCosmBodyInfo ManualInfo;
		if (Orbit->GetBodyInfoAtTime(ManualBody, StateTimeSec, ManualInfo) && ManualInfo.bHasSurface)
		{
			const double GroundAltM = ManualBodyState.PositionM.Size() - ManualInfo.SurfaceRadiusM;
			if (GroundAltM < 30000.0)
			{
				RefreshBackgroundGroundContact(ManualInfo, StateTimeSec, GroundAltM);
			}
		}
	}

	UpdateModes(AltM, AtmTop);
	if (bPlayerControlled)
	{
		UpdateCameraForAltitude(AltM);
	}

	// Manual physics may run at a fine 1x..4x, never at a rail-only warp.
	// If the SOI/atmosphere transition dropped us out of rails during a high
	// warp, clamp immediately; otherwise the universe time races ahead of the
	// manual integrator and the orbit appears to decay into the planet.
	// Ground rest is the exception: the body-relative rest state is safe and
	// the per-planet policy allows up to the ground cap.
	if (!bOnRails && (bPlayerControlled || bRemoteControlActive)
		&& Time->GetEffectiveWarpRate() > 4.01)
	{
		if (IsRestingOnGround(Info))
		{
			// Freeze the manual integrator while the planet is advanced under
			// the craft; throttle in IntegrateManualFlight wakes it. A craft on
			// launch-pad support is about to fly, and sleeping it would put its
			// rest state on a body-fixed anchor that the pad radius disagrees with.
			bLandedSleep = true;
		}
		else
		{
			Time->SetWarpIndex(3);
		}
	}

	if (bOnRails)
	{
		ManualBodyState.AngularVelocityLocalRadPerSec = FVector::ZeroVector;
		ThrustTorqueLocalNm = FVector::ZeroVector;
		UpdateEngineGimbal(FMath::Min(static_cast<double>(DeltaTime), 0.1));
		LastAero = {};
		AdvanceRails();
		// UpdateModes ran before AdvanceRails, so its altitude was one rail
		// epoch stale. Check the freshly advanced state here as well: when the
		// boundary event stops the clock exactly at the atmosphere edge (or an
		// SOI re-root lands inside one), the vessel must drop to manual before
		// the next high-warp step can carry it across the atmosphere.
		if (bOnRails)
		{
			FCosmBodyInfo PostInfo;
			bool bPostPeriapsisSafe = false;
			double PostAltM = 0.0;
			if (RailsParent.IsValid()
				&& Orbit->GetBodyInfoAtTime(RailsParent, LastStateUniverseTimeSec, PostInfo)
				&& PostInfo.bHasSurface && PostInfo.GM > 0.0)
			{
				PostAltM = FVector::Dist(UniPosM, PostInfo.UniPosM) - PostInfo.SurfaceRadiusM;
				const double PeRadiusM = RailsElements.SemiMajorAxisM
					* (1.0 - RailsElements.Eccentricity);
				bPostPeriapsisSafe = PeRadiusM - PostInfo.SurfaceRadiusM
					> PostInfo.AtmosphereTopM + LeaveRailsMarginM;
			}
			else if (RailsParent.IsValid()
				&& Orbit->GetBodyInfoAtTime(RailsParent, LastStateUniverseTimeSec, PostInfo)
				&& PostInfo.GM > 0.0 && !PostInfo.bHasSurface)
			{
				// A central star has no terrain or atmosphere to enter; its
				// analytic conic stays valid after an SOI re-root. Without this
				// the surface-only guard below drops heliocentric orbits to
				// manual at high warp, leaving the auto transfer unable to
				// wait for its next node on rails.
				PostAltM = TNumericLimits<double>::Max();
				bPostPeriapsisSafe = true;
			}
			if (!RailsParent.IsValid()
				|| (PostAltM < PostInfo.AtmosphereTopM + LeaveRailsMarginM && !bPostPeriapsisSafe))
			{
				bAutoWarpRails = false;
				Time->SetWarpIndex(0);
				LeaveRailsNow();
			}
		}
		// Arm the clock stop for the next atmosphere-boundary crossing after
		// the rail state (and any SOI re-root) has been brought to this epoch.
		if (bOnRails)
		{
			UpdateWarpBoundaryEvent();
		}
		// SAS is attitude-only, so it is safe while the orbit is analytic. The
		// map possesses the map pawn and drives the vessel through remote
		// control; without this branch T did nothing until returning to flight.
		if (bOnRails && (bPlayerControlled || bRemoteControlActive))
		{
			ApplySas(FMath::Min(static_cast<double>(DeltaTime), 0.1));
		}
		// If AdvanceRails dropped a radial/parabolic SOI crossing onto the manual
		// integrator it stops at the crossing epoch; let the next manual tick
		// measure the remaining universe-time gap from there instead of skipping it.
		LastTickUniverseTimeSec = bOnRails ? Time->GetUniverseTime() : LastStateUniverseTimeSec;
	}
	else
	{
		// Pick up any external actor rotation (scripts, save restore, tests)
		// before feeding the fixed-step solver. Our own interpolated render pose
		// is ignored by this check because LastPublishedAttitude tracks it.
		if (!bChaosSurfaceActive)
		{
			AdoptExternalActorAttitude();
		}
		// Near a planet the fine 1x..4x range keeps the real double-precision
		// physics integrator active. Advance by the universe-time delta that
		// actually elapsed since the previous manual frame, so a manual parent
		// and a rails child stay on the same clock even when a control key
		// changes modes mid-frame.
		double PhysicsDelta = static_cast<double>(DeltaTime) * FMath::Clamp(
			Time->GetEffectiveWarpRate(), 1.0, 4.0);
		if (LastTickUniverseTimeSec >= 0.0)
		{
			PhysicsDelta = FMath::Clamp(
				Time->GetUniverseTime() - LastTickUniverseTimeSec, 0.0, 1.0);
		}
		LastTickUniverseTimeSec = Time->GetUniverseTime();

		// A streamed collision tile can disappear or be replaced after entry.
		// Fall back to the analytic solver in this same tick if support is lost.
		const bool bCanUseChaos = ShouldUseChaosSurface();
		if (bChaosSurfaceActive && (!bCanUseChaos || bChaosAssemblyDirty))
		{
			ExitChaosSurface();
		}
		if (!bChaosSurfaceActive)
		{
			if (bCanUseChaos)
			{
				// Arm for one tick first: the PQS collision twin is kinematic and
				// its surface velocity is only established on its first physics
				// step. Creating the Chaos body on that same frame would make
				// it hit a temporarily zero-velocity terrain at co-rotation speed.
				if (bChaosEntryArmed)
				{
					bChaosEntryArmed = false;
					EnterChaosSurface();
				}
				else
				{
					bChaosEntryArmed = true;
				}
			}
			else
			{
				bChaosEntryArmed = false;
			}
		}
		if (bChaosSurfaceActive)
		{
			TickChaosSurface(PhysicsDelta);
		}
		else
		{
			const bool bFixedStep = CVarRigidBodyFixedStep.GetValueOnGameThread() != 0;
			const int32 Steps = ManualStepClock.Advance(PhysicsDelta);
			for (int32 Step = 0; Step < Steps; ++Step)
			{
				IntegrateManualFlight(ManualStepClock.StepSec);
			}
			if (!bFixedStep)
			{
				// Rollback path: pre-S24 behaviour integrates the sub-step remainder
				// immediately instead of queuing it for render interpolation.
				const double Remainder = ManualStepClock.GetPendingSec();
				if (Remainder > UE_DOUBLE_SMALL_NUMBER)
				{
					IntegrateManualFlight(Remainder);
				}
				ManualStepClock.AccumulatorSec = 0.0;
			}
			// Torque mode steers inside IntegrateManualFlight, at the physics step.
			// The kinematic path stays as the fallback and as the rails behaviour.
			if (!bTorqueAttitude
				&& (bPlayerControlled || bRemoteControlActive || !AutomationCommand.GuidanceDirection.IsNearlyZero()))
			{
				ApplySas(FMath::Min(PhysicsDelta, 0.1));
			}
			if (bFixedStep)
			{
				ManualRenderAlpha = ManualStepClock.GetAlpha();
				if (!bLandedSleep)
				{
					PublishManualRenderTransform(ManualRenderAlpha);
				}
			}
			else
			{
				ManualRenderAlpha = 0.0;
				PrevManualRelPosM = ManualBodyState.PositionM;
				PrevManualAttitude = ManualBodyState.Attitude;
				if (!bLandedSleep)
				{
					PublishManualRenderTransform(0.0);
				}
			}
		}
	}

	if (!bOnRails && !bPlayerControlled && !bRemoteControlActive && bDetachedRigidBody
		&& !bLandedSleep && bHasBody && Info.bHasSurface)
	{
		// A wreck that has stopped sliding/rolling on the ground settles into the
		// same body-fixed sleep as a parked craft, so it stops costing physics
		// substeps and stops receiving crash re-triggers from contact chatter.
		const FVector SurfaceRelVel = ManualBodyState.LinearVelocityMps
			- FVector::CrossProduct(BodyAngularVelocity, ManualBodyState.PositionM);
		const bool bSettled = bTouchingTerrain
			&& SurfaceRelVel.SizeSquared() < 2.25
			&& ManualBodyState.AngularVelocityLocalRadPerSec.SizeSquared() < 0.0625;
		const double SimDt = static_cast<double>(DeltaTime)
			* FMath::Clamp(Time->GetEffectiveWarpRate(), 1.0, 4.0);
		if (bSettled)
		{
			DetachedRestTimeSec += SimDt;
			if (DetachedRestTimeSec >= 2.5)
			{
				bLandedSleep = true;
				DeactivateDetachedRigidBody();
				UE_LOG(LogTemp, Display,
					TEXT("CosmDetached: %s settled on %s and went to sleep"),
					*GetName(), *Info.Name.ToString());
			}
		}
		else
		{
			DetachedRestTimeSec = 0.0;
		}
	}

	AdvanceElectricalBus(Time->GetUniverseTime());
	if (!DockHost.IsValid() && !DockedHulls.IsEmpty())
	{
		SettleDockedResourceTransfer();
	}

	const int32 DrawAeroMode = (bPlayerControlled && !bOnRails) ? CVarCosmDrawAero.GetValueOnGameThread() : 0;
	UpdateFlightVapor(bPlayerControlled && !bOnRails && !bLandedSleep && !IsHidden());
	if (DrawAeroMode >= 3 && !IsHidden()) { DrawPartLoads(DrawAeroMode); }
	if (DrawAeroMode > 0 && !IsHidden() && LastAero.DynamicPressurePa > 0.0)
	{
		const FVector At = GetActorLocation() + GetActorQuat().RotateVector(LastAero.CenterOfPressureLocalM * 100.0);
		auto DrawDirection = [&](const FVector& Axis, FColor Color)
		{
			if (Axis.IsNearlyZero()) { return; }
			DrawDebugDirectionalArrow(World, At, At + GetActorQuat().RotateVector(Axis) * 500.0,
				80.0f, Color, false, 0.0f, SDPG_Foreground, 2.0f);
		};
		DrawDirection(LastAero.DragDirLocal, FColor::Cyan);
		DrawDirection(LastAero.LiftDirLocal, FColor::Yellow);
		if ((DrawAeroMode == 2 || (DrawAeroMode >= 3 && AeroParts.Num() == 1)) && LastAero.AircraftLoads.Num() > 0)
		{
			// Per-component / per-hull loads: each modeled surface pushes at its
			// own aero centre; colour runs blue (light) -> red (heaviest).
			double MaxCompN = 1.0;
			for (const FCosmAeroComponentLoad& Load : LastAero.AircraftLoads)
			{
				MaxCompN = FMath::Max(MaxCompN, Load.ForceLocalN.Size());
			}
			const FQuat AircraftAttitude = GetActorQuat();
			for (const FCosmAeroComponentLoad& Load : LastAero.AircraftLoads)
			{
				const double MagN = Load.ForceLocalN.Size();
				if (MagN < 1.0) { continue; }
				const float LoadFrac = static_cast<float>(FMath::Clamp(FMath::Sqrt(MagN / MaxCompN), 0.0, 1.0));
				const FColor LoadColor(
					static_cast<uint8>(FMath::Lerp(90.0f, 255.0f, LoadFrac)),
					static_cast<uint8>(FMath::Lerp(180.0f, 70.0f, LoadFrac)),
					static_cast<uint8>(FMath::Lerp(255.0f, 60.0f, LoadFrac)), 255);
				const FVector ArrowOrigin = GetActorLocation() + AircraftAttitude.RotateVector(Load.PointLocalM * 100.0);
				const FVector LoadDir = AircraftAttitude.RotateVector(Load.ForceLocalN.GetSafeNormal());
				const float LenCm = static_cast<float>(60.0 + 420.0 * LoadFrac);
				DrawDebugDirectionalArrow(World, ArrowOrigin, ArrowOrigin + LoadDir * LenCm, 34.0f, LoadColor,
					false, 0.0f, SDPG_Foreground, 3.0f);
				if (DrawAeroMode != 2) { continue; }
				DrawDebugString(World, ArrowOrigin + LoadDir * (LenCm + 18.0f),
					FString::Printf(TEXT("%s %.0f kN"), *Load.Name.ToString(), MagN / 1000.0),
					nullptr, LoadColor, 0.0f, false, 0.55f);
			}
		}
	}

	// Weld-spring visual flex is only visible on the controlled ship; skip it
	// for background vessels to keep multi-vessel saves cheap.
	if (bPlayerControlled)
	{
		const FVector ForceLocal =
			LastAero.DragForceLocalN + LastAero.LiftForceLocalN;
		const FVector AccelLocal = ForceLocal / GetWetMassKg();
		const double Dt = FMath::Max(static_cast<double>(DeltaTime), 0.0);
		for (int32 Index = 0; Index < PartMeshes.Num(); ++Index)
		{
			if (!PartMeshes[Index] || !PartBaseRelCm.IsValidIndex(Index)
				|| !PartFlexOffsetCm.IsValidIndex(Index)
				|| !PartFlexVelCm.IsValidIndex(Index))
			{
				continue;
			}
			const double Lever = FMath::Clamp(
				FMath::Abs(PartBaseRelCm[Index].Z) / 1000.0 + 0.4, 0.4, 3.0);
			FVector Target = FVector(AccelLocal.X, AccelLocal.Y, 0.0)
				* Lever * 3.0;
			Target = Target.GetClampedToMaxSize(30.0);
			FVector& Offset = PartFlexOffsetCm[Index];
			FVector& Vel = PartFlexVelCm[Index];
			Vel += (Target * 140.0 - Offset * 140.0 - Vel * 17.0) * Dt;
			Offset += Vel * Dt;
			Offset = Offset.GetClampedToMaxSize(35.0);
			PartMeshes[Index]->SetRelativeLocation(
				PartBaseRelCm[Index] + Offset);
		}
	}

	if (bAircraftFCS)
	{
		UpdateAircraftSystems(DeltaTime);
		UpdateAircraftArticulationVisuals();
	}

	const double NowSec = World->GetTimeSeconds();
	UpdateEngineVisuals(NowSec);
	UpdateRcsVisuals(NowSec);

	if (bPlayerControlled)
	{
		CameraShakePhase += static_cast<double>(DeltaTime);
		if (Camera && !bOnRails && Throttle > 0.01)
		{
			const double Amp = 1.8 + 2.2 * Throttle;
			Camera->SetRelativeLocation(FVector(
				FMath::Sin(CameraShakePhase * 47.0) * Amp,
				FMath::Cos(CameraShakePhase * 39.0) * Amp,
				FMath::Sin(CameraShakePhase * 61.0) * Amp * 0.7));
		}
		else if (Camera)
		{
			Camera->SetRelativeLocation(FVector::ZeroVector);
		}
	}

	if (bPlayerControlled && NowSec < StageFlashUntil)
	{
		const FVector FlashPos = GetActorLocation()
			- GetActorUpVector() * 1300.0;
		const double Alpha = FMath::Clamp(
			(StageFlashUntil - NowSec) / 0.55, 0.0, 1.0);
		DrawDebugSphere(World, FlashPos, static_cast<float>(350.0 + 1200.0 * Alpha),
			18, FColor(255, 160, 60), false, 0.03f, 0, 14.0f);
	}

	// Manual flight now supports the fine 1x..4x range with real physics
	// substeps; the controller's proximity cap prevents larger manual rates.
	// Only an atmosphere/landed state remains fully locked.
	if (Controller)
	{
		Time->SetWarpLocked(false);
	}

	const double HudAltM = bHasBody
		? FVector::Dist(UniPosM, Info.UniPosM) - SurfaceR : AltM;

	// End-of-tick diagnostic: positions here are the rendered state for this
	// frame, so two vessels logged on the same frame are directly comparable.
	if (FParse::Param(FCommandLine::Get(), TEXT("CosmVesselLog"))
		|| FParse::Param(FCommandLine::Get(), TEXT("CosmVesselLogEvery")))
	{
		const double Now = World->GetTimeSeconds();
		if (FParse::Param(FCommandLine::Get(), TEXT("CosmVesselLogEvery"))
			|| Now - LastVesselLogTime > 0.033)
		{
			LastVesselLogTime = Now;
			UE_LOG(LogTemp, Display,
				TEXT("CosmVesselLog: %s frame=%llu uni=(%.3f,%.3f,%.3f) world=(%.1f,%.1f,%.1f) vel=(%.3f,%.3f,%.3f) rel=(%.3f,%.3f,%.3f) rails=%d thr=%.3f"),
				*GetName(), GFrameCounter,
				UniPosM.X, UniPosM.Y, UniPosM.Z,
				GetActorLocation().X, GetActorLocation().Y, GetActorLocation().Z,
				UniVelMps.X, UniVelMps.Y, UniVelMps.Z,
				ManualBodyState.PositionM.X, ManualBodyState.PositionM.Y, ManualBodyState.PositionM.Z,
				bOnRails ? 1 : 0, Throttle);
		}
	}

	UpdateAircraftGearVisuals();
	UpdateDebugHud(HudAltM, Info);
}

void AVessel::ClearWarpBoundaryEvent()
{
	if (WarpBoundaryEventHandle != 0)
	{
		if (UWorld* World = GetWorld())
		{
			if (UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>())
			{
				Time->UnregisterEvent(WarpBoundaryEventHandle);
			}
		}
		WarpBoundaryEventHandle = 0;
	}
}

void AVessel::UpdateWarpBoundaryEvent()
{
	UWorld* World = GetWorld();
	UCosmTimeSubsystem* Time = World ? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!bOnRails || !Time || !Orbit || !RailsParent.IsValid()
		|| !(RailsElements.SemiMajorAxisM != 0.0))
	{
		ClearWarpBoundaryEvent();
		return;
	}
	const double StateSec = LastStateUniverseTimeSec >= 0.0
		? LastStateUniverseTimeSec : Time->GetUniverseTime();
	FCosmBodyInfo Info;
	if (!Orbit->GetBodyInfoAtTime(RailsParent, StateSec, Info)
		|| !Info.bHasSurface || Info.GM <= 0.0)
	{
		ClearWarpBoundaryEvent();
		return;
	}
	// UpdateModes drops a rail conic back to manual once it enters the
	// atmosphere plus LeaveRailsMarginM. Stop the clock slightly below that
	// radius so the strict inequality in UpdateModes is guaranteed to fire.
	const double RailExitAltM = Info.AtmosphereTopM + LeaveRailsMarginM;
	const double PeriapsisM = RailsElements.SemiMajorAxisM
		* (1.0 - RailsElements.Eccentricity);
	if (!(RailsElements.Eccentricity >= 0.0)
		|| PeriapsisM - Info.SurfaceRadiusM >= RailExitAltM - 1.0e-3)
	{
		ClearWarpBoundaryEvent();
		return;
	}
	const double TargetAltM = FMath::Max(RailExitAltM - 10.0, 1.0);
	double ToBoundarySec = 0.0;
	if (!CosmKepler::TimeToInboundRadius(
		RailsElements, Info.GM, StateSec,
		Info.SurfaceRadiusM + TargetAltM, ToBoundarySec)
		|| ToBoundarySec <= 1.0e-6 || !FMath::IsFinite(ToBoundarySec))
	{
		ClearWarpBoundaryEvent();
		return;
	}
	const double EventSec = StateSec + ToBoundarySec;
	if (!(EventSec > Time->GetUniverseTime() + 1.0e-6))
	{
		ClearWarpBoundaryEvent();
		return;
	}
	if (WarpBoundaryEventHandle == 0)
	{
		WarpBoundaryEventHandle = Time->RegisterEvent(EventSec);
	}
	else
	{
		Time->UpdateEvent(WarpBoundaryEventHandle, EventSec);
	}
}

bool AVessel::IsRestingOnGround(const FCosmBodyInfo& Info) const
{
	if (!Info.bHasSurface || Throttle > 0.05)
	{
		return false;
	}
	// "Stationary" means stationary relative to the surface. UniVelMps is already
	// body-relative here; on a spinning body a parked vessel still carries the
	// spin term, so remove it before testing the speed. BodyAngularVelocity is
	// the effective spin (zero while the rotation switch is off), not the body's
	// catalog period, so the default path keeps its historical test.
	FVector SurfaceVelMps = UniVelMps;
	if (BodyAngularVelocity.SizeSquared() > 0.0)
	{
		SurfaceVelMps -= FVector::CrossProduct(BodyAngularVelocity, UniPosM - Info.UniPosM);
	}
	if (SurfaceVelMps.SizeSquared() >= 4.0)
	{
		return false;
	}
	if (bLandedSleep)
	{
		return true;
	}
	if (!bGroundContactValid || GroundContactBody != Info.Handle)
	{
		return false;
	}
	const double HeightAboveContactM =
		FVector::Dist(UniPosM, Info.UniPosM)
		- GroundContactRadiusM - GroundContactOffsetM;
	return FMath::Abs(HeightAboveContactM) < 5.0;
}

void AVessel::UpdateModes(double AltM, double AtmTopM)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>();
	UCosmosEventBusSubsystem* Bus = World->GetSubsystem<UCosmosEventBusSubsystem>();
	if (!Orbit || !Time)
	{
		return;
	}

	if (!bOnRails)
	{
		const double WarpRate = Time->GetEffectiveWarpRate();
		const double RequestedWarpRate = Time->GetRequestedWarpRate();
		if (bDetachedRigidBody && !bManualControlOverride
			&& (CVarDetachedRigidBody.GetValueOnGameThread() == 0
				|| WarpRate > 4.01 || !IsWithinDetachedPhysicsRange()))
		{
			// Physics range or the fine-warp window ended: hand the separated
			// stage back to its analytic conic. Its current state is converted
			// losslessly below, so the orbital elements continue the trajectory.
			bDetachedRigidBody = false;
			DetachedRestTimeSec = 0.0;
		}
		FCosmBodyInfo Info;
		const bool bHasBody = Orbit->GetBodyInfo(SoiBody, Info)
			&& Info.GM > 0.0;
		const double SafeWarpAltM = bHasBody
			? (Info.SafeWarpAltitudeM > 0.0
				? Info.SafeWarpAltitudeM
				: (Info.AtmosphereTopM > 0.0
					? Info.AtmosphereTopM + 10000.0 : 50000.0))
			: 0.0;
		// A piloted craft above the safe altitude is handed to rails while
		// the requested warp is high, so the manual integrator never sees a
		// warp-sized delta. The safety cap deliberately stays at the fine
		// 1x..4x rate until the craft is actually on rails, so use the
		// requested rate here. Warping back down restores manual flight.
		const bool bWarpRailRequested = bManualControlOverride
			&& RequestedWarpRate > 4.01
			&& !Time->IsWarpLocked()
			&& Throttle <= 0.01
			&& bHasBody
			&& Info.MaxSpaceWarpRate > 4.01
			&& AltM >= SafeWarpAltM;

		if (bHasBody && RcsRemainingSec <= 0.0
			&& (!bManualControlOverride || bWarpRailRequested)
			&& !bDetachedRigidBody
			&& AltM >= AtmTopM + EnterRailsMarginM)
		{
			// Above the atmosphere: determine the analytic orbit around the SOI body.
			FOrbitalElements Elements;
			FVector RelPosM;
			FVector RelVelMps;
			const double StateTimeSec = LastStateUniverseTimeSec >= 0.0
				? LastStateUniverseTimeSec : Time->GetUniverseTime();
			if (GetBodyRelativeState(SoiBody, RelPosM, RelVelMps)
				&& CosmKepler::StateToElements(RelPosM, RelVelMps, Info.GM, StateTimeSec, Elements))
			{
				RailsElements = Elements;
				RailsParent = SoiBody;
				bOnRails = true;
				bAutoWarpRails = bWarpRailRequested;
				bLandedSleep = false;
				ClearGroundContact();
				// Coasting on rails: cut the engine so returning to manual
				// never resumes a stored high throttle unexpectedly.
				Throttle = 0.0;
				ThrottleRate = 0.0;
				VirtualThrottleAxis = 0.0f;

				BodyMesh->SetSimulatePhysics(false);
				SetActorEnableCollision(false);

				if (Bus)
				{
					FCosmosEvent Event;
					Event.EventName = ECosmEventChannels::VesselModeChanged;
					Event.LocationUniM = UniPosM;
					Event.IntValue = 1;
					Bus->Publish(ECosmEventChannels::VesselModeChanged, Event);
				}
			}
		}
	}
	else
	{
		// Drop the temporary warp rails once the player returns to normal
		// time; subsequent input belongs to the double-precision integrator.
		if (bAutoWarpRails && bManualControlOverride
			&& Time->GetEffectiveWarpRate() <= 4.01)
		{
			bAutoWarpRails = false;
			LeaveRailsNow();
			return;
		}

		// Re-entering the atmosphere (or parent lost): back to manual flight.
		// At high warp the SOI body and the rail state can be resolved a frame
		// apart, which shifts the instantaneous altitude by hundreds of km.
		// Trust the conic periapsis: an orbit whose periapsis stays above the
		// atmosphere cannot re-enter, regardless of that one-frame artifact.
		FCosmBodyInfo RailInfo;
		bool bPeriapsisSafe = false;
		if (RailsParent.IsValid()
			&& Orbit->GetBodyInfo(RailsParent, RailInfo)
			&& RailsElements.SemiMajorAxisM != 0.0)
		{
			const double PeRadiusM = RailsElements.SemiMajorAxisM
				* (1.0 - RailsElements.Eccentricity);
			bPeriapsisSafe = PeRadiusM - RailInfo.SurfaceRadiusM
				> RailInfo.AtmosphereTopM + LeaveRailsMarginM;
		}
		if ((AltM < AtmTopM + LeaveRailsMarginM && !bPeriapsisSafe)
			|| !RailsParent.IsValid())
		{
			// A reentry is a real-time manual event. Letting a 1000x warp
			// continue into the atmosphere is the source of the "warp makes
			// the orbit negative" failure.
			bAutoWarpRails = false;
			Time->SetWarpIndex(0);
			LeaveRailsNow();
		}
	}
}

double AVessel::AirBreathingThrustFactor(double Mach, double DensityRatio)
{
	// Sea-level F135-class turbofan thrust trend for the game's 100 kPa / 15 C
	// reference atmosphere: subsonic ram recovery, a supersonic inlet rise up to
	// M~1.5 and rapid decay beyond the design Mach. Fitted so the 191.3 kN
	// F-35A rating gives ~M1.6 at 10-12 km and a practical ceiling near 16 km.
	static const double Machs[] = {0.0, 0.4, 0.8, 0.95, 1.05, 1.2, 1.4, 1.6, 1.8, 2.0, 2.2, 2.6, 3.0};
	static const double Factors[] = {1.0, 0.96, 0.93, 0.97, 1.04, 1.18, 1.36, 1.42, 1.26, 0.90, 0.65, 0.35, 0.20};
	const double M = FMath::Clamp(Mach, 0.0, 3.0);
	int32 Hi = 1;
	while (Hi < UE_ARRAY_COUNT(Machs) - 1 && Machs[Hi] < M) { ++Hi; }
	const double Span = Machs[Hi] - Machs[Hi - 1];
	const double T = Span > 1.0e-9 ? (M - Machs[Hi - 1]) / Span : 0.0;
	const double MachFactor = FMath::Lerp(Factors[Hi - 1], Factors[Hi], T);
	return MachFactor * FMath::Clamp(DensityRatio, 0.0, 1.15);
}

double AVessel::StageThrustScale(const FCosmBodyInfo& Body, double AltM, const FCosmAirSample& Air,
	const FVector& AirRelativeVelMps) const
{
	if (!bAirBreathingStage) { return 1.0; }
	// Retain the inlet's zero-datum clamp. Aerodynamics and heat still see the
	// real datum altitude below zero. Reference air is sampled at sea level.
	const FCosmAirSample Inlet = AltM < 0.0 ? Body.SampleAir(0.0) : Air;
	const double SeaDensity = Body.SampleAir(Body.SeaLevelM).DensityKgM3;
	const double Ratio = SeaDensity > 0.0 ? Inlet.DensityKgM3 / SeaDensity : 0.0;
	return AirBreathingThrustFactor(AirRelativeVelMps.Size() / FMath::Max(Inlet.SoundSpeedMps, 1.0), Ratio);
}

void AVessel::UpdateCameraStructureCenter()
{
	if (AeroParts.Num() == 0)
	{
		CameraStructureCenterCm = FVector::ZeroVector;
		if (CameraBoom)
		{
			CameraBoom->TargetOffset =
				GetPhysicsAttitude().RotateVector(CenterOfMassLocalM * 100.0);
		}
		return;
	}

	FVector Min(
		TNumericLimits<double>::Max(),
		TNumericLimits<double>::Max(),
		TNumericLimits<double>::Max());
	FVector Max(
		-TNumericLimits<double>::Max(),
		-TNumericLimits<double>::Max(),
		-TNumericLimits<double>::Max());
	for (const FCosmAeroPart& Part : AeroParts)
	{
		const FVector CenterCm = Part.RelPosM * 100.0;
		const FVector HalfCm(
			FMath::Max(Part.DimsM.X, 0.05) * 50.0,
			FMath::Max(Part.DimsM.Y, 0.05) * 50.0,
			FMath::Max(Part.DimsM.Z, 0.05) * 50.0);
		Min = Min.ComponentMin(CenterCm - HalfCm);
		Max = Max.ComponentMax(CenterCm + HalfCm);
	}
	CameraStructureCenterCm = (Min + Max) * 0.5;
	if (CameraBoom)
	{
		// Orbit around the live steering centre (wet COM), not the legacy
		// stage-stack origin, which after staging sits metres from the craft.
		// Aiming still uses CameraStructureCenterCm in CalcCamera.
		CameraBoom->TargetOffset =
			GetPhysicsAttitude().RotateVector(CenterOfMassLocalM * 100.0);
	}
}

void AVessel::UpdateCameraForAltitude(double AltM)
{
	// Do not flatten the control-rotation roll here. The boom follows control
	// rotation (not the rocket actor), and the anchored camera deliberately
	// writes roll so that screen-up is the surface radial (Free) or celestial
	// north (Orbital). Zeroing it made the planet sit diagonally on screen.
	//
	// KSP-style layer-aware camera: a 50 m boom is great in orbit but puts the
	// camera inside a hillside during the final descent. Use the true ground
	// clearance supplied by the controller (local tile or PQS), not just the
	// sea-level altitude, so a landing on a 4 km highland still pulls the
	// camera in.
	const double ClearanceM = FMath::Max(
		FMath::Min(AltM, CameraGroundClearanceM), 0.0);
	if (CameraBoom)
	{
		// Follow the live centre of mass so staging and fuel burn move the
		// camera's steering pivot with the surviving stack.
		CameraBoom->TargetOffset =
			GetPhysicsAttitude().RotateVector(CenterOfMassLocalM * 100.0);
	}
	if (CameraBoom)
	{
		const double HighT = 1.0 - FMath::Clamp((ClearanceM - 500.0) / 19500.0, 0.0, 1.0);
		double ArmCm = FMath::Lerp(5000.0, 1200.0, HighT);
		double UpCm = FMath::Lerp(800.0, 260.0, HighT);

		// Final 3 km: collapse the boom and lift the camera above the vessel.
		// At 10 m AGL the camera sits ~12 m above the root, outside any cliff.
		const double GroundT = 1.0 - FMath::Clamp((ClearanceM - 50.0) / 3000.0, 0.0, 1.0);
		// A high socket offset at ground level puts the vessel at the very
		// bottom edge (or below the frame). Use a short chase boom instead:
		// 14 m back, 5 m up keeps the whole rocket in view.
		ArmCm = FMath::Lerp(ArmCm, 2600.0, GroundT);
		UpCm = FMath::Lerp(UpCm, 500.0, GroundT);

		// Player wheel zoom: applied after the altitude/ground mode so it works
		// identically in orbit and at touchdown.
		ArmCm = FMath::Clamp(ArmCm * CameraZoom, 1500.0, 30000.0);
		UpCm *= FMath::Clamp(FMath::Sqrt(CameraZoom), 0.5, 2.0);

		// Past the closest chase distance the camera enters the hull. Switch to
		// a clean first-person view instead of showing the inside of the tank.
		SetFirstPersonCamera(ArmCm < 1600.0);

		CameraBoom->TargetArmLength = static_cast<float>(ArmCm);
		CameraBoom->SocketOffset = FVector(0.0, 0.0, static_cast<float>(UpCm));
	}

	const bool bWantNearClip = ClearanceM < 20000.0;
	if (bWantNearClip != bNearClipAdjusted)
	{
		bNearClipAdjusted = bWantNearClip;
		if (GEngine && GetWorld())
		{
			GEngine->Exec(GetWorld(),
				bWantNearClip ? TEXT("r.SetNearClipPlane 2")
					: TEXT("r.SetNearClipPlane 10"));
		}
	}
}

void AVessel::SetFirstPersonCamera(bool bEnabled)
{
	if (bFirstPersonCamera == bEnabled)
	{
		return;
	}
	bFirstPersonCamera = bEnabled;
	if (BodyMesh)
	{
		// The modular assembly uses the root sphere for physics only.
		BodyMesh->SetVisibility(!bEnabled && !VesselDefinition, false);
	}
	for (const TObjectPtr<UStaticMeshComponent>& Part : PartMeshes)
	{
		if (Part)
		{
			Part->SetVisibility(!bEnabled, true);
		}
	}
	if (SignalTestAntennaMesh)
	{
		SignalTestAntennaMesh->SetVisibility(!bEnabled, true);
	}
}

FVector AVessel::GetStructureCenterWorldCm() const
{
	return GetActorTransform().TransformPosition(CameraStructureCenterCm);
}

void AVessel::SetAnchoredCameraRotation(const FRotator& ViewRot)
{
	if (!CameraBoom)
	{
		return;
	}
	// The space camera is anchored to the controller yaw/pitch, not to the
	// rocket's body rotation (which may be rolled or on rails). Using an
	// absolute boom rotation also makes right-drag work when the vessel has no
	// standard AController (observer/view-target possession).
	CameraBoom->bUsePawnControlRotation = false;
	CameraBoom->SetUsingAbsoluteRotation(true);
	CameraBoom->SetWorldRotation(ViewRot);
}

void AVessel::CalcCamera(float DeltaTime, FMinimalViewInfo& OutResult)
{
	Super::CalcCamera(DeltaTime, OutResult);

	if (bCameraClampValid)
	{
		FVector Rel = OutResult.Location - CameraClampCenterWorldCm;
		const double Dist = Rel.Size();
		if (Dist > 1.0 && Dist < CameraClampMinRadiusCm)
		{
			OutResult.Location = CameraClampCenterWorldCm
				+ Rel * (CameraClampMinRadiusCm / Dist);
		}
	}

	// Aim, do not translate: the camera stays on the spring-arm orbit, but
	// its view direction points at the current active-stack centre. The
	// centre is recomputed in BuildModularAssembly after every staging.
	const FVector TargetWorld = GetStructureCenterWorldCm();
	const FVector ToTarget =
		(TargetWorld - OutResult.Location).GetSafeNormal();
	if (!ToTarget.IsNearlyZero())
	{
		const FVector CurrentUp = FRotationMatrix(OutResult.Rotation)
			.GetUnitAxis(EAxis::Z);
		if (!CurrentUp.IsNearlyZero()
			&& FVector::CrossProduct(ToTarget, CurrentUp).SizeSquared() > 1.0e-4)
		{
			OutResult.Rotation =
				FRotationMatrix::MakeFromXZ(ToTarget, CurrentUp).Rotator();
		}
		else
		{
			OutResult.Rotation = ToTarget.Rotation();
		}
	}
}

void AVessel::AdvanceOrbitalThermal(const UCosmOrbitSubsystem& Orbit, const FCosmBodyHandle& Parent,
	const FOrbitalElements& Elements, double StartSec, double ElapsedSec)
{
	if (!VesselDefinition || ElapsedSec <= 0.0) { return; }
	const FQuat Attitude = GetPhysicsAttitude();
	Thermal.AdvanceOrbit(AeroParts, StructureGraph, StartSec, ElapsedSec, StageFuelKg,
		[&](double Epoch) { return FCosmThermalEnvironment::SampleOrbit(Orbit, Parent, Elements, Attitude, Epoch); });
	ThermalFailureDelaySec = FMath::Max(0.0, ThermalFailureDelaySec - ElapsedSec);
	RefreshThermalGauges();
}

void AVessel::AdvanceRails()
{
	FCosmPerfDurationScope PerfScope(GetVesselPerfMetrics().RailsUpdateMs);
	CosmPerf::AddCounter(GetVesselPerfMetrics().RailsUpdateCount);
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>();
	UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
	if (!Orbit || !Time || !Origin)
	{
		return;
	}

	const double TargetEpochSec = Time->GetUniverseTime();
	const double StartEpochSec = LastStateUniverseTimeSec >= 0.0
		? FMath::Min(LastStateUniverseTimeSec, TargetEpochSec) : TargetEpochSec;

	// Evaluate the current rails conic (and its parent body) at any epoch.
	auto SolveRailStateAt = [&](double EpochSec, FCosmBodyInfo& OutParentInfo, CosmKepler::FOrbitalState& OutState) -> bool
	{
		if (!Orbit->GetBodyInfoAtTime(RailsParent, EpochSec, OutParentInfo) || OutParentInfo.GM <= 0.0)
		{
			return false;
		}
		return CosmKepler::SolveState(RailsElements, OutParentInfo.GM, EpochSec, OutState);
	};

	auto ApplyConicAt = [&](double EpochSec) -> bool
	{
		FCosmBodyInfo ParentInfo;
		CosmKepler::FOrbitalState State;
		if (!SolveRailStateAt(EpochSec, ParentInfo, State))
		{
			return false;
		}
		UniPosM = ParentInfo.UniPosM + State.PosM;
		UniVelMps = State.VelMps;
		SoiBody = RailsParent;
		return true;
	};

	bool bManualDropped = false;

	// Advance on the current conic from FromEpoch (inside RailsParent's SOI) to
	// ToEpoch. When the endpoint lies in another body's SOI, locate the exact
	// boundary crossing inside the step, re-root the conic there and continue in
	// the new frame. Re-rooting at the end of a coarse 60 s warp slice instead
	// put the handoff up to a minute past the boundary, so the executed pass
	// differed from the map's exact SOI-crossing prediction (and from the
	// analytic flyby / capture conic derived from it).
	TFunction<bool(double, double, int32)> AdvanceSegment;
	AdvanceSegment = [&](double FromEpoch, double ToEpoch, int32 Depth) -> bool
	{
		FCosmBodyInfo EndParentInfo;
		CosmKepler::FOrbitalState EndState;
		if (!SolveRailStateAt(ToEpoch, EndParentInfo, EndState))
		{
			return false;
		}
		const FVector EndPosUniM = EndParentInfo.UniPosM + EndState.PosM;
		const FCosmBodyHandle EndParent = Orbit->FindSOIBodyAtTime(EndPosUniM, ToEpoch);

		if (EndParent.IsValid() && EndParent != RailsParent && Depth < 8 && ToEpoch > FromEpoch)
		{
			// The segment starts in RailsParent's SOI and ends in EndParent's.
			// Bisect on the old conic for the first epoch inside the new SOI.
			double Lo = FromEpoch;
			double Hi = ToEpoch;
			for (int32 Iter = 0; Iter < 36; ++Iter)
			{
				const double Mid = 0.5 * (Lo + Hi);
				FCosmBodyInfo MidParentInfo;
				CosmKepler::FOrbitalState MidState;
				if (!SolveRailStateAt(Mid, MidParentInfo, MidState))
				{
					return false;
				}
				const FCosmBodyHandle MidParent =
					Orbit->FindSOIBodyAtTime(MidParentInfo.UniPosM + MidState.PosM, Mid);
				if (MidParent == RailsParent)
				{
					Lo = Mid;
				}
				else
				{
					Hi = Mid;
				}
			}

			// State at the first instant in the new SOI, still evaluated on the old
			// conic so universe position and absolute velocity are continuous.
			FCosmBodyInfo OldInfo;
			CosmKepler::FOrbitalState StateAtCrossing;
			if (!SolveRailStateAt(Hi, OldInfo, StateAtCrossing))
			{
				return false;
			}
			const FVector CrossingPosUniM = OldInfo.UniPosM + StateAtCrossing.PosM;
			const FCosmBodyHandle CrossParent = Orbit->FindSOIBodyAtTime(CrossingPosUniM, Hi);
			const FCosmBodyHandle NewParent = CrossParent.IsValid() ? CrossParent : EndParent;
			FCosmBodyInfo NewInfo;
			if (NewParent != RailsParent
				&& Orbit->GetBodyInfoAtTime(NewParent, Hi, NewInfo) && NewInfo.GM > 0.0)
			{
				// Only settle time actually traversed, before replacing the old conic.
				AdvanceOrbitalThermal(*Orbit, RailsParent, RailsElements, FromEpoch, Hi - FromEpoch);
				LastStateUniverseTimeSec = Hi;
				const FVector AbsVelMps = OldInfo.UniVelMps + StateAtCrossing.VelMps;
				const FVector NewRelPosM = CrossingPosUniM - NewInfo.UniPosM;
				const FVector NewRelVelMps = AbsVelMps - NewInfo.UniVelMps;
				FOrbitalElements NewElements;
				if (CosmKepler::StateToElements(
					NewRelPosM, NewRelVelMps, NewInfo.GM, Hi, NewElements))
				{
					UE_LOG(LogTemp, Display,
						TEXT("CosmVessel: SOI transition %s -> %s at %.0f km, v %.0f m/s"),
						*OldInfo.Name.ToString(), *NewInfo.Name.ToString(),
						NewRelPosM.Size() / 1000.0, NewRelVelMps.Size());
					RailsParent = NewParent;
					RailsElements = NewElements;
					SoiBody = NewParent;
					UniPosM = CrossingPosUniM;
					UniVelMps = NewRelVelMps;
					return AdvanceSegment(Hi, ToEpoch, Depth + 1);
				}

				// Radial / near-parabolic relative to the new body: a conic cannot
				// represent it, so drop to the manual integrator at the exact
				// crossing epoch. The next manual tick catches up the remaining
				// universe-time gap (Tick resets LastTickUniverseTimeSec on drop).
				UE_LOG(LogTemp, Display,
					TEXT("CosmVessel: SOI transition %s -> %s is unbound; switching to manual"),
					*OldInfo.Name.ToString(), *NewInfo.Name.ToString());
				UniPosM = CrossingPosUniM;
				UniVelMps = StateAtCrossing.VelMps; // still relative to the old parent
				SoiBody = RailsParent;
				LastStateUniverseTimeSec = Hi;
				SyncManualFrameFromUniverse();
				bOnRails = false;
				bAutoWarpRails = false;
				ClearWarpBoundaryEvent();
				if (BodyMesh)
				{
					BodyMesh->SetSimulatePhysics(false);
				}
				SetActorEnableCollision(false);
				bManualDropped = true;
				return false;
			}
		}
		if (!ApplyConicAt(ToEpoch)) { return false; }
		AdvanceOrbitalThermal(*Orbit, RailsParent, RailsElements, FromEpoch, ToEpoch - FromEpoch);
		LastStateUniverseTimeSec = ToEpoch;
		return true;
	};

	// A single frame under high warp can span many hours. Advancing the conic in
	// one step would evaluate it far across a patched-conic boundary and can
	// diverge near-parabolic elements; substep by a bounded slice instead.
	constexpr double MaxRailStepSec = 60.0;
	const double TotalDeltaSec = TargetEpochSec - StartEpochSec;
	if (TotalDeltaSec <= MaxRailStepSec)
	{
		if (!AdvanceSegment(StartEpochSec, TargetEpochSec, 0))
		{
			return;
		}
	}
	else
	{
		const int32 Steps = FMath::Clamp(
			FMath::CeilToInt(TotalDeltaSec / MaxRailStepSec), 1, 4096);
		double StepStart = StartEpochSec;
		for (int32 Step = 1; Step <= Steps; ++Step)
		{
			// Land the last slice exactly on the target epoch instead of on a
			// reconstructed sum that can differ by a few ulps.
			const double StepEnd = Step == Steps
				? TargetEpochSec
				: StartEpochSec + TotalDeltaSec * Step / Steps;
			if (!AdvanceSegment(StepStart, StepEnd, 0))
			{
				return;
			}
			StepStart = StepEnd;
		}
	}
	if (bManualDropped)
	{
		return;
	}

	LastStateUniverseTimeSec = TargetEpochSec;
	SetActorLocation(Origin->ToWorldCm(UniPosM));
	// On rails the actor rotation is the attitude authority; clear the manual
	// attitude flag and restart the fixed-step clock on the next manual frame.
	bManualAttitudeValid = false;
	ResetManualClockAndInterpolation();
}

void AVessel::SyncManualFrameFromUniverse()
{
	// Take the physical attitude from the actor whenever entering manual flight
	// from rails/spawn or when an external caller rotated the actor. Otherwise
	// preserve the authoritative solver attitude (the actor is only interpolated).
	const FQuat ActorQ = GetActorQuat();
	if (bOnRails || !bManualAttitudeValid || !LastPublishedAttitude.Equals(ActorQ, 1.0e-4))
	{
		ManualBodyState.Attitude = ActorQ.GetNormalized();
		PrevManualAttitude = ManualBodyState.Attitude;
		LastPublishedAttitude = ManualBodyState.Attitude;
		bManualAttitudeValid = true;
	}
	else
	{
		AdoptExternalActorAttitude();
	}

	ManualBodyState.PositionM = UniPosM;
	ManualBodyState.LinearVelocityMps = UniVelMps;
	const FCosmBodyHandle OldBody = SoiBody.IsValid() ? SoiBody : ManualBody;
	ManualBody = SoiBody;

	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!Orbit)
	{
		ResetManualClockAndInterpolation();
		return;
	}

	ManualBody = Orbit->FindSOIBodyAtTime(UniPosM, LastStateUniverseTimeSec);
	FCosmBodyInfo NewInfo;
	if (!Orbit->GetBodyInfoAtTime(ManualBody, LastStateUniverseTimeSec, NewInfo))
	{
		ResetManualClockAndInterpolation();
		return;
	}
	ManualBodyState.PositionM = UniPosM - NewInfo.UniPosM;

	if (OldBody.IsValid() && OldBody != ManualBody)
	{
		FCosmBodyInfo OldInfo;
		if (Orbit->GetBodyInfoAtTime(OldBody, LastStateUniverseTimeSec, OldInfo))
		{
			const FVector AbsVelMps = OldInfo.UniVelMps + UniVelMps;
			ManualBodyState.LinearVelocityMps = AbsVelMps - NewInfo.UniVelMps;
		}
	}
	UniVelMps = ManualBodyState.LinearVelocityMps;
	SoiBody = ManualBody;
	ResetManualClockAndInterpolation();
}

FCosmAeroFlow AVessel::MakeAeroFlow(const FCosmAirSample& Air, const FVector& AirVelocityMps,
	const FQuat& Attitude, const FVector& CenterM, double MassKg, double ThrustN) const
{
	FCosmAeroFlow Flow;
	// SyncManualStateFromChaos has already converted the Chaos COM velocity to the root.
	const FVector Spin = CVarSurfaceCorotation.GetValueOnGameThread() != 0
		? Attitude.UnrotateVector(BodyAngularVelocity) : FVector::ZeroVector;
	Flow.SetRootFlow(Attitude.UnrotateVector(AirVelocityMps), GetAngularVelocityLocalRad() - Spin, CenterM);
	Flow.DensityKgM3 = Air.DensityKgM3;
	Flow.SoundSpeedMps = Air.SoundSpeedMps;
	Flow.MaxForceN = FMath::Max(MassKg, 1.0) * (12.0 * 9.80665);
	Flow.ThrustN = ThrustN;
	Flow.bStruts = bStrutsEnabled;
	if (bAircraftFCS)
	{
		Flow.Airframe = AircraftControl;
		Flow.Airframe.GearDeployment = AircraftSys.GearPosition;
		Flow.Airframe.HookDeployment = AircraftSys.Hook01;
		Flow.Airframe.WingFoldDeg = AircraftSys.WingFold01 * 93.0;
	}
	const double ChuteAreaM2 = GetEffectiveParachuteAreaM2();
	if (ChuteAreaM2 > 0.0)
	{
		Flow.ChuteDragN = CosmRecovery::ChuteDragN(Air.DensityKgM3, Flow.VelocityMps.Size(), ChuteAreaM2)
			* CosmRecovery::ChuteOpeningFactor(ChutePhaseSec);
	}
	return Flow;
}

FVector AVessel::SampleAeroAcceleration(const FCosmBodyInfo& Body, double DatumAltitudeM, const FVector& AirVelocityMps,
	double MassKg, double ThrustN, FCosmAeroResult* Result) const
{
	const FQuat Attitude = GetPhysicsAttitude();
	const FCosmAeroFlow Flow = MakeAeroFlow(Body.SampleAir(DatumAltitudeM), AirVelocityMps, Attitude,
		CenterOfMassLocalM, MassKg, ThrustN);
	const FCosmAeroResult Aero = CosmVesselAero::SolveParts(AeroParts, Flow);
	if (Result) { *Result = Aero; }
	return Attitude.RotateVector(Aero.DragForceLocalN + Aero.LiftForceLocalN) / FMath::Max(MassKg, 1.0);
}

void AVessel::ApplyAeroLoads(const FCosmAeroFlow& Flow, const FQuat& Attitude, bool bChaos)
{
	TArray<FVector> AeroCouplesNm;
	LastAero = CosmVesselAero::SolveParts(AeroParts, Flow, &AeroForcesLocalN, &AeroPointsLocalM, &AeroCouplesNm);
	const FVector OriginCm = bChaos ? ChaosSurfaceBody->GetBodyLocationCm() : FVector::ZeroVector;
	for (int32 Index = 0; Index < AeroForcesLocalN.Num(); ++Index)
	{
		const FCosmAeroPart& P = AeroParts[Index];
		const FVector& F = AeroForcesLocalN[Index];
		const FVector CoupleNm = AeroCouplesNm.IsValidIndex(Index) ? AeroCouplesNm[Index] : FVector::ZeroVector;
		if (F.IsNearlyZero() && CoupleNm.IsNearlyZero()) { continue; }
		const FVector& PointM = AeroPointsLocalM[Index];
		if (!F.IsNearlyZero())
		{
			RecordStepForce(P.DefinitionIndex, CosmStructure::ECosmLoadSource::Aero, PointM, F);
		}
		if (!CoupleNm.IsNearlyZero())
		{
			// Lift-parallel aerodynamic moment (the F/A-18D yaw weathercock and
			// damping term) that a single offset-point force cannot carry. Without
			// it the manual rigid body never receives Cn_beta / Cn_r and diverges
			// into a growing Dutch-roll / roll oscillation.
			RecordVesselForce(CosmStructure::ECosmLoadSource::Aero, CenterOfMassLocalM, FVector::ZeroVector, CoupleNm);
			if (bChaos)
			{
				const FVector AngAccelLocal = InverseInertiaTensorLocalKgM2.Multiply(CoupleNm);
				ChaosSurfaceBody->AddAngularAccelerationRadS2(Attitude.RotateVector(AngAccelLocal));
			}
		}
		if (bChaos && !F.IsNearlyZero())
		{
			// Apply once at the same lever arm used by the manual load ledger.
			ChaosSurfaceBody->AddForceAtWorldCm(Attitude.RotateVector(F) * 100.0,
				OriginCm + Attitude.RotateVector(PointM) * 100.0);
		}
	}
}

void AVessel::RecordStepForce(int32 Index, CosmStructure::ECosmLoadSource Source, FVector PointM, FVector ForceN,
	double MassFlowKgPerSec)
{
	if (!VesselDefinition || !VesselDefinition->Parts.IsValidIndex(Index) || ForceN.IsNearlyZero()) { return; }
	const auto& Mount = VesselDefinition->Parts[Index];
	if (!Mount.Part || Mount.Stage < CurrentStage) { return; }
	ForceLedger.Add(Index, Mount.Links.InstanceId, Source, PointM, ForceN, FVector::ZeroVector,
		Mount.Part->Physics.DryMassKg - Thermal.LostKg(Index) + (Index == PayloadMount ? PayloadMassKg : 0.0)
			+ Mount.Part->Tank.CapacityKg * GetStageFillFraction(Mount.Stage),
		Mount.RelTransform.GetLocation() * 0.01
			+ Mount.RelTransform.GetRotation().RotateVector(Mount.Part->Physics.CenterOfMassM),
		MassFlowKgPerSec);
}

void AVessel::RecordVesselForce(CosmStructure::ECosmLoadSource Source, FVector PointM, FVector ForceN, FVector TorqueNm)
{
	if (ForceN.IsNearlyZero() && TorqueNm.IsNearlyZero()) { return; }
	// Hull-level rows carry no single part's mass; 0 keeps the ledger mass sum meaningful.
	ForceLedger.Add(INDEX_NONE, FGuid(), Source, PointM, ForceN, TorqueNm, 0.0, CenterOfMassLocalM);
}

void AVessel::SetMaxJointUtilizationGauge(double Value) const
{
	LastJointUtilization = Value;
	CosmPerf::SetGauge(GetVesselPerfMetrics().MaxJointUtilization, Value);
}

bool AVessel::BuildCollisionCapsuleLocal(FVector& OutA, FVector& OutB, double& OutRadiusM) const
{
	double MinZ = TNumericLimits<double>::Max();
	double MaxZ = -TNumericLimits<double>::Max();
	double Radius = 0.0;
	for (const FCosmAeroPart& Part : AeroParts)
	{
		const FVector Dims = Part.DimsM.GetAbs();
		const double Radial = FMath::Sqrt(Part.RelPosM.X * Part.RelPosM.X
			+ Part.RelPosM.Y * Part.RelPosM.Y) + 0.5 * FMath::Max(Dims.X, Dims.Y);
		Radius = FMath::Max(Radius, Radial);
		MinZ = FMath::Min(MinZ, Part.RelPosM.Z - 0.5 * Dims.Z);
		MaxZ = FMath::Max(MaxZ, Part.RelPosM.Z + 0.5 * Dims.Z);
	}
	if (AeroParts.IsEmpty() || !FMath::IsFinite(MinZ) || !FMath::IsFinite(MaxZ) || !FMath::IsFinite(Radius))
	{
		Radius = 0.8;
		MinZ = -1.5;
		MaxZ = 1.5;
	}
	OutRadiusM = FMath::Clamp(Radius, 0.15, 40.0);
	double Z0 = MinZ + OutRadiusM;
	double Z1 = MaxZ - OutRadiusM;
	if (Z1 < Z0)
	{
		const double Mid = 0.5 * (MinZ + MaxZ);
		Z0 = Mid;
		Z1 = Mid;
	}
	OutA = FVector(0.0, 0.0, Z0);
	OutB = FVector(0.0, 0.0, Z1);
	return true;
}

void AVessel::ApplyCollisionImpulseAtRelativePointWorld(
	const FVector& ImpulseWorldNs, const FVector& PointRelWorldM)
{
	if (ImpulseWorldNs.ContainsNaN() || PointRelWorldM.ContainsNaN()
		|| ImpulseWorldNs.SizeSquared() <= 1.0e-18)
	{
		return;
	}
	const FQuat Attitude = ManualBodyState.Attitude;
	const FVector LocalImpulse = Attitude.UnrotateVector(ImpulseWorldNs);
	const FVector LocalPoint = Attitude.UnrotateVector(PointRelWorldM);
	ManualBodyState.ApplyImpulseAtPointLocal(LocalImpulse, LocalPoint);
}

void AVessel::TranslateManualRelative(const FVector& DeltaRelWorldM)
{
	if (DeltaRelWorldM.ContainsNaN() || DeltaRelWorldM.SizeSquared() <= 1.0e-20)
	{
		return;
	}
	ManualBodyState.PositionM += DeltaRelWorldM;
	UniPosM += DeltaRelWorldM;
	if (UWorld* World = GetWorld())
	{
		if (UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>())
		{
			SetActorLocation(Origin->ToWorldCm(UniPosM), false, nullptr, ETeleportType::TeleportPhysics);
		}
	}
}

void AVessel::SetSeparationCollisionGrace(const AActor* Partner, double GraceSec)
{
	SeparationIgnoreActor = const_cast<AActor*>(Partner);
	// The rigid-body collision subsystem judges expiry on universe time.
	double Now = LastStateUniverseTimeSec;
	if (UWorld* World = GetWorld())
	{
		if (const UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>())
		{
			Now = Time->GetUniverseTime();
		}
	}
	Now = FMath::Max(Now, 0.0);
	SeparationIgnoreUntilUniverseSec = Now + FMath::Max(GraceSec, 0.0);
}

bool AVessel::IsSeparatingFrom(const AActor* Partner, double NowSec) const
{
	return Partner && SeparationIgnoreActor.Get() == Partner
		&& NowSec < SeparationIgnoreUntilUniverseSec;
}

FVector AVessel::RecenterReferenceOriginToCenterOfMass()
{
	if (!VesselDefinition || bOnRails || bLandedSleep)
	{
		return FVector::ZeroVector;
	}
	// The Chaos companion is authoritative until this frame; drain it first so
	// the reference-origin shift starts from the simulated pose.
	if (bChaosSurfaceActive)
	{
		ExitChaosSurface();
	}
	const FVector COM = CenterOfMassLocalM;
	if (COM.ContainsNaN() || !FMath::IsFinite(COM.X) || !FMath::IsFinite(COM.Y)
		|| !FMath::IsFinite(COM.Z) || COM.SizeSquared() < 1.0e-18)
	{
		return FVector::ZeroVector;
	}
	const FVector ShiftCm = -COM * 100.0;
	for (FCosmVesselPartInstance& Instance : VesselDefinition->Parts)
	{
		if (Instance.Part && Instance.Stage >= CurrentStage)
		{
			Instance.RelTransform.AddToTranslation(ShiftCm);
		}
	}
	for (int32 Index = 0; Index < PartMeshes.Num(); ++Index)
	{
		if (UStaticMeshComponent* Mesh = PartMeshes[Index].Get())
		{
			Mesh->SetRelativeLocation(Mesh->GetRelativeLocation() + ShiftCm);
		}
		if (PartBaseRelCm.IsValidIndex(Index))
		{
			PartBaseRelCm[Index] += ShiftCm;
		}
		if (PartBaseRelTransforms.IsValidIndex(Index))
		{
			PartBaseRelTransforms[Index].AddToTranslation(ShiftCm);
		}
	}
	for (FCosmAeroPart& Aero : AeroParts)
	{
		Aero.RelPosM += ShiftCm * 0.01;
	}
	const FQuat Attitude = ManualBodyState.Attitude.GetNormalized();
	const FVector DeltaWorld = Attitude.RotateVector(COM);
	const FVector DeltaVel = Attitude.RotateVector(
		FVector::CrossProduct(ManualBodyState.AngularVelocityLocalRadPerSec, COM));
	ManualBodyState.PositionM += DeltaWorld;
	UniPosM += DeltaWorld;
	ManualBodyState.LinearVelocityMps += DeltaVel;
	UniVelMps = ManualBodyState.LinearVelocityMps;
	PrevManualRelPosM = ManualBodyState.PositionM;
	PrevManualAttitude = Attitude;
	ManualBodyState.Attitude = Attitude;
	GroundContactClearanceM = CosmVesselAssembler::ComputeGroundContactClearanceM(
		*VesselDefinition, CurrentStage);
	ManualContactCache.Reset();
	BuildMassDistributions();
	UpdatePhysicsMass();
	RebuildRecoveryCache();
	RebuildAircraftGearVisuals();
	// The joint locations and RCS arms are expressed in the old frame too.
	// Refresh them without spawning the visual assembly again.
	StructureGraph = CosmStructure::BuildGraph(*VesselDefinition, 5.0, CurrentStage);
	EnsureJointDamageTopology();
	CosmRcs::BuildJets(*VesselDefinition, CurrentStage, RcsJets);
	if (VesselDefinition)
	{
		// Hull support points live in the reference-origin frame: rebuild them
		// after the shift so analytic contact matches the new part positions.
		BuildHullContactCache(*VesselDefinition, CurrentStage,
			HullContactCornersLocalM, HullContactMaterial, LegContactMaterial);
		double LowestCornerZ = TNumericLimits<double>::Max();
		for (const FVector& Corner : HullContactCornersLocalM)
		{
			LowestCornerZ = FMath::Min(LowestCornerZ, Corner.Z);
		}
		if (LowestCornerZ == TNumericLimits<double>::Max()) { LowestCornerZ = 0.0; }
		HullContactMarginM = FMath::Max(0.0, GroundContactClearanceM + LowestCornerZ);
		SelectHullSupportPoints(HullContactCornersLocalM, FVector::UpVector, FQuat::Identity,
			0.0, HullContactPointsLocalM);
	}
	UpdateCameraStructureCenter();
	ManualBodyState.CenterOfMassLocalM = CenterOfMassLocalM;
	if (UWorld* World = GetWorld())
	{
		if (UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>())
		{
			SetActorLocationAndRotation(
				Origin->ToWorldCm(UniPosM), Attitude, false, nullptr, ETeleportType::TeleportPhysics);
		}
	}
	LastPublishedAttitude = GetActorQuat();
	return COM;
}

void AVessel::WakeForRigidBodyCollision()
{
	if (bLandedSleep)
	{
		bLandedSleep = false;
		SurfaceAttachment.Reset();
	}
}

void AVessel::IntegrateManualFlight(double DeltaSeconds)
{
	FCosmPerfDurationScope PerfScope(GetVesselPerfMetrics().ManualIntegrationMs);
	CosmPerf::AddCounter(GetVesselPerfMetrics().ManualIntegrationCount);
	// Only the actively integrated manual hull is counted; background swarm
	// records and sleeping vessels never enter the fixed-step solver.
	CosmPerf::SetGauge(GetVesselPerfMetrics().ActiveBodies, 1.0);
	CosmPerf::SetGauge(GetVesselPerfMetrics().ActiveIslands, 1.0);
	// Any wake path clears the flag; a stale anchor must not outlive it.
	if (!bLandedSleep)
	{
		SurfaceAttachment.Reset();
	}
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
	if (!Orbit)
	{
		return;
	}

	ThrustTorqueLocalNm = FVector::ZeroVector;
	LastAppliedThrustN = 0.0;
	LastHostEngineThrustN = 0.0;
	LastAppliedStepLoads = {};
	ForceLedger.Reset();
	if (bLandedSleep)
	{
		if (bAircraftGear) { bAircraftGearOnGround = AreAircraftWheelsUsable(); }
		// A player holding the throttle axis has to wake the hull even before the
		// throttle value ramps up: while asleep the integrator never runs, so the
		// axis would otherwise be sampled forever without moving the throttle.
		const bool bThrottleHeld = FMath::Abs(VirtualThrottleAxis) > 0.05f;
		// Any throttle at all means the hull must be simulating: a craft woken by a
		// single key tap only reaches a few hundredths before the axis is released,
		// and a 0.05 threshold would leave it asleep with the engine commanded.
		bool bThrottleWake = Throttle > 0.0 || bThrottleHeld;
		const bool bRcsWake = RcsRemainingSec > 0.0 || !RcsTranslationInput.IsNearlyZero();
		const bool bAttitudeInput =
			!FMath::IsNearlyZero(PitchInput) || !FMath::IsNearlyZero(YawInput)
			|| !FMath::IsNearlyZero(RollInput) || !FMath::IsNearlyZero(VirtualPitchInput)
			|| !FMath::IsNearlyZero(VirtualYawInput) || !FMath::IsNearlyZero(VirtualRollInput);
		if (bThrottleWake && bHasLaunchPadSupport && !bLaunchClampReleased)
		{
			// Suction launch clamp: hold the rocket on the pad until engine thrust
			// actually exceeds its local weight, not merely throttle input.
			FCosmBodyInfo PadInfo;
			double PadGravity = 9.80665;
			const double R = ManualBodyState.PositionM.Size();
			if (Orbit->GetBodyInfoAtTime(ManualBody, LastStateUniverseTimeSec, PadInfo)
				&& PadInfo.GM > 0.0 && R > 1.0)
			{
				PadGravity = PadInfo.GM / (R * R);
			}
			const double RequestedThrustN = MaxThrustN * FMath::Clamp(Throttle, 0.0, 1.0);
			if (RequestedThrustN > GetWetMassKg() * PadGravity * 1.02)
			{
				bLaunchClampReleased = true;
				// Staging while clamped keeps the parent-child separation grace
				// alive through actual liftoff, until the lower stage is clear.
				if (SeparationIgnoreActor.IsValid())
				{
					SeparationIgnoreUntilUniverseSec = FMath::Max(
						SeparationIgnoreUntilUniverseSec,
						(LastStateUniverseTimeSec >= 0.0 ? LastStateUniverseTimeSec : 0.0) + 2.0);
				}
			}
			else
			{
				bThrottleWake = false;
			}
		}
		// RCS translation and (away from the launch clamp) pilot attitude input
		// must wake a sleeping hull too; otherwise the keys update the input state
		// but the integrator never runs and the craft looks completely unresponsive.
		bool bWake = bThrottleWake || bRcsWake;
		if (!bWake && bAttitudeInput && (!bHasLaunchPadSupport || bLaunchClampReleased))
		{
			bWake = true;
		}
		if (bWake)
		{
			bLandedSleep = false;
		}
		else
		{
			// Rest is a body-relative physics state, not a world-space pin.
			// The planet moves on rails; carrying ManualBodyState.PositionM with its center
			// keeps the vessel on the surface without controller teleports.
			FCosmBodyInfo RestInfo;
			const double PoseEpochSec = LastStateUniverseTimeSec;
			// Advance on the universe clock, not on wall time. At 100x the world
			// advances a hundred seconds per second; adding DeltaSeconds left the
			// anchor epoch behind by the warp factor, so the parked craft drifted
			// backwards along the orbit and only caught up once warp dropped.
			if (const UCosmTimeSubsystem* Clock = GetWorld()
				? GetWorld()->GetSubsystem<UCosmTimeSubsystem>() : nullptr)
			{
				LastStateUniverseTimeSec = Clock->GetUniverseTime();
			}
			else
			{
				LastStateUniverseTimeSec += FMath::Max(DeltaSeconds, 0.0);
			}
			if (Orbit->GetBodyInfoAtTime(ManualBody, LastStateUniverseTimeSec, RestInfo) && Origin)
			{
				LastAero = {};
				AdvanceThermal(RestInfo.SampleAir(ManualBodyState.PositionM.Size() - RestInfo.SurfaceRadiusM),
					FVector::ZeroVector, LastStateUniverseTimeSec - PoseEpochSec);
				// A spinning body cannot be described by a fixed universe-axis
				// offset: the ground would slide out from under the vessel. The
				// anchor is body-fixed and the whole state is re-evaluated from
				// the current universe time, so no integration error can build up.
				if (BodyAngularVelocity.SizeSquared() > 0.0)
				{
					if (!SurfaceAttachment.IsSet())
					{
						CosmAttachment::FCosmInertialState Current;
						// Capture at the pose epoch, then evaluate at the new clock time.
						// Otherwise the first sleeping tick loses one full spin increment.
						Current.RelPosM = ManualBodyState.PositionM;
						Current.Attitude = GetPhysicsAttitude();
						SurfaceAttachment = CosmAttachment::Capture(ManualBody, Current,
							RestInfo.RotationPeriodSec, RestInfo.AxialTiltDeg,
							PoseEpochSec >= 0.0 ? PoseEpochSec : LastStateUniverseTimeSec, FVector::ZeroVector);
					}
					const CosmAttachment::FCosmInertialState Attached =
						CosmAttachment::Evaluate(*SurfaceAttachment,
							RestInfo.RotationPeriodSec, RestInfo.AxialTiltDeg,
							LastStateUniverseTimeSec);
					UniPosM = RestInfo.UniPosM + Attached.RelPosM;
					// UniVelMps is body-relative everywhere else in this actor.
					UniVelMps = Attached.RelVelMps;
					ManualBodyState.PositionM = Attached.RelPosM;
					ManualBodyState.LinearVelocityMps = Attached.RelVelMps;
					ManualBodyState.AngularVelocityLocalRadPerSec = FVector::ZeroVector;
					ManualBodyState.Attitude = Attached.Attitude.GetNormalized();
					bManualAttitudeValid = true;
					PrevManualRelPosM = ManualBodyState.PositionM;
					PrevManualAttitude = ManualBodyState.Attitude;
					SetActorLocation(Origin->ToWorldCm(UniPosM));
					SetActorRotation(ManualBodyState.Attitude);
					LastPublishedAttitude = GetActorQuat();
					return;
				}
				UniPosM = RestInfo.UniPosM + ManualBodyState.PositionM;
				SetActorLocation(Origin->ToWorldCm(UniPosM));
			}
			// A resting vessel rides the surface when the planet really spins.
			// A static planet keeps the historical zero velocity, so the flag
			// stays reversible without touching recorded baselines.
			FVector RestVelocityMps = FVector::ZeroVector;
			if (RestInfo.SurfaceRadiusM > 0.0 && CVarSurfaceCorotation.GetValueOnGameThread() != 0
				&& BodyAngularVelocity.SizeSquared() > 0.0)
			{
				RestVelocityMps = FCosmBodyFrame::SurfaceVelocityMps(
					UniPosM, RestInfo.UniPosM, BodyAngularVelocity);
			}
			UniVelMps = RestVelocityMps;
			ManualBodyState.LinearVelocityMps = RestVelocityMps;
			ManualBodyState.AngularVelocityLocalRadPerSec = FVector::ZeroVector;
			PrevManualRelPosM = ManualBodyState.PositionM;
			PrevManualAttitude = ManualBodyState.Attitude;
			return;
		}
	}

	FCosmBodyInfo Info;
	if (!Orbit->GetBodyInfoAtTime(ManualBody, LastStateUniverseTimeSec, Info))
	{
		SyncManualFrameFromUniverse();
		if (!Orbit->GetBodyInfoAtTime(ManualBody, LastStateUniverseTimeSec, Info))
		{
			return;
		}
	}

	// Re-anchor using the centres and velocities at the vessel's existing epoch.
	// SoiBody is a query for presentation while ManualBody owns the integrator.
	const FCosmBodyHandle CurrentBody = Orbit->FindSOIBodyAtTime(UniPosM, LastStateUniverseTimeSec);
	if (CurrentBody != ManualBody)
	{
		FCosmBodyInfo NewInfo;
		if (!Orbit->GetBodyInfoAtTime(CurrentBody, LastStateUniverseTimeSec, NewInfo))
		{
			return;
		}
		ManualBodyState.PositionM += Info.UniPosM - NewInfo.UniPosM;
		ManualBodyState.LinearVelocityMps += Info.UniVelMps - NewInfo.UniVelMps;
		ManualBody = CurrentBody;
		SoiBody = CurrentBody;
		Info = NewInfo;
	}

	// The controller samples the full footprint including the deck every frame.
	// Background ships alone need the periodic bare-terrain fallback. Never replace
	// an authored pad plane, which co-rotates until SetGroundContact sees liftoff.
	if (bGroundContactValid && !bHasLaunchPadSupport && !IsPlayerControlled()
		&& BodyAngularVelocity.SizeSquared() > 0.0
		&& LastStateUniverseTimeSec - LastContactRadiusSampleSec > 0.25
		&& (!bTouchingTerrain || (ManualBodyState.LinearVelocityMps - FVector::CrossProduct(
			BodyAngularVelocity, ManualBodyState.PositionM)).SizeSquared() > 0.25))
	{
		LastContactRadiusSampleSec = LastStateUniverseTimeSec;
		const FString SampleBodyName = Info.Name.ToString();
		for (TActorIterator<ACosmPlanetActor> It(GetWorld()); It; ++It)
		{
			FCosmSurfaceSample Fresh;
			if (It->GetPlanetDefinition() && It->GetPlanetDefinition()->DisplayName.ToString() == SampleBodyName
				&& It->SampleSurface(ManualBody, LastStateUniverseTimeSec, ManualBodyState.PositionM, Fresh))
			{
				GroundContactRadiusM = Fresh.DatumRadiusM + Fresh.GetSurfaceHeightM();
				break;
			}
		}
	}
	// A hull placed at rest on a spinning body is, in the body frame, skimming
	// over the ground at omega x r: the first contact would read that as a
	// hundred-metre-per-second impact. Give a stationary hull the surface
	// velocity so it starts out co-rotating instead.
	if (bGroundContactValid && BodyAngularVelocity.SizeSquared() > 0.0 && ManualBodyState.LinearVelocityMps.SizeSquared() < 1.0)
	{
		const FVector SurfaceVelMps = FVector::CrossProduct(BodyAngularVelocity, ManualBodyState.PositionM);
		if ((ManualBodyState.LinearVelocityMps - SurfaceVelMps).SizeSquared() > 0.25)
		{
			ManualBodyState.LinearVelocityMps = SurfaceVelMps;
		}
	}
	const bool bUseGroundContact = bGroundContactValid && GroundContactBody == ManualBody;
	if (bAircraftGear && !bUseGroundContact)
	{
		// Above the ground-contact sampling band an aircraft is airborne even
		// if the wheels last touched the runway on an earlier step.
		bAircraftGearOnGround = false;
	}
	const FCosmVesselIntegrationSlice Slice = FCosmVesselDynamics::MakeManualSlice(DeltaSeconds, bUseGroundContact);
	const double SimSeconds = Slice.DurationSec;
	const double MassKg = GetWetMassKg();
	const FVector StepCenterLocalM = CenterOfMassLocalM;
	const FCosmInertiaTensor StepInertiaLocal = InertiaTensorLocalKgM2;
	const FCosmInertiaTensor StepInverseInertiaLocal = InverseInertiaTensorLocalKgM2;
	const FQuat Attitude = GetPhysicsAttitude();
	// Remember the pre-step pose for the renderer. The actor itself is only
	// published by Tick after all fixed steps of the frame have run.
	PrevManualRelPosM = ManualBodyState.PositionM;
	PrevManualAttitude = Attitude;
	FVector& RelPosM = ManualBodyState.PositionM;
	FVector& RelVelMps = ManualBodyState.LinearVelocityMps;
	FVector& OmegaLocalRad = ManualBodyState.AngularVelocityLocalRadPerSec;
	const FVector PrevRelPosM = RelPosM;
	const FVector PrevVelocityMps = RelVelMps;
	const bool bWasTouching = bTouchingTerrain;
	const bool bWasDamaged = bImpactDamage;
	const bool bWasBroken = bStructuralFailure;
	const int32 PreviousParts = StructureGraph.NumParts();
	FVector GravityAccelMps2 = FVector::ZeroVector;
	const double RadiusSquaredM = RelPosM.SizeSquared();
	if (RadiusSquaredM >= 1.0)
	{
		GravityAccelMps2 = -RelPosM * (Info.GM / (RadiusSquaredM * FMath::Sqrt(RadiusSquaredM)));
	}

	StepGravityLocal = Attitude.UnrotateVector(GravityAccelMps2);
	StepOriginLocal = StepCenterLocalM;
	StepOmegaLocal = OmegaLocalRad;
	// The ledger is the single authority for the step: linear and angular
	// integration below read its totals instead of accumulating parallel copies.
	RecordVesselForce(CosmStructure::ECosmLoadSource::Gravity, StepCenterLocalM, StepGravityLocal * MassKg);
	// Propulsion, aero and heating share the same pre-integration atmosphere and wind.
	const double AltM = RelPosM.Size() - Info.SurfaceRadiusM;
	// Air co-rotates with the surface: aero sees velocity relative to the
	// atmosphere, not to the inertial frame. Zero when the planet is static.
	FVector AirRelativeVelMps = RelVelMps;
	if (CVarSurfaceCorotation.GetValueOnGameThread() != 0 && BodyAngularVelocity.SizeSquared() > 0.0)
	{
		AirRelativeVelMps -= FCosmBodyFrame::SurfaceVelocityMps(
			UniPosM, Info.UniPosM, BodyAngularVelocity);
	}
	const FCosmAirSample Air = Info.SampleAir(AltM);
	UpdateEngineGimbal(SimSeconds);
	const double CurrentStageFuel = GetCurrentStageFuelKg();
	double ThrustN = 0.0;
	FVector EngineAccelMps2 = FVector::ZeroVector;
	const int32 EngineRowStart = ForceLedger.Rows.Num();
	if (!DockedHulls.IsEmpty())
	{
		if (SimSeconds > 0.0)
		{
			FStackEngineStepResult StepResult;
			ComputeStackEngineThrust(SimSeconds, Throttle, Info, AltM, Air, AirRelativeVelMps, StepCenterLocalM, StepResult);
			ThrustN = StepResult.NetThrustN;
			EngineAccelMps2 = StepResult.ForceLocalN.IsNearlyZero()
				? FVector::ZeroVector : Attitude.RotateVector(StepResult.ForceLocalN / MassKg);
			ThrustTorqueLocalNm = StepResult.TorqueLocalNm;
			if (Throttle > 0.0 && !StepResult.bAnyCapability)
			{
				CutThrottle();
				if (GEngine)
				{
					GEngine->AddOnScreenDebugMessage(-1, 3.0f, FColor::Orange,
						TEXT("STACK FLAMEOUT: no selected engine has fuel"));
				}
			}
		}
	}
	else if (SimSeconds > 0.0 && Throttle > 0.0 && MaxThrustN > 0.0 && CurrentStageFuel > 0.0)
	{
		// Air-breathing engines lapse with flight Mach and ambient density; rocket
		// and other constant-thrust engines keep their full rated thrust.
		const double ThrustScale = StageThrustScale(Info, AltM, Air, AirRelativeVelMps);
		const double RequestedThrustN = MaxThrustN * Throttle * ThrustScale;
		const double RequestedBurnKg = RequestedThrustN
			/ (FMath::Max(IspSec, 1.0) * 9.80665) * SimSeconds;
		const double BurnKg = CosmCheats::bInfiniteFuel
			? RequestedBurnKg : FMath::Min(RequestedBurnKg, CurrentStageFuel);
		ThrustN = RequestedBurnKg > 0.0 ? RequestedThrustN * (BurnKg / RequestedBurnKg) : 0.0;
		// Record the thrust against the parts that produced it, at their own
		// mounts and along each nozzle's actual gimbal direction. The structural
		// ledger and the rigid-body moment both come from these rows.
		FVector EngineForceLocalN = FVector::ZeroVector;
		FVector EngineTorqueLocalNm = FVector::ZeroVector;
		bool bAnyEnginePart = false;
		if (VesselDefinition && MaxThrustN > 0.0)
		{
			const double EngineFlowKgPerSec = CosmCheats::bInfiniteFuel
				? 0.0 : BurnKg / FMath::Max(SimSeconds, UE_DOUBLE_SMALL_NUMBER);
			for (const int32 PartIndex : StageEngineIndices)
			{
				if (!VesselDefinition->Parts.IsValidIndex(PartIndex)) { continue; }
				const FCosmVesselPartInstance& EngineInstance = VesselDefinition->Parts[PartIndex];
				const UPartDefinition* EnginePart = EngineInstance.Part;
				if (!EnginePart || EngineInstance.Stage != CurrentStage) { continue; }
				const double PartThrustN = FMath::Max(EnginePart->Engine.MaxThrustN, 0.0);
				if (PartThrustN <= 0.0) { continue; }
				bAnyEnginePart = true;
				const FVector MountM = GetEnginePivotLocalM(PartIndex);
				const FVector DirLocal = ComputeEngineThrustDirectionLocal(
					FMath::DegreesToRadians(EnginePart->Engine.GimbalRangeDeg), MountM);
				const double ShareThrustN = ThrustN * PartThrustN / MaxThrustN;
				RecordStepForce(PartIndex, CosmStructure::ECosmLoadSource::Engine,
					MountM, DirLocal * ShareThrustN,
					EngineFlowKgPerSec * PartThrustN / MaxThrustN);
				EngineForceLocalN += DirLocal * ShareThrustN;
				EngineTorqueLocalNm += FVector::CrossProduct(
					MountM - StepCenterLocalM, DirLocal * ShareThrustN);
			}
		}
		if (!bAnyEnginePart)
		{
			EngineForceLocalN = FVector::UpVector * ThrustN;
			EngineTorqueLocalNm = FVector::CrossProduct(
				StageThrustCenterLocalM - StepCenterLocalM, EngineForceLocalN);
		}
		EngineAccelMps2 = Attitude.RotateVector(EngineForceLocalN / MassKg);
		ThrustTorqueLocalNm = EngineTorqueLocalNm;
		LastHostEngineThrustN = ThrustN;
		if (!CosmCheats::bInfiniteFuel)
		{
			StageFuelKg[CurrentStage] = FMath::Max(CurrentStageFuel - BurnKg, 0.0);
			FuelKg = GetTotalActiveFuelKg();
			UpdatePhysicsMass();
		}
		if (GetCurrentStageFuelKg() <= 0.0)
		{
			CutThrottle();
			if (GEngine)
			{
				GEngine->AddOnScreenDebugMessage(
					-1, 3.0f, FColor::Orange,
					TEXT("STAGE FLAMEOUT: tanks empty, press Space to stage"));
			}
		}
	}
	else if (Throttle > 0.0 && VesselDefinition && (CurrentStageFuel <= 0.0 || MaxThrustN <= 0.0))
	{
		CutThrottle();
	}
	else if (Throttle > 0.0 && !VesselDefinition)
	{
		EngineAccelMps2 = Attitude.RotateVector(FVector::UpVector) * (MaxThrustAccelMps2 * Throttle);
	}
	if (DockedHulls.IsEmpty()) { LastHostEngineThrustN = ThrustN; }
	LastAppliedThrustN = ThrustN;
	LastAppliedStepLoads = CosmStructure::CaptureAppliedStepLoads(ThrustN, ThrustTorqueLocalNm, MassKg, LastStateUniverseTimeSec);
	if (SimSeconds > 0.0 && !EngineAccelMps2.IsNearlyZero())
	{
		// A hull without authored engine parts still needs its thrust in the ledger;
		// book the resultant at the thrust first moment so the moment is preserved.
		if (ForceLedger.Rows.Num() == EngineRowStart)
		{
			RecordVesselForce(CosmStructure::ECosmLoadSource::Engine,
				VesselDefinition ? StageThrustCenterLocalM : StepCenterLocalM,
				Attitude.UnrotateVector(EngineAccelMps2) * MassKg);
		}
		EngineDeltaVMps += EngineAccelMps2 * SimSeconds;
	}

	// Solve stick and translation together before the ledger is consumed.
	FVector ControlTorqueNm = FVector::ZeroVector;
	FVector RcsDemandNm = FVector::ZeroVector;
	const bool bJetControl = HasRcs() && bRcsEnabled && CanSteerAfterDamage();
	if (bJetControl) { StepAttitudeControl(SimSeconds, ControlTorqueNm, &RcsDemandNm); }
	IntegrateRcs(SimSeconds, StepCenterLocalM, RcsDemandNm);
	// Aerodynamic forces, evaluated against the air the vessel is moving through.
	const FCosmAeroFlow Flow = MakeAeroFlow(Air, AirRelativeVelMps, Attitude, StepCenterLocalM, MassKg, ThrustN);
	ApplyAeroLoads(Flow, Attitude, false);
	if (LastAero.DensityKgM3 > 0.0)
	{
		// The canopy state machine runs every step: the drogue opens first, the
		// main follows once the hull has settled below its altitude gate.
		AdvanceChuteDeployment(RecoveryAltitudeM(Info, AltM),
			FVector::DotProduct(RelVelMps, RelPosM.GetSafeNormal()),
			LastAero.DynamicPressurePa, SimSeconds);
	}
	AdvanceThermalFlow(Air, Flow, Attitude, SimSeconds);

	// Terrain contact physics. The default S25 path feeds the vessel rigid
	// body into FCosmConstraintSolver (legs/belly against the local terrain
	// plane, soft constraints + friction + warm start + NGS hard correction);
	// CVar cosm.RigidBody.Solver=0 keeps the legacy spring/damper and
	// velocity-postprocess path for rollback and comparison.
	constexpr double SpringK = 60.0;
	constexpr double SpringC = 15.5;
	// The pad support is an authored flight-root plane. Free feet are measured
	// against the actual ground; the belly only contributes after it touches.
	const bool bGear = bUseGroundContact && !bHasLaunchPadSupport && !LegTipLocalM.IsEmpty()
		&& (!bAircraftGear || AreAircraftWheelsUsable());
	const bool bMultiPointHull = bUseGroundContact && !bHasLaunchPadSupport
		&& CVarContactMultiPointHull.GetValueOnGameThread() != 0
		&& !HullContactPointsLocalM.IsEmpty();
	double GearReachM = 0.0;
	if (bGear)
	{
		for (const FVector& Tip : LegTipLocalM) { GearReachM = FMath::Max(GearReachM, Tip.Size()); }
	}
	const double RestDist = GroundContactRadiusM + (bGear ? BellyClearanceM : GroundContactOffsetM);
	const int32 Substeps = Slice.TranslationSubsteps;
	const double SubDelta = Slice.GetTranslationSubstepSec();
	int32 PerfSubsteps = Substeps;
	// Linear acceleration comes from the ledger; each substep adds only its
	// own contact rows, which are accumulated into the same ledger.
	const CosmStructure::FCosmPartLoadSum BaseLoads = ForceLedger.SumAbout(StepCenterLocalM);
	const FVector BaseAccelMps2 = Attitude.RotateVector(BaseLoads.ForceN / FMath::Max(MassKg, 1.0));
	FVector ImpactAccelLocalMps2 = FVector::ZeroVector;
	auto ObserveContact = [&](const FVector& ContactPointM, const FVector& IncomingMps, const FVector& SurfaceRelative)
	{
		if (!bTouchingTerrain)
		{
			bTouchingTerrain = true;
			// Keep the existing body-frame event contract. Damage uses the
			// velocity of the contact point relative to the rotating surface.
			LastTerrainContactMps = IncomingMps;
			LastSurfaceContactMps = SurfaceRelative;
			// Rebuilding a fractured Chaos hull clears the contact manifold.
			// Keep the contact state, but don't publish the same crash twice
			// while the impact cooldown is active, even across solver changes.
			const double SinceImpactSec = LastStateUniverseTimeSec - LastImpactDamageTimeSec;
			if (SinceImpactSec >= 0.0 && SinceImpactSec < 0.5) { return; }
			// A new contact after clearing the surface can break another joint.
			// Resting contacts remain debounced by bTouchingTerrain, and a short
			// cooldown keeps rough-terrain chatter from re-triggering impact damage,
			// fracture diagnostics and the HUD warning on every step.
			FVector ImpactRelative = SurfaceRelative;
			if (bAircraftGear && AreAircraftWheelsUsable())
			{
				// Wheeled aircraft roll and lift off horizontally: forward speed
				// over the runway is not an impact. Only motion into the surface
				// counts against the gear/hull tolerance.
				const FVector SurfaceUpM = RelPosM.GetSafeNormal();
				if (!SurfaceUpM.IsNearlyZero())
				{
					ImpactRelative = SurfaceUpM * FVector::DotProduct(SurfaceRelative, SurfaceUpM);
				}
			}
			if (ImpactRelative.SizeSquared() > FMath::Square(CrashToleranceMps))
			{
				LastImpactDamageTimeSec = LastStateUniverseTimeSec;
				ApplyContactDamage(ImpactRelative);
				// Equivalent deceleration from energy beyond the hull tolerance over
				// an assumed crush distance. Independent of frame and substep length.
				constexpr double CrushDistanceM = 0.25;
				const double Decel = (ImpactRelative.SizeSquared() - FMath::Square(CrashToleranceMps)) / (2.0 * CrushDistanceM);
				ImpactAccelLocalMps2 = Attitude.UnrotateVector(-ImpactRelative.GetSafeNormal()) * Decel;
			}
			OnTerrainContact.Broadcast(*this, ManualBody, ContactPointM, IncomingMps);
		}
	};

	FVector ContactTorqueImpulse = FVector::ZeroVector;
	double NormalImpulseNs = 0.0;
	int32 LoadedLegs = 0;
	auto SampleLegFloor = [&](const FVector& TipM, double ElapsedSec, FVector& PointM, FVector& Normal, FVector& Velocity)
	{
		FCosmSurfaceSample Floor;
		if (!FootSampler(GetWorld(), ManualBody, LastStateUniverseTimeSec + ElapsedSec, TipM, Floor, Normal)) { return false; }
		PointM = Floor.GetRadialUp() * (Floor.DatumRadiusM + Floor.GetFloorHeightM());
		Velocity = Floor.GetSurfaceVelocityMps();
		return true;
	};
	auto SurfaceGapAtPoint = [&](const FVector& PointWorldM, double ElapsedSec) -> double
	{
		FVector FloorPointM, Normal, Velocity;
		return SampleLegFloor(PointWorldM, ElapsedSec, FloorPointM, Normal, Velocity)
			? FVector::DotProduct(PointWorldM - FloorPointM, Normal) : TNumericLimits<double>::Max();
	};
	// Smallest signed gap between any contact feature and the ground, using the
	// same geometry as the manifolds (root plane, hull proxy supports, leg tips).
	// Orientation matters: after a fracture the surviving capsule can be upside
	// down, so its hull points may sit below the root origin even though the root
	// itself is high above the contact plane.
	auto LowestSurfaceGapM = [&](const FVector& PosM, const FQuat& Att, double ElapsedSec) -> double
	{
		if (!bUseGroundContact)
		{
			return TNumericLimits<double>::Max();
		}
		const double Dist = PosM.Size();
		if (Dist <= 1.0)
		{
			return TNumericLimits<double>::Max();
		}
		const FVector UpWorld = PosM / Dist;
		const FVector LocalUp = Att.UnrotateVector(UpWorld);
		// Root/launch-pad/belly anchor plane: positive gap means clear.
		double MinGap = Dist - RestDist;
		const double RootAltitudeM = Dist - GroundContactRadiusM;
		// Far above the ground no hull corner or foot can be near contact; skip
		// per-point PQS sampling (orbital flight calls this every fixed step).
		if (RootAltitudeM > 500.0)
		{
			return MinGap;
		}
		if (bMultiPointHull)
		{
			const int32 PointCount = FMath::Min(HullContactPointsLocalM.Num(), 8);
			const double PointMarginM = bGear ? 0.0 : HullContactMarginM;
			for (int32 PointIndex = 0; PointIndex < PointCount; ++PointIndex)
			{
				const FVector PointLocalM = HullContactPointsLocalM[PointIndex]
					- FVector(0.0, 0.0, PointMarginM);
				const FVector PointWorldM = PosM + Att.RotateVector(PointLocalM);
				const double Gap = FootSampler
					? SurfaceGapAtPoint(PointWorldM, ElapsedSec)
					: FVector::DotProduct(PointWorldM, UpWorld) - GroundContactRadiusM;
				MinGap = FMath::Min(MinGap, Gap);
			}
		}
		if (bGear && !LegTipLocalM.IsEmpty() && Dist - GroundContactRadiusM < GearReachM + 100.0)
		{
			const double RootHeight = Dist - GroundContactRadiusM;
			for (const FVector& Tip : LegTipLocalM)
			{
				const FVector TipWorldM = PosM + Att.RotateVector(Tip);
				const double Gap = FootSampler
					? SurfaceGapAtPoint(TipWorldM, ElapsedSec)
					: RootHeight + FVector::DotProduct(Tip, LocalUp);
				MinGap = FMath::Min(MinGap, Gap);
			}
		}
		return MinGap;
	};
	constexpr double ContactSolverActivationGapM = 2.0;
	const bool bUsedContactSolver = bUseGroundContact
		&& CVarRigidBodySolver.GetValueOnGameThread() != 0
		&& LowestSurfaceGapM(RelPosM, ManualBodyState.Attitude, 0.0) <= ContactSolverActivationGapM;
	LastContactPointCount = 0;

	if (bUsedContactSolver)
	{
		// Legacy kinematic fallback only. The physical path drives the same
		// stick input through engine gimbal + reaction-wheel torque below.
		if (!bTorqueAttitude && CanSteerAfterDamage()
			&& (PitchInput != 0.0f || YawInput != 0.0f || RollInput != 0.0f
				|| VirtualPitchInput != 0.0f || VirtualYawInput != 0.0f || VirtualRollInput != 0.0f))
		{
			constexpr double PitchRateDeg = 20.0;
			constexpr double YawRateDeg = 15.0;
			constexpr double RollRateDeg = 30.0;
			const double EffectivePitch = static_cast<double>(PitchInput + VirtualPitchInput);
			const double EffectiveYaw = static_cast<double>(YawInput + VirtualYawInput);
			const double EffectiveRoll = static_cast<double>(RollInput + VirtualRollInput);
			const FRotator DeltaRot(
				EffectivePitch * PitchRateDeg * SimSeconds,
				EffectiveYaw * YawRateDeg * SimSeconds,
				EffectiveRoll * RollRateDeg * SimSeconds);
			ManualBodyState.Attitude = (ManualBodyState.Attitude * DeltaRot.Quaternion()).GetNormalized();
		}
		if (!bJetControl && CanSteerAfterDamage())
		{
			StepAttitudeControl(SimSeconds, ControlTorqueNm);
		}

		const double DistStart = RelPosM.Size();
		const FVector Up = DistStart > 1.0 ? RelPosM / DistStart : FVector::UpVector;
		auto MakeSoftMaterial = [MassKg](double StiffnessAccelPerSec2, double DampingAccelPerSec,
			const FCosmContactMaterial& PartContacts)
		{
			// Combine the part proxy's material with the default terrain
			// material (rock/soil); per-biome layers can supply their own
			// material later through the same combination rule.
			FCosmContactMaterial Part;
			Part.FrictionStatic = FMath::Max(PartContacts.FrictionStatic, 0.0);
			Part.FrictionDynamic = FMath::Max(PartContacts.FrictionDynamic, 0.0);
			Part.Restitution = FMath::Max(PartContacts.Restitution, 0.0);
			FCosmContactMaterial Terrain;
			Terrain.FrictionStatic = 0.8;
			Terrain.FrictionDynamic = 0.8;
			Terrain.Restitution = 0.0;
			FCosmContactMaterial Material = CosmContact::CombineMaterials(Part, Terrain);
			Material.StiffnessNPerM = MassKg * StiffnessAccelPerSec2;
			Material.DampingNsPerM = MassKg * DampingAccelPerSec;
			return Material;
		};

		constexpr int32 BellyFeatureId = 100000;
		TArray<FCosmContactManifold> Manifolds;
		Manifolds.Reserve(2);
		if (bGear && !LegTipLocalM.IsEmpty())
		{
			if (bAircraftGear)
			{
				// Wheeled aircraft gear: normal support and rolling/braking friction
				// act at every wheel contact directly. A body-origin no-slip anchor
				// would hold the aircraft still under thrust, so it is omitted here.
				// Stiffer that the generic belly/leg spring keeps the stance crisp.
				constexpr double GearSpringK = 180.0;
				constexpr double GearDamping = 24.0;
				const int32 FootCount = LegTipLocalM.Num();
				const double Share = 1.0 / static_cast<double>(FMath::Max(FootCount, 1));
				const double Mu = Throttle > 0.05 ? AircraftGearRollingFriction : AircraftGearBrakeFriction;
				FCosmContactManifold& Wheels = Manifolds.AddDefaulted_GetRef();
				Wheels.BodyA = 0;
				Wheels.BodyB = INDEX_NONE;
				Wheels.Normal = Up;
				Wheels.PlaneOffset = GroundContactRadiusM;
				Wheels.StaticSurfaceAngularVelocity = BodyAngularVelocity;
				if (FootSampler) { Wheels.SampleFloor = SampleLegFloor; }
				Wheels.Material = FCosmContactMaterial();
				Wheels.Material.FrictionStatic = Mu;
				Wheels.Material.FrictionDynamic = Mu;
				Wheels.Material.Restitution = 0.0;
				Wheels.Material.StiffnessNPerM = MassKg * GearSpringK * Share;
				Wheels.Material.DampingNsPerM = MassKg * GearDamping * Share;
				Wheels.Points.Reserve(FootCount);
				for (int32 FootIndex = 0; FootIndex < FootCount; ++FootIndex)
				{
					FCosmContactPoint Point;
					Point.FeatureId = FootIndex;
					Point.PointLocalM = LegTipLocalM[FootIndex];
					Wheels.Points.Add(Point);
				}
			}
			else
			{
			// Legs carry the normal support at every foot, but friction is solved
			// once at a body-origin anchor on the leg-reach plane: four simultaneous
			// no-slip soft contacts on a tall hull over-constrain the frictional
			// system and let lateral velocity/roll grow exponentially under the
			// single-pass normal/friction ordering (PadStability drifted ~7 cm).
			// A friction anchor at foot level still grew ~2x/s; moving it to the
			// origin matches the stable belly anchor. It shares the same total leg
			// stiffness (N+1 shares), so equilibrium compression and per-foot loads
			// stay unchanged.
			const int32 FootCount = LegTipLocalM.Num();
			const double Share = 1.0 / static_cast<double>(FootCount + 1);
			FCosmContactManifold& Legs = Manifolds.AddDefaulted_GetRef();
			Legs.BodyA = 0;
			Legs.BodyB = INDEX_NONE;
			Legs.Normal = Up;
			Legs.PlaneOffset = GroundContactRadiusM;
			Legs.StaticSurfaceAngularVelocity = BodyAngularVelocity;
			if (FootSampler) { Legs.SampleFloor = SampleLegFloor; }
			Legs.Material = MakeSoftMaterial(
				SpringK * CosmRecovery::LegSpringScale(true) * Share,
				SpringC * CosmRecovery::LegDampingScale(true) * Share,
				LegContactMaterial);
			Legs.Material.FrictionStatic = 0.0;
			Legs.Material.FrictionDynamic = 0.0;
			Legs.Points.Reserve(FootCount);
			double LegReachDownM = -TNumericLimits<double>::Max();
			for (int32 FootIndex = 0; FootIndex < FootCount; ++FootIndex)
			{
				FCosmContactPoint Point;
				Point.FeatureId = FootIndex;
				Point.PointLocalM = LegTipLocalM[FootIndex];
				Legs.Points.Add(Point);
				LegReachDownM = FMath::Max(LegReachDownM, -LegTipLocalM[FootIndex].Z);
			}
			if (LegReachDownM < -1.0e30) { LegReachDownM = 0.0; }

			// Friction/normal anchor at the body origin with the leg-reach plane
			// (matches the stable belly anchor scheme; a friction point at foot
			// level with four soft leg normal points still drifted ~2x/s).
			FCosmContactManifold& LegAnchor = Manifolds.AddDefaulted_GetRef();
			LegAnchor.BodyA = 0;
			LegAnchor.BodyB = INDEX_NONE;
			LegAnchor.Normal = Up;
			LegAnchor.PlaneOffset = GroundContactRadiusM + LegReachDownM;
			LegAnchor.StaticSurfaceAngularVelocity = BodyAngularVelocity;
			LegAnchor.Material = MakeSoftMaterial(
				SpringK * CosmRecovery::LegSpringScale(true) * Share,
				SpringC * CosmRecovery::LegDampingScale(true) * Share,
				LegContactMaterial);
			FCosmContactPoint AnchorPoint;
			AnchorPoint.FeatureId = 90000;
			AnchorPoint.PointLocalM = FVector::ZeroVector;
			LegAnchor.Points.Add(AnchorPoint);
			}
		}
		if (bMultiPointHull)
		{
			// Lower-hull proxy corners sampled against the local terrain
			// normal/height. Friction is solved once at the footprint centre
			// anchor instead of redundantly at every corner: four simultaneous
			// no-slip point constraints on a tall hull over-constrain the
			// frictional system and let lateral velocity grow under the solver's
			// single-pass normal/friction ordering.
			const int32 PointCount = FMath::Min(HullContactPointsLocalM.Num(), 8);
			const double Share = 1.0 / static_cast<double>(FMath::Max(PointCount + 1, 2));
			const double PointMarginM = bGear ? 0.0 : HullContactMarginM;
			FCosmContactManifold& Belly = Manifolds.AddDefaulted_GetRef();
			Belly.BodyA = 0;
			Belly.BodyB = INDEX_NONE;
			Belly.Normal = Up;
			Belly.PlaneOffset = GroundContactRadiusM;
			Belly.StaticSurfaceAngularVelocity = BodyAngularVelocity;
			Belly.Material = MakeSoftMaterial(SpringK * Share, SpringC * Share, HullContactMaterial);
			Belly.Material.FrictionStatic = 0.0;
			Belly.Material.FrictionDynamic = 0.0;
			if (FootSampler) { Belly.SampleFloor = SampleLegFloor; }
			Belly.Points.Reserve(PointCount);
			for (int32 PointIndex = 0; PointIndex < PointCount; ++PointIndex)
			{
				const FVector PointLocal = HullContactPointsLocalM[PointIndex]
					- FVector(0.0, 0.0, PointMarginM);
				FCosmContactPoint Point;
				Point.FeatureId = BellyFeatureId + PointIndex;
				Point.PointLocalM = PointLocal;
				Belly.Points.Add(Point);
			}

			// Friction/normal anchor kept at the reference root height (the
			// legacy single-point contact location) so the frictional coupling
			// stays above the centre of mass and remains dissipative; the
			// distributed support corners above carry the contact torque.
			FCosmContactManifold& FrictionAnchor = Manifolds.AddDefaulted_GetRef();
			FrictionAnchor.BodyA = 0;
			FrictionAnchor.BodyB = INDEX_NONE;
			FrictionAnchor.Normal = Up;
			FrictionAnchor.PlaneOffset = RestDist;
			FrictionAnchor.StaticSurfaceAngularVelocity = BodyAngularVelocity;
			FrictionAnchor.Material = MakeSoftMaterial(SpringK * Share, SpringC * Share, HullContactMaterial);
			FCosmContactPoint AnchorPoint;
			AnchorPoint.FeatureId = BellyFeatureId + PointCount;
			AnchorPoint.PointLocalM = FVector::ZeroVector;
			FrictionAnchor.Points.Add(AnchorPoint);
		}
		else
		{
			FCosmContactManifold& Belly = Manifolds.AddDefaulted_GetRef();
			Belly.BodyA = 0;
			Belly.BodyB = INDEX_NONE;
			Belly.Normal = Up;
			Belly.PlaneOffset = RestDist;
			Belly.StaticSurfaceAngularVelocity = BodyAngularVelocity;
			// Launch-pad support / legacy single radial belly plane.
			Belly.Material = MakeSoftMaterial(SpringK, SpringC, HullContactMaterial);
			FCosmContactPoint Point;
			Point.FeatureId = BellyFeatureId;
			Point.PointLocalM = FVector::ZeroVector;
			Belly.Points.Add(Point);
		}

		const CosmStructure::FCosmPartLoadSum PreContactLoads = ForceLedger.SumAbout(StepCenterLocalM);
		const FVector SolverAccelMps2 = Attitude.RotateVector(
			PreContactLoads.ForceN / FMath::Max(MassKg, 1.0));
		const FVector SolverTorqueLocal = PreContactLoads.TorqueNm + ControlTorqueNm;

		FCosmConstraintSolverOptions SolverOptions;
		SolverOptions.SubstepsPerStep = FMath::Clamp(CVarRigidBodySubsteps.GetValueOnGameThread(), 1, 4);
		SolverOptions.VelocityIterations = 6;
		SolverOptions.PositionIterations = 2;
		SolverOptions.bWarmStart = true;
		FCosmConstraintSolver Solver;
		Solver.SetOptions(SolverOptions);
		PerfSubsteps = SolverOptions.SubstepsPerStep;

		TArray<FCosmVesselRigidBodyState*> SolverBodies{ &ManualBodyState };
		TArray<FVector> SolverAccels{ SolverAccelMps2 };
		TArray<FVector> SolverTorques{ SolverTorqueLocal };
		// Local airflow already accounts for body rotation in the torque ledger.
		TArray<bool> SolverDamping{ false };
		const FVector LatestCenterLocalM = ManualBodyState.CenterOfMassLocalM;
		const FCosmInertiaTensor LatestInertiaLocal = ManualBodyState.InertiaLocalKgM2;
		const FCosmInertiaTensor LatestInverseInertiaLocal = ManualBodyState.InverseInertiaLocalKgM2;
		ManualBodyState.CenterOfMassLocalM = StepCenterLocalM;
		ManualBodyState.InertiaLocalKgM2 = StepInertiaLocal;
		ManualBodyState.InverseInertiaLocalKgM2 = StepInverseInertiaLocal;
		const FCosmContactStepResult SolverResult = Solver.Step(
			SimSeconds, SolverBodies, Manifolds, SolverAccels, SolverTorques, SolverDamping,
			&ManualContactCache);
		ManualBodyState.CenterOfMassLocalM = LatestCenterLocalM;
		ManualBodyState.InertiaLocalKgM2 = LatestInertiaLocal;
		ManualBodyState.InverseInertiaLocalKgM2 = LatestInverseInertiaLocal;
		LastContactPointCount = SolverResult.ActiveContactPoints;
		CosmPerf::SetGauge(GetVesselPerfMetrics().ContactCount, SolverResult.ActiveContactPoints);
		CosmPerf::SetGauge(GetVesselPerfMetrics().ConstraintRows, SolverResult.ActiveContactPoints * 3);
		CosmPerf::SetGauge(GetVesselPerfMetrics().SolverIterations, SolverResult.VelocityIterations);
		CosmPerf::SetGauge(GetVesselPerfMetrics().SolverResidual, SolverResult.MaxResidualMps);
		CosmPerf::SetGauge(GetVesselPerfMetrics().MaxPenetrationM, SolverResult.MaxPenetrationM);

		// First contact event: legs take precedence over the belly, and among
		// simultaneous feet use the largest closing speed (matching SolveGear).
		if (!bTouchingTerrain && !SolverResult.Events.IsEmpty())
		{
			const int32 FirstSubstep = SolverResult.Events[0].Substep;
			const FCosmContactEvent* BestGear = nullptr;
			const FCosmContactEvent* BestOther = nullptr;
			double BestGearClosing = -TNumericLimits<double>::Max();
			for (const FCosmContactEvent& Event : SolverResult.Events)
			{
				if (Event.Substep != FirstSubstep)
				{
					break;
				}
				const bool bIsLegEvent = bGear && Event.ManifoldIndex == 0;
				if (bIsLegEvent)
				{
					const double Closing = -FVector::DotProduct(
						Event.RelativeVelocityWorldMps, Event.Normal);
					if (!BestGear || Closing > BestGearClosing)
					{
						BestGear = &Event;
						BestGearClosing = Closing;
					}
				}
				else if (!BestOther)
				{
					BestOther = &Event;
				}
			}
			if (const FCosmContactEvent* Chosen = BestGear ? BestGear : BestOther)
			{
				const FVector Hit = Chosen->PointWorldM - Chosen->Normal * Chosen->SeparationM;
				ObserveContact(Hit, Chosen->BodyReferenceVelocityWorldMps,
					Chosen->RelativeVelocityWorldMps);
			}
		}

		int32 Offset = 0;
		// Multi-point hull contact forces are summed into one hull-level row
		// per step, matching the legacy single-plane ledger contract (the
		// solver still carries the per-point force/torque into the body state).
		FVector HullContactForceLocalN = FVector::ZeroVector;
		for (int32 ManifoldIndex = 0; ManifoldIndex < Manifolds.Num(); ++ManifoldIndex)
		{
			const FCosmContactManifold& Manifold = Manifolds[ManifoldIndex];
			const bool bLegManifold = bGear && ManifoldIndex == 0;
			for (int32 PointIndex = 0; PointIndex < Manifold.Points.Num(); ++PointIndex)
			{
				const int32 ResultIndex = Offset + PointIndex;
				if (SolverResult.PointResults.IsValidIndex(ResultIndex))
				{
					const FCosmContactPointResult& PointResult = SolverResult.PointResults[ResultIndex];
					const FVector ImpulseWorld = PointResult.TotalNormalImpulseWorldNs
						+ PointResult.TotalTangentImpulseWorldNs;
					const FVector ImpulseLocal = Attitude.UnrotateVector(ImpulseWorld);
					const FVector ForceLocalN = ImpulseLocal / FMath::Max(SimSeconds, UE_DOUBLE_SMALL_NUMBER);
					if (bLegManifold)
					{
						const int32 FootIndex = Manifold.Points[PointIndex].FeatureId;
						if (PointResult.bHadContact)
						{
							++LoadedLegs;
						}
						if (!ForceLocalN.IsNearlyZero() && LegTipPartIndex.IsValidIndex(FootIndex))
						{
							RecordStepForce(LegTipPartIndex[FootIndex],
								CosmStructure::ECosmLoadSource::Gear,
								Manifold.Points[PointIndex].PointLocalM, ForceLocalN);
						}
						ContactTorqueImpulse += FVector::CrossProduct(
							Manifold.Points[PointIndex].PointLocalM - StepCenterLocalM, ImpulseLocal);
					}
					else if (!ForceLocalN.IsNearlyZero())
					{
						HullContactForceLocalN += ForceLocalN;
					}
					NormalImpulseNs += PointResult.TotalNormalImpulseNs;
				}
			}
			Offset += Manifold.Points.Num();
		}
		if (!HullContactForceLocalN.IsNearlyZero())
		{
			RecordVesselForce(CosmStructure::ECosmLoadSource::Contact,
				StepCenterLocalM, HullContactForceLocalN);
		}
		// Preserve the first impact through chatter. Use the actual post-step
		// contact geometry (including rotated hull points and sampled feet), not
		// only the root-to-plane distance: an upside-down survivor can rest on
		// its pod while the root origin sits metres above the contact plane.
		const double EndGapM = LowestSurfaceGapM(RelPosM, ManualBodyState.Attitude, SimSeconds);
		// Positive gap means the closest contact feature is clear of the ground.
		if (!bUseGroundContact || EndGapM > 0.25)
		{
			bTouchingTerrain = false;
			LastTerrainContactMps.Reset();
			LastSurfaceContactMps.Reset();
		}
		if (bAircraftGear)
		{
			// Soft wheel contacts only become active once separation goes
			// negative; keep "on the gear" true while the tires still touch or
			// hover within a few centimetres of the deck during the first step.
			bAircraftGearOnGround = AreAircraftWheelsUsable() && bUseGroundContact
				&& (NormalImpulseNs > 0.0 || EndGapM < 0.05);
		}
	}
	else
	{
		// Legacy S24 terrain contact path (spring/damper + friction postprocess).
		// Drop any warm-start history so returning to the solver later starts clean.
		ManualContactCache.Reset();
		for (int32 Step = 0; Step < Substeps; ++Step)
		{
			FVector StepAccel = BaseAccelMps2;
			double FootDepth = -TNumericLimits<double>::Max();
			double Penetration = 0.0;
			FVector Up = FVector::ZeroVector;
			if (bUseGroundContact)
			{
				const double Dist = RelPosM.Size();
				if (Dist > 1.0)
				{
					Up = RelPosM / Dist;
					Penetration = RestDist - Dist;
					const FVector OverGround = RelVelMps - FVector::CrossProduct(BodyAngularVelocity, RelPosM);
					if (bGear && Dist - GroundContactRadiusM < GearReachM + 100.0)
					{
						TArray<CosmRecovery::FGearSupport, TInlineAllocator<8>> Supports;
						TArray<FVector, TInlineAllocator<8>> FloorPoints;
						if (FootSampler)
						{
							for (const FVector& Tip : LegTipLocalM)
							{
								const FVector TipM = RelPosM + Attitude.RotateVector(Tip);
								FVector Normal, Velocity;
								FVector& Point = FloorPoints.Add_GetRef(FVector::ZeroVector);
								auto& Support = Supports.AddDefaulted_GetRef();
								Support.DepthM = -TNumericLimits<double>::Max();
								if (!SampleLegFloor(TipM, Step * SubDelta, Point, Normal, Velocity)) { continue; }
								Support.Normal = Attitude.UnrotateVector(Normal);
								Support.RelativeVelocityMps = Attitude.UnrotateVector(RelVelMps - Velocity);
								Support.DepthM = (Point - TipM) | Normal;
							}
						}
						const FVector LocalUp = Attitude.UnrotateVector(Up);
						const auto Gear = CosmRecovery::SolveGear(LegTipLocalM, StepCenterLocalM, LocalUp,
							Dist - GroundContactRadiusM, Attitude.UnrotateVector(OverGround),
							FootSampler ? OmegaLocalRad : OmegaLocalRad - Attitude.UnrotateVector(BodyAngularVelocity),
							MassKg, SubDelta, Supports);
						FootDepth = Gear.DeepestM;
						LoadedLegs = FMath::Max(LoadedLegs, Gear.Contacts);
						if (Gear.Contacts > 0)
						{
							ObserveContact(FootSampler ? FloorPoints[Gear.ImpactFoot] : Up * GroundContactRadiusM,
								RelVelMps, Attitude.RotateVector(Gear.IncomingMps));
							for (const auto& Foot : Gear.Feet)
							{
								if (Foot.bContact && LegTipPartIndex.IsValidIndex(Foot.FootIndex))
								{
									RecordStepForce(LegTipPartIndex[Foot.FootIndex], CosmStructure::ECosmLoadSource::Gear,
										Foot.PointM, Foot.ForceN * (SubDelta / SimSeconds));
								}
							}
							StepAccel += Attitude.RotateVector(Gear.ForceN) / MassKg;
							ContactTorqueImpulse += Gear.TorqueNm * SubDelta;
							NormalImpulseNs += Gear.NormalForceN * SubDelta;
						}
					}
					if (Penetration > 0.0)
					{
						ObserveContact(Up * GroundContactRadiusM, RelVelMps, OverGround);
						const double Reaction = FMath::Max(0.0, SpringK * FMath::Min(Penetration, 5.0)
							- SpringC * (OverGround | Up));
						StepAccel += Up * Reaction;
						NormalImpulseNs += MassKg * Reaction * SubDelta;
						// Belly contact acts through the origin today; booking it at
						// the centre of mass preserves the existing zero moment.
						RecordVesselForce(CosmStructure::ECosmLoadSource::Contact, StepCenterLocalM,
							Attitude.UnrotateVector(Up) * (MassKg * Reaction * (SubDelta / SimSeconds)));
					}
				}
			}

			ManualBodyState.AdvanceTranslationSymplectic(StepAccel, SubDelta);

			if (bUseGroundContact)
			{
				const double Dist = RelPosM.Size();
				if (Dist > 1.0)
				{
					Up = RelPosM / Dist;
					Penetration = RestDist - Dist;
					if (Penetration > 0.0)
					{
						ObserveContact(Up * GroundContactRadiusM, RelVelMps, RelVelMps - FVector::CrossProduct(BodyAngularVelocity, RelPosM));
						const double RadialVel = FVector::DotProduct(RelVelMps, Up);
						// Friction acts against motion over the *ground*, and the ground
						// itself moves at omega x r. Zeroing the universe-frame tangent
						// would leave a parked vessel stationary in space while the
						// surface slides out from under it, so the target is the surface
						// velocity. With the rotation switch off this is exactly zero and
						// the block reduces to the historical behaviour.
						const FVector SurfaceVelMps = BodyAngularVelocity.SizeSquared() > 0.0
							? FVector::CrossProduct(BodyAngularVelocity, RelPosM)
							: FVector::ZeroVector;
						FVector Tangential = (RelVelMps - SurfaceVelMps) - Up * RadialVel;
						Tangential *= FMath::Exp(-6.0 * SubDelta);

						// Coulomb-style static friction: without it a resting stack
						// slowly slides downhill because the radial spring supports
						// only the normal component. This is still solved in the
						// body-relative integrator (no body/world pin).
						const double ContactNormalAccel = FMath::Max(
							SpringK * FMath::Min(Penetration, 5.0), 0.0);
						const double MaxFrictionDeltaV =
							0.8 * ContactNormalAccel * SubDelta;
						const double TangentialSpeed = Tangential.Size();
						if (TangentialSpeed <= MaxFrictionDeltaV + 0.1)
						{
							Tangential = FVector::ZeroVector;
						}
						else if (TangentialSpeed > 0.0)
						{
							Tangential -= Tangential
								* (MaxFrictionDeltaV / TangentialSpeed);
						}
						RelVelMps = SurfaceVelMps + Up * RadialVel + Tangential;

						// Never let a high-speed impact tunnel through the surface.
						if (Penetration > 1.0)
						{
							RelPosM = Up * RestDist;
							const double Inward = FVector::DotProduct(RelVelMps, Up);
							if (Inward < 0.0)
							{
								RelVelMps -= Up * Inward;
							}
						}
					}
				}
			}
			// Preserve the first impact through substep chatter around the contact plane.
			if (!bUseGroundContact || FMath::Max(Penetration, FootDepth) < -0.25)
			{
				bTouchingTerrain = false;
				LastTerrainContactMps.Reset();
				LastSurfaceContactMps.Reset();
			}
		}
	}
	if (bAircraftGear)
	{
		bAircraftGearOnGround = AreAircraftWheelsUsable() && bUseGroundContact && NormalImpulseNs > 0.0;
	}
	CosmPerf::AddCounter(GetVesselPerfMetrics().ManualSubsteps, PerfSubsteps);

	UniVelMps = RelVelMps;
	// A body-relative step this large in one frame is a state discontinuity, not
	// physics: report the inputs that caused it instead of letting a test see it
	// as an unexplained teleport.
	// Only surface/near-ground steps are expected to be small; orbital manual
	// flight legitimately moves kilometres per second and is not a teleport.
	const bool bNearGroundStep = bGroundContactValid
		&& RelPosM.Size() - GroundContactRadiusM < 5000.0;
	if (SimSeconds < 0.1 && FVector::Dist(RelPosM, PrevRelPosM) > 10.0 && bNearGroundStep)
	{
		UE_LOG(LogTemp, Warning,
			TEXT("CosmManualJump: %s d=%.1f m from (%.0f,%.0f,%.0f) to (%.0f,%.0f,%.0f) dt=%.4f sleep=%d pad=%d contact=%d"),
			*GetName(), FVector::Dist(RelPosM, PrevRelPosM),
			PrevRelPosM.X, PrevRelPosM.Y, PrevRelPosM.Z, RelPosM.X, RelPosM.Y, RelPosM.Z,
			SimSeconds, bLandedSleep ? 1 : 0, bHasLaunchPadSupport ? 1 : 0, bGroundContactValid ? 1 : 0);
	}
	// Leg contact torque stays in the ledger (gear rows at their foot points); the
	// rigid-body rotation below receives the whole step's torque from one place.
	{
		// Milestones: one line per state change, so two builds can be compared by the
		// sequence of things that happened instead of by a line-by-line profile diff.
		int32& LastStage = TraceState.Stage;
		int32& LastRails = TraceState.Rails;
		int32& LastBody = TraceState.Body;
		int32& LastThrottleOn = TraceState.ThrottleOn;
		int32& LastFault = TraceState.Fault;
		const int32 ThrottleOn = Throttle > 0.01 ? 1 : 0;
		const int32 Fault = bStructuralFailure ? 1 : 0;
		if (CVarProfileTrace.GetValueOnGameThread() != 0
			&& (CurrentStage != LastStage || (bOnRails ? 1 : 0) != LastRails
				|| ManualBody.Handle != LastBody || ThrottleOn != LastThrottleOn || Fault != LastFault))
		{
			UE_LOG(LogTemp, Display,
				TEXT("CosmMilestone %s t=%.1f stage=%d->%d rails=%d->%d body=%d->%d throttle=%d->%d fault=%d->%d r=%.1f km v=%.1f q=%.0f mass=%.0f"),
				*GetName(), LastStateUniverseTimeSec, LastStage, CurrentStage,
				LastRails, bOnRails ? 1 : 0, LastBody, ManualBody.Handle,
				LastThrottleOn, ThrottleOn, LastFault, Fault,
				RelPosM.Size() / 1000.0, RelVelMps.Size(), LastAero.DynamicPressurePa, GetWetMassKg());
			LastStage = CurrentStage;
			LastRails = bOnRails ? 1 : 0;
			LastBody = ManualBody.Handle;
			LastThrottleOn = ThrottleOn;
			LastFault = Fault;
		}
	}
	{
		double& LastProfileTraceSec = TraceState.LastProfileSec;
		if (CVarProfileTrace.GetValueOnGameThread() != 0
			&& LastStateUniverseTimeSec - LastProfileTraceSec >= 2.0)
		{
			LastProfileTraceSec = LastStateUniverseTimeSec;
			UE_LOG(LogTemp, Display,
				TEXT("CosmProfile %s t=%.0f r=%.1f km v=%.1f q=%.0f ma=%.2f thr=%.2f thrust=%.0f mass=%.0f stage=%d rails=%d"),
				*GetName(), LastStateUniverseTimeSec, RelPosM.Size() / 1000.0, RelVelMps.Size(),
				LastAero.DynamicPressurePa, LastAero.Mach, Throttle, LastAppliedThrustN,
				GetWetMassKg(), CurrentStage, bOnRails ? 1 : 0);
		}
	}
	LastStateUniverseTimeSec += SimSeconds;
	FCosmBodyInfo EndBody;
	if (Orbit->GetBodyInfoAtTime(ManualBody, LastStateUniverseTimeSec, EndBody))
	{
		UniPosM = EndBody.UniPosM + RelPosM;
	}

	StepAccelerationLocal = Attitude.UnrotateVector((RelVelMps - PrevVelocityMps) / FMath::Max(SimSeconds, UE_DOUBLE_SMALL_NUMBER));
	{
		// Rigid-body angular acceleration for the same step: I^-1 (tau - omega x I omega).
		const FVector StepTorqueLocal = ForceLedger.SumAbout(StepCenterLocalM).TorqueNm;
		StepAlphaLocal = StepInverseInertiaLocal.Multiply(StepTorqueLocal
			- FVector::CrossProduct(StepOmegaLocal, StepInertiaLocal.Multiply(StepOmegaLocal)));
		// The structural pass reconstructs unbounded aerodynamic forces. Match
		// their rigid acceleration without altering the integrated motion or impacts.
		if (ImpactAccelLocalMps2.IsNearlyZero() && LastAero.bLimited)
		{
			const double Missing = 1.0 - LastAero.AppliedScale;
			StepAccelerationLocal += LastAero.RawForceLocalN * (Missing / MassKg);
			StepAlphaLocal += StepInverseInertiaLocal.Multiply(LastAero.RawTorqueLocalNm * Missing);
		}
	}
	// Rebuilding the assembly invalidates the leg arrays used by the contact loop.
	if (!ImpactAccelLocalMps2.IsNearlyZero())
	{
		ResolveStructuralFailure(false, ImpactAccelLocalMps2);
	}
	else
	{
		// Structural utilization is judged from the ledger-backed section loads on
		// every step (not from the old aggregate aero load estimate). S27 feeds
		// the time-window damage tracker instead of cutting on a single spike.
		bool bLedgerOverload = false;
		TArray<int32> DamageFailedEdges;
		if (!bStructuralFailure && SimSeconds > 0.0 && VesselDefinition && StructureGraph.Joints.Num() > 0)
		{
			TArray<CosmStructure::FCosmSectionLoad> Loads;
			TArray<CosmStructure::FCosmEdgeLoad> EdgeLoads;
			TArray<int32> LegacyFailedEdges;
			double MaxUtilization = 0.0;
			if (FindOverloadedJoints(false, FVector::ZeroVector, 1.0, Loads, EdgeLoads, LegacyFailedEdges, MaxUtilization))
			{
				SetMaxJointUtilizationGauge(MaxUtilization);
				if (UseDamageWindow())
				{
					UpdateJointDamage(false, SimSeconds, EdgeLoads, DamageFailedEdges);
					bLedgerOverload = !DamageFailedEdges.IsEmpty();
				}
				else
				{
					DamageFailedEdges = LegacyFailedEdges;
					bLedgerOverload = !DamageFailedEdges.IsEmpty();
				}
			}
		}
		if (!TryThermalFailure() && !bStructuralFailure && bLedgerOverload)
		{
			ResolveStructuralFailure(false, FVector::ZeroVector, &DamageFailedEdges);
		}
	}

	// Opt-in diagnostics: retain two seconds at ~20 Hz and include the exact
	// event substep even when the next periodic sample is not due yet.
	static const bool bImpactTrace = FParse::Param(FCommandLine::Get(), TEXT("CosmImpactTrace"));
	if (bImpactTrace && SimSeconds > 0.0)
	{
		const double Now = LastStateUniverseTimeSec;
		const bool bEvent = (!bWasTouching && bTouchingTerrain) || (!bWasDamaged && bImpactDamage)
			|| (!bWasBroken && bStructuralFailure) || PreviousParts != StructureGraph.NumParts();
		if (Now < LastImpactSampleSec)
		{
			ImpactHistory.Reset();
			ImpactTraceEndSec = LastImpactSampleSec = -1.0;
		}
		if (bEvent || Now - LastImpactSampleSec >= 0.05)
		{
			LastImpactSampleSec = Now;
			while (!ImpactHistory.IsEmpty() && ImpactHistory[0].Time < Now - 2.0)
			{
				ImpactHistory.RemoveAt(0, 1, EAllowShrinking::No);
			}
			if (bEvent)
			{
				for (const auto& Row : ImpactHistory)
				{
					UE_LOG(LogTemp, Display, TEXT("CosmImpact %s pre %s"), *GetName(), *Row.Text);
				}
				ImpactHistory.Reset();
				ImpactTraceEndSec = Now + 2.0;
			}
			FString Line = FString::Printf(TEXT("ut=%.6f parts=%d->%d joints=%d kg=%.3f->%.3f fuelKg=%.3f thrustN=%.2f aeroN=%.2f legs=%d contact=%d normalNs=%.4f torqueImpulseNms=%s velocityMps=%s accelMps2=%s impact=%d"),
				Now, PreviousParts, StructureGraph.NumParts(), StructureGraph.Joints.Num(), MassKg, GetWetMassKg(),
				GetFuelKg(), ThrustN, LastAero.LoadN, LoadedLegs, bTouchingTerrain ? 1 : 0, NormalImpulseNs,
				*ContactTorqueImpulse.ToString(), *RelVelMps.ToString(), *((RelVelMps - PrevVelocityMps) / SimSeconds).ToString(),
				bImpactDamage ? 1 : 0);
			if (Now <= ImpactTraceEndSec)
			{
				UE_LOG(LogTemp, Display, TEXT("CosmImpact %s %s %s"), *GetName(), bEvent ? TEXT("event") : TEXT("post"), *Line);
			}
			else { ImpactHistory.Add(FImpactSample{Now, MoveTemp(Line)}); }
		}
	}

	if (!bUsedContactSolver)
	{
		// Legacy path: arcade attitude and SAS torque are applied after contact
		// and integrated once at the end of the fixed step.
		// Legacy kinematic fallback for cosm.ActuatorAuthority-style rollback;
		// the torque path processes the same inputs below.
		if (!bTorqueAttitude && CanSteerAfterDamage()
			&& (PitchInput != 0.0f || YawInput != 0.0f || RollInput != 0.0f
				|| VirtualPitchInput != 0.0f || VirtualYawInput != 0.0f || VirtualRollInput != 0.0f))
		{
			constexpr double PitchRateDeg = 20.0;
			constexpr double YawRateDeg = 15.0;
			constexpr double RollRateDeg = 30.0;
			const double EffectivePitch = static_cast<double>(PitchInput + VirtualPitchInput);
			const double EffectiveYaw = static_cast<double>(YawInput + VirtualYawInput);
			const double EffectiveRoll = static_cast<double>(RollInput + VirtualRollInput);
			const FRotator DeltaRot(
				EffectivePitch * PitchRateDeg * DeltaSeconds,
				EffectiveYaw * YawRateDeg * DeltaSeconds,
				EffectiveRoll * RollRateDeg * DeltaSeconds);
			ManualBodyState.Attitude = (ManualBodyState.Attitude * DeltaRot.Quaternion()).GetNormalized();
		}

		// SAS demand becomes torque here, so guidance and the rigid body share one
		// integration pass (see CosmAttitude). No-op when SAS is off or the legacy
		// kinematic path is selected. The control torque is booked as a pure couple
		// in the ledger, which also includes every engine, RCS, aero, gear and
		// contact force this step produced.
		if (!bJetControl && CanSteerAfterDamage()) { StepAttitudeControl(SimSeconds, ControlTorqueNm); }
	}
	if (!ControlTorqueNm.IsNearlyZero())
	{
		RecordVesselForce(CosmStructure::ECosmLoadSource::Control, StepCenterLocalM, FVector::ZeroVector, ControlTorqueNm);
	}
	const CosmStructure::FCosmPartLoadSum StepTotals = ForceLedger.SumAbout(StepCenterLocalM);
	CosmPerf::SetGauge(GetVesselPerfMetrics().LedgerRows, ForceLedger.Rows.Num());
	CosmPerf::SetGauge(GetVesselPerfMetrics().LedgerForceN, StepTotals.ForceN.Size());
	CosmPerf::SetGauge(GetVesselPerfMetrics().LedgerTorqueNm, StepTotals.TorqueNm.Size());
	CosmPerf::SetGauge(GetVesselPerfMetrics().ContactImpulseNs, NormalImpulseNs);
	CosmPerf::SetGauge(GetVesselPerfMetrics().LoadedLegs, LoadedLegs);
	if (!bUsedContactSolver)
	{
		// Use the mass-property snapshot the step started with for the rotational
		// update; fuel burn inside the step may already have refreshed the live
		// mass/COM cache, which applies from the next step.
		const FQuat AttitudeBeforeRotation = ManualBodyState.Attitude;
		const FVector OmegaBeforeRotation = ManualBodyState.AngularVelocityLocalRadPerSec;
		const FVector LatestCenterLocalM = ManualBodyState.CenterOfMassLocalM;
		const FCosmInertiaTensor LatestInertiaLocal = ManualBodyState.InertiaLocalKgM2;
		const FCosmInertiaTensor LatestInverseInertiaLocal = ManualBodyState.InverseInertiaLocalKgM2;
		ManualBodyState.CenterOfMassLocalM = StepCenterLocalM;
		ManualBodyState.InertiaLocalKgM2 = StepInertiaLocal;
		ManualBodyState.InverseInertiaLocalKgM2 = StepInverseInertiaLocal;
		ManualBodyState.AdvanceRotation(StepTotals.TorqueNm, false, SimSeconds);
		if (!StepCenterLocalM.IsNearlyZero())
		{
			// LinearVelocityMps is the reference-origin velocity. Translation
			// added the COM force impulse, so remove the change of the w x c
			// offset velocity caused by this step's angular impulse; otherwise
			// an offset COM behind an RCS/thrust torque would gain spurious
			// extra COM velocity (momentum theorem: dv_com = J/m).
			const FVector OffsetVelocityBefore = AttitudeBeforeRotation.RotateVector(
				FVector::CrossProduct(OmegaBeforeRotation, StepCenterLocalM));
			const FVector OffsetVelocityAfter = ManualBodyState.Attitude.RotateVector(
				FVector::CrossProduct(ManualBodyState.AngularVelocityLocalRadPerSec, StepCenterLocalM));
			RelVelMps += OffsetVelocityBefore - OffsetVelocityAfter;
		}
		ManualBodyState.CenterOfMassLocalM = LatestCenterLocalM;
		ManualBodyState.InertiaLocalKgM2 = LatestInertiaLocal;
		ManualBodyState.InverseInertiaLocalKgM2 = LatestInverseInertiaLocal;
	}
}

bool AVessel::IsWithinDetachedPhysicsRange() const
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	const UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
	if (!Origin)
	{
		return false;
	}
	const APlayerController* PC = World->GetFirstPlayerController();
	const APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	// In map mode the possessed pawn is the map camera, so fall back to the
	// origin's focus actor (the vessel being viewed/controlled remotely).
	const AActor* Focus = Cast<AVessel>(Pawn) ? static_cast<const AActor*>(Pawn) : Origin->GetFocusActor();
	if (!Focus)
	{
		return true;
	}
	const FVector FocusUniM = Origin->ToUniverseM(Focus->GetActorLocation());
	return FVector::DistSquared(UniPosM, FocusUniM) <= FMath::Square(DetachedPhysicsRangeM);
}

void AVessel::RefreshBackgroundGroundContact(const FCosmBodyInfo& Info, double EpochSec, double AltAboveDatumM)
{
	if (bOnRails || bLandedSleep || !Info.bHasSurface)
	{
		return;
	}
	// Close to the ground sample every frame (a 200 m/s fall would move meters
	// per frame); higher up, 4 Hz keeps the height field roughly current.
	const bool bNear = AltAboveDatumM < 2500.0;
	if (bGroundContactValid && GroundContactBody == ManualBody && !bNear
		&& EpochSec - LastContactRadiusSampleSec < 0.25)
	{
		return;
	}
	LastContactRadiusSampleSec = EpochSec;
	double RadiusM = Info.SurfaceRadiusM;
	bool bHaveHeight = false;
	// Prefer the injected floor sampler: unlike a bare planet height query it
	// also sees analytic walkable decks (the launch pad), so a separated stage
	// dropped on the pad measures the deck it actually rests on.
	if (FootSampler)
	{
		FCosmSurfaceSample Floor;
		FVector FloorNormal;
		if (FootSampler(GetWorld(), ManualBody, EpochSec, ManualBodyState.PositionM, Floor, FloorNormal))
		{
			RadiusM = Floor.DatumRadiusM + Floor.GetFloorHeightM();
			bHaveHeight = true;
		}
	}
	if (!bHaveHeight)
	{
		for (TActorIterator<ACosmPlanetActor> It(GetWorld()); It; ++It)
		{
			if (It->GetPlanetDefinition() && It->GetPlanetDefinition()->DisplayName.ToString() == Info.Name.ToString())
			{
				FCosmSurfaceSample Fresh;
				if (It->SampleSurface(ManualBody, EpochSec, ManualBodyState.PositionM, Fresh))
				{
					RadiusM = Fresh.DatumRadiusM + Fresh.GetSurfaceHeightM();
					bHaveHeight = true;
				}
				break;
			}
		}
	}
	if (!bHaveHeight && AltAboveDatumM > 2500.0)
	{
		// No planet actor available yet; wait until the piece is close to the datum
		// before falling back to the datum sphere so it does not hit an invisible floor.
		return;
	}
	if (!bGroundContactValid || GroundContactBody != ManualBody)
	{
		SetGroundContact(ManualBody, RadiusM, GetGroundContactClearanceM());
	}
	else
	{
		GroundContactRadiusM = RadiusM;
		GroundContactOffsetM = GetGroundContactClearanceM();
	}
}

bool AVessel::ShouldUseChaosSurface() const
{
	if (CVarChaosSurfacePhysics.GetValueOnGameThread() == 0 || bOnRails || DockHost.IsValid())
	{
		return false;
	}
	// Aircraft stay on the analytic double-precision path: runway decks and
	// wheel rolling contact are sampled analytically, and the near-surface
	// Chaos compound has no runway collider to stand on.
	if (bAircraftCraft)
	{
		return false;
	}
	// Separated stages are physical rigid bodies too: a detached piece that
	// reaches terrain inside the collision bubble builds the same welded Chaos
	// compound as the piloted ship, so it bounces, tumbles and settles instead
	// of being an analytic ghost.
	if ((!IsPlayerControlled() && !bDetachedRigidBody) || bLandedSleep || bHasLaunchPadSupport)
	{
		return false;
	}
	if (!bGroundContactValid || GroundContactBody != ManualBody)
	{
		return false;
	}
	if (!CollisionReady || !GetWorld())
	{
		return false;
	}
	const double Dist = ManualBodyState.PositionM.Size();
	if (Dist <= 1.0)
	{
		return false;
	}
	// Enter the Chaos bubble a little above the highest part/foot extent so the
	// handover happens before any visual terrain contact.
	const double GapM = Dist - GroundContactRadiusM - GetGroundContactReachM();
	if (GapM >= (bChaosSurfaceActive ? 90.0 : 60.0)) { return false; }
	// A missed sweep must not keep a fast, unsupported hull below the
	// analytic surface. Let pending Chaos impacts report their own velocity.
	if (GapM < -0.5 && !bTouchingTerrain
		&& (!ChaosSurfaceBody || ChaosSurfaceBody->GetPendingHits().IsEmpty()))
	{
		return false;
	}
	const auto* Time = GetWorld()->GetSubsystem<UCosmTimeSubsystem>();
	if (!Time || !FMath::IsNearlyEqual(Time->GetEffectiveWarpRate(), 1.0)) { return false; }
	// The reference origin can be below the surviving stage after separation.
	const FVector ProbeM = ManualBodyState.PositionM
		+ ManualBodyState.Attitude.RotateVector(CenterOfMassLocalM) + ManualBodyState.PositionM / Dist;
	return CollisionReady(GetWorld(), ManualBody, ProbeM, 4000.0);
}

int32 AVessel::GetChaosSurfaceShapeCount() const
{
	return ChaosSurfaceBody ? ChaosSurfaceBody->GetShapeCount() : 0;
}

void AVessel::ComputeChaosFrameTerms(const FCosmBodyInfo& Info, double EpochSec,
	FVector& OutFrameVelMps, FVector& OutFictitiousAccelMps2,
	FVector& OutFrameOmegaRadS, FVector& OutFrameCoRotOffsetM,
	FVector& OutFrameBodyVelDiffMps) const
{
	OutFrameVelMps = FVector::ZeroVector;
	OutFictitiousAccelMps2 = FVector::ZeroVector;
	OutFrameOmegaRadS = FVector::ZeroVector;
	OutFrameCoRotOffsetM = FVector::ZeroVector;
	OutFrameBodyVelDiffMps = FVector::ZeroVector;
	const UWorld* World = GetWorld();
	const UCosmOriginSubsystem* Origin = World ? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	const UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!Origin || !Orbit)
	{
		return;
	}
	OutFrameCoRotOffsetM = Origin->GetFrameCoRotOffsetUniverseM();
	const FCosmBodyHandle FrameBody = Origin->GetFrameBodyHandle();
	if (!FrameBody.IsValid() || EpochSec < 0.0)
	{
		return;
	}
	FCosmBodyInfo FrameInfo;
	if (!Orbit->GetBodyInfoAtTime(FrameBody, EpochSec, FrameInfo))
	{
		return;
	}
	if (!(FrameBody == ManualBody))
	{
		OutFrameBodyVelDiffMps = FrameInfo.UniVelMps - Info.UniVelMps;
	}
	const IConsoleVariable* RotationCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.PlanetRotation"));
	const bool bSpin = !RotationCVar || RotationCVar->GetInt() != 0;
	OutFrameOmegaRadS = bSpin && FMath::Abs(FrameInfo.RotationPeriodSec) > UE_KINDA_SMALL_NUMBER
		? FCosmBodyFrame::AngularVelocityRadPerSec(FrameInfo.RotationPeriodSec, FrameInfo.AxialTiltDeg)
		: FVector::ZeroVector;
	const FVector CoRotVelMps = FVector::CrossProduct(OutFrameOmegaRadS, OutFrameCoRotOffsetM);
	OutFrameVelMps = OutFrameBodyVelDiffMps + CoRotVelMps;
	OutFictitiousAccelMps2 = -FVector::CrossProduct(OutFrameOmegaRadS, CoRotVelMps);
}

void AVessel::EnterChaosSurface()
{
	if (bChaosSurfaceActive || !VesselDefinition)
	{
		return;
	}
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmOriginSubsystem* Origin = World ? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	UCosmTimeSubsystem* Time = World ? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	if (!World || !Orbit || !Origin)
	{
		return;
	}
	const double EpochSec = Time ? Time->GetUniverseTime() : LastStateUniverseTimeSec;
	LastStateUniverseTimeSec = EpochSec;
	FCosmBodyInfo Info;
	if (!Orbit->GetBodyInfoAtTime(ManualBody, EpochSec, Info))
	{
		return;
	}
	// Never hand a compound whose collider is already buried into Chaos: the
	// depenetration impulse is enormous and fractures staged hulls. Lift the
	// reference origin just enough that the lowest part shape starts 5 cm clear.
	if (VesselDefinition && ManualBodyState.PositionM.SizeSquared() > 1.0)
	{
		const FVector UpWorld = ManualBodyState.PositionM.GetSafeNormal();
		const FQuat BodyAttitude = ManualBodyState.Attitude.GetNormalized();
		double LowestShapeRelM = TNumericLimits<double>::Max();
		for (const FCosmVesselPartInstance& Instance : VesselDefinition->Parts)
		{
			const UPartDefinition* Part = Instance.Part;
			if (!Part || Instance.Stage < CurrentStage)
			{
				continue;
			}
			FVector ExtentM = Part->Physics.GetProxyExtentM();
			if (ExtentM.X <= 0.0 && ExtentM.Y <= 0.0 && ExtentM.Z <= 0.0)
			{
				continue;
			}
			FTransform ShapeLocal = Instance.RelTransform;
			double StretchZ = 1.0;
			if (Part->bLandingLeg)
			{
				const FVector BoxCenterLocalCm = CosmDeployedLegBoxCenterLocalM(
					Instance.Customization, ExtentM.Z, CosmRecovery::LegStrokeM) * 100.0;
				const FQuat Rot = Instance.RelTransform.GetRotation().GetNormalized();
				ShapeLocal.SetRotation(Rot * CosmLegDeploySwingQuat(Instance.Customization));
				ShapeLocal.SetLocation(Instance.RelTransform.GetLocation() + Rot.RotateVector(BoxCenterLocalCm));
				if (!Part->Physics.HasHullShapes())
				{
					StretchZ = CosmSurfaceContact::LegAxialScale(ExtentM.Z, CosmRecovery::LegStrokeM);
				}
				ExtentM.Z += CosmRecovery::LegStrokeM * 0.5;
			}
			const FQuat ShapeRot = BodyAttitude * ShapeLocal.GetRotation().GetNormalized();
			const FVector CenterRelM = BodyAttitude.RotateVector(ShapeLocal.GetLocation() * 0.01);
			// h(S hull, d) = h(hull, transpose(S) d). Keep the scaled direction
			// unnormalised so the entire deployed foot clears the contact plane.
			FVector LocalDown = ShapeRot.UnrotateVector(-UpWorld);
			LocalDown.Z *= StretchZ;
			const double ProjectionM = Part->Physics.IsHullShaped()
				? Part->Physics.HullSupportM(LocalDown)
				: FMath::Abs(FVector::DotProduct(ShapeRot.GetAxisX(), UpWorld)) * ExtentM.X +
				FMath::Abs(FVector::DotProduct(ShapeRot.GetAxisY(), UpWorld)) * ExtentM.Y +
				FMath::Abs(FVector::DotProduct(ShapeRot.GetAxisZ(), UpWorld)) * ExtentM.Z;
			LowestShapeRelM = FMath::Min(LowestShapeRelM, FVector::DotProduct(CenterRelM, UpWorld) - ProjectionM);
		}
		if (FMath::IsFinite(LowestShapeRelM) && GroundContactRadiusM > 0.0)
		{
			const double RootAboveGroundM = ManualBodyState.PositionM.Size() - GroundContactRadiusM;
			const double LowestShapeAltM = RootAboveGroundM + LowestShapeRelM;
			if (LowestShapeAltM < 0.05)
			{
				const double LiftM = 0.05 - LowestShapeAltM;
				ManualBodyState.PositionM += UpWorld * LiftM;
				UniPosM += UpWorld * LiftM;
			}
		}
	}
	const FVector WorldLocCm = Origin->ToWorldCm(Info.UniPosM + ManualBodyState.PositionM);
	const FQuat WorldRot = ManualBodyState.Attitude.GetNormalized();
	// Chaos stores the centre-of-mass velocity; the vessel state stores the
	// reference-origin velocity, so convert through the wet centre offset.
	// The world origin may translate/co-rotate with the anchor body, so
	// world velocity = body-relative inertial velocity - FrameVel.
	FVector FrameRotVelMps, FrameFictitiousAccelMps2, FrameOmegaRadS, FrameCoRotOffsetM, FrameBodyVelDiffMps;
	ComputeChaosFrameTerms(Info, EpochSec, FrameRotVelMps, FrameFictitiousAccelMps2,
		FrameOmegaRadS, FrameCoRotOffsetM, FrameBodyVelDiffMps);
	const FVector WorldVelCmS = (ManualBodyState.GetCenterOfMassVelocityMps() - FrameRotVelMps) * 100.0;
	const FVector WorldAngVelRadS = WorldRot.RotateVector(ManualBodyState.AngularVelocityLocalRadPerSec);
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Params.Owner = this;
	ACosmChaosVesselBody* Body = World->SpawnActor<ACosmChaosVesselBody>(
		ACosmChaosVesselBody::StaticClass(), FTransform(WorldRot, WorldLocCm), Params);
	if (!Body)
	{
		return;
	}
	TArray<double> PartMassKg;
	GetPartMassKg(PartMassKg);
	Body->BuildCompound(*VesselDefinition, CurrentStage, GetWetMassKg(), CenterOfMassLocalM,
		WorldLocCm, WorldRot, WorldVelCmS, WorldAngVelRadS, PartMassKg);
	ChaosSurfaceBody = Body;
	bChaosSurfaceActive = true;
	bChaosAssemblyDirty = false;
	// Handing off from analytic contact (e.g. the hull just touched the pad
	// before terrain collision finished streaming in) is not a new impact: keep
	// the contact episode open so OnTerrainContact/damage do not fire twice.
	const double EntryGapM = ManualBodyState.PositionM.Size()
		- GroundContactRadiusM - GetGroundContactReachM();
	const bool bContinueContact = bTouchingTerrain && bGroundContactValid && EntryGapM < 1.0;
	bTouchingTerrain = bContinueContact;
	if (!bContinueContact)
	{
		LastTerrainContactMps.Reset();
		LastSurfaceContactMps.Reset();
	}
	LastContactPointCount = 0;
	ChaosLastHitTimeSec = -1.0e9;
	ChaosLastSupportTimeSec = bContinueContact ? EpochSec : -1.0e9;
	ChaosHitCount = 0;
	ChaosLastUniverseOriginM = Origin->GetUniverseOriginM();
	ChaosLastInfoUniPosM = Info.UniPosM;
	ChaosLastFrameCoRotOffsetM = FrameCoRotOffsetM;
	ChaosLastFrameDragQuat = Origin->GetFrameDragQuat();
	ChaosLastWorldOriginLocation = World->OriginLocation;
	bChaosMappingValid = true;
	ManualContactCache.Reset();
	UE_LOG(LogTemp, Display,
		TEXT("CosmChaos: %s surface rigid body entered parts=%d shapes=%d mass=%.0f kg chaosMass=%.1f kg"),
		*GetName(), VesselDefinition->Parts.Num(), Body->GetShapeCount(), GetWetMassKg(), Body->GetBodyMassKg());
	bChaosEntryArmed = false;
}

void AVessel::SyncManualStateFromChaos()
{
	if (!ChaosSurfaceBody)
	{
		return;
	}
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmOriginSubsystem* Origin = World ? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	UCosmTimeSubsystem* Time = World ? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	if (!Orbit || !Origin)
	{
		return;
	}
	const double EpochSec = Time ? Time->GetUniverseTime() : LastStateUniverseTimeSec;
	FCosmBodyInfo Info;
	if (!Orbit->GetBodyInfoAtTime(ManualBody, EpochSec, Info))
	{
		return;
	}
	const FVector LocCm = ChaosSurfaceBody->GetBodyLocationCm();
	const FQuat Rot = ChaosSurfaceBody->GetBodyRotation().GetNormalized();
	const FVector VelCmS = ChaosSurfaceBody->GetBodyLinearVelocityCmS();
	const FVector AngRadS = ChaosSurfaceBody->GetBodyAngularVelocityRadS();
	const FVector UniM = Origin->ToUniverseM(LocCm);
	LastStateUniverseTimeSec = EpochSec;
	UniPosM = UniM;
	ManualBodyState.PositionM = UniM - Info.UniPosM;
	ManualBodyState.Attitude = Rot;
	ManualBodyState.AngularVelocityLocalRadPerSec = Rot.UnrotateVector(AngRadS);
	// Chaos reports the centre-of-mass world velocity; add FrameVel (anchor body
	// centre velocity difference + omega x A) to return to ManualBody's inertial
	// frame, then convert to the reference-origin velocity expected by
	// FCosmVesselRigidBodyState.
	FVector FrameRotVelMps, FrameFictitiousAccelMps2, FrameOmegaRadS, FrameCoRotOffsetM, FrameBodyVelDiffMps;
	ComputeChaosFrameTerms(Info, EpochSec, FrameRotVelMps, FrameFictitiousAccelMps2,
		FrameOmegaRadS, FrameCoRotOffsetM, FrameBodyVelDiffMps);
	ManualBodyState.LinearVelocityMps = VelCmS * 0.01 + FrameRotVelMps
		- FVector::CrossProduct(AngRadS, Rot.RotateVector(CenterOfMassLocalM));
	UniVelMps = ManualBodyState.LinearVelocityMps;
	PrevManualRelPosM = ManualBodyState.PositionM;
	PrevManualAttitude = Rot;
	SetActorLocationAndRotation(LocCm, Rot, false, nullptr, ETeleportType::TeleportPhysics);
	LastPublishedAttitude = GetActorQuat();
	bManualAttitudeValid = true;
}

void AVessel::ExitChaosSurface()
{
	if (!bChaosSurfaceActive)
	{
		ChaosSurfaceBody = nullptr;
		return;
	}
	if (ChaosSurfaceBody)
	{
		SyncManualStateFromChaos();
		ChaosSurfaceBody->Destroy();
		ChaosSurfaceBody = nullptr;
	}
	bChaosSurfaceActive = false;
	bChaosEntryArmed = false;
	bChaosAssemblyDirty = false;
	bChaosMappingValid = false;
	ChaosLastSupportTimeSec = -1.0e9;
	bTouchingTerrain = false;
	LastTerrainContactMps.Reset();
	LastSurfaceContactMps.Reset();
	LastContactPointCount = 0;
	ResetManualClockAndInterpolation();
	UE_LOG(LogTemp, Display, TEXT("CosmChaos: %s surface rigid body left"), *GetName());
}

void AVessel::ReleaseLaunchClampInternal()
{
	if (bHasLaunchPadSupport && !bLaunchClampReleased)
	{
		bLaunchClampReleased = true;
	}
}

void AVessel::TickChaosSurface(double DeltaSeconds)
{
	if (!ChaosSurfaceBody || !VesselDefinition)
	{
		ExitChaosSurface();
		return;
	}
	if (bChaosAssemblyDirty)
	{
		ExitChaosSurface();
		return;
	}
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmOriginSubsystem* Origin = World ? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	UCosmTimeSubsystem* Time = World ? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	if (!Orbit || !Origin)
	{
		return;
	}
	const double EpochSec = Time ? Time->GetUniverseTime() : LastStateUniverseTimeSec;
	LastStateUniverseTimeSec = EpochSec;
	FCosmBodyInfo Info;
	if (!Orbit->GetBodyInfoAtTime(ManualBody, EpochSec, Info))
	{
		return;
	}
	const IConsoleVariable* RotationCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.PlanetRotation"));
	const bool bPlanetSpinEnabled = !RotationCVar || RotationCVar->GetInt() != 0;
	const FVector PlanetSpin = bPlanetSpinEnabled
		? FCosmBodyFrame::AngularVelocityRadPerSec(Info.RotationPeriodSec, Info.AxialTiltDeg)
		: FVector::ZeroVector;
	BodyAngularVelocity = PlanetSpin;

	// Frame-rotation/translation terms for the near-surface Chaos body. The
	// world origin may translate and co-rotate with the anchor body (which can
	// differ from this vessel's ManualBody, e.g. a detached stage landing while
	// the player focuses another body), so:
	//   world velocity     = ManualBody-relative inertial velocity - FrameVel
	//   world acceleration = physical acceleration + fictitious (omega^2 A_perp)
	FVector FrameRotVelMps, FrameFictitiousAccelMps2, FrameOmegaRadS, FrameCoRotOffsetM, FrameBodyVelDiffMps;
	ComputeChaosFrameTerms(Info, EpochSec, FrameRotVelMps, FrameFictitiousAccelMps2,
		FrameOmegaRadS, FrameCoRotOffsetM, FrameBodyVelDiffMps);

	// Keep the simulated body pinned to its planet-relative geometry when the
	// universe mapping changes outside an engine world-origin shift (a scripted
	// re-anchor or VAB handover calls InitializeOriginAt, which moves every
	// universe-mapped actor but not the floating origin). The automatic rebase
	// instead goes through SetNewWorldOrigin, which already shifts physics
	// actors, so subtract the world-origin delta the engine applied. Frame drag
	// moves both the origin and the planet together and cancels out.
	if (bChaosMappingValid)
	{
		const FVector MappingNow = Origin->GetUniverseOriginM() - Info.UniPosM;
		const FVector MappingPrev = ChaosLastUniverseOriginM - ChaosLastInfoUniPosM;
		// The co-rotating part of the offset changes every frame by design; the
		// frame's rotation velocity and fictitious acceleration already account
		// for it. Only the inertial remainder is a mapping discontinuity that
		// needs a body correction (scripted re-anchor, VAB handover, ...).
		// The normal every-frame change of the co-rotating offset is the spin of
		// the previous offset by the quat step (not a re-capture, whose change is
		// a real mapping shift handled like the translation-only frame).
		const FQuat DragQuatNow = Origin->GetFrameDragQuat();
		const FQuat QuatStep = (DragQuatNow * ChaosLastFrameDragQuat.Inverse()).GetNormalized();
		const FVector AExpectedM = QuatStep.RotateVector(ChaosLastFrameCoRotOffsetM);
		// Normal every-frame motion of (origin - ManualBody centre): the spin of
		// the previous offset plus the anchor-body vs vessel-body centre velocity.
		const FVector NormalRotMotionM = (AExpectedM - ChaosLastFrameCoRotOffsetM)
			+ FrameBodyVelDiffMps * DeltaSeconds;
		const FVector MappingShiftCm = -((MappingNow - MappingPrev) - NormalRotMotionM) * 100.0;
		const FIntVector OriginDelta = World->OriginLocation - ChaosLastWorldOriginLocation;
		const FVector EngineShiftCm(-static_cast<double>(OriginDelta.X),
			-static_cast<double>(OriginDelta.Y), -static_cast<double>(OriginDelta.Z));
		const FVector CorrectionCm = MappingShiftCm - EngineShiftCm;
		// A re-captured co-rotating offset (script re-anchor, rebase, ...) changes
		// the frame's rotation velocity omega x A. The physical body-relative
		// velocity is unchanged, so the Chaos body's world velocity must be
		// adjusted by omega x (A_expected - A_now) to stay consistent.
		const FVector ExplicitADeltaM = FrameCoRotOffsetM - AExpectedM;
		const FVector VelAdjustCmS = FVector::CrossProduct(FrameOmegaRadS, -ExplicitADeltaM) * 100.0;
		const bool bTeleport = CorrectionCm.SizeSquared() > FMath::Square(2000.0);
		if (bTeleport || !VelAdjustCmS.IsNearlyZero())
		{
			const FVector PrevVel = ChaosSurfaceBody->GetBodyLinearVelocityCmS();
			const FVector PrevAng = ChaosSurfaceBody->GetBodyAngularVelocityRadS();
			if (bTeleport)
			{
				ChaosSurfaceBody->SetBodyTransformWorld(
					ChaosSurfaceBody->GetBodyLocationCm() + CorrectionCm,
					ChaosSurfaceBody->GetBodyRotation());
			}
			ChaosSurfaceBody->SetBodyVelocities(PrevVel + VelAdjustCmS, PrevAng);
		}
	}

	// Read the pose/velocities written by the previous Chaos step.
	SyncManualStateFromChaos();
	ChaosLastUniverseOriginM = Origin->GetUniverseOriginM();
	ChaosLastInfoUniPosM = Info.UniPosM;
	ChaosLastFrameCoRotOffsetM = FrameCoRotOffsetM;
	ChaosLastFrameDragQuat = Origin->GetFrameDragQuat();
	ChaosLastWorldOriginLocation = World->OriginLocation;
	bChaosMappingValid = true;
	const double GapM = ManualBodyState.PositionM.Size() - GroundContactRadiusM - GetGroundContactReachM();
	if (GapM > 90.0)
	{
		ExitChaosSurface();
		return;
	}

	// Process ground/pad hits: report the same first-contact event/damage hooks
	// the analytic integrator exposed, using the pre-step body velocity.
	ForceLedger.Reset();
	const TArray<FCosmChaosBodyHit> Hits = ChaosSurfaceBody->GetPendingHits();
	FVector ImpactAccelLocalMps2 = FVector::ZeroVector;
	const bool bHadHitThisTick = !Hits.IsEmpty();
	if (bHadHitThisTick)
	{
		const FQuat HitAttitude = ChaosSurfaceBody->GetBodyRotation().GetNormalized();
		for (const FCosmChaosBodyHit& Hit : Hits)
		{
			const FVector HitUniM = Origin->ToUniverseM(Hit.PointWorldCm);
			const FVector RelPointM = HitUniM - Info.UniPosM;
			// Hit kinematics are world velocities; add omega x A to compare against
			// the body-relative inertial surface velocity below.
			const FVector IncomingMps = Hit.PreStepVelCmS * 0.01 + FrameRotVelMps;
			const FVector CenterWorldCm = ChaosSurfaceBody->GetCenterOfMassWorldCm();
			const FVector ArmWorldM = (Hit.PointWorldCm - CenterWorldCm) * 0.01;
			const FVector PointVelMps = IncomingMps + FVector::CrossProduct(Hit.PreStepAngVelRadS, ArmWorldM);
			const FVector SurfaceVel = PlanetSpin.SizeSquared() > 0.0
				? FVector::CrossProduct(PlanetSpin, RelPointM) : FVector::ZeroVector;
			const FVector Relative = PointVelMps - SurfaceVel;
			++ChaosHitCount;
			ChaosLastHitTimeSec = EpochSec;
			if (!bTouchingTerrain)
			{
				bTouchingTerrain = true;
				LastTerrainContactMps = IncomingMps;
				LastSurfaceContactMps = Relative;
				const double SinceImpactSec = EpochSec - LastImpactDamageTimeSec;
				if (SinceImpactSec >= 0.0 && SinceImpactSec < 0.5) { continue; }
				if (Relative.SizeSquared() > FMath::Square(CrashToleranceMps))
				{
					LastImpactDamageTimeSec = EpochSec;
					ApplyContactDamage(Relative);
					constexpr double CrushDistanceM = 0.25;
					const double Decel = (Relative.SizeSquared() - FMath::Square(CrashToleranceMps))
						/ (2.0 * CrushDistanceM);
					ImpactAccelLocalMps2 = HitAttitude.UnrotateVector(-Relative.GetSafeNormal()) * Decel;
				}
				OnTerrainContact.Broadcast(*this, ManualBody, RelPointM, IncomingMps);
			}
		}
		ChaosSurfaceBody->ClearPendingHits();
	}
	if (!ImpactAccelLocalMps2.IsNearlyZero())
	{
		ResolveStructuralFailure(false, ImpactAccelLocalMps2);
		ExitChaosSurface();
		return;
	}
	if (bHadHitThisTick)
	{
		ChaosLastSupportTimeSec = EpochSec;
	}

	// Sleep is owned by the body-fixed analytic anchor: hand the resting hull
	// back to that path while no simulation is wanted, so it keeps co-rotating
	// with the planet until thrust wakes it again.
	if (bLandedSleep)
	{
		ExitChaosSurface();
		return;
	}
	if (!ChaosSurfaceBody->IsBodySimulating())
	{
		ChaosSurfaceBody->SetSimulating(true);
	}

	const FVector LocCm = ChaosSurfaceBody->GetBodyLocationCm();
	const FQuat Rot = ChaosSurfaceBody->GetBodyRotation().GetNormalized();
	const FVector PreVelCmS = ChaosSurfaceBody->GetBodyLinearVelocityCmS();
	const FVector PreAngRadS = ChaosSurfaceBody->GetBodyAngularVelocityRadS();
	ChaosSurfaceBody->SetPreStepKinematics(PreVelCmS, PreAngRadS);

	const double MassKg = FMath::Max(GetWetMassKg(), 1.0);
	const FVector AttitudeUp = Rot.GetAxisZ();

	// Gravity at the vessel's body-relative position, converted to cm/s^2.
	const double R = ManualBodyState.PositionM.Size();
	FVector GravityAccelMps2 = FVector::ZeroVector;
	if (R > 1.0 && Info.GM > 0.0)
	{
		GravityAccelMps2 = -ManualBodyState.PositionM * (Info.GM / (R * R * R));
		ChaosSurfaceBody->AddAccelerationCmS2(GravityAccelMps2 * 100.0);
	}
	if (!FrameFictitiousAccelMps2.IsNearlyZero())
	{
		// Fictitious acceleration of the co-rotating world origin; not part of the
		// physical gravity ledger row above.
		ChaosSurfaceBody->AddAccelerationCmS2(FrameFictitiousAccelMps2 * 100.0);
	}
	RecordVesselForce(CosmStructure::ECosmLoadSource::Gravity, CenterOfMassLocalM,
		Rot.UnrotateVector(GravityAccelMps2) * MassKg);

	// Main-engine thrust and propellant burn (mirrors IntegrateManualFlight).
	// Propulsion, aero and heating share the same pre-integration atmosphere and wind.
	const double AltM = ManualBodyState.PositionM.Size() - Info.SurfaceRadiusM;
	FVector AirRelativeVelMps = ManualBodyState.LinearVelocityMps;
	if (CVarSurfaceCorotation.GetValueOnGameThread() != 0 && PlanetSpin.SizeSquared() > 0.0)
	{
		AirRelativeVelMps -= FCosmBodyFrame::SurfaceVelocityMps(
			UniPosM, Info.UniPosM, PlanetSpin);
	}
	const FCosmAirSample Air = Info.SampleAir(AltM);
	UpdateEngineGimbal(DeltaSeconds);
	ThrustTorqueLocalNm = FVector::ZeroVector;
	LastHostEngineThrustN = 0.0;
	double ThrustN = 0.0;
	FVector ChaosEngineForceLocalN = FVector::ZeroVector;
	const double CurrentStageFuel = GetCurrentStageFuelKg();
	const int32 EngineRowStart = ForceLedger.Rows.Num();
	if (!DockedHulls.IsEmpty())
	{
		if (DeltaSeconds > 0.0)
		{
			FStackEngineStepResult StepResult;
			TArray<FVector> MountPoints;
			TArray<FVector> MountForces;
			ComputeStackEngineThrust(DeltaSeconds, Throttle, Info, AltM, Air, AirRelativeVelMps,
				CenterOfMassLocalM, StepResult, &MountPoints, &MountForces);
			ThrustN = StepResult.NetThrustN;
			ChaosEngineForceLocalN = StepResult.ForceLocalN;
			ThrustTorqueLocalNm = StepResult.TorqueLocalNm;
			if (ChaosSurfaceBody)
			{
				for (int32 Index = 0; Index < MountPoints.Num() && Index < MountForces.Num(); ++Index)
				{
					const FVector PointWorldCm = LocCm + Rot.RotateVector(MountPoints[Index] * 100.0);
					ChaosSurfaceBody->AddForceAtWorldCm(Rot.RotateVector(MountForces[Index]) * 100.0, PointWorldCm);
				}
			}
			if (Throttle > 0.0 && !StepResult.bAnyCapability) { CutThrottle(); }
			if (!ChaosEngineForceLocalN.IsNearlyZero())
			{
				EngineDeltaVMps += Rot.RotateVector(ChaosEngineForceLocalN / MassKg) * DeltaSeconds;
			}
		}
	}
	else if (DeltaSeconds > 0.0 && Throttle > 0.0 && MaxThrustN > 0.0 && CurrentStageFuel > 0.0)
	{
		const double ThrustScale = StageThrustScale(Info, AltM, Air, AirRelativeVelMps);
		const double RequestedThrustN = MaxThrustN * Throttle * ThrustScale;
		const double RequestedBurnKg = RequestedThrustN
			/ (FMath::Max(IspSec, 1.0) * 9.80665) * DeltaSeconds;
		const double BurnKg = CosmCheats::bInfiniteFuel
			? RequestedBurnKg : FMath::Min(RequestedBurnKg, CurrentStageFuel);
		ThrustN = RequestedThrustN * (BurnKg / FMath::Max(RequestedBurnKg, UE_DOUBLE_SMALL_NUMBER));
		FVector EngineTorqueLocalNm = FVector::ZeroVector;
		bool bAnyEnginePart = false;
		if (VesselDefinition && MaxThrustN > 0.0)
		{
			const double EngineFlowKgPerSec = CosmCheats::bInfiniteFuel
				? 0.0 : BurnKg / FMath::Max(DeltaSeconds, UE_DOUBLE_SMALL_NUMBER);
			for (const int32 PartIndex : StageEngineIndices)
			{
				if (!VesselDefinition->Parts.IsValidIndex(PartIndex)) { continue; }
				const FCosmVesselPartInstance& EngineInstance = VesselDefinition->Parts[PartIndex];
				const UPartDefinition* EnginePart = EngineInstance.Part;
				if (!EnginePart || EngineInstance.Stage != CurrentStage) { continue; }
				const double PartThrustN = FMath::Max(EnginePart->Engine.MaxThrustN, 0.0);
				if (PartThrustN <= 0.0) { continue; }
				bAnyEnginePart = true;
				const FVector MountM = GetEnginePivotLocalM(PartIndex);
				const FVector DirLocal = ComputeEngineThrustDirectionLocal(
					FMath::DegreesToRadians(EnginePart->Engine.GimbalRangeDeg), MountM);
				const double ShareThrustN = ThrustN * PartThrustN / MaxThrustN;
				RecordStepForce(PartIndex, CosmStructure::ECosmLoadSource::Engine,
					MountM, DirLocal * ShareThrustN,
					EngineFlowKgPerSec * PartThrustN / MaxThrustN);
				ChaosEngineForceLocalN += DirLocal * ShareThrustN;
				EngineTorqueLocalNm += FVector::CrossProduct(
					MountM - CenterOfMassLocalM, DirLocal * ShareThrustN);
				// Apply the actual nozzle force at the engine mount so Chaos
				// produces the gimbal moment about the current mass centre.
				const FVector MountWorldCm = LocCm + Rot.RotateVector(MountM * 100.0);
				ChaosSurfaceBody->AddForceAtWorldCm(
					Rot.RotateVector(DirLocal * ShareThrustN) * 100.0, MountWorldCm);
			}
		}
		if (!bAnyEnginePart)
		{
			ChaosEngineForceLocalN = FVector::UpVector * ThrustN;
			EngineTorqueLocalNm = FVector::CrossProduct(
				StageThrustCenterLocalM - CenterOfMassLocalM, ChaosEngineForceLocalN);
			ChaosSurfaceBody->AddForceAtWorldCm(
				Rot.RotateVector(ChaosEngineForceLocalN) * 100.0,
				LocCm + Rot.RotateVector(CenterOfMassLocalM * 100.0));
		}
		ThrustTorqueLocalNm = EngineTorqueLocalNm;
		if (!CosmCheats::bInfiniteFuel)
		{
			StageFuelKg[CurrentStage] = FMath::Max(CurrentStageFuel - BurnKg, 0.0);
			FuelKg = GetTotalActiveFuelKg();
			UpdatePhysicsMass();
		}
		if (GetCurrentStageFuelKg() <= 0.0)
		{
			CutThrottle();
		}
		if (ThrustN > 0.0)
		{
			EngineDeltaVMps += Rot.RotateVector(ChaosEngineForceLocalN / MassKg) * DeltaSeconds;
		}
	}
	else if (Throttle > 0.0 && VesselDefinition && (CurrentStageFuel <= 0.0 || MaxThrustN <= 0.0))
	{
		CutThrottle();
	}
	if (DockedHulls.IsEmpty()) { LastHostEngineThrustN = ThrustN; }
	LastAppliedThrustN = ThrustN;
	LastAppliedStepLoads = CosmStructure::CaptureAppliedStepLoads(
		ThrustN, ThrustTorqueLocalNm, GetWetMassKg(), LastStateUniverseTimeSec);
	if (ThrustN > 0.0 && ForceLedger.Rows.Num() == EngineRowStart)
	{
		RecordVesselForce(CosmStructure::ECosmLoadSource::Engine,
			CenterOfMassLocalM, ChaosEngineForceLocalN);
	}

	// RCS translation shares the analytic allocation and propellant burn; each
	// firing jet is applied at its mount so Chaos gets the same translation and
	// trim torque as the manual integrator.
	FVector ControlTorqueNm = FVector::ZeroVector;
	FVector RcsDemandNm = FVector::ZeroVector;
	if (CanSteerAfterDamage()) { StepAttitudeControl(DeltaSeconds, ControlTorqueNm, &RcsDemandNm); }
	IntegrateRcs(DeltaSeconds, CenterOfMassLocalM, RcsDemandNm);
	if (LastRcsStepFraction > 0.0 && ChaosSurfaceBody)
	{
		for (int32 JetIndex = 0; JetIndex < LastRcsOutput.JetFractions.Num() && JetIndex < RcsJets.Num(); ++JetIndex)
		{
			const double JetFraction = LastRcsOutput.JetFractions[JetIndex] * LastRcsStepFraction;
			if (JetFraction <= 1.0e-9) { continue; }
			const FCosmRcsJet& Jet = RcsJets[JetIndex];
			ChaosSurfaceBody->AddForceAtWorldCm(
				Rot.RotateVector(Jet.ForceN * JetFraction) * 100.0,
				LocCm + Rot.RotateVector(Jet.PositionM * 100.0));
		}
	}

	// Aerodynamics, parachutes and heating against the co-rotating air.
	const FCosmAeroFlow Flow = MakeAeroFlow(Air, AirRelativeVelMps, Rot, CenterOfMassLocalM, MassKg, ThrustN);
	ApplyAeroLoads(Flow, Rot, true);
	if (LastAero.DensityKgM3 > 0.0 && DeltaSeconds > 0.0)
	{
		AdvanceChuteDeployment(RecoveryAltitudeM(Info, AltM),
			FVector::DotProduct(ManualBodyState.LinearVelocityMps, ManualBodyState.PositionM.GetSafeNormal()),
			LastAero.DynamicPressurePa, DeltaSeconds);
	}
	AdvanceThermalFlow(Air, Flow, Rot, DeltaSeconds);
	if (ChaosSurfaceBody
		&& FMath::Abs(ChaosSurfaceBody->GetBuiltMassKg() - GetWetMassKg()) > 0.25)
	{
		TArray<double> PartMassKg;
		GetPartMassKg(PartMassKg);
		ChaosSurfaceBody->UpdateMassProperties(GetWetMassKg(), CenterOfMassLocalM, PartMassKg);
	}

	// Sweep the actual oriented proxy, not a ray through its centre. On a
	// slope or tipped hull the first contact is usually an edge or corner.
	// Chaos owns the normal collision; only the tangent impulses are solved
	// here, against the true co-rotating surface velocity at each support.
	{
		const FVector UpWorld = ManualBodyState.PositionM.GetSafeNormal();
		const FVector ComCm = ChaosSurfaceBody->GetCenterOfMassWorldCm();
		const FVector ComRelM = ManualBodyState.PositionM + (ComCm - LocCm) * 0.01;
		const FVector GroundVelocity = FVector::CrossProduct(PlanetSpin, ComRelM);
		const FVector GroundAccel = FVector::CrossProduct(PlanetSpin, GroundVelocity);
		const FVector FreeAccel = Rot.RotateVector(ForceLedger.SumAbout(CenterOfMassLocalM).ForceN)
			/ MassKg - GroundAccel;
		FCollisionQueryParams ProbeParams(SCENE_QUERY_STAT(CosmChaosContactProbe), false, this);
		ProbeParams.AddIgnoredActor(ChaosSurfaceBody);
		TArray<CosmSurfaceContact::FSupport, TInlineAllocator<16>> Supports;
		constexpr double MarginCm = 1.0;
		for (const FCosmChaosShapeInfo& Shape : ChaosSurfaceBody->GetShapeInfos())
		{
			if (!VesselDefinition || !VesselDefinition->Parts.IsValidIndex(Shape.PartIndex)) { continue; }
			const FCosmVesselPartInstance& Mount = VesselDefinition->Parts[Shape.PartIndex];
			if (!Mount.Part || Mount.Stage < CurrentStage) { continue; }
			const FQuat ShapeRot = Rot * Shape.LocalTransform.GetRotation();
			const FVector Center = LocCm + Rot.RotateVector(Shape.LocalTransform.GetLocation());
			FHitResult Hit;
			if (!World->SweepSingleByObjectType(Hit, Center + UpWorld * 25.0, Center - UpWorld * MarginCm,
				ShapeRot, FCollisionObjectQueryParams(ECC_WorldStatic),
				FCollisionShape::MakeBox(Shape.ExtentCm), ProbeParams)
				|| !Hit.GetComponent() || !Hit.GetComponent()->IsPhysicsCollisionEnabled()
				|| Hit.GetComponent()->GetCollisionResponseToChannel(ECC_PhysicsBody) != ECR_Block
				|| FVector::DotProduct(Hit.ImpactNormal, UpWorld) <= 0.0)
			{
				continue;
			}
			const auto& Physics = Mount.Part->Physics;
			FCosmContactMaterial Part;
			Part.FrictionStatic = Physics.ContactFrictionStatic;
			Part.FrictionDynamic = Physics.ContactFrictionDynamic;
			Part.Restitution = Physics.ContactRestitution;
			auto& Support = Supports.AddDefaulted_GetRef();
			Support.PartIndex = Shape.PartIndex;
			const bool bDeck = Hit.GetComponent()->ComponentHasTag(TEXT("CosmLaunchDeck"));
			Support.Material = CosmSurfaceContact::GroundPair(Part, bDeck);
			// A convex sweep can report a bevel or simplex normal even inside
			// the flat deck. Its authored top plane has a unique normal.
			Support.Normal = bDeck && (Hit.ImpactNormal | Hit.GetComponent()->GetUpVector()) > 0.98
				? Hit.GetComponent()->GetUpVector() : Hit.ImpactNormal.GetSafeNormal();
			// Face-on sweeps return an arbitrary triangle witness. Centre the
			// support on the face to avoid changing its lever arm at a PQS seam.
			const FVector LocalNormal = ShapeRot.UnrotateVector(Support.Normal);
			const FVector ContactCm = !Hit.bStartPenetrating && LocalNormal.GetAbsMax() < 0.999999
				? Hit.ImpactPoint
				: Center - Support.Normal * (LocalNormal.GetAbs() | Shape.ExtentCm);
			Support.ArmM = (ContactCm - ComCm) * 0.01;
		}
		LastContactPointCount = Supports.Num();
		if (!Supports.IsEmpty())
		{
			ChaosLastSupportTimeSec = EpochSec;
			// Estimate sustained load, excluding the normal impact impulse, which
			// is already handled by Chaos. Thrust unloading a foot reduces grip.
			for (auto& Support : Supports)
			{
				Support.LoadN = MassKg * FMath::Max(0.0, -FVector::DotProduct(FreeAccel, Support.Normal)) / Supports.Num();
			}
			CosmSurfaceContact::SolveFriction(MakeArrayView(Supports), DeltaSeconds, MassKg,
				Rot, ManualBodyState.InverseInertiaLocalKgM2,
				// Restore the frame velocity removed on entry before subtracting inertial ground speed.
				PreVelCmS * 0.01 + FrameRotVelMps - GroundVelocity + FreeAccel * DeltaSeconds, PreAngRadS - PlanetSpin);
		}
		for (const auto& Support : Supports)
		{
			const FVector ContactCm = ComCm + Support.ArmM * 100.0;
			const FVector FrictionN = DeltaSeconds > UE_SMALL_NUMBER
				? Support.TangentImpulseNs / DeltaSeconds : FVector::ZeroVector;
			if (!FrictionN.IsNearlyZero())
			{
				ChaosSurfaceBody->AddForceAtWorldCm(FrictionN * 100.0, ContactCm);
			}
			const FCosmVesselPartInstance& Mount = VesselDefinition->Parts[Support.PartIndex];
			RecordStepForce(Support.PartIndex,
				Mount.Part->bLandingLeg ? CosmStructure::ECosmLoadSource::Gear : CosmStructure::ECosmLoadSource::Contact,
				Rot.UnrotateVector((ContactCm - LocCm) * 0.01),
				Rot.UnrotateVector(Support.Normal * Support.LoadN + FrictionN));
		}
		// Chaos hit events are sparse while a wreck skids or rolls. Keep the
		// touching episode alive from the physical support probes instead, so
		// rough-terrain chatter cannot re-arm crash events every 0.25 s.
		if (bTouchingTerrain && EpochSec - ChaosLastSupportTimeSec > 0.25)
		{
			bTouchingTerrain = false;
			LastTerrainContactMps.Reset();
			LastSurfaceContactMps.Reset();
			LastContactPointCount = 0;
		}
	}

	// Attitude control: the residual wheel/RCS torque is separate from the
	// engine gimbal moment already applied at the thrust mounts above.
	if (CanSteerAfterDamage())
	{
		if (!ControlTorqueNm.IsNearlyZero())
		{
			const FVector AngAccelLocal = ManualBodyState.InverseInertiaLocalKgM2.Multiply(ControlTorqueNm);
			ChaosSurfaceBody->AddAngularAccelerationRadS2(Rot.RotateVector(AngAccelLocal));
		}
	}
	TryThermalFailure();
}

void AVessel::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	Super::SetupPlayerInputComponent(PlayerInputComponent);

	// All vessel controls are routed through ACosmPlayerController. With the
	// persistent cursor / GameAndUI input mode the pawn input component could
	// be skipped when Slate held focus; the controller path stays active in
	// normal flight and while the map owns the camera.
}

void AVessel::InputThrottleAxis(float Val)
{
	ThrottleRate = static_cast<double>(Val);
}

void AVessel::InputYaw(float Val)
{
	YawInput = Val;
}

void AVessel::InputPitch(float Val)
{
	PitchInput = Val;
}

void AVessel::InputRoll(float Val)
{
	RollInput = Val;
}

void AVessel::AddCameraZoom(float Val)
{
	if (FMath::IsNearlyZero(Val))
	{
		return;
	}
	// Wheel up (positive) zooms in; one notch is ~15%.
	CameraZoom = FMath::Clamp(
		CameraZoom * FMath::Pow(0.85, static_cast<double>(Val)), 0.25, 6.0);
}

void AVessel::InputCameraZoom(float Val)
{
	AddCameraZoom(Val);
}

void AVessel::InputCutThrottle()
{
	EnginePlumes.Reset();
	Throttle = 0.0;
	ThrottleRate = 0.0;
	VirtualThrottleAxis = 0.0f;
}

void AVessel::CutThrottle()
{
	InputCutThrottle();
}

void AVessel::ToggleManual()
{
	COSM_ARCH_SCOPE_CAT(TEXT("ToggleManual"), TEXT("Vessel"));
	InputToggleManual();
}

void AVessel::SetVirtualThrottleAxis(float Value)
{
	VirtualThrottleAxis = FMath::Clamp(Value, -1.0f, 1.0f);
}

void AVessel::SetVirtualAttitude(float Roll, float Pitch, float Yaw)
{
	VirtualRollInput = FMath::Clamp(Roll, -1.0f, 1.0f);
	VirtualPitchInput = FMath::Clamp(Pitch, -1.0f, 1.0f);
	VirtualYawInput = FMath::Clamp(Yaw, -1.0f, 1.0f);
}

FString AVessel::GetSasModeName() const
{
	switch (SasMode)
	{
	case ECosmVesselSasMode::Stability: return TEXT("STABILITY");
	case ECosmVesselSasMode::Prograde: return TEXT("PROGRADE");
	case ECosmVesselSasMode::Retrograde: return TEXT("RETROGRADE");
	case ECosmVesselSasMode::RadialOut: return TEXT("RADIAL OUT");
	case ECosmVesselSasMode::RadialIn: return TEXT("RADIAL IN");
	case ECosmVesselSasMode::Normal: return TEXT("NORMAL");
	case ECosmVesselSasMode::AntiNormal: return TEXT("ANTI-NORMAL");
	case ECosmVesselSasMode::Node:
		return bSasNodeTargetValid || !AutomationCommand.GuidanceDirection.IsNearlyZero()
			? TEXT("NODE") : TEXT("NODE (NO PLAN)");
	case ECosmVesselSasMode::AntiNode:
		return bSasNodeTargetValid ? TEXT("ANTI-NODE") : TEXT("ANTI-NODE (NO PLAN)");
	case ECosmVesselSasMode::Target:
		return bSasTargetValid ? TEXT("TARGET") : TEXT("TARGET (NO TARGET)");
	case ECosmVesselSasMode::AntiTarget:
		return bSasTargetValid ? TEXT("ANTI-TARGET") : TEXT("ANTI-TARGET (NO TARGET)");
	default: return TEXT("OFF");
	}
}

void AVessel::SetSasMode(int32 Mode)
{
	const int32 Clamped = FMath::Clamp(Mode, 0, 11);
	SasMode = static_cast<ECosmVesselSasMode>(Clamped);
	if (SasMode == ECosmVesselSasMode::Stability)
	{
		SasHoldRotation = GetPhysicsAttitude().Rotator();
	}
	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(
			-1, 2.5f, FColor(120, 220, 255),
			FString::Printf(TEXT("SAS %s"), *GetSasModeName()));
	}
}

void AVessel::ToggleSas()
{
	if (SasMode == ECosmVesselSasMode::Off)
	{
		SasMode = ECosmVesselSasMode::Stability;
		SasHoldRotation = GetPhysicsAttitude().Rotator();
	}
	else
	{
		SasMode = ECosmVesselSasMode::Off;
	}

	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(
			-1, 2.5f,
			SasMode == ECosmVesselSasMode::Off ? FColor::Silver : FColor(120, 220, 255),
			FString::Printf(TEXT("SAS %s"), *GetSasModeName()));
	}
}

void AVessel::CycleSasMode()
{
	static const ECosmVesselSasMode Order[] =
	{
		ECosmVesselSasMode::Stability,
		ECosmVesselSasMode::Prograde,
		ECosmVesselSasMode::Retrograde,
		ECosmVesselSasMode::RadialOut,
		ECosmVesselSasMode::RadialIn,
		ECosmVesselSasMode::Normal,
		ECosmVesselSasMode::AntiNormal,
		ECosmVesselSasMode::Node,
		ECosmVesselSasMode::AntiNode,
		ECosmVesselSasMode::Target,
		ECosmVesselSasMode::AntiTarget
	};
	constexpr int32 Count = UE_ARRAY_COUNT(Order);

	int32 Index = 0;
	for (int32 I = 0; I < Count; ++I)
	{
		if (Order[I] == SasMode)
		{
			Index = I;
			break;
		}
	}
	if (SasMode == ECosmVesselSasMode::Off)
	{
		SasMode = ECosmVesselSasMode::Stability;
	}
	else
	{
		// Node/target modes only make sense with a plan/target. Skip them
		// rather than silently falling back to prograde.
		int32 Next = (Index + 1) % Count;
		for (int32 Step = 0; Step < Count; ++Step)
		{
			const ECosmVesselSasMode Candidate = Order[Next];
			const bool bNodeCandidate =
				Candidate == ECosmVesselSasMode::Node
				|| Candidate == ECosmVesselSasMode::AntiNode;
			const bool bTargetCandidate =
				Candidate == ECosmVesselSasMode::Target
				|| Candidate == ECosmVesselSasMode::AntiTarget;
			if ((bNodeCandidate && !bSasNodeTargetValid)
				|| (bTargetCandidate && !bSasTargetValid))
			{
				Next = (Next + 1) % Count;
				continue;
			}
			SasMode = Candidate;
			break;
		}
	}
	if (SasMode == ECosmVesselSasMode::Stability)
	{
		SasHoldRotation = GetPhysicsAttitude().Rotator();
	}

	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(
			-1, 2.5f, FColor(120, 220, 255),
			FString::Printf(TEXT("SAS %s"), *GetSasModeName()));
	}
}

void AVessel::SetSasNodeTarget(const FVector& Direction, bool bHasTarget)
{
	bSasNodeTargetValid = bHasTarget && !Direction.IsNearlyZero(1.0e-6);
	SasNodeDirection = bSasNodeTargetValid
		? Direction.GetSafeNormal() : FVector::ZeroVector;

	// The display node and guidance command have distinct lifetimes.
	const bool bGuidedNode = SasMode == ECosmVesselSasMode::Node
		&& !AutomationCommand.GuidanceDirection.IsNearlyZero();
	if (!bSasNodeTargetValid && !bGuidedNode
		&& (SasMode == ECosmVesselSasMode::Node || SasMode == ECosmVesselSasMode::AntiNode))
	{
		SasMode = ECosmVesselSasMode::Stability;
		SasHoldRotation = GetPhysicsAttitude().Rotator();
	}
}

void AVessel::SetSasTargetDirection(const FVector& Direction, bool bHasTarget)
{
	bSasTargetValid = bHasTarget && !Direction.IsNearlyZero(1.0e-6);
	SasTargetDirection = bSasTargetValid
		? Direction.GetSafeNormal() : FVector::ZeroVector;

	if (!bSasTargetValid
		&& (SasMode == ECosmVesselSasMode::Target
			|| SasMode == ECosmVesselSasMode::AntiTarget))
	{
		SasMode = ECosmVesselSasMode::Stability;
		SasHoldRotation = GetPhysicsAttitude().Rotator();
	}
}

void AVessel::InputToggleSas()
{
	ToggleSas();
}

void AVessel::InputCycleSas()
{
	CycleSasMode();
}

namespace
{
	constexpr double CosmVesselSasSlewRateDegPerSec = 35.0;
	// SAS-off release: a gentle rate damping (time constant ~0.17 s) that the
	// inertia-sized reaction wheels can supply for every normal stick rate.
	// The window is re-armed while the pilot holds attitude input and stays
	// active until the hull settles or the window expires.
	constexpr double CosmVesselSasOffReleaseDampingPerSec = 6.0;
	constexpr double CosmVesselSasOffReleaseDampWindowSec = 2.0;
	constexpr double CosmVesselSasOffRestRateRadPerSec = 1.0e-4;

	/**
	 * P1 synthetic authority. The legacy path could reach the full slew rate
	 * within one frame, so the placeholder allows the same angular acceleration.
	 * P2 replaces this with gimbal / CMG / RCS limits.
	 */
	constexpr double CosmVesselSyntheticAngularAccelRadPerSec2 = 100.0;
}

bool AVessel::BuildAttitudeDemand(double DeltaSeconds, FCosmVesselAttitudeDemand& OutDemand)
{
	OutDemand = FCosmVesselAttitudeDemand();
	if (SasMode == ECosmVesselSasMode::Off || bLandedSleep || DeltaSeconds <= 0.0)
	{
		return false;
	}
	const FQuat Current = GetPhysicsAttitude();
	OutDemand.MaxRateRadPerSec = FMath::DegreesToRadians(CosmVesselSasSlewRateDegPerSec);
	// Prograde / retrograde align the stack (+Z) with the velocity axis using
	// the shortest rotation from the current attitude, preserving roll. The old
	// fixed radial roll reference made PRO -> RET a pure 180-degree roll flip and
	// jumped when the flight path became steep. Latching the last non-zero
	// velocity direction also prevents the target from chattering near zero speed.
	if (SasMode == ECosmVesselSasMode::Prograde || SasMode == ECosmVesselSasMode::Retrograde)
	{
		const FVector CurrentNose = Current.GetAxisZ();
		// A shield must point into the moving gas. Tracking the inertial
		// velocity here introduces steady sideslip and saturates the wheels,
		// especially as the descending capsule approaches co-rotation.
		FVector ReferenceMps = UniVelMps;
		if (SasMode == ECosmVesselSasMode::Retrograde && Thermal.HottestShieldK > 0.0
			&& LastAero.DensityKgM3 > 0.0 && !bOnRails && CVarSurfaceCorotation.GetValueOnGameThread() != 0)
		{
			ReferenceMps -= FVector::CrossProduct(BodyAngularVelocity, ManualBodyState.PositionM);
		}
		if (ReferenceMps.SizeSquared() > 1.0)
		{
			SasLastProgradeDirection = ReferenceMps.GetSafeNormal();
		}
		else if (SasLastProgradeDirection.IsNearlyZero())
		{
			SasLastProgradeDirection = CurrentNose.IsNearlyZero() ? FVector::UpVector : CurrentNose;
		}
		const FVector Target = SasMode == ECosmVesselSasMode::Retrograde
			? -SasLastProgradeDirection : SasLastProgradeDirection;
		const FQuat Align = FQuat::FindBetweenNormals(CurrentNose, Target.IsNearlyZero() ? CurrentNose : Target);
		OutDemand.DesiredQuat = (Align * Current).GetNormalized();
		OutDemand.DesiredRot = OutDemand.DesiredQuat.Rotator();
		return true;
	}
	if (SasMode == ECosmVesselSasMode::Node
		&& !AutomationCommand.AlignmentAxis.IsNearlyZero()
		&& !AutomationCommand.GuidanceDirection.IsNearlyZero())
	{
		const FQuat Turn = FQuat::FindBetweenNormals(
			Current.RotateVector(AutomationCommand.AlignmentAxis),
			AutomationCommand.GuidanceDirection);
		OutDemand.DesiredQuat = (Turn * Current).GetNormalized();
		OutDemand.DesiredRot = OutDemand.DesiredQuat.Rotator();
		OutDemand.bRelativeAlignment = true;
		return true;
	}

	const bool bPilotAttitude =
		!FMath::IsNearlyZero(PitchInput) || !FMath::IsNearlyZero(YawInput)
		|| !FMath::IsNearlyZero(RollInput)
		|| !FMath::IsNearlyZero(VirtualPitchInput)
		|| !FMath::IsNearlyZero(VirtualYawInput)
		|| !FMath::IsNearlyZero(VirtualRollInput);
	if (bPilotAttitude)
	{
		// Manual stick wins; stability re-captures the new attitude so it holds
		// where the pilot released it.
		if (SasMode == ECosmVesselSasMode::Stability)
		{
			SasHoldRotation = GetPhysicsAttitude().Rotator();
		}
		return false;
	}

	FRotator Desired = SasHoldRotation;
	if (SasMode != ECosmVesselSasMode::Stability)
	{
		UWorld* World = GetWorld();
		UCosmOrbitSubsystem* Orbit = World
			? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
		FCosmBodyInfo Info;
		const bool bHasBody = Orbit
			&& Orbit->GetBodyInfo(Orbit->FindSOIBody(UniPosM), Info)
			&& Info.SurfaceRadiusM > 0.0;

		const FVector SurfaceUp = bHasBody
			? (UniPosM - Info.UniPosM).GetSafeNormal() : FVector::UpVector;
		const FVector Prograde = UniVelMps.GetSafeNormal();
		FVector Forward = GetPhysicsUpVector();
		FVector UpRef = SurfaceUp;

		switch (SasMode)
		{
		case ECosmVesselSasMode::Prograde:
			Forward = Prograde.IsNearlyZero() ? Forward : Prograde;
			break;
		case ECosmVesselSasMode::Retrograde:
			Forward = Prograde.IsNearlyZero() ? Forward : -Prograde;
			break;
		case ECosmVesselSasMode::RadialOut:
			Forward = SurfaceUp;
			UpRef = Prograde.IsNearlyZero() ? UpRef : Prograde;
			break;
		case ECosmVesselSasMode::RadialIn:
			Forward = -SurfaceUp;
			UpRef = Prograde.IsNearlyZero() ? UpRef : Prograde;
			break;
		case ECosmVesselSasMode::Normal:
			Forward = Prograde.IsNearlyZero()
				? Forward : FVector::CrossProduct(SurfaceUp, Prograde).GetSafeNormal();
			break;
		case ECosmVesselSasMode::AntiNormal:
			Forward = Prograde.IsNearlyZero()
				? Forward : -FVector::CrossProduct(SurfaceUp, Prograde).GetSafeNormal();
			break;
		case ECosmVesselSasMode::Node:
			if (!AutomationCommand.GuidanceDirection.IsNearlyZero())
			{
				Forward = AutomationCommand.GuidanceDirection.GetSafeNormal();
			}
			else
			{
				Forward = bSasNodeTargetValid
					? SasNodeDirection
					: (Prograde.IsNearlyZero() ? Forward : Prograde);
			}
			UpRef = SurfaceUp;
			break;
		case ECosmVesselSasMode::AntiNode:
			Forward = bSasNodeTargetValid
				? -SasNodeDirection
				: (Prograde.IsNearlyZero() ? Forward : -Prograde);
			UpRef = SurfaceUp;
			break;
		case ECosmVesselSasMode::Target:
			Forward = bSasTargetValid ? SasTargetDirection : Forward;
			UpRef = SurfaceUp;
			break;
		case ECosmVesselSasMode::AntiTarget:
			Forward = bSasTargetValid ? -SasTargetDirection : Forward;
			UpRef = SurfaceUp;
			break;
		default:
			break;
		}

		if (Forward.IsNearlyZero())
		{
			Forward = GetPhysicsUpVector();
		}
		if (Forward.IsNearlyZero())
		{
			Forward = FVector::ForwardVector;
		}

		// MakeFromXZ needs a non-parallel up reference.
		if (FMath::Abs(FVector::DotProduct(Forward, UpRef)) > 0.98)
		{
			UpRef = FVector::CrossProduct(Forward, FVector::RightVector);
			if (UpRef.IsNearlyZero())
			{
				UpRef = FVector::CrossProduct(Forward, FVector::ForwardVector);
			}
			UpRef = UpRef.GetSafeNormal();
			if (UpRef.IsNearlyZero())
			{
				UpRef = FVector::UpVector;
			}
		}
		// The rocket's thrust/nose axis is local +Z, not +X. MakeFromZX puts
		// +Z on the target direction; using MakeFromXZ here pointed the side of
		// the stack at prograde and made SAS burns fight the trajectory.
		Desired = FRotationMatrix::MakeFromZX(Forward, UpRef).Rotator();
	}

	OutDemand.DesiredRot = Desired;
	OutDemand.DesiredQuat = Desired.Quaternion();
	return true;
}

void AVessel::UpdateEngineGimbal(double DeltaSeconds)
{
	const double RangeRad = CachedGimbalRangeRad;
	if (RangeRad <= 0.0 || DeltaSeconds <= 0.0)
	{
		if (RangeRad <= 0.0)
		{
			EngineGimbalDeflectionRad = FVector::ZeroVector;
		}
		return;
	}
	const double Pitch = FMath::Clamp(
		static_cast<double>(PitchInput) + VirtualPitchInput, -1.0, 1.0);
	const double Roll = FMath::Clamp(
		static_cast<double>(RollInput) + VirtualRollInput, -1.0, 1.0);
	const double Yaw = FMath::Clamp(
		static_cast<double>(YawInput) + VirtualYawInput, -1.0, 1.0);
	const bool bPilotAttitude = !FMath::IsNearlyZero(Pitch)
		|| !FMath::IsNearlyZero(Roll) || !FMath::IsNearlyZero(Yaw);
	const bool bStabilizing = SasMode != ECosmVesselSasMode::Off
		|| !AutomationCommand.GuidanceDirection.IsNearlyZero()
		|| !AutomationCommand.AlignmentAxis.IsNearlyZero();
	if (bPilotAttitude && CVarSasOffReleaseDamping.GetValueOnGameThread() != 0)
	{
		// Arm the SAS-off release-damping window for the moment the stick is let go.
		SasOffReleaseDampTimeSec = CosmVesselSasOffReleaseDampWindowSec;
	}
	else if (CVarSasOffReleaseDamping.GetValueOnGameThread() == 0)
	{
		SasOffReleaseDampTimeSec = 0.0;
	}
	const bool bFueled = CosmCheats::bInfiniteFuel || GetCurrentStageFuelKg() > 0.0;
	// LastAppliedThrustN is cleared at the top of IntegrateManualFlight before
	// this call, so latch thrust intent from throttle/fuel/stage instead.
	const bool bThrusting = Throttle > 0.01 && MaxThrustN > 0.0 && bFueled;
	FVector Target = FVector::ZeroVector;
	const double MaxTargetTan = FMath::Tan(FMath::Min(RangeRad, 1.4));
	if (bFueled && CanOperateAfterDamage() && MaxThrustN > 0.0)
	{
		if (bThrusting)
		{
			// While the engine is producing thrust the nozzle is driven in closed
			// loop from the same rate/torque demand the attitude controller tracks.
			// The old open-loop stick->deflection mapping kept pushing at full
			// deflection after the hull reached the commanded rate; the reaction
			// wheels had to cancel that torque for the whole hold, wound up to
			// saturation and could no longer stop the roll after release.
			const FVector Omega = ManualBodyState.AngularVelocityLocalRadPerSec;
			const double RateGainPerSec = 1.0
				/ FMath::Max(DeltaSeconds, UE_DOUBLE_SMALL_NUMBER);
			CosmAttitude::FCosmControlAuthority Unlimited;
			Unlimited.MaxTorqueNm = FVector(1.0e18, 1.0e18, 1.0e18);
			if (bPilotAttitude)
			{
				FVector RateCmd = PilotRateCommandLocal(Roll, Pitch, Yaw,
					FMath::DegreesToRadians(30.0), FMath::DegreesToRadians(20.0), FMath::DegreesToRadians(15.0));
				if (CVarActuatorAuthority.GetValueOnGameThread() != 0 && CachedWheelMomentumNms > 0.0)
				{
					const double HoldableRate = CachedWheelMomentumNms
						/ FMath::Max(InertiaDiagonalLocalKgM2.GetAbsMax(), 1.0);
					RateCmd = RateCmd.GetClampedToMaxSize(
						FMath::Min(FMath::DegreesToRadians(30.0), 0.5 * HoldableRate));
				}
				const FVector Desired = CosmAttitude::TorqueCommandTensor(
					RateCmd, Omega, InertiaTensorLocalKgM2, Unlimited, RateGainPerSec, true);
				Target = SolveEngineThrustTorqueDeflectionLocal(Desired);
				if (bAircraftCraft && bAircraftGear && bAircraftGearOnGround)
				{
					// Wheeled aircraft: keep thrust vectoring parked until the
					// rotation speed band, matching the wheel pitch-authority gate.
					FVector GroundVelocity = ManualBodyState.LinearVelocityMps;
					if (CVarSurfaceCorotation.GetValueOnGameThread() != 0 && BodyAngularVelocity.SizeSquared() > 0.0)
					{
						GroundVelocity -= FVector::CrossProduct(BodyAngularVelocity, ManualBodyState.PositionM);
					}
					Target *= FMath::Clamp((GroundVelocity.Size() - 45.0) / 25.0, 0.0, 1.0);
				}
			}
			else if (bStabilizing)
			{
				// Automated attitude hold trims the thrust line through the wet
				// centre of mass so reaction wheels do not wind up cancelling a
				// standing thrust offset for the whole burn.
				Target = ComputeEngineTrimDeflectionLocal();
			}
			else if (SasOffReleaseDampTimeSec > 0.0
				&& Omega.SizeSquared() > FMath::Square(CosmVesselSasOffRestRateRadPerSec))
			{
				// SAS off after releasing the stick: use the gimbal to damp the
				// residual roll too, not just the reaction wheels. This still
				// stops the spin while burning even when the wheels are saturated.
				const FVector DampingTorque = InertiaTensorLocalKgM2.Multiply(
					Omega * -CosmVesselSasOffReleaseDampingPerSec);
				Target = SolveEngineThrustTorqueDeflectionLocal(DampingTorque);
			}
		}
		else if (bPilotAttitude)
		{
			// Not thrusting: keep the open-loop stick->nozzle mapping as visual feedback.
			// Aircraft have no nozzle roll axis: X is pitch tilt, Y is yaw tilt.
			Target = bAircraftCraft ? FVector(-Pitch, Yaw, 0.0) : FVector(-Pitch, Roll, Yaw);
			if (Target.SizeSquared() > 1.0)
			{
				Target.Normalize();
			}
			Target *= MaxTargetTan;
		}
		else if (bStabilizing)
		{
			// Automated attitude hold trims the thrust line through the wet
			// centre of mass so reaction wheels do not wind up cancelling a
			// standing thrust offset for the whole burn.
			Target = ComputeEngineTrimDeflectionLocal();
		}
	}
	FVector Delta = Target - EngineGimbalDeflectionRad;
	const double MaxStep = FMath::Tan(FMath::Min(
		CachedGimbalRateRadPerSec * DeltaSeconds, 1.4));
	if (MaxStep > 0.0 && Delta.SizeSquared() > MaxStep * MaxStep)
	{
		Delta = Delta.GetSafeNormal() * MaxStep;
	}
	EngineGimbalDeflectionRad += Delta;
	const double MaxTan = FMath::Tan(FMath::Min(RangeRad, 1.4));
	EngineGimbalDeflectionRad = EngineGimbalDeflectionRad.GetClampedToMaxSize(MaxTan);
}

FVector AVessel::PilotRateCommandLocal(double Roll, double Pitch, double Yaw,
	double RollRateRadPerSec, double PitchRateRadPerSec, double YawRateRadPerSec) const
{
	if (bAircraftCraft)
	{
		// Single-piece aircraft body axes are +X up, +Y right span, +Z nose:
		// a physical rate about X is yaw, about Y is pitch, about Z is roll.
		return FVector(YawRateRadPerSec * Yaw, PitchRateRadPerSec * Pitch, RollRateRadPerSec * Roll);
	}
	return FVector(RollRateRadPerSec * Roll, PitchRateRadPerSec * Pitch, YawRateRadPerSec * Yaw);
}

FVector AVessel::GetEnginePivotLocalM(int32 PartIndex) const
{
	if (!VesselDefinition || !VesselDefinition->Parts.IsValidIndex(PartIndex))
	{
		return FVector::ZeroVector;
	}
	const FCosmVesselPartInstance& Instance = VesselDefinition->Parts[PartIndex];
	if (!Instance.Part)
	{
		return Instance.RelTransform.GetLocation() * 0.01;
	}
	if (Instance.Part->Physics.IsAircraft())
	{
		// Integrated engine: push at the modeled nozzle pivot, not at the
		// airframe bounding-box origin.
		return Instance.RelTransform.GetLocation() * 0.01
			+ Instance.RelTransform.GetRotation().RotateVector(Instance.Part->Physics.Aircraft.NozzlePivotM);
	}
	return Instance.RelTransform.GetLocation() * 0.01;
}

FVector AVessel::ComputeEngineThrustDirectionLocal(
	double EngineRangeRad, const FVector& MountLocalM) const
{
	if (EngineRangeRad <= 0.0 || CachedGimbalRangeRad <= 0.0)
	{
		return FVector::UpVector;
	}
	const double MaxTanAll = FMath::Tan(FMath::Min(CachedGimbalRangeRad, 1.4));
	const double MaxTanEngine = FMath::Tan(FMath::Min(EngineRangeRad, 1.4));
	const double Scale = MaxTanEngine / FMath::Max(MaxTanAll, UE_DOUBLE_SMALL_NUMBER);
	FVector Tilt(EngineGimbalDeflectionRad.X, EngineGimbalDeflectionRad.Y, 0.0);
	const FVector Radial(MountLocalM.X, MountLocalM.Y, 0.0);
	const double Radius = Radial.Size();
	if (Radius > 1.0e-3 && FMath::Abs(EngineGimbalDeflectionRad.Z) > 1.0e-12)
	{
		// Positive yaw tilts the nozzle tangentially counter-clockwise seen
		// from +Z, producing +Z torque on a cluster of offset engines.
		const FVector Tangent(-Radial.Y / Radius, Radial.X / Radius, 0.0);
		Tilt += Tangent * EngineGimbalDeflectionRad.Z;
	}
	Tilt *= Scale;
	if (Tilt.SizeSquared() > MaxTanEngine * MaxTanEngine)
	{
		Tilt = Tilt.GetSafeNormal() * MaxTanEngine;
	}
	return FVector(Tilt.X, Tilt.Y, 1.0).GetSafeNormal();
}

FVector AVessel::ComputeEngineTrimDeflectionLocal() const
{
	return SolveEngineThrustTorqueDeflectionLocal(FVector::ZeroVector);
}

FVector AVessel::SolveEngineThrustTorqueDeflectionLocal(const FVector& DesiredThrustTorqueNm) const
{
	if (!VesselDefinition || MaxThrustN <= 0.0 || CachedGimbalRangeRad <= 0.0)
	{
		return FVector::ZeroVector;
	}
	const double MaxTanAll = FMath::Tan(FMath::Min(CachedGimbalRangeRad, 1.4));
	if (MaxTanAll <= 1.0e-9)
	{
		return FVector::ZeroVector;
	}
	// Linearized thrust torque about the wet centre: tau(T) = Tau0 + J * T,
	// where T is the tangent deflection (X/Y lateral, Z tangential yaw), and
	// everything is normalized by the current thrust so trim (desired = 0) is
	// independent of throttle while rate/torque tracking scales correctly.
	const double ThrustRef = FMath::Max(
		MaxThrustN * FMath::Clamp(Throttle, 0.0, 1.0), 1.0);
	FVector Tau0 = FVector::ZeroVector;
	FVector C0 = FVector::ZeroVector;
	FVector C1 = FVector::ZeroVector;
	FVector C2 = FVector::ZeroVector;
	for (const int32 PartIndex : StageEngineIndices)
	{
		if (!VesselDefinition->Parts.IsValidIndex(PartIndex)) { continue; }
		const FCosmVesselPartInstance& Instance = VesselDefinition->Parts[PartIndex];
		const UPartDefinition* Part = Instance.Part;
		if (!Part || Instance.Stage != CurrentStage || Part->Engine.MaxThrustN <= 0.0)
		{
			continue;
		}
		const double Share = Part->Engine.MaxThrustN / MaxThrustN;
		const FVector MountM = GetEnginePivotLocalM(PartIndex);
		const FVector ArmM = MountM - CenterOfMassLocalM;
		const double TanScale = FMath::Tan(FMath::Min(
			FMath::DegreesToRadians(Part->Engine.GimbalRangeDeg), 1.4)) / MaxTanAll;
		const double Weight = Share * TanScale;
		Tau0 += FVector::CrossProduct(ArmM, FVector(0.0, 0.0, Share));
		C0 += FVector::CrossProduct(ArmM, FVector(Weight, 0.0, 0.0));
		C1 += FVector::CrossProduct(ArmM, FVector(0.0, Weight, 0.0));
		const FVector Radial(MountM.X, MountM.Y, 0.0);
		const double Radius = Radial.Size();
		if (Radius > 1.0e-3)
		{
			const FVector Tangent(-Radial.Y / Radius, Radial.X / Radius, 0.0);
			C2 += FVector::CrossProduct(ArmM, Tangent * Weight);
		}
	}
	auto Dot = [](const FVector& A, const FVector& B) { return A.X * B.X + A.Y * B.Y + A.Z * B.Z; };
	const FVector Residual = DesiredThrustTorqueNm / ThrustRef - Tau0;
	const double Eps = 1.0e-9 * (Dot(C0, C0) + Dot(C1, C1) + Dot(C2, C2) + 1.0);
	const double M00 = Dot(C0, C0) + Eps;
	const double M11 = Dot(C1, C1) + Eps;
	const double M22 = Dot(C2, C2) + Eps;
	const double M01 = Dot(C0, C1);
	const double M02 = Dot(C0, C2);
	const double M12 = Dot(C1, C2);
	const FVector B(Dot(C0, Residual), Dot(C1, Residual), Dot(C2, Residual));
	const double Det = M00 * (M11 * M22 - M12 * M12)
		- M01 * (M01 * M22 - M12 * M02)
		+ M02 * (M01 * M12 - M11 * M02);
	if (FMath::Abs(Det) <= 1.0e-18)
	{
		return FVector::ZeroVector;
	}
	const double Inv = 1.0 / Det;
	const FVector Solution(
		(B.X * (M11 * M22 - M12 * M12) - M01 * (B.Y * M22 - M12 * B.Z)
			+ M02 * (B.Y * M12 - M11 * B.Z)) * Inv,
		(M00 * (B.Y * M22 - M12 * B.Z) - B.X * (M01 * M22 - M12 * M02)
			+ M02 * (M01 * B.Z - B.Y * M02)) * Inv,
		(M00 * (M11 * B.Z - B.Y * M12) - M01 * (M01 * B.Z - B.Y * M02)
			+ B.X * (M01 * M12 - M11 * M02)) * Inv);
	return Solution.ContainsNaN() ? FVector::ZeroVector
		: Solution.GetClampedToMaxSize(MaxTanAll);
}

FVector AVessel::GetEngineNozzleDirectionLocal(int32 PartIndex) const
{
	if (!VesselDefinition || !VesselDefinition->Parts.IsValidIndex(PartIndex))
	{
		return FVector::UpVector;
	}
	const FCosmVesselPartInstance& Instance = VesselDefinition->Parts[PartIndex];
	if (!Instance.Part || Instance.Stage < CurrentStage
		|| Instance.Part->Engine.MaxThrustN <= 0.0
		|| Instance.Part->Engine.GimbalRangeDeg <= 0.0)
	{
		return FVector::UpVector;
	}
	return ComputeEngineThrustDirectionLocal(
		FMath::DegreesToRadians(Instance.Part->Engine.GimbalRangeDeg),
		GetEnginePivotLocalM(PartIndex));
}

namespace
{
	/** Lowest rendered point along the thrust axis, in vessel-local centimetres. */
	double EngineExhaustPlaneCm(const UStaticMesh& Shape, const FTransform& Pose,
		const FVector& OriginCm, const FVector& Axis)
	{
		const FBox Bounds = Shape.GetBoundingBox();
		const FVector Center = Pose.TransformPosition(Bounds.GetCenter());
		const FVector Projection = Pose.GetRotation().UnrotateVector(Axis) * Pose.GetScale3D();
		return (Center - OriginCm).Dot(Axis) - Bounds.GetExtent().Dot(Projection.GetAbs());
	}

	FVector EngineNozzleExitCm(const UStaticMeshComponent& Mesh, const FTransform& Pose, const FVector& Axis)
	{
		static const FName NozzleSocket(TEXT("Nozzle"));
		if (Mesh.DoesSocketExist(NozzleSocket))
		{
			return Pose.TransformPosition(Mesh.GetSocketTransform(NozzleSocket, RTS_Component).GetLocation());
		}

		// CF25R uses a centred, unit-box bell. Legacy engines may be inverted
		// cones or have a separate lip extending below their primitive base.
		const FVector OriginCm = Pose.GetLocation();
		double Plane = EngineExhaustPlaneCm(*Mesh.GetStaticMesh(), Pose, OriginCm, Axis);
		for (const USceneComponent* Child : Mesh.GetAttachChildren())
		{
			const auto* Detail = Cast<UStaticMeshComponent>(Child);
			if (Detail && Detail->GetStaticMesh())
			{
				Plane = FMath::Min(Plane, EngineExhaustPlaneCm(*Detail->GetStaticMesh(),
					Detail->GetRelativeTransform() * Pose, OriginCm, Axis));
			}
		}
		return OriginCm + Axis * Plane;
	}
}

void AVessel::UpdateEngineVisuals(double TimeSec)
{
	if (!VesselDefinition || !BodyMesh || bFirstPersonCamera || bDeepSpacePointMass)
	{
		EnginePlumes.Reset();
		return;
	}
	// Keep nozzles moving even while the throttle is closed. Only current-stage
	// engines participate in this actuator; dormant upper stages stay at rest.
	for (const auto& Binding : EngineMeshByPart)
	{
		UStaticMeshComponent* Mesh = Binding.Value.Mesh.Get();
		if (!Mesh || Binding.Value.InstanceIndex != INDEX_NONE
			|| !VesselDefinition->Parts.IsValidIndex(Binding.Key)) { continue; }
		const auto& Mount = VesselDefinition->Parts[Binding.Key];
		if (Mount.Stage != CurrentStage || !Mount.Part
			|| Mount.Part->Engine.GimbalRangeDeg <= 0.0
			|| Mount.Part->Physics.IsAircraft()) { continue; }
		const FQuat Tilt = FQuat::FindBetweenNormals(FVector::UpVector,
			GetEngineNozzleDirectionLocal(Binding.Key));
		Mesh->SetRelativeRotation((Tilt * Mount.RelTransform.GetRotation()).GetNormalized());
	}

	const double EngineVisualThrottle = DockHost.IsValid() ? DockedVisualThrottle : Throttle;
	if (bOnRails || EngineVisualThrottle <= 0.0 || !CanOperateAfterDamage() || GetCurrentStageFuelKg() <= 0.0)
	{
		EnginePlumes.Reset();
		return;
	}

	EngineExhausts.Reset();
	for (const CosmStructure::FCosmPartForceRecord& Row : ForceLedger.Rows)
	{
		if (Row.Source != CosmStructure::ECosmLoadSource::Engine
			|| !VesselDefinition->Parts.IsValidIndex(Row.PartIndex)
			|| Row.ForceLocalN.IsNearlyZero()) { continue; }

		const FCosmVesselPartInstance& Mount = VesselDefinition->Parts[Row.PartIndex];
		if (!Mount.Part || !Mount.Part->HasEngine() || Mount.Stage != CurrentStage
			|| Mount.Part->Physics.IsAircraft()
			|| Mount.Links.InstanceId != Row.InstanceId) { continue; }

		const auto* Binding = EngineMeshByPart.Find(Row.PartIndex);
		const UStaticMeshComponent* Mesh = Binding ? Binding->Mesh.Get() : nullptr;
		if (!Mesh || !Mesh->GetStaticMesh() || !Mesh->IsVisible()) { continue; }

		FVector Axis = Row.ForceLocalN.GetSafeNormal();
		FTransform Pose = Mesh->GetRelativeTransform();
		if (Binding->InstanceIndex != INDEX_NONE)
		{
			// Batches flex as a unit. Their unarticulated bells stay at their
			// own exit planes, while exhaust still follows the force vector.
			const auto* Batch = Cast<UInstancedStaticMeshComponent>(Mesh);
			FTransform InstancePose;
			if (!Batch || !Batch->GetInstanceTransform(Binding->InstanceIndex, InstancePose)) { continue; }
			Pose = InstancePose * Pose;
			Axis = FVector::UpVector;
		}
		const FVector ExitCm = EngineNozzleExitCm(*Mesh, Pose, Axis);
		const FVector SizeM = Pose.GetScale3D().GetAbs();
		EngineExhausts.Add({ExitCm, Row.ForceLocalN, Mount.Part->Engine.MaxThrustN,
			FMath::Max(0.05, 0.62 * FMath::Min(SizeM.X, SizeM.Y))});
	}
	EnginePlumes.Update(*BodyMesh, EngineExhausts, TimeSec);
}

void AVessel::ApplySas(double DeltaSeconds)
{
	if (!CanSteerAfterDamage()) { return; }
	FCosmPerfDurationScope PerfScope(GetVesselPerfMetrics().SasUpdateMs);
	CosmPerf::AddCounter(GetVesselPerfMetrics().SasUpdateCount);

	FCosmVesselAttitudeDemand Demand;
	if (!BuildAttitudeDemand(DeltaSeconds, Demand))
	{
		return;
	}

	FQuat NewAttitude = FQuat::Identity;
	if (Demand.bRelativeAlignment)
	{
		const FQuat Current = GetPhysicsAttitude();
		const double AngleRad = Current.AngularDistance(Demand.DesiredQuat);
		const double MaxStepRad = FMath::DegreesToRadians(
			CosmVesselSasSlewRateDegPerSec * DeltaSeconds);
		const double Fraction = AngleRad > 1.e-8
			? FMath::Min(1.0, MaxStepRad / AngleRad) : 1.0;
		NewAttitude = FQuat::Slerp(Current, Demand.DesiredQuat, Fraction).GetNormalized();
	}
	else
	{
		NewAttitude = FMath::RInterpConstantTo(
			GetPhysicsAttitude().Rotator(), Demand.DesiredRot,
			static_cast<float>(DeltaSeconds), CosmVesselSasSlewRateDegPerSec).Quaternion().GetNormalized();
	}

	if (bOnRails || DockHost.IsValid())
	{
		SetActorRotation(NewAttitude);
		return;
	}
	// Kinematic fallback in manual flight: keep the authoritative rigid-body
	// attitude in step with the actor and reset the interpolation pair.
	ManualBodyState.Attitude = NewAttitude;
	PrevManualAttitude = NewAttitude;
	SetActorRotation(NewAttitude);
	LastPublishedAttitude = GetActorQuat();
}

void AVessel::StepAttitudeControl(double DeltaSeconds, FVector& InOutTorqueNm, FVector* OutRcsNm)
{
	if (!bTorqueAttitude || DeltaSeconds <= 0.0)
	{
		return;
	}
	// Same gate as the legacy per-frame ApplySas call: never steer background stacks.
	// Map remote control (bRemoteControlActive) must keep manual-flight SAS and
	// remote attitude inputs alive while the player possesses the map pawn.
	if (!IsPlayerControlled() && !bRemoteControlActive
		&& AutomationCommand.GuidanceDirection.IsNearlyZero()
		&& AutomationCommand.AlignmentAxis.IsNearlyZero())
	{
		return;
	}

	FCosmPerfDurationScope PerfScope(GetVesselPerfMetrics().SasUpdateMs);
	CosmPerf::AddCounter(GetVesselPerfMetrics().SasUpdateCount);

	const double PilotPitch = FMath::Clamp(
		static_cast<double>(PitchInput) + VirtualPitchInput, -1.0, 1.0);
	const double PilotRoll = FMath::Clamp(
		static_cast<double>(RollInput) + VirtualRollInput, -1.0, 1.0);
	const double PilotYaw = FMath::Clamp(
		static_cast<double>(YawInput) + VirtualYawInput, -1.0, 1.0);
	const bool bPilotAttitude = !FMath::IsNearlyZero(PilotPitch)
		|| !FMath::IsNearlyZero(PilotRoll) || !FMath::IsNearlyZero(PilotYaw);

	FCosmVesselAttitudeDemand Demand;
	const bool bSasDemand = BuildAttitudeDemand(DeltaSeconds, Demand);
	// SAS off: holding the stick is a rate command; releasing it must command
	// zero rate so the residual spin is damped out instead of coasting until
	// the pilot taps the opposite key. The damping window is armed only while
	// the pilot is steering, so an uncommanded physical torque (e.g. an offset
	// engine with SAS off) still turns the craft instead of being cancelled.
	const bool bSasOffDampingEnabled = CVarSasOffReleaseDamping.GetValueOnGameThread() != 0;
	if (bPilotAttitude && bSasOffDampingEnabled)
	{
		SasOffReleaseDampTimeSec = CosmVesselSasOffReleaseDampWindowSec;
	}
	else if (!bSasOffDampingEnabled)
	{
		SasOffReleaseDampTimeSec = 0.0;
	}
	else
	{
		SasOffReleaseDampTimeSec = FMath::Max(0.0, SasOffReleaseDampTimeSec - DeltaSeconds);
	}
	bool bSasOffReleaseDamp = false;
	if (!bSasDemand && !bPilotAttitude)
	{
		// With SAS off and the stick released the FBW surfaces still follow the
		// stick: return them to neutral instead of freezing the last damping
		// command (which would leave a permanent roll/pitch trim deflection).
		auto NeutralizeIdleAircraftSurfaces = [this, DeltaSeconds]()
		{
			if (bAircraftFCS && AircraftSys.bInstalled)
			{
				CommandAircraftPrimaryControls(FVector::ZeroVector, DeltaSeconds, 1.0);
			}
			LastAttitudeTorqueLocalNm = FVector::ZeroVector;
			LastRateCommandLocalRad = FVector::ZeroVector;
		};
		if (!bSasOffDampingEnabled || SasOffReleaseDampTimeSec <= 0.0 || bLandedSleep)
		{
			NeutralizeIdleAircraftSurfaces();
			return;
		}
		const bool bAboveRest = ManualBodyState.AngularVelocityLocalRadPerSec.SizeSquared()
			> FMath::Square(CosmVesselSasOffRestRateRadPerSec);
		if (!bAboveRest)
		{
			// Settled: disarm so later uncommanded torques are not fought either.
			SasOffReleaseDampTimeSec = 0.0;
			NeutralizeIdleAircraftSurfaces();
			return;
		}
		bSasOffReleaseDamp = true;
	}

	const bool bStrictActuators = CVarActuatorAuthority.GetValueOnGameThread() != 0;
	constexpr double PitchRateDeg = 20.0;
	constexpr double YawRateDeg = 15.0;
	constexpr double RollRateDeg = 30.0;
	constexpr double SasSlewBandwidthRatio = 0.45;
	double MaxRateRadPerSec = bSasDemand
		? Demand.MaxRateRadPerSec
		: FMath::DegreesToRadians(RollRateDeg);
	if (bStrictActuators && CachedWheelMomentumNms > 0.0)
	{
		// Never command a rate the rotor cannot hold. Half the holdable rate
		// leaves the other half as braking headroom.
		const double HoldableRate = CachedWheelMomentumNms
			/ FMath::Max(InertiaDiagonalLocalKgM2.GetAbsMax(), 1.0);
		MaxRateRadPerSec = FMath::Min(MaxRateRadPerSec, 0.5 * HoldableRate);
	}
	FQuat Error = FQuat::Identity;
	FVector RateCmd = FVector::ZeroVector;
	double RateGainPerSec = 1.0 / FMath::Max(DeltaSeconds, UE_DOUBLE_SMALL_NUMBER);
	if (bPilotAttitude)
	{
		// Rocket body axes: X = roll, Y = pitch, Z = yaw. Single-piece aircraft
		// use +X up / +Y right / +Z nose, so the same stick maps to X = yaw,
		// Y = pitch, Z = roll. Torque comes from the gimbal thrust (when
		// burning) and the reaction-wheel residual, never a direct pose write.
		RateCmd = PilotRateCommandLocal(PilotRoll, PilotPitch, PilotYaw,
			FMath::DegreesToRadians(RollRateDeg),
			FMath::DegreesToRadians(PitchRateDeg),
			FMath::DegreesToRadians(YawRateDeg));
		if (bStrictActuators && CachedWheelMomentumNms > 0.0)
		{
			RateCmd = RateCmd.GetClampedToMaxSize(MaxRateRadPerSec);
		}
	}
	else if (bSasOffReleaseDamp)
	{
		// Rate command 0 with a bounded gain: reaction wheels sized for 6 rad/s^2
		// arrest the normal stick rates (<=30 deg/s), and the engine gimbal adds
		// damping while thrusting, so letting go of a key stops the roll cleanly.
		RateCmd = FVector::ZeroVector;
		RateGainPerSec = CosmVesselSasOffReleaseDampingPerSec;
	}
	else
	{
		Error = CosmAttitude::ErrorQuat(GetPhysicsAttitude(), Demand.DesiredQuat);
		// A 0.5 rad/s slew with 6 rad/s^2 wheel authority needs 0.021 rad
		// to brake. Start tapering before that point even at high tick rates.
		const double Gain = SasSlewBandwidthRatio / FMath::Max(DeltaSeconds, UE_DOUBLE_SMALL_NUMBER);
		RateCmd = CosmAttitude::RateCommand(
			Error, MaxRateRadPerSec,
			SasMode == ECosmVesselSasMode::Retrograde ? FMath::Min(Gain, 8.0) : Gain);
	}

	const FVector RateErr = RateCmd - ManualBodyState.AngularVelocityLocalRadPerSec;
	LastActuatorAuthority = BuildActuatorAuthority();
	FCosmActuatorAuthority Assisted = LastActuatorAuthority;
	if (bStrictActuators)
	{
		const double Assist = FMath::Max(0.0,
			static_cast<double>(CVarActuatorAssist.GetValueOnGameThread()));
		Assisted.GimbalTorqueNm *= Assist;
		Assisted.RcsTorqueNm *= Assist;
		Assisted.WheelTorqueNm *= Assist;
		Assisted.MaxTorqueNm *= Assist;
	}
	// The engine thrust already entered the force ledger along its nozzle
	// direction, so its moment is physical applied torque. Only the residual
	// belongs to reaction wheels / RCS; the gimbal share is not control torque.
	FCosmActuatorAuthority Control = Assisted;
	Control.GimbalTorqueNm = FVector::ZeroVector;
	Control.MaxTorqueNm = Assisted.WheelTorqueNm + Assisted.RcsTorqueNm;
	if (bStrictActuators && CachedWheelMomentumNms > 0.0)
	{
		CosmActuators::AllowWheelBraking(Control, WheelMomentumNms, RateErr, CachedWheelTorqueNm);
	}
	CosmAttitude::FCosmControlAuthority Unlimited;
	Unlimited.MaxTorqueNm = FVector(1.0e18, 1.0e18, 1.0e18);
	const FVector RequestedTotal = CosmAttitude::TorqueCommandTensor(
		RateCmd, ManualBodyState.AngularVelocityLocalRadPerSec,
		InertiaTensorLocalKgM2, Unlimited, RateGainPerSec, true);
	// Fly-by-wire aircraft (F/A-18D): derive surface commands from the desired
	// body torque, then feed the aerodynamic moment forward so the wheels only
	// trim the residual instead of fighting the stabilators/ailerons/rudders.
	double SurfacePitchGate = 1.0;
	if (bAircraftFCS && bAircraftGear && bAircraftGearOnGround)
	{
		FVector GroundVelocity = ManualBodyState.LinearVelocityMps;
		if (CVarSurfaceCorotation.GetValueOnGameThread() != 0 && BodyAngularVelocity.SizeSquared() > 0.0)
		{
			GroundVelocity -= FVector::CrossProduct(BodyAngularVelocity, ManualBodyState.PositionM);
		}
		SurfacePitchGate = FMath::Clamp((GroundVelocity.Size() - 45.0) / 25.0, 0.0, 1.0);
	}
	if (bAircraftFCS)
	{
		CommandAircraftPrimaryControls(RequestedTotal, DeltaSeconds, SurfacePitchGate);
	}
	// Feed forward the applied aerodynamic moment within existing actuator
	// limits. Free flight and pilot inputs keep their full aerodynamic response.
	const bool bTrackRetrograde = bSasDemand && !bPilotAttitude && SasMode == ECosmVesselSasMode::Retrograde;
	const bool bFeedForwardAero = bTrackRetrograde || bAircraftFCS;
	FVector RequestedResidual = RequestedTotal - ThrustTorqueLocalNm
		- (bFeedForwardAero ? LastAero.TorqueLocalNm : FVector::ZeroVector);
	if (bAircraftGear && bAircraftGearOnGround)
	{
		// On the wheels the wheel torque cannot rotate the aircraft at rest:
		// gate pitch authority with ground speed (0 below 45 m/s, full by
		// 70 m/s) and cap it below full wheel torque so early stick input cannot
		// wheelie the aircraft onto its tail. Once airborne the cap disappears.
		// Ground speed is body-relative velocity minus surface co-rotation;
		// the raw body-relative state already carries the planet's spin.
		FVector GroundVelocity = ManualBodyState.LinearVelocityMps;
		if (CVarSurfaceCorotation.GetValueOnGameThread() != 0 && BodyAngularVelocity.SizeSquared() > 0.0)
		{
			GroundVelocity -= FVector::CrossProduct(BodyAngularVelocity, ManualBodyState.PositionM);
		}
		const double GroundSpeedMps = GroundVelocity.Size();
		const double RotationGate = FMath::Clamp((GroundSpeedMps - 45.0) / 25.0, 0.0, 1.0);
		const double PitchCapNm = 0.55 * FMath::Max(CachedWheelTorqueNm, 0.0) * RotationGate;
		RequestedResidual.Y = FMath::Clamp(RequestedResidual.Y, -PitchCapNm, PitchCapNm);
	}

	FVector WheelTorque = FVector::ZeroVector;
	FVector AppliedTorque = FVector::ZeroVector;
	if (bStrictActuators)
	{
		AppliedTorque = CosmActuators::ClampTorque(Control, RequestedResidual, WheelTorque);
		if (OutRcsNm && !Control.RcsTorqueNm.IsNearlyZero())
		{
			// Keep routine SAS trim on the wheels. Stick commands and release
			// damping share the load, bounded by the installed jet moments.
			const bool bAssist = bPilotAttitude || bSasOffReleaseDamp;
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				const double Cap = LastActuatorAuthority.RcsTorqueNm[Axis] * 0.5;
				const double Wheel = Control.WheelTorqueNm[Axis];
				const double AxisDemand = AppliedTorque[Axis];
				const double WheelShare = bAssist ? 0.65 : 1.0;
				const double Jet = AxisDemand - FMath::Clamp(AxisDemand * WheelShare, -Wheel, Wheel);
				(*OutRcsNm)[Axis] = FMath::Clamp(Jet, -Cap, Cap);
				WheelTorque[Axis] = FMath::Clamp(AxisDemand - (*OutRcsNm)[Axis], -Wheel, Wheel);
			}
			// The physical jets enter through the point-force ledger, never twice.
			AppliedTorque = WheelTorque;
		}
	}
	else
	{
		const FVector Limit = InertiaDiagonalLocalKgM2
			* CosmVesselSyntheticAngularAccelRadPerSec2;
		AppliedTorque = FVector(
			FMath::Clamp(RequestedResidual.X, -FMath::Abs(Limit.X), FMath::Abs(Limit.X)),
			FMath::Clamp(RequestedResidual.Y, -FMath::Abs(Limit.Y), FMath::Abs(Limit.Y)),
			FMath::Clamp(RequestedResidual.Z, -FMath::Abs(Limit.Z), FMath::Abs(Limit.Z)));
	}
	InOutTorqueNm += AppliedTorque;
	LastAttitudeTorqueLocalNm = AppliedTorque;
	LastRateCommandLocalRad = RateCmd;
	// Audit line: "req" is what the controller asked for after the authority gate,
	// "cap" is the gate itself, "tilt" is what the hull actually achieved. A zero
	// cap with a non-zero error means the vessel cannot rotate at all, which no
	// amount of guidance tuning can fix.
	if (CVarActuatorTrace.GetValueOnGameThread() != 0)
	{
		ActuatorTraceAccumSec += DeltaSeconds;
		if (ActuatorTraceAccumSec >= 1.0)
		{
			ActuatorTraceAccumSec = 0.0;
			const double TiltDeg = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(
				static_cast<double>(GetPhysicsUpVector() | FVector::UpVector), -1.0, 1.0)));
			UE_LOG(LogTemp, Warning,
				TEXT("CosmActuatorTrace: %s strict=%d req=%.0f applied=%.0f cap=%.0f gimbal=%.0f rcs=%.0f wheel=%.0f inThrust=%.0f inGimbalDeg=%.2f inJets=%d inArm=%.2f inWheelCap=%.0f err=%.2f tilt=%.2f rate=%.3f inertia=%.0f thr=%.2f fuel=%.0f pow=%d"),
				*GetName(), bStrictActuators ? 1 : 0,
				RequestedTotal.GetAbsMax(), AppliedTorque.GetAbsMax(),
				Assisted.MaxTorqueNm.GetAbsMax(), Assisted.GimbalTorqueNm.GetAbsMax(),
				Assisted.RcsTorqueNm.GetAbsMax(), Assisted.WheelTorqueNm.GetAbsMax(),
				LastAppliedThrustN, FMath::RadiansToDegrees(CachedGimbalRangeRad), RcsJets.Num(),
				(StageThrustCenterLocalM - CenterOfMassLocalM).GetAbsMax(), CachedWheelMomentumNms,
				FMath::RadiansToDegrees(Error.GetAngle()), TiltDeg,
				FMath::RadiansToDegrees(RateCmd.Size()), InertiaDiagonalLocalKgM2.GetAbsMax(),
				Throttle, GetCurrentStageFuelKg(), HasElectricalPower() ? 1 : 0);
		}
	}
	if (bStrictActuators)
	{
		WheelMomentumNms = CosmActuators::IntegrateWheelMomentum(
			WheelMomentumNms, WheelTorque, CachedWheelMomentumNms, DeltaSeconds);
	}
}

void AVessel::InputToggleManual()
{
	if (bOnRails)
	{
		bManualControlOverride = true;
		LeaveRailsNow();
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(
				-1, 3.0f, FColor::Cyan,
				TEXT("MANUAL FLIGHT: throttle/attitude active (Z to return to rails)"));
		}
	}
	else
	{
		// Ask the normal mode logic to hand back to rails; if the vessel is too
		// low (or the elements cannot be built), remain in manual instead of
		// leaving "Z did nothing".
		double AltM = 0.0;
		double AtmTopM = 0.0;
		UWorld* World = GetWorld();
		UCosmOrbitSubsystem* Orbit = World
			? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
		if (Orbit)
		{
			const double Epoch = GetStateUniverseTimeSec();
			const FCosmBodyHandle Body = Orbit->FindSOIBodyAtTime(UniPosM, Epoch);
			FCosmBodyInfo Info;
			// A central star also supports analytic coasting after a finite burn.
			if (Orbit->GetBodyInfoAtTime(Body, Epoch, Info) && Info.GM > 0.0)
			{
				AltM = FVector::Dist(UniPosM, Info.UniPosM) - Info.SurfaceRadiusM;
				AtmTopM = Info.AtmosphereTopM;
			}
		}

		bManualControlOverride = false;
		UpdateModes(AltM, AtmTopM);
		if (!bOnRails)
		{
			bManualControlOverride = true;
			if (GEngine)
			{
				GEngine->AddOnScreenDebugMessage(
					-1, 3.0f, FColor::Orange,
					TEXT("MANUAL: too low for rails; climb above the atmosphere first"));
			}
			return;
		}

		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(
				-1, 3.0f, FColor::Cyan,
				TEXT("RAILS: analytic orbit / time warp available again"));
		}
	}
}

void AVessel::AddBodyRelativeVelocity(const FVector& DeltaRelMps)
{
	if (DeltaRelMps.IsNearlyZero())
	{
		return;
	}
	UniVelMps += DeltaRelMps;
	ManualBodyState.LinearVelocityMps += DeltaRelMps;
	if (bOnRails)
	{
		// Rebuild the conic so rails motion continues with the new velocity.
		if (!ForceRailsState(UniPosM, UniVelMps))
		{
			SetUniverseState(UniPosM, UniVelMps);
		}
	}
}

void AVessel::InputStage()
{
	if (IsDocked() || !CanOperateAfterDamage()) { return; }
	CosmPerf::AddCounter(GetVesselPerfMetrics().StageEventCount);
	UWorld* World = GetWorld();
	UCosmOriginSubsystem* Origin = World ? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	if (!VesselDefinition || !Origin)
	{
		return;
	}
	if (!Stats.StageFuelCapacityKg.IsValidIndex(CurrentStage + 1))
	{
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(
				-1, 2.0f, FColor::Orange, TEXT("STAGE: nothing left to jettison"));
		}
		return;
	}

	// Drain the old compound before reading the release pose or applying the
	// recoil. A deferred exit would copy its pre-separation velocity back over
	// the new hull's velocity on the following tick.
	if (bChaosSurfaceActive)
	{
		ExitChaosSurface();
	}

	// Small stages always separate as one intact child hull, even when the
	// player stacked them without an explicit decoupler. Beyond this many
	// parts the bounded debris-batch path stays in use (10k stress fixtures).
	constexpr int32 MaxIntactStageParts = 128;
	constexpr double SeparationCollisionGraceSec = 2.0;
	static int32 NextSeparationGroup = 1;

	FCosmDecouplerLink ActiveLink;
	const bool bHasDecouplerLink =
		CosmVesselAssembler::FindStageDecouplerLink(*VesselDefinition, CurrentStage, ActiveLink);
	bool bIntactRelease = bHasDecouplerLink;
	if (!bIntactRelease)
	{
		TArray<int32> StageParts;
		for (int32 Index = 0; Index < VesselDefinition->Parts.Num(); ++Index)
		{
			const FCosmVesselPartInstance& Instance = VesselDefinition->Parts[Index];
			if (Instance.Part && Instance.Stage == CurrentStage)
			{
				StageParts.Add(Index);
			}
		}
		if (!StageParts.IsEmpty() && StageParts.Num() <= MaxIntactStageParts)
		{
			ActiveLink = FCosmDecouplerLink();
			ActiveLink.DecouplerStage = CurrentStage;
			ActiveLink.ParentStage = CurrentStage + 1;
			ActiveLink.ChildPartIndices = MoveTemp(StageParts);
			ActiveLink.SeparationImpulseMps = FVector(0.0, 0.0, -1.5);
			bIntactRelease = true;
		}
	}

	AVessel* ReleasedChild = nullptr;
	UVesselDefinition* RetainedDefinition = nullptr;
	double NextStageFuelKg = StageFuelKg.IsValidIndex(CurrentStage + 1)
		? StageFuelKg[CurrentStage + 1] : 0.0;
	FVector SeparationImpulseLocal = FVector::ZeroVector;
	FVector DecouplerLocalM = FVector::ZeroVector;
	FVector ChildComLocalM = FVector::ZeroVector;
	if (bIntactRelease)
	{
		FTransform SpawnTransform = GetActorTransform();
		SpawnTransform.SetRotation(GetPhysicsAttitude());
		AVessel* Child = World->SpawnActorDeferred<AVessel>(
			AVessel::StaticClass(), SpawnTransform, this, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!Child)
		{
			return;
		}
		int32 ChildMinStage;
		UVesselDefinition* ChildDefinition = CosmVesselAssembler::BuildSubVesselDefinition(
			*VesselDefinition, ActiveLink.ChildPartIndices, Child, ChildMinStage);
		if (!ChildDefinition)
		{
			Child->Destroy();
			return;
		}
		Child->SetVesselDefinition(ChildDefinition);
		Child->bStrutsEnabled = bStrutsEnabled;
		Child->FinishSpawning(SpawnTransform);
		const FVector ImpulseMps = SpawnTransform.TransformVectorNoScale(ActiveLink.SeparationImpulseMps);
		Child->SoiBody = GetVelocityReferenceBody();
		Child->InitializeInUniverse(UniPosM, UniVelMps + ImpulseMps, LastStateUniverseTimeSec);
		Child->SetBodyAngularVelocityRadPerSec(BodyAngularVelocity);
		Child->ManualBodyState.AngularVelocityLocalRadPerSec = ManualBodyState.AngularVelocityLocalRadPerSec;
		// FinishSpawning assembles the child in a running world. Transfer just the
		// single released stage's remaining fuel without rebuilding all its meshes.
		if (Child->StageFuelKg.IsEmpty())
		{
			Child->BuildModularAssembly();
		}
		// A ring can leave same-stage hardware on the surviving side. Promote
		// that hardware on a private definition; just advancing CurrentStage
		// would silently discard its mass, modules, colliders and propellant.
		if (bHasDecouplerLink)
		{
			TBitArray<> Released(false, VesselDefinition->Parts.Num());
			for (const int32 Index : ActiveLink.ChildPartIndices) { Released[Index] = true; }
			for (int32 Index = 0; Index < VesselDefinition->Parts.Num(); ++Index)
			{
				const FCosmVesselPartInstance& Instance = VesselDefinition->Parts[Index];
				if (!Instance.Part || Instance.Stage != CurrentStage || Released[Index]) { continue; }
				if (!RetainedDefinition)
				{
					RetainedDefinition = NewObject<UVesselDefinition>(this);
					RetainedDefinition->Parts = VesselDefinition->Parts;
				}
				RetainedDefinition->Parts[Index].Stage = CurrentStage + 1;
			}
		}
		// All tanks on the departing stage shared its fill fraction. Preserve
		// the exact fuel amount on the common whole-stage path.
		const double ReleasedFuelKg = RetainedDefinition
			? GetStageFillFraction(CurrentStage) * Child->FuelCapacityKg : GetCurrentStageFuelKg();
		Child->StageFuelKg[0] = FMath::Clamp(ReleasedFuelKg, 0.0, Child->FuelCapacityKg);
		Child->FuelKg = Child->StageFuelKg[0];
		NextStageFuelKg += GetCurrentStageFuelKg() - Child->FuelKg;
		Child->UpdatePhysicsMass();
		Child->ElectricalBus.ChargeEC = Child->ElectricalBus.CapacityEC * ElectricalBus.FillFraction();
		Child->RestoreThermal(Thermal.Parts());
		Child->ThermalFailureDelaySec = ThermalFailureDelaySec;
		ChildComLocalM = Child->CenterOfMassLocalM;
		ReleasedChild = Child;
		SeparationImpulseLocal = ActiveLink.SeparationImpulseMps;
		DecouplerLocalM = bHasDecouplerLink
			? VesselDefinition->Parts[ActiveLink.DecouplerPartIndex].RelTransform.GetLocation() / 100.0
			: ChildComLocalM;
	}
	else
	{
		// Debris integrates in universe space. Convert the parent's body-relative
		// velocity once, in the frame and at the epoch of the release.
		const FCosmBodyHandle VelocityBody = GetVelocityReferenceBody();
		FVector BaseVelocityMps = UniVelMps;
		if (const UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>())
		{
			FCosmBodyInfo BodyInfo;
			if (Orbit->GetBodyInfoAtTime(VelocityBody, LastStateUniverseTimeSec, BodyInfo))
			{
				BaseVelocityMps += BodyInfo.UniVelMps;
			}
		}
		const int32 SeparationGroup = NextSeparationGroup++;
		TArray<ACosmDebris*> SpawnedDebris;
		for (int32 Index = 0; Index < PartMeshes.Num(); ++Index)
		{
			UStaticMeshComponent* Mesh = PartMeshes[Index].Get();
			if (!Mesh || !PartStages.IsValidIndex(Index) || PartStages[Index] != CurrentStage)
			{
				continue;
			}
			const FTransform PartTransform = Mesh->GetComponentTransform();
			const FVector PartUniM = Origin->ToUniverseM(PartTransform.GetLocation());
			const FVector PartVelMps = BaseVelocityMps + FVector(
				FMath::FRandRange(-0.35, 0.35), FMath::FRandRange(-0.35, 0.35),
				FMath::FRandRange(-0.35, 0.35));
			FActorSpawnParameters Params;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			ACosmDebris* Debris = World->SpawnActor<ACosmDebris>(
				ACosmDebris::StaticClass(), PartTransform, Params);
			if (!Debris)
			{
				for (ACosmDebris* Spawned : SpawnedDebris)
				{
					Spawned->Destroy();
				}
				return;
			}
			Debris->InitDebris(VelocityBody, PartTransform, PartUniM, PartVelMps,
				Mesh->GetStaticMesh(), Mesh->GetMaterial(0), PartTransform.GetScale3D(), 100.0,
				Cast<UInstancedStaticMeshComponent>(Mesh));
			if (PartMeshPartIndices.IsValidIndex(Index))
			{
				Debris->SetTemperatureK(Thermal.TemperatureK(PartMeshPartIndices[Index]));
			}
			Debris->SetSeparationGrace(SeparationCollisionGraceSec, this, SeparationGroup);
			SpawnedDebris.Add(Debris);
		}
	}

	// Only commit after every required spawn succeeded. No applied force or
	// gimbal deflection from the departed engines belongs to the next stage.
	WakeForRigidBodyCollision();
	ForceLedger.Reset();
	LastAppliedThrustN = 0.0;
	LastAppliedStepLoads = {};
	ThrustTorqueLocalNm = FVector::ZeroVector;
	EngineGimbalDeflectionRad = FVector::ZeroVector;
	LastAttitudeTorqueLocalNm = FVector::ZeroVector;
	LastRcsOutput = {};
	LastRcsStepFraction = 0.0;
	CurrentStage++;
	if (RetainedDefinition)
	{
		VesselDefinition = RetainedDefinition;
		// Mixed visual batches and module stage tags need a fresh assembly.
		BuildModularAssembly();
		StageFuelKg[CurrentStage] = FMath::Clamp(NextStageFuelKg, 0.0, GetCurrentStageFuelCapacityKg());
		FuelKg = GetTotalActiveFuelKg();
		UpdatePhysicsMass();
		UpdateCameraStructureCenter();
	}
	else
	{
		BuildModularAssembly(true);
	}
	LastActuatorAuthority = BuildActuatorAuthority();

	// Momentum-conserving separation: the authored impulse is the child's
	// relative velocity gain, so the parent receives the equal and opposite
	// momentum (and the matching angular impulse about its own centre of mass).
	if (ReleasedChild)
	{
		const FVector ParentArmM = DecouplerLocalM - CenterOfMassLocalM;
		const FVector ChildArmM = DecouplerLocalM - ChildComLocalM;
		// The surviving parent keeps its reference origin so guidance and
		// telemetry do not see a coordinate jump mid-flight; rigid-body rotation
		// already pivots about CenterOfMassLocalM and the camera targets it.
		// The newly spawned child owns no external trajectory reference, so
		// anchor its actor origin on its own wet centre.
		const bool bRecenterChild = !ReleasedChild->bOnRails && !ReleasedChild->bLandedSleep
			&& ReleasedChild->GetStats().PartCount > 0
			&& ReleasedChild->GetStats().PartCount <= MaxIntactStageParts;
		if (bRecenterChild)
		{
			ReleasedChild->RecenterReferenceOriginToCenterOfMass();
		}
		// A background booster has no controller to seed its first surface
		// sample. Share only the nearby terrain datum, never a launch clamp,
		// a contact manifold or the old stack's root-to-ground distance.
		if (bGroundContactValid && !bHasLaunchPadSupport && GroundContactBody == ManualBody
			&& GroundContactBody == ReleasedChild->ManualBody)
		{
			GroundContactOffsetM = GetGroundContactClearanceM();
			ReleasedChild->SetGroundContact(GroundContactBody, GroundContactRadiusM,
				ReleasedChild->GetGroundContactClearanceM());
		}
		ReleasedChild->LastActuatorAuthority = ReleasedChild->BuildActuatorAuthority();
		if (!SeparationImpulseLocal.IsNearlyZero())
		{
			const double ParentMassKg = GetWetMassKg();
			const double ChildMassKg = ReleasedChild->GetWetMassKg();
			if (ParentMassKg > 0.0 && ChildMassKg > 0.0)
			{
				const FVector ParentImpulseDeltaLocal =
					-SeparationImpulseLocal * (ChildMassKg / ParentMassKg);
				const FVector ImpulseMomentumLocal = SeparationImpulseLocal * ChildMassKg;
				const FVector ParentOmegaBefore = ManualBodyState.AngularVelocityLocalRadPerSec;
				ManualBodyState.AngularVelocityLocalRadPerSec += InverseInertiaTensorLocalKgM2.Multiply(
					FVector::CrossProduct(ParentArmM, -ImpulseMomentumLocal));
				const FVector ParentDeltaOmega =
					ManualBodyState.AngularVelocityLocalRadPerSec - ParentOmegaBefore;
				// The parent keeps its reference origin, so the angular impulse
				// must not leak into centre-of-mass velocity: v_com = v_ref + 蠅脳C.
				const FVector ParentRefDeltaLocal = ParentImpulseDeltaLocal
					- FVector::CrossProduct(ParentDeltaOmega, CenterOfMassLocalM);
				AddBodyRelativeVelocity(GetPhysicsAttitude().RotateVector(ParentRefDeltaLocal));
				ReleasedChild->ManualBodyState.AngularVelocityLocalRadPerSec +=
					ReleasedChild->GetInverseInertiaTensorLocalKgM2().Multiply(
						FVector::CrossProduct(ChildArmM, ImpulseMomentumLocal));
			}
		}
		SetSeparationCollisionGrace(ReleasedChild, SeparationCollisionGraceSec);
		ReleasedChild->SetSeparationCollisionGrace(this, SeparationCollisionGraceSec);
		// A stage released from a manual (real-physics) parent becomes a rigid
		// body in its own right: gravity, inertia and capsule collisions act on
		// it while it stays near the player. Without this its first Tick ran
		// UpdateModes as an unpiloted craft and collapsed it onto rails,
		// discarding the inherited spin and making it an analytic ghost.
		if (CVarDetachedRigidBody.GetValueOnGameThread() != 0 && !bOnRails)
		{
			ReleasedChild->ActivateDetachedRigidBody();
		}
	}

	StageFlashUntil = World->GetTimeSeconds() + 0.55;

	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(
			-1, 2.5f, FColor::Green,
			FString::Printf(TEXT("STAGE %d released  |  wet %.0f kg  TWR %.2f"),
				CurrentStage - 1, GetWetMassKg(), Stats.LaunchTWR));
	}
}

void AVessel::UpdateDebugHud(double AltM, const FCosmBodyInfo& Info)
{
	if (!GEngine || !IsPlayerControlled())
	{
		return;
	}

	const FString Mode = bOnRails ? TEXT("[RAILS]") : TEXT("[MANUAL]");
	const FVector VelDir = UniVelMps.GetSafeNormal();
	const FVector NoseDir = GetPhysicsUpVector();
	const double ProgradeAngleDeg = (VelDir.IsNearlyZero() || NoseDir.IsNearlyZero())
		? 0.0
		: FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(
			FVector::DotProduct(VelDir, NoseDir), -1.0, 1.0)));
	const bool bDockedStack = !DockedHulls.IsEmpty();
	const double StackThrustN = bDockedStack ? GetStackThrustN() : MaxThrustN;
	const double ActiveThrottle = bOnRails ? 0.0 : Throttle;
	const double ActiveThrustKN = StackThrustN * ActiveThrottle / 1000.0;
	const bool bSurfaceBody = Info.bHasSurface && Info.SurfaceRadiusM > 0.0;
	const double RangeKm = AltM / 1000.0;
	const FString RangeText = bSurfaceBody
		? FString::Printf(TEXT("alt: %.1f km"), RangeKm)
		: (RangeKm > 5.0e7
			? FString::Printf(TEXT("r: %.3f AU"), AltM / 1.495978707e11)
			: FString::Printf(TEXT("r: %.0f km"), RangeKm));
	const int32 BarCells = 10;
	const int32 FilledCells = FMath::Clamp(
		FMath::RoundToInt(Throttle * BarCells), 0, BarCells);
	FString ThrottleBar;
	ThrottleBar.Reserve(BarCells);
	for (int32 Index = 0; Index < BarCells; ++Index)
	{
		ThrottleBar.AppendChar(Index < FilledCells ? TEXT('#') : TEXT('-'));
	}
	const TCHAR* ThrottleTrend = ThrottleRate > 0.01
		? TEXT("+") : (ThrottleRate < -0.01 ? TEXT("-") : TEXT(" "));
	// Body-relative inertial speed includes the planet's rotation, which makes
	// landing control misleading. Show the orbital speed alongside the speed
	// over the co-rotating ground/surface.
	const double OrbitalSpeedMps = GetOrbitalSpeedMps();
	const double SurfaceSpeedMps = GetSurfaceSpeedMps();
	GEngine->AddOnScreenDebugMessage(
		2, 0.0f, FColor::Cyan,
		FString::Printf(
			TEXT("VESSEL %s  %s  orbital: %.1f m/s  surface: %.1f m/s  throttle [%s]%s%.0f%%  thrust: %.0f kN  nose->pro %.0f deg"),
			*Mode, *RangeText, OrbitalSpeedMps, SurfaceSpeedMps, *ThrottleBar, ThrottleTrend,
			Throttle * 100.0, ActiveThrustKN, ProgradeAngleDeg));

	GEngine->AddOnScreenDebugMessage(
		8, 0.0f, FColor(180, 195, 215),
		TEXT("[W/S] throttle  [X] cut  [A/D] tilt  [Up/Down] pitch  [Left/Right] yaw  [Hold LMB/RMB] look  [Z] manual/rails  [Space] stage  [T] SAS  [Shift+T] mode  [F6] chutes  [F9] fairing"));

	FString SasLine = FString::Printf(TEXT("SAS  %s%s"), *GetSasModeName(),
		SasMode == ECosmVesselSasMode::Off
			? TEXT("  [T to enable]") : TEXT(""));
	if (SasMode != ECosmVesselSasMode::Off && LastActuatorAuthority.MaxTorqueNm.GetAbsMax() > 0.0)
	{
		const FVector& Sat = LastActuatorAuthority.WheelSaturation01;
		SasLine += FString::Printf(
			TEXT("   AUTH %.0f/%.0f/%.0f Nm  (G %.0f  R %.0f  W %.0f)  RW sat %.0f%%"),
			LastActuatorAuthority.MaxTorqueNm.X,
			LastActuatorAuthority.MaxTorqueNm.Y,
			LastActuatorAuthority.MaxTorqueNm.Z,
			LastActuatorAuthority.GimbalTorqueNm.GetAbsMax(),
			LastActuatorAuthority.RcsTorqueNm.GetAbsMax(),
			LastActuatorAuthority.WheelTorqueNm.GetAbsMax(),
			100.0 * FMath::Max3(Sat.X, Sat.Y, Sat.Z));
	}
	GEngine->AddOnScreenDebugMessage(
		9, 0.0f,
		SasMode == ECosmVesselSasMode::Off
			? FColor(150, 160, 175) : FColor(110, 225, 255),
		SasLine);

	// Worst joint load against its bracket rating, so an overload shows up
	// before the hull breaks instead of only in the post-mortem line.
	if (VesselDefinition && AeroParts.Num() > 0 && StructureGraph.IsValid()
		&& StructureGraph.NumParts() <= 128 && StructureGraph.Joints.Num() > 0)
	{
		TArray<double> PartMassKg;
		GetPartMassKg(PartMassKg);
		CosmStructure::FCosmLoadState LoadState;
		const double MassKg = FMath::Max(GetWetMassKg(), 1.0);
		LoadState.LinearAccelLocalMps2 = FVector(0.0, 0.0, Throttle * StackThrustN / MassKg);
		LoadState.AngularVelocityLocalRad = ManualBodyState.AngularVelocityLocalRadPerSec;
		LoadState.AngularAccelLocalRadPerSec2 = FVector(
			LastAttitudeTorqueLocalNm.X / FMath::Max(InertiaDiagonalLocalKgM2.X, 1.0),
			LastAttitudeTorqueLocalNm.Y / FMath::Max(InertiaDiagonalLocalKgM2.Y, 1.0),
			LastAttitudeTorqueLocalNm.Z / FMath::Max(InertiaDiagonalLocalKgM2.Z, 1.0));
		double WorstRatio = 0.0;
		double WorstLoadN = 0.0;
		double WorstCapN = 0.0;
		FName WorstPart = NAME_None;
		int32 Active = 0;
		for (int32 Index = 0; Index < VesselDefinition->Parts.Num(); ++Index)
		{
			const FCosmVesselPartInstance& Mount = VesselDefinition->Parts[Index];
			if (!Mount.Part || Mount.Stage < CurrentStage) { continue; }
			if (!AeroParts.IsValidIndex(Active)) { break; }
			const FCosmAeroPart& Aero = AeroParts[Active++];
			const double CapacityN = FMath::Max(
				Aero.JointStrengthN * (bStrutsEnabled ? 2.6 : 1.0), 1.0);
			const CosmStructure::FCosmJointLoad Load = CosmStructure::ComputeJointLoad(
				StructureGraph, VesselDefinition->Parts, PartMassKg, Index, LoadState);
			const double AppliedN = FMath::Max(LastAero.LoadN, Load.EquivalentN);
			const double Ratio = AppliedN / CapacityN;
			if (Ratio > WorstRatio)
			{
				WorstRatio = Ratio;
				WorstLoadN = AppliedN;
				WorstCapN = CapacityN;
				WorstPart = Mount.Part->PartId;
			}
		}
		if (WorstPart != NAME_None)
		{
			GEngine->AddOnScreenDebugMessage(411, 0.0f,
				WorstRatio >= 0.8 ? FColor(255, 190, 90) : FColor(170, 200, 220),
				FString::Printf(TEXT("JOINTS  %.1f / %.1f kN  (%.0f%%)  weakest %s"),
					WorstLoadN / 1000.0, WorstCapN / 1000.0,
					100.0 * WorstRatio, *WorstPart.ToString()));
		}
	}

	const int32 TotalStages = FMath::Max(Stats.StageFuelCapacityKg.Num(), 1);
	if (ElectricalBus.IsInstalled() || bStructuralFailure)
	{
		const TCHAR* Hull = !CanOperateAfterDamage() ? TEXT("NO CONTROL") : (bStructuralFailure ? TEXT("DAMAGED") : TEXT("OK"));
		GEngine->AddOnScreenDebugMessage(410, 0.0f, HasElectricalPower() && !bStructuralFailure ? FColor::Cyan : FColor::Orange,
			FString::Printf(TEXT("HULL %s   EC %.2f / %.2f   Solar +%.3f   Load -%.3f EC/s   Docked %d"),
				Hull, GetChargeEC(), GetChargeCapacityEC(), ElectricalBus.GenerationECPerSec, ElectricalBus.DrawECPerSec, DockedHulls.Num()));
	}

	// Resource snapshot: one compact line for every active stage pool plus the
	// bus, so fuel, charge and canopy state are readable without opening panels.
	{
		TArray<FCosmResourceContainer> Containers;
		GetResourceContainers(Containers);
		FString ResourceLine;
		for (const FCosmResourceContainer& Container : Containers)
		{
			ResourceLine += FString::Printf(TEXT("%s %.0f/%.0f (%.0f%%)  "),
				Container.TypeId == CosmResources::EC() ? TEXT("EC") : TEXT("LFO"),
				Container.Amount, Container.Capacity, Container.GetFraction() * 100.0);
		}
		if (ParachuteAreaM2 > 0.0)
		{
			const TCHAR* Canopy = ChutePhase == CosmRecovery::ECosmChutePhase::Main ? TEXT(" MAIN")
				: (ChutePhase == CosmRecovery::ECosmChutePhase::Drogue ? TEXT(" DROGUE") : TEXT(""));
			ResourceLine += FString::Printf(TEXT("CHUTE %.0f m2%s  legs %d  shield area %.0f%%"),
				GetEffectiveParachuteAreaM2(), Canopy,
				ActiveLegCount, HeatShieldCoverage * 100.0);
		}
		if (bDockedStack)
		{
			for (const FDockedHull& Hull : DockedHulls)
			{
				const AVessel* Guest = Hull.Guest.Get();
				if (!Guest) { continue; }
				TArray<FCosmResourceContainer> GuestContainers;
				Guest->GetResourceContainers(GuestContainers);
				for (const FCosmResourceContainer& Container : GuestContainers)
				{
					ResourceLine += FString::Printf(TEXT("  [%s] %s %.0f/%.0f (%.0f%%)"),
						*Guest->GetName(),
						Container.TypeId == CosmResources::EC() ? TEXT("EC") : TEXT("LFO"),
						Container.Amount, Container.Capacity, Container.GetFraction() * 100.0);
				}
			}
		}
		if (!ResourceLine.IsEmpty())
		{
			GEngine->AddOnScreenDebugMessage(411, 0.0f,
				CosmResources::AreConsistent(Containers) ? FColor(150, 215, 185) : FColor::Red,
				FString::Printf(TEXT("RESOURCES  %s"), *ResourceLine.TrimEnd()));
		}
	}

	const double CurrentMassKg = GetWetMassKg();
	const double CurrentTWR = StackThrustN / (CurrentMassKg * 9.80665);
	FString FuelText;
	if (CosmCheats::bInfiniteFuel)
	{
		FuelText = TEXT("INF");
	}
	else if (bDockedStack)
	{
		double StackCurrentFuel = GetCurrentStageFuelKg();
		double StackCurrentCapacity = GetCurrentStageFuelCapacityKg();
		double StackTotalFuel = GetTotalActiveFuelKg();
		for (const FDockedHull& Hull : DockedHulls)
		{
			if (const AVessel* Guest = Hull.Guest.Get())
			{
				StackCurrentFuel += Guest->GetCurrentStageFuelKg();
				StackCurrentCapacity += Guest->GetCurrentStageFuelCapacityKg();
				StackTotalFuel += Guest->GetTotalActiveFuelKg();
			}
		}
		FuelText = FString::Printf(TEXT("stg %.0f/%.0f (tot %.0f) kg"),
			StackCurrentFuel, StackCurrentCapacity, StackTotalFuel);
	}
	else
	{
		FuelText = FString::Printf(TEXT("stg %.0f/%.0f (tot %.0f) kg"),
			GetCurrentStageFuelKg(), GetCurrentStageFuelCapacityKg(), FuelKg);
	}
	const double DisplayDeltaVMps = bDockedStack ? GetStackDeltaVMps() : Stats.DeltaVMps;
	GEngine->AddOnScreenDebugMessage(
		7, 0.0f, FColor(200, 220, 255),
		FString::Printf(
			TEXT("DESIGN  stage %d/%d  mass %.0f kg  fuel %s  thrust %.0f kN  TWR %.2f  dV %.0f m/s  COM (%.2f, %.2f, %.2f) m"),
			CurrentStage + 1, TotalStages,
			CurrentMassKg, *FuelText,
			StackThrustN / 1000.0, CurrentTWR, DisplayDeltaVMps,
			CenterOfMassLocalM.X, CenterOfMassLocalM.Y, CenterOfMassLocalM.Z));
	if (bDockedStack)
	{
		TArray<FCosmEngineGroupSummary> Groups = GetEngineGroupSummaries();
		FString GroupText;
		for (int32 Index = 0; Index < Groups.Num(); ++Index)
		{
			const TCHAR* Tag = Groups[Index].bHost ? TEXT("HOST") : TEXT("GUEST");
			GroupText += FString::Printf(TEXT("%s%s %.2f"), Index ? TEXT("  ") : TEXT(""), Tag, Groups[Index].Weight);
		}
		const FVector Axis = GetStackThrustAxisLocal();
		GEngine->AddOnScreenDebugMessage(405, 0.0f, FColor(160, 210, 255),
			FString::Printf(TEXT("STACK %d  ENG %s  %s  net %.0f kN  axis (%.2f, %.2f, %.2f)  FUEL %s  POWER %s"),
				DockedHulls.Num() + 1,
				EngineControlMode == ECosmEngineControlMode::Auto ? TEXT("AUTO") : TEXT("MANUAL"),
				*GroupText, StackThrustN / 1000.0, Axis.X, Axis.Y, Axis.Z,
				bAutoTransferFuel ? TEXT("AUTO") : TEXT("MANUAL"),
				bAutoTransferPower ? TEXT("AUTO") : TEXT("MANUAL")));
	}

	if (LastAero.DynamicPressurePa > 0.5)
	{
		GEngine->AddOnScreenDebugMessage(
			27, 0.0f, FColor(255, 190, 120),
			FString::Printf(
				TEXT("AERO  q=%.0f Pa  M=%.2f  drag=%.0f kN  lift=%.0f kN  load=%.0f/%.0f kN  CPz=%.1fm"),
				LastAero.DynamicPressurePa, LastAero.Mach,
				LastAero.DragN / 1000.0, LastAero.LiftN / 1000.0,
				LastAero.LoadN / 1000.0,
				LastAero.MinJointStrengthN / 1000.0,
				LastAero.CenterOfPressureLocalM.Z));
		if (HeatFluxWm2 > 1.0e4)
		{
			GEngine->AddOnScreenDebugMessage(
				28, 0.0f, FColor(255, 120, 70),
				FString::Printf(
					TEXT("HEAT  flux=%.2f MW/m2  hull=%.0f K"),
					HeatFluxWm2 / 1.0e6, HeatTempK));
		}
	}

	// Osculating orbit readout.
	FOrbitalElements Elements;
	FCosmBodyHandle Parent;
	if (GetOrbitElements(Elements, Parent) && Info.GM > 0.0)
	{
		const double RadiusOffsetM = bSurfaceBody ? Info.SurfaceRadiusM : 0.0;
		const double PeM = Elements.SemiMajorAxisM * (1.0 - Elements.Eccentricity) - RadiusOffsetM;
		const double ApM = Elements.SemiMajorAxisM * (1.0 + Elements.Eccentricity) - RadiusOffsetM;
		const double A3 = Elements.SemiMajorAxisM * Elements.SemiMajorAxisM * Elements.SemiMajorAxisM;
		const double PeriodS = 2.0 * UE_DOUBLE_PI * FMath::Sqrt(A3 / Info.GM);
		GEngine->AddOnScreenDebugMessage(
			6, 0.0f, FColor::Green,
			FString::Printf(TEXT("ORBIT  %s  Pe: %.0f km  Ap: %.0f km  e: %.3f  T: %.0f s"),
				*Info.Name.ToString(), PeM / 1000.0, ApM / 1000.0,
				Elements.Eccentricity, PeriodS));
	}
	else if (Info.GM > 0.0)
	{
		GEngine->AddOnScreenDebugMessage(6, 0.0f, FColor::Green,
			FString::Printf(TEXT("ORBIT  %s  escape/unbound"), *Info.Name.ToString()));
	}
}

void AVessel::PossessedBy(AController* NewController)
{
	Super::PossessedBy(NewController);

	// The launch observer starts with a near-nadir "orbit view"; when control
	// moves to the vessel, recover a normal trail pitch instead of keeping the
	// camera pointed at the planet.
	if (APlayerController* PC = Cast<APlayerController>(NewController))
	{
		const FRotator View = PC->GetControlRotation();
		if (View.Pitch < -60.0 || View.Pitch > 60.0)
		{
			PC->SetControlRotation(FRotator(-15.0, View.Yaw, 0.0));
		}
	}

	// Manual control drops rails so the throttle/attitude inputs are live.
	// Flight is integrated in double precision (no Chaos) and stays stable at
	// high orbit across world-origin rebases.
	bManualControlOverride = NewController != nullptr;
	// A piloted hull follows the normal piloted manual/rails contract (Z returns
	// it to rails); the detached-stage rule only applies while unpiloted.
	if (NewController) { DeactivateDetachedRigidBody(); }
	if (NewController && bOnRails)
	{
		// Signal probes have no main engine. Dropping them onto the manual
		// integrator added no control value and produced unstable/odd orbits
		// when a stress satellite was promoted. Keep engine-less probes on
		// their analytic rails; the camera, SAS and vessel menu remain live.
		if (Stats.MaxThrustN <= 0.0)
		{
			return;
		}
		LeaveRailsNow();
	}
}

void AVessel::SetRemoteControlActive(bool bActive)
{
	bRemoteControlActive = bActive;
	if (bActive)
	{
		// Keep the current manual/rails mode and, if already manual, keep the
		// integrator authoritative so a running engine is not cut.
		bManualControlOverride = true;
	}
}

void AVessel::AlignToLaunchPad(const FVector& SurfaceUp, const FVector& ForwardRef)
{
	FVector Up = SurfaceUp.GetSafeNormal();
	if (Up.IsNearlyZero())
	{
		return;
	}

	FVector Ref = ForwardRef - Up * FVector::DotProduct(ForwardRef, Up);
	if (Ref.IsNearlyZero())
	{
		const FVector Helper = FMath::Abs(Up.Z) > 0.9
			? FVector(1.0, 0.0, 0.0) : FVector(0.0, 0.0, 1.0);
		Ref = FVector::CrossProduct(Helper, Up).GetSafeNormal();
	}
	if (Ref.IsNearlyZero())
	{
		return;
	}

	// Rocket nose / thrust axis is local +Z.
	const FRotator Upright = FRotationMatrix::MakeFromZX(Up, Ref).Rotator();
	SetActorRotation(Upright);
	ManualBodyState.Attitude = GetActorQuat();
	PrevManualAttitude = ManualBodyState.Attitude;
	LastPublishedAttitude = ManualBodyState.Attitude;
	bManualAttitudeValid = true;
	if (SasMode == ECosmVesselSasMode::Stability)
	{
		SasHoldRotation = Upright;
	}
}

FQuat AVessel::MakeAircraftRunwayAttitude(const FVector& SurfaceUp, const FVector& Heading) const
{
	FVector Up = SurfaceUp.GetSafeNormal();
	if (Up.IsNearlyZero())
	{
		return GetActorQuat();
	}
	FVector H = Heading - Up * FVector::DotProduct(Heading, Up);
	if (H.SizeSquared() < 1.0e-8)
	{
		const FVector Helper = FMath::Abs(Up.Z) > 0.9
			? FVector(1.0, 0.0, 0.0) : FVector(0.0, 0.0, 1.0);
		H = FVector::CrossProduct(Helper, Up).GetSafeNormal();
	}
	if (H.IsNearlyZero())
	{
		return GetActorQuat();
	}
	H.Normalize();
	// Aircraft part axes: +Z nose along the runway heading, +X lift normal along
	// local up. The gear stance pitches the nose up about local +Y so all three
	// wheels sit on the same deck plane.
	const FQuat Level = FRotationMatrix::MakeFromXZ(Up, H).ToQuat();
	const FQuat Stance(FVector::RightVector, AircraftGearStancePitchRad);
	return (Level * Stance).GetNormalized();
}

double AVessel::GetAircraftGearSeatLiftM(const FQuat& Attitude, const FVector& SurfaceUp) const
{
	if (!bAircraftGear || !AreAircraftWheelsUsable() || AircraftGearPointsLocalM.IsEmpty())
	{
		return 0.0;
	}
	const FVector Up = SurfaceUp.GetSafeNormal();
	if (Up.IsNearlyZero())
	{
		return 0.0;
	}
	double Lowest = 0.0;
	for (const FVector& Tip : AircraftGearPointsLocalM)
	{
		Lowest = FMath::Min(Lowest, FVector::DotProduct(Attitude.RotateVector(Tip), Up));
	}
	return -Lowest;
}

void AVessel::AlignToRunway(const FVector& SurfaceUp, const FVector& Heading)
{
	const FVector Up = SurfaceUp.GetSafeNormal();
	if (Up.IsNearlyZero())
	{
		return;
	}
	const FQuat Attitude = MakeAircraftRunwayAttitude(Up, Heading);
	SetActorRotation(Attitude);
	ManualBodyState.Attitude = Attitude;
	PrevManualAttitude = Attitude;
	LastPublishedAttitude = Attitude;
	bManualAttitudeValid = true;
	if (SasMode == ECosmVesselSasMode::Stability)
	{
		SasHoldRotation = Attitude.Rotator();
	}
	bAircraftGearOnGround = bAircraftGear && AreAircraftWheelsUsable();
}

void AVessel::RebuildAircraftGearVisuals()
{
	for (UStaticMeshComponent* Comp : AircraftGearVisuals)
	{
		if (Comp) { Comp->DestroyComponent(); }
	}
	AircraftGearVisuals.Reset();
	bAircraftGearVisualsShown = true;
	// The F/A-18D draws its own articulated struts, oleos, wheels and doors.
	if (bArticulatedAircraft) { return; }
	if (!bAircraftGear || !BodyMesh || AircraftGearPointsLocalM.IsEmpty() || !GetWorld())
	{
		return;
	}
	UStaticMesh* Cylinder = LoadObject<UStaticMesh>(
		nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	UMaterialInterface* BaseMat = LoadObject<UMaterialInterface>(
		nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	if (!Cylinder)
	{
		return;
	}
	auto MakeMaterial = [this, BaseMat](const FLinearColor& Color) -> UMaterialInterface*
	{
		if (!BaseMat) { return nullptr; }
		UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(BaseMat, this);
		if (Mid) { Mid->SetVectorParameterValue(TEXT("Color"), Color); }
		return Mid;
	};
	UMaterialInterface* StrutMat = MakeMaterial(FLinearColor(0.14f, 0.15f, 0.16f, 1.0f));
	UMaterialInterface* WheelMat = MakeMaterial(FLinearColor(0.012f, 0.012f, 0.014f, 1.0f));
	const double WheelR = FMath::Clamp(AircraftGearWheelRadiusM, 0.05, 1.5);
	auto AddComp = [this](UStaticMesh* Mesh, UMaterialInterface* Mat, const FVector& LocM,
		const FQuat& Rot, const FVector& ScaleM, bool bShadow)
	{
		UStaticMeshComponent* Comp = NewObject<UStaticMeshComponent>(this);
		if (!Comp) { return; }
		Comp->SetMobility(EComponentMobility::Movable);
		Comp->SetStaticMesh(Mesh);
		Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Comp->SetGenerateOverlapEvents(false);
		Comp->SetCanEverAffectNavigation(false);
		Comp->SetCastShadow(bShadow);
		if (Mat) { Comp->SetMaterial(0, Mat); }
		Comp->SetupAttachment(BodyMesh);
		Comp->SetRelativeLocation(LocM * 100.0);
		Comp->SetRelativeRotation(Rot);
		Comp->SetRelativeScale3D(ScaleM);
		Comp->RegisterComponent();
		Comp->SetVisibility(false, false);
		AircraftGearVisuals.Add(Comp);
	};
	for (int32 Index = 0; Index < AircraftGearPointsLocalM.Num(); ++Index)
	{
		const FVector Tip = AircraftGearPointsLocalM[Index];
		const FVector PartUp = AircraftGearUpLocalM.IsValidIndex(Index)
			? AircraftGearUpLocalM[Index].GetSafeNormal() : FVector::ForwardVector;
		const FVector PartAxle = AircraftGearAxleLocalM.IsValidIndex(Index)
			? AircraftGearAxleLocalM[Index].GetSafeNormal() : FVector::RightVector;
		const double StrutLen = AircraftGearStrutLengthM.IsValidIndex(Index)
			? AircraftGearStrutLengthM[Index] : 0.6;
		const FVector WheelCenter = Tip + PartUp * WheelR;
		const FVector StrutTop = WheelCenter + PartUp * StrutLen;
		AddComp(Cylinder, StrutMat, 0.5 * (WheelCenter + StrutTop),
			FRotationMatrix::MakeFromZ(PartUp).ToQuat(),
			FVector(0.10, 0.10, StrutLen), true);
		AddComp(Cylinder, WheelMat, WheelCenter,
			FRotationMatrix::MakeFromZ(PartAxle).ToQuat(),
			FVector(2.0 * WheelR, 2.0 * WheelR, 0.18), true);
	}
	UpdateAircraftGearVisuals();
}

void AVessel::UpdateAircraftGearVisuals()
{
	if (AircraftGearVisuals.IsEmpty())
	{
		return;
	}
	const double AltAglM = bGroundContactValid
		? ManualBodyState.PositionM.Size() - GroundContactRadiusM : 1.0e9;
	const bool bShow = bAircraftGear && !bFirstPersonCamera && !bOnRails
		&& (bAircraftGearOnGround || (bGroundContactValid && AltAglM < 35.0));
	for (UStaticMeshComponent* Comp : AircraftGearVisuals)
	{
		if (Comp && Comp->IsVisible() != bShow) { Comp->SetVisibility(bShow, false); }
	}
}

void AVessel::UnPossessed()
{
	// First-person hiding belongs to the pilot's view, including spectators
	// who switch to EVA or another vessel while the camera is zoomed in.
	SetFirstPersonCamera(false);
	// Map control and world guidance both keep a vessel in manual integration
	// across a possession change, including during a powered burn.
	if (!bRemoteControlActive && AutomationCommand.GuidanceDirection.IsNearlyZero())
	{
		bManualControlOverride = false;
	}
	Super::UnPossessed();
}

void AVessel::LeaveRailsNow()
{
	bAutoWarpRails = false;
	if (!bOnRails)
	{
		ClearWarpBoundaryEvent();
		return;
	}

	// Bring the analytic state to the current universe time before handing it
	// to the manual integrator. Otherwise the first manual frame starts from
	// the previous tick's rail state while the rest of the universe (and any
	// child vessel) is already one frame ahead, producing a visible snap.
	AdvanceRails();
	ClearWarpBoundaryEvent();
	bOnRails = false;

	UWorld* World = GetWorld();
	SetActorEnableCollision(false);
	SyncManualFrameFromUniverse();

	if (World)
	{
		if (UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>())
		{
			SetActorLocation(Origin->ToWorldCm(UniPosM));
		}
	}

	if (BodyMesh)
	{
		// Manual flight is integrated in universe space; no Chaos body.
		BodyMesh->SetSimulatePhysics(false);
		BodyMesh->SetAllPhysicsLinearVelocity(FVector::ZeroVector);
		BodyMesh->SetPhysicsAngularVelocityInDegrees(FVector::ZeroVector);
	}
	if (World)
	{
		if (UCosmosEventBusSubsystem* Bus = World->GetSubsystem<UCosmosEventBusSubsystem>())
		{
			FCosmosEvent Event;
			Event.EventName = ECosmEventChannels::VesselModeChanged;
			Event.LocationUniM = UniPosM;
			Event.IntValue = 0;
			Bus->Publish(ECosmEventChannels::VesselModeChanged, Event);
		}
	}
}

bool AVessel::CircularizeOrbit(FString& OutMessage)
{
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmTimeSubsystem* Time = World ? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	UCosmOriginSubsystem* Origin = World ? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	if (!Orbit || !Time)
	{
		OutMessage = TEXT("Orbit subsystem unavailable");
		return false;
	}

	SoiBody = Orbit->FindSOIBody(UniPosM);
	FCosmBodyInfo Info;
	if (!Orbit->GetBodyInfo(SoiBody, Info) || Info.GM <= 0.0)
	{
		OutMessage = TEXT("No gravitating body in this SOI");
		return false;
	}

	const FVector RelPosM = UniPosM - Info.UniPosM;
	const double RadiusM = RelPosM.Size();
	if (RadiusM < Info.SurfaceRadiusM + 1000.0)
	{
		OutMessage = TEXT("Too low to circularize");
		return false;
	}

	FVector Normal = FVector::CrossProduct(RelPosM, UniVelMps);
	if (Normal.IsNearlyZero(1.0))
	{
		Normal = FVector::CrossProduct(RelPosM, FVector(0.0, 0.0, 1.0));
	}
	if (Normal.IsNearlyZero(1.0))
	{
		Normal = FVector::CrossProduct(RelPosM, FVector(1.0, 0.0, 0.0));
	}
	Normal = Normal.GetSafeNormal();

	const FVector Radial = RelPosM / RadiusM;
	FVector Prograde = FVector::CrossProduct(Normal, Radial).GetSafeNormal();
	if (FVector::DotProduct(Prograde, UniVelMps) < 0.0)
	{
		Prograde = -Prograde;
	}

	const double CircularSpeed = FMath::Sqrt(Info.GM / RadiusM);
	const FVector NewVelMps = Prograde * CircularSpeed;
	const double DeltaVMps = (NewVelMps - UniVelMps).Size();
	UniVelMps = NewVelMps;

	if (bOnRails)
	{
		FOrbitalElements Elements;
		if (!CosmKepler::StateToElements(
			RelPosM, NewVelMps, Info.GM, Time->GetUniverseTime(), Elements))
		{
			OutMessage = TEXT("Circularization produced an unbound/radial orbit");
			return false;
		}
		RailsElements = Elements;
		RailsParent = SoiBody;
	}
	else
	{
		SyncManualFrameFromUniverse();
		if (Origin)
		{
			SetActorLocation(Origin->ToWorldCm(UniPosM));
		}
	}

	OutMessage = FString::Printf(
		TEXT("Circularized at %.0f km: v %.0f m/s, dv %.0f m/s"),
		(RadiusM - Info.SurfaceRadiusM) / 1000.0,
		CircularSpeed, DeltaVMps);
	return true;
}

bool AVessel::SetCircularOrbit(double AltitudeM, FString& OutMessage)
{
	COSM_ARCH_SCOPE_CAT(TEXT("SetCircularOrbit"), TEXT("Vessel"));
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmTimeSubsystem* Time = World ? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	UCosmOriginSubsystem* Origin = World ? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	if (!Orbit || !Time)
	{
		OutMessage = TEXT("Orbit subsystem unavailable");
		return false;
	}

	SoiBody = Orbit->FindSOIBody(UniPosM);
	FCosmBodyInfo Info;
	if (!Orbit->GetBodyInfo(SoiBody, Info) || Info.GM <= 0.0 || !Info.bHasSurface)
	{
		OutMessage = TEXT("No surface body in this SOI");
		return false;
	}

	const FVector RelPosM = UniPosM - Info.UniPosM;
	FVector Dir = RelPosM.GetSafeNormal();
	if (Dir.IsNearlyZero())
	{
		Dir = FVector(0.0, 0.0, 1.0);
	}

	FVector Normal = FVector::CrossProduct(RelPosM, UniVelMps);
	if (Normal.IsNearlyZero(1.0))
	{
		Normal = FVector::CrossProduct(Dir, FVector(0.0, 0.0, 1.0));
	}
	if (Normal.IsNearlyZero(1.0))
	{
		Normal = FVector::CrossProduct(Dir, FVector(1.0, 0.0, 0.0));
	}
	Normal = Normal.GetSafeNormal();

	const double TargetRadiusM = Info.SurfaceRadiusM
		+ FMath::Max(AltitudeM, 1000.0);
	const FVector NewRelPosM = Dir * TargetRadiusM;
	FVector Prograde = FVector::CrossProduct(Normal, Dir).GetSafeNormal();
	const double CircularSpeed = FMath::Sqrt(Info.GM / TargetRadiusM);
	const FVector NewVelMps = Prograde * CircularSpeed;

	ClearGroundContact();
	UniPosM = Info.UniPosM + NewRelPosM;
	UniVelMps = NewVelMps;
	bLandedSleep = false;
	bAutoWarpRails = false;

	if (Origin)
	{
		SetActorLocation(Origin->ToWorldCm(UniPosM));
	}

	if (bOnRails)
	{
		FOrbitalElements Elements;
		if (!CosmKepler::StateToElements(
			NewRelPosM, NewVelMps, Info.GM, Time->GetUniverseTime(), Elements))
		{
			OutMessage = TEXT("Failed to build the target orbit");
			return false;
		}
		RailsElements = Elements;
		RailsParent = SoiBody;
	}
	else
	{
		SyncManualFrameFromUniverse();
	}

	OutMessage = FString::Printf(
		TEXT("Circular orbit set at %.0f km: v %.0f m/s, T %.0f s"),
		TargetRadiusM / 1000.0 - Info.SurfaceRadiusM / 1000.0,
		CircularSpeed,
		2.0 * UE_DOUBLE_PI * FMath::Sqrt(
			TargetRadiusM * TargetRadiusM * TargetRadiusM / Info.GM));
	return true;
}

bool AVessel::ForceRailsState(const FVector& InUniPosM, const FVector& InUniVelMps)
{
	COSM_ARCH_SCOPE_CAT(TEXT("ForceRailsState"), TEXT("Vessel"));
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmTimeSubsystem* Time = World ? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	UCosmOriginSubsystem* Origin = World ? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	if (!Orbit || !Time)
	{
		return false;
	}

	const FCosmBodyHandle Body = Orbit->FindSOIBody(InUniPosM);
	FCosmBodyInfo Info;
	if (!Orbit->GetBodyInfo(Body, Info) || Info.GM <= 0.0)
	{
		return false;
	}
	FOrbitalElements Elements;
	if (!CosmKepler::StateToElements(
		InUniPosM - Info.UniPosM, InUniVelMps, Info.GM,
		Time->GetUniverseTime(), Elements))
	{
		return false;
	}

	SoiBody = Body;
	RailsParent = Body;
	RailsElements = Elements;
	bOnRails = true;
	bAutoWarpRails = false;
	DeactivateDetachedRigidBody();
	// A transfer/orbit change must not leave a stale landing spring behind.
	// Otherwise UpdateModes can pop back to manual and the model dives to the
	// old pad while the analytic orbit is already valid.
	bLandedSleep = false;
	ClearGroundContact();
	bManualControlOverride = false;
	Throttle = 0.0;
	ThrottleRate = 0.0;
	VirtualThrottleAxis = 0.0f;
	UniPosM = InUniPosM;
	UniVelMps = InUniVelMps;
	LastStateUniverseTimeSec = Time->GetUniverseTime();
	bManualAttitudeValid = false;
	ResetManualClockAndInterpolation();

	if (BodyMesh)
	{
		BodyMesh->SetSimulatePhysics(false);
	}
	SetActorEnableCollision(false);
	if (Origin)
	{
		SetActorLocation(Origin->ToWorldCm(UniPosM));
	}
	UpdateWarpBoundaryEvent();
	return true;
}

bool AVessel::ForceRailsStateAround(
	const FCosmBodyHandle& BodyHandle,
	const FVector& InUniPosM,
	const FVector& InRelVelMps)
{
	COSM_ARCH_SCOPE_CAT(TEXT("ForceRailsStateAround"), TEXT("Vessel"));
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmTimeSubsystem* Time = World ? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	UCosmOriginSubsystem* Origin = World ? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	if (!Orbit || !Time || !BodyHandle.IsValid())
	{
		return false;
	}

	FCosmBodyInfo Info;
	if (!Orbit->GetBodyInfo(BodyHandle, Info) || Info.GM <= 0.0)
	{
		return false;
	}
	FOrbitalElements Elements;
	if (!CosmKepler::StateToElements(
		InUniPosM - Info.UniPosM, InRelVelMps, Info.GM,
		Time->GetUniverseTime(), Elements))
	{
		return false;
	}

	ClearGroundContact();
	SoiBody = BodyHandle;
	ManualBody = BodyHandle;
	RailsParent = BodyHandle;
	RailsElements = Elements;
	ManualBodyState.PositionM = InUniPosM - Info.UniPosM;
	ManualBodyState.LinearVelocityMps = InRelVelMps;
	bOnRails = true;
	DeactivateDetachedRigidBody();
	bLandedSleep = false;
	Throttle = 0.0;
	ThrottleRate = 0.0;
	VirtualThrottleAxis = 0.0f;
	UniPosM = InUniPosM;
	UniVelMps = InRelVelMps;
	LastStateUniverseTimeSec = Time->GetUniverseTime();
	bManualAttitudeValid = false;
	ResetManualClockAndInterpolation();

	if (BodyMesh)
	{
		BodyMesh->SetSimulatePhysics(false);
	}
	SetActorEnableCollision(false);
	if (Origin)
	{
		SetActorLocation(Origin->ToWorldCm(UniPosM));
	}
	UpdateWarpBoundaryEvent();
	return true;
}

void AVessel::SnapToWorldPosition(const FVector& WorldCm)
{
	UWorld* World = GetWorld();
	UCosmOriginSubsystem* Origin = World ? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	SetUniverseState(
		Origin ? Origin->ToUniverseM(WorldCm) : UniPosM,
		FVector::ZeroVector);
}

double AVessel::GetOrbitalSpeedMps() const
{
	FVector RelPosM, RelVelMps;
	return GetBodyRelativeState(GetVelocityReferenceBody(), RelPosM, RelVelMps)
		? RelVelMps.Size() : UniVelMps.Size();
}

double AVessel::GetSurfaceSpeedMps() const
{
	FVector RelPosM, RelVelMps;
	if (GetBodyRelativeState(GetVelocityReferenceBody(), RelPosM, RelVelMps))
	{
		const FVector GroundVelMps = RelVelMps - FVector::CrossProduct(BodyAngularVelocity, RelPosM);
		return GroundVelMps.Size();
	}
	return UniVelMps.Size();
}

bool AVessel::GetBodyRelativeState(
	const FCosmBodyHandle& Body,
	FVector& OutRelPosM,
	FVector& OutRelVelMps) const
{
	// In manual flight the integrator's state is already body-relative and is
	// the authority. Computing UniPosM - body center here would mix a position
	// from the previous tick with a body center from this tick; at orbital
	// speeds that error is hundreds of metres and makes landing snap sideways.
	if (!bOnRails && ManualBody == Body)
	{
		OutRelPosM = ManualBodyState.PositionM;
		OutRelVelMps = ManualBodyState.LinearVelocityMps;
		return true;
	}

	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	FCosmBodyInfo Info;
	if (!Orbit || !Orbit->GetBodyInfoAtTime(Body, LastStateUniverseTimeSec, Info))
	{
		return false;
	}
	OutRelPosM = UniPosM - Info.UniPosM;

	// UniVelMps is stored relative to the vessel's current conic body, which
	// is not necessarily the requested Body. Mixing frames here produced a
	// target-relative velocity that still contained the moon/planet orbital
	// speed. Convert through absolute velocity when the frames differ.
	const FCosmBodyHandle VelBody = bOnRails
		? RailsParent
		: (ManualBody.IsValid() ? ManualBody : SoiBody);
	OutRelVelMps = UniVelMps;
	if (VelBody.IsValid() && VelBody != Body)
	{
		FCosmBodyInfo VelInfo;
		if (Orbit->GetBodyInfoAtTime(VelBody, LastStateUniverseTimeSec, VelInfo))
		{
			OutRelVelMps = (VelInfo.UniVelMps + UniVelMps) - Info.UniVelMps;
		}
	}
	return true;
}

void AVessel::SetBodyRelativeState(
	const FCosmBodyHandle& Body,
	const FVector& RelPosM,
	const FVector& RelVelMps)
{
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmOriginSubsystem* Origin = World
		? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	const UCosmTimeSubsystem* Time = World ? World->GetSubsystem<UCosmTimeSubsystem>() : nullptr;
	const double EpochSec = Time ? Time->GetUniverseTime() : LastStateUniverseTimeSec;
	FCosmBodyInfo Info;
	if (!Orbit || !Origin || !Orbit->GetBodyInfoAtTime(Body, EpochSec, Info))
	{
		SetUniverseState(RelPosM, RelVelMps);
		return;
	}

	// Leave the transient Chaos compound before overwriting the authoritative
	// manual state; exiting afterwards would sync the old body back over it.
	ClearGroundContact();
	ManualBody = Body;
	SoiBody = Body;
	ManualBodyState.PositionM = RelPosM;
	ManualBodyState.LinearVelocityMps = RelVelMps;
	UniVelMps = RelVelMps;
	UniPosM = Info.UniPosM + RelPosM;
	LastStateUniverseTimeSec = EpochSec;
	// This is the authoritative manual/landing state. Leaving the old rails
	// flag set let AdvanceRails overwrite the pad position every frame, which
	// showed up as the model sliding/dropping while the analytic orbit stayed
	// valid.
	bOnRails = false;
	bAutoWarpRails = false;
	ClearWarpBoundaryEvent();
	bLandedSleep = false;
	// Adopt an external actor rotation (placement/tests) or keep the solver
	// attitude; a fresh spawn without a valid attitude takes the actor's.
	AdoptExternalActorAttitude();
	ResetManualClockAndInterpolation();
	SetActorLocation(Origin->ToWorldCm(UniPosM));
	SetActorRotation(ManualBodyState.Attitude);
	LastPublishedAttitude = GetActorQuat();
}

void AVessel::SetUniverseState(const FVector& NewUniPosM, const FVector& NewVelMps)
{
	COSM_ARCH_SCOPE_CAT(TEXT("SetUniverseState"), TEXT("Vessel"));
	// Teleports, launches and debug drops must wake the integrator; the
	// controller re-enables sleep only after a real touchdown.
	bLandedSleep = false;
	bAutoWarpRails = false;
	ClearGroundContact();
	if (bOnRails)
	{
		LeaveRailsNow();
	}

	UniPosM = NewUniPosM;
	UniVelMps = NewVelMps;
	if (UWorld* World = GetWorld())
	{
		if (UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>())
		{
			LastStateUniverseTimeSec = Time->GetUniverseTime();
		}
	}
	SyncManualFrameFromUniverse();

	if (UWorld* World = GetWorld())
	{
		if (UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>())
		{
			SetActorLocation(Origin->ToWorldCm(UniPosM));
		}
	}
}

bool AVessel::DropAtAltitude(double AltitudeM, FString& OutMessage)
{
	UWorld* World = GetWorld();
	UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	UCosmOriginSubsystem* Origin = World ? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	if (!Orbit || !Origin)
	{
		OutMessage = TEXT("Orbit subsystems unavailable");
		return false;
	}

	SoiBody = Orbit->FindSOIBody(UniPosM);
	FCosmBodyInfo Info;
	if (!Orbit->GetBodyInfo(SoiBody, Info) || !Info.bHasSurface)
	{
		OutMessage = TEXT("No surface body in this SOI");
		return false;
	}

	const FVector RelPosM = UniPosM - Info.UniPosM;
	FVector Dir = RelPosM.GetSafeNormal();
	if (Dir.IsNearlyZero())
	{
		Dir = FVector(0.0, 0.0, 1.0);
	}
	const double TargetRadiusM = Info.SurfaceRadiusM + FMath::Max(AltitudeM, 500.0);

	if (bOnRails)
	{
		LeaveRailsNow();
	}

	UniPosM = Info.UniPosM + Dir * TargetRadiusM;
	UniVelMps = -Dir * 200.0;
	SyncManualFrameFromUniverse();
	SetActorLocation(Origin->ToWorldCm(UniPosM));

	OutMessage = FString::Printf(
		TEXT("Drop test at %.1f km above %s (200 m/s descent)"),
		AltitudeM / 1000.0, *Info.Name.ToString());
	return true;
}

bool AVessel::GetOrbitElements(FOrbitalElements& OutElements, FCosmBodyHandle& OutParent) const
{
	if (DockHost.IsValid()) { return DockHost->GetOrbitElements(OutElements, OutParent); }
	OutParent = bOnRails ? RailsParent : ManualBody;
	if (bOnRails)
	{
		OutElements = RailsElements;
		return true;
	}

	const UWorld* World = GetWorld();
	const UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!Orbit || !OutParent.IsValid())
	{
		return false;
	}

	FCosmBodyInfo Info;
	if (!Orbit->GetBodyInfoAtTime(OutParent, LastStateUniverseTimeSec, Info) || Info.GM <= 0.0)
	{
		return false;
	}
	return CosmKepler::StateToElements(
		ManualBodyState.PositionM, ManualBodyState.LinearVelocityMps, Info.GM, LastStateUniverseTimeSec, OutElements);
}
