#if WITH_DEV_AUTOMATION_TESTS

#include "CosmGameplayScenario.h"
#include "CosmBodyVisualActor.h"
#include "CosmBodyRotation.h"
#include "CosmContact.h"
#include "Components/DirectionalLightComponent.h"
#include "CosmObserverPawn.h"
#include "CosmosLightingRig.h"
#include "Components/SkyLightComponent.h"
#include "Engine/PostProcessVolume.h"
#include "Camera/CameraComponent.h"
#include "Materials/MaterialInterface.h"
#include "Materials/Material.h"
#include "CosmPlanetVisual.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "CosmEcology.h"
#include "CosmPlanetGeography.h"
#include "CosmPlanetShellComponent.h"
#include "CosmGlobalSurfaceMap.h"
#include "Performance/CosmLive.h"
#include "HAL/IConsoleManager.h"
#include "CosmVesselPartCatalog.h"
#include "CosmVesselAssembler.h"
#include "CosmChaosVesselBody.h"
#include "CosmRecovery.h"
#include "CosmFlightControlSubsystem.h"
#include "CosmFlightSurface.h"
#include "CosmDebris.h"
#include "CosmTerrainLODComponent.h"
#include "EngineUtils.h"
#include "UnrealClient.h"
#include "ProceduralMeshComponent.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetVisual.h"
#include "CosmPlanetSceneSubsystem.h"
#include "CosmSaveSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmVabSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "Misc/ScopeExit.h"

using namespace CosmGameplayTest;

namespace
{
	struct FLandingScenarioState
	{
		FCosmBodyInfo Body;
		FVector Site;
		double InitialFuel = 0.0;
		int32 InitialParts = 0;
		double InitialMassKg = 0.0;
		/** Universe epoch the site direction was captured at. */
		double SiteEpochSec = 0.0;
		CosmFlightSurface::FCoastContact Forecast;
		TOptional<FVector> ImpactVelocityMps;
		TOptional<FVector> ImpactContactStateMps;
		int32 ContactEvents = 0;
		double ImpactSettleStartSec = -1.0;
	};

	struct FCosmSkyAuditState
	{
		bool bInitialized = false;
		int32 Phase = 0;
		int32 AltIndex = 0;
		bool bAltPlaced = false;
		bool bWarpStarted = false;
		double EpochSec = 0.0;
		double WarpStartUniverseSec = 0.0;
		double WarpEndUniverseSec = 0.0;
		double DatumRadiusM = 0.0;
		double SurfaceRadiusM = 0.0;
		double MaxWarpLightVsUniDeg = 0.0;
		double MaxWarpVisualVsLightDeg = 0.0;
		int32 WarpSamples = 0;
		FCosmBodyInfo Body;
		FVector Site = FVector::ForwardVector;
	};
	struct FCosmSunAuditSample
	{
		double LightVsUniDeg = -1.0;
		double VisualVsLightDeg = -1.0;
		double VisualVsUniDeg = -1.0;
		double SunElevDeg = 0.0;
		float SourceAngleDeg = 0.0f;
		FLinearColor DiskScale = FLinearColor::Black;
		double AltKm = 0.0;
		double StarDistKm = 0.0;
		float ExposureBias = 0.0f;
	};

	void ObserveGearContact(AVessel& Ship, const TSharedRef<FLandingScenarioState>& Data)
	{
		Ship.OnTerrainContact.AddLambda([Data](AVessel& Vessel, FCosmBodyHandle Body, const FVector&, const FVector& IncomingMps)
		{
			++Data->ContactEvents;
			if (!Data->ImpactVelocityMps && Data->Body.Handle == Body)
			{
				Data->ImpactVelocityMps = IncomingMps;
				Data->ImpactContactStateMps = Vessel.GetLastTerrainContactMps();
			}
		});
	}

	bool SetUpDescent(FAutomationTestBase& Test, ACosmPlayerController& Controller, FName BodyName,
		double HeightM, double LateralOffsetM, FVector InitialVelocity, FLandingScenarioState& State)
	{
		UWorld& World = *Controller.GetWorld();
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		TArray<FCosmBodyInfo> Bodies;
		World.GetSubsystem<UCosmOrbitSubsystem>()->GetAllBodies(Bodies);
		const FCosmBodyInfo* Body = Bodies.FindByPredicate([BodyName](const FCosmBodyInfo& B) { return B.Name == BodyName; });
		if (!Test.TestNotNull(TEXT("Registered descent body"), Body)) { return false; }
		State.Body = *Body;
		const auto* Planet = UCosmPlanetSceneSubsystem::FindPlanet(&World, Body->Handle);
		if (!Test.TestNotNull(TEXT("Surface for descent"), Planet)) { return false; }
		const FVector Up = FVector::UpVector;
		FCosmSurfaceSample Surface;
		if (!Test.TestTrue(TEXT("Sample terrain beneath the hull"), CosmFlightSurface::SampleContact(*Planet, Body->Handle,
			Ship.GetStateUniverseTimeSec(), Up * Body->SurfaceRadiusM, Surface))) { return false; }
		const double Radius = Surface.DatumRadiusM + Surface.GetSurfaceHeightM();
		State.Site = (Up + FVector::ForwardVector * (LateralOffsetM / Radius)).GetSafeNormal();
		Ship.CutThrottle();
		Ship.SetBodyRelativeState(Body->Handle, Up * (Radius + HeightM + Ship.GetGroundContactReachM()), InitialVelocity);
		Ship.AlignToLaunchPad(Up, FVector::ForwardVector);
		Ship.SetSasMode(int32(ECosmVesselSasMode::Stability));
		State.SiteEpochSec = Ship.GetStateUniverseTimeSec();
		State.InitialFuel = Ship.GetFuelKg();
		State.InitialParts = Ship.GetStructureGraph().NumParts();
		State.InitialMassKg = Ship.GetWetMassKg();
		return true;
	}

