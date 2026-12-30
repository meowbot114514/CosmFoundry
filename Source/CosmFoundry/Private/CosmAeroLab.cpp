#include "CosmAeroLab.h"
#include "CosmInertia.h"
#include "CosmPlanetTypes.h"
#include "CosmSystemLoader.h"
#include "CosmVesselAssembler.h"
#include "CosmVesselTypes.h"
#include "CosmVesselPartCatalog.h"

namespace CosmAeroLab
{
TArray<FCosmBodyInfo> LoadStandaloneBodies(UObject* Outer, const FString& SystemPath, FString* OutHomeName)
{
	TArray<FCosmBodyInfo> Result;
	TArray<FCosmSystemBodyDef> Defs;
	TArray<TObjectPtr<UPlanetDefinition>> Planets;
	FName Home;
	FString Error;
	if (!CosmSystemLoader::LoadSystem(Outer, SystemPath, Defs, Home, Planets, Error)) { return Result; }
	if (OutHomeName) { *OutHomeName = Home.ToString(); }
	for (const FCosmSystemBodyDef& Def : Defs)
	{
		const UPlanetDefinition* Planet = Def.PlanetDefinition;
		if (!Planet) { continue; }
		FCosmBodyInfo Info;
		Info.Name = Def.Name;
		Info.bHasSurface = true;
		Info.SurfaceRadiusM = Planet->RadiusMeters;
		Info.GM = Def.GMOverride > 0.0 ? Def.GMOverride : Planet->GetGM();
		Info.AtmosphereTopM = Planet->Atmosphere.bHasAtmosphere ? Planet->Atmosphere.TopAltitudeMeters : 0.0;
		Info.AtmosphereDensityKgM3 = Planet->Atmosphere.SeaLevelDensity;
		Info.AtmosphereScaleHeightM = Planet->Atmosphere.ScaleHeightMeters;
		Info.SeaLevelM = Planet->SeaLevelMeters;
		const double SeaTemperatureC = Planet->Atmosphere.bOverrideSeaLevelTemperature
			? Planet->Atmosphere.SeaLevelTemperatureC : Planet->BaseTemperatureC;
		Info.SeaTemperatureK = SeaTemperatureC + 273.15;
		Result.Add(Info);
	}
	return Result;
}

UVesselDefinition* MakeStandaloneCraft(UObject* Outer)
{
	FCosmVabConfig Config;
	Config.CraftName = TEXT("Foundry Launch Vehicle");
	Config.StageCount = 3;
	Config.BoosterCount = 0;
	Config.TankScale = 1;
	Config.CoreEngineCount = 1;
	Config.PayloadMassKg = 0.0;
	Config.StrutCount = 0;
	UVesselDefinition* Def = CosmVesselAssembler::CreateCatalogRocket(Outer, Config);
	if (!Def) { return nullptr; }
	// Mirror UCosmVabSubsystem::BuildDefaultCraft: pod instruments ride radially on the
	// command pod. Aero Lab only reads part geometry and mounting transforms.
	int32 PodIndex = INDEX_NONE;
	for (int32 I = 0; I < Def->Parts.Num(); ++I)
	{
		if (Def->Parts[I].Part && Def->Parts[I].Part->CrewCapacity > 0) { PodIndex = I; break; }
	}
	if (PodIndex != INDEX_NONE)
	{
		const FGuid ParentId = Def->Parts[PodIndex].Links.InstanceId;
		const int32 Stage = Def->Parts[PodIndex].Stage;
		const FVector PodLocation = Def->Parts[PodIndex].RelTransform.GetLocation();
		auto Mount = [&](const TCHAR* Id, const FVector& OffsetCm)
		{
			UPartDefinition* Part = CosmPartCatalog::CreatePart(Def, FName(Id));
			if (!Part) { return; }
			FCosmVesselPartInstance& Inst = Def->Parts.AddDefaulted_GetRef();
			Inst.Part = Part;
			Inst.Stage = Stage;
			Inst.Links.InstanceId = FGuid::NewGuid();
			Inst.Links.ParentId = ParentId;
			Inst.Links.ParentAttach = 1;
			Inst.RelTransform = FTransform(FQuat::Identity, PodLocation + OffsetCm);
		};
		Mount(TEXT("antenna_omni"), FVector(96, 0, 0));
		Mount(TEXT("battery_s"), FVector(-96, 0, 21));
		Mount(TEXT("battery_s"), FVector(-96, 0, -21));
		Mount(TEXT("thermo"), FVector(-96, 0, 0));
		Mount(TEXT("solar_s"), FVector(0, -108, 0));
		Mount(TEXT("solar_s"), FVector(0, 108, 0));
	}
	return Def;
}

UVesselDefinition* MakeReducerStack()
{
	auto* Stack = NewObject<UVesselDefinition>();
	double Z = 0.;
	int32 Stage = 0;
	for (const TCHAR* Id : {TEXT("tank_l"), TEXT("adapter_l"), TEXT("tank_m_short"), TEXT("adapter"),
		TEXT("tank_s_short"), TEXT("adapter_s"), TEXT("tank_tiny"), TEXT("nose_cone_s")})
	{
		auto* Part = CosmPartCatalog::CreatePart(Stack,FName(Id));
		if (!Part) { return nullptr; }
		auto& Mount = Stack->Parts.AddDefaulted_GetRef();
		Mount.Part = Part;
		Mount.Stage = Stage;
		Mount.RelTransform.SetLocation(FVector(0.,0.,100.*(Z+.5*Part->Physics.SizeM.Z)));
		Mount.RelTransform.SetScale3D(Part->GetVisualScaleM());
		Z += Part->Physics.SizeM.Z;
		// Reducers are the authored aero frusta (adapters); round rigid-body hull
		// proxies on tanks/cones do not change the staging fixture.
		if (Part->Physics.AeroUsesFrustum()) { ++Stage; }
	}
	return Stack;
}

void FTunnel::Evaluate(const UVesselDefinition& Craft, const FCosmBodyInfo& Body, const FSettings& Input)
{
	if (CachedStage != Input.Stage)
	{
		CachedStage = Input.Stage;
		CosmVesselAero::BuildParts(Craft, Input.Stage, Parts);
		Ids.Reset();
		Area = Diameter = 0.;
		bool bAircraft = false;
		double MacArea = 0.;
		for (const auto& P : Parts)
		{
			Ids.Add(Craft.Parts[P.DefinitionIndex].Part->PartId);
			if (P.bAircraft)
			{
				// Integrated aircraft normalize by wing area and mean aerodynamic chord:
				// Cd, Cl per WingAreaM2 and Cm / pitch margin per MAC.
				bAircraft = true;
				const double Wa = FMath::Max(P.WingAreaM2, .1);
				const double Mac = P.Aircraft.MACM > 0. ? P.Aircraft.MACM : FMath::Max(Wa / FMath::Max(P.DimsM.Y, .1), .1);
				Area += P.WingAreaM2;
				Diameter += Mac * Wa;
				MacArea += Wa;
				continue;
			}
			if (P.WingAreaM2 <= 0.) { Diameter = FMath::Max3(Diameter, P.DimsM.X, P.DimsM.Y); }
		}
		if (bAircraft) { Diameter = MacArea > 0. ? Diameter / MacArea : 0.; }
		else if (Diameter > 0.) { Area = UE_DOUBLE_PI * Diameter * Diameter * .25; }
		else
		{
			// A wing-only fixture uses planform area and equivalent circular diameter.
			for (const auto& P : Parts) { Area += P.WingAreaM2; }
			Diameter = FMath::Sqrt(4. * Area / UE_DOUBLE_PI);
		}
	}
	Center = FVector::ZeroVector;
	Mass = 0.;
	for (const auto& P : Parts)
	{
		const auto* Part = Craft.Parts[P.DefinitionIndex].Part.Get();
		const double Kg = P.DryMassKg + Part->Tank.CapacityKg * Input.Fuel * .01;
		Mass += Kg;
		Center += (P.RelPosM + P.Orientation.RotateVector(Part->Physics.CenterOfMassM)) * Kg;
	}
	if (Mass > 0.) { Center /= Mass; }
	Air = Body.SampleAir(Input.AltitudeKm * 1000.);
	Normal = FVector::ForwardVector.RotateAngleAxis(Input.Roll, FVector::UpVector);
	PitchAxis = FVector::CrossProduct(FVector::UpVector, Normal);
	FCosmAeroFlow Flow;
	Flow.CenterM = Center;
	Flow.SoundSpeedMps = Air.SoundSpeedMps;
	Flow.DensityKgM3 = Air.DensityKgM3;
	const double Cap = FMath::Max(1., Mass) * 12. * 9.80665;
	if (Input.bLimit) { Flow.MaxForceN = Cap; }
	const double Beta = FMath::DegreesToRadians(Input.Beta);
	auto Probe = [&](double Mach, double Alpha, bool bLedger)
	{
		const double A = FMath::DegreesToRadians(Alpha);
		const FVector Along = (FVector::UpVector * FMath::Cos(A) - Normal * FMath::Sin(A)) * FMath::Cos(Beta)
			+ PitchAxis * FMath::Sin(Beta);
		const FVector LiftAxis = Normal * FMath::Cos(A) + FVector::UpVector * FMath::Sin(A);
		Flow.VelocityMps = Along * (Mach * Air.SoundSpeedMps);
		const auto R = CosmVesselAero::SolveParts(Parts, Flow, bLedger ? &Forces : nullptr, bLedger ? &Points : nullptr);
		if (bLedger) { Direction = Along; Result = R; }
		FCoefficients C;
		const double QA = R.DynamicPressurePa * Area;
		if (QA > 0.)
		{
			C.Cd = R.DragN / QA;
			C.Cl = (R.LiftForceLocalN | LiftAxis) / QA;
			C.Cm = (R.TorqueLocalNm | PitchAxis) / (QA * Diameter);
		}
		return C;
	};
	// Small-angle derivative about zero incidence in the selected roll plane.
	// Use the unbounded forces so the limiter cannot mask a restoring moment.
	PitchMargin = CosmVesselAero::StaticMargin(Parts, Flow, Normal, Input.Mach, Diameter);
	Coeff = Probe(Input.Mach, Input.Alpha, true);
	bLimited = Result.bLimited;
	// The flight solver clears its ledger in vacuum. Keep the diagram and rows addressable.
	if (Forces.IsEmpty())
	{
		Forces.Init(FVector::ZeroVector, Parts.Num());
		for (const auto& P : Parts) { Points.Add(P.RelPosM); }
	}
	Order.Reset();
	for (int32 I = 0; I < Parts.Num(); ++I) { Order.Add(I); }
	Order.Sort([this](int32 A, int32 B)
	{
		const double X = Forces[A].SizeSquared(), Y = Forces[B].SizeSquared();
		return X == Y ? A < B : X > Y;
	});
	Drag.Reset(); Lift.Reset(); Pitch.Reset();
	if (Parts.IsEmpty() || Air.DensityKgM3 <= 0.) { return; }
	for (int32 I = 0; I <= 60; ++I)
	{
		double M = .05 * (I + 1);
		if (I > 40) { M = 2.05 + (I - 40) * .1975; }
		Drag.Emplace(M, Probe(M, Input.Alpha, false).Cd);
		if (Input.Mach > 0.)
		{
			const double A = I - 30.;
			const auto C = Probe(Input.Mach, A, false);
			Lift.Emplace(A, C.Cl);
			Pitch.Emplace(A, C.Cm);
		}
	}
}

// Fixed freestream, with the assembled wet body released from rest about its CM.
// Integrate Euler's equation in body axes; Q maps body axes to the initial frame.
FResponse FTunnel::Release(const UVesselDefinition& Craft, const FSettings& Input, int32 Hz) const
{
	FResponse Trace;
	if (Result.DynamicPressurePa <= 0. || Parts.IsEmpty() || Mass <= 0. || Hz < 1) { return Trace; }
	FCosmInertiaTensor Inertia;
	for (const auto& P : Parts)
	{
		const auto* Part = Craft.Parts[P.DefinitionIndex].Part.Get();
		const double Kg = P.DryMassKg + Part->Tank.CapacityKg * Input.Fuel * .01;
		const auto& Physics = Part->Physics;
		Inertia.Add(FCosmInertiaTensor::FromDiagonal(Physics.GetInertiaPerKgM2()*Kg).RotatedBy(P.Orientation));
		Inertia.AddParallelAxis(Kg,P.RelPosM + P.Orientation.RotateVector(Physics.CenterOfMassM) - Center);
	}
	const auto Inv = Inertia.Inverse();
	FCosmAeroFlow Flow;
	Flow.CenterM = Center;
	Flow.SoundSpeedMps = Air.SoundSpeedMps;
	Flow.DensityKgM3 = Air.DensityKgM3;
	if (Input.bLimit) { Flow.MaxForceN = FMath::Max(1.,Mass)*12.*9.80665; }
	auto Accel = [&](const FQuat& Q, const FVector& Omega)
	{
		Flow.VelocityMps = Q.UnrotateVector(Direction)*Result.SpeedMps;
		Flow.AngularRadPerSec = Omega;
		const FVector Moment = CosmVesselAero::SolveParts(Parts, Flow).TorqueLocalNm;
		return Inv.Multiply(Moment - FVector::CrossProduct(Omega,Inertia.Multiply(Omega)));
	};
	auto Advance = [](FQuat Q, const FVector& Omega, double Dt)
	{
		const double Speed = Omega.Size();
		return Speed > 1.e-10 ? (Q*FQuat(Omega/Speed,Speed*Dt)).GetNormalized() : Q;
	};
	FQuat Q = FQuat::Identity;
	FVector W = FVector::ZeroVector;
	const double Dt = 1./Hz;
	for (int32 I=0; I<=5*Hz; ++I)
	{
		const FVector U = Q.UnrotateVector(Direction);
		const double A = FMath::RadiansToDegrees(FMath::Atan2(-(U | Normal),U.Z));
		const double Prior = Trace.Alpha.IsEmpty() ? Input.Alpha : Trace.Alpha.Last().Y;
		Trace.Alpha.Emplace(I*Dt,Prior+FMath::UnwindDegrees(A-Prior));
		Trace.Attitude.Add(Q);
		Trace.Omega.Add(W);
		Trace.Slip.Emplace(I*Dt,FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(U | PitchAxis,-1.,1.))));
		Trace.Rate.Emplace(I*Dt,FMath::RadiansToDegrees(W.Size()));
		if (I == 5*Hz) { break; }
		const FVector Half = W + Accel(Q,W)*(.5*Dt);
		if (Half.ContainsNaN() || Half.Size()*Dt > .15) { Trace.bStopped = true; break; }
		W += Accel(Advance(Q,W,.5*Dt),Half)*Dt;
		if (W.ContainsNaN() || W.Size()*Dt > .15) { Trace.bStopped = true; break; }
		Q = Advance(Q,Half,Dt);
	}
	return Trace;
}

