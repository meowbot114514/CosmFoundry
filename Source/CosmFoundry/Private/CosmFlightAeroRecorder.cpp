#include "CosmFlightAeroRecorder.h"
#include "Async/Async.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOrbitalTypes.h"
#include "CosmPlayerController.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselActor.h"
#include "CosmVesselAero.h"
#include "CosmVesselTypes.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

static TAutoConsoleVariable<int32> CVarAeroRecord(
	TEXT("cosm.AeroRecord"), 1,
	TEXT("Record the controlled vessel's aerodynamic state to Saved/AeroLab/Flight/*.csv (0/1)."),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarAeroRecordHz(
	TEXT("cosm.AeroRecordHz"), 10,
	TEXT("Aerodynamic flight CSV sample rate in simulated hertz (1..120)."),
	ECVF_Default);

namespace
{
	FString QuoteField(const FString& In)
	{
		FString Out = In;
		Out.ReplaceInline(TEXT("\""), TEXT("\"\""));
		return FString::Printf(TEXT("\"%s\""), *Out);
	}

	FString JoinStrings(const TArray<FString>& Values)
	{
		return FString::Join(Values, TEXT("|"));
	}

	/** Pipe-separated list, one element per AeroParts entry, keeping a fixed field count. */
	FString JoinFixed2(const TArray<double>& Values)
	{
		TArray<FString> Parts;
		Parts.Reserve(Values.Num());
		for (const double V : Values) { Parts.Add(FString::Printf(TEXT("%.2f"), V)); }
		return JoinStrings(Parts);
	}

	FString JoinFixed6(const TArray<double>& Values)
	{
		TArray<FString> Parts;
		Parts.Reserve(Values.Num());
		for (const double V : Values) { Parts.Add(FString::Printf(TEXT("%.6f"), V)); }
		return JoinStrings(Parts);
	}

	FString JoinSixG(const TArray<double>& Values)
	{
		TArray<FString> Parts;
		Parts.Reserve(Values.Num());
		for (const double V : Values) { Parts.Add(FString::Printf(TEXT("%.6g"), V)); }
		return JoinStrings(Parts);
	}

	/** Pipe-separated fx:fy:fz triples in vessel-local axes. */
	FString JoinVectors(const TArray<FVector>& Values)
	{
		TArray<FString> Parts;
		Parts.Reserve(Values.Num());
		for (const FVector& V : Values)
		{
			Parts.Add(FString::Printf(TEXT("%.6g:%.6g:%.6g"), V.X, V.Y, V.Z));
		}
		return JoinStrings(Parts);
	}
}

// Column order is a public contract shared with Tools/AeroMonitor and AERO_LAB.md.
// Columns 0..34 are the original 35-column aero contract; 35..84 are the
// attitude/force-vector, orbit/propellant, thermal/structure and per-part layers.
FString UCosmFlightAeroRecorder::CsvHeader()
{
	return TEXT("universe_s,body,vessel,vessel_guid,stage,alt_m,air_density_kg_m3,air_pressure_pa,air_temperature_k,")
		TEXT("sound_speed_mps,speed_mps,mach,q_pa,aoa_deg,slip_deg,mass_kg,fuel_kg,throttle,thrust_n,")
		TEXT("drag_n,lift_n,induced_drag_n,load_n,torque_x_nm,torque_y_nm,torque_z_nm,cp_x_m,cp_y_m,cp_z_m,")
		TEXT("cd,cl,cm,ref_area_m2,ref_diameter_m,limited,")
		TEXT("omega_x_rad_s,omega_y_rad_s,omega_z_rad_s,drag_dir_x,drag_dir_y,drag_dir_z,lift_dir_x,lift_dir_y,lift_dir_z,")
		TEXT("drag_fx_n,drag_fy_n,drag_fz_n,lift_fx_n,lift_fy_n,lift_fz_n,")
		TEXT("vertical_mps,apo_m,peri_m,ecc,inc_deg,orbit_bound,stage_fuel_kg,stage_fuel_cap_kg,stage_fuels_kg,")
		TEXT("mass_nonfuel_kg,payload_mass_kg,")
		TEXT("hottest_shield_k,peak_flux_wm2,total_loss_kg,ablator_fraction,shield_coverage,critical_k,critical_limit_k,")
		TEXT("critical_part_id,critical_shield_prot,chute_too_hot,heat_flux_wm2,heat_temp_k,")
		TEXT("min_joint_strength_n,joint_utilization,damaged_joint_count,")
		TEXT("part_ids,part_temps_k,part_ablated_kg,part_limits_k,part_core_k,part_mass_kg,part_fuel_kg,")
		TEXT("part_forces_n,part_points_m,raw_force_n,raw_torque_nm,applied_scale,")
		TEXT("aircraft_components\n");
}

FString UCosmFlightAeroRecorder::FormatCsvRow(const FCosmFlightAeroSample& S)
{
	TArray<FString> C;
	C.Reserve(88);
	C.Add(FString::Printf(TEXT("%.9f"), S.UniverseTimeSec));
	C.Add(QuoteField(S.Body));
	C.Add(QuoteField(S.VesselName));
	C.Add(QuoteField(S.VesselGuid));
	C.Add(FString::Printf(TEXT("%d"), S.Stage));
	C.Add(FString::Printf(TEXT("%.6f"), S.AltitudeM));
	C.Add(FString::Printf(TEXT("%.9g"), S.DensityKgM3));
	C.Add(FString::Printf(TEXT("%.9g"), S.PressurePa));
	C.Add(FString::Printf(TEXT("%.6f"), S.TemperatureK));
	C.Add(FString::Printf(TEXT("%.6f"), S.SoundSpeedMps));
	C.Add(FString::Printf(TEXT("%.9g"), S.SpeedMps));
	C.Add(FString::Printf(TEXT("%.9g"), S.Mach));
	C.Add(FString::Printf(TEXT("%.9g"), S.DynamicPressurePa));
	C.Add(FString::Printf(TEXT("%.6f"), S.AoaDeg));
	C.Add(FString::Printf(TEXT("%.6f"), S.SlipDeg));
	C.Add(FString::Printf(TEXT("%.6f"), S.MassKg));
	C.Add(FString::Printf(TEXT("%.6f"), S.FuelKg));
	C.Add(FString::Printf(TEXT("%.6f"), S.Throttle));
	C.Add(FString::Printf(TEXT("%.6f"), S.ThrustN));
	C.Add(FString::Printf(TEXT("%.6f"), S.DragN));
	C.Add(FString::Printf(TEXT("%.6f"), S.LiftN));
	C.Add(FString::Printf(TEXT("%.6f"), S.InducedDragN));
	C.Add(FString::Printf(TEXT("%.6f"), S.LoadN));
	C.Add(FString::Printf(TEXT("%.6f"), S.TorqueNm.X));
	C.Add(FString::Printf(TEXT("%.6f"), S.TorqueNm.Y));
	C.Add(FString::Printf(TEXT("%.6f"), S.TorqueNm.Z));
	C.Add(FString::Printf(TEXT("%.6f"), S.CenterOfPressureM.X));
	C.Add(FString::Printf(TEXT("%.6f"), S.CenterOfPressureM.Y));
	C.Add(FString::Printf(TEXT("%.6f"), S.CenterOfPressureM.Z));
	C.Add(FString::Printf(TEXT("%.9g"), S.Cd));
	C.Add(FString::Printf(TEXT("%.9g"), S.Cl));
	C.Add(FString::Printf(TEXT("%.9g"), S.Cm));
	C.Add(FString::Printf(TEXT("%.6f"), S.RefAreaM2));
	C.Add(FString::Printf(TEXT("%.6f"), S.RefDiameterM));
	C.Add(FString::Printf(TEXT("%d"), S.bLimited ? 1 : 0));

	// 35..49: attitude and real force vectors (vessel-local).
	C.Add(FString::Printf(TEXT("%.9g"), S.AngularVelocityLocalRad.X));
	C.Add(FString::Printf(TEXT("%.9g"), S.AngularVelocityLocalRad.Y));
	C.Add(FString::Printf(TEXT("%.9g"), S.AngularVelocityLocalRad.Z));
	C.Add(FString::Printf(TEXT("%.9g"), S.DragDirLocal.X));
	C.Add(FString::Printf(TEXT("%.9g"), S.DragDirLocal.Y));
	C.Add(FString::Printf(TEXT("%.9g"), S.DragDirLocal.Z));
	C.Add(FString::Printf(TEXT("%.9g"), S.LiftDirLocal.X));
	C.Add(FString::Printf(TEXT("%.9g"), S.LiftDirLocal.Y));
	C.Add(FString::Printf(TEXT("%.9g"), S.LiftDirLocal.Z));
	C.Add(FString::Printf(TEXT("%.9g"), S.DragForceLocalN.X));
	C.Add(FString::Printf(TEXT("%.9g"), S.DragForceLocalN.Y));
	C.Add(FString::Printf(TEXT("%.9g"), S.DragForceLocalN.Z));
	C.Add(FString::Printf(TEXT("%.9g"), S.LiftForceLocalN.X));
	C.Add(FString::Printf(TEXT("%.9g"), S.LiftForceLocalN.Y));
	C.Add(FString::Printf(TEXT("%.9g"), S.LiftForceLocalN.Z));

	// 50..60: orbit, vertical speed, stage fuel, mass distribution summary.
	C.Add(FString::Printf(TEXT("%.6f"), S.VerticalSpeedMps));
	C.Add(FString::Printf(TEXT("%.6f"), S.ApoapsisM));
	C.Add(FString::Printf(TEXT("%.6f"), S.PeriapsisM));
	C.Add(FString::Printf(TEXT("%.9g"), S.Eccentricity));
	C.Add(FString::Printf(TEXT("%.6f"), S.InclinationDeg));
	C.Add(FString::Printf(TEXT("%d"), S.bOrbitBound ? 1 : 0));
	C.Add(FString::Printf(TEXT("%.6f"), S.CurrentStageFuelKg));
	C.Add(FString::Printf(TEXT("%.6f"), S.CurrentStageFuelCapacityKg));
	C.Add(JoinFixed6(S.StageFuelKg));
	C.Add(FString::Printf(TEXT("%.6f"), S.MassNonFuelKg));
	C.Add(FString::Printf(TEXT("%.6f"), S.PayloadMassKg));

	// 61..72: thermal summary.
	C.Add(FString::Printf(TEXT("%.6f"), S.HottestShieldK));
	C.Add(FString::Printf(TEXT("%.9g"), S.PeakFluxWm2));
	C.Add(FString::Printf(TEXT("%.6f"), S.TotalLossKg));
	C.Add(FString::Printf(TEXT("%.9g"), S.AblatorFraction));
	C.Add(FString::Printf(TEXT("%.9g"), S.ShieldCoverage));
	C.Add(FString::Printf(TEXT("%.6f"), S.CriticalK));
	C.Add(FString::Printf(TEXT("%.6f"), S.LimitK));
	C.Add(QuoteField(S.CriticalPartId));
	C.Add(FString::Printf(TEXT("%.9g"), S.CriticalShieldProtection01));
	C.Add(FString::Printf(TEXT("%d"), S.bChuteTooHot ? 1 : 0));
	C.Add(FString::Printf(TEXT("%.9g"), S.HeatFluxWm2));
	C.Add(FString::Printf(TEXT("%.6f"), S.HeatTempK));

	// 73..75: structure.
	C.Add(FString::Printf(TEXT("%.6f"), S.MinJointStrengthN));
	C.Add(FString::Printf(TEXT("%.9g"), S.JointUtilization));
	C.Add(FString::Printf(TEXT("%d"), S.DamagedJointCount));

	// 76..84: per-part layers in AeroParts order.
	C.Add(JoinStrings(S.PartIds));
	C.Add(JoinFixed2(S.PartTemperatureK));
	C.Add(JoinSixG(S.PartAblatedKg));
	C.Add(JoinFixed2(S.PartLimitK));
	C.Add(JoinFixed2(S.PartCoreK));
	C.Add(JoinSixG(S.PartMassKg));
	C.Add(JoinSixG(S.PartFuelKg));
	C.Add(JoinVectors(S.PartForcesN));
	C.Add(JoinVectors(S.PartPointsM));
	C.Add(FString::Printf(TEXT("%.9g"), S.RawForceN));
	C.Add(FString::Printf(TEXT("%.9g"), S.RawTorqueNm));
	C.Add(FString::Printf(TEXT("%.9g"), S.AppliedScale));
	// 88: modeled airframe component loads: name:fx:fy:fz:px:py:pz:cl per component.
	{
		TArray<FString> Items;
		Items.Reserve(S.AircraftCompNames.Num());
		for (int32 I = 0; I < S.AircraftCompNames.Num(); ++I)
		{
			const FVector F = S.AircraftCompForcesN.IsValidIndex(I) ? S.AircraftCompForcesN[I] : FVector::ZeroVector;
			const FVector P = S.AircraftCompPointsM.IsValidIndex(I) ? S.AircraftCompPointsM[I] : FVector::ZeroVector;
			const double Cl = S.AircraftCompCl.IsValidIndex(I) ? S.AircraftCompCl[I] : 0.0;
			Items.Add(FString::Printf(TEXT("%s:%.6g:%.6g:%.6g:%.6g:%.6g:%.6g:%.4f"),
				*S.AircraftCompNames[I], F.X, F.Y, F.Z, P.X, P.Y, P.Z, Cl));
		}
		C.Add(JoinStrings(Items));
	}
	return FString::Join(C, TEXT(",")) + TEXT("\n");
}

FString UCosmFlightAeroRecorder::PartsCsvHeader()
{
	return TEXT("vessel_stage,com_x_m,com_y_m,com_z_m,name,part_stage,rel_x_m,rel_y_m,rel_z_m,")
		TEXT("dim_x_m,dim_y_m,dim_z_m,qx,qy,qz,qw,wing_area_m2,top_diameter_m,flags,")
		TEXT("parent_name,component_kind,component_index\n");
}

FString UCosmFlightAeroRecorder::FormatPartRow(int32 VesselStage, const FVector& ComM, const FCosmAeroPart& P, const FString& PartName)
{
	const int32 Flags = (P.bRound ? 1 : 0) | (P.bCone ? 2 : 0) | (P.bHeatShield ? 4 : 0)
		| (P.WingAreaM2 > 0.0 ? 8 : 0) | (P.ParachuteAreaM2 > 0.0 ? 16 : 0);
	return FString::Printf(
		TEXT("%d,%.6f,%.6f,%.6f,%s,%d,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.9g,%.9g,%.9g,%.9g,%.6f,%.6f,%d,,\n"),
		VesselStage, ComM.X, ComM.Y, ComM.Z, *QuoteField(PartName), P.Stage,
		P.RelPosM.X, P.RelPosM.Y, P.RelPosM.Z, P.DimsM.X, P.DimsM.Y, P.DimsM.Z,
		P.Orientation.X, P.Orientation.Y, P.Orientation.Z, P.Orientation.W,
		P.WingAreaM2, P.TopDiameterM, Flags);
}

FString UCosmFlightAeroRecorder::FormatComponentRow(int32 VesselStage, const FVector& ComM,
	const FCosmAeroPart& P, const FCosmAirframeComponent& C, const FString& ParentName, int32 ComponentIndex)
{
	const int32 Flags = 32; // airframe component row
	const FVector WorldCenter = P.RelPosM + P.Orientation.RotateVector(C.CenterM);
	const FQuat WorldQuat = P.Orientation * C.Orientation;
	return FString::Printf(
		TEXT("%d,%.6f,%.6f,%.6f,%s,%d,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.9g,%.9g,%.9g,%.9g,%.6f,%.6f,%d,%s,%d,%d\n"),
		VesselStage, ComM.X, ComM.Y, ComM.Z, *QuoteField(C.Name.ToString()), P.Stage,
		WorldCenter.X, WorldCenter.Y, WorldCenter.Z, C.SizeM.X, C.SizeM.Y, C.SizeM.Z,
		WorldQuat.X, WorldQuat.Y, WorldQuat.Z, WorldQuat.W,
		C.AreaM2, 0.0, Flags, *QuoteField(ParentName), static_cast<int32>(C.Kind), ComponentIndex);
}

FString UCosmFlightAeroRecorder::FormatPartsRows(const AVessel& Vessel, int32 VesselStage)
{
	const UVesselDefinition* Def = Vessel.GetVesselDefinition();
	const FVector Com = Vessel.GetCenterOfMassLocalM();
	FString Out;
	Out.Reserve(Vessel.AeroParts.Num() * 220);
	for (const FCosmAeroPart& P : Vessel.AeroParts)
	{
		FString Name;
		if (Def && Def->Parts.IsValidIndex(P.DefinitionIndex) && Def->Parts[P.DefinitionIndex].Part)
		{
			Name = Def->Parts[P.DefinitionIndex].Part->PartId.ToString();
		}
		if (Name.IsEmpty()) { Name = FString::Printf(TEXT("part_%d"), P.DefinitionIndex + 1); }
		Out += FormatPartRow(VesselStage, Com, P, Name);
		if (P.bAircraft && P.Aircraft.Components.Num() > 0)
		{
			for (int32 I = 0; I < P.Aircraft.Components.Num(); ++I)
			{
				Out += FormatComponentRow(VesselStage, Com, P, P.Aircraft.Components[I], Name, I);
			}
		}
	}
	return Out;
}

void UCosmFlightAeroRecorder::MeasureReference(const TArray<FCosmAeroPart>& Parts, double& OutAreaM2, double& OutDiameterM)
{
	OutAreaM2 = 0.0;
	OutDiameterM = 0.0;
	for (const FCosmAeroPart& P : Parts)
	{
		if (P.WingAreaM2 <= 0.0)
		{
			OutDiameterM = FMath::Max3(OutDiameterM, P.DimsM.X, P.DimsM.Y);
		}
	}
	if (OutDiameterM > 0.0)
	{
		OutAreaM2 = UE_DOUBLE_PI * OutDiameterM * OutDiameterM * 0.25;
		return;
	}
	for (const FCosmAeroPart& P : Parts) { OutAreaM2 += P.WingAreaM2; }
	OutDiameterM = FMath::Sqrt(4.0 * OutAreaM2 / UE_DOUBLE_PI);
}

bool UCosmFlightAeroRecorder::BuildSample(const AVessel& Vessel, FCosmFlightAeroSample& Out)
{
	const UWorld* World = Vessel.GetWorld();
	const UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!Orbit) { return false; }
	const FCosmBodyHandle Frame = Vessel.GetVelocityReferenceBody();
	const double Epoch = Vessel.GetStateUniverseTimeSec();
	FCosmBodyInfo Body;
	FVector PositionRelM, VelocityRelMps;
	if (Epoch < 0.0 || !Orbit->GetBodyInfoAtTime(Frame, Epoch, Body)
		|| !Vessel.GetBodyRelativeState(Frame, PositionRelM, VelocityRelMps))
	{
		return false;
	}
	Out = FCosmFlightAeroSample();
	Out.UniverseTimeSec = Epoch;
	Out.Body = Body.Name.ToString();
	Out.VesselName = Vessel.GetName();
	Out.VesselGuid = Vessel.GetPersistentId().ToString();
	Out.Stage = Vessel.GetCurrentStage();
	Out.AltitudeM = PositionRelM.Size() - Body.SurfaceRadiusM;
	const FCosmAirSample Air = Body.SampleAir(Out.AltitudeM);
	Out.DensityKgM3 = Air.DensityKgM3;
	Out.PressurePa = Air.PressurePa;
	Out.TemperatureK = Air.TemperatureK;
	Out.SoundSpeedMps = Air.SoundSpeedMps;
	const FCosmAeroResult& Aero = Vessel.LastAero;
	Out.SpeedMps = Aero.SpeedMps;
	Out.Mach = Aero.Mach;
	Out.DynamicPressurePa = Aero.DynamicPressurePa;
	Out.AoaDeg = Aero.AngleOfAttackDeg;
	Out.SlipDeg = Aero.SlipDeg;
	Out.MassKg = Vessel.GetWetMassKg();
	Out.FuelKg = Vessel.GetFuelKg();
	Out.Throttle = Vessel.GetThrottle();
	Out.ThrustN = Vessel.GetLastAppliedThrustN();
	Out.DragN = Aero.DragN;
	Out.LiftN = Aero.LiftN;
	Out.InducedDragN = Aero.InducedDragN;
	Out.LoadN = Aero.LoadN;
	Out.TorqueNm = Aero.TorqueLocalNm;
	Out.CenterOfPressureM = Aero.CenterOfPressureLocalM;
	Out.bLimited = Aero.bLimited;
	Out.RawForceN = Aero.RawForceLocalN.Size();
	Out.RawTorqueNm = Aero.RawTorqueLocalNm.Size();
	Out.AppliedScale = Aero.AppliedScale;
	Out.AngularVelocityLocalRad = Vessel.GetAngularVelocityLocalRad();
	Out.DragDirLocal = Aero.DragDirLocal;
	Out.LiftDirLocal = Aero.LiftDirLocal;
	Out.DragForceLocalN = Aero.DragForceLocalN;
	Out.LiftForceLocalN = Aero.LiftForceLocalN;

	// Orbit, vertical speed and propellant/mass distribution.
	const double RadiusM = PositionRelM.Size();
	Out.VerticalSpeedMps = RadiusM > 1.0 ? FVector::DotProduct(VelocityRelMps, PositionRelM / RadiusM) : 0.0;
	FOrbitalElements Elements;
	FCosmBodyHandle Parent;
	if (Vessel.GetOrbitElements(Elements, Parent) && Parent == Frame
		&& Elements.SemiMajorAxisM > 0.0 && Elements.Eccentricity >= 0.0 && Elements.Eccentricity < 1.0)
	{
		Out.bOrbitBound = true;
		Out.ApoapsisM = Elements.SemiMajorAxisM * (1.0 + Elements.Eccentricity) - Body.SurfaceRadiusM;
		Out.PeriapsisM = Elements.SemiMajorAxisM * (1.0 - Elements.Eccentricity) - Body.SurfaceRadiusM;
		Out.Eccentricity = Elements.Eccentricity;
		Out.InclinationDeg = Elements.InclinationDeg;
	}
	Out.CurrentStageFuelKg = Vessel.GetCurrentStageFuelKg();
	Out.CurrentStageFuelCapacityKg = Vessel.GetCurrentStageFuelCapacityKg();
	Out.StageFuelKg = Vessel.GetStageFuelKgArray();
	Out.MassNonFuelKg = FMath::Max(0.0, Out.MassKg - Out.FuelKg);
	Out.PayloadMassKg = Vessel.GetPayloadMassKg();

	// Thermal summary and per-part temperatures/ablation in AeroParts order.
	const FCosmVesselThermal& Thermal = Vessel.GetThermal();
	Out.HottestShieldK = Thermal.HottestShieldK;
	Out.PeakFluxWm2 = Thermal.PeakFluxWm2;
	Out.TotalLossKg = Thermal.TotalLossKg;
	Out.AblatorFraction = Thermal.AblatorFraction();
	Out.ShieldCoverage = Thermal.ShieldCoverage();
	Out.CriticalK = Thermal.CriticalK;
	Out.LimitK = Thermal.LimitK;
	Out.CriticalShieldProtection01 = Thermal.CriticalShieldProtection01;
	Out.CriticalPartId = Thermal.CriticalPartId.ToString();
	Out.bChuteTooHot = Thermal.bChuteTooHot;
	Out.HeatFluxWm2 = Vessel.HeatFluxWm2;
	Out.HeatTempK = Vessel.HeatTempK;

	// Structure summary.
	Out.MinJointStrengthN = Aero.MinJointStrengthN;
	Out.JointUtilization = Vessel.GetLastJointUtilization();
	Out.DamagedJointCount = Vessel.GetDamagedJointCount();

	// Per-part layers. Thermal states follow AeroParts by construction; force
	// arrays are the last in-atmosphere SolveParts cache, and must not leak a
	// previous step's loads after a vacuum/sleep reset.
	const TArray<FCosmPartHeat>& HeatParts = Thermal.Parts();
	const TArray<FVector>& CachedForces = Vessel.GetLastAeroForcesLocalN();
	const TArray<FVector>& CachedPoints = Vessel.GetLastAeroPointsLocalM();
	const TArray<FCosmPartMassState>& MassStates = Vessel.GetPartMassStates();
	const UVesselDefinition* Def = Vessel.GetVesselDefinition();
	const bool bUseCachedLoads = Aero.DensityKgM3 > 0.0;
	const int32 NumParts = Vessel.AeroParts.Num();
	Out.PartIds.Reserve(NumParts);
	Out.PartTemperatureK.Reserve(NumParts);
	Out.PartAblatedKg.Reserve(NumParts);
	Out.PartLimitK.Reserve(NumParts);
	Out.PartCoreK.Reserve(NumParts);
	Out.PartMassKg.Reserve(NumParts);
	Out.PartFuelKg.Reserve(NumParts);
	Out.PartForcesN.Reserve(NumParts);
	Out.PartPointsM.Reserve(NumParts);
	for (int32 I = 0; I < NumParts; ++I)
	{
		const FCosmAeroPart& P = Vessel.AeroParts[I];
		FString PartId;
		double TempK = 300.0;
		double AblatedKg = 0.0;
		double CoreK = -1.0;
		if (HeatParts.IsValidIndex(I))
		{
			PartId = HeatParts[I].PartId.ToString();
			TempK = HeatParts[I].TemperatureK;
			AblatedKg = HeatParts[I].AblatedKg;
			CoreK = HeatParts[I].CoreTemperatureK;
		}
		else if (Def && Def->Parts.IsValidIndex(P.DefinitionIndex) && Def->Parts[P.DefinitionIndex].Part)
		{
			PartId = Def->Parts[P.DefinitionIndex].Part->PartId.ToString();
		}
		if (PartId.IsEmpty()) { PartId = FString::Printf(TEXT("part_%d"), P.DefinitionIndex + 1); }
		double LimitK = 1500.0;
		if (Def && Def->Parts.IsValidIndex(P.DefinitionIndex) && Def->Parts[P.DefinitionIndex].Part)
		{
			LimitK = Def->Parts[P.DefinitionIndex].Part->MaxTemperatureK;
		}
		double MassKg = 0.0;
		double PartFuelKg = 0.0;
		for (const FCosmPartMassState& State : MassStates)
		{
			if (State.DefinitionIndex == P.DefinitionIndex)
			{
				MassKg = State.MassKg;
				PartFuelKg = State.FuelKg;
				break;
			}
		}
		const FVector ForceN = (bUseCachedLoads && CachedForces.IsValidIndex(I)) ? CachedForces[I] : FVector::ZeroVector;
		const FVector PointM = CachedPoints.IsValidIndex(I) ? CachedPoints[I] : P.RelPosM;
		Out.PartIds.Add(PartId);
		Out.PartTemperatureK.Add(TempK);
		Out.PartAblatedKg.Add(AblatedKg);
		Out.PartLimitK.Add(LimitK);
		Out.PartCoreK.Add(CoreK);
		Out.PartMassKg.Add(MassKg);
		Out.PartFuelKg.Add(PartFuelKg);
		Out.PartForcesN.Add(ForceN);
		Out.PartPointsM.Add(PointM);
	}
	// Distributed airframe component loads (vessel-local, raw after limiter scale).
	if (bUseCachedLoads)
	{
		const TArray<FCosmAeroComponentLoad>& CompLoads = Vessel.GetLastAircraftComponentLoads();
		Out.AircraftCompNames.Reserve(CompLoads.Num());
		Out.AircraftCompForcesN.Reserve(CompLoads.Num());
		Out.AircraftCompPointsM.Reserve(CompLoads.Num());
		Out.AircraftCompCl.Reserve(CompLoads.Num());
		for (const FCosmAeroComponentLoad& Load : CompLoads)
		{
			Out.AircraftCompNames.Add(Load.Name.ToString());
			Out.AircraftCompForcesN.Add(Load.ForceLocalN);
			Out.AircraftCompPointsM.Add(Load.PointLocalM);
			Out.AircraftCompCl.Add(Load.LocalCl);
		}
	}

	MeasureReference(Vessel.AeroParts, Out.RefAreaM2, Out.RefDiameterM);
	const double QA = Out.DynamicPressurePa * Out.RefAreaM2;
	if (QA > 0.0)
	{
		Out.Cd = Out.DragN / QA;
		Out.Cl = Out.LiftN / QA;
		Out.Cm = Out.RefDiameterM > 0.0 ? Out.TorqueNm.Y / (QA * Out.RefDiameterM) : 0.0;
	}
	return true;
}