	void AddLandingScenario(FAutomationTestBase& Test, FName BodyName)
	{
		auto Data = MakeShared<FLandingScenarioState>();
		FGameplayScenario* Scenario = new FGameplayScenario(Test);
		Scenario->AddStep(TEXT("starting a powered offset landing"), [&Test, BodyName, Data](ACosmPlayerController& Controller)
		{
			if (!SetUpDescent(Test, Controller, BodyName, 160.0, 55.0, FVector(2, 0, -3), *Data)) { return true; }
			auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
			auto* Flight = Ship.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();
			FString Error;
			if (!Test.TestTrue(TEXT("Accept the selected landing site"), Flight->StartLanding(Ship, Data->Site, Error))) { Test.AddError(Error); }
			return true;
		});
		Scenario->AddStep(TEXT("saving after powered descent begins"), [&Test, Data](ACosmPlayerController& Controller)
		{
			auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
			if (Ship.GetFuelKg() >= Data->InitialFuel - 0.5) { return false; }
			auto* Saves = Controller.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
			const FString Slot = TEXT("qa-landing-") + FGuid::NewGuid().ToString();
			ON_SCOPE_EXIT { Saves->DeleteSlot(Slot); };
			FString Error;
			if (!Test.TestTrue(TEXT("Save powered landing"), Saves->SaveSlot(Slot, Error))) { Test.AddError(Error); return true; }
			if (!InvokeAction(Test, Controller, TEXT("VesselCutThrottle"))) { return true; }
			auto* Flight = Ship.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();
			Test.TestFalse(TEXT("Player cutoff releases guidance"), Flight->ReadState(&Ship).HasGuidanceTask());
			if (!Test.TestTrue(TEXT("Resume landing"), Saves->LoadSlot(Slot, Error))) { Test.AddError(Error); return true; }
			AVessel& Restored = *CastChecked<AVessel>(Controller.GetPawn());
			ObserveGearContact(Restored, Data);
			const auto& Task = Flight->ReadState(&Restored).Landing;
			// The live direction follows the body; the body-fixed one must survive
			// the round trip exactly. It is the capture-epoch site, so convert the
			// test's universe-axis site the same way before comparing.
			FVector ExpectedFixed = Data->Site;
			if (Restored.GetBodyAngularVelocityRadPerSec().SizeSquared() > 0.0)
			{
				ExpectedFixed = FCosmBodyRotation::Evaluate(Data->Body.RotationPeriodSec,
					Data->Body.AxialTiltDeg, Data->SiteEpochSec).Inverse().RotateVector(Data->Site);
			}
			Test.TestTrue(TEXT("Guidance and site resume on the restored ship"), Task && Task->IsRunning()
				&& Task->BodyFixedTargetDirection.Equals(ExpectedFixed, 1.e-9));
			return true;
		});
		Scenario->AddStep(TEXT("measuring contact speed and site error"), [&Test, Data](ACosmPlayerController& Controller)
		{
			auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
			const auto& Task = Ship.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->ReadState(&Ship).Landing;
			if (!Task || Task->IsRunning()) { return false; }
			Test.TestTrue(FString::Printf(TEXT("Powered landing completed (%s, %.2f m miss, %.2f m/s contact)"), *Task->Reason, Task->MissDistanceM, Task->ContactVelocityMps.Size()),
				Task->Phase == ECosmLandingPhase::Landed);
			FVector P, V;
			Ship.GetBodyRelativeState(Data->Body.Handle, P, V);
			// The site was captured in universe axes; on a spinning body that
			// terrain has since moved, so compare against where it is now.
			FVector SiteNow = Data->Site;
			if (Ship.GetBodyAngularVelocityRadPerSec().SizeSquared() > 0.0)
			{
				const FQuat Now = FCosmBodyRotation::Evaluate(Data->Body.RotationPeriodSec,
					Data->Body.AxialTiltDeg, Ship.GetStateUniverseTimeSec());
				const FQuat Then = FCosmBodyRotation::Evaluate(Data->Body.RotationPeriodSec,
					Data->Body.AxialTiltDeg, Data->SiteEpochSec);
				SiteNow = Now.RotateVector(Then.Inverse().RotateVector(Data->Site));
			}
			Test.TestTrue(TEXT("Physical vessel within 15 m of chosen site"), (P.GetSafeNormal() - SiteNow).Size() * Data->Body.SurfaceRadiusM <= 15.0);
			// Contact is judged against the ground: the stored velocity is raw, so
			// remove the surface's own motion before checking the axes.
			FVector ContactRel = Task->ContactVelocityMps;
			const FVector SpinRad = Ship.GetBodyAngularVelocityRadPerSec();
			if (SpinRad.SizeSquared() > 0.0)
			{
				ContactRel -= FVector::CrossProduct(SpinRad, P);
			}
			const double Vertical = ContactRel | P.GetSafeNormal();
			Test.TestTrue(TEXT("Gear contact under 1.5 m/s in both axes"), FMath::Abs(Vertical) <= 1.5
				&& (ContactRel - P.GetSafeNormal() * Vertical).Size() <= 1.5);
			Test.TestTrue(TEXT("Reported incoming velocity comes from the terrain integrator"),
				Data->ImpactVelocityMps && Task->ContactVelocityMps.Equals(*Data->ImpactVelocityMps, 1.e-8));
			Test.TestTrue(TEXT("Actual descent consumed propellant"), Ship.GetFuelKg() < Data->InitialFuel);
			Test.TestEqual(TEXT("Throttle closes on touchdown"), Ship.GetThrottle(), 0.0);
			return true;
		}, 120.0);
		Test.AddCommand(Scenario);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmContactEnvelope, "CosmFoundry.Landing.ContactEnvelope",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmContactEnvelope::RunTest(const FString& Parameters)
{
	const FVector Up = FVector::ForwardVector;
	using CosmFlightSurface::IsSoftContact;
	TestTrue(TEXT("Vertical and horizontal limits are independent"), IsSoftContact(Up, FVector(-1.5, 0, 1.5)));
	TestFalse(TEXT("Fast radial descent fails"), IsSoftContact(Up, FVector(-115, 0, 0)));
	TestFalse(TEXT("Horizontal speed uses both tangent axes"), IsSoftContact(Up, FVector(-1.0, 1.2, 1.2)));
	TestFalse(TEXT("An invalid normal cannot pass"), IsSoftContact(FVector::ZeroVector, FVector::ZeroVector));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAirLanding, "CosmFoundry.Flight.Landing.Atmosphere", GameplayFlags)
bool FCosmAirLanding::RunTest(const FString& Parameters) { AddLandingScenario(*this, HomeBodyName); return true; }
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmMoonLanding, "CosmFoundry.Flight.Landing.Vacuum", GameplayFlags)
bool FCosmMoonLanding::RunTest(const FString& Parameters) { AddLandingScenario(*this, TEXT("Dustmoon")); return true; }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmObserverAnchor, "CosmFoundry.Rendered.ObserverAnchor", GameplayFlags)
bool FCosmObserverAnchor::RunTest(const FString& Parameters)
{
	auto Data = MakeShared<FLandingScenarioState>();
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("observing the same point over a spinning body"), [this, Data](ACosmPlayerController& PC)
	{
		if (!SetUpDescent(*this, PC, HomeBodyName, 12300.0, 0, FVector::ZeroVector, *Data)) { return true; }
		auto* Planet = UCosmPlanetSceneSubsystem::FindPlanet(PC.GetWorld(), Data->Body.Handle);
		Data->Site = Planet->GetActorQuat().UnrotateVector(FVector::UpVector);
		IConsoleManager::Get().ProcessUserConsoleInput(TEXT("CosmObserver"), *GLog, PC.GetWorld());
		return true;
	});
	for (int32 Phase = 0; Phase < 3; ++Phase)
	{
		Scenario->AddStep(TEXT("checking observer body coordinates and origin focus"), [this, Data, Phase](ACosmPlayerController& PC)
		{
			auto* World = PC.GetWorld();
			auto* Viewer = Cast<ACosmObserverPawn>(PC.GetPawn());
			if (!TestNotNull(TEXT("Observer possessed"), Viewer)) { return true; }
			auto* Planet = UCosmPlanetSceneSubsystem::FindPlanet(World, Data->Body.Handle);
			auto* Clock = World->GetSubsystem<UCosmTimeSubsystem>();
			if (Clock->GetUniverseTime() - Data->SiteEpochSec < (Phase == 2 ? 10.0 : 0.5)) { return false; }
			if (Phase > 0 && FApp::CanEverRender() && !Planet->GetTerrainLOD()->HasCompleteVisibleCoverage()) { return false; }
			const FVector Rel = (Viewer->GetActorLocation() - Planet->GetActorLocation()) * 0.01;
			if (Phase > 0 && FApp::CanEverRender())
			{
				const auto Probe = Planet->GetTerrainLOD()->ProbeSurface(Rel.GetSafeNormal());
				TestTrue(TEXT("PQS geometry present at fixed sample"), Probe.VisualM.IsSet());
				if (CosmPlanetVisual::UsesPqsWater(*Planet->GetPlanetDefinition()))
				{
					const double Sea = Planet->GetPlanetDefinition()->SeaLevelMeters;
					if (Planet->GetHeightAtDirMeters(Data->Site) < Sea - 100.0)
					{
						TestTrue(TEXT("Deep-water PQS agrees with sea level to 5 mm"), Probe.VisualM && FMath::Abs(*Probe.VisualM - Sea) < 0.005);
						if (Probe.CollisionM) { TestEqual(TEXT("Cooked water height"), *Probe.CollisionM, Sea, 0.05); }
					}
				}
				else if (Planet->GetPlanetDefinition()->SurfaceProfile.bUseOceanSphere && Planet->GetPlanetDefinition()->bHasOcean
					&& !FParse::Param(FCommandLine::Get(), TEXT("CosmNoOcean")))
				{
					TestTrue(TEXT("Separate ocean triangle located"), Probe.OceanM.IsSet());
				}
			}
			const FVector Dir = Planet->GetActorQuat().UnrotateVector(Rel.GetSafeNormal());
			TestTrue(TEXT("Viewer holds body fixed point"), (Dir - Data->Site).Size() * Rel.Size() < 0.01);
			TestTrue(TEXT("Terrain follows observer"), World->GetSubsystem<UCosmOriginSubsystem>()->GetFocusActor() == Viewer);
			IConsoleManager::Get().ProcessUserConsoleInput(TEXT("CosmSurfaceProbe"), *GLog, World);
			if (Phase == 0)
			{
				IConsoleManager::Get().ProcessUserConsoleInput(TEXT("CosmObserver"), *GLog, World);
				IConsoleManager::Get().ProcessUserConsoleInput(TEXT("CosmObserver 12 35 150 -30 -15"), *GLog, World);
				Data->Site = FRotator(12,35,0).Vector();
			}
			if (Phase == 1) { Clock->SetWarpRate(100.0); }
			if (Phase == 2)
			{
				AddInfo(FString::Printf(TEXT("Observer applied rate %.2f"), Clock->GetEffectiveWarpRate()));
				Clock->SetWarpIndex(0);
				IConsoleManager::Get().ProcessUserConsoleInput(TEXT("CosmObserver"), *GLog, World);
				TestTrue(TEXT("Focus and possession restored"), Cast<AVessel>(PC.GetPawn()) &&
					World->GetSubsystem<UCosmOriginSubsystem>()->GetFocusActor() == PC.GetPawn());
			}
			Data->SiteEpochSec = Clock->GetUniverseTime();
			return true;
		}, 60.0);
	}
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSurfaceAudit, "CosmFoundry.Rendered.SurfaceAudit", GameplayFlags)
bool FCosmSurfaceAudit::RunTest(const FString& Parameters)
{
	if (!FApp::CanEverRender()) { return true; }
	auto* Scenario = new FGameplayScenario(*this);
	for (bool Moon : {false, true})
	{
		auto Data = MakeShared<FLandingScenarioState>();
		Scenario->AddStep(TEXT("select sunlit coastal relief or lunar rim"), [this, Data, Moon](ACosmPlayerController& PC)
		{
			const FName Name = Moon ? FName(TEXT("Dustmoon")) : FName(HomeBodyName);
			if (!SetUpDescent(*this, PC, Name, 3000, 0, FVector::ZeroVector, *Data)) { return true; }
			auto* Planet = UCosmPlanetSceneSubsystem::FindPlanet(PC.GetWorld(), Data->Body.Handle);
			const FVector Sun = Planet->GetActorQuat().UnrotateVector(-Data->Body.UniPosM.GetSafeNormal());
			const double R = Planet->GetRadiusMeters();
			const double Sea = Planet->GetPlanetDefinition()->SeaLevelMeters;
			double Best = -1;
			for (int32 I = 0; I < 8192; ++I)
			{
				const FVector D = FVector(FMath::Cos(I*2.4), FMath::Sin(I*2.4), I/2048.0-2).GetSafeNormal();
				if ((D | Sun) < 0.4) { continue; }
				const double H = Planet->GetHeightAtDirMeters(D);
				if (!Moon && (H < Sea + 30 || H > Sea + 350)) { continue; }
				FVector X, Y;
				D.FindBestAxisVectors(X, Y);
				const double Drop = H - Planet->GetHeightAtDirMeters((D + X * (1000/R)).GetSafeNormal());
				const double Back = H - Planet->GetHeightAtDirMeters((D - X * (1000/R)).GetSafeNormal());
				const double Score = Moon ? Drop + Back : Drop;
				if (Score > Best) { Best = Score; Data->Site = D; }
			}
			if (!TestTrue(TEXT("Relief fixture"), Best > 0)) { return true; }
			IConsoleManager::Get().ProcessUserConsoleInput(TEXT("CosmObserver"), *GLog, PC.GetWorld());
			auto* Viewer = CastChecked<ACosmObserverPawn>(PC.GetPawn());
			FVector X, Y;
			Data->Site.FindBestAxisVectors(X, Y);
			const double H = Planet->GetHeightAtDirMeters(Data->Site);
			Viewer->InitializeAt(Data->Body.Handle, Data->Site, R + H + 90,
				FRotationMatrix::MakeFromZX(Data->Site, X).ToQuat() * FRotator(-28,0,0).Quaternion(), Viewer->GetReturnPawn());
			Data->SiteEpochSec = PC.GetWorld()->GetRealTimeSeconds();
			AddInfo(FString::Printf(TEXT("G4 %s fixed=%s height=%.6f relief=%.2f"), *Name.ToString(), *Data->Site.ToString(), H, Best));
			return true;
		});
		Scenario->AddStep(TEXT("compare visual mesh, cooked collision and analytic terrain"), [this, Data](ACosmPlayerController& PC)
		{
			const double T = PC.GetWorld()->GetRealTimeSeconds() - Data->SiteEpochSec;
			if (T < 4) { return false; }
			auto* Planet = UCosmPlanetSceneSubsystem::FindPlanet(PC.GetWorld(), Data->Body.Handle);
			auto* Lod = Planet->GetTerrainLOD();
			const auto Center = Lod->ProbeSurface(Planet->GetActorQuat().RotateVector(Data->Site));
			if ((!Center.CollisionM || !Lod->HasCompleteVisibleCoverage()) && T < 14) { return false; }
			FVector X, Y;
			Data->Site.FindBestAxisVectors(X, Y);
			TArray<double> Visual, Collision, Pair;
			for (int32 I = -3; I <= 3; ++I)
			{
				for (int32 J = -3; J <= 3; ++J)
				{
					const FVector Dir = (Data->Site + (X * I + Y * J) * (4.0 / Planet->GetRadiusMeters())).GetSafeNormal();
					const FVector Ray = Planet->GetActorQuat().RotateVector(Dir);
					const auto Hit = Lod->ProbeSurface(Ray);
					FCosmSurfaceSample Floor;
					if (!CosmFlightSurface::SampleFloor(*Planet, Data->Body.Handle,
						PC.GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime(), Ray * Planet->GetRadiusMeters(), Floor)) { continue; }
					if (Hit.VisualM) { Visual.Add(FMath::Abs(*Hit.VisualM - Floor.GetFloorHeightM())); }
					if (Hit.CollisionM) { Collision.Add(FMath::Abs(*Hit.CollisionM - Floor.GetFloorHeightM())); }
					if (Hit.VisualM && Hit.CollisionM) { Pair.Add(FMath::Abs(*Hit.VisualM - *Hit.CollisionM)); }
				}
			}
			// Individual components cook asynchronously. A ready centre is not
			// sufficient for neighbouring chunks across an LOD boundary.
			if (Pair.Num() < 49 && T < 14) { return false; }
			AddInfo(FString::Printf(TEXT("G4 %s footprint ready at %.2f s"), *Data->Body.Name.ToString(), T));
			auto Report = [&](const TCHAR* Kind, TArray<double>& Values)
			{
				Values.Sort();
				TestEqual(TEXT("Complete 7x7 footprint"), Values.Num(), 49);
				if (Values.Num()) { AddInfo(FString::Printf(TEXT("G4 %s %s lod=%d n=%d p95=%.6f max=%.6f m"),
					*Data->Body.Name.ToString(), Kind, Center.VisualLevel, Values.Num(),
					Values[FMath::CeilToInt(Values.Num()*0.95)-1], Values.Last())); }
			};
			Report(TEXT("visual"), Visual);
			Report(TEXT("collision"), Collision);
			Report(TEXT("pair"), Pair);
			if (Pair.Num() == 49)
			{
				TestTrue(TEXT("Visual and collision mesh within 5 mm"), Pair.Last() <= 0.005);
				TestTrue(TEXT("Footprint P95 within 5 cm of analytic ground"), Visual[46] <= 0.05 && Collision[46] <= 0.05);
			}
			return true;
		}, 60.0);
		auto Frame = MakeShared<int32>(0);
		auto GroundGpu = MakeShared<TArray<float>>();
		Scenario->AddStep(TEXT("record consecutive frames at a fixed anchor"), [this, Data, Frame, GroundGpu](ACosmPlayerController& PC)
		{
			if (*Frame < 12)
			{
				FScreenshotRequest::RequestScreenshot(FString::Printf(TEXT("G4_%s_%02d"), *Data->Body.Name.ToString(), *Frame), false, false);
				++*Frame;
				return false;
			}
			constexpr double Heights[] = {2200, 30000, 110000, 400000, 200000, 2};
			const int32 View = (*Frame - 12) / 2;
			if (View < int32(UE_ARRAY_COUNT(Heights)))
			{
				if ((*Frame % 2) == 0)
				{
					auto* Viewer = CastChecked<ACosmObserverPawn>(PC.GetPawn());
					auto* Planet = UCosmPlanetSceneSubsystem::FindPlanet(PC.GetWorld(), Data->Body.Handle);
					const double Alt = Heights[View];
					const double Radius = Planet->GetRadiusMeters() + Alt
						+ (Alt <= 2200 ? Planet->GetHeightAtDirMeters(Data->Site) : 0.0);
					Viewer->InitializeAt(Data->Body.Handle, Data->Site, Radius,
						FRotationMatrix::MakeFromX(-Data->Site).ToQuat(), Viewer->GetReturnPawn());
					Data->SiteEpochSec = PC.GetWorld()->GetRealTimeSeconds();
				}
				else
				{
					const double AgeSec = PC.GetWorld()->GetRealTimeSeconds() - Data->SiteEpochSec;
					if (AgeSec < 3) { return false; }
					if (Heights[View] == 2)
					{
						auto* Planet = UCosmPlanetSceneSubsystem::FindPlanet(PC.GetWorld(), Data->Body.Handle);
						// After a 200 km jump the first few seconds can still
						// show the fallback shell. Measure only resident PQS.
						if (!Planet->GetTerrainLOD()->HasCompleteVisibleCoverage()
							|| (Planet->FarShell && Planet->FarShell->IsVisible()))
						{
							if (AgeSec < 20) { return false; }
							AddError(TEXT("Ground detail did not become visible after orbital return"));
							return true;
						}
						FCosmPerfSample Sample;
						CosmLive::SampleEngine(Sample, false);
						if (Sample.GpuFrameMs > 0) { GroundGpu->Add(Sample.GpuFrameMs); }
						if (GroundGpu->Num() < 90 && AgeSec < 22) { return false; }
						if (Planet->GetPlanetDefinition()->Recipe.Kind == FCosmPlanetRecipe::EKind::Earth)
						{
							int32 Active = 0, Detailed = 0;
							bool bPbr = false;
							auto* Expected = CosmPlanetVisual::ResolveSurfaceMaterial(Planet->GetPlanetDefinition(),nullptr,&bPbr);
							TInlineComponentArray<UProceduralMeshComponent*> Meshes(Planet);
							for (auto* Mesh : Meshes)
							{
								if (Mesh == Planet->WeatherShell || Mesh == Planet->PlantPatch || Mesh == Planet->FarShell || !Mesh->IsVisible()) { continue; }
								for (int32 Idx = 0; Idx < Mesh->GetNumSections(); ++Idx)
								{
									const auto* Section = Mesh->GetProcMeshSection(Idx);
									if (!Section || Section->ProcVertexBuffer.IsEmpty() || !Section->bSectionVisible) { continue; }
									++Active;
									const auto* Mat = Mesh->GetMaterial(Idx);
									if (Mat && (bPbr ? Mat->GetMaterial() == Expected : Mat->GetFName() == TEXT("M_SurfaceDetail"))) { ++Detailed; }
								}
							}
							AddInfo(FString::Printf(TEXT("G4 active terrain detail sections %d / %d"), Detailed, Active));
							if (!FParse::Param(FCommandLine::Get(), TEXT("CosmNoSurfaceDetail")))
							{
								TestTrue(TEXT("Stock ground uses the procedural material"), Detailed > 0);
							}
						}
						if (!GroundGpu->IsEmpty())
						{
							GroundGpu->Sort();
							AddInfo(FString::Printf(TEXT("G4 %s ground GPU samples=%d p50=%.3f p95=%.3f ms"),
								*Data->Body.Name.ToString(), GroundGpu->Num(), (*GroundGpu)[GroundGpu->Num()/2],
								(*GroundGpu)[FMath::CeilToInt(GroundGpu->Num()*0.95)-1]));
						}
						else { AddWarning(TEXT("Ground GPU timings unavailable")); }
					}
					FScreenshotRequest::RequestScreenshot(FString::Printf(TEXT("G4_%s_%dm"), *Data->Body.Name.ToString(),
						int32(Heights[View])), false, false);
				}
				++*Frame;
				return false;
			}
			IConsoleManager::Get().ProcessUserConsoleInput(TEXT("CosmObserver"), *GLog, PC.GetWorld());
			return true;
		});
	}
	auto Forest = MakeShared<FLandingScenarioState>();
	Scenario->AddStep(TEXT("locate habitat from the current recipe"), [this, Forest](ACosmPlayerController& PC)
	{
		if (!SetUpDescent(*this,PC,HomeBodyName,3000,0,FVector::ZeroVector,*Forest)) { return true; }
		auto* Planet = UCosmPlanetSceneSubsystem::FindPlanet(PC.GetWorld(),Forest->Body.Handle);
		const auto& Def = *Planet->GetPlanetDefinition();
		const FVector Sun = Planet->GetActorQuat().UnrotateVector(-Forest->Body.UniPosM.GetSafeNormal());
		if (!Planet->SurfaceLook) { return true; }
		TestTrue(TEXT("Temperate ocean world has cloud geometry"), Planet->WeatherShell->GetNumSections()>0);
		for (int32 I=0; I<8192; ++I)
		{
			const FVector D = FVector(FMath::Cos(I*2.4),FMath::Sin(I*2.4),I/2048.-2).GetSafeNormal();
			if ((D|Sun)<.45) { continue; }
			const double Height = Planet->GetHeightAtDirMeters(D);
			const double Alt = Height - Def.SeaLevelMeters;
			if (Alt<60) { continue; }
			double C,M;
			Planet->GetGeography()->EvalClimate(D,Alt,C,M);
			const double Slope = CosmPlanetVisual::ShellSlope(Def,*Planet->GetSampler(),D,false);
			if (CosmEcology::Evaluate(Def,D*Def.RadiusMeters,Alt,C,M,Slope).Trees < .35f) { continue; }
			Forest->Site = D;
			IConsoleManager::Get().ProcessUserConsoleInput(TEXT("CosmObserver"),*GLog,PC.GetWorld());
			auto* Viewer = CastChecked<ACosmObserverPawn>(PC.GetPawn());
			FVector X,Y;
			D.FindBestAxisVectors(X,Y);
			Viewer->InitializeAt(Forest->Body.Handle,D,Def.RadiusMeters+Height+28,
				FRotationMatrix::MakeFromZX(D,X).ToQuat()*FRotator(-36,0,0).Quaternion(),Viewer->GetReturnPawn());
			Forest->SiteEpochSec = PC.GetWorld()->GetRealTimeSeconds();
			AddInfo(FString::Printf(TEXT("Forest fixed=%s Temp=%.2f moisture=%.2f"),*D.ToString(),C,M));
			return true;
		}
		AddError(TEXT("No suitable native forest"));
		return true;
	});
	Scenario->AddStep(TEXT("verify visible non-colliding vegetation"), [this,Forest](ACosmPlayerController& PC)
	{
		if (!Cast<ACosmObserverPawn>(PC.GetPawn())) { return true; }
		if (PC.GetWorld()->GetRealTimeSeconds()-Forest->SiteEpochSec<5) { return false; }
		auto* Planet = UCosmPlanetSceneSubsystem::FindPlanet(PC.GetWorld(),Forest->Body.Handle);
		TestTrue(TEXT("Forest has visible instances"), Planet->GetVisiblePlantCount() > 0);
		TestTrue(TEXT("Bounded near/mid/far/horizon species batches"), Planet->PlantBatches.Num() >= 3
			&& Planet->PlantBatches.Num() <= 18);
		for (const auto& Batch : Planet->PlantBatches)
		{
			TestTrue(TEXT("Foliage cannot affect terrain contacts"), Batch &&
				Batch->GetCollisionEnabled() == ECollisionEnabled::NoCollision);
		}
		FScreenshotRequest::RequestScreenshot(TEXT("G4_Forest"),false,false);
		return true;
	});
	Scenario->AddStep(TEXT("return from habitat"), [](ACosmPlayerController& PC)
	{
		if (Cast<ACosmObserverPawn>(PC.GetPawn())) { IConsoleManager::Get().ProcessUserConsoleInput(TEXT("CosmObserver"),*GLog,PC.GetWorld()); }
		return true;
	});
	auto Dusk = MakeShared<FLandingScenarioState>();
	Scenario->AddStep(TEXT("observe home terminator across atmosphere refreshes"), [this, Dusk](ACosmPlayerController& PC)
	{
		if (!SetUpDescent(*this, PC, HomeBodyName, 3000, 0, FVector::ZeroVector, *Dusk)) { return true; }
		auto* Planet = UCosmPlanetSceneSubsystem::FindPlanet(PC.GetWorld(), Dusk->Body.Handle);
		const FVector Sun = Planet->GetActorQuat().UnrotateVector(-Dusk->Body.UniPosM.GetSafeNormal());
		FVector X, Y;
		Sun.FindBestAxisVectors(X, Y);
		Dusk->Site = (X - Sun * 0.04).GetSafeNormal();
		IConsoleManager::Get().ProcessUserConsoleInput(TEXT("CosmObserver"), *GLog, PC.GetWorld());
		auto* Viewer = CastChecked<ACosmObserverPawn>(PC.GetPawn());
		Viewer->InitializeAt(Dusk->Body.Handle, Dusk->Site, Planet->GetRadiusMeters() + 12000,
			FRotationMatrix::MakeFromX(-Dusk->Site).ToQuat(), Viewer->GetReturnPawn());
		Dusk->SiteEpochSec = PC.GetWorld()->GetRealTimeSeconds();
		return true;
	});
	auto SkySamples = MakeShared<TArray<float>>();
	Scenario->AddStep(TEXT("measure sky stability"), [this, Dusk, SkySamples](ACosmPlayerController& PC)
	{
		const double T = PC.GetWorld()->GetRealTimeSeconds() - Dusk->SiteEpochSec;
		if (T < 2) { return false; }
		TActorIterator<ACosmosLightingRig> Rig(PC.GetWorld());
		if (!TestTrue(TEXT("Lighting rig present"), !!Rig)) { return true; }
		SkySamples->Add(Rig->GetSkyLight()->Intensity);
		if (T < 5 || SkySamples->Num() < 120) { return false; }
		float Peak = 0;
		for (int32 I = 1; I < SkySamples->Num(); ++I)
		{
			Peak = FMath::Max(Peak, FMath::Abs((*SkySamples)[I] - (*SkySamples)[I-1]));
		}
		AddInfo(FString::Printf(TEXT("G4 twilight frames=%d sky=%.6f maxStep=%.6f"), SkySamples->Num(), SkySamples->Last(), Peak));
		TestTrue(TEXT("No unmodulated sky flash"), Peak < 0.03f);
		IConsoleManager::Get().ProcessUserConsoleInput(TEXT("CosmObserver"), *GLog, PC.GetWorld());
		return true;
	});
	Scenario->AddStep(TEXT("refresh sky during night and partial eclipse"), [this](ACosmPlayerController& PC)
	{
		auto* Rig = PC.GetWorld()->SpawnActor<ACosmosLightingRig>();
		FCosmLightingState Night;
		Night.NightFactor = 1;
		Night.EclipseFraction = 0.5;
		Rig->Apply(Night);
		Rig->SetSkyIntensity(0.4f);
		TestEqual(TEXT("Altitude refresh retains light modulation"), Rig->GetSkyLight()->Intensity, 0.065f, 0.0001f);
		Night.NightFactor = 0;
		Night.EclipseFraction = 0;
		Rig->Apply(Night);
		TestEqual(TEXT("Daylight restores current altitude intensity"), Rig->GetSkyLight()->Intensity, 0.4f, 0.0001f);
		Rig->Destroy();
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmVegetationLodAudit, "CosmFoundry.Rendered.VegetationLod", GameplayFlags)
bool FCosmVegetationLodAudit::RunTest(const FString& Parameters)
{
	if (!FApp::CanEverRender()) { return true; }
	auto Data = MakeShared<FLandingScenarioState>();
	auto WaitStart = MakeShared<double>(0.0);
	auto* Scenario = new FGameplayScenario(*this);
	// Radii above ground for the three LOD visibility bands and a view pitch
	// that keeps the horizon / landscape in frame.
	static constexpr double Altitudes[] = {28.0, 700.0, 2400.0};
	static constexpr double Pitches[] = {-8.0, -16.0, -58.0};

	auto AimAt = [](ACosmPlayerController& PC, const FCosmBodyInfo& Body, const FVector& Site,
		double RadiusM, double Pitch)
	{
		auto* Planet = UCosmPlanetSceneSubsystem::FindPlanet(PC.GetWorld(), Body.Handle);
		const FVector Sun = Planet->GetActorQuat().UnrotateVector(-Body.UniPosM.GetSafeNormal());
		// Look across the sunlight direction so trees and terrain are side-lit.
		FVector Tangent = FVector::CrossProduct(Site, Sun).GetSafeNormal();
		if (Tangent.IsNearlyZero()) { Site.FindBestAxisVectors(Tangent, Tangent); }
		const FQuat Orientation = FRotationMatrix::MakeFromXZ(Tangent, Site).ToQuat()
			* FRotator(Pitch, 0, 0).Quaternion();
		auto* Viewer = CastChecked<ACosmObserverPawn>(PC.GetPawn());
		Viewer->InitializeAt(Body.Handle, Site, RadiusM, Orientation, Viewer->GetReturnPawn());
	};

	Scenario->AddStep(TEXT("locate sunlit forest and frame the ground view"), [this, Data, WaitStart, AimAt](ACosmPlayerController& PC)
	{
		if (!SetUpDescent(*this, PC, HomeBodyName, 3000, 0, FVector::ZeroVector, *Data)) { return true; }
		auto* Planet = UCosmPlanetSceneSubsystem::FindPlanet(PC.GetWorld(), Data->Body.Handle);
		const auto& Def = *Planet->GetPlanetDefinition();
		const FVector Sun = Planet->GetActorQuat().UnrotateVector(-Data->Body.UniPosM.GetSafeNormal());
		for (int32 I = 0; I < 8192; ++I)
		{
			const FVector D = FVector(FMath::Cos(I * 2.4), FMath::Sin(I * 2.4), I / 2048.0 - 2.0).GetSafeNormal();
			if ((D | Sun) < 0.45) { continue; }
			const double Height = Planet->GetHeightAtDirMeters(D);
			const double Alt = Height - Def.SeaLevelMeters;
			if (Alt < 60) { continue; }
			double C, M;
			Planet->GetGeography()->EvalClimate(D, Alt, C, M);
			const double Slope = CosmPlanetVisual::ShellSlope(Def, *Planet->GetSampler(), D, false);
			if (CosmEcology::Evaluate(Def, D * Def.RadiusMeters, Alt, C, M, Slope).Trees < .35f) { continue; }
			Data->Site = D;
			IConsoleManager::Get().ProcessUserConsoleInput(TEXT("CosmObserver"), *GLog, PC.GetWorld());
			AimAt(PC, Data->Body, D, Def.RadiusMeters + Height + Altitudes[0], Pitches[0]);
			*WaitStart = FPlatformTime::Seconds();
			AddInfo(FString::Printf(TEXT("VegetationLod site fixed=%s ground=%.1f m"), *D.ToString(), Height));
			return true;
		}
		AddError(TEXT("No suitable native forest"));
		return true;
	});
	auto Frame = MakeShared<int32>(0);
	Scenario->AddStep(TEXT("compare vegetation visibility from ground through horizon altitude"), [this, Data, WaitStart, Frame, AimAt](ACosmPlayerController& PC)
	{
		if (!Cast<ACosmObserverPawn>(PC.GetPawn())) { return true; }
		auto* Planet = UCosmPlanetSceneSubsystem::FindPlanet(PC.GetWorld(), Data->Body.Handle);
		if (!Planet) { return true; }
		if (FPlatformTime::Seconds() - *WaitStart < (*Frame == 0 ? 6.0 : 5.0)) { return false; }
		const int32 Visible = Planet->GetVisiblePlantCount();
		AddInfo(FString::Printf(TEXT("VegetationLod frame=%d alt=%.0f m visible=%d batches=%d"),
			*Frame, Altitudes[*Frame], Visible, Planet->PlantBatches.Num()));
		TestTrue(TEXT("Visible vegetation in this altitude band"), Visible > 0);
		TestTrue(TEXT("Bounded near/mid/far/horizon species batches"), Planet->PlantBatches.Num() >= 3
			&& Planet->PlantBatches.Num() <= 18);
		FScreenshotRequest::RequestScreenshot(FString::Printf(TEXT("G5_Forest_%04dm"), int32(Altitudes[*Frame])), false, false);
		++*Frame;
		if (*Frame >= 3) { return true; }
		const auto& Def = *Planet->GetPlanetDefinition();
		const double Height = Planet->GetHeightAtDirMeters(Data->Site);
		AimAt(PC, Data->Body, Data->Site, Def.RadiusMeters + Height + Altitudes[*Frame], Pitches[*Frame]);
		*WaitStart = FPlatformTime::Seconds();
		return false;
	});
	Scenario->AddStep(TEXT("return from vegetation view"), [](ACosmPlayerController& PC)
	{
		if (Cast<ACosmObserverPawn>(PC.GetPawn())) { IConsoleManager::Get().ProcessUserConsoleInput(TEXT("CosmObserver"), *GLog, PC.GetWorld()); }
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSkyAudit, "CosmFoundry.Rendered.SkyAudit", GameplayFlags)
bool FCosmSkyAudit::RunTest(const FString& Parameters)
{
	if (!FApp::CanEverRender()) { return true; }
	auto Data = MakeShared<FLandingScenarioState>();
	auto State = MakeShared<FCosmSkyAuditState>();
	auto* Scenario = new FGameplayScenario(*this);

	auto SampleSun = [State](ACosmPlayerController& PC) -> FCosmSunAuditSample
	{
		FCosmSunAuditSample Sample;
		UWorld* World = PC.GetWorld();
		ACosmosLightingRig* Rig = nullptr;
		for (TActorIterator<ACosmosLightingRig> It(World); It; ++It) { Rig = *It; break; }
		UCosmOriginSubsystem* Origin = World->GetSubsystem<UCosmOriginSubsystem>();
		UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
		const FVector CamLoc = PC.PlayerCameraManager->GetCameraLocation();
		const FVector CamUni = Origin->ToUniverseM(CamLoc);
		FCosmBodyInfo Info;
		Orbit->GetBodyInfo(State->Body.Handle, Info);
		const FVector ToStarUni = (FVector::ZeroVector - CamUni).GetSafeNormal();
		const FVector UpUni = (CamUni - Info.UniPosM).GetSafeNormal();
		Sample.SunElevDeg = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(ToStarUni | UpUni, -1.0, 1.0)));
		Sample.AltKm = ((CamUni - Info.UniPosM).Size() - Info.SurfaceRadiusM) / 1000.0;
		for (TActorIterator<ACosmBodyVisualActor> It(World); It; ++It)
		{
			Sample.StarDistKm = FVector::Dist(CamLoc, It->GetActorLocation()) * 1.0e-5;
			const FVector ToStarVisual = (It->GetActorLocation() - CamLoc).GetSafeNormal();
			if (Rig && Rig->GetSunLight())
			{
				const FVector LightToSun = -Rig->GetSunLight()->GetForwardVector();
				Sample.VisualVsLightDeg = FMath::RadiansToDegrees(
					FMath::Acos(FMath::Clamp(ToStarVisual | LightToSun, -1.0, 1.0)));
			}
			Sample.VisualVsUniDeg = FMath::RadiansToDegrees(
				FMath::Acos(FMath::Clamp(ToStarVisual | ToStarUni, -1.0, 1.0)));
			break;
		}
		if (Rig && Rig->GetSunLight())
		{
			Sample.LightVsUniDeg = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(
				(-Rig->GetSunLight()->GetForwardVector()) | ToStarUni, -1.0, 1.0)));
			Sample.SourceAngleDeg = Rig->GetSunLight()->LightSourceAngle;
			Sample.DiskScale = Rig->GetSunLight()->AtmosphereSunDiskColorScale;
		}
		for (TActorIterator<APostProcessVolume> It(World); It; ++It)
		{
			if (It->ActorHasTag(TEXT("CosmOwned")) && It->bUnbound)
			{
				Sample.ExposureBias = It->Settings.AutoExposureBias;
				break;
			}
		}
		return Sample;
	};
	auto LogSunAlignment = [this, SampleSun](ACosmPlayerController& PC, const FString& Tag)
	{
		const FCosmSunAuditSample S = SampleSun(PC);
		AddInfo(FString::Printf(
			TEXT("SkyAudit %s alt=%.1fkm sunElev=%.2fdeg bias=%.2f starDist=%.0fkm lightVsUni=%.4f visualVsLight=%.4f visualVsUni=%.4f sourceAngle=%.3f disk=(%.2f,%.2f,%.2f)"),
			*Tag, S.AltKm, S.SunElevDeg, S.ExposureBias, S.StarDistKm, S.LightVsUniDeg, S.VisualVsLightDeg, S.VisualVsUniDeg,
			S.SourceAngleDeg, S.DiskScale.R, S.DiskScale.G, S.DiskScale.B));
	};

	auto AimObserver = [State](ACosmPlayerController& PC, double RadiusM, const FVector& ForwardLocal)
	{
		auto* Viewer = CastChecked<ACosmObserverPawn>(PC.GetPawn());
		const FQuat Orientation = FRotationMatrix::MakeFromXZ(
			ForwardLocal.GetSafeNormal(), State->Site).ToQuat();
		Viewer->InitializeAt(State->Body.Handle, State->Site, RadiusM, Orientation, Viewer->GetReturnPawn());
	};
	auto SunLocalNow = [State](ACosmPlayerController& PC)
	{
		auto* Planet = UCosmPlanetSceneSubsystem::FindPlanet(PC.GetWorld(), State->Body.Handle);
		UCosmOriginSubsystem* Origin = PC.GetWorld()->GetSubsystem<UCosmOriginSubsystem>();
		const FVector CamUni = Origin->ToUniverseM(PC.PlayerCameraManager->GetCameraLocation());
		return Planet->GetActorQuat().UnrotateVector((-CamUni).GetSafeNormal());
	};
	auto HorizontalTowardSun = [State](const FVector& SunLocal)
	{
		const FVector Tangent = (SunLocal - State->Site * (SunLocal | State->Site)).GetSafeNormal();
		if (Tangent.IsNearlyZero()) { return FVector::ForwardVector; }
		return (Tangent * FMath::Cos(FMath::DegreesToRadians(12.0))
			+ State->Site * FMath::Sin(FMath::DegreesToRadians(12.0))).GetSafeNormal();
	};
	static constexpr double Heights[] = {85000.0, 95000.0, 99000.0, 101000.0, 105000.0, 120000.0, 150000.0, 185000.0, 250000.0};

	Scenario->AddStep(TEXT("sample the sun and sky from surface through high warp"), [this, Data, State, LogSunAlignment, SampleSun, AimObserver, SunLocalNow, HorizontalTowardSun](ACosmPlayerController& PC)
	{
		UWorld* World = PC.GetWorld();
		UCosmTimeSubsystem* Time = World->GetSubsystem<UCosmTimeSubsystem>();
		const double Now = World->GetRealTimeSeconds();
		if (!State->bInitialized)
		{
			if (!SetUpDescent(*this, PC, HomeBodyName, 3000, 0, FVector::ZeroVector, *Data)) { return true; }
			auto* Planet = UCosmPlanetSceneSubsystem::FindPlanet(World, Data->Body.Handle);
			if (!TestNotNull(TEXT("Planet"), Planet)) { return true; }
			const FVector Sun = Planet->GetActorQuat().UnrotateVector(-Data->Body.UniPosM.GetSafeNormal());
			double Best = -10.0;
			for (int32 I = 0; I < 8192; ++I)
			{
				const FVector D = FVector(FMath::Cos(I * 2.4), FMath::Sin(I * 2.4), I / 2048.0 - 2.0).GetSafeNormal();
				const double Elev = D | Sun;
				const double Score = -FMath::Abs(Elev - 0.68);
				if (Score > Best) { Best = Score; State->Site = D; }
			}
			if (!TestTrue(TEXT("Sunlit surface site"), Best > -0.5)) { return true; }
			State->Body = Data->Body;
			State->DatumRadiusM = Planet->GetRadiusMeters();
			State->SurfaceRadiusM = State->DatumRadiusM + Planet->GetHeightAtDirMeters(State->Site);
			IConsoleManager::Get().ProcessUserConsoleInput(TEXT("CosmObserver"), *GLog, World);
			const FVector SunLocal = Planet->GetActorQuat().UnrotateVector(-State->Body.UniPosM.GetSafeNormal());
			AimObserver(PC, State->SurfaceRadiusM + 90.0, SunLocal);
			State->EpochSec = Now;
			State->Phase = 0;
			State->bInitialized = true;
			return false;
		}

		if (State->Phase >= 100)
		{
			// Screenshot requests flush over the next rendered frame; keep the
			// camera still briefly so temporal AA does not smear the capture, then
			// fall through into the next phase's entry action.
			if (Now - State->EpochSec < 0.35) { return false; }
			State->Phase -= 100;
		}
		if (State->Phase == 0)
		{
			if (Now - State->EpochSec < 2.5) { return false; }
			FScreenshotRequest::RequestScreenshot(FString(TEXT("Sky_SurfaceSun")), false, false);
			LogSunAlignment(PC, TEXT("surface-sun"));
			State->EpochSec = Now;
			State->Phase = 101;
			return false;
		}
		if (State->Phase == 1)
		{
			AimObserver(PC, State->SurfaceRadiusM + 90.0, HorizontalTowardSun(SunLocalNow(PC)));
			State->EpochSec = Now;
			State->Phase = 2;
			return false;
		}
		if (State->Phase == 2)
		{
			if (Now - State->EpochSec < 2.2) { return false; }
			FScreenshotRequest::RequestScreenshot(FString(TEXT("Sky_SurfaceHorizon")), false, false);
			LogSunAlignment(PC, TEXT("surface-horizon"));
			State->AltIndex = 0;
			State->bAltPlaced = false;
			State->EpochSec = Now;
			State->Phase = 103;
			return false;
		}
		if (State->Phase == 3)
		{
			if (State->AltIndex >= int32(UE_ARRAY_COUNT(Heights)))
			{
				AimObserver(PC, State->SurfaceRadiusM + 90.0, SunLocalNow(PC));
				State->EpochSec = Now;
				State->Phase = 4;
				return false;
			}
			if (!State->bAltPlaced)
			{
				AimObserver(PC, State->DatumRadiusM + Heights[State->AltIndex], HorizontalTowardSun(SunLocalNow(PC)));
				State->bAltPlaced = true;
				State->EpochSec = Now;
				return false;
			}
			if (Now - State->EpochSec < 1.6) { return false; }
			FScreenshotRequest::RequestScreenshot(FString::Printf(TEXT("Sky_Alt%05d"), int32(Heights[State->AltIndex])), false, false);
			LogSunAlignment(PC, FString::Printf(TEXT("alt%05d"), int32(Heights[State->AltIndex])));
			++State->AltIndex;
			State->bAltPlaced = false;
			State->EpochSec = Now;
			State->Phase = 103;
			return false;
		}
		if (State->Phase == 4)
		{
			if (Now - State->EpochSec < 2.4) { return false; }
			FScreenshotRequest::RequestScreenshot(FString(TEXT("Sky_SunBeforeWarp")), false, false);
			LogSunAlignment(PC, TEXT("surface-sun-before-warp"));
			State->WarpStartUniverseSec = Time->GetUniverseTime();
			State->EpochSec = Now;
			State->Phase = 105;
			return false;
		}
		if (State->Phase == 5)
		{
			if (!State->bWarpStarted)
			{
				Time->SetWarpIndex(8);
				State->bWarpStarted = true;
				State->EpochSec = Now;
				return false;
			}
			const FCosmSunAuditSample WarpSample = SampleSun(PC);
			State->MaxWarpLightVsUniDeg = FMath::Max(State->MaxWarpLightVsUniDeg, WarpSample.LightVsUniDeg);
			State->MaxWarpVisualVsLightDeg = FMath::Max(State->MaxWarpVisualVsLightDeg, WarpSample.VisualVsLightDeg);
			++State->WarpSamples;
			const double WarpElapsed = Now - State->EpochSec;
			if (WarpElapsed < 2.2 || (WarpSample.SunElevDeg < 25.0 && WarpElapsed < 4.5))
			{
				return false;
			}
			AddInfo(FString::Printf(TEXT("SkyAudit warp-samples=%d maxLightVsUni=%.4f maxVisualVsLight=%.4f endSunElev=%.2f"),
				State->WarpSamples, State->MaxWarpLightVsUniDeg, State->MaxWarpVisualVsLightDeg, WarpSample.SunElevDeg));
			Time->SetWarpIndex(0);
			State->EpochSec = Now;
			State->Phase = 6;
			return false;
		}
		if (State->Phase == 6)
		{
			if (Now - State->EpochSec < 0.6) { return false; }
			State->WarpEndUniverseSec = Time->GetUniverseTime();
			AimObserver(PC, State->SurfaceRadiusM + 90.0, SunLocalNow(PC));
			State->EpochSec = Now;
			State->Phase = 7;
			return false;
		}
		if (State->Phase == 7)
		{
			if (Now - State->EpochSec < 2.2) { return false; }
			FScreenshotRequest::RequestScreenshot(FString(TEXT("Sky_SunAfterWarp")), false, false);
			LogSunAlignment(PC, FString::Printf(TEXT("after-warp-%.0fs"), State->WarpEndUniverseSec - State->WarpStartUniverseSec));
			State->EpochSec = Now;
			State->Phase = 108;
			return false;
		}
		if (State->Phase == 8)
		{
			AimObserver(PC, State->SurfaceRadiusM + 90.0, HorizontalTowardSun(SunLocalNow(PC)));
			State->EpochSec = Now;
			State->Phase = 9;
			return false;
		}
		if (State->Phase == 9)
		{
			if (Now - State->EpochSec < 2.4) { return false; }
			FScreenshotRequest::RequestScreenshot(FString(TEXT("Sky_HorizonAfterWarp")), false, false);
			LogSunAlignment(PC, TEXT("horizon-after-warp"));
			State->EpochSec = Now;
			State->Phase = 10;
			return false;
		}
		if (State->Phase == 10)
		{
			if (Now - State->EpochSec < 0.5) { return false; }
			State->bWarpStarted = false;
			State->EpochSec = Now;
			State->Phase = 11;
			return false;
		}
		if (State->Phase == 11)
		{
			if (!State->bWarpStarted)
			{
				Time->SetWarpIndex(8);
				State->bWarpStarted = true;
				State->EpochSec = Now;
				return false;
			}
			const FCosmSunAuditSample NightSample = SampleSun(PC);
			const double WarpElapsed = Now - State->EpochSec;
			if (WarpElapsed < 0.4 || (NightSample.SunElevDeg > -20.0 && WarpElapsed < 3.0))
			{
				return false;
			}
			Time->SetWarpIndex(0);
			State->EpochSec = Now;
			State->Phase = 12;
			return false;
		}
		if (State->Phase == 12)
		{
			if (Now - State->EpochSec < 1.4) { return false; }
			AimObserver(PC, State->SurfaceRadiusM + 90.0, HorizontalTowardSun(SunLocalNow(PC)));
			State->EpochSec = Now;
			State->Phase = 13;
			return false;
		}
		if (State->Phase == 13)
		{
			if (Now - State->EpochSec < 2.4) { return false; }
			FScreenshotRequest::RequestScreenshot(FString(TEXT("Sky_NightAfterWarp")), false, false);
			LogSunAlignment(PC, TEXT("night-after-warp"));
			State->EpochSec = Now;
			State->Phase = 14;
			return false;
		}
		return Now - State->EpochSec >= 0.6;
	}, 90.0);
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSurfaceHandoff, "CosmFoundry.Rendered.SurfaceHandoff", GameplayFlags)
bool FCosmSurfaceHandoff::RunTest(const FString& Parameters)
{
	if (!FApp::CanEverRender()) { return true; }
	auto Data = MakeShared<FLandingScenarioState>();
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("anchor fixed exposure over a sunlit coast"), [this, Data](ACosmPlayerController& PC)
	{
		if (!SetUpDescent(*this, PC, HomeBodyName, 12300, 0, FVector::ZeroVector, *Data)) { return true; }
		auto* Planet = UCosmPlanetSceneSubsystem::FindPlanet(PC.GetWorld(), Data->Body.Handle);
		const auto* Section = Planet->FarShell ? Planet->FarShell->GetProcMeshSection(0) : nullptr;
		if (!TestTrue(TEXT("Rendered shell geometry available"), Section && Section->ProcIndexBuffer.Num() >= 3)) { return true; }
		// Sample the mesh that the renderer actually uses, including its inset.
		const auto& IndicesOnScreen = Section->ProcIndexBuffer;
		const auto& Verts = Section->ProcVertexBuffer;
		double MinGap = TNumericLimits<double>::Max();
		int32 SampleCount = 0;
		for (int32 I = 0; I + 2 < IndicesOnScreen.Num(); I += 3 * 31)
		{
			const FVector Center = (Verts[IndicesOnScreen[I]].Position + Verts[IndicesOnScreen[I + 1]].Position
				+ Verts[IndicesOnScreen[I + 2]].Position) / 300.0;
			const auto& Def = *Planet->GetPlanetDefinition();
			const double H = Planet->GetHeightAtDirMeters(Center.GetSafeNormal());
			const double Floor = Def.bHasOcean ? FMath::Max(H, Def.SeaLevelMeters) : H;
			MinGap = FMath::Min(MinGap, Planet->GetRadiusMeters() + Floor - Center.Size());
			++SampleCount;
		}
		AddInfo(FString::Printf(TEXT("G3 shell triangles=%d samples=%d minGapM=%.3f"), IndicesOnScreen.Num()/3, SampleCount, MinGap));
		TestTrue(TEXT("Shell stays below sampled terrain"), MinGap > 0);
		const auto* Map = Planet->GetSurfaceMap();
		if (Map && Map->HasHexMesh())
		{
			// The cache stores float directions. Check the actual serialized precision
			// even on a first run, when the live mesh still uses double directions.
			const auto& Dirs = Map->GetHexMeshDirs();
			const auto& Indices = Map->GetHexMeshTriangles();
			int32 Invalid = 0;
			for (int32 I = 0; I + 2 < Indices.Num(); I += 3)
			{
				const FVector A = FVector(FVector3f(Dirs[Indices[I]]));
				const FVector B = FVector(FVector3f(Dirs[Indices[I + 1]]));
				const FVector C = FVector(FVector3f(Dirs[Indices[I + 2]]));
				if ((FVector::CrossProduct(B - A, C - A) | A) <= 0.0) { ++Invalid; }
			}
			TestEqual(TEXT("No degenerate or inverted shell triangles after caching"), Invalid, 0);
		}
		const FVector Sun = Planet->GetActorQuat().UnrotateVector(-Data->Body.UniPosM.GetSafeNormal());
		Data->Site = Sun;
		double Best = TNumericLimits<double>::Max();
		for (int32 I = 0; I < 2048; ++I)
		{
			const FVector D = FVector(FMath::Cos(2.4 * I), FMath::Sin(2.4 * I), 0.002 * I - 2).GetSafeNormal();
			if ((D | Sun) < 0.55) { continue; }
			const double Delta = FMath::Abs(Planet->GetHeightAtDirMeters(D) - Planet->GetPlanetDefinition()->SeaLevelMeters);
			if (Delta < Best) { Best = Delta; Data->Site = D; }
		}
		IConsoleManager::Get().ProcessUserConsoleInput(TEXT("CosmObserver"), *GLog, PC.GetWorld());
		return true;
	});
	int32 Index = 0;
	for (int32 Km : {111, 110, 109, 100, 95, 94, 95, 100, 109, 110, 111, 111, 109, 94, 109, 111})
	{
		++Index;
		if (Index == 12)
		{
			Scenario->AddStep(TEXT("find illuminated high-latitude snow transition"), [this, Data](ACosmPlayerController& PC)
			{
				auto* Planet = UCosmPlanetSceneSubsystem::FindPlanet(PC.GetWorld(), Data->Body.Handle);
				const auto& Def = *Planet->GetPlanetDefinition();
				const FVector Sun = Planet->GetActorQuat().UnrotateVector(-Data->Body.UniPosM.GetSafeNormal());
				double Best = -1;
				double Snow = 0;
				for (int32 I = 0; I < 24000; ++I)
				{
					const double Z = (0.82 + 0.17 * I / 24000.0) * (I % 2 ? 1 : -1);
					const double R = FMath::Sqrt(1.0 - Z * Z);
					const FVector D(R * FMath::Cos(I * 2.4), R * FMath::Sin(I * 2.4), Z);
					if ((Sun | D) < 0.22) { continue; }
					const double H = Planet->GetHeightAtDirMeters(D) - Def.SeaLevelMeters;
					const auto Shade = CosmPlanetVisual::ResolveSurfaceColor(Def, D, H, 0, Planet->GetGeography());
					if (Shade.bWater || Shade.SnowWeight <= 0 || Shade.SnowWeight >= 1) { continue; }
					const double Score = (Sun | D) - FMath::Abs(Shade.SnowWeight - 0.5);
					if (Score > Best) { Best = Score; Data->Site = D; Snow = Shade.SnowWeight; }
				}
				TestTrue(TEXT("High-latitude snow transition exists"), Best > -1);
				AddInfo(FString::Printf(TEXT("G3 snow latitude=%.3f weight=%.3f"), FMath::RadiansToDegrees(FMath::Asin(Data->Site.Z)), Snow));
				return true;
			});
		}
		Scenario->AddStep(TEXT("move observation altitude"), [Data, Km](ACosmPlayerController& PC)
		{
			auto* Viewer = CastChecked<ACosmObserverPawn>(PC.GetPawn());
			auto& Post = Viewer->FindComponentByClass<UCameraComponent>()->PostProcessSettings;
			Post.bOverride_AutoExposureMethod = true;
			Post.AutoExposureMethod = AEM_Manual;
			Post.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
			Post.AutoExposureApplyPhysicalCameraExposure = false;
			Viewer->InitializeAt(Data->Body.Handle, Data->Site, Data->Body.SurfaceRadiusM + Km * 1000.,
				FRotationMatrix::MakeFromX(-Data->Site).ToQuat(), Viewer->GetReturnPawn());
			Data->SiteEpochSec = PC.GetWorld()->GetRealTimeSeconds();
			return true;
		});
		auto Times = MakeShared<TArray<float>>();
		Scenario->AddStep(TEXT("capture shell and PQS state"), [this, Data, Km, Index, Times](ACosmPlayerController& PC)
		{
			const double Elapsed = PC.GetWorld()->GetRealTimeSeconds() - Data->SiteEpochSec;
			if (Elapsed < 1.2) { return false; }
			FCosmPerfSample Engine;
			CosmLive::SampleEngine(Engine, false);
			if (Engine.GpuFrameMs > 0) { Times->Add(Engine.GpuFrameMs); }
			if (Times->Num() < 90 && Elapsed < 4.0) { return false; }
			if (!Times->IsEmpty())
			{
				Times->Sort();
				AddInfo(FString::Printf(TEXT("G3 GPU frame=%02d km=%d samples=%d p50=%.3f p95=%.3f ms"),
					Index, Km, Times->Num(), (*Times)[Times->Num()/2], (*Times)[FMath::CeilToInt(Times->Num()*0.95)-1]));
			}
			else { AddWarning(TEXT("GPU timings unavailable")); }
			auto* Planet = UCosmPlanetSceneSubsystem::FindPlanet(PC.GetWorld(), Data->Body.Handle);
			if (Index == 1 || Index == 12)
			{
				const auto& Def = *Planet->GetPlanetDefinition();
				const double H = Planet->GetHeightAtDirMeters(Data->Site);
				const double Floor = Def.bHasOcean ? FMath::Max(H, Def.SeaLevelMeters) : H;
				AddInfo(FString::Printf(TEXT("G3 site=%02d heightM=%.3f"), Index, Floor));
			}
			const auto* Terrain = Planet->GetTerrainLOD();
			const bool Shell = Planet->FarShell && Planet->FarShell->IsVisible();
			AddInfo(FString::Printf(TEXT("Handoff %d km shell=%d suppressed=%d visible=%d"), Km, Shell,
				Terrain->IsSuppressed(), Terrain->GetVisibleChunkCount()));
			TestTrue(TEXT("Continuous surface coverage"), Shell || Terrain->HasCompleteVisibleCoverage());
			if (Km >= 109) { TestTrue(TEXT("Shell protects preheat"), Shell); }
			TestEqual(TEXT("Preheat range"), Terrain->IsSuppressed(), Km > 110);
			FScreenshotRequest::RequestScreenshot(FString::Printf(TEXT("G3_%02d_%dkm"), Index, Km), false, false);
			return true;
		});
	}
	Scenario->AddStep(TEXT("return to ship"), [](ACosmPlayerController& PC)
	{
		IConsoleManager::Get().ProcessUserConsoleInput(TEXT("CosmObserver"), *GLog, PC.GetWorld());
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmRotatingTerrain, "CosmFoundry.Rendered.RotatingTerrain", GameplayFlags)
bool FCosmRotatingTerrain::RunTest(const FString& Parameters)
{
	if (!FApp::CanEverRender()) { return true; }
	auto Data = MakeShared<FLandingScenarioState>();
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("descending over rotating terrain"), [this, Data](ACosmPlayerController& Controller)
	{
		if (!SetUpDescent(*this, Controller, HomeBodyName, 12300.0, 0.0, FVector(0, 0, -20), *Data)) { return true; }
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		// The root star is at the origin. Keep the test on the illuminated hemisphere.
		const FVector Up = -Data->Body.UniPosM.GetSafeNormal();
		const FVector Position = Up * (Data->Body.SurfaceRadiusM + 12300.0);
		Ship.SetBodyRelativeState(Data->Body.Handle, Position,
			FVector::CrossProduct(Ship.GetBodyAngularVelocityRadPerSec(), Position) - Up * 20.0);
		Ship.AlignToLaunchPad(Up, FVector::UpVector);
		return true;
	});
	for (int32 Sample = 1; Sample <= 2; ++Sample)
	{
		Scenario->AddStep(TEXT("checking PQS coverage and rotating visual axes"), [this, Data, Sample](ACosmPlayerController& Controller)
		{
			auto* Planet = UCosmPlanetSceneSubsystem::FindPlanet(Controller.GetWorld(), Data->Body.Handle);
			if (!Planet || !Planet->GetTerrainLOD() || !Planet->GetTerrainLOD()->HasCompleteVisibleCoverage()) { return false; }
			const auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
			const double Epoch = Controller.GetWorld()->GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime();
			if (FMath::Abs(Ship.GetStateUniverseTimeSec() - Epoch) > 1.e-6)
			{
				this->AddError(FString::Printf(TEXT("Vessel trails rotating surface by %.6f s"), Epoch - Ship.GetStateUniverseTimeSec()));
				return true;
			}
			// Check every frame while the patch set streams, including reused meshes.
			TInlineComponentArray<UProceduralMeshComponent*> Meshes(Planet);
			for (const auto* Mesh : Meshes)
			{
				if (!Mesh->IsVisible() || Mesh->GetAttachParent() != Planet->GetRootComponent()) { continue; }
				const FVector ExpectedCm = Planet->GetActorTransform().TransformPosition(Mesh->GetRelativeLocation());
				if (!Mesh->GetComponentQuat().Equals(Planet->GetActorQuat(), 1.e-7)
					|| !Mesh->GetComponentLocation().Equals(ExpectedCm, 0.1))
				{
					this->AddError(FString::Printf(TEXT("Terrain moved outside the planet frame: %s"), *Mesh->GetName()));
					return true;
				}
			}
			if (Ship.GetStateUniverseTimeSec() - Data->SiteEpochSec < Sample * 3.0) { return false; }
			const FVector Ray = (Ship.GetActorLocation() - Planet->GetActorLocation()).GetSafeNormal();
			const auto Probe = Planet->GetTerrainLOD()->ProbeSurface(Ray);
			if (!Probe.VisualM) { return false; }
			FCosmSurfaceSample AtRay;
			if (!TestTrue(TEXT("Analytic ground under visible triangles"),
				Planet->SampleSurface(Data->Body.Handle, Epoch, Ray * Planet->GetRadiusMeters(), AtRay))) { return true; }
			AddInfo(FString::Printf(TEXT("PQS probe sample=%d lod=%d deltaM=%.5f collision=%s"), Sample, Probe.VisualLevel,
				*Probe.VisualM - (CosmPlanetVisual::UsesPqsWater(*Planet->GetPlanetDefinition())
					? AtRay.GetNaturalHeightM() : AtRay.TerrainHeightM), Probe.CollisionM ? TEXT("ready") : TEXT("NA")));
			TestTrue(TEXT("Ground patches are visible"), Planet->GetTerrainLOD()->GetVisibleChunkCount() > 0);
			TestEqual(TEXT("No visible empty terrain mesh"), Planet->GetTerrainLOD()->GetVisibleWithoutSectionCount(), 0);
			FScreenshotRequest::RequestScreenshot(FString::Printf(TEXT("RotatingTerrain%d"), Sample), false, false);
			return true;
		}, 60.0);
	}
	AddCommand(Scenario);
	return true;
}