// Called on a copy of the initial tunnel. Keep the original sweep and export intact.
void FTunnel::ReadSample(const FResponse& Trace, int32 Index, const FSettings& Input)
{
	if (!Trace.Attitude.IsValidIndex(Index)) { return; }
	Direction = Trace.Attitude[Index].UnrotateVector(Direction);
	FCosmAeroFlow Flow;
	Flow.CenterM = Center;
	Flow.AngularRadPerSec = Trace.Omega[Index];
	Flow.DensityKgM3 = Air.DensityKgM3;
	Flow.SoundSpeedMps = Air.SoundSpeedMps;
	Flow.VelocityMps = Direction * Result.SpeedMps;
	if (Input.bLimit) { Flow.MaxForceN = FMath::Max(Mass,1.)*12.*9.80665; }
	Result = CosmVesselAero::SolveParts(Parts,Flow,&Forces,&Points);
	bLimited = Result.bLimited;
	Order.Sort([this](int32 I,int32 J){ return Forces[I].SizeSquared()>Forces[J].SizeSquared(); });
	const double QA = Result.DynamicPressurePa * Area;
	if (QA > 0.)
	{
		const double A=FMath::DegreesToRadians(Trace.Alpha[Index].Y);
		const FVector LiftAxis = Normal * FMath::Cos(A) + FVector::UpVector * FMath::Sin(A);
		Coeff.Cd = Result.DragN / QA;
		Coeff.Cl = (Result.LiftForceLocalN | LiftAxis) / QA;
		Coeff.Cm = (Result.TorqueLocalNm | PitchAxis) / (QA * Diameter);
	}
}

