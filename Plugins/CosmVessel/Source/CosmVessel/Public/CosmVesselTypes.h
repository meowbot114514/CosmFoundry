#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "CosmVesselTypes.generated.h"

class UMaterialInterface;
class UStaticMesh;

/**
 * Data-driven part system. Parts are assets; vessels are recipes of parts.
 * The v1 demo vessel is a single hardcoded body (AVessel); the assembly
 * machinery that consumes these definitions is the P2 milestone (editor +
 * staging). Types live here from day one so content can start early.
 */

UENUM(BlueprintType)
enum class EPartCategory : uint8
{
	Structure,
	Engine,
	FuelTank,
	Command,
	Utility,
	Science,
	Wing
};

/** Placeholder visual shape used by the runtime assembler. */
UENUM(BlueprintType)
enum class ECosmPartShape : uint8
{
	Cylinder,
	Cone,
	Cube,
	Sphere,
	Wing,
	/** Single-piece aircraft: one integrated airframe with its own aero model (see FCosmPartAircraftSpec). */
	Aircraft
};

/** Collision proxy primitive owned by the physics configuration. */
UENUM(BlueprintType)
enum class ECosmCollisionProxy : uint8
{
	Box,
	Sphere,
	Capsule,
	None,
	Frustum
};

/**
 * Role in the in-game configurable payload fairing kit.
 *
 * The legacy catalog parts `fairing_s/m/xl` are InterfaceRing anchors: they
 * trigger release, hold the petal-count config and stay on the craft. Barrel
 * and Nose parts stack above the ring along +Z and inherit its petal count.
 */
UENUM(BlueprintType)
enum class ECosmFairingPartRole : uint8
{
	None,
	InterfaceRing,
	Barrel,
	Nose
};

/** One node of a custom vertical fairing profile (metres above the ring bottom). */
USTRUCT(BlueprintType)
struct FCosmFairingProfileRing
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fairing")
	double HeightM = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fairing")
	double RadiusM = 0.0;
};

/** Per-instance fairing configuration (saved with crafts and vessels). */
USTRUCT(BlueprintType)
struct FCosmFairingConfig
{
	GENERATED_BODY()

	/** 0 = missing in an older archive; 1 = explicit designer configuration. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fairing")
	int32 Version = 0;

	/** Number of petals around the height (Z) axis. Supported: 2, 3, 4 and 6. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fairing")
	int32 Petals = 2;

	/**
	 * Legacy ring only: render the implicit pre-designer shroud (one barrel
	 * and one nose cone) above the ring, as old crafts expect.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fairing")
	bool bLegacyShroud = false;

	/**
	 * Custom vertical fairing profile built in the VAB profile editor: rings
	 * ordered by ascending HeightM (metres above the ring bottom), each with a
	 * radius. When two or more rings are present the ring renders this lofted
	 * shell instead of the stacked barrel/nose sections; bProfileClosed marks a
	 * completed shell closed on the axis. Empty = stacked kit / legacy shroud.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fairing")
	TArray<FCosmFairingProfileRing> Profile;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fairing")
	bool bProfileClosed = false;

	/** Node currently selected by the profile editor cursor. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fairing")
	int32 ProfileCursor = -1;
};

/** Per-instance editable part options (landing leg angle, engine closure shroud). */
USTRUCT(BlueprintType)
struct FCosmPartCustomization
{
	GENERATED_BODY()

	/** Landing leg deploy angle from the part -Z axis in degrees. < 0 = default straight leg. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Customization")
	double LegDeployAngleDeg = -1.0;

	/** Engine closure shroud (boattail collar) enabled between this engine and the part above. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Customization")
	bool bClosureShroud = false;

	/** Closure shroud length in metres; 0 = automatic from the engine size. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Customization")
	double ClosureShroudLengthM = 0.0;
};

/**
 * Local foot point (metres, part frame, about the part centre) of a landing leg
 * swung by the customization angle around its top pivot (+Z half-height).  With
 * angle 0 (or < 0) this is the classic (0, 0, -(HalfZ + LegLength)) foot.
 */
inline double CosmLegDeployAngleDeg(const FCosmPartCustomization& Custom)
{
	return Custom.LegDeployAngleDeg > 0.0 ? FMath::Clamp(Custom.LegDeployAngleDeg, 0.0, 75.0) : 0.0;
}

inline FQuat CosmLegDeploySwingQuat(const FCosmPartCustomization& Custom)
{
	return FQuat(FVector(0.0, 1.0, 0.0), FMath::DegreesToRadians(CosmLegDeployAngleDeg(Custom)));
}

inline FVector CosmDeployedLegFootLocalM(const FCosmPartCustomization& Custom, double HalfZM, double LegLengthM)
{
	const FVector Pivot(0.0, 0.0, FMath::Max(HalfZM, 0.0));
	const FVector FootDown(0.0, 0.0, -FMath::Max(HalfZM, 0.0) - FMath::Max(LegLengthM, 0.0));
	return Pivot + CosmLegDeploySwingQuat(Custom).RotateVector(FootDown - Pivot);
}

/**
 * Centre (part frame, metres) of the landing-leg collision box rotated around
 * its top pivot and extended down by half the stroke.  With angle 0 this is
 * the historical (0, 0, -stroke/2) shift used by the Chaos compound.
 */
inline FVector CosmDeployedLegBoxCenterLocalM(const FCosmPartCustomization& Custom, double HalfZM, double StrokeM)
{
	const double H = FMath::Max(HalfZM, 0.0);
	const FVector Pivot(0.0, 0.0, H);
	return Pivot + CosmLegDeploySwingQuat(Custom).RotateVector(FVector(0.0, 0.0, -(H + StrokeM * 0.5)));
}

/**
 * Visual-only part configuration: mesh, material, primitive fallback, rendered
 * scale and pivot correction.
 *
 * Swapping this block must not change flight or contact: mass, inertia, attach
 * points and the collision proxy live in FCosmPartPhysicsSpec.
 */
USTRUCT(BlueprintType)
struct FCosmPartVisualSpec
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Part|Visual")
	TSoftObjectPtr<UStaticMesh> Mesh;