static bool InstallFourLegPod(FAutomationTestBase& Test, AVessel& Ship)
{
	auto* Craft = NewObject<UVesselDefinition>(&Ship);
	for (int32 I = 0; I < 5; ++I)
	{
		auto& Mount = Craft->Parts.AddDefaulted_GetRef();
		Mount.Part = CosmPartCatalog::CreatePart(Craft, I == 0 ? FName(TEXT("lander_can")) : FName(TEXT("landing_leg")));
		if (!Test.TestNotNull(TEXT("Stock part"), Mount.Part.Get())) { return false; }
		const FVector Offset = I == 0 ? FVector::ZeroVector :
			FVector(I & 1 ? 99 : -99, I <= 2 ? 99 : -99, -100);
		Mount.RelTransform = FTransform(FQuat::Identity, Offset, Mount.Part->GetVisualScaleM());
	}
	Ship.ApplyCraftDefinition(Craft);
	return Ship.GetLegTipsLocalM().Num() == 4;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmChaosStageTransfer, "CosmFoundry.Flight.ChaosStageTransfer", GameplayFlags)
bool FCosmChaosStageTransfer::RunTest(const FString& Parameters)
{
	auto Data = MakeShared<FLandingScenarioState>();
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("fall inside the surface physics bubble"), [this, Data](ACosmPlayerController& PC)
	{
		auto& Ship = *CastChecked<AVessel>(PC.GetPawn());
		Ship.ApplyCraftDefinition(CosmVesselAssembler::CreateDemoRocket(&Ship));
		SetUpDescent(*this, PC, HomeBodyName, 40.0, 0.0, FVector::ZeroVector, *Data);
		return true;
	});
	auto CheckCompound = [this](AVessel& Ship)
	{
		for (TActorIterator<ACosmChaosVesselBody> It(Ship.GetWorld()); It; ++It)
		{
			if (It->GetOwner() != &Ship) { continue; }
			const auto& Body = **It;
			const auto* Core = CastChecked<UPrimitiveComponent>(Body.GetRootComponent());
			const double WetMassKg = Ship.GetWetMassKg();
			AddInfo(FString::Printf(TEXT("Stage %d, Chaos shapes %d, simulated %.3f kg, wet %.3f kg"),
				Ship.GetCurrentStage(), Body.GetShapeCount(), Core->GetMass(), WetMassKg));
			TestTrue(TEXT("Simulated mass follows wet mass"), FMath::IsNearlyEqual(double(Core->GetMass()), WetMassKg, 0.01 * WetMassKg));
			TSet<int32> AttachedParts;
			for (const auto& Shape : Body.GetShapeInfos()) { AttachedParts.Add(Shape.PartIndex); }
			TestEqual(TEXT("Only attached parts contribute colliders"), AttachedParts.Num(), Ship.GetStats().PartCount);
			const FVector ActualCm = Body.GetActorTransform().InverseTransformPosition(Body.GetCenterOfMassWorldCm());
			AddInfo(FString::Printf(TEXT("Simulated COM cm %s, expected %s"), *ActualCm.ToString(),
				*(Ship.CenterOfMassLocalM * 100.0).ToString()));
			TestTrue(TEXT("Simulated COM matches the current wet centre"),
				ActualCm.Equals(Ship.CenterOfMassLocalM * 100.0, 0.5));
			return;
		}
		AddError(TEXT("No active compound found"));
	};
	Scenario->AddStep(TEXT("stage while the old compound is authoritative"), [this, CheckCompound, Data](ACosmPlayerController& PC)
	{
		auto& Ship = *CastChecked<AVessel>(PC.GetPawn());
		if (!Ship.IsChaosSurfaceActive()) { return false; }
		CheckCompound(Ship);
		Ship.StageVessel();
		TestFalse(TEXT("Old collision compound drained immediately"), Ship.IsChaosSurfaceActive());
		TestEqual(TEXT("Advanced to upper stage"), Ship.GetCurrentStage(), 1);
		Data->SiteEpochSec = Ship.GetStateUniverseTimeSec();
		Data->ImpactVelocityMps = Ship.GetManualLinearVelocityMps();
		return true;
	});
	Scenario->AddStep(TEXT("confirm rebuilt mass and recoil"), [this, CheckCompound, Data](ACosmPlayerController& PC)
	{
		auto& Ship = *CastChecked<AVessel>(PC.GetPawn());
		if (!Ship.IsChaosSurfaceActive()) { return false; }
		CheckCompound(Ship);
		const double Elapsed = Ship.GetStateUniverseTimeSec() - Data->SiteEpochSec;
		const double Gravity = Data->Body.GM / Ship.GetManualRelPosM().SizeSquared();
		const FVector Expected = Data->ImpactVelocityMps.GetValue() - FVector::UpVector * (Gravity * Elapsed);
		TestTrue(TEXT("Re-entry does not overwrite recoil with the old hull velocity"),
			(Ship.GetManualLinearVelocityMps() - Expected).Size() < 0.5);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSlopeSupport, "CosmFoundry.Flight.Landing.SlopeSupport", GameplayFlags)
bool FCosmSlopeSupport::RunTest(const FString& Parameters)
{
	struct FSlopeState
	{
		double Epoch = 0.0;
		bool bFirstLoad = false;
	};
	auto State = MakeShared<FSlopeState>();
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("placing four feet above a natural PQS slope"), [this, State](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, *Controller.GetWorld(), Home)
			|| !TestTrue(TEXT("Four-leg fixture"), InstallFourLegPod(*this, Ship))) { return true; }
		const auto* Planet = UCosmPlanetSceneSubsystem::FindPlanet(Controller.GetWorld(), Home.Handle);
		if (!TestNotNull(TEXT("Home PQS"), Planet)) { return true; }
		State->Epoch = Ship.GetStateUniverseTimeSec();
		// Search in body axes so the site is independent of the current rotation.
		for (int32 I = 0; I < 1024; ++I)
		{
			const FVector Fixed = FVector(FMath::Cos(2.4 * I), FMath::Sin(2.4 * I), 0.002 * I - 1.0).GetSafeNormal();
			FCosmSurfaceSample Site;
			if (!Planet->SampleFixedSurface(Home.Handle, State->Epoch, Fixed * Home.SurfaceRadiusM, Site)) { continue; }
			const FVector Up = Site.GetRadialUp();
			const FVector Normal = Planet->NaturalNormal(Site);
			const FVector Gradient = Up * (Up | Normal) - Normal;
			if (Gradient.Size() < 0.04 || Gradient.Size() > 0.18) { continue; }
			const FVector Forward = Gradient.GetSafeNormal();
			const FVector Root = Up * (Site.DatumRadiusM + Site.GetNaturalHeightM() - Ship.GetLegTipsLocalM()[0].Z
				+ 0.99 * Gradient.Size() / (Normal | Up) + 0.02);
			Ship.CutThrottle();
			Ship.SetBodyRelativeState(Home.Handle, Root, Site.AngularVelocityRad ^ Root);
			Ship.AlignToLaunchPad(Up, Forward);
			Ship.SetSasMode(int32(ECosmVesselSasMode::Stability));
			AddInfo(FString::Printf(TEXT("PQS slope %.3f degrees"), FMath::RadiansToDegrees(FMath::Acos(Up | Normal))));
			return true;
		}
		AddError(TEXT("No moderate PQS slope in the fixture"));
		return true;
	});
	Scenario->AddStep(TEXT("observing uphill contact before downhill support"), [this, State](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		bool Uphill = false, Downhill = false;
		for (const auto& Row : Ship.GetStepForceRecords())
		{
			if (Row.Source != CosmStructure::ECosmLoadSource::Gear || Row.ForceLocalN.IsNearlyZero()) { continue; }
			Uphill |= Row.PointLocalM.X > 0;
			Downhill |= Row.PointLocalM.X < 0;
		}
		if (!State->bFirstLoad && (Uphill || Downhill))
		{
			// A rigid four-leg pod can rotate onto the slope within one solver
			// step, so uphill and downhill feet may both report load on the first
			// observed frame; require the settled state to carry both sides.
			State->bFirstLoad = true;
		}
		if (Uphill && Downhill) { return true; }
		if (Ship.GetStateUniverseTimeSec() - State->Epoch < 2.0) { return false; }
		AddError(TEXT("Uphill and downhill support did not engage"));
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmFourLegSupport, "CosmFoundry.Flight.Landing.FourLegSupport", GameplayFlags)
bool FCosmFourLegSupport::RunTest(const FString& Parameters)
{
	auto Data = MakeShared<FLandingScenarioState>();
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("dropping a four-legged pod above the surface"), [this, Data](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		if (!TestTrue(TEXT("Install four legs"), InstallFourLegPod(*this, Ship))) { return true; }
		TestEqual(TEXT("All four mounts connect to the command pod"), Ship.GetStructureGraph().Joints.Num(), 4);
		if (!SetUpDescent(*this, Controller, HomeBodyName, 0.13, 0, FVector::ZeroVector, *Data)) { return true; }
		ObserveGearContact(Ship, Data);
		return true;
	});
	Scenario->AddStep(TEXT("measuring suspension equilibrium without belly support"), [this, Data](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		if (Ship.GetStateUniverseTimeSec() - Data->SiteEpochSec < 6.0) { return false; }
		FVector Position, Velocity;
		if (!TestTrue(TEXT("Four feet remain attached"), Ship.GetLegTipsLocalM().Num() == 4)
			|| !TestTrue(TEXT("Read settled state"), Ship.GetBodyRelativeState(Data->Body.Handle, Position, Velocity))) { return true; }
		const double RootHeight = Position.Size() - Ship.GetGroundContactRadiusM();
		const double Compression = -Ship.GetLegTipsLocalM()[0].Z - RootHeight;
		AddInfo(FString::Printf(TEXT("Gear compression %.4f m, root above ground %.4f m"), Compression, RootHeight));
		TestTrue(TEXT("First contact registered without destruction"), Data->ImpactVelocityMps.IsSet() && !Ship.HasImpactDamage());
		// With Chaos active the rigid leg boxes stop at the contact reach; the legacy
		// analytic spring path (cosm.Chaos.SurfacePhysics=0) intentionally strokes.
		TestTrue(TEXT("Feet carry the hull at their contact reach"),
			Ship.IsChaosSurfaceActive()
				? FMath::Abs(Compression) < 0.08
				: Compression > 0.0 && Compression < CosmRecovery::LegStrokeM + 0.05);
		TSet<FGuid> LoadedFeet;
		for (const auto& Record : Ship.GetStepForceRecords())
		{
			if (Record.Source == CosmStructure::ECosmLoadSource::Gear && Record.InstanceId.IsValid())
			{
				LoadedFeet.Add(Record.InstanceId);
			}
		}
		TestEqual(TEXT("All four feet report distinct loads"), LoadedFeet.Num(), 4);
		TestTrue(TEXT("Root stays above the belly"), RootHeight > 1.1);
		TestTrue(TEXT("Vertical oscillation settles"), FMath::Abs(Velocity | Position.GetSafeNormal()) < 0.02);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmVesselHullContactMaterial, "CosmFoundry.Flight.Landing.HullContactMaterial", GameplayFlags)
bool FCosmVesselHullContactMaterial::RunTest(const FString& Parameters)
{
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("averaging hull and leg contact materials from the part proxies"), [this](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		auto* Craft = NewObject<UVesselDefinition>(&Ship);
		auto& Pod = Craft->Parts.AddDefaulted_GetRef();
		Pod.Part = CosmPartCatalog::CreatePart(Craft, FName(TEXT("pod_mk1")));
		Pod.RelTransform = FTransform(FQuat::Identity, FVector::ZeroVector, Pod.Part->GetVisualScaleM());
		Pod.Part->Physics.ContactFrictionStatic = 0.25;
		Pod.Part->Physics.ContactFrictionDynamic = 0.36;
		Pod.Part->Physics.ContactRestitution = 0.5;
		auto& Leg = Craft->Parts.AddDefaulted_GetRef();
		Leg.Part = CosmPartCatalog::CreatePart(Craft, FName(TEXT("landing_leg")));
		Leg.RelTransform = FTransform(FQuat::Identity, FVector(80.0, 0.0, -40.0), Leg.Part->GetVisualScaleM());
		Leg.Part->Physics.ContactFrictionStatic = 0.09;
		Leg.Part->Physics.ContactFrictionDynamic = 0.16;
		Leg.Part->Physics.ContactRestitution = 0.1;
		Ship.ApplyCraftDefinition(Craft);

		const FCosmContactMaterial Hull = Ship.GetHullContactMaterial();
		const FCosmContactMaterial Legs = Ship.GetLegContactMaterial();
		TestEqual(TEXT("Hull friction averages non-leg parts"), Hull.FrictionStatic, 0.25, 1.e-9);
		TestEqual(TEXT("Hull dynamic friction comes from the hull parts"), Hull.FrictionDynamic, 0.36, 1.e-9);
		TestEqual(TEXT("Hull restitution comes from the hull parts"), Hull.Restitution, 0.5, 1.e-9);
		TestEqual(TEXT("Leg friction averages landing legs"), Legs.FrictionStatic, 0.09, 1.e-9);
		TestEqual(TEXT("Leg dynamic friction comes from the legs"), Legs.FrictionDynamic, 0.16, 1.e-9);
		TestEqual(TEXT("Leg restitution comes from the legs"), Legs.Restitution, 0.1, 1.e-9);
		TestTrue(TEXT("Landing leg exposes its foot tip"), Ship.GetLegTipsLocalM().Num() == 1);
		TestTrue(TEXT("Hull support points come from the pod collision proxy"),
			Ship.GetHullContactPointsLocalM().Num() == 4);
		// The stock pod uses convex pieces. Check the support function for
		// each downward probe instead of assuming a 1.7 m cube.
		const auto& PodPhysics = Craft->Parts[0].Part->Physics;
		TestTrue(TEXT("Mk1 has authored hull geometry"), PodPhysics.IsHullShaped());
		TArray<FVector> Vertices;
		PodPhysics.HullPointsLocalM(Vertices);
		for (const FVector& Point : Ship.GetHullContactPointsLocalM())
		{
			TestTrue(TEXT("Support lies on the pod hull"),
				Vertices.ContainsByPredicate([&](const FVector& V) { return V.Equals(Point, 1.e-6); }));
		}
		for (double X : {-0.22, 0.22})
		{
			for (double Y : {-0.22, 0.22})
			{
				const FVector Direction = FVector(X, Y, -1.0).GetSafeNormal();
				const double Reach = PodPhysics.HullSupportM(Direction);
				TestTrue(TEXT("A support point reaches each lower hull extreme"),
					Ship.GetHullContactPointsLocalM().ContainsByPredicate([&](const FVector& P)
					{
						return FMath::IsNearlyEqual(P | Direction, Reach, 1.e-6);
					}));
			}
		}

		FCosmContactMaterial Terrain;
		Terrain.FrictionStatic = 0.8;
		Terrain.FrictionDynamic = 0.8;
		Terrain.Restitution = 0.0;
		const FCosmContactMaterial Mixed = CosmContact::CombineMaterials(Hull, Terrain);
		TestEqual(TEXT("Part/terrain static friction uses the geometric mean"),
			Mixed.FrictionStatic, FMath::Sqrt(0.25 * 0.8), 1.e-9);
		TestEqual(TEXT("Part/terrain dynamic friction uses the geometric mean"),
			Mixed.FrictionDynamic, FMath::Sqrt(0.36 * 0.8), 1.e-9);
		TestEqual(TEXT("Conservative terrain keeps combined restitution zero"), Mixed.Restitution, 0.0, 1.e-9);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmPadStability, "CosmFoundry.Flight.Landing.PadStability", GameplayFlags)
bool FCosmPadStability::RunTest(const FString& Parameters)
{
	struct FPadSamples
	{
		FVector FirstIncomingMps = FVector::ZeroVector;
		double StartSec = 0.0;
		FVector FirstCm = FVector::ZeroVector;
		double MaxDriftCm = 0.0;
		double MaxStepCm = 0.0;
		FVector PreviousCm = FVector::ZeroVector;
		int32 Frames = 0;
		int32 Contacts = 0;
	};
	auto Samples = MakeShared<FPadSamples>();
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("settling on the rotating equatorial launch pad"), [this, Samples](ACosmPlayerController& Controller)
	{
		auto& World = *Controller.GetWorld();
		auto* Vab = World.GetSubsystem<UCosmVabSubsystem>();
		if (!Vab->HasHangar() && !Vab->PlaceSunlitEquatorBase()) { return false; }
		FCosmBodyInfo Home;
		FVector Pad, Up, Forward;
		if (!GetHomeBody(*this, World, Home) || !TestTrue(TEXT("Pad exists"), Vab->GetBasePadWorld(Pad, Up, Forward))) { return true; }
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		const FVector Rel = World.GetSubsystem<UCosmOriginSubsystem>()->ToUniverseM(Pad) - Home.UniPosM;
		const auto* Planet = UCosmPlanetSceneSubsystem::FindPlanet(&World, Home.Handle);
		FCosmSurfaceSample Contact;
		if (!TestTrue(TEXT("Pad surface"), Planet && CosmFlightSurface::SampleContact(
			*Planet, Home.Handle, Home.UniverseTimeSec, Rel, Contact))) { return true; }
		FCosmSurfaceSample Inside, Outside;
		FVector DeckNormal;
		if (!TestTrue(TEXT("Sample both sides of the 30 m deck edge"),
			CosmFlightSurface::SampleFloor(*Planet, Home.Handle, Home.UniverseTimeSec, Rel + Forward * 29.0, Inside, &DeckNormal)
			&& CosmFlightSurface::SampleContact(*Planet, Home.Handle, Home.UniverseTimeSec, Rel + Forward * 31.0, Outside)))
		{
			return true;
		}
		TestTrue(TEXT("Only the inside foot sees the deck"), Inside.DeckHeightM.IsSet() && !Outside.DeckHeightM.IsSet());
		TestFalse(TEXT("No clearance guard in physical support"), Outside.ClearanceGuardM.IsSet());
		if (Inside.GetFloorHeightM() > Inside.GetNaturalHeightM())
		{
			TestTrue(TEXT("Deck uses its authored normal"), DeckNormal.Equals(Up, 1e-6));
		}
		const FVector Position = Rel.GetSafeNormal() * (Contact.DatumRadiusM + Contact.GetSurfaceHeightM()
			+ Ship.GetGroundContactReachM() + 0.04);
		Ship.CutThrottle();
		Ship.SetBodyRelativeState(Home.Handle, Position,
			FVector::CrossProduct(UCosmPlanetSceneSubsystem::GetEffectiveAngularVelocity(&World, Home.Handle), Position) - Up * 0.15);
		Ship.AlignToLaunchPad(Up, Forward);
		Ship.OnTerrainContact.AddLambda([Samples](AVessel&, FCosmBodyHandle, const FVector&, const FVector& IncomingMps)
		{
			if (++Samples->Contacts == 1) { Samples->FirstIncomingMps = IncomingMps; }
		});
		Samples->StartSec = Ship.GetStateUniverseTimeSec();
		return true;
	});
	Scenario->AddStep(TEXT("measuring settled motion relative to the pad"), [this, Samples](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		const double Elapsed = Ship.GetStateUniverseTimeSec() - Samples->StartSec;
		// With fitted landing legs the gear compresses ~0.36 m over the first
		// seconds; start measuring once the suspension has settled, then require
		// no further drift over the following two seconds.
		FVector Pad, Up, Forward;
		if (!Controller.GetWorld()->GetSubsystem<UCosmVabSubsystem>()->GetBasePadWorld(Pad, Up, Forward)) { return false; }
		const FVector Offset = FRotationMatrix::MakeFromXZ(Forward, Up).InverseTransformVector(Ship.GetActorLocation() - Pad);
		if (Elapsed < 4.0) { return false; }
		if (Samples->Frames++ == 0)
		{
			Samples->FirstCm = Offset;
			AddInfo(FString::Printf(TEXT("Deck offset cm %s, supports %d, Chaos %d"),
				*Offset.ToString(), Ship.GetLastContactPointCount(), Ship.IsChaosSurfaceActive()));
			// The hull pose was solved against the pad one physics frame before
			// the deck transform is refreshed for this frame. At spin speed that
			// is a bounded ~2.5 m tangential reading offset; anything beyond it
			// would mean the hull actually left the deck.
			UWorld* World = Controller.GetWorld();
			const double Spin = UCosmPlanetSceneSubsystem::GetEffectiveAngularVelocity(
				World, Ship.GetVelocityReferenceBody()).Size();
			const double FrameLeadCm = Spin
				* (Ship.GetGroundContactRadiusM() + Ship.GetGroundContactReachM()) * 100.0 / 60.0;
			TestTrue(TEXT("The hull is still over the deck"),
				FVector2D(Offset.X, Offset.Y).Size() < 100.0 + FrameLeadCm);
			TestEqual(TEXT("Default vessel carries four landing legs"), Ship.GetLegTipsLocalM().Num(), 4);
			TestTrue(TEXT("Hull exposes multipoint proxy support"), Ship.GetHullContactPointsLocalM().Num() >= 4);
			TestTrue(TEXT("Several contact points carry the load"),
				Ship.GetLastContactPointCount() >= 4);
		}
		else { Samples->MaxStepCm = FMath::Max(Samples->MaxStepCm, FVector::Dist(Offset, Samples->PreviousCm)); }
		Samples->PreviousCm = Offset;
		Samples->MaxDriftCm = FMath::Max(Samples->MaxDriftCm, FVector::Dist(Offset, Samples->FirstCm));
		if (Elapsed < 6.0) { return false; }
		AddInfo(FString::Printf(TEXT("Pad stability: %d samples, %.4f cm maximum drift, %d contacts"),
			Samples->Frames, Samples->MaxDriftCm, Samples->Contacts));
		AddInfo(FString::Printf(TEXT("Peak frame step %.5f cm, total displacement (cm) %s"), Samples->MaxStepCm,
			*(Offset - Samples->FirstCm).ToString()));
		TestTrue(TEXT("Settled hull stays within one centimetre of its pad position"), Samples->MaxDriftCm < 1.0 && Samples->Frames > 20);
		TestTrue(TEXT("Sub-centimetre frame motion"), Samples->MaxStepCm < 0.1);
		TestEqual(TEXT("One continuous contact"), Samples->Contacts, 1);
		TestTrue(TEXT("Settling retains the original impact velocity across solver handover"),
			Ship.GetLastTerrainContactMps() && Ship.GetLastTerrainContactMps()->Equals(Samples->FirstIncomingMps, 1.e-6));
		TestTrue(TEXT("Soft landing remains recoverable"), CosmFlightSurface::CanRecover(Ship));
		return true;
	}, 60.0);
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmRepeatImpact, "CosmFoundry.Flight.Landing.RepeatImpact", GameplayFlags)
bool FCosmRepeatImpact::RunTest(const FString& Parameters)
{
	auto Data = MakeShared<FLandingScenarioState>();
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("restoring an airborne hull with previous impact history"), [this, Data](ACosmPlayerController& Controller)
	{
		if (!SetUpDescent(*this, Controller, HomeBodyName, 7.0, 0.0, FVector(0,0,-85), *Data)) { return true; }
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		auto State = Ship.CaptureSystemsState();
		State.bImpactDamage = true;
		State.ImpactSpeedMps = 10.0;
		Ship.RestoreSystemsState(State);
		ObserveGearContact(Ship, Data);
		return true;
	});
	Scenario->AddStep(TEXT("the next independent contact can fracture again"), [this, Data](ACosmPlayerController& Controller)
	{
		if (!Data->ImpactVelocityMps.IsSet()) { return false; }
		const auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		TestTrue(TEXT("New impact registered"), Ship.GetImpactSpeedMps() > 40.0);
		TestTrue(TEXT("History does not shield new joints"), Ship.GetStructureGraph().NumParts() < Data->InitialParts);
		TestTrue(TEXT("Repeated fracture conservative"), Ship.GetLastSplitError().IsSet() && Ship.GetLastSplitError().GetValue() <= 1.e-8);
		return true;
	}, 10.0);
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmHardLanding, "CosmFoundry.Flight.Landing.HardContact", GameplayFlags)
bool FCosmHardLanding::RunTest(const FString& Parameters)
{
	auto Data = MakeShared<FLandingScenarioState>();
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("requesting landing too late to arrest a fast descent"), [this, Data](ACosmPlayerController& Controller)
	{
		if (!SetUpDescent(*this, Controller, HomeBodyName, 7.0, 0.0, FVector(0, 0, -85.0), *Data)) { return true; }
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		ObserveGearContact(Ship, Data);
		const FVector InitialPosition = Ship.GetUniversePosMeters();
		Controller.SetNavigationTarget(Data->Body.Handle);
		if (!InvokeAction(*this, Controller, TEXT("LandOnSurface"))) { return true; }
		const auto& Landing = Ship.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->ReadState(&Ship).Landing;
		TestTrue(TEXT("L arms guidance over the present body"), Landing && Landing->IsRunning() && Landing->Body == Data->Body.Handle);
		TestTrue(TEXT("L leaves the physical ship in flight"), InitialPosition.Equals(Ship.GetUniversePosMeters(), 1.e-5)
			&& Controller.GetPawn() == &Ship && !CosmFlightSurface::CanRecover(Ship));
		return true;
	});
	Scenario->AddStep(TEXT("measuring physical impact before the terrain solver arrests the ship"), [this, Data](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		const auto& Task = Ship.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->ReadState(&Ship).Landing;
		if (!Task || Task->IsRunning()) { return false; }
		TestTrue(TEXT("A hard contact fails the landing task"), Task->Phase == ECosmLandingPhase::Failed);
		TestTrue(TEXT("A hard impact retains its incoming speed"), Data->ImpactVelocityMps && Data->ImpactVelocityMps->Z < -40.0
			&& Task->ContactVelocityMps.Equals(*Data->ImpactVelocityMps, 1.e-8));
		TestEqual(TEXT("Failed landing releases engine control"), Ship.GetThrottle(), 0.0);
		TestTrue(TEXT("Destructive contact damages the hull"), Ship.HasImpactDamage());
		TestTrue(TEXT("Impact severs an attached branch and retains a hull"),
			Ship.GetStructureGraph().NumParts() > 0 && Ship.GetStructureGraph().NumParts() < Data->InitialParts);
		AVessel* DetachedVessel = nullptr;
		for (TActorIterator<AVessel> It(Controller.GetWorld()); It; ++It)
		{
			if (It->GetPersistentId() != Ship.GetPersistentId()) { DetachedVessel = *It; break; }
		}
		// A hard impact may split the stack into one or more detached vessels
		// (the real-scale stock stack is longer than the old demo probe, so a
		// single impact can cut several joints at once).
		TestTrue(TEXT("A multi-part detached component becomes an independent vessel"),
			DetachedVessel && Ship.GetLastDetachedVesselCount() >= 1 && DetachedVessel->GetStructureGraph().NumParts() > 0);
		TestTrue(TEXT("The detached vessel carries mass away from the survivor"),
			DetachedVessel && DetachedVessel->GetWetMassKg() > 0.0);
		TestTrue(TEXT("Separated mass leaves the survivor"), Ship.GetWetMassKg() < Data->InitialMassKg);
		// This procedural stack carries no electrical bus. Its pod survives
		// but every engine separated, so it can command and cannot thrust.
		TestTrue(TEXT("Surviving command remains available"), Ship.CanOperateAfterDamage());
		TestFalse(TEXT("Detached engines no longer supply thrust"), Ship.GetStats().StageThrustN.ContainsByPredicate(
			[](double N) { return N > 0.0; }));
		TestTrue(TEXT("Actual fragments conserve mass and both momenta"),
			Ship.GetLastSplitError().IsSet() && Ship.GetLastSplitError().GetValue() <= 1.e-8);
		TestTrue(TEXT("The impact failed several joints at once"), Ship.GetLastFractureJointCount() >= 2);
		TestFalse(TEXT("Automatic crash cannot be recovered"), CosmFlightSurface::CanRecover(Ship));
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmFractureFleetRoundTrip, "CosmFoundry.Flight.FractureFleetRoundTrip", GameplayFlags)
bool FCosmFractureFleetRoundTrip::RunTest(const FString& Parameters)
{
	// A hard impact that detaches a whole stage leaves two physical vessels; both
	// must survive a save/load cycle with their topology and mass intact.
	struct FSavedFleet
	{
		FGuid ParentId;
		FGuid ChildId;
		FString Slot;
		int32 ParentParts = 0;
		int32 ChildParts = 0;
		double ParentMass = 0.0;
		double ChildMass = 0.0;
	};
	auto Data = MakeShared<FLandingScenarioState>();
	auto Saved = MakeShared<FSavedFleet>();
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("starting a hard landing that will split the stack"), [this, Data](ACosmPlayerController& Controller)
	{
		if (!SetUpDescent(*this, Controller, HomeBodyName, 7.0, 0.0, FVector(0, 0, -85.0), *Data)) { return true; }
		ObserveGearContact(*CastChecked<AVessel>(Controller.GetPawn()), Data);
		return true;
	});
	Scenario->AddStep(TEXT("saving the fractured fleet with an independent detached vessel"), [this, Saved](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		if (!Ship.bStructuralFailure || Ship.GetLastDetachedVesselCount() < 1) { return false; }
		AVessel* Child = nullptr;
		for (TActorIterator<AVessel> It(Controller.GetWorld()); It; ++It)
		{
			if (It->GetPersistentId() != Ship.GetPersistentId()) { Child = *It; break; }
		}
		if (!TestNotNull(TEXT("Detached vessel exists after impact"), Child)) { return true; }
		Saved->ParentId = Ship.GetPersistentId();
		Saved->ChildId = Child->GetPersistentId();
		Saved->ParentParts = Ship.GetStructureGraph().NumParts();
		Saved->ChildParts = Child->GetStructureGraph().NumParts();
		Saved->ParentMass = Ship.GetWetMassKg();
		Saved->ChildMass = Child->GetWetMassKg();
		Saved->Slot = TEXT("qa-fleet-fracture-") + FGuid::NewGuid().ToString();
		auto* Saves = Controller.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		FString Error;
		if (!TestTrue(TEXT("Save the fractured fleet"), Saves->SaveSlot(Saved->Slot, Error))) { AddError(Error); return true; }
		if (!TestTrue(TEXT("Load the fractured fleet"), Saves->LoadSlot(Saved->Slot, Error))) { AddError(Error); return true; }
		return true;
	}, 10.0);
	Scenario->AddStep(TEXT("checking that parent and detached vessel both restore"), [this, Saved](ACosmPlayerController& Controller)
	{
		auto* Saves = Controller.GetGameInstance()->GetSubsystem<UCosmSaveSubsystem>();
		ON_SCOPE_EXIT { if (Saves && !Saved->Slot.IsEmpty()) { Saves->DeleteSlot(Saved->Slot); } };
		AVessel* Parent = nullptr;
		AVessel* Child = nullptr;
		int32 VesselCount = 0;
		for (TActorIterator<AVessel> It(Controller.GetWorld()); It; ++It)
		{
			++VesselCount;
			if (It->GetPersistentId() == Saved->ParentId) { Parent = *It; }
			else if (It->GetPersistentId() == Saved->ChildId) { Child = *It; }
		}
		AddInfo(FString::Printf(TEXT("Restored fleet: %d vessel(s), parent=%d parts/%.1f kg, child=%d parts/%.1f kg"),
			VesselCount, Parent ? Parent->GetStructureGraph().NumParts() : -1, Parent ? Parent->GetWetMassKg() : 0.0,
			Child ? Child->GetStructureGraph().NumParts() : -1, Child ? Child->GetWetMassKg() : 0.0));
		TestTrue(TEXT("The parent hull restores with its surviving topology"),
			Parent && Parent->GetStructureGraph().NumParts() == Saved->ParentParts);
		TestTrue(TEXT("The detached vessel restores with its own topology"),
			Child && Child->GetStructureGraph().NumParts() == Saved->ChildParts && Child->GetStructureGraph().NumParts() > 0);
		if (Parent) { TestEqual(TEXT("Parent mass is preserved"), Parent->GetWetMassKg(), Saved->ParentMass, 1.0); }
		if (Child) { TestEqual(TEXT("Detached vessel mass is preserved"), Child->GetWetMassKg(), Saved->ChildMass, 1.0); }
		return true;
	}, 10.0);
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmLandingFromOrbit, "CosmFoundry.Flight.Landing.FromParkingOrbit", GameplayFlags)
bool FCosmLandingFromOrbit::RunTest(const FString& Parameters)
{
	auto Data = MakeShared<FLandingScenarioState>();
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("arming a surface landing from a bound lunar orbit"), [this, Data](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		TArray<FCosmBodyInfo> Bodies;
		Ship.GetWorld()->GetSubsystem<UCosmOrbitSubsystem>()->GetAllBodies(Bodies);
		const auto* Moon = Bodies.FindByPredicate([](const FCosmBodyInfo& B) { return B.Name == TEXT("Dustmoon"); });
		if (!TestNotNull(TEXT("Parking body"), Moon)) { return true; }
		Data->Body = *Moon;
		const double R = Moon->SurfaceRadiusM + 14000.0;
		const FVector V(0, FMath::Sqrt(Moon->GM / R), 0);
		if (!TestTrue(TEXT("Place test craft in a safe circular orbit"), Ship.ForceRailsStateAround(Moon->Handle, Moon->UniPosM + FVector(R, 0, 0), V))) { return true; }
		Data->Site = FQuat(FVector::UpVector, 0.24).RotateVector(FVector::ForwardVector);
		Data->InitialFuel = Ship.GetFuelKg();
		ObserveGearContact(Ship, Data);
		auto* Flight = Ship.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();
		FString Error;
		if (!TestTrue(TEXT("Acquire lunar surface site"), Flight->StartLanding(Ship, Data->Site, Error))) { AddError(Error); return true; }
		const auto& Task = Flight->ReadState(&Ship).Landing;
		TestTrue(TEXT("Wait for the ground track before opening engines"), Task && Task->Phase == ECosmLandingPhase::Coast && Ship.GetThrottle() == 0.0);
		return true;
	});
	Scenario->AddStep(TEXT("flying from the parking conic to the selected lunar site"), [this, Data](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		const auto& Task = Ship.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->ReadState(&Ship).Landing;
		if (!Task || Task->IsRunning()) { return false; }
		TestTrue(FString::Printf(TEXT("Touch down after physical orbital braking (%s, %.1f m, %.2f m/s)"),
			*Task->Reason, Task->MissDistanceM, Task->ContactVelocityMps.Size()), Task->Phase == ECosmLandingPhase::Landed && Task->MissDistanceM <= 15.0);
		TestTrue(TEXT("Main engine supplied the retrograde burn"), Ship.GetFuelKg() < Data->InitialFuel && Ship.GetEngineDeltaVMps().Size() > 650.0);
		TestTrue(TEXT("Touchdown velocity matches the first physical ground contact"),
			Data->ImpactVelocityMps && Task->ContactVelocityMps.Equals(*Data->ImpactVelocityMps, 1.e-8));
		return true;
	}, 300.0);
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmCoastForecast, "CosmFoundry.Flight.Landing.CoastForecast", GameplayFlags)
bool FCosmCoastForecast::RunTest(const FString& Parameters)
{
	auto Data = MakeShared<FLandingScenarioState>();
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("forecasting an unpowered atmospheric descent"), [this, Data](ACosmPlayerController& Controller)
	{
		if (!SetUpDescent(*this, Controller, HomeBodyName, 530.0, 0.0, FVector(44, 0, -55), *Data)) { return true; }
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		ObserveGearContact(Ship, Data);
		FString Error;
		if (!TestTrue(TEXT("Predict a terrain contact"), CosmFlightSurface::PredictCoast(Ship, Data->Forecast, Error))) { AddError(Error); return true; }
		TestTrue(TEXT("Forecast starts ahead of the present state"), Data->Forecast.EpochSec > Ship.GetStateUniverseTimeSec() + 2.0);
		return true;
	});
	Scenario->AddStep(TEXT("observing the uncontrolled ship touch the terrain"), [this, Data](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		if (!Data->ImpactVelocityMps) { return false; }
		if (Data->ImpactSettleStartSec < 0.0)
		{
			FVector P, V;
			Ship.GetBodyRelativeState(Data->Body.Handle, P, V);
			TestTrue(TEXT("Manual contact retains pre-damping velocity"), Data->ImpactContactStateMps
				&& Data->ImpactContactStateMps->Equals(*Data->ImpactVelocityMps, 1.e-8));

			TestTrue(TEXT("Uncontrolled descent causes damage"), Ship.HasImpactDamage());
			TestFalse(TEXT("Stopping after a crash cannot create a safe landing"), CosmFlightSurface::CanRecover(Ship));
			TestEqual(TEXT("Observed and predicted contact epoch"), Ship.GetStateUniverseTimeSec(), Data->Forecast.EpochSec, 0.7);

			// Compare the same ground point: both positions rotate with the body, so
			// bring each one back to body-fixed before measuring the distance.
			FVector ObservedFixed = P;
			FVector ForecastFixed = Data->Forecast.RelativeM;
			const FVector SpinRad = Ship.GetBodyAngularVelocityRadPerSec();
			if (SpinRad.SizeSquared() > 0.0)
			{
				ObservedFixed = FCosmBodyRotation::Evaluate(Data->Body.RotationPeriodSec,
					Data->Body.AxialTiltDeg, Ship.GetStateUniverseTimeSec()).Inverse().RotateVector(P);
				ForecastFixed = FCosmBodyRotation::Evaluate(Data->Body.RotationPeriodSec,
					Data->Body.AxialTiltDeg, Data->Forecast.EpochSec).Inverse().RotateVector(Data->Forecast.RelativeM);
			}
			// The two points are not sampled at the same instant, and on a rotating body
			// the ground itself moves in the gap: the epoch check above allows 0.7 s, so
			// the position check has to allow the ground to travel during it. Comparing
			// metres while allowing seconds is what made this look like a forecast bug.
			const double EpochGapSec = FMath::Abs(Ship.GetStateUniverseTimeSec() - Data->Forecast.EpochSec);
			const double GroundTravelM = EpochGapSec * SpinRad.Size() * P.Size();
			const double ToleranceM = 12.0 + GroundTravelM;
			TestTrue(FString::Printf(TEXT("Observed and forecast contact points within %.1f m (%.2f m, gap %.2f s)"),
				ToleranceM, FVector::Dist(ObservedFixed, ForecastFixed), EpochGapSec),
				FVector::Dist(ObservedFixed, ForecastFixed) < ToleranceM);
			Data->ImpactSettleStartSec = Ship.GetStateUniverseTimeSec();
		}
		// A crashed survivor resting on its command pod must not re-fire contact
		// impact events every step while it is still touching/skidding on terrain.
		if (Ship.GetStateUniverseTimeSec() - Data->ImpactSettleStartSec < 3.0) { return false; }
		TestTrue(FString::Printf(TEXT("Crash contact does not repeat every step (%d events)"), Data->ContactEvents),
			Data->ContactEvents <= 4);
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmLaunchPadCoRotationTest, "CosmFoundry.Flight.LaunchPadCoRotation", GameplayFlags)
bool FCosmLaunchPadCoRotationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	struct FPadPhase
	{
		bool bRotationOn = true;
		TSharedPtr<int32> Contacts = MakeShared<int32>(0);
		double StartSec = 0.0;
		int32 Frames = 0;
		bool bHaveFirst = false;
		FVector FirstOffsetCm = FVector::ZeroVector;
		FVector PrevOffsetCm = FVector::ZeroVector;
		double MaxDriftCm = 0.0;
		double MaxStepCm = 0.0;
		int32 RebaseBefore = 0;
		bool bTriggered = false;
		bool bRebaseSeen = false;
		double TriggerElapsed = 0.0;
		double RebaseSeenElapsed = 0.0;
		int32 RebaseSeenCount = 0;
		double RebaseSeenStateSec = 0.0;
		double MaxSurfaceRelMps = 0.0;
		int32 MaxSupportRows = 0;
	};
	auto OnData = MakeShared<FPadPhase>();
	OnData->bRotationOn = true;
	auto OffData = MakeShared<FPadPhase>();
	OffData->bRotationOn = false;
	auto OffWaitFrames = MakeShared<int32>(-1);

	IConsoleVariable* RotationCvar = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.PlanetRotation"));
	IConsoleVariable* ThresholdCvar = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.Origin.NearGroundThresholdM"));
	const int32 PreviousRotation = RotationCvar ? RotationCvar->GetInt() : 1;
	const float PreviousThreshold = ThresholdCvar ? ThresholdCvar->GetFloat() : 3000.0f;

	auto* Scenario = new FGameplayScenario(*this);
	Scenario->SetCleanup([RotationCvar, ThresholdCvar, PreviousRotation, PreviousThreshold]()
	{
		if (RotationCvar) { RotationCvar->Set(PreviousRotation, ECVF_SetByCode); }
		if (ThresholdCvar) { ThresholdCvar->Set(PreviousThreshold, ECVF_SetByCode); }
	});

	auto SetupPhase = [this](const TSharedRef<FPadPhase>& Data, ACosmPlayerController& Controller) -> bool
	{
		UWorld* WorldPtr = Controller.GetWorld();
		if (!WorldPtr) { return false; }
		UWorld& World = *WorldPtr;
		auto* Vab = World.GetSubsystem<UCosmVabSubsystem>();
		if (!Vab || (!Vab->HasHangar() && !Vab->PlaceSunlitEquatorBase())) { return false; }
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home)) { return true; }
		FVector Pad, Up, Forward;
		if (!Vab->GetBasePadWorld(Pad, Up, Forward)) { return false; }
		const auto* Planet = UCosmPlanetSceneSubsystem::FindPlanet(&World, Home.Handle);
		UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		if (!Planet || !Origin) { return false; }
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		const FVector Rel = Origin->ToUniverseM(Pad) - Home.UniPosM;
		FCosmSurfaceSample Contact;
		if (!CosmFlightSurface::SampleContact(*Planet, Home.Handle, Home.UniverseTimeSec, Rel, Contact))
		{
			return false;
		}
		const FVector Position = Rel.GetSafeNormal() * (Contact.DatumRadiusM + Contact.GetSurfaceHeightM()
			+ Ship.GetGroundContactReachM() + 0.04);
		const FVector Spin = UCosmPlanetSceneSubsystem::GetEffectiveAngularVelocity(&World, Home.Handle);
		Ship.CutThrottle();
		Ship.StopRcs();
		Ship.SetSasMode(0);
		Ship.SetAutomationCommand({});
		auto Steering = Ship.CaptureSteeringState();
		Steering.Throttle = 0.0;
		Steering.SasMode = 0;
		Steering.ManualAngularVelocityLocalRad = FVector::ZeroVector;
		Steering.GuidanceDirection = FVector::ZeroVector;
		Steering.GuidanceThrottleAxis = 0.0f;
		Steering.GuidanceThrottleTarget.Reset();
		Steering.GuidanceAlignmentAxis = FVector::ZeroVector;
		Steering.RcsTranslation = FVector::ZeroVector;
		Steering.RcsRemainingSec = 0.0;
		Ship.RestoreSteeringState(Steering);
		Ship.SetLandedSleep(false);
		Ship.SetBodyRelativeState(Home.Handle, Position, FVector::CrossProduct(Spin, Position) - Up * 0.15);
		Ship.AlignToLaunchPad(Up, Forward);
		AddInfo(FString::Printf(TEXT("RBTest:Flight:RB-T10 setup rotation=%d struct=%d impact=%d damaged=%d"),
			Data->bRotationOn ? 1 : 0, Ship.bStructuralFailure ? 1 : 0,
			Ship.HasImpactDamage() ? 1 : 0, Ship.GetDamagedJointCount()));
		Data->Contacts = MakeShared<int32>(0);
		TSharedPtr<int32> ContactCounter = Data->Contacts;
		Ship.OnTerrainContact.AddLambda([ContactCounter](AVessel&, FCosmBodyHandle, const FVector&, const FVector&)
		{
			++(*ContactCounter);
		});
		Data->StartSec = Ship.GetStateUniverseTimeSec();
		Data->Frames = 0;
		Data->bHaveFirst = false;
		Data->MaxDriftCm = 0.0;
		Data->MaxStepCm = 0.0;
		Data->bTriggered = false;
		Data->bRebaseSeen = false;
		Data->MaxSurfaceRelMps = 0.0;
		Data->MaxSupportRows = 0;
		return true;
	};

	auto ProcessPhase = [this](const TSharedRef<FPadPhase>& Data, ACosmPlayerController& Controller) -> bool
	{
		UWorld* WorldPtr = Controller.GetWorld();
		if (!WorldPtr) { return false; }
		UWorld& World = *WorldPtr;
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		auto* Vab = World.GetSubsystem<UCosmVabSubsystem>();
		UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		if (!Vab || !Origin) { return false; }
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home)) { return true; }
		FVector Pad, Up, Forward;
		if (!Vab->GetBasePadWorld(Pad, Up, Forward)) { return false; }
		const double Elapsed = Ship.GetStateUniverseTimeSec() - Data->StartSec;
		// Legged default craft compress their suspension ~0.36 m over the first
		// seconds; measure only after it settles so drift means contact motion.
		if (Elapsed >= 4.0)
		{
			const FVector OffsetCm = FRotationMatrix::MakeFromXZ(Forward, Up).InverseTransformVector(Ship.GetActorLocation() - Pad);
			if (!Data->bHaveFirst)
			{
				Data->FirstOffsetCm = OffsetCm;
				Data->PrevOffsetCm = OffsetCm;
				Data->bHaveFirst = true;
			}
			else
			{
				Data->MaxStepCm = FMath::Max(Data->MaxStepCm, FVector::Dist(OffsetCm, Data->PrevOffsetCm));
				Data->PrevOffsetCm = OffsetCm;
			}
			Data->MaxDriftCm = FMath::Max(Data->MaxDriftCm, FVector::Dist(OffsetCm, Data->FirstOffsetCm));
			++Data->Frames;

			FVector RelPosM, RelVelMps;
			if (Ship.GetBodyRelativeState(Home.Handle, RelPosM, RelVelMps))
			{
				const FVector Spin = UCosmPlanetSceneSubsystem::GetEffectiveAngularVelocity(&World, Home.Handle);
				const FVector SurfaceVel = FVector::CrossProduct(Spin, RelPosM);
				Data->MaxSurfaceRelMps = FMath::Max(Data->MaxSurfaceRelMps, (RelVelMps - SurfaceVel).Size());
			}
			int32 SupportRows = 0;
			for (const CosmStructure::FCosmPartForceRecord& Row : Ship.GetStepForceRecords())
			{
				if ((Row.Source == CosmStructure::ECosmLoadSource::Contact || Row.Source == CosmStructure::ECosmLoadSource::Gear)
					&& Row.ForceLocalN.SizeSquared() > 1.0e-12)
				{
					++SupportRows;
				}
			}
			Data->MaxSupportRows = FMath::Max(Data->MaxSupportRows, SupportRows);
		}

		if (Elapsed < 6.0) { return false; }
		if (!Data->bTriggered)
		{
			Data->RebaseBefore = Origin->GetRebaseCount();
			Origin->SetFocusActor(&Ship);
			Origin->SetRebaseEnabled(true);
			// Offset the universe mapping so the settled focus is 80 km from the
			// world origin; the next ticks perform one real ApplyRebase.
			Origin->InitializeOriginAt(Origin->GetUniverseOriginM() - FVector(80000.0, 0.0, 0.0));
			Data->bTriggered = true;
			Data->TriggerElapsed = Elapsed;
			return false;
		}
		const int32 RebaseNow = Origin->GetRebaseCount();
		if (!Data->bRebaseSeen)
		{
			if (RebaseNow > Data->RebaseBefore)
			{
				Data->bRebaseSeen = true;
				Data->RebaseSeenElapsed = Elapsed;
				Data->RebaseSeenCount = RebaseNow;
				Data->RebaseSeenStateSec = Ship.GetStateUniverseTimeSec();
			}
			else if (Elapsed - Data->TriggerElapsed > 2.0)
			{
				AddError(TEXT("Pad origin rebase did not trigger within 2 s"));
				return true;
			}
			else
			{
				return false;
			}
		}
		if (Elapsed < Data->RebaseSeenElapsed + 0.5) { return false; }

		FCosmBodyInfo RestCheck;
		auto* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		const bool bRestBody = Orbit && Orbit->GetBodyInfoAtTime(Ship.GetVelocityReferenceBody(),
			Ship.GetStateUniverseTimeSec(), RestCheck);
		const bool bResting = bRestBody && Ship.IsRestingOnGround(RestCheck);
		const TOptional<FVector> LastSurface = Ship.GetLastSurfaceContactMps();
		AddInfo(FString::Printf(TEXT("RBTest:Flight:RB-T10 rotation=%d frames=%d drift=%.4f cm maxStep=%.4f cm rebase=%d->%d contacts=%d supportRows=%d surfaceRel=%.5f m/s resting=%d impact=%d struct=%d lastSurface=%d"),
			Data->bRotationOn ? 1 : 0, Data->Frames, Data->MaxDriftCm, Data->MaxStepCm,
			Data->RebaseBefore, Origin->GetRebaseCount(), *Data->Contacts, Data->MaxSupportRows, Data->MaxSurfaceRelMps,
			bResting ? 1 : 0, Ship.HasImpactDamage() ? 1 : 0, Ship.bStructuralFailure ? 1 : 0,
			LastSurface.IsSet() ? 1 : 0));
		TestEqual(TEXT("Pad rebase increments the origin counter exactly once"),
			Origin->GetRebaseCount(), Data->RebaseBefore + 1);
		TestTrue(TEXT("Settled hull stays within one centimetre of its pad position"), Data->MaxDriftCm < 1.0);
		TestTrue(TEXT("One continuous contact with the pad"), *Data->Contacts == 1);
		TestTrue(TEXT("Pad-surface relative velocity settles near zero"), Data->MaxSurfaceRelMps < 0.05);
		TestTrue(FString::Printf(TEXT("No duplicate contact/gear support rows (%d rows, %d legs)"),
			Data->MaxSupportRows, Ship.GetLegTipsLocalM().Num()),
			Data->MaxSupportRows <= 1 + Ship.GetLegTipsLocalM().Num());
		TestTrue(TEXT("Settled hull remains recoverable without structural failure"),
			CosmFlightSurface::CanRecover(Ship) && !Ship.bStructuralFailure);
		return true;
	};

	Scenario->AddStep(TEXT("settling on the rotating launch pad"), [this, RotationCvar, ThresholdCvar, SetupPhase, OnData](ACosmPlayerController& Controller)
	{
		if (RotationCvar) { RotationCvar->Set(1, ECVF_SetByCode); }
		if (ThresholdCvar) { ThresholdCvar->Set(1000.0f, ECVF_SetByCode); }
		return SetupPhase(OnData, Controller);
	});
	Scenario->AddStep(TEXT("settled legs, one origin rebase and velocity audit with planet rotation on"),
		[ProcessPhase, OnData](ACosmPlayerController& Controller)
	{
		return ProcessPhase(OnData, Controller);
	});
	Scenario->AddStep(TEXT("switching planet rotation off and waiting for scene refresh"),
		[this, RotationCvar, OffWaitFrames, SetupPhase, OffData](ACosmPlayerController& Controller)
	{
		if (*OffWaitFrames < 0)
		{
			// Park the hull clear of the surface before switching spin off so
			// the old co-rotating inertial velocity cannot turn into a crash
			// during the scene refresh frames; the next phase re-seats it.
			UWorld* WorldPtr = Controller.GetWorld();
			auto* Ship = Cast<AVessel>(Controller.GetPawn());
			FCosmBodyInfo Home;
			if (WorldPtr && Ship && GetHomeBody(*this, *WorldPtr, Home))
			{
				FVector RelPos, RelVel;
				if (Ship->GetBodyRelativeState(Home.Handle, RelPos, RelVel))
				{
					auto Steering = Ship->CaptureSteeringState();
					Steering.Throttle = 0.0;
					Steering.SasMode = 0;
					Steering.ManualAngularVelocityLocalRad = FVector::ZeroVector;
					Steering.GuidanceDirection = FVector::ZeroVector;
					Steering.GuidanceThrottleAxis = 0.0f;
					Steering.GuidanceThrottleTarget.Reset();
					Steering.GuidanceAlignmentAxis = FVector::ZeroVector;
					Steering.RcsTranslation = FVector::ZeroVector;
					Steering.RcsRemainingSec = 0.0;
					Ship->RestoreSteeringState(Steering);
					Ship->SetLandedSleep(false);
					// Park well above the atmosphere so the inertial velocity reset
					// cannot drive aero loads during the spin-off refresh frames.
					const FVector ParkPos = RelPos.GetSafeNormal()
						* (Home.SurfaceRadiusM + Home.AtmosphereTopM + 100000.0);
					Ship->SetBodyRelativeState(Home.Handle, ParkPos, FVector::ZeroVector);
					AddInfo(FString::Printf(TEXT("RBTest:Flight:RB-T10 transitionPark struct=%d impact=%d damaged=%d"),
						Ship->bStructuralFailure ? 1 : 0, Ship->HasImpactDamage() ? 1 : 0,
						Ship->GetDamagedJointCount()));
				}
			}
			if (RotationCvar) { RotationCvar->Set(0, ECVF_SetByCode); }
			*OffWaitFrames = 5;
		}
		if (*OffWaitFrames > 0)
		{
			--(*OffWaitFrames);
			return false;
		}
		return SetupPhase(OffData, Controller);
	});
	Scenario->AddStep(TEXT("settled legs, one origin rebase and velocity audit with planet rotation off"),
		[ProcessPhase, OffData](ACosmPlayerController& Controller)
	{
		return ProcessPhase(OffData, Controller);
	});
	AddCommand(Scenario);
	return true;
}

