#include "CosmFairing.h"

namespace
{
	const TArray<int32>& PetalChoices()
	{
		static const TArray<int32> Choices = { 2, 3, 4, 6 };
		return Choices;
	}

	float DefaultRingHeightForDiameter(float DiameterM)
	{
		if (DiameterM <= 1.6f) { return 0.16f; }
		if (DiameterM <= 3.1f) { return 0.20f; }
		return 0.26f;
	}

	float FallbackLegacyHeight(float DiameterM)
	{
		if (DiameterM <= 1.6f) { return 2.2f; }
		if (DiameterM <= 3.1f) { return 3.4f; }
		return 5.0f;
	}

	float FallbackLegacyMass(float DiameterM)
	{
		if (DiameterM <= 1.6f) { return 120.0f; }
		if (DiameterM <= 3.1f) { return 320.0f; }
		return 800.0f;
	}

	/** Share of the legacy shroud height (above the ring) taken by the barrel. */
	float LegacyBarrelShare(float DiameterM)
	{
		if (DiameterM <= 1.6f) { return 0.95f / 2.04f; }
		if (DiameterM <= 3.1f) { return 1.15f / 3.20f; }
		return 1.70f / 4.74f;
	}
}

namespace CosmFairing
{
	const TArray<int32>& SupportedPetalCounts()
	{
		return PetalChoices();
	}

	bool IsSupportedPetals(int32 Petals)
	{
		return Petals == 2 || Petals == 3 || Petals == 4 || Petals == 6;
	}

	int32 NormalizePetals(int32 Petals)
	{
		if (Petals <= 2) { return 2; }
		if (Petals == 3) { return 3; }
		if (Petals <= 5) { return 4; }
		return 6;
	}

	bool IsRing(const UPartDefinition* Part)
	{
		// Older snapshots only carry the legacy bFairing flag; treat it as a ring.
		return Part && (Part->FairingRole == ECosmFairingPartRole::InterfaceRing || Part->bFairing);
	}

	bool IsBarrel(const UPartDefinition* Part)
	{
		return Part && Part->FairingRole == ECosmFairingPartRole::Barrel;
	}

	bool IsNose(const UPartDefinition* Part)
	{
		return Part && Part->FairingRole == ECosmFairingPartRole::Nose;
	}

	bool IsSection(const UPartDefinition* Part)
	{
		return IsBarrel(Part) || IsNose(Part);
	}

	bool IsFairingPart(const UPartDefinition* Part)
	{
		return IsRing(Part) || IsSection(Part);
	}

	bool IsLegacyShroudActive(const UPartDefinition* Part, const FCosmFairingConfig& Config)
	{
		return IsRing(Part) && (Config.bLegacyShroud || Config.Version == 0);
	}

	FCosmFairingConfig DefaultConfigForPart(
		const UPartDefinition& Part, const FCosmFairingConfig* ParentConfig)
	{
		FCosmFairingConfig Out;
		if (!IsFairingPart(&Part))
		{
			return Out; // unused on ordinary parts
		}
		Out.Version = 1;
		Out.Petals = ParentConfig ? NormalizePetals(ParentConfig->Petals) : 2;
		Out.bLegacyShroud = false;
		return Out;
	}

	float DefaultRingHeightM(float DiameterM)
	{
		return DefaultRingHeightForDiameter(DiameterM);
	}

	float LegacyShroudHeightM(const UPartDefinition& RingPart)
	{
		if (RingPart.FairingLegacyHeightM > 0.0f)
		{
			return RingPart.FairingLegacyHeightM;
		}
		return FallbackLegacyHeight(static_cast<float>(RingPart.Physics.SizeM.X));
	}

	float LegacyShroudMassKg(const UPartDefinition& RingPart)
	{
		if (RingPart.FairingLegacyMassKg > 0.0f)
		{
			return RingPart.FairingLegacyMassKg;
		}
		return FallbackLegacyMass(static_cast<float>(RingPart.Physics.SizeM.X));
	}

	void GetLegacyShroudSectionHeightsM(
		const UPartDefinition& RingPart, float& OutBarrelHeightM, float& OutNoseHeightM)
	{
		const float DiameterM = static_cast<float>(RingPart.Physics.SizeM.X);
		const float RingHeightM = RingPart.FairingRole == ECosmFairingPartRole::InterfaceRing
			|| RingPart.FairingLegacyHeightM > 0.0f
			? static_cast<float>(RingPart.Physics.SizeM.Z)
			: DefaultRingHeightForDiameter(DiameterM);
		const float Remaining = FMath::Max(
			LegacyShroudHeightM(RingPart) - RingHeightM, 0.30f);
		OutBarrelHeightM = Remaining * LegacyBarrelShare(DiameterM);
		OutNoseHeightM = Remaining - OutBarrelHeightM;
	}

	void MigrateLegacyRing(
		FCosmFairingConfig& Config, const UPartDefinition& Part, FTransform& InOutTransform)
	{
		if (!IsRing(&Part) || IsSection(&Part))
		{
			return;
		}
		const bool bLegacy = Config.Version == 0;
		Config.Version = 1;
		Config.Petals = NormalizePetals(Config.Petals);
		Config.bLegacyShroud = bLegacy || Config.bLegacyShroud;
		if (!bLegacy)
		{
			return;
		}
		const FVector WantScale = Part.GetVisualScaleM();
		const FVector OldScale = InOutTransform.GetScale3D();
		if (FMath::Abs(OldScale.Z - WantScale.Z) > 0.01)
		{
			// Old records scaled the fairing part to the full shroud height.
			// Keep the original bottom plane and shrink the anchor to the ring.
			const FQuat Rotation = InOutTransform.GetRotation();
			const FVector Bottom = InOutTransform.GetLocation()
				- Rotation.RotateVector(FVector(0.0, 0.0, OldScale.Z * 50.0));
			InOutTransform.SetLocation(
				Bottom + Rotation.RotateVector(FVector(0.0, 0.0, WantScale.Z * 50.0)));
			InOutTransform.SetScale3D(WantScale);
		}
	}

