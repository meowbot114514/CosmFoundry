#if WITH_DEV_AUTOMATION_TESTS

#include "CosmGameplayScenario.h"
#include "CosmBodyFrame.h"
#include "CosmVesselPartCatalog.h"
#include "HAL/IConsoleManager.h"
#include "EngineUtils.h"
#include "Misc/ScopeExit.h"

using namespace CosmGameplayTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAeroIntegrationTest, "CosmFoundry.Flight.AeroIntegration", GameplayFlags)
bool FCosmAeroIntegrationTest::RunTest(const FString&)
{
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("testing free spin and the load path on a two-pod stack"), [this](ACosmPlayerController& PC)
	{
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, *PC.GetWorld(), Home)) { return true; }
		AVessel* Ship = PC.GetWorld()->SpawnActor<AVessel>();
		if (!TestNotNull(TEXT("Aero test vessel"), Ship)) { return true; }
		ON_SCOPE_EXIT { Ship->Destroy(); };
		auto* Craft = NewObject<UVesselDefinition>(Ship);
		for (int32 I = 0; I < 2; ++I)
		{
			auto& M = Craft->Parts.AddDefaulted_GetRef();
			M.Part = CosmPartCatalog::CreatePart(Craft, TEXT("pod_mk1"));
			M.Links.InstanceId = FGuid::NewGuid();
			if (I == 1) { M.Links.ParentId = Craft->Parts[0].Links.InstanceId; }
			M.RelTransform.SetLocation(FVector(0, 0, 170.0 * I));
		}
		Ship->ApplyCraftDefinition(Craft);
		Ship->SetSasMode(int32(ECosmVesselSasMode::Off));
		Ship->CutThrottle();
		Ship->SetBodyAngularVelocityRadPerSec(FVector::ZeroVector);
		Ship->SetActorRotation(FQuat::Identity);
		const FVector Position(0, 0, Home.SurfaceRadiusM + 4000.0);
		Ship->SetBodyRelativeState(Home.Handle, Position, FVector(0, 0, 800));
		Ship->ManualBodyState.AngularVelocityLocalRadPerSec = FVector(0, 0, 0.5);
		const double Dt = 1.0 / 120.0;
		Ship->IntegrateManualFlight(Dt);
		const auto& Aero = Ship->LastAero;
		TestTrue(TEXT("The integration cap actually engaged"), Aero.bLimited && Aero.AppliedScale < 0.9);
		TestEqual(TEXT("Axial flow cannot brake a coaxial spin without a torque"),
			Ship->GetAngularVelocityLocalRad().Z, 0.5, 1.e-7);
		const auto& Applied = Ship->GetLastAeroForcesLocalN();
		TArray<CosmStructure::FCosmSectionLoad> Loads;
		if (!TestTrue(TEXT("One weld and two aero ledger rows"), Ship->ComputeLedgerSectionLoads(Loads)
			&& Loads.Num() == 1 && Applied.Num() == 2 && Aero.AppliedScale > 0.0)) { return true; }
		// Equal masses. Gravity cancels and the joint carries half the difference
		// of physical forces, independent of which pod is the primary child.
		const double ExpectedN = 0.5 * (Applied[1] - Applied[0]).Size() / Aero.AppliedScale;
		TestTrue(TEXT("One pod shields the other"), ExpectedN > 1.e4);
		TestEqual(TEXT("Section load recovers raw force and matching inertia"),
			Loads[0].ForceMagnitudeN, ExpectedN, 1.e-4 * ExpectedN);
		AddInfo(FString::Printf(TEXT("Aero integration raw=%.2f N scale=%.6f joint=%.2f N expected=%.2f N"),
			Aero.RawForceLocalN.Size(), Aero.AppliedScale, Loads[0].ForceMagnitudeN, ExpectedN));
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmThermalEntryFlightTest, "CosmFoundry.Flight.ThermalEntry", GameplayFlags)
bool FCosmThermalEntryFlightTest::RunTest(const FString& Parameters)
{
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("propagating a shielded capsule from a 200 x 35 km deorbit through the main chute gate"),
		[this](ACosmPlayerController& Controller)
	{
		UWorld* World = Controller.GetWorld();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, *World, Home)) { return true; }
		IConsoleVariable* Damage = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.Vessel.HeatDamage"));
		if (!TestNotNull(TEXT("Thermal damage control"), Damage)) { return true; }
		const int32 Previous = Damage->GetInt();
		ON_SCOPE_EXIT { Damage->Set(Previous, ECVF_SetByCode); };
		Damage->Set(1, ECVF_SetByCode);

		const double Ra = Home.SurfaceRadiusM + 200000.0;
		const double Rp = Home.SurfaceRadiusM + 35000.0;
		const double R = Home.SurfaceRadiusM + Home.AtmosphereTopM;
		const double Tangential = FMath::Sqrt(2.0 * Home.GM * Ra * Rp / (Ra + Rp)) / R;
		const double Radial = -FMath::Sqrt(Home.GM * (2.0 / R - 2.0 / (Ra + Rp)) - Tangential * Tangential);
		const FVector Spin = FCosmBodyFrame::AngularVelocityRadPerSec(Home.RotationPeriodSec, Home.AxialTiltDeg);
		const FVector North = Spin.GetSafeNormal(1.e-24);
		if (!TestTrue(TEXT("Non-degenerate rotation axis for prograde equatorial entry"), North.IsNormalized())) { return true; }
		const FVector Out = FVector::CrossProduct(FVector::RightVector, North).GetSafeNormal();
		const FVector East = FVector::CrossProduct(North, Out);
		if (!TestTrue(TEXT("Equatorial altitude and tangent axes are valid"), Out.IsNormalized() && East.IsNormalized())) { return true; }
		const FVector InitialVelocity = East * Tangential + Out * Radial;

		struct FEntry
		{
			double MaxPodK = 0.0;
			double PeakBiasDeg = 0.0;
			double MaxRatio = 0.0;
			double MaxFluxWm2 = 0.0;
			double AblatedKg = 0.0;
			double FinalAglM = 0.0;
			double FinalDescentMps = 0.0;
			bool bFailed = false;
			bool bMain = false;
			bool bThermalFailure = false;
		};
		auto Propagate = [&](double BiasDeg, bool bShield, double StepSec, bool bSas = false)
		{
			FEntry Result;
			AVessel* V = World->SpawnActor<AVessel>();
			if (!TestNotNull(TEXT("Entry vessel spawned"), V)) { return Result; }
			ON_SCOPE_EXIT { V->Destroy(); };
			UVesselDefinition* Craft = NewObject<UVesselDefinition>(V);
			auto AddMount = [Craft](const TCHAR* Id, double ZM)
			{
				auto& M = Craft->Parts.AddDefaulted_GetRef();
				M.Part = CosmPartCatalog::CreatePart(Craft, FName(Id));
				M.Links.InstanceId = FGuid::NewGuid();
				if (Craft->Parts.Num() > 1) { M.Links.ParentId = Craft->Parts[0].Links.InstanceId; }
				M.RelTransform = FTransform(FQuat::Identity, FVector(0, 0, ZM * 100.0), M.Part->GetVisualScaleM());
			};
			AddMount(TEXT("pod_mk1"), 0.0);
			AddMount(TEXT("parachute"), 1.35);
			if (bShield) { AddMount(TEXT("heat_shield_m"), -1.1); }
			V->ApplyCraftDefinition(Craft);
			V->SetActorRotation(FRotationMatrix::MakeFromZX(-InitialVelocity.GetSafeNormal(), Out).ToQuat());
			V->SetBodyRelativeState(Home.Handle, Out * R, InitialVelocity);
			if (bSas)
			{
				V->SetRemoteControlActive(true);
				V->SetSasMode(int32(ECosmVesselSasMode::Retrograde));
			}
			V->SetBodyAngularVelocityRadPerSec(Spin);
			const double InitialMass = V->GetWetMassKg();
			// Prescribe only attitude to isolate the shield angle. Velocity, air,
			// loads, heating, mass change, failure and canopy use flight code.
			const FQuat Bias(North, FMath::DegreesToRadians(BiasDeg));
			for (int32 Step = 0; Step < FMath::CeilToInt(1500.0 / StepSec); ++Step)
			{
				const FVector Pos = V->GetManualRelPosM();
				Result.FinalDescentMps = -(Pos.GetSafeNormal() | V->GetManualLinearVelocityMps());
				Result.FinalAglM = V->RecoveryAltitudeM(Home, Pos.Size() - Home.SurfaceRadiusM);
				if (Result.FinalAglM < 100.0) { break; }
				if (!bSas)
				{
					const FVector Air = V->GetManualLinearVelocityMps() - FVector::CrossProduct(Spin, Pos);
					V->ManualBodyState.Attitude = FQuat::FindBetweenNormals(-FVector::UpVector, Bias.RotateVector(Air.GetSafeNormal()));
					V->ManualBodyState.AngularVelocityLocalRadPerSec = FVector::ZeroVector;
				}
				V->IntegrateManualFlight(StepSec);
				if (V->HeatFluxWm2 >= 50000.0)
				{
					Result.PeakBiasDeg = FMath::Max(Result.PeakBiasDeg, 180.0 - V->LastAero.AngleOfAttackDeg);
				}
				Result.MaxPodK = FMath::Max(Result.MaxPodK, V->GetThermal().TemperatureK(0));
				Result.MaxRatio = FMath::Max(Result.MaxRatio, V->HeatTempK / V->GetHullMaxTemperatureK());
				Result.MaxFluxWm2 = FMath::Max(Result.MaxFluxWm2, V->HeatFluxWm2);
				Result.AblatedKg = FMath::Max(Result.AblatedKg, V->GetAblatedMassKg());
				if (V->bStructuralFailure)
				{
					Result.bFailed = true;
					Result.bThermalFailure = V->ThermalFailureDelaySec > 0.0;
					break;
				}
			}
			Result.bMain = V->GetChutePhase() == CosmRecovery::ECosmChutePhase::Main;
			if (!Result.bFailed)
			{
				TestEqual(TEXT("Entry mass lost equals shield loss"), InitialMass - V->GetWetMassKg(), Result.AblatedKg, 1.e-6);
			}
			AddInfo(FString::Printf(TEXT("Entry angle=%.0f shield=%d sas=%d step=%.4f maxPod=%.2fK peakRatio=%.3f peakFlux=%.2fkW/m2 maxBias=%.2fdeg loss=%.3fkg h=%.1fm descent=%.1fm/s main=%d failure=%d thermal=%d"),
				BiasDeg, int32(bShield), int32(bSas), StepSec, Result.MaxPodK, Result.MaxRatio, Result.MaxFluxWm2 * 0.001,
				Result.PeakBiasDeg, Result.AblatedKg, Result.FinalAglM, Result.FinalDescentMps, int32(Result.bMain), int32(Result.bFailed), int32(Result.bThermalFailure)));
			return Result;
		};
		const FEntry Sas = Propagate(0.0, true, 1.0 / 120.0, true);
		TestTrue(TEXT("Free retrograde SAS survives and opens the main canopy"),
			!Sas.bFailed && Sas.bMain && Sas.PeakBiasDeg < 10.0 && Sas.FinalAglM < 100.0 && Sas.FinalDescentMps > 0.0 && Sas.FinalDescentMps < 8.0 && Sas.AblatedKg > 0.1);
		const FEntry Nominal = Propagate(0.0, true, 1.0 / 120.0);
		const FEntry Coarse = Propagate(0.0, true, 1.0 / 30.0);
		const FEntry Correctable = Propagate(10.0, true, 1.0 / 30.0);
		const FEntry Side = Propagate(45.0, true, 1.0 / 30.0);
		const FEntry Reversed = Propagate(180.0, true, 1.0 / 30.0);
		const FEntry Bare = Propagate(0.0, false, 1.0 / 30.0);
		TestTrue(TEXT("Nominal survives with measurable ablation and a main canopy"),
			!Nominal.bFailed && Nominal.AblatedKg > 0.1 && Nominal.bMain && Nominal.FinalAglM < 100.0 && Nominal.FinalDescentMps > 0.0 && Nominal.FinalDescentMps < 8.0);
		TestTrue(TEXT("Coarser steps preserve survival and ablation"),
			!Coarse.bFailed && Coarse.bMain && FMath::Abs(Coarse.AblatedKg - Nominal.AblatedKg) < 0.05 * Nominal.AblatedKg);
		TestTrue(TEXT("Ten degrees of offset remain survivable"), !Correctable.bFailed && Correctable.bMain);
		TestTrue(TEXT("Broadside bias raises local risk"), Side.MaxPodK > Correctable.MaxPodK + 25.0 || Side.bThermalFailure);
		TestTrue(TEXT("Reversed orientation produces thermal loss before landing"), Reversed.bThermalFailure);
		TestTrue(TEXT("Unprotected pod fails thermally on the same entry"), Bare.bThermalFailure);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmThermalStagingTest, "CosmFoundry.Flight.ThermalStaging", GameplayFlags)