	/** Optional material override; empty keeps the shared shape material. */
	UPROPERTY(EditAnywhere, Category = "Part|Visual")
	TSoftObjectPtr<UMaterialInterface> Material;

	/** Primitive placeholder used when Mesh is unset. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Visual")
	ECosmPartShape Shape = ECosmPartShape::Cylinder;

	/** Rendered size in meters (meshes are authored at a 1 m cube). Zero = Physics.SizeM. */
	UPROPERTY(EditAnywhere, Category = "Part|Visual")
	FVector MeshScaleM = FVector::ZeroVector;

	/** Shifts the rendered mesh inside the part frame, e.g. to correct a pivot (meters). */
	UPROPERTY(EditAnywhere, Category = "Part|Visual")
	FVector PivotOffsetM = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Visual")
	FLinearColor Tint = FLinearColor(0.65f, 0.66f, 0.68f, 1.0f);
};

/** Airframe sub-component role for the distributed single-piece aircraft model. */
UENUM(BlueprintType)
enum class ECosmAirframeComponent : uint8
{
	Fuselage,
	Intake,
	LERX,
	Wing,
	Stabilator,
	VerticalTail,
	Nozzle,
	Other,
	/** Movable trailing-edge aileron (roll differential plus droop). */
	Aileron,
	/** Movable trailing-edge flap. */
	Flap,
	/** Movable leading-edge flap / slat. */
	Slat,
	/** Movable vertical-tail rudder. */
	Rudder,
	/** Dorsal speed-brake panel. */
	SpeedBrake
};

/**
 * One modeled sub-component of a single-piece aircraft (wing panel, stabilator,
 * vertical tail, fuselage section, intake, LERX, nozzle). Geometry is in part
 * metres (+X up, +Y right span, +Z nose) and drives both the distributed aero
 * solver and the Aero Monitor airframe display.
 */
USTRUCT(BlueprintType)
struct FCosmAirframeComponent
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft|Component")
	FName Name;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft|Component")
	ECosmAirframeComponent Kind = ECosmAirframeComponent::Other;

	/** Real component geometry OBB centre in part metres (display, recorder, CFD). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft|Component")
	FVector CenterM = FVector::ZeroVector;

	/** Force-application point in part metres (calibrated aerodynamic centre or real body centroid). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft|Component")
	FVector AeroCenterM = FVector::ZeroVector;

	/** Real component OBB extents in the local frame (X normal/thickness, Y span, Z chord). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft|Component")
	FVector SizeM = FVector(0.1, 0.1, 0.1);

	/** Real local frame in the part frame (X normal, Y span, Z chord; sweep / tail cant). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft|Component")
	FQuat Orientation = FQuat::Identity;

	/** Resolve lifting-surface flow in the real swept local frame (F/A-18D real-geometry mode). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft|Component")
	bool bOrientedAero = false;

	/** Lifting reference area for lifting surfaces (wing panels, stabilators, fins). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft|Component")
	double AreaM2 = 0.0;

	/** Crossflow side area (fuselage sections, nozzle). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft|Component")
	double SideAreaM2 = 0.0;

	/** Zero-lift drag area share Cd0*S (m^2). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft|Component")
	double DragAreaM2 = 0.0;

	/** Transonic wave-drag area share (m^2). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft|Component")
	double WaveDragAreaM2 = 0.0;

	/** Leading-edge-extension vortex-lift multiplier applied to sin^2(a)*cos(a). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft|Component")
	double VortexLiftCoeff = 0.0;

	/** Lift increment per radian of TE-down (or slat LE-down) deflection. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft|Component")
	double ControlEffectiveness = 0.0;

	/** Component rides on the folding outer wing panel (lift and drag collapse when folded). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft|Component")
	bool bFoldDependent = false;

	/** Drag/area only appears when the landing gear is deployed (0..1). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft|Component")
	bool bGearDependent = false;

	/** Drag area only appears when the arresting hook is lowered (0..1). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft|Component")
	bool bHookDependent = false;
};

/**
 * Distributed wing-body-tail model for a single-piece aircraft part (AeroShape == Aircraft).
 *
 * Part frame: +Z nose/chord, +X up/lift normal, +Y right span. When Components
 * is populated the solver evaluates local flow at every modeled sub-component
 * (wing panels, stabilators, canted fins, fuselage sections, intakes, LERX,
 * nozzle) and accumulates forces and moments about the part CG; otherwise it
 * falls back to the legacy lumped coefficients below. Reference area is
 * Physics.WingAreaM2; moments use MACM.
 */
USTRUCT(BlueprintType)
struct FCosmPartAircraftSpec
{
	GENERATED_BODY()

