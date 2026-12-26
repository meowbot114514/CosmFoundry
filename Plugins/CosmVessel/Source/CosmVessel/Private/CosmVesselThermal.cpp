#include "CosmVesselThermal.h"

#include "CosmAtmosphere.h"
#include "CosmRecovery.h"
#include "CosmStructure.h"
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
			S.AblatedKg = N.bShield ? FMath::Clamp(Old.AblatedKg, 0.0, FMath::Max(0.0, P.DryMassKg)) : 0.0;
		}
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
	int32 FirstStage, double ElapsedSec)
{
	if (ElapsedSec <= 0.0 || State.ThermalParts.IsEmpty()) { return; }
	double Worst = -1.0;
	int32 Index = 0;
	for (const auto& Mount : Definition.Parts)
	{
		if (!Mount.Part || Mount.Stage < FirstStage) { continue; }
		if (!State.ThermalParts.IsValidIndex(Index)) { break; }
		auto& S = State.ThermalParts[Index++];
		S.TemperatureK = CoastK(S.TemperatureK, SkinCapacity(*Mount.Part),
			FMath::Clamp(Mount.Part->Emissivity, 0.01, 1.0), ElapsedSec);
		const double Ratio = S.TemperatureK / FMath::Max(1.0, Mount.Part->MaxTemperatureK);
		if (Ratio > Worst) { Worst = Ratio; State.HullTemperatureK = S.TemperatureK; }
	}
	State.ThermalFailureDelaySec = FMath::Max(0.0, State.ThermalFailureDelaySec - ElapsedSec);
}