bool FCosmThermalStagingTest::RunTest(const FString& Parameters)
{
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("separating two hot stages with distinct identical shields"),
		[this](ACosmPlayerController& Controller)
	{
		AVessel& V = *CastChecked<AVessel>(Controller.GetPawn());
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, *Controller.GetWorld(), Home)) { return true; }
		UVesselDefinition* D = NewObject<UVesselDefinition>(&V);
		for (int32 Stage = 0; Stage < 2; ++Stage)
		{
			for (FName Id : {FName(TEXT("pod_mk1")), FName(TEXT("heat_shield_m"))})
			{
				auto& Mount = D->Parts.AddDefaulted_GetRef();
				Mount.Part = CosmPartCatalog::CreatePart(D, Id);
				Mount.Stage = Stage;
				Mount.Links.InstanceId = FGuid::NewGuid();
				if (D->Parts.Num() > 1) { Mount.Links.ParentId = D->Parts[D->Parts.Num() - 2].Links.InstanceId; }
				Mount.RelTransform = FTransform(FQuat::Identity, FVector(0, 0, 320.0 * Stage - (Mount.Part->bHeatShield ? 110.0 : 0.0)),
					Mount.Part->GetVisualScaleM());
			}
		}
		V.ApplyCraftDefinition(D);
		V.SetBodyRelativeState(Home.Handle, FVector(0, 0, Home.SurfaceRadiusM + 65000.0), FVector(1100, 0, -20));
		auto State = V.CaptureSystemsState();
		if (!TestEqual(TEXT("Two nodes per stage"), State.ThermalParts.Num(), 4)) { return true; }
		State.ThermalParts[1].TemperatureK = 1300;
		State.ThermalParts[3].TemperatureK = 600;
		State.ThermalParts[1].AblatedKg = 8;
		State.ThermalParts[3].AblatedKg = 2;
		State.AblatedMassKg = 10;
		V.RestoreSystemsState(State);
		const double BeforeKg = V.GetWetMassKg();
		V.StageVessel();
		TestEqual(TEXT("Survivor keeps its own shield mass"), V.GetAblatedMassKg(), 2.0);
		TestEqual(TEXT("Survivor retains upper thermal state"), V.GetThermal().TemperatureK(3), 600.0);
		AVessel* Child = nullptr;
		for (TActorIterator<AVessel> It(Controller.GetWorld()); It; ++It)
		{
			if (It->GetOwner() == &V && It->GetThermal().Parts().ContainsByPredicate([&](const auto& Row)
				{ return Row.InstanceId == State.ThermalParts[1].InstanceId; }))
			{
				Child = *It;
				break;
			}
		}
		if (!TestNotNull(TEXT("Released hot lower stage"), Child)) { return true; }
		TestEqual(TEXT("Released shield retained its temperature"), Child->GetThermal().HottestShieldK, 1300.0);
		TestEqual(TEXT("Released hull keeps the consumed mass"), Child->GetAblatedMassKg(), 8.0);
		TestEqual(TEXT("Separation conserves remaining mass"), Child->GetWetMassKg() + V.GetWetMassKg(), BeforeKg, 1.e-5);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

#endif