	/** Mean aerodynamic chord (m); 0 falls back to WingAreaM2 / SizeM.Y. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft")
	double MACM = 0.0;

	/** Subsonic zero-lift drag area Cd0*S (m^2). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft")
	double ZeroLiftDragAreaM2 = 0.0;

	/** Transonic wave-drag area (m^2): peak increment added to Cd0*S near Mach 1.05. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft")
	double WaveDragAreaM2 = 0.0;

	/** Subsonic wing-body lift slope (1/rad). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft")
	double LiftSlopePerRad = 0.0;

	/** Wing stall onset (deg, positive AoA). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft")
	double StallAoADeg = 20.0;

	/** Clean peak lift coefficient at the stall break. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft")
	double MaxLiftCoeff = 1.25;

	/** Multiplier on 1/(pi*AR*0.85) induced drag (wing planform AR = span^2 / S). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft")
	double InducedDragFactor = 1.0;

	/** Wing quarter-chord (at the MAC) ahead of the CG along +Z (m, positive ahead). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft")
	double WingACOffsetM = 0.0;

	/** Horizontal stabilator reference area (m^2). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft")
	double TailAreaM2 = 0.0;

	/** CG to tail quarter-chord distance (m, positive aft); also used for the vertical tail. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft")
	double TailArmM = 0.0;

	/** Horizontal tail lift slope (1/rad). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft")
	double TailLiftSlopePerRad = 3.4;

	/** Downwash gradient d(epsilon)/d(alpha) at the tail. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft")
	double DownwashGradient = 0.35;

	/** Fuselage side area used for crossflow side force (m^2). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft")
	double SideAreaM2 = 0.0;

	/** Vertical tail reference area (m^2). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft")
	double VertTailAreaM2 = 0.0;

	/** Vertical tail lift slope (1/rad). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft")
	double VertTailLiftSlopePerRad = 2.8;

	/** Roll damping coefficient -Clp used as q*S*b^2/(2V) * RollDampingCoeff * roll rate. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft")
	double RollDampingCoeff = 0.35;

	/** Pitch damping coefficient -Cmq used as q*S*MAC^2/(2V) * PitchDampingCoeff * pitch rate. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft")
	double PitchDampingCoeff = 0.0;

	/**
	 * Landing-gear wheel contact points in part-local metres (+X up, +Y span,
	 * +Z nose), measured from the part origin. Empty = no wheeled gear. The
	 * stance pitch on flat ground is derived from the nose/main points.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft")
	TArray<FVector> LandingGearPointsM;

	/** Effective rolling friction of the wheels while throttle is above idle. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft", meta = (ClampMin = "0"))
	double LandingGearRollingFriction = 0.04;

	/** Effective braking friction applied at idle throttle (wheel brakes). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft", meta = (ClampMin = "0"))
	double LandingGearBrakeFriction = 0.35;

	/** Wheel radius used by the procedural gear visual (m). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft", meta = (ClampMin = "0"))
	double LandingGearWheelRadiusM = 0.28;

	/**
	 * Thrust-vectoring nozzle pivot / thrust application point in part-local
	 * metres (+X up, +Y span, +Z nose). A single-piece aircraft has no separate
	 * engine part transform, so its integrated engine pushes at the modeled
	 * nozzle instead of the airframe origin; the vectoring moment arm is
	 * measured from the current wet centre of mass to this point.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft")
	FVector NozzlePivotM = FVector(0.0, 0.0, -6.95);

	/**
	 * Modeled airframe components. Empty = legacy lumped wing-body-tail solver.
	 * When present the distributed solver uses these surfaces/volumes for both
	 * loads and the Aero Monitor geometry export.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft")
	TArray<FCosmAirframeComponent> Components;

	/**
	 * True for a fly-by-wire aircraft whose movable control surfaces are
	 * driven by AVessel (stabilators, ailerons, rudders, flaps, slats, speed
	 * brake) and whose control-surface forces carry the primary control
	 * moment before reaction-wheel residuals.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aircraft")
	bool bFlightControlSurfaces = false;
};

/**
 * One convex collision hull in the part frame (metres, origin at the physics
 * envelope centre). Used when a modeled part cannot be represented by a box,
 * cylinder or ellipsoid (F-35A airframe, wings, non-axisymmetric hardware).
 */
USTRUCT(BlueprintType)
struct FCosmCollisionHull
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Physics")
	TArray<FVector> VerticesM;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Physics")
	double VolumeM3 = 0.0;
};

/**
 * Physics/aero configuration: mass, size, centre of mass, inertia and the
 * collision proxy. These values define flight and contact behaviour and stay
 * identical when the visual model changes.
 */
USTRUCT(BlueprintType)
struct FCosmPartPhysicsSpec
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Physics")
	double DryMassKg = 100.0;

	/** Physics dimensions in meters: X/Y diameter or width, Z length. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Physics")
	FVector SizeM = FVector(1.0, 1.0, 1.0);

	/** Centre of mass in the part frame (meters). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Physics")
	FVector CenterOfMassM = FVector::ZeroVector;

	/** Diagonal inertia about the centre of mass (kg*m^2). Zero = derive from mass and SizeM. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Physics")
	FVector InertiaDiagKgM2 = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Physics")
	ECosmCollisionProxy CollisionProxy = ECosmCollisionProxy::Box;

	/** Half-extent of the collision proxy (meters). Zero = SizeM * 0.5. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Physics")
	FVector CollisionProxyExtentM = FVector::ZeroVector;

	/** Round reducer. SizeM.X is the lower diameter. Upper diameter is measured at +Z. */
	UPROPERTY(EditAnywhere, Category = "Part|Physics")
	double TopDiameterM = 0.;

