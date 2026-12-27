#include "CosmVesselThermal.h"

#include "CosmAtmosphere.h"
#include "CosmRecovery.h"
#include "CosmStructure.h"
#include "CosmThermalEnvironment.h"
#include "CosmVesselAero.h"
#include "CosmVesselTypes.h"

namespace
{
	constexpr double Sigma = 5.670374419e-8;
	constexpr double SpaceK = 3.0;

	double SkinCapacity(const UPartDefinition& Part)
	{
		if (Part.SkinCapacityJPerM2K > 0.0) { return FMath::Max(1000.0, Part.SkinCapacityJPerM2K); }
		if (Part.bHeatShield) { return 26000.0; }
		if (Part.bParachute) { return 12500.0; }
		if (Part.bIsCommand) { return 20000.0; }
		return Part.Engine.MaxThrustN > 0.0 ? 38000.0 : 28000.0;
	}

	// Treat both silhouettes as disks. Project the shield onto a plane normal
	// to the flight direction and approximate its ellipse by an equal-area disk.
	double Shadow(const FCosmAeroPart& Shield, const FCosmAeroPart& Part, const FVector& Forward)
	{
		const FVector D = Shield.RelPosM - Part.RelPosM;
		const double Ahead = D | Forward;
		const double Facing = FMath::Abs(Shield.Orientation.GetAxisZ() | Forward);
		if (Ahead <= 0.0 || Facing <= 0.0) { return 0.0; }
		const double ShieldR = FMath::Sqrt(Facing * Shield.AxialAreaM2 / UE_DOUBLE_PI);
		const double PartR = FMath::Max(0.025, FMath::Sqrt(Part.AxialAreaM2 / UE_DOUBLE_PI));
		const double Offset = (D - Forward * Ahead).Size();
		const double Overlap = FMath::Clamp((ShieldR + PartR - Offset) / (2.0 * PartR), 0.0, 1.0);
		return FMath::Min(Overlap, FMath::Square(ShieldR / PartR)) * Facing;
	}
}