void UCosmFlightAeroRecorder::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	if (UCosmTimeSubsystem* Time = Collection.InitializeDependency<UCosmTimeSubsystem>())
	{
		Time->OnStepAdvanced().AddUObject(this, &ThisClass::OnStep);
	}
}

void UCosmFlightAeroRecorder::Deinitialize()
{
	if (UWorld* World = GetWorld())
	{
		if (UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>())
		{
			Time->OnStepAdvanced().RemoveAll(this);
		}
	}
	FlushAndWait();
	Super::Deinitialize();
}

bool UCosmFlightAeroRecorder::EnsureFile()
{
	if (!OutputPath.IsEmpty()) { return true; }
	const FString Directory = FPaths::ProjectSavedDir() / TEXT("AeroLab/Flight");
	IFileManager::Get().MakeDirectory(*Directory, true);
	const FString Stamp = FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S-%s"));
	OutputPath = Directory / FString::Printf(TEXT("flight-aero-%s.csv"), *Stamp);
	const bool bOk = FFileHelper::SaveStringToFile(CsvHeader(), *OutputPath,
		FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	if (!bOk)
	{
		OutputPath.Reset();
		PartsPath.Reset();
		return false;
	}
	PartsPath = OutputPath.LeftChop(4) + TEXT(".parts.csv");
	GeometryVesselStage = INDEX_NONE;
	GeometrySignature = 0;
	UE_LOG(LogTemp, Display, TEXT("AeroRecorder: recording aerodynamic data to %s"), *OutputPath);
	return true;
}

uint32 UCosmFlightAeroRecorder::ComputeGeometrySignature(const AVessel& Vessel)
{
	// Identity of the displayed geometry: vessel + active aero layout. A stage
	// change with the same layout can append another vessel_stage block to the
	// sidecar, but switching vessels or changing parts must replace the stale
	// sidecar so live monitors never combine new samples with old geometry.
	FString Key = Vessel.GetPersistentId().ToString();
	for (const FCosmAeroPart& P : Vessel.AeroParts)
	{
		Key += FString::Printf(TEXT("|%d,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.4f,%.4f,%d"),
			P.DefinitionIndex, P.RelPosM.X, P.RelPosM.Y, P.RelPosM.Z,
			P.DimsM.X, P.DimsM.Y, P.DimsM.Z,
			P.Orientation.X, P.Orientation.Y, P.Orientation.Z, P.Orientation.W,
			P.WingAreaM2, P.TopDiameterM, P.Stage);
	}
	return FCrc::StrCrc32(*Key);
}

bool UCosmFlightAeroRecorder::WriteGeometry(const AVessel& Vessel, int32 Stage, bool bRewrite)
{
	if (PartsPath.IsEmpty()) { return false; }
	const bool bNew = !IFileManager::Get().FileExists(*PartsPath);
	const bool bReplace = bNew || bRewrite;
	FString Text = bReplace ? PartsCsvHeader() : FString();
	Text += FormatPartsRows(Vessel, Stage);
	const bool bOk = FFileHelper::SaveStringToFile(Text, *PartsPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
		&IFileManager::Get(), bReplace ? FILEWRITE_None : FILEWRITE_Append);
	if (bOk)
	{
		GeometryVesselStage = Stage;
		UE_LOG(LogTemp, Display, TEXT("AeroRecorder: vessel geometry stage %d (%d parts) %s %s"),
			Stage, Vessel.AeroParts.Num(), bReplace ? TEXT("written to") : TEXT("appended to"), *PartsPath);
	}
	return bOk;
}

bool UCosmFlightAeroRecorder::Record(const AVessel& Vessel)
{
	FCosmFlightAeroSample Sample;
	if (!BuildSample(Vessel, Sample)) { return false; }
	if (!EnsureFile()) { return false; }
	const int32 Stage = Vessel.GetCurrentStage();
	const uint32 Signature = ComputeGeometrySignature(Vessel);
	const bool bLayoutChanged = Signature != GeometrySignature;
	if (bLayoutChanged || Stage != GeometryVesselStage)
	{
		// A replaced sidecar is rewritten from scratch; a new stage of the
		// same vessel layout appends so historical stages remain resolvable.
		if (WriteGeometry(Vessel, Stage, bLayoutChanged))
		{
			GeometrySignature = Signature;
		}
	}
	Pending += FormatCsvRow(Sample);
	RowsWritten++;
	LastSampleEpoch = Sample.UniverseTimeSec;
	const double Wall = FPlatformTime::Seconds();
	if (Pending.Len() > 8192 || Wall - LastFlushWall > 0.5) { Flush(); }
	return true;
}

void UCosmFlightAeroRecorder::Flush()
{
	if (Pending.IsEmpty() || OutputPath.IsEmpty()) { return; }
	if (WriteTask.IsValid())
	{
		if (!WriteTask.IsReady())
		{
			// Keep buffering while the worker owns the previous append; dropped
			// only if the disk stalls for an extreme amount of time.
			if (Pending.Len() > 4 * 1024 * 1024) { Pending.Reset(); }
			return;
		}
		WriteTask.Wait();
		WriteTask = TFuture<void>();
	}
	FString Text = MoveTemp(Pending);
	Pending.Reset();
	FString Path = OutputPath;
	LastFlushWall = FPlatformTime::Seconds();
	WriteTask = Async(EAsyncExecution::ThreadPool,
		[Path = MoveTemp(Path), Text = MoveTemp(Text)]()
		{
			FFileHelper::SaveStringToFile(Text, *Path,
				FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
				&IFileManager::Get(), FILEWRITE_Append);
		});
}

void UCosmFlightAeroRecorder::FlushAndWait()
{
	if (WriteTask.IsValid())
	{
		WriteTask.Wait();
		WriteTask = TFuture<void>();
	}
	if (Pending.IsEmpty() || OutputPath.IsEmpty()) { return; }
	const FString Text = MoveTemp(Pending);
	Pending.Reset();
	FFileHelper::SaveStringToFile(Text, *OutputPath,
		FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
		&IFileManager::Get(), FILEWRITE_Append);
	LastFlushWall = FPlatformTime::Seconds();
}

void UCosmFlightAeroRecorder::OnStep(const FCosmSimulationStep& Step)
{
	if (CVarAeroRecord.GetValueOnGameThread() == 0) { return; }
	UWorld* World = GetWorld();
	ACosmPlayerController* PC = World ? Cast<ACosmPlayerController>(World->GetFirstPlayerController()) : nullptr;
	AVessel* Vessel = PC ? PC->GetVizVessel() : nullptr;
	if (!Vessel || Vessel->IsOnRails() || Vessel->AeroParts.IsEmpty()) { return; }
	const int32 Hz = FMath::Clamp(CVarAeroRecordHz.GetValueOnGameThread(), 1, 120);
	const double Epoch = Vessel->GetStateUniverseTimeSec();
	if (Epoch - LastSampleEpoch < 1.0 / static_cast<double>(Hz) - 1.0e-6) { return; }
	Record(*Vessel);
}