	/**
	 * Optional reference areas measured from the modeled mesh (m^2). Zero keeps
	 * the AeroShape + SizeM formula; when set they drive axial / side crossflow
	 * drag so aero reference geometry follows the visual model.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Physics")
	double AeroAxialAreaM2 = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Physics")
	double AeroSideAreaXM2 = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Physics")
	double AeroSideAreaYM2 = 0.0;

	/**
	 * True when CollisionProxy == Frustum / TopDiameterM only describe the round
	 * rigid-body hull (COM, inertia, contact, Chaos) and the aero solver keeps
	 * the AeroShape branch (cylinder / blunt cone / engine / parachute ...).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Physics")
	bool bRigidBodyRoundHull = false;

	/** Modeled convex collision hulls; empty for analytic proxies. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Physics")
	TArray<FCosmCollisionHull> HullShapes;

	bool IsFrustum() const
	{
		return CollisionProxy == ECosmCollisionProxy::Frustum && TopDiameterM > 0. && TopDiameterM <= SizeM.X && SizeM.Z > 0.;
	}

	bool HasHullShapes() const
	{
		return HullShapes.Num() > 0;
	}

	/** True for a tri-axial ellipsoid rigid hull (solid-ellipsoid COM/inertia). */
	bool IsEllipsoid() const
	{
		return CollisionProxy == ECosmCollisionProxy::Sphere && SizeM.X > 0. && SizeM.Y > 0. && SizeM.Z > 0.;
	}

	/** True when a convex/analytic hull drives contact and Chaos geometry. */
	bool IsHullShaped() const
	{
		return IsFrustum() || IsEllipsoid() || HasHullShapes();
	}

	bool AeroUsesFrustum() const
	{
		return IsFrustum() && !bRigidBodyRoundHull;
	}

	/** Configure a solid ellipsoid hull matching SizeM (COM at origin). */
	void ConfigureEllipsoid()
	{
		check(SizeM.X > 0. && SizeM.Y > 0. && SizeM.Z > 0.);
		CollisionProxy = ECosmCollisionProxy::Sphere;
		TopDiameterM = 0.;
		CenterOfMassM = FVector::ZeroVector;
		const double Rx = SizeM.X * .5, Ry = SizeM.Y * .5, Rz = SizeM.Z * .5;
		InertiaDiagKgM2 = FVector(
			DryMassKg * (Ry * Ry + Rz * Rz) / 5.0,
			DryMassKg * (Rx * Rx + Rz * Rz) / 5.0,
			DryMassKg * (Rx * Rx + Ry * Ry) / 5.0);
		bRigidBodyRoundHull = true;
	}

	/** Sample points on the ellipsoid surface (poles + latitude rings). */
	void EllipsoidPoints(TArray<FVector>& Out) const
	{
		Out.Reset();
		const double Rx = SizeM.X * .5, Ry = SizeM.Y * .5, Rz = SizeM.Z * .5;
		constexpr int32 Segments = 24;
		constexpr int32 Rings = 12;
		Out.Add(FVector(0.0, 0.0, Rz));
		for (int32 R = 1; R < Rings; ++R)
		{
			const double Lat = UE_DOUBLE_PI * (static_cast<double>(R) / Rings) - UE_DOUBLE_PI * 0.5;
			const double C = FMath::Cos(Lat), S = FMath::Sin(Lat);
			for (int32 Sg = 0; Sg < Segments; ++Sg)
			{
				const double A = 2.0 * UE_DOUBLE_PI * Sg / Segments;
				Out.Add(FVector(Rx * C * FMath::Cos(A), Ry * C * FMath::Sin(A), Rz * S));
			}
		}
		Out.Add(FVector(0.0, 0.0, -Rz));
	}

	double EllipsoidSupportM(const FVector& Direction) const
	{
		const double X = Direction.X * SizeM.X * .5;
		const double Y = Direction.Y * SizeM.Y * .5;
		const double Z = Direction.Z * SizeM.Z * .5;
		return FMath::Sqrt(X * X + Y * Y + Z * Z);
	}

	/** All local convex hull sample points (metres) for contact/Chaos. */
	void HullPointsLocalM(TArray<FVector>& Out) const
	{
		Out.Reset();
		if (HasHullShapes())
		{
			int32 Total = 0;
			for (const FCosmCollisionHull& Hull : HullShapes) { Total += Hull.VerticesM.Num(); }
			Out.Reserve(Total);
			for (const FCosmCollisionHull& Hull : HullShapes)
			{
				Out.Append(Hull.VerticesM);
			}
			return;
		}
		if (IsEllipsoid())
		{
			EllipsoidPoints(Out);
			return;
		}
		if (IsFrustum())
		{
			FrustumPoints(Out);
			return;
		}
		const FVector E = GetProxyExtentM();
		for (int32 Sx = -1; Sx <= 1; Sx += 2)
		{
			for (int32 Sy = -1; Sy <= 1; Sy += 2)
			{
				for (int32 Sz = -1; Sz <= 1; Sz += 2)
				{
					Out.Add(FVector(E.X * Sx, E.Y * Sy, E.Z * Sz));
				}
			}
		}
	}

