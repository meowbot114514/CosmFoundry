#if WITH_DEV_AUTOMATION_TESTS

#include "CosmGameplayScenario.h"
#include "Cosm3DMapPawn.h"
#include "CosmEcology.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetGeography.h"
#include "CosmPlanetSceneSubsystem.h"
#include "CosmPlanetShellComponent.h"
#include "CosmPlanetVisual.h"
#include "CosmTerrainLODComponent.h"
#include "CosmVabSubsystem.h"
#include "CosmVesselAssembler.h"
#include "CosmVesselSimulationSubsystem.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "DynamicRHI.h"
#include "HAL/PlatformMemory.h"
#include "ProceduralMeshComponent.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Performance/CosmPerf.h"
#include "RHIStats.h"

using namespace CosmGameplayTest;

// Same game, possession, HUD, world and render loop as a normal flight. The runner
// selects one workload per process. Never write a player's craft or save slot.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmPerfSpecial, "CosmFoundry.Performance.Special",
	GameplayFlags | EAutomationTestFlags::NonNullRHI)

namespace CosmSpecial
{
	struct FRun
	{
		int32 Case = 0;
		double Warmup = 0.0, Seconds = 0.0, Start = 0.0, Last = 0.0;
		int32 Frames = 0, Steps = 0, PeakPlants = 0, PeakStageCount = 0;
		double SetupMs = 0, NodeTime = 0, Amplitude = 0;
		FString Id, Owner;
		FCosmBodyInfo Home;
		TWeakObjectPtr<ACosmPlanetActor> Planet;
		TWeakObjectPtr<AVessel> Vessel;
		FVector Site = FVector::UpVector, Along = FVector::ForwardVector;
		double FloorM = 0;
		bool bEntered = false;
		int32 MinShell = MAX_int32, MaxShell = 0;
		double LastReturnMb = 0, FirstReturnMb = 0;
		TArray<int32> DrawHistory, PrimitiveHistory;
		TWeakPtr<FCosmVabCatalogView> PreviousCatalog;
		int32 ReusedCatalogs = 0;
	};

	// Keep both frame-time and workload counts. RHI primitives count submitted
	// primitives across all passes, not just distinct terrain triangles.
	void Measure(FRun& Run)
	{
		using namespace CosmPerf;
		static const auto Draws = RegisterMetric(TEXT("cosm.render.draw_calls"), ECosmPerfMetricType::Gauge, TEXT("count"), TEXT("Render"));
		static const auto Prims = RegisterMetric(TEXT("cosm.render.primitives"), ECosmPerfMetricType::Gauge, TEXT("count"), TEXT("Render"));
		static const auto Texture = RegisterMetric(TEXT("cosm.render.texture_memory_mb"), ECosmPerfMetricType::Gauge, TEXT("MiB"), TEXT("Render"));
		static const auto Resident = RegisterMetric(TEXT("cosm.planetary.pqs.resident_triangles"), ECosmPerfMetricType::Gauge,TEXT("count"), TEXT("PQS"));
		static const auto Shell = RegisterMetric(TEXT("cosm.planetary.shell_triangles"), ECosmPerfMetricType::Gauge,TEXT("count"), TEXT("PQS"));
		static const auto Plants = RegisterMetric(TEXT("cosm.planetary.plant_instances"), ECosmPerfMetricType::Gauge,TEXT("count"), TEXT("PQS"));
		if (GDynamicRHI && !GUsingNullRHI)
		{
			SetGauge(Draws,GNumDrawCallsRHI[0]);
			SetGauge(Prims,GNumPrimitivesDrawnRHI[0]);
			Run.DrawHistory.Add(GNumDrawCallsRHI[0]);
			Run.PrimitiveHistory.Add(GNumPrimitivesDrawnRHI[0]);
			if (Run.Frames % 30 == 0)
			{
				FTextureMemoryStats Stats;
				RHIGetTextureMemoryStats(Stats);
				SetGauge(Texture,double(Stats.StreamingMemorySize + Stats.NonStreamingMemorySize)/1048576.);
			}
		}
		if (auto* Planet = Run.Planet.Get())
		{
			if (auto* Terrain = Planet->GetTerrainLOD()) { SetGauge(Resident,Terrain->GetTotalTriangleCount()); }
			if (auto* Far = Planet->FarShell.Get())
			{
				int32 Count = 0;
				if (Far->IsVisible() && !Planet->IsHidden())
				{
					for (int32 I=0; I<Far->GetNumSections(); ++I)
					{
						const auto* Section = Far->GetProcMeshSection(I);
						if (Section && Section->bSectionVisible) { Count += Section->ProcIndexBuffer.Num()/3; }
					}
				}
				SetGauge(Shell,Count);
				if (Count>0) { Run.MinShell=FMath::Min(Run.MinShell,Count); Run.MaxShell=FMath::Max(Run.MaxShell,Count); }
			}
			const int32 Visible = Planet->GetVisiblePlantCount();
			SetGauge(Plants,Visible);
			Run.PeakPlants=FMath::Max(Run.PeakPlants,Visible);
		}
	}