void FCosmVesselThermal::Configure(const UVesselDefinition& Definition,
	const TArray<FCosmAeroPart>& Geometry, const TArray<FCosmPartHeat>& Saved,
	double LegacyK, double LegacyLossKg)
{
	// Geometry changes can reorder or remove arbitrary instances. Always match
	// by GUID when moving nodes across a fracture, fairing cut or stage change.
	TMap<FGuid, int32> Lookup;
	for (int32 I = 0; I < Saved.Num(); ++I) { Lookup.Add(Saved[I].InstanceId, I); }
	bool bMatchByOrder = Saved.Num() == Geometry.Num() && !Saved.IsEmpty();
	for (int32 I = 0; bMatchByOrder && I < Geometry.Num(); ++I)
	{
		const auto& Mount = Definition.Parts[Geometry[I].DefinitionIndex];
		// An old template without links generates fresh GUIDs on every spawn.
		bMatchByOrder = !Lookup.Contains(Mount.Links.InstanceId) && Saved[I].PartId == Mount.Part->PartId;
	}
	TArray<FCosmPartHeat> Next;
	Next.Reserve(Geometry.Num());
	Nodes.Reset(Geometry.Num());
	Shields.Reset();
	ByDefinition.Init(INDEX_NONE, Definition.Parts.Num());
	CapacityKg = CrossSectionM2 = 0.0;
	StageThrustN = 0.0;
	int32 ActiveStage = MAX_int32;
	TMap<int32, double> TankCapacities;
	for (const auto& P : Geometry)
	{
		const auto& Mount = Definition.Parts[P.DefinitionIndex];
		ActiveStage = FMath::Min(ActiveStage, Mount.Stage);
		if (Mount.Part->HasTank()) { TankCapacities.FindOrAdd(Mount.Stage) += Mount.Part->Tank.CapacityKg; }
	}
	for (const FCosmAeroPart& P : Geometry)
	{
		const auto& Mount = Definition.Parts[P.DefinitionIndex];
		const UPartDefinition& Part = *Mount.Part;
		const int32 I = Nodes.Num();
		ByDefinition[P.DefinitionIndex] = I;
		FNode& N = Nodes.AddDefaulted_GetRef();
		N.DefinitionIndex = P.DefinitionIndex;
		N.AreaM2 = FMath::Max(P.AxialAreaM2, 0.001);
		N.CapacityJPerM2K = SkinCapacity(Part);
		N.CoreCapacityJPerK = FMath::Max(0.0, Part.CoreSpecificHeatJPerKgK) * FMath::Max(0.0, P.DryMassKg);
		N.CoreConductanceWPerK = FMath::Max(0.0, Part.CoreConductanceWPerK);
		N.InternalHeatW = FMath::Max(0.0, Part.InternalHeatW);
		if (Mount.Stage == ActiveStage && Part.HasEngine())
		{
			StageThrustN += Part.Engine.MaxThrustN;
			N.EngineHeatW = FMath::Max(0.0, Part.EngineHeatW);
		}
		if (N.CoreCapacityJPerK > 0.0 && Part.HasTank())
		{
			N.FuelShare = Part.Tank.CapacityKg / TankCapacities.FindChecked(Mount.Stage);
		}
		N.LimitK = FMath::Max(1.0, Part.MaxTemperatureK);
		N.Emissivity = FMath::Clamp(Part.Emissivity, 0.01, 1.0);
		N.bChute = Part.bParachute;
		N.bShield = Part.bHeatShield;
		const double RadiusM = FMath::Max(0.12, FMath::Sqrt(N.AreaM2 / UE_DOUBLE_PI));
		N.InvSqrtRadius = 1.0 / FMath::Sqrt(RadiusM);
		CrossSectionM2 = FMath::Max(CrossSectionM2, N.AreaM2);
		if (N.bShield)
		{
			N.AblatorKg = FMath::Max(0.0, P.DryMassKg) * FMath::Clamp(Part.AblatorFraction, 0.0, 1.0);
			CapacityKg += N.AblatorKg;
			Shields.Add(I);
		}
		FCosmPartHeat& S = Next.AddDefaulted_GetRef();
		S.InstanceId = Mount.Links.InstanceId;
		S.PartId = Part.PartId;
		S.TemperatureK = LegacyK;
		const int32* Match = Lookup.Find(S.InstanceId);
		if (Match || bMatchByOrder)
		{
			const auto& Old = Saved[Match ? *Match : I];
			S.TemperatureK = Old.TemperatureK;
			S.CoreTemperatureK = Old.CoreTemperatureK;
			S.AblatedKg = N.bShield ? FMath::Clamp(Old.AblatedKg, 0.0, FMath::Max(0.0, P.DryMassKg)) : 0.0;
		}
		if (N.CoreCapacityJPerK <= 0.0) { S.CoreTemperatureK = -1.0; }
		else if (S.CoreTemperatureK < 0.0) { S.CoreTemperatureK = S.TemperatureK; }
	}
	States = MoveTemp(Next);
	if (Saved.IsEmpty() && LegacyLossKg > 0.0)
	{
		// Old saves treated the whole dry shield as consumable. Keep this mass
		// loss even when it exceeds the new consumable layer's capacity.
		double ShieldDryKg = 0.0;
		for (int32 I : Shields) { ShieldDryKg += Geometry[I].DryMassKg; }
		const double Lost = FMath::Clamp(LegacyLossKg / FMath::Max(ShieldDryKg, 1.e-9), 0.0, 1.0);
		for (int32 I : Shields) { States[I].AblatedKg = Lost * Geometry[I].DryMassKg; }
	}
	PeakFluxWm2 = 0.0;
	Summarize();
}

void FCosmVesselThermal::Summarize()
{
	TotalLossKg = RemainingKg = HottestShieldK = CoveredM2 = 0.0;
	CriticalIndex = INDEX_NONE;
	CriticalPartId = NAME_None;
	CriticalShieldProtection01 = 0.0;
	CriticalK = 300.0;
	LimitK = 1500.0;
	bChuteTooHot = false;
	double Worst = -1.0;
	for (int32 I = 0; I < States.Num(); ++I)
	{
		const auto& S = States[I];
		const auto& N = Nodes[I];
		const double Ratio = S.TemperatureK / N.LimitK;
		if (Ratio > Worst)
		{
			Worst = Ratio;
			CriticalIndex = N.DefinitionIndex;
			CriticalPartId = S.PartId;
			CriticalShieldProtection01 = N.ShieldProtection01;
			CriticalK = S.TemperatureK;
			LimitK = N.LimitK;
		}
		if (N.bChute && Ratio >= 0.9) { bChuteTooHot = true; }
		if (N.bShield)
		{
			HottestShieldK = FMath::Max(HottestShieldK, S.TemperatureK);
			const double Left = FMath::Max(0.0, N.AblatorKg - S.AblatedKg);
			RemainingKg += Left;
			CoveredM2 += N.AblatorKg > 0.0 ? N.AreaM2 * Left / N.AblatorKg : 0.0;
			TotalLossKg += S.AblatedKg;
		}
	}
}