	/** Support distance max(dot(point, Direction)) in metres. */
	double HullSupportM(const FVector& Direction) const
	{
		if (HasHullShapes())
		{
			double Best = -TNumericLimits<double>::Max();
			for (const FCosmCollisionHull& Hull : HullShapes)
			{
				for (const FVector& V : Hull.VerticesM)
				{
					Best = FMath::Max(Best, FVector::DotProduct(V, Direction));
				}
			}
			return Best == -TNumericLimits<double>::Max() ? 0.0 : Best;
		}
		if (IsEllipsoid())
		{
			return EllipsoidSupportM(Direction);
		}
		if (IsFrustum())
		{
			return FrustumSupportM(Direction);
		}
		const FVector E = GetProxyExtentM();
		return E.X * FMath::Abs(Direction.X) + E.Y * FMath::Abs(Direction.Y) + E.Z * FMath::Abs(Direction.Z);
	}

	double VolumeM3() const
	{
		if (HasHullShapes())
		{
			double Total = 0.0;
			for (const FCosmCollisionHull& Hull : HullShapes) { Total += FMath::Max(Hull.VolumeM3, 0.0); }
			return Total;
		}
		if (IsEllipsoid())
		{
			return 4.0 / 3.0 * UE_DOUBLE_PI * SizeM.X * SizeM.Y * SizeM.Z / 8.0;
		}
		if (IsFrustum())
		{
			const double B = SizeM.X * .5, T = TopDiameterM * .5;
			const double N = RimSegments;
			const double PolygonArea = .5 * N * FMath::Sin(2.0 * UE_DOUBLE_PI / N);
			return PolygonArea * (B * B + B * T + T * T) * SizeM.Z / 3.0;
		}
		const FVector E = GetProxyExtentM();
		return 8.0 * E.X * E.Y * E.Z;
	}

	/**
	 * Configure a round rigid-body hull (cylinder, cone, tapered pod or engine)
	 * with the exact frustum COM/inertia, while aero keeps AeroShape.
	 */
	void ConfigureRoundHull(double UpperM)
	{
		check(SizeM.X > 0. && FMath::IsNearlyEqual(SizeM.X, SizeM.Y, 1.0e-3 * SizeM.X) && SizeM.Z > 0.);
		ConfigureFrustum(FMath::Clamp(UpperM, 0.02 * SizeM.X, SizeM.X));
		bRigidBodyRoundHull = true;
	}

	/** Uniform solid frustum with mass fixed by the catalogue. Integrate disks about the wet axis. */
	void ConfigureFrustum(double UpperM)
	{
		check(UpperM > 0. && UpperM <= SizeM.X && SizeM.X == SizeM.Y && SizeM.Z > 0.);
		CollisionProxy = ECosmCollisionProxy::Frustum;
		TopDiameterM = UpperM;
		const double B = SizeM.X*.5, T = UpperM*.5, H = SizeM.Z;
		const double BB = B*B, TT = T*T, BT = B*T, S = BB+BT+TT;
		const double Mean = (BB+2.*BT+3.*TT)/(4.*S);
		const double Second = (BB+3.*BT+6.*TT)/(10.*S);
		const double Polar = .3*(BB*BB+BB*BT+BB*TT+TT*BT+TT*TT)/S;
		const double Transverse = .5*Polar + H*H*(Second - Mean*Mean);
		CenterOfMassM = FVector(0.,0.,H*(Mean-.5));
		InertiaDiagKgM2 = FVector(Transverse,Transverse,Polar)*DryMassKg;
	}

	static constexpr int32 RimSegments = 32;

	/** Two contact rims in part-local metres, shared by analytic support and Chaos. */
	void FrustumPoints(TArray<FVector>& Out) const
	{
		Out.Reset(2*RimSegments);
		for (int32 I=0; I<RimSegments; ++I)
		{
			const double Angle = 2.*UE_DOUBLE_PI*I/RimSegments;
			const FVector Axis(FMath::Cos(Angle), FMath::Sin(Angle), 0.);
			Out.Add((Axis*SizeM.X - FVector::UpVector*SizeM.Z)*.5);
			Out.Add((Axis*TopDiameterM + FVector::UpVector*SizeM.Z)*.5);
		}
	}

	double FrustumSupportM(const FVector& Direction) const
	{
		const double R = Direction.Size2D();
		return .5 * FMath::Max(SizeM.X*R - SizeM.Z*Direction.Z, TopDiameterM*R + SizeM.Z*Direction.Z);
	}

	/** Selects the drag-cube coefficients; independent from the visual shape. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Physics")
	ECosmPartShape AeroShape = ECosmPartShape::Cylinder;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Physics")
	double DragCoefficient = 0.3;

	/** Exposed wing area for atmospheric lift (m^2). 0 = non-lifting part. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Physics")
	double WingAreaM2 = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Physics")
	double LiftCoefficient = 1.0;

	/** Lumped aero coefficients for single-piece aircraft (AeroShape == Aircraft). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Physics")
	FCosmPartAircraftSpec Aircraft;

	bool IsAircraft() const
	{
		return AeroShape == ECosmPartShape::Aircraft;
	}

	/** Collision proxy half-extent; defaults to half the physics size. */
	FVector GetProxyExtentM() const
	{
		return CollisionProxyExtentM.IsNearlyZero() ? SizeM * 0.5 : CollisionProxyExtentM;
	}

	/** Coulomb static friction against terrain for this part's collision proxy. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Physics")
	double ContactFrictionStatic = 0.8;

	/** Coulomb dynamic friction against terrain for this part's collision proxy. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Physics")
	double ContactFrictionDynamic = 0.8;

	/** Restitution of this part's collision proxy (used by hard contact paths). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Physics")
	double ContactRestitution = 0.0;

	/** Inertia diagonal about the centre of mass; a solid box when unset. */
	FVector GetInertiaDiagKgM2() const
	{
		return GetInertiaPerKgM2() * FMath::Max(DryMassKg, 0.0);
	}