	namespace
	{
		void AppendSectionPetal(
			const FCosmVesselPartInstance& Instance, int32 PetalIndex, int32 Petals,
			double MassKg, TArray<FPetalPlacement>& Out)
		{
			const FCosmVesselPartInstance& Inst = Instance;
			const UPartDefinition& Part = *Inst.Part;
			const double Step = 2.0 * UE_DOUBLE_PI / static_cast<double>(Petals);
			const double Yaw = Step * PetalIndex;
			const double Mid = Step * (PetalIndex + 0.5);
			FPetalPlacement P;
			P.Role = Part.FairingRole;
			P.PetalIndex = PetalIndex;
			P.Petals = Petals;
			P.RelTransform = FTransform(
				Inst.RelTransform.GetRotation() * FQuat(FVector::UpVector, Yaw),
				Inst.RelTransform.GetLocation(),
				Inst.RelTransform.GetScale3D());
			P.RadialRel = Inst.RelTransform.GetRotation().RotateVector(
				FVector(FMath::Cos(Mid), FMath::Sin(Mid), 0.0));
			P.MassKg = MassKg;
			Out.Add(P);
		}

		void AppendSectionPetals(
			const FCosmVesselPartInstance& Instance, TArray<FPetalPlacement>& Out)
		{
			if (!Instance.Part || !IsSection(Instance.Part))
			{
				return;
			}
			const int32 Petals = NormalizePetals(Instance.Fairing.Petals);
			const double PerPetalKg = FMath::Max(
				Instance.Part->Physics.DryMassKg / static_cast<double>(Petals), 0.05);
			for (int32 K = 0; K < Petals; ++K)
			{
				AppendSectionPetal(Instance, K, Petals, PerPetalKg, Out);
			}
		}

		void AppendLegacyShroud(
			const FCosmVesselPartInstance& Instance, TArray<FPetalPlacement>& Out)
		{
			const UPartDefinition& Ring = *Instance.Part;
			const float DiameterM = static_cast<float>(Ring.Physics.SizeM.X);
			const float RingHeightM = Ring.FairingRole == ECosmFairingPartRole::InterfaceRing
				|| Ring.FairingLegacyHeightM > 0.0f
				? static_cast<float>(Ring.Physics.SizeM.Z)
				: DefaultRingHeightForDiameter(DiameterM);
			float BarrelHeightM = 0.0f;
			float NoseHeightM = 0.0f;
			GetLegacyShroudSectionHeightsM(Ring, BarrelHeightM, NoseHeightM);
			const int32 Petals = NormalizePetals(Instance.Fairing.Petals);
			const double ShroudMassKg = FMath::Max(
				static_cast<double>(LegacyShroudMassKg(Ring)) - Ring.Physics.DryMassKg, 0.0);
			const double BarrelMassKg = FMath::Max(ShroudMassKg * 0.42 / Petals, 0.05);
			const double NoseMassKg = FMath::Max(ShroudMassKg * 0.58 / Petals, 0.05);
			const FQuat RingRotation = Instance.RelTransform.GetRotation();
			const FVector RingCenter = Instance.RelTransform.GetLocation();

			auto AppendSection = [&](ECosmFairingPartRole Role, float CenterAboveRingCm,
				float HeightM, double MassPerPetalKg)
			{
				const FTransform SectionRel(
					RingRotation,
					RingCenter + RingRotation.RotateVector(FVector(0.0, 0.0, CenterAboveRingCm)),
					FVector(DiameterM, DiameterM, HeightM));
				for (int32 K = 0; K < Petals; ++K)
				{
					const double Step = 2.0 * UE_DOUBLE_PI / static_cast<double>(Petals);
					const double Yaw = Step * K;
					const double Mid = Step * (K + 0.5);
					FPetalPlacement P;
					P.Role = Role;
					P.PetalIndex = K;
					P.Petals = Petals;
					P.RelTransform = FTransform(
						RingRotation * FQuat(FVector::UpVector, Yaw),
						SectionRel.GetLocation(),
						SectionRel.GetScale3D());
					P.RadialRel = SectionRel.GetRotation().RotateVector(
						FVector(FMath::Cos(Mid), FMath::Sin(Mid), 0.0));
					P.MassKg = MassPerPetalKg;
					Out.Add(P);
				}
			};

			AppendSection(
				ECosmFairingPartRole::Barrel,
				(RingHeightM * 0.5f + BarrelHeightM * 0.5f) * 100.0f,
				BarrelHeightM, BarrelMassKg);
			AppendSection(
				ECosmFairingPartRole::Nose,
				(RingHeightM * 0.5f + BarrelHeightM + NoseHeightM * 0.5f) * 100.0f,
				NoseHeightM, NoseMassKg);
		}
	}

	void AppendJettisonPetals(
		const FCosmVesselPartInstance& Instance, TArray<FPetalPlacement>& Out)
	{
		if (!Instance.Part)
		{
			return;
		}
		if (IsSection(Instance.Part))
		{
			AppendSectionPetals(Instance, Out);
		}
		else if (IsRing(Instance.Part) && IsLegacyShroudActive(Instance.Part, Instance.Fairing))
		{
			AppendLegacyShroud(Instance, Out);
		}
	}
}