	// Use the same ecological constraints as the renderer. Select a low slope
	// sunlit forest from the active recipe instead of hard-coding coordinates.
	bool FindSite(FRun& Run)
	{
		auto& Planet = *Run.Planet.Get();
		const auto& Def = *Planet.GetPlanetDefinition();
		const FVector Sun = Planet.GetActorQuat().UnrotateVector(-Run.Home.UniPosM.GetSafeNormal());
		for (int32 I=0; I<8192; ++I)
		{
			const FVector D = FVector(FMath::Cos(I*2.4),FMath::Sin(I*2.4),I/2048.-2).GetSafeNormal();
			if ((D|Sun)<.45) { continue; }
			const double Height = Planet.GetHeightAtDirMeters(D);
			const double Alt = Height-Def.SeaLevelMeters;
			if (Alt<60) { continue; }
			if (Run.Case == 13)
			{
				double Temp,Moisture;
				Planet.GetGeography()->EvalClimate(D,Alt,Temp,Moisture);
				const double Slope=CosmPlanetVisual::ShellSlope(Def,*Planet.GetSampler(),D,false);
				if (CosmEcology::Evaluate(Def,D*Def.RadiusMeters,Alt,Temp,Moisture,Slope).Trees < .35f) { continue; }
			}
			Run.Site=D;
			FVector Other;
			D.FindBestAxisVectors(Run.Along,Other);
			Run.FloorM=Def.RadiusMeters+Height;
			return true;
		}
		return false;
	}

	// Scripted trajectory replay isolates an identical height/time workload
	// across machines. Each frame uses the real manual atmosphere/heat pipeline.
	void PlaceShip(FRun& Run, double Fraction)
	{
		auto& Ship = *Run.Vessel.Get();
		auto& Planet = *Run.Planet.Get();
		const double Distance = Run.Case==13 ? Fraction * Run.Seconds * 140. : 0.;
		const FVector D=(Run.Site+Run.Along*(Distance/Run.Home.SurfaceRadiusM)).GetSafeNormal();
		const FQuat Spin=Planet.GetActorQuat();
		const FVector Up=Spin.RotateVector(D);
		const double Floor = Run.Case==13 ? Planet.GetRadiusMeters()+Planet.GetHeightAtDirMeters(D) : Run.FloorM;
		const double H = Run.Case==14 ? 400000.*FMath::Pow(1.-Fraction,3.) : (Run.Case==13 ? 70. : 0.);
		FVector V = FVector::ZeroVector;
		if (Run.Case==13) { V=Spin.RotateVector(Run.Along)*140.; }
		if (Run.Case==14)
		{
			V=Spin.RotateVector(Run.Along)*(4500.*FMath::SmoothStep(0.,90000.,H))
				-Up*(350.*FMath::SmoothStep(0.,30000.,H));
		}
		Ship.SetBodyRelativeState(Run.Home.Handle,Up*(Floor+H+Ship.GetGroundContactReachM()+.1),V);
		Ship.AlignToLaunchPad(Up,Spin.RotateVector(Run.Along));
		if (Run.Case==12) { Ship.SetLaunchPadContact(Run.Home.Handle,Floor+Ship.GetGroundContactReachM()+.1); Ship.SetLandedSleep(true); }
	}

	UVesselDefinition* LargeRocket(UObject* Outer)
	{
		UVesselDefinition* Craft = CosmVesselAssembler::CreateDemoRocket(Outer);
		if (!Craft) { return nullptr; }
		UPartDefinition* Plate=NewObject<UPartDefinition>(Craft);
		Plate->PartId=TEXT("perf_skin");
		Plate->Category=EPartCategory::Structure;
		Plate->Physics.DryMassKg=1.;
		Plate->Physics.SizeM=FVector(.17,.17,.17);
		Plate->Visual.MeshScaleM=Plate->Physics.SizeM;
		Plate->bConfigMigrated=true;
		const int32 First=Craft->Parts.Num();
		for (int32 I=0; I<500-First; ++I)
		{
			const double A=(I%32)*(2.*UE_DOUBLE_PI)/32;
			auto& Part=Craft->Parts.AddDefaulted_GetRef();
			Part.Part=Plate;
			Part.Stage=0;
			Part.RelTransform=FTransform(FQuat(FVector::UpVector,A), FVector(146*FMath::Cos(A),146*FMath::Sin(A),-970.+(I/32)*22.),Plate->GetVisualScaleM());
		}
		return Craft;
	}
}