	/**
	 * Inertia per kilogram about the centre of mass; the solid-box value from
	 * SizeM when the authored tensor is unset. Used for fuel, which shares the
	 * tank's shape but not its dry mass.
	 */
	FVector GetInertiaPerKgM2() const
	{
		if (!InertiaDiagKgM2.IsNearlyZero() && DryMassKg > 0.0)
		{
			return InertiaDiagKgM2 / DryMassKg;
		}
		return FVector(
			(SizeM.Y * SizeM.Y + SizeM.Z * SizeM.Z) / 12.0,
			(SizeM.X * SizeM.X + SizeM.Z * SizeM.Z) / 12.0,
			(SizeM.X * SizeM.X + SizeM.Y * SizeM.Y) / 12.0);
	}
};

USTRUCT(BlueprintType)
struct FCosmAttachNode
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Node")
	FName NodeId;

	/** Zero means the interface diameter has not been specified. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Node")
	double DiameterM = 0.;

	/** Position of the node relative to the part origin (meters). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Node")
	FVector RelativePosM = FVector::ZeroVector;

	/** Attachment direction (unit vector, part-local). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Node")
	FVector Direction = FVector(0.0, 0.0, 1.0);
};

USTRUCT(BlueprintType)
struct FCosmEngineSpec
{
	GENERATED_BODY()

	/** Maximum thrust in Newtons at full throttle. 0 = not an engine. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Engine")
	double MaxThrustN = 0.0;

	/** Specific impulse in seconds (fuel efficiency). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Engine")
	double IspSec = 300.0;

	/**
	 * Charge the engine produces while it is running, EC/s at full throttle. Real
	 * launchers drive avionics from an engine alternator or a fuel cell, so a stage
	 * that is thrusting is not draining its battery. Zero means the engine has no
	 * generator, which keeps existing parts unchanged.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Engine")
	double GeneratorECPerSec = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Engine")
	FName Propellant = TEXT("LFO");

	/** Thrust-vector gimbal range in degrees. 0 = fixed engine. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Engine")
	double GimbalRangeDeg = 0.0;

	/** Maximum gimbal slew rate in degrees per second. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Engine")
	double GimbalRateDegPerSec = 0.0;

	/**
	 * Air-breathing engine (turbofan): MaxThrustN is the static sea-level rating
	 * and actual thrust lapses with flight Mach number and ambient density
	 * (AVessel::AirBreathingThrustFactor). False keeps the constant-thrust model.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Engine")
	bool bAirBreathing = false;
};

USTRUCT(BlueprintType)
struct FCosmTankSpec
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tank")
	double CapacityKg = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tank")
	FName Propellant = TEXT("LFO");
};

/**
 * One antenna/transceiver mounted on a part.
 *
 * Distances are meters, frequencies Hz, powers W and gains dBi. A terminal can
 * carry several antennas (e.g. an X-band relay plus an optical deep-space
 * head); the signal solver picks the compatible pair with the best margin.
 */
USTRUCT(BlueprintType)
struct FCosmAntennaSpec
{
	GENERATED_BODY()

	/** Logical band: UHF / S / X / OPT / ANY. Bands must match, or be ANY. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Signal")
	FName Band = TEXT("X");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Signal")
	double FrequencyHz = 8.4e9;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Signal")
	double TxPowerW = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Signal")
	double TxGainDbi = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Signal")
	double RxGainDbi = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Signal")
	double NoiseFigureDb = 2.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Signal")
	double BandwidthHz = 1.0e6;

	/** Minimum demodulator SNR required for a usable link. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Signal")
	double RequiredSnrDb = 3.0;

	/** Can this antenna forward traffic for another terminal? */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Signal")
	bool bCanRelay = false;

	/** Hard cut-off in meters; 0 = no explicit limit (link budget only). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Signal")
	double MaxRangeM = 0.0;

	/**
	 * Full half-power beamwidth in degrees for directional antennas (SIG-T15).
	 * 0 = isotropic / legacy fixed-gain model with no pointing loss.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Signal")
	double BeamwidthDeg = 0.0;

	/** Antenna boresight in terminal local axes when bBodyFixed is set. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Signal")
	FVector BoresightLocal = FVector(1.0, 0.0, 0.0);

	/**
	 * True when the beam follows the terminal Attitude (spacecraft body-fixed).
	 * False = steerable/gimballed or ground tracking; only AttitudeErrorDeg
	 * applies. Only relevant when BeamwidthDeg > 0.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Signal")
	bool bBodyFixed = false;

	bool IsValidAntenna() const
	{
		return TxPowerW > 0.0 && FrequencyHz > 0.0 && BandwidthHz > 0.0;
	}
};

UCLASS(BlueprintType)
class COSMVESSEL_API UPartDefinition : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part")
	FName PartId = TEXT("part");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part")
	FText DisplayName = NSLOCTEXT("Cosm", "PartDefault", "Part");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part")
	EPartCategory Category = EPartCategory::Structure;

	/** Rendered appearance only; never read by the physics or aero solvers. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Visual")
	FCosmPartVisualSpec Visual;

	/** Mass, size, centre of mass, inertia and the collision proxy. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Physics")
	FCosmPartPhysicsSpec Physics;

	/**
	 * True once Visual/Physics are authored or loaded from a current save.
	 * Schema <= 6 saves embed the flat legacy fields below; RestoreParts calls
	 * MigrateLegacyConfig() so those snapshots still rebuild correctly.
	 */
	UPROPERTY()
	bool bConfigMigrated = false;