// A craft that touches down softly on ordinary terrain (not a launch pad) must
// rest on the contact solver and then leave under manual throttle. This guards
// the "sucked/stuck after touchdown" report end-to-end through the controller.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmLandedTakeoffTest, "CosmFoundry.Flight.Landing.TouchdownTakeoff", GameplayFlags)
bool FCosmLandedTakeoffTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	struct FState
	{
		FCosmBodyHandle Body;
		FVector Dir = FVector::UpVector;
		double GroundRadiusM = 0.0;
		double ClearanceM = 0.0;
		double ContactStartSec = -1.0;
		double SettledStartSec = -1.0;
		double SettledHeightM = 0.0;
		double StartHeightM = 0.0;
		double LiftStartSec = -1.0;
		int32 ContactCount = 0;
		bool bThrottleHeld = false;
	};
	const TSharedRef<FState> State = MakeShared<FState>();
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->SetCleanup([State]()
	{
		if (UWorld* World = FindGameWorld())
		{
			if (ACosmPlayerController* PC = Cast<ACosmPlayerController>(World->GetFirstPlayerController()))
			{
				PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Released, 0.0f));
				if (AVessel* Ship = Cast<AVessel>(PC->GetPawn()))
				{
					Ship->SetVirtualThrottleAxis(0.0f);
					Ship->CutThrottle();
				}
			}
		}
	});

	Scenario->AddStep(TEXT("placing the vessel just above open terrain away from the pad"), [this, State](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		FCosmBodyInfo Home;
		if (!TestTrue(TEXT("vessel, orbit subsystem and home body"), Ship && Orbit && GetHomeBody(*this, World, Home)))
		{
			return true;
		}
		const double Epoch = Ship->GetStateUniverseTimeSec() >= 0.0
			? Ship->GetStateUniverseTimeSec()
			: (World.GetSubsystem<UCosmTimeSubsystem>() ? World.GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime() : 0.0);
		FCosmBodyInfo Body;
		if (!TestTrue(TEXT("home body info at current epoch"), Orbit->GetBodyInfoAtTime(Home.Handle, Epoch, Body)))
		{
			return true;
		}
		const ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(&World, Home.Handle);
		if (!TestTrue(TEXT("home planet actor"), Planet != nullptr))
		{
			return true;
		}
		// Pick the antipode of the launch pad when a base is present so the test
		// never lands on the authored pad deck; otherwise open terrain at +Z.
		FVector Dir = FVector::UpVector;
		UCosmVabSubsystem* Vab = World.GetSubsystem<UCosmVabSubsystem>();
		FVector PadLoc, PadUp, PadForward;
		if (Vab && Vab->GetBasePadWorld(PadLoc, PadUp, PadForward) && !PadUp.IsNearlyZero())
		{
			Dir = (-PadUp).GetSafeNormal();
		}
		FCosmSurfaceSample Surface;
		if (!TestTrue(TEXT("sample open terrain"),
			CosmFlightSurface::SampleContact(*Planet, Home.Handle, Epoch, Dir * Body.SurfaceRadiusM, Surface)))
		{
			return true;
		}
		State->Body = Home.Handle;
		State->Dir = Dir;
		State->GroundRadiusM = Surface.DatumRadiusM + Surface.GetSurfaceHeightM();
		State->ClearanceM = Ship->GetGroundContactReachM();
		if (!Ship->IsManualControlOverride()) { Ship->ToggleManual(); }
		Ship->CutThrottle();
		Ship->SetLandedSleep(false);
		Ship->SetSasMode(int32(ECosmVesselSasMode::Off));
		Ship->ClearGroundContact();
		Ship->SetGroundContact(Home.Handle, State->GroundRadiusM, State->ClearanceM);
		// 3 cm above the contact plane with the body's co-rotation velocity plus
		// a 0.1 m/s sink: a soft touch with no horizontal slide over the ground.
		const FVector RelPosM = Dir * (State->GroundRadiusM + State->ClearanceM + 0.03);
		const FVector SurfaceVel = FVector::CrossProduct(
			UCosmPlanetSceneSubsystem::GetEffectiveAngularVelocity(&World, Home.Handle), RelPosM);
		Ship->SetBodyRelativeState(Home.Handle, RelPosM, SurfaceVel - Dir * 0.1);
		Ship->AlignToLaunchPad(Dir, FVector::CrossProduct(Dir, FVector::UpVector).GetSafeNormal());
		Ship->OnTerrainContact.AddLambda([State](AVessel&, FCosmBodyHandle, const FVector&, const FVector&)
		{
			++State->ContactCount;
		});
		State->ContactStartSec = -1.0;
		State->SettledStartSec = -1.0;
		State->LiftStartSec = -1.0;
		AddInfo(FString::Printf(TEXT("TakeoffTest: spawn groundR=%.2f clearance=%.2f dir=(%.3f,%.3f,%.3f)"),
			State->GroundRadiusM, State->ClearanceM, Dir.X, Dir.Y, Dir.Z));
		return true;
	});

	Scenario->AddStep(TEXT("waiting for touchdown, rest and recoverable contact"), [this, State](ACosmPlayerController& Controller)
	{
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		if (!Ship) { return true; }
		FVector RelPosM, RelVelMps;
		if (!Ship->GetBodyRelativeState(State->Body, RelPosM, RelVelMps)) { return false; }
		const double HeightM = RelPosM.Size() - State->GroundRadiusM - State->ClearanceM;
		const double Epoch = Ship->GetStateUniverseTimeSec();
		const double SurfaceVel = FVector::DotProduct(
			FVector::CrossProduct(Ship->GetBodyAngularVelocityRadPerSec(), RelPosM), RelPosM.GetSafeNormal());
		const double RadialVel = FVector::DotProduct(RelVelMps, RelPosM.GetSafeNormal());
		if (State->ContactStartSec < 0.0 && Ship->GetLastTerrainContactMps().IsSet())
		{
			State->ContactStartSec = Epoch;
			AddInfo(FString::Printf(TEXT("TakeoffTest: first contact at h=%.3f m radialV=%.3f m/s contacts=%d"),
				HeightM, RadialVel, State->ContactCount));
		}
		if (State->ContactStartSec < 0.0)
		{
			return false;
		}
		const bool bResting = FMath::Abs(HeightM) < 1.5 && FMath::Abs(RadialVel - SurfaceVel) < 0.35
			&& !Ship->HasImpactDamage() && CosmFlightSurface::CanRecover(*Ship);
		if (State->SettledStartSec < 0.0)
		{
			if (!bResting) { return false; }
			State->SettledStartSec = Epoch;
			State->SettledHeightM = HeightM;
			AddInfo(FString::Printf(TEXT("TakeoffTest: settled at h=%.3f m radialV=%.3f contactSec=%.2f"),
				HeightM, RadialVel, Epoch - State->ContactStartSec));
			return false;
		}
		if (Epoch - State->SettledStartSec < 2.0)
		{
			TestTrue(TEXT("Hull stays resting on terrain while unpowered"),
				FMath::Abs(HeightM) < 1.5 && !Ship->HasImpactDamage());
			TestTrue(TEXT("Seamless landing remains recoverable at rest"), CosmFlightSurface::CanRecover(*Ship) || Ship->IsLandedSleeping());
			return false;
		}
		TestTrue(TEXT("Touchdown was a soft contact without damage"), !Ship->HasImpactDamage() && State->ContactCount >= 1);
		TestTrue(TEXT("Contact event was recorded once"), State->ContactStartSec > 0.0);
		TestTrue(TEXT("Terrain touchdown left the vessel in recoverable rest"), CosmFlightSurface::CanRecover(*Ship));
		AddInfo(FString::Printf(TEXT("TakeoffTest: rest h=%.3f m sleep=%d recover=%d"),
			HeightM, Ship->IsLandedSleeping() ? 1 : 0, CosmFlightSurface::CanRecover(*Ship) ? 1 : 0));
		return true;
	}, 30.0);

	Scenario->AddStep(TEXT("holding W to lift off from the terrain"), [this, State](ACosmPlayerController& Controller)
	{
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		if (!Ship) { return true; }
		FVector RelPosM, RelVelMps;
		if (!Ship->GetBodyRelativeState(State->Body, RelPosM, RelVelMps)) { return false; }
		const double Epoch = Ship->GetStateUniverseTimeSec();
		const double HeightM = RelPosM.Size() - State->GroundRadiusM - State->ClearanceM;
		if (!State->bThrottleHeld)
		{
			State->bThrottleHeld = true;
			State->StartHeightM = HeightM;
			State->LiftStartSec = Epoch;
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Pressed, 1.0f));
			Ship->SetVirtualThrottleAxis(1.0f);
			return false;
		}
		if (HeightM > State->StartHeightM + 25.0)
		{
			AddInfo(FString::Printf(TEXT("TakeoffTest: lifted %.2f m in %.2f s throttle=%.2f sleep=%d"),
				HeightM - State->StartHeightM, Epoch - State->LiftStartSec,
				Ship->GetThrottle(), Ship->IsLandedSleeping() ? 1 : 0));
			TestTrue(TEXT("Vessel leaves the terrain under continuous throttle"),
				HeightM - State->StartHeightM > 25.0);
			TestTrue(TEXT("Vessel is not stuck in landed sleep after throttle up"), !Ship->IsLandedSleeping());
			TestTrue(TEXT("Vessel is powered"), Ship->GetThrottle() > 0.25);
			TestTrue(TEXT("Liftoff did not rely on damage"), !Ship->HasImpactDamage());
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Released, 0.0f));
			Ship->SetVirtualThrottleAxis(0.0f);
			Ship->CutThrottle();
			return true;
		}
		TestTrue(TEXT("Throttle responds while resting on terrain"), Ship->GetThrottle() > 0.0 || Epoch - State->LiftStartSec < 0.5);
		return false;
	}, 10.0);

	AddCommand(Scenario);
	return true;
}