double FCosmVesselThermal::LostKg(int32 DefinitionIndex) const
{
	const int32 I = ByDefinition.IsValidIndex(DefinitionIndex) ? ByDefinition[DefinitionIndex] : INDEX_NONE;
	return States.IsValidIndex(I) ? States[I].AblatedKg : 0.0;
}

double FCosmVesselThermal::TemperatureK(int32 DefinitionIndex) const
{
	const int32 I = ByDefinition.IsValidIndex(DefinitionIndex) ? ByDefinition[DefinitionIndex] : INDEX_NONE;
	return States.IsValidIndex(I) ? States[I].TemperatureK : 300.0;
}

double FCosmVesselThermal::AblatorFraction() const
{
	return CapacityKg > 0.0 ? RemainingKg / CapacityKg : 0.0;
}

double FCosmVesselThermal::ShieldCoverage() const
{
	return CrossSectionM2 > 0.0 ? FMath::Min(1.0, CoveredM2 / CrossSectionM2) : 0.0;
}

void FCosmVesselThermal::Ablate(double FluxWm2, double ElapsedSec)
{
	const double Fraction = FMath::Clamp(CosmRecovery::AblationFractionPerSec(FluxWm2) * ElapsedSec, 0.0, 1.0);
	if (Fraction > 0.0)
	{
		for (int32 I : Shields)
		{
			States[I].AblatedKg += FMath::Max(0.0, Nodes[I].AblatorKg - States[I].AblatedKg) * Fraction;
		}
		Summarize();
	}
}

double FCosmVesselThermal::CoastK(double TemperatureK, double CapacityPerArea, double Emissivity, double ElapsedSec)
{
	// Exact solution to C dT/dt = -epsilon sigma T^4, with a deep-space floor.
	const double Rate = 3.0 * Sigma * Emissivity / CapacityPerArea;
	const double T = FMath::Max(SpaceK, TemperatureK);
	return FMath::Max(SpaceK, T / FMath::Pow(1.0 + Rate * T * T * T * ElapsedSec, 1.0 / 3.0));
}

void FCosmVesselThermal::Coast(FCosmVesselSystemsState& State, const UVesselDefinition& Definition,
	int32 FirstStage, double ElapsedSec, TConstArrayView<double> StageFuelKg,
	const TFunction<FCosmThermalEnvironment(double)>& EnvironmentAtOffset)
{
	if (!FMath::IsFinite(ElapsedSec) || ElapsedSec <= 0.0 || State.ThermalParts.IsEmpty()) { return; }
	TArray<FCosmAeroPart> Geometry;
	CosmVesselAero::BuildParts(Definition, FirstStage, Geometry);
	const auto Graph = CosmStructure::BuildGraph(Definition, 5.0, FirstStage);
	FCosmVesselThermal Model;
	Model.Configure(Definition, Geometry, State.ThermalParts, State.HullTemperatureK, State.AblatedMassKg);
	if (EnvironmentAtOffset)
	{
		Model.AdvanceOrbit(Geometry, Graph, 0.0, ElapsedSec, StageFuelKg, EnvironmentAtOffset);
	}
	else { Model.StepFlow(Geometry, Graph, {}, {}, {}, ElapsedSec, StageFuelKg); }
	State.HullTemperatureK = Model.CriticalK;
	State.AblatedMassKg = Model.TotalLossKg;
	State.ThermalParts = MoveTemp(Model.States);
	State.ThermalFailureDelaySec = FMath::Max(0.0, State.ThermalFailureDelaySec - ElapsedSec);
}