	// ---- Legacy flat configuration (schema <= 6 save snapshots only) ----
	// Transient: never written to new saves, still readable from old ones.
	UPROPERTY(Transient)
	double DryMassKg = 100.0;

	UPROPERTY(Transient)
	FVector MeshScaleM = FVector(1.0, 1.0, 1.0);

	UPROPERTY(Transient)
	ECosmPartShape Shape = ECosmPartShape::Cylinder;

	UPROPERTY(Transient)
	FLinearColor Tint = FLinearColor(0.65f, 0.66f, 0.68f, 1.0f);

	UPROPERTY(Transient)
	TSoftObjectPtr<UStaticMesh> Mesh;

	UPROPERTY(Transient)
	double WingAreaM2 = 0.0;

	UPROPERTY(Transient)
	double LiftCoefficient = 1.0;

	/** Copy legacy flat fields into Visual/Physics for an old save snapshot. */
	void MigrateLegacyConfig()
	{
		if (bConfigMigrated)
		{
			return;
		}
		Physics.DryMassKg = DryMassKg;
		Physics.SizeM = MeshScaleM;
		Physics.AeroShape = Shape;
		Physics.WingAreaM2 = WingAreaM2;
		Physics.LiftCoefficient = LiftCoefficient;
		Visual.Shape = Shape;
		Visual.MeshScaleM = MeshScaleM;
		Visual.Mesh = Mesh;
		Visual.Tint = Tint;
		bConfigMigrated = true;
	}

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Engine")
	FCosmEngineSpec Engine;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tank")
	FCosmTankSpec Tank;

	/** Zero TxPowerW = this part has no radio/optical antenna. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Signal")
	FCosmAntennaSpec Antenna;

	UPROPERTY(EditAnywhere, Category = "Part")
	bool bIsCommand = false;

	// ---------------- KSP-style utility / gameplay attributes ----------------

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Utility")
	int32 CrewCapacity = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Utility")
	double CrashToleranceMps = 8.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Utility")
	double MaxTemperatureK = 1200.0;

	/** Effective short-time heat capacity per square metre of skin. Zero uses material defaults. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Thermal", meta = (ClampMin = "0"))
	double SkinCapacityJPerM2K = 0.0;

	/** Effective core heat capacity per kilogram. Zero keeps the skin-only model. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Thermal", meta = (ClampMin = "0"))
	double CoreSpecificHeatJPerKgK = 0.0;

	/** Thermal conductance between the skin and core in W/K. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Thermal", meta = (ClampMin = "0"))
	double CoreConductanceWPerK = 0.0;

	/** Continuous internal heat generation in watts. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Thermal", meta = (ClampMin = "0"))
	double InternalHeatW = 0.0;

	/** Additional waste heat at full thrust in watts. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Thermal", meta = (ClampMin = "0"))
	double EngineHeatW = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Thermal", meta = (ClampMin = "0.01", ClampMax = "1"))
	double Emissivity = 0.82;

	/** Fraction of shield dry mass available to ablate. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Thermal", meta = (ClampMin = "0", ClampMax = "1"))
	double AblatorFraction = 0.35;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Utility")
	double BatteryEC = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Utility")
	double SolarECPerSec = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Utility")
	double RcsThrustN = 0.0;

	/** Non-empty sizes mate with the same size. Offsets are metres in the unscaled part frame. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Docking")
	FName DockingSize;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Docking")
	FVector DockingOffsetM = FVector::ZeroVector;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Docking")
	FVector DockingNormal = FVector::UpVector;

	/** RCS force directions in part-local axes. An empty list selects the stock six-way block. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Utility")
	TArray<FVector> RcsJetDirections;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Utility", meta = (ClampMin = "1"))
	double RcsIspSec = 220.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aero")
	bool bParachute = false;

	/** Ablative heat shield: cuts stagnation heat and survives a hot reentry. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aero")
	bool bHeatShield = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Aero")
	double ParachuteDragAreaM2 = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Structure")
	bool bDecoupler = false;

	/** Payload shroud release trigger; true on the legacy fairing interface rings. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Structure")
	bool bFairing = false;

	/** In-game fairing kit role (interface ring, stackable barrel or nose cone). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Fairing")
	ECosmFairingPartRole FairingRole = ECosmFairingPartRole::None;

	/** Legacy total shroud height in metres, measured above the ring bottom (old fairing length). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Fairing")
	float FairingLegacyHeightM = 0.0f;

	/** Legacy total shroud mass in kg, including the interface ring (old fairing dry mass). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Fairing")
	float FairingLegacyMassKg = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Structure")
	bool bStrut = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Utility")
	bool bLandingLeg = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Utility")
	bool bSolar = false;

	/** Reaction-wheel torque about each control axis (N*m). 0 = no wheel. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Utility")
	double ReactionWheelTorqueNm = 0.0;

	/** Reaction-wheel stored-momentum capacity (N*m*s); saturation removes authority. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Utility")
	double ReactionWheelMomentumNms = 0.0;

	/** Electrical draw at full wheel torque (EC/s). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Utility")
	double ReactionWheelECPerSec = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Science")
	double ScienceValue = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part")
	int32 Cost = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Attach")
	TArray<FCosmAttachNode> AttachNodes;

	/** Rendered scale; falls back to the physics size when unset. */
	FVector GetVisualScaleM() const
	{
		return Visual.MeshScaleM.IsNearlyZero() ? Physics.SizeM : Visual.MeshScaleM;
	}