void FCosmVesselThermal::Step(const TArray<FCosmAeroPart>& Geometry, const CosmStructure::FCosmGraph& Graph,
	const FCosmAirSample& Air, const FVector& AirRelativeLocalMps, double ElapsedSec)
{
	if (ElapsedSec <= 0.0 || Nodes.Num() != Geometry.Num()) { return; }
	PeakFluxWm2 = 0.0;
	const double SpeedMps = AirRelativeLocalMps.Size();
	const double SqrtDensity = FMath::Sqrt(FMath::Max(Air.DensityKgM3, 0.0));
	const double HeatScale = 1.83e-4 * SqrtDensity * SpeedMps * SpeedMps * SpeedMps;
	const FVector Forward = HeatScale > 0.0 ? AirRelativeLocalMps.GetSafeNormal() : FVector::ZeroVector;
	const bool bShadow = HeatScale > 0.0 && !Shields.IsEmpty();

	// A stack typically has one disk. For tile-like shield arrays keep a
	// frontmost disk per projected cell and check only adjacent cells.
	const bool bGrid = bShadow && Shields.Num() > 12;
	FVector U = FVector::ZeroVector, V = FVector::ZeroVector;
	const double CellM = FMath::Max(0.05, 2.0 * FMath::Sqrt(CrossSectionM2 / UE_DOUBLE_PI));
	auto Cell = [&](const FVector& P)
	{
		return FIntPoint(FMath::FloorToInt((P | U) / CellM), FMath::FloorToInt((P | V) / CellM));
	};
	TMap<FIntPoint, int32> Front;
	if (bGrid)
	{
		Forward.FindBestAxisVectors(U, V);
		Front.Reserve(Shields.Num());
		for (int32 J : Shields)
		{
			const auto& Shield = Geometry[J];
			if (FMath::Abs(Shield.Orientation.GetAxisZ() | Forward) < 1.e-6) { continue; }
			const FIntPoint Key = Cell(Shield.RelPosM);
			int32& Index = Front.FindOrAdd(Key, INDEX_NONE);
			if (Index == INDEX_NONE || ((Shield.RelPosM - Geometry[Index].RelPosM) | Forward) > 0.0) { Index = J; }
		}
	}

	// Symmetric contact energy. Accumulate deltas from the same starting
	// temperatures before updating any node. Long rails coasts are radiative.
	for (auto& Node : Nodes) { Node.DeltaK = 0.0; }
	if (ElapsedSec <= 1.0)
	{
		for (const auto& Joint : Graph.Joints)
		{
			if (!ByDefinition.IsValidIndex(Joint.ParentIndex) || !ByDefinition.IsValidIndex(Joint.ChildIndex)) { continue; }
			const int32 A = ByDefinition[Joint.ParentIndex], B = ByDefinition[Joint.ChildIndex];
			if (A < 0 || B < 0) { continue; }
			const FNode& NA = Nodes[A];
			const FNode& NB = Nodes[B];
			const double Conductance = FMath::Min(NA.AreaM2, NB.AreaM2) * (Joint.bBrace ? 0.4 : 3.0);
			const double EnergyJ = Conductance * (States[B].TemperatureK - States[A].TemperatureK) * ElapsedSec;
			Nodes[A].DeltaK += EnergyJ / (NA.AreaM2 * NA.CapacityJPerM2K);
			Nodes[B].DeltaK -= EnergyJ / (NB.AreaM2 * NB.CapacityJPerM2K);
		}
	}

	const double AmbientK = FMath::Max(SpaceK, Air.TemperatureK);
	const double Exchange = SqrtDensity * (10.0 + 0.012 * SpeedMps);
	// Every shadow uses the same start-of-step coating, even if the shield
	// precedes its protected parts in assembly order and burns through now.
	TArray<TPair<int32, double>, TInlineAllocator<12>> Losses;
	for (int32 I = 0; I < States.Num(); ++I)
	{
		const auto& P = Geometry[I];
		const FNode& N = Nodes[I];
		auto& S = States[I];
		const double T = FMath::Max(SpaceK, S.TemperatureK + N.DeltaK);
		if (SqrtDensity == 0.0)
		{
			S.TemperatureK = CoastK(T, N.CapacityJPerM2K, N.Emissivity, ElapsedSec);
			continue;
		}
		const double Exposure = HeatScale > 0.0 ? P.Exposure(Forward) : 0.0;
		// Ordinary wake shielding still leaves some hot gas in the wake.
		double Load = 0.15 + 0.85 * Exposure;
		if (bShadow)
		{
			double Cover = 0.0;
			auto CheckDisk = [&](int32 J)
			{
				if (I == J) { return; }
				const double Projection = Shadow(Geometry[J], P, Forward);
				if (Projection <= 0.0) { return; }
				const double Left = Nodes[J].AblatorKg - States[J].AblatedKg;
				const double Protection = Nodes[J].AblatorKg > 0.0 && (Geometry[J].Orientation.GetAxisZ() | Forward) < 0.0
					? FMath::Clamp(Left / (0.20 * Nodes[J].AblatorKg), 0.0, 1.0) : 0.0;
				Cover = FMath::Max(Cover, Projection * Protection);
				// A stripped or backwards-mounted shield exposes its backing.
				Load = FMath::Max(Load, Projection * (1.0 - Protection));
			};
			if (!bGrid)
			{
				for (int32 J : Shields) { CheckDisk(J); }
			}
			else
			{
				const FIntPoint Mid = Cell(P.RelPosM);
				for (int32 Y = -1; Y <= 1; ++Y)
				{
					for (int32 X = -1; X <= 1; ++X)
					{
						if (const int32* Disk = Front.Find(Mid + FIntPoint(X, Y))) { CheckDisk(*Disk); }
					}
				}
			}
			Load *= 1.0 - 0.97 * Cover;
		}
		const double Incident = HeatScale * N.InvSqrtRadius * Load;
		PeakFluxWm2 = FMath::Max(PeakFluxWm2, Incident);
		double Absorbed = Incident;
		if (N.bShield && N.AblatorKg > S.AblatedKg)
		{
			// Heat reaching the coated (-Z) face above the pyrolysis onset
			// consumes finite mass; spent enthalpy never also heats the skin.
			const double Facing = FMath::Max(0.0, -(P.Orientation.GetAxisZ() | Forward));
			constexpr double EnthalpyJkg = 3.5e6;
			const double Excess = FMath::Max(0.0, Incident * Facing - 95000.0);
			const double LostKg = FMath::Min(N.AblatorKg - S.AblatedKg, Excess * ElapsedSec * N.AreaM2 / EnthalpyJkg);
			if (LostKg > 0.0) { Losses.Emplace(I, LostKg); }
			Absorbed -= LostKg * EnthalpyJkg / (N.AreaM2 * ElapsedSec);
		}
		// Factor T^4 - Ta^4, then integrate the local linearised sink implicitly.
		// No equilibrium overshoot during a long parked interval.
		const double Sink = Exchange + N.Emissivity * Sigma * (T + AmbientK) * (T*T + AmbientK*AmbientK);
		const double DT = (Absorbed + Sink * (AmbientK - T)) / (N.CapacityJPerM2K / ElapsedSec + Sink);
		S.TemperatureK = FMath::Clamp(T + DT, SpaceK, 3000.0);
	}
	for (const auto& Loss : Losses) { States[Loss.Key].AblatedKg += Loss.Value; }
	Summarize();
}