void FCosmVesselThermal::AdvanceOrbit(const TArray<FCosmAeroPart>& Geometry, const CosmStructure::FCosmGraph& Graph,
	double StartSec, double ElapsedSec, TConstArrayView<double> StageFuelKg,
	TFunctionRef<FCosmThermalEnvironment(double)> EnvironmentAt)
{
	if (!FMath::IsFinite(ElapsedSec) || ElapsedSec <= 0.0 || Nodes.IsEmpty()) { return; }
	const int32 Count = FMath::CeilToInt(FMath::Clamp(ElapsedSec / 10.0, 1.0, 4096.0));
	const double Dt = ElapsedSec / Count;
	for (int32 I = 0; I < Count; ++I)
	{
		StepFlow(Geometry, Graph, {}, {}, EnvironmentAt(StartSec + (I + 0.5) * Dt), Dt, StageFuelKg);
	}
}

void FCosmVesselThermal::Step(const TArray<FCosmAeroPart>& Geometry, const CosmStructure::FCosmGraph& Graph,
	const FCosmAirSample& Air, const FVector& AirRelativeLocalMps, double ElapsedSec)
{
	FCosmAeroFlow Flow;
	Flow.VelocityMps = AirRelativeLocalMps;
	StepFlow(Geometry, Graph, Air, Flow, FCosmThermalEnvironment::FromAir(Air), ElapsedSec);
}

void FCosmVesselThermal::StepFlow(const TArray<FCosmAeroPart>& Geometry, const CosmStructure::FCosmGraph& Graph,
	const FCosmAirSample& Air, const FCosmAeroFlow& Flow, const FCosmThermalEnvironment& Environment,
	double ElapsedSec, TConstArrayView<double> StageFuelKg)
{
	if (!FMath::IsFinite(ElapsedSec) || ElapsedSec <= 0.0 || Nodes.Num() != Geometry.Num()) { return; }
	// Bound integration work on long parked intervals. Never drop connections at a warp threshold.
	const int32 Count = FMath::CeilToInt(FMath::Clamp(ElapsedSec / 2.0, 1.0, 512.0));
	for (int32 I = 0; I < Count; ++I)
	{
		Integrate(Geometry, Graph, Air, Flow, Environment, ElapsedSec / Count, StageFuelKg);
	}
	Summarize();
}