	/** Visual pivot correction in centimetres (component space). */
	FVector GetVisualPivotCm() const { return Visual.PivotOffsetM * 100.0; }

	bool HasEngine() const { return Engine.MaxThrustN > 0.0; }
	bool HasTank() const { return Tank.CapacityKg > 0.0; }
	bool HasAntenna() const { return Antenna.IsValidAntenna(); }
};

/** Persistent endpoints, scoped to an assembly. An invalid instance means a legacy recipe. */
USTRUCT()
struct COSMVESSEL_API FCosmPartLinks
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid InstanceId;

	UPROPERTY()
	FGuid ParentId;

	/** Mount on the parent: root, top, bottom or radial. */
	UPROPERTY()
	uint8 ParentAttach = 0;

	/** Extra undirected supports. Store each endpoint pair on one side only. */
	UPROPERTY()
	TArray<FGuid> Braces;
};

/** One placed part in a vessel recipe. */
USTRUCT(BlueprintType)
struct FCosmVesselPartInstance
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part")
	TObjectPtr<UPartDefinition> Part = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part")
	FTransform RelTransform = FTransform::Identity;

	/** 0 = first stage to be jettisoned; higher numbers stay longer. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part")
	int32 Stage = 0;

	/** Fairing petal count / legacy-shroud state for fairing kit parts. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Fairing")
	FCosmFairingConfig Fairing;

	/** Editable per-instance part options (landing leg angle, engine closure shroud). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Part|Customization")
	FCosmPartCustomization Customization;

	/** Stable per-vessel identity endpoints. */
	UPROPERTY()
	FCosmPartLinks Links;
};

/**
 * The decoupler and other parts released with its stage. Child indices refer
 * to UVesselDefinition::Parts. The parent keeps parts at or above ParentStage.
 */
USTRUCT(BlueprintType)
struct FCosmDecouplerLink
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Decoupler")
	FName DecouplerPartId;

	UPROPERTY(BlueprintReadOnly, Category = "Decoupler")
	int32 DecouplerPartIndex = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "Decoupler")
	int32 DecouplerStage = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Decoupler")
	int32 ParentStage = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Decoupler")
	TArray<int32> ChildPartIndices;

	/** Local stack-axis separation impulse added to the child state. */
	UPROPERTY(BlueprintReadOnly, Category = "Decoupler")
	FVector SeparationImpulseMps = FVector(0.0, 0.0, -1.5);
};

/** Aggregated flight numbers for one stage set. */
USTRUCT(BlueprintType)
struct FCosmVesselStats
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|Stats")
	double DryMassKg = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|Stats")
	double FuelCapacityKg = 0.0;

	/** Per-stage-number tank capacity; index = stage number (0 = first jettisoned). */
	UPROPERTY(BlueprintReadOnly, Category = "Vessel|Stats")
	TArray<double> StageFuelCapacityKg;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|Stats")
	TArray<double> StageDryMassKg;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|Stats")
	TArray<double> StageThrustN;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|Stats")
	TArray<double> StageIspSec;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|Stats")
	double WetMassKg = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|Stats")
	double MaxThrustN = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|Stats")
	double IspSec = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|Stats")
	double LaunchTWR = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|Stats")
	double DeltaVMps = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|Stats")
	double WingAreaM2 = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|Stats")
	double LiftCoefficient = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|Stats")
	int32 StageCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Vessel|Stats")
	int32 PartCount = 0;
};

/** A saved craft: list of parts + transforms relative to the root part. */
UCLASS(BlueprintType)
class COSMVESSEL_API UVesselDefinition : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Vessel")
	TArray<FCosmVesselPartInstance> Parts;
};

/**
 * Structured VAB recipe. This is the formal, inspectable design input that
 * feeds the runtime assembler. It deliberately stays small: stage count,
 * radial boosters, tank stretch, engine cluster and payload mass.
 */
USTRUCT(BlueprintType)
struct FCosmVabConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VAB")
	FString CraftName = TEXT("Foundry Launch Vehicle");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VAB", meta = (ClampMin = "1", ClampMax = "3"))
	int32 StageCount = 2;

	/** 0, 2 or 4 radial boosters on the first stage. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VAB", meta = (ClampMin = "0", ClampMax = "4"))
	int32 BoosterCount = 0;

	/** Tank stretch multiplier (1..3). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VAB", meta = (ClampMin = "1", ClampMax = "3"))
	int32 TankScale = 1;

	/** Core engines on the first stage (1..3). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VAB", meta = (ClampMin = "1", ClampMax = "3"))
	int32 CoreEngineCount = 1;

	/** Extra payload mass, kg. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VAB", meta = (ClampMin = "0", ClampMax = "40000"))
	double PayloadMassKg = 0.0;

	/** Reinforced struts across the stack; multiplies weld strength. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VAB", meta = (ClampMin = "0", ClampMax = "24"))
	int32 StrutCount = 0;

	FString ToSummary() const
	{
		return FString::Printf(
			TEXT("%s  %d stages  %d boosters  tank x%d  %d core engines  payload %.0f kg%s"),
			*CraftName, StageCount, BoosterCount, TankScale,
			CoreEngineCount, PayloadMassKg,
			StrutCount > 0 ? TEXT("  STRUTS") : TEXT(""));
	}
};