bool FCosmPerfSpecial::RunTest(const FString&)
{
	using namespace CosmSpecial;
	const auto Run=MakeShared<FRun>();
	if (!FParse::Value(FCommandLine::Get(),TEXT("CosmPerfScenario="),Run->Id))
	{
		AddInfo(TEXT("Select a PERF-012..021 scenario via RunPerformanceTests.ps1."));
		return true;
	}
	Run->Case=FCString::Atoi(*Run->Id.Mid(5,3));
	if (Run->Case<12 || Run->Case>21 || GUsingNullRHI)
	{
		AddError(TEXT("Special workloads require PERF-012..021 and real RHI.")); return false;
	}
	FParse::Value(FCommandLine::Get(),TEXT("CosmPerfMeasureSeconds="),Run->Seconds);
	FParse::Value(FCommandLine::Get(),TEXT("CosmPerfWarmupSeconds="),Run->Warmup);
	Run->Seconds=FMath::Clamp(Run->Seconds,2.,3600.);
	Run->Warmup=FMath::Clamp(Run->Warmup,0.,120.);
	// RunPerformanceTests starts a new game process for each scenario.
	// Reloading its initial Entry world would build the planet meshes twice
	// before warmup. Keep the usual clean-world behavior for shared sessions.
	const bool bIsolated = FParse::Param(FCommandLine::Get(), TEXT("CosmIsolatedPerf"));
	auto* Scenario=new FGameplayScenario(*this, !bIsolated);
	Scenario->SetCleanup([Run]
	{
		if (!Run->Owner.IsEmpty() && CosmPerf::IsRunning() && CosmPerf::GetRunId()==Run->Owner)
		{
			CosmPerf::EndRun();
		}
	});
	Scenario->AddStep(TEXT("prepare special performance fixture"),[this,Run](ACosmPlayerController& PC)
	{
		UWorld& World=*PC.GetWorld();
		if (!GetHomeBody(*this,World,Run->Home)) { return true; }
		Run->Planet=UCosmPlanetSceneSubsystem::FindPlanet(&World,Run->Home.Handle);
		if (!Cast<AVessel>(PC.GetPawn())) { PC.CosmPossessVessel(); }
		Run->Vessel=Cast<AVessel>(PC.GetPawn());
		if (!Run->Planet.IsValid() || !Run->Vessel.IsValid()) { AddError(TEXT("Missing ship or planet")); return true; }
		const double Begin=FPlatformTime::Seconds();
		const int32 Case=Run->Case;
		if (Case<=16)
		{
			if (!FindSite(*Run)) { AddError(TEXT("No suitable test site")); return true; }
			if (Case==15 || Case==16)
			{
				auto* Craft=LargeRocket(&PC);
				if (!Craft) { AddError(TEXT("Missing demo rocket")); return true; }
				Run->Vessel->ApplyCraftDefinition(Craft);
				TestEqual(TEXT("Assembled stress vessel"),Run->Vessel->GetVesselDefinition()->Parts.Num(),500);
				Run->FloorM+=Case==16 ? 25000. : 0.;
			}
			Run->Vessel->CutThrottle();
			PlaceShip(*Run,0);
			if (Case==15) { Run->Vessel->SetLaunchPadContact(Run->Home.Handle,Run->FloorM+Run->Vessel->GetGroundContactReachM()); }
		}
		else
		{
			PC.CosmOrbitBody(HomeBodyName.ToString(),200.f);
			if (Case==17)
			{
				PC.CosmSignalSatelliteStress(10000);
				TestEqual(TEXT("Loaded swarm"), World.GetSubsystem<UCosmVesselSimulationSubsystem>()->Num(),10000);
			}
			if (Case==17 || Case==18 || Case==20)
			{
				InvokeAction(*this,PC,TEXT("ToggleOrbitMap"));
				if (!PC.IsMapMode()) { AddError(TEXT("Map did not open")); return true; }
				if (Case==17) { PC.GetMapPawn()->SetShowAllSwarmOrbits(true); }
				if (Case==18)
				{
					PC.CosmNode();
					PC.CosmNodeAdjust(0,45.f);
					PC.CosmAddNextNode();
					PC.CosmNodeAdjust(1,20.f);
					PC.CosmAddNextNode();
					Run->PeakStageCount=PC.GetManeuverStageCount();
					if (!TestEqual(TEXT("Three maneuver stages"),Run->PeakStageCount,3)) { return true; }
					PC.CycleManeuverStage(1);
					if (!PC.BeginManeuverTimeDrag(0)) { AddError(TEXT("Cannot drag the first stage")); return true; }
					Run->NodeTime=PC.GetManeuverTimeDragStartSec();
					Run->Amplitude=FMath::Min(60.,.5*(Run->NodeTime-PC.GetManeuverTimeDragMinSec()));
					PC.EndManeuverTimeDrag(true);
				}
			}
			if (Case==19)
			{
				auto* Vab=World.GetSubsystem<UCosmVabSubsystem>();
				if (!Vab || !Vab->EnterVab(&PC)) { AddError(TEXT("Cannot enter hangar")); return true; }
				UPartDefinition* Tank=NewObject<UPartDefinition>(Vab);
				Tank->PartId=TEXT("tank_s_long");
				Tank->Category=EPartCategory::FuelTank;
				Tank->Physics.SizeM=FVector(1.25,1.25,3.6);
				Tank->Visual.MeshScaleM=Tank->Physics.SizeM;
				Tank->bConfigMigrated=true;
				Vab->Parts.Reset(10000);
				for (int32 I=0; I<10000; ++I)
				{
					auto& Part=Vab->Parts.AddDefaulted_GetRef();
					Part.Part=Tank; Part.PartId=Tank->PartId;
					Part.Transform=FTransform(FQuat::Identity,FVector(0,0,I*360.),Tank->GetVisualScaleM());
					Part.Parent=I==9999 ? INDEX_NONE : I+1;
					Part.ParentAttach=ECosmVabAttach::Bottom;
				}
				Vab->RefreshCraft();
				TestEqual(TEXT("Connected preview"),Vab->GetConnectedPartCount(),10000);
			}
		}
		Run->SetupMs=(FPlatformTime::Seconds()-Begin)*1000.;
		Run->Start=FPlatformTime::Seconds();
		return true;
	});

	Scenario->AddStep(TEXT("warm up and acquire the performance recorder"),[this,Run](ACosmPlayerController& PC)
	{
		if (FPlatformTime::Seconds()-Run->Start<Run->Warmup) { return false; }
		FCosmPerfRunMetadata Meta;
		Meta.ScenarioId=Run->Id;
		Meta.Mode=ECosmPerfMode::Counters;
		Meta.MeasureSeconds=Run->Seconds;
		Meta.WarmupSeconds=Run->Warmup;
		Meta.Iterations=1;
		Meta.MapOrWorld=PC.GetWorld()->GetMapName();
		if (!TestTrue(TEXT("Recorder available"),CosmPerf::BeginRun(Meta))) { return true; }
		Run->Owner=CosmPerf::GetRunId();
		CosmPerf::RecordDuration(TEXT("cosm.special.setup_ms"),Run->SetupMs);
		Run->Start=Run->Last=FPlatformTime::Seconds();
		return true;
	},Run->Warmup+60.);
	Scenario->AddStep(TEXT("exercise and measure the requested workload"),[this,Run](ACosmPlayerController& PC)
	{
		if (!Run->Vessel.IsValid() || !Run->Planet.IsValid() || CosmPerf::GetRunId()!=Run->Owner)
		{
			AddError(TEXT("Fixture or recorder lost during measurement")); return true;
		}
		const double Now=FPlatformTime::Seconds(), T=Now-Run->Start;
		const double Fraction=FMath::Clamp(T/Run->Seconds,0.,1.);
		const int32 Case=Run->Case;
		auto* Map=PC.GetMapPawn();
		auto* Vab=PC.GetWorld()->GetSubsystem<UCosmVabSubsystem>();
		if ((Case==17 || Case==18 || Case==20) && (!Map || !PC.IsMapMode()))
		{
			AddError(TEXT("Lost the active map")); return true;
		}
		if (Case==13 || Case==14)
		{
			PlaceShip(*Run,Fraction);
			CosmPerf::SetGauge(TEXT("cosm.special.height_above_ground_m"), Case==13 ? 70. : 400000.*FMath::Pow(1.-Fraction,3.));
		}
		if (Case==15 && Run->Frames==0)
		{
			Run->Vessel->ReleaseLaunchClamp();
			PC.CosmLaunch();
			Run->bEntered=Run->Vessel->GetThrottle()>.9;
		}
		if (Case==16 && Fraction>=.3 && !Run->Steps)
		{
			const double StageStart=FPlatformTime::Seconds();
			PC.CosmStage();
			CosmPerf::RecordDuration(TEXT("cosm.special.stage_ms"),(FPlatformTime::Seconds()-StageStart)*1000.);
			++Run->Steps;
		}
		if (Case==17 || Case==20)
		{
			Map->RotateBy(float((Now-Run->Last)*12),0);
			if (Case==20)
			{
				const double Wave=FMath::Cos(2*UE_DOUBLE_PI*Fraction);
				const double Previous=FMath::Cos(2*UE_DOUBLE_PI*(Run->Last-Run->Start)/Run->Seconds);
				Map->ZoomBy(float((Wave-Previous)*15.));
				CosmPerf::SetGauge(TEXT("cosm.special.map_distance_cm"),Map->GetOrbitDistanceCm());
			}
			else
			{
				CosmPerf::SetGauge(TEXT("cosm.special.swarm_count"),PC.GetWorld()->GetSubsystem<UCosmVesselSimulationSubsystem>()->Num());
			}
		}
		if (Case==18)
		{
			const double Begin=FPlatformTime::Seconds();
			// Replay one edit per tick without synthesising OS mouse events.
			if (!PC.BeginManeuverTimeDrag(0)) { AddError(TEXT("Node no longer editable")); return true; }
			PC.UpdateManeuverTimeDrag(Run->NodeTime+Run->Amplitude*FMath::Sin(4*UE_DOUBLE_PI*Fraction));
			PC.EndManeuverTimeDrag(false);
			CosmPerf::RecordDuration(TEXT("cosm.special.node_edit_ms"),(FPlatformTime::Seconds()-Begin)*1000.);
			if (PC.GetManeuverStageCount()!=Run->PeakStageCount) { AddError(TEXT("A downstream node was dropped")); return true; }
		}
		if (Case==19 && T>=Run->Steps*.25)
		{
			const double Begin=FPlatformTime::Seconds();
			Vab->SetSelectedIndex((Run->Steps*997)%10000);
			CosmPerf::RecordDuration(TEXT("cosm.special.select_ms"),(FPlatformTime::Seconds()-Begin)*1000.);
			++Run->Steps;
		}
		if (Case==21 && T>=Run->Steps*.6 && (Run->Steps%4 || Fraction<.9))
		{
			const double Begin=FPlatformTime::Seconds();
			switch (Run->Steps%4)
			{
			case 0: InvokeAction(*this,PC,TEXT("ToggleOrbitMap")); TestTrue(TEXT("Entered map"),PC.IsMapMode()); break;
			case 1: InvokeAction(*this,PC,TEXT("ToggleOrbitMap")); TestFalse(TEXT("Left map"),PC.IsMapMode()); break;
			case 2:
				if (!TestTrue(TEXT("Entered hangar"), Vab->EnterVab(&PC))) { return true; }
				if (Run->PreviousCatalog.IsValid() && Run->PreviousCatalog.Pin()==Vab->CachedCatalogView)
				{
					++Run->ReusedCatalogs;
				}
				Run->PreviousCatalog=Vab->CachedCatalogView;
				CosmPerf::SetGauge(TEXT("cosm.special.catalog_reuse_count"),Run->ReusedCatalogs);
				break;
			case 3: Vab->ExitVab(false); TestTrue(TEXT("Original flight recovered"),PC.GetPawn()==Run->Vessel.Get()); break;
			}
			++Run->Steps;
			CosmPerf::RecordDuration(TEXT("cosm.special.transition_ms"),(FPlatformTime::Seconds()-Begin)*1000.);
			CosmPerf::SetGauge(TEXT("cosm.special.completed_cycles"),Run->Steps/4);
			if (Run->Steps%4==0)
			{
				Run->LastReturnMb=FPlatformMemory::GetStats().UsedPhysical/1048576.;
				if (Run->Steps==4) { Run->FirstReturnMb=Run->LastReturnMb; }
				CosmPerf::SetGauge(TEXT("cosm.special.return_memory_mib"),Run->LastReturnMb);
				CosmPerf::SetGauge(TEXT("cosm.special.return_growth_mib"),Run->LastReturnMb-Run->FirstReturnMb);
			}
		}
		Measure(*Run);
		++Run->Frames;
		Run->Last=Now;
		if (T<Run->Seconds || (Case==21 && Run->Steps%4!=0)) { return false; }
		// Gauges in the base recorder only keep min/max/last. Aggregate
		// submitted work explicitly; never mislabel the final frame as P95.
		auto P95 = [](TArray<int32>& History)
		{
			History.Sort();
			return History.IsEmpty() ? -1 : History[FMath::CeilToInt(History.Num()*.95)-1];
		};
		CosmPerf::SetGauge(TEXT("cosm.render.draw_p95"),P95(Run->DrawHistory));
		CosmPerf::SetGauge(TEXT("cosm.render.primitive_p95"),P95(Run->PrimitiveHistory));
		bool bExercised=Run->Frames>2;
		if (Case==20)
		{
			const bool Full=Run->Id.EndsWith(TEXT("-full"));
			bExercised &= Run->MaxShell>0 && (Full ? Run->MinShell==Run->MaxShell : Run->MinShell<Run->MaxShell);
		}
		if (Case==13) { bExercised &= Run->PeakPlants>0; }
		if (Case==15) { bExercised &= Run->bEntered && !Run->Vessel->IsLaunchClamped(); }
		if (Case==16) { bExercised &= Run->Vessel->GetCurrentStage()>0; }
		if (Case==19) { bExercised &= Vab->GetConnectedPartCount()==10000 && Run->Steps>1; }
		if (Case==21)
		{
			bExercised &= Run->Steps>=8 && PC.GetPawn()==Run->Vessel.Get() && Run->ReusedCatalogs>0;
		}
		CosmPerf::AddAssertion(TEXT("workload_completed"),bExercised,*Run->Id);
		CosmPerf::EndRun();
		const auto& Report=CosmPerf::GetLastReport();
		FString Error;
		if (!CosmPerf::Export(FString(),Error)) { AddError(Error); }
		TestTrue(TEXT("Workload completed"),bExercised);
		TestTrue(TEXT("Recorded real frames without overflow"),Report.FrameSamples.Num()>0 && Report.DroppedSamples==0);
		AddInfo(FString::Printf(TEXT("%s frames=%d setup=%.1fms steps=%d peak_plants=%d"),*Run->Id,Run->Frames,Run->SetupMs,Run->Steps,Run->PeakPlants));
		if (PC.IsMapMode()) { InvokeAction(*this,PC,TEXT("ToggleOrbitMap")); }
		if (Vab && Vab->IsInVab()) { Vab->ExitVab(false); }
		if (Case==17) { PC.CosmSignalSatelliteClear(); }
		if (Case==21)
		{
			Run->Last=FPlatformTime::Seconds();
			Vab->TrimIdleCatalog();
			TestFalse(TEXT("Trim releases the inactive preview scene"), Run->PreviousCatalog.IsValid());
		}
		return true;
	},Run->Seconds+90.);
	if (Run->Case==21)
	{
		// Let UE tick the real retirement queue after the last transition.
		// Exclude cleanup and GC from the measured window, and do not confuse
		// allocated process working set with the lifetime of the resources.
		Scenario->AddStep(TEXT("check idle geometry retirement"),[this,Run](ACosmPlayerController& PC)
		{
			auto* Planet=Run->Planet.Get();
			if (!Planet || !Planet->GetTerrainLOD()) { AddError(TEXT("Lost the terrain on return")); return true; }
			auto* Terrain=Planet->GetTerrainLOD();
			const double Elapsed=FPlatformTime::Seconds()-Run->Last;
			if (Elapsed<3 || (Terrain->GetBuiltChunkCount()>0 && Elapsed<15)) { return false; }
			AddInfo(FString::Printf(TEXT("After %.2f s idle: chunks=%d catalog=%d process=%.1f MiB"),
				Elapsed,Terrain->GetBuiltChunkCount(),int32(Run->PreviousCatalog.IsValid()),
				FPlatformMemory::GetStats().UsedPhysical/1048576.));
			TestTrue(TEXT("Orbit releases suppressed terrain"),Terrain->IsSuppressed() && !Terrain->GetBuiltChunkCount());
			TestTrue(TEXT("Return did not create a replacement vessel"),PC.GetPawn()==Run->Vessel.Get());
			return true;
		},30.);
	}
	AddCommand(Scenario);
	return true;
}
#endif