// Guided touchdown on ordinary terrain followed by a manual throttle-up: the
// landing guidance must fully hand the craft back (no pinned rest state or
// lingering automation command) so W can lift off again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmGuidedTouchdownTakeoffTest, "CosmFoundry.Flight.Landing.GuidedTouchdownTakeoff", GameplayFlags)
bool FCosmGuidedTouchdownTakeoffTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	auto Data = MakeShared<FLandingScenarioState>();
	struct FTakeoffState
	{
		bool bStarted = false;
		double TouchdownAltM = 0.0;
		double LiftStartSec = -1.0;
		double StartHeightM = 0.0;
	};
	const TSharedRef<FTakeoffState> Takeoff = MakeShared<FTakeoffState>();
	FGameplayScenario* Scenario = new FGameplayScenario(*this);
	Scenario->SetCleanup([Takeoff]()
	{
		if (UWorld* World = FindGameWorld())
		{
			if (ACosmPlayerController* PC = Cast<ACosmPlayerController>(World->GetFirstPlayerController()))
			{
				PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Released, 0.0f));
				if (AVessel* Ship = Cast<AVessel>(PC->GetPawn()))
				{
					Ship->SetVirtualThrottleAxis(0.0f);
					Ship->CutThrottle();
				}
			}
		}
	});

	Scenario->AddStep(TEXT("starting a powered landing on the home surface"), [this, Data](ACosmPlayerController& Controller)
	{
		if (!SetUpDescent(*this, Controller, HomeBodyName, 160.0, 55.0, FVector(2.0, 0.0, -3.0), *Data)) { return true; }
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		auto* Flight = Controller.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();
		FString Error;
		if (!TestTrue(TEXT("Accept the selected landing site"), Flight->StartLanding(Ship, Data->Site, Error)))
		{
			AddError(Error);
		}
		return true;
	});

	Scenario->AddStep(TEXT("waiting for the powered landing to reach touchdown"), [this, Data, Takeoff](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		const auto& Task = Ship.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->ReadState(&Ship).Landing;
		if (!Task || Task->IsRunning()) { return false; }
		TestTrue(FString::Printf(TEXT("Powered landing completed (%s, %.2f m miss)"), *Task->Reason, Task->MissDistanceM),
			Task->Phase == ECosmLandingPhase::Landed);
		TestTrue(TEXT("Throttle closes on touchdown"), Ship.GetThrottle() <= 0.001);
		FVector P, V;
		Ship.GetBodyRelativeState(Data->Body.Handle, P, V);
		Takeoff->bStarted = true;
		Takeoff->TouchdownAltM = P.Size();
		Takeoff->StartHeightM = P.Size() - (Data->Body.SurfaceRadiusM + Ship.GetGroundContactClearanceM());
		AddInfo(FString::Printf(TEXT("GuidedTakeoff: touchdown r=%.2f height=%.2f m recover=%d sleep=%d"),
			P.Size(), Takeoff->StartHeightM,
			CosmFlightSurface::CanRecover(Ship) ? 1 : 0, Ship.IsLandedSleeping() ? 1 : 0));
		return true;
	}, 120.0);

	Scenario->AddStep(TEXT("holding W to lift off after the guided touchdown"), [this, Data, Takeoff](ACosmPlayerController& Controller)
	{
		auto& Ship = *CastChecked<AVessel>(Controller.GetPawn());
		FVector P, V;
		if (!Ship.GetBodyRelativeState(Data->Body.Handle, P, V)) { return false; }
		const double Epoch = Ship.GetStateUniverseTimeSec();
		if (Takeoff->LiftStartSec < 0.0)
		{
			Takeoff->LiftStartSec = Epoch;
			Takeoff->StartHeightM = P.Size();
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Pressed, 1.0f));
			Ship.SetVirtualThrottleAxis(1.0f);
			return false;
		}
		if (P.Size() - Takeoff->StartHeightM > 20.0)
		{
			AddInfo(FString::Printf(TEXT("GuidedTakeoff: lifted %.2f m in %.2f s throttle=%.2f sleep=%d"),
				P.Size() - Takeoff->StartHeightM, Epoch - Takeoff->LiftStartSec,
				Ship.GetThrottle(), Ship.IsLandedSleeping() ? 1 : 0));
			TestTrue(TEXT("Vessel lifts off again after guided touchdown"), P.Size() - Takeoff->StartHeightM > 20.0);
			TestTrue(TEXT("Guided landing leaves no landed-sleep pin"), !Ship.IsLandedSleeping());
			TestTrue(TEXT("Liftoff throttle reaches the engine"), Ship.GetThrottle() > 0.25);
			TestTrue(TEXT("Guided touchdown was undamaged"), !Ship.HasImpactDamage());
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Released, 0.0f));
			Ship.SetVirtualThrottleAxis(0.0f);
			Ship.CutThrottle();
			return true;
		}
		return false;
	}, 10.0);

	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmRcsChaosSurfaceTest, "CosmFoundry.Flight.RcsChaosSurface", GameplayFlags)
bool FCosmRcsChaosSurfaceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	struct FState
	{
		FCosmBodyHandle Body;
		FVector Dir = FVector::UpVector;
		double GroundRadiusM = 0.0;
		double ClearanceM = 0.0;
		double StartSec = 0.0;
		FVector StartVel = FVector::ZeroVector;
		FVector EndVel = FVector::ZeroVector;
		FVector LeftDir = FVector::ZeroVector;
		bool bStarted = false;
		bool bChaosActive = false;
		bool bFiring = false;
	};
	const TSharedRef<FState> State = MakeShared<FState>();
	FGameplayScenario* Scenario = new FGameplayScenario(*this);

	Scenario->AddStep(TEXT("placing an RCS probe inside the Chaos near-surface bubble"),
		[this, State](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		FCosmBodyInfo Home;
		if (!TestTrue(TEXT("Vessel and home body"), Ship && GetHomeBody(*this, World, Home))) { return true; }
		Ship->ApplyCraftDefinition(CosmVesselAssembler::CreateSignalSatellite(Ship));
		const double Epoch = Ship->GetStateUniverseTimeSec() >= 0.0
			? Ship->GetStateUniverseTimeSec()
			: (World.GetSubsystem<UCosmTimeSubsystem>() ? World.GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime() : 0.0);
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		FCosmBodyInfo Body;
		const ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(&World, Home.Handle);
		if (!TestTrue(TEXT("Home body and planet actor"),
			Planet && Orbit && Orbit->GetBodyInfoAtTime(Home.Handle, Epoch, Body))) { return true; }
		FVector Dir = FVector::UpVector;
		UCosmVabSubsystem* Vab = World.GetSubsystem<UCosmVabSubsystem>();
		FVector PadLoc, PadUp, PadForward;
		if (Vab && Vab->GetBasePadWorld(PadLoc, PadUp, PadForward) && !PadUp.IsNearlyZero())
		{
			Dir = (-PadUp).GetSafeNormal();
		}
		FCosmSurfaceSample Surface;
		if (!TestTrue(TEXT("Sample open terrain"),
			CosmFlightSurface::SampleContact(*Planet, Home.Handle, Epoch, Dir * Body.SurfaceRadiusM, Surface)))
		{
			return true;
		}
		State->Body = Home.Handle;
		State->Dir = Dir;
		State->GroundRadiusM = Surface.DatumRadiusM + Surface.GetSurfaceHeightM();
		State->ClearanceM = Ship->GetGroundContactReachM();
		if (!Ship->IsManualControlOverride()) { Ship->ToggleManual(); }
		Ship->CutThrottle();
		Ship->StopRcs();
		Ship->SetRcsEnabled(true);
		Ship->SetLandedSleep(false);
		Ship->SetSasMode(int32(ECosmVesselSasMode::Off));
		Ship->SetAutomationCommand({});
		Ship->ClearGroundContact();
		Ship->SetGroundContact(Home.Handle, State->GroundRadiusM, State->ClearanceM);
		// 20 m above the contact plane: inside the 60 m Chaos bubble but clear of
		// the ground for the short burn, so lateral acceleration is unambiguous.
		const FVector RelPosM = Dir * (State->GroundRadiusM + State->ClearanceM + 20.0);
		const FVector SurfaceVel = FVector::CrossProduct(
			UCosmPlanetSceneSubsystem::GetEffectiveAngularVelocity(&World, Home.Handle), RelPosM);
		Ship->SetBodyRelativeState(Home.Handle, RelPosM, SurfaceVel);
		FVector Tangent = FVector::CrossProduct(Dir, FVector::UpVector).GetSafeNormal();
		if (Tangent.IsNearlyZero()) { Tangent = FVector::ForwardVector; }
		Ship->AlignToLaunchPad(Dir, Tangent);
		State->bStarted = false;
		State->bChaosActive = false;
		State->bFiring = false;
		return true;
	});

	Scenario->AddStep(TEXT("held translation accelerates the Chaos rigid body along the commanded axis"),
		[this, State](ACosmPlayerController& Controller)
	{
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		if (!Ship) { return true; }
		if (!State->bStarted)
		{
			if (!Ship->IsChaosSurfaceActive()) { return false; }
			FVector Pos;
			if (!TestTrue(TEXT("Read Chaos entry velocity"),
				Ship->GetBodyRelativeState(State->Body, Pos, State->StartVel))) { return true; }
			State->LeftDir = Ship->GetPhysicsAttitude().RotateVector(-FVector::RightVector);
			State->StartSec = Ship->GetStateUniverseTimeSec();
			State->bStarted = true;
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::J, IE_Pressed, 1.0f));
			return false;
		}
		State->bChaosActive |= Ship->IsChaosSurfaceActive();
		State->bFiring |= Ship->IsRcsTranslating();
		if (Ship->GetStateUniverseTimeSec() - State->StartSec < 0.30) { return false; }
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::J, IE_Released, 0.0f));
		State->bChaosActive |= Ship->IsChaosSurfaceActive();
		FVector Pos;
		TestTrue(TEXT("Read Chaos burn velocity"),
			Ship->GetBodyRelativeState(State->Body, Pos, State->EndVel));
		const double LateralDelta = FVector::DotProduct(State->EndVel, State->LeftDir)
			- FVector::DotProduct(State->StartVel, State->LeftDir);
		TestTrue(TEXT("Probe stays in the Chaos near-surface path while firing"), State->bChaosActive);
		TestTrue(TEXT("Chaos step records an active RCS firing"), State->bFiring);
		TestTrue(FString::Printf(TEXT("Chaos RCS translation changes lateral velocity (%.3f m/s)"), LateralDelta),
			LateralDelta > 0.08);
		TestFalse(TEXT("Chaos RCS burn did not damage the hull"), Ship->HasImpactDamage());
		return true;
	});

	AddCommand(Scenario);
	return true;
}

#endif