FString FTunnel::Csv(const FCosmBodyInfo& Body, const FSettings& Input) const
{
	FString S = FString::Printf(TEXT("body,alt_km,mach,alpha_deg,beta_deg,roll_deg,stage,fuel_pct,limit_enabled,kg,q_pa,area_m2,diameter_m\n%s,%.6g,%.6g,%.6g,%.6g,%.6g,%d,%.6g,%d,%.9g,%.9g,%.9g,%.9g\n"),
		*Body.Name.ToString(), Input.AltitudeKm, Input.Mach, Input.Alpha, Input.Beta, Input.Roll, Input.Stage+1, Input.Fuel,
		int32(Input.bLimit), Mass, Result.DynamicPressurePa, Area, Diameter);
	S += TEXT("\ncm_x_m,cm_y_m,cm_z_m,drag_n,lift_n,tx_nm,ty_nm,tz_nm,limited,airspeed_mps,density_kg_m3,sound_mps,raw_force_n,raw_torque_nm,applied_scale\n");
	S += FString::Printf(TEXT("%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%d,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g\n"),
		Center.X, Center.Y, Center.Z, Result.DragN, Result.LiftN, Result.TorqueLocalNm.X, Result.TorqueLocalNm.Y,
		Result.TorqueLocalNm.Z, int32(bLimited), Result.SpeedMps, Air.DensityKgM3, Air.SoundSpeedMps,
		Result.RawForceLocalN.Size(), Result.RawTorqueLocalNm.Size(), Result.AppliedScale);
	if (Result.DynamicPressurePa > 0. && Area > 0.)
	{
		S += FString::Printf(TEXT("\ncd,cl,cm,pitch_margin_d\n%.9g,%.9g,%.9g,%s\n"), Coeff.Cd, Coeff.Cl, Coeff.Cm,
			PitchMargin.IsSet() ? *FString::Printf(TEXT("%.9g"), PitchMargin.GetValue()) : TEXT(""));
	}
	S += TEXT("\nindex,part,stage,exposure,fx_n,fy_n,fz_n,px_m,py_m,pz_m,tx_nm,ty_nm,tz_nm\n");
	for (int32 I : Order)
	{
		const auto& P = Parts[I];
		const FVector F = Forces[I], X = Points[I], T = FVector::CrossProduct(X-Center,F);
		S += FString::Printf(TEXT("%d,%s,%d,%.6g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g\n"),
			P.DefinitionIndex+1, *Ids[I].ToString(), P.Stage+1, P.Exposure(Direction), F.X,F.Y,F.Z,X.X,X.Y,X.Z,T.X,T.Y,T.Z);
	}
	S += TEXT("\nmach,cd\n");
	for (const auto& P : Drag) { S += FString::Printf(TEXT("%.6g,%.9g\n"), P.X, P.Y); }
	S += TEXT("\nalpha_deg,cl,cm\n");
	for (int32 I = 0; I < Lift.Num(); ++I) { S += FString::Printf(TEXT("%.6g,%.9g,%.9g\n"), Lift[I].X,Lift[I].Y,Pitch[I].Y); }
	return S;
}
}
