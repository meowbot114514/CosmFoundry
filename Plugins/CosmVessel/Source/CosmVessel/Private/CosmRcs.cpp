#include "CosmRcs.h"

#include "CosmVesselTypes.h"

void CosmRcs::BuildJets(const UVesselDefinition& Design, int32 FirstAttachedStage, TArray<FCosmRcsJet>& Out)
{
	Out.Reset();
	const FVector SixWay[] = {FVector::ForwardVector, -FVector::ForwardVector, FVector::RightVector,
		-FVector::RightVector, FVector::UpVector, -FVector::UpVector};
	for (const FCosmVesselPartInstance& Mount : Design.Parts)
	{
		const UPartDefinition* Part = Mount.Part;
		if (!Part || Mount.Stage < FirstAttachedStage || !(Part->RcsThrustN > 0.0) || !FMath::IsFinite(Part->RcsThrustN)) { continue; }
		const TConstArrayView<FVector> Directions = Part->RcsJetDirections.IsEmpty() ? MakeArrayView(SixWay) : MakeArrayView(Part->RcsJetDirections);
		for (const FVector& Axis : Directions)
		{
			// The stock quad stores outboard nozzle axes (mechanisms.json).
			// Other blocks, including mod-defined vectors, specify reaction force.
			const FVector Unit = (Part->PartId == TEXT("cfp-000049") ? -Axis : Axis).GetSafeNormal();
			if (Unit.IsNearlyZero() || Unit.ContainsNaN()) { continue; }
			Out.Add({Mount.RelTransform.GetTranslation() / 100.0, Mount.RelTransform.GetRotation().RotateVector(Unit) * Part->RcsThrustN,
				Mount.Stage, Part->RcsThrustN / (FMath::Max(1.0, Part->RcsIspSec) * 9.80665), int32(&Mount - Design.Parts.GetData())});
		}
	}
}

FCosmRcsSolution CosmRcs::Allocate(TConstArrayView<FCosmRcsJet> Jets, const FVector& WetCenterM,
	const FVector& Translation, TConstArrayView<double> StageFuelKg, bool bBalance, const FVector& RequestedTorqueNm)
{
	FCosmRcsSolution Out;
	const FVector Direction = Translation.GetSafeNormal();
	const bool bRotate = !RequestedTorqueNm.IsNearlyZero();
	if ((!bRotate && Direction.IsNearlyZero()) || Jets.IsEmpty()) { return Out; }
	struct FColumn { const FCosmRcsJet* Jet; FVector TorqueNm; double Fraction; };
	TArray<FColumn, TInlineAllocator<32>> Columns;
	double DesiredN = 0.0, MaxArmM = 0.1;
	for (const FCosmRcsJet& Jet : Jets)
	{
		if (!StageFuelKg.IsValidIndex(Jet.Stage) || StageFuelKg[Jet.Stage] <= 0.0) { continue; }
		const FVector ArmM = Jet.PositionM - WetCenterM;
		const double Projection = Direction | Jet.ForceN;
		const double Fraction = FMath::Max(0.0, Projection / Jet.ForceN.Size()) * FMath::Min(Translation.Size(), 1.0);
		const FVector Torque = FVector::CrossProduct(ArmM, Jet.ForceN);
		Columns.Add({&Jet, Torque, Fraction});
		Out.ForceLocalN += Jet.ForceN * Fraction;
		Out.TorqueLocalNm += Torque * Fraction;
		DesiredN += Projection * Fraction;
		MaxArmM = FMath::Max(MaxArmM, ArmM.Size());
	}
	if (bRotate || (bBalance && DesiredN > 0.0))
	{
		// Bounded least squares. Scale torque by the assembly size so the same
		// priorities apply to a probe and a long station. Each update respects the
		// installed jet's individual force limit and can never command reverse thrust.
		const FVector Wanted = Direction * DesiredN;
		// Pure couples should not spend fuel accelerating the centre of mass.
		const double TorqueWeight = (bRotate ? 0.5 : 64.0) / FMath::Square(MaxArmM);
		for (int32 Pass = 0; Pass < 32; ++Pass)
		{
			double LargestChange = 0.0;
			for (FColumn& C : Columns)
			{
				const FVector& Force = C.Jet->ForceN;
				const double Gradient = ((Wanted - Out.ForceLocalN) | Force) + TorqueWeight * ((RequestedTorqueNm - Out.TorqueLocalNm) | C.TorqueNm);
				const double Norm = Force.SizeSquared() + TorqueWeight * C.TorqueNm.SizeSquared();
				const double Next = FMath::Clamp(C.Fraction + Gradient / Norm, 0.0, 1.0);
				const double Change = Next - C.Fraction;
				C.Fraction = Next;
				Out.ForceLocalN += Force * Change;
				Out.TorqueLocalNm += C.TorqueNm * Change;
				LargestChange = FMath::Max(LargestChange, FMath::Abs(Change));
			}
			if (LargestChange < 1.e-5) { break; }
		}
	}
	Out.FuelKgPerSec.SetNumZeroed(StageFuelKg.Num());
	Out.JetFractions.SetNumZeroed(Jets.Num());
	for (const FColumn& C : Columns)
	{
		Out.FuelKgPerSec[C.Jet->Stage] += C.Fraction * C.Jet->FuelKgPerSec;
		Out.JetFractions[int32(C.Jet - Jets.GetData())] = C.Fraction;
	}
	return Out;
}