void FCosmVesselThermal::Integrate(const TArray<FCosmAeroPart>& Geometry, const CosmStructure::FCosmGraph& Graph,
	const FCosmAirSample& Air, const FCosmAeroFlow& Flow, const FCosmThermalEnvironment& Environment,
	double ElapsedSec, TConstArrayView<double> StageFuelKg)
{
	PeakFluxWm2 = 0.0;
	const double SqrtDensity = FMath::Sqrt(FMath::Max(Air.DensityKgM3, 0.0));
	const FVector Forward = Flow.VelocityMps.GetSafeNormal();
	const bool bShadow = SqrtDensity > 0.0 && !Shields.IsEmpty();
	const double EngineFraction = StageThrustN > 0.0 ? FMath::Clamp(Flow.ThrustN / StageThrustN, 0.0, 1.0) : 0.0;

	// Use the projected grid only to narrow the search. A spent or offset
	// front disk must not discard the intact layers in the same cell.
	const bool bGrid = bShadow && Shields.Num() > 12 && !Forward.IsNearlyZero();
	FVector U = FVector::ZeroVector, V = FVector::ZeroVector;
	const double CellM = FMath::Max(0.05, 2.0 * FMath::Sqrt(CrossSectionM2 / UE_DOUBLE_PI));
	auto Cell = [&](const FVector& P)
	{
		return FIntPoint(FMath::FloorToInt((P | U) / CellM), FMath::FloorToInt((P | V) / CellM));
	};
	TMap<FIntPoint, int32> Heads;
	FBox ShieldBounds(ForceInit);
	if (bGrid)
	{
		Forward.FindBestAxisVectors(U, V);
		Heads.Reserve(Shields.Num());
		for (int32 J : Shields)
		{
			ShieldBounds += Geometry[J].RelPosM;
			int32& Head = Heads.FindOrAdd(Cell(Geometry[J].RelPosM), INDEX_NONE);
			Nodes[J].NextInCell = Head;
			Head = J;
		}
	}

	// A single symmetric limiter keeps high-degree junctions stable even at
	// extreme warp. Both ends of an edge exchange exactly the same joules.
	for (auto& Node : Nodes) { Node.DeltaK = Node.JointRatePerSec = 0.0; }
	double MaxRatePerSec = 0.0;
	for (const auto& Joint : Graph.Joints)
	{
		if (!ByDefinition.IsValidIndex(Joint.ParentIndex) || !ByDefinition.IsValidIndex(Joint.ChildIndex)) { continue; }
		const int32 A = ByDefinition[Joint.ParentIndex], B = ByDefinition[Joint.ChildIndex];
		if (A < 0 || B < 0) { continue; }
		FNode& NA = Nodes[A];
		FNode& NB = Nodes[B];
		const double Conductance = FMath::Min(NA.AreaM2, NB.AreaM2) * (Joint.bBrace ? 0.4 : 3.0);
		const double RateA = Conductance / (NA.AreaM2 * NA.CapacityJPerM2K);
		const double RateB = Conductance / (NB.AreaM2 * NB.CapacityJPerM2K);
		NA.JointRatePerSec += RateA;
		NB.JointRatePerSec += RateB;
		MaxRatePerSec = FMath::Max3(MaxRatePerSec, NA.JointRatePerSec, NB.JointRatePerSec);
		const double DifferenceSecK = (States[B].TemperatureK - States[A].TemperatureK) * ElapsedSec;
		NA.DeltaK += RateA * DifferenceSecK;
		NB.DeltaK -= RateB * DifferenceSecK;
	}
	const double JointScale = 1.0 / FMath::Max(1.0, 2.0 * MaxRatePerSec * ElapsedSec);
	const double AmbientK = FMath::Max(SpaceK, Air.TemperatureK);
	const double BackgroundK = FMath::Max(SpaceK, Environment.BackgroundK);
	// Every shadow uses the same start-of-step coating, even if the shield
	// precedes its protected parts in assembly order and burns through now.
	TArray<TPair<int32, double>, TInlineAllocator<12>> Losses;
	for (int32 I = 0; I < States.Num(); ++I)
	{
		const auto& P = Geometry[I];
		const FNode& N = Nodes[I];
		auto& S = States[I];
		const FVector Velocity = SqrtDensity > 0.0 ? Flow.VelocityAtMps(P.RelPosM) : FVector::ZeroVector;
		const double SpeedMps = Velocity.Size();
		const FVector ULocal = SpeedMps > 1.e-6 ? Velocity / SpeedMps : FVector::ZeroVector;
		const double HeatScale = 1.83e-4 * SqrtDensity * SpeedMps * SpeedMps * SpeedMps;
		double T = FMath::Max(SpaceK, S.TemperatureK + N.DeltaK * JointScale);
		const double InternalW = N.InternalHeatW + EngineFraction * N.EngineHeatW;
		const double SkinJPerK = N.AreaM2 * N.CapacityJPerM2K;
		if (N.CoreCapacityJPerK > 0.0)
		{
			// Propellant shares the core temperature. Fuel leaving a tank carries
			// its sensible heat with it, so a draw alone does not change core K.
			const double FuelKg = StageFuelKg.IsValidIndex(P.Stage)
				? N.FuelShare * FMath::Max(0.0, StageFuelKg[P.Stage]) : 0.0;
			const double CoreJPerK = N.CoreCapacityJPerK + 2000.0 * FuelKg;
			const double CoreK = S.CoreTemperatureK + InternalW * ElapsedSec / CoreJPerK;
			const double Gdt = N.CoreConductanceWPerK * ElapsedSec;
			// Backward Euler for the two coupled nodes, conserving energy locally.
			const double HeatJ = Gdt * (CoreK - T) / (1.0 + Gdt * (1.0 / SkinJPerK + 1.0 / CoreJPerK));
			S.CoreTemperatureK = FMath::Clamp(CoreK - HeatJ / CoreJPerK, SpaceK, 3000.0);
			T += HeatJ / SkinJPerK;
		}
		else { T += InternalW * ElapsedSec / SkinJPerK; }
		// Grey, area-averaged skin: projected disk / sphere = 1/4.
		const double SolarWm2 = 0.25 * N.Emissivity * Environment.SolarFluxWm2 * P.Exposure(Environment.ToSunLocal);
		Nodes[I].ShieldProtection01 = 0.0;
		if (SqrtDensity == 0.0 && SolarWm2 == 0.0 && BackgroundK == SpaceK)
		{
			S.TemperatureK = FMath::Min(3000.0, CoastK(T, N.CapacityJPerM2K, N.Emissivity, ElapsedSec));
			continue;
		}
		const double Exposure = HeatScale > 0.0 ? P.Exposure(ULocal) : 0.0;
		// Ordinary wake shielding still leaves some hot gas in the wake.
		double Load = 0.15 + 0.85 * Exposure;
		if (bShadow && !ULocal.IsNearlyZero())
		{
			double Cover = 0.0;
			auto CheckDisk = [&](int32 J)
			{
				if (I == J) { return; }
				const double Projection = Shadow(Geometry[J], P, ULocal);
				if (Projection <= 0.0) { return; }
				const double Left = Nodes[J].AblatorKg - States[J].AblatedKg;
				const double Protection = Nodes[J].AblatorKg > 0.0 && (Geometry[J].Orientation.GetAxisZ() | ULocal) < 0.0
					? FMath::Clamp(Left / (0.20 * Nodes[J].AblatorKg), 0.0, 1.0) : 0.0;
				Cover = FMath::Max(Cover, Projection * Protection);
				// A stripped or backwards-mounted shield exposes its backing.
				Load = FMath::Max(Load, Projection * (1.0 - Protection));
			};
			bool bScanAll = !bGrid;
			if (bGrid)
			{
				// Rotation can tilt this part's ray across several cells. Enclose its
				// projected path up to the farthest possible shield, plus one cell
				// on each side (one cell spans the sum of any two disk radii).
				const double ReachM = FMath::Max(0.0, ((ShieldBounds.GetCenter() - P.RelPosM) | ULocal)
					+ (ShieldBounds.GetExtent() | ULocal.GetAbs()));
				const FIntPoint Start = Cell(P.RelPosM);
				const FIntPoint End = Cell(P.RelPosM + ReachM * ULocal);
				const int32 MinX = FMath::Min(Start.X, End.X) - 1, MaxX = FMath::Max(Start.X, End.X) + 1;
				const int32 MinY = FMath::Min(Start.Y, End.Y) - 1, MaxY = FMath::Max(Start.Y, End.Y) + 1;
				bScanAll = int64(MaxX - MinX + 1) * (MaxY - MinY + 1) > Shields.Num();
				for (int32 Y = MinY; !bScanAll && Y <= MaxY; ++Y)
				{
					for (int32 X = MinX; X <= MaxX; ++X)
					{
						const int32* Head = Heads.Find(FIntPoint(X, Y));
						if (!Head) { continue; }
						for (int32 J = *Head; J != INDEX_NONE; J = Nodes[J].NextInCell) { CheckDisk(J); }
					}
				}
			}
			if (bScanAll)
			{
				for (int32 J : Shields) { CheckDisk(J); }
			}
			Nodes[I].ShieldProtection01 = 0.97 * Cover;
			Load *= 1.0 - Nodes[I].ShieldProtection01;
		}
		const double Incident = HeatScale * N.InvSqrtRadius * Load;
		PeakFluxWm2 = FMath::Max(PeakFluxWm2, Incident);
		double Absorbed = Incident;
		if (N.bShield && N.AblatorKg > S.AblatedKg)
		{
			// Heat reaching the coated (-Z) face above the pyrolysis onset
			// consumes finite mass; spent enthalpy never also heats the skin.
			const double Facing = FMath::Max(0.0, -(P.Orientation.GetAxisZ() | ULocal));
			constexpr double EnthalpyJkg = 3.5e6;
			const double Excess = FMath::Max(0.0, Incident * Facing - 95000.0);
			const double LostKg = FMath::Min(N.AblatorKg - S.AblatedKg, Excess * ElapsedSec * N.AreaM2 / EnthalpyJkg);
			if (LostKg > 0.0) { Losses.Emplace(I, LostKg); }
			Absorbed -= LostKg * EnthalpyJkg / (N.AreaM2 * ElapsedSec);
		}
		// Air temperature controls convection only. Longwave sky and direct
		// sunlight are separate inputs, including in the last trace of air.
		const double Exchange = SqrtDensity * (10.0 + 0.012 * SpeedMps);
		const double Radiation = N.Emissivity * Sigma * (T + BackgroundK) * (T*T + BackgroundK*BackgroundK);
		const double NetWm2 = Absorbed + SolarWm2 + Exchange * (AmbientK - T) + Radiation * (BackgroundK - T);
		const double DT = NetWm2 / (N.CapacityJPerM2K / ElapsedSec + Exchange + Radiation);
		S.TemperatureK = FMath::Clamp(T + DT, SpaceK, 3000.0);
	}
	for (const auto& Loss : Losses) { States[Loss.Key].AblatedKg += Loss.Value; }
}
