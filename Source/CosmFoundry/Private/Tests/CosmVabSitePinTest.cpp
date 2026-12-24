#include "CosmGameplayScenario.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmFlightSurface.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetSceneSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmVabHangar.h"
#include "CosmVabSubsystem.h"

using namespace CosmGameplayTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmVabSitePinTest, "CosmFoundry.Flight.VabSitePinAndLaunch", GameplayFlags)

bool FCosmVabSitePinTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	auto* Scenario = new FGameplayScenario(*this);

	struct FPinState
	{
		TWeakObjectPtr<AVessel> Source;
		FVector PlanetWorld0 = FVector::ZeroVector;
		FQuat PlanetQ0 = FQuat::Identity;
		FVector HangarWorld0 = FVector::ZeroVector;
		FVector SiteFixedM = FVector::ZeroVector;
		FQuat HangarFixedRot = FQuat::Identity;
		FVector PadFixedM = FVector::ZeroVector;
		double SiteHeightM = 0.0;
		double LaunchStartedAtSec = 0.0;
		int32 WaitFrames = 0;
	};
	TSharedRef<FPinState> State = MakeShared<FPinState>();

	Scenario->AddStep(TEXT("enter the VAB and pin the site while time advances"), [this, State](ACosmPlayerController& PC)
	{
		UWorld& World = *PC.GetWorld();
		UCosmVabSubsystem* Vab = World.GetSubsystem<UCosmVabSubsystem>();
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		AVessel* Ship = Cast<AVessel>(PC.GetPawn());
		if (!TestTrue(TEXT("VAB, orbit, origin and time exist"),
			Vab && Orbit && Origin && Time && Ship))
		{
			return true;
		}
		if (!TestTrue(TEXT("VAB base hangar is available"), Vab->HasHangar() || Vab->PlaceSunlitEquatorBase()))
		{
			return true;
		}
		const FCosmBodyHandle Home = Vab->GetHomeBodyHandle();
		ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(&World, Home);
		if (!TestTrue(TEXT("home planet actor exists"), Planet && Planet->GetPlanetDefinition()))
		{
			return true;
		}
		if (!TestTrue(TEXT("Enter VAB"), Vab->EnterVab(&PC) && Vab->IsInVab() && Vab->GetHangar()))
		{
			return true;
		}
		ACosmVabHangar* Hangar = Vab->GetHangar();
		FCosmBodyInfo Info;
		if (!TestTrue(TEXT("home body info at VAB entry"),
			Orbit->GetBodyInfoAtTime(Home, Time->GetUniverseTime(), Info)))
		{
			return true;
		}
		State->Source = Ship;
		State->PlanetWorld0 = Planet->GetActorLocation();
		State->PlanetQ0 = Planet->GetActorQuat();
		State->HangarWorld0 = Hangar->GetActorLocation();
		const FVector SiteUniM = Origin->ToUniverseM(State->HangarWorld0);
		State->SiteFixedM = State->PlanetQ0.UnrotateVector(SiteUniM - Info.UniPosM);
		State->HangarFixedRot = (State->PlanetQ0.Inverse() * Hangar->GetActorQuat()).GetNormalized();
		// Hangar-local pad centre from ACosmVabHangar::GetLaunchPadWorld.
		State->PadFixedM = State->SiteFixedM
			+ State->HangarFixedRot.RotateVector(FVector(280.0, 0.0, 1.0));
		State->SiteHeightM = Planet->GetHeightAtDirMeters(State->SiteFixedM.GetSafeNormal());
		TestTrue(TEXT("Hangar is at local world zero"), State->HangarWorld0.Size() < 500.0);
		const double SiteHeightAtFocus = Planet->GetHeightAtDirMeters(
			Planet->GetActorQuat().UnrotateVector(
				State->HangarWorld0 - Planet->GetActorLocation()).GetSafeNormal());
		TestTrue(TEXT("PQS site focus matches the frozen planet direction"),
			FMath::Abs(SiteHeightAtFocus - State->SiteHeightM) < 1.0);

		// Simulate a long visit: half an hour of planet rotation while the VAB
		// stays open. The visual planet and PQS site must stay locked together.
		Time->SetUniverseTime(Time->GetUniverseTime() + 1800.0);
		State->WaitFrames = 2;
		return true;
	});

	Scenario->AddStep(TEXT("advance two frames with the long VAB session time"), [this, State](ACosmPlayerController& PC)
	{
		(void)PC;
		if (State->WaitFrames > 0)
		{
			--State->WaitFrames;
			return false;
		}
		return true;
	});

	Scenario->AddStep(TEXT("verify the frozen VAB site and launch on the true body-fixed pad"), [this, State](ACosmPlayerController& PC)
	{
		UWorld& World = *PC.GetWorld();
		UCosmVabSubsystem* Vab = World.GetSubsystem<UCosmVabSubsystem>();
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		AVessel* Ship = State->Source.Get();
		ACosmVabHangar* Hangar = Vab ? Vab->GetHangar() : nullptr;
		ACosmPlanetActor* Planet = Vab
			? UCosmPlanetSceneSubsystem::FindPlanet(&World, Vab->GetHomeBodyHandle()) : nullptr;
		if (!TestTrue(TEXT("VAB, hangar, planet and source survive"), Vab && Hangar && Planet && Orbit && Origin && Time && Ship))
		{
			return true;
		}
		const double NowSec = Time->GetUniverseTime();
		TestTrue(TEXT("Universe clock advanced by the simulated visit"), NowSec > 1500.0);
		TestTrue(TEXT("Planet visual rotation stays frozen in the VAB"),
			Planet->GetActorQuat().AngularDistance(State->PlanetQ0) < 1.0e-4);
		const double PlanetMoveCm = FVector::Dist(Planet->GetActorLocation(), State->PlanetWorld0);
		AddInfo(FString::Printf(TEXT("VabPin planetMoveCm=%.3f hangarMoveCm=%.3f"), PlanetMoveCm,
			FVector::Dist(Hangar->GetActorLocation(), State->HangarWorld0)));
		TestTrue(TEXT("Planet stays fixed under the pinned VAB origin"), PlanetMoveCm < 2.0);
		TestTrue(TEXT("Hangar actor stays at the local world origin"),
			Hangar->GetActorLocation().Size() < 500.0);

		const FVector SiteFixedDir = State->PlanetQ0
			.UnrotateVector(Hangar->GetActorLocation() - Planet->GetActorLocation()).GetSafeNormal();
		const double SiteHeightNow = Planet->GetHeightAtDirMeters(SiteFixedDir);
		AddInfo(FString::Printf(TEXT("VabPin siteHeight=%.2f now=%.2f"), State->SiteHeightM, SiteHeightNow));
		TestTrue(TEXT("PQS terrain under the frozen site does not slide or float"),
			FMath::Abs(SiteHeightNow - State->SiteHeightM) < 1.0);

		Vab->StartLaunch();
		if (!TestTrue(TEXT("Launch exits the VAB"), !Vab->IsInVab()))
		{
			return true;
		}
		AVessel* Launched = Cast<AVessel>(PC.GetPawn());
		if (!TestTrue(TEXT("A fresh vessel is possessed after launch"), Launched && Launched != Ship))
		{
			return true;
		}
		const UPlanetDefinition* Def = Planet->GetPlanetDefinition();
		const FQuat BodyNow = ACosmPlanetActor::RotationAt(*Def, Time->GetUniverseTime());
		TestTrue(TEXT("Planet visual spin is restored after leaving the VAB"),
			Planet->GetActorQuat().AngularDistance(BodyNow) < 1.0e-2);
		const FVector ExpectedRelM = BodyNow.RotateVector(State->PadFixedM);
		const FVector ActualRelM = Launched->GetManualRelPosM();
		AddInfo(FString::Printf(TEXT("VabPin launchPosErrM=%.3f"), FVector::Dist(ExpectedRelM, ActualRelM)));
		TestTrue(TEXT("Launched vessel is on the body-fixed pad at the current epoch"),
			FVector::Dist(ExpectedRelM, ActualRelM) < 15.0);
		FCosmSurfaceSample Contact;
		if (TestTrue(TEXT("Launch pad surface sample"),
			CosmFlightSurface::SampleContact(*Planet, Vab->GetHomeBodyHandle(),
				Launched->GetStateUniverseTimeSec(), ActualRelM, Contact)))
		{
			const double SurfaceRadiusM = Contact.DatumRadiusM + Contact.GetSurfaceHeightM();
			const double GapM = ActualRelM.Size() - SurfaceRadiusM;
			AddInfo(FString::Printf(TEXT("VabPin launchGapM=%.3f groundM=%.1f siteM=%.1f"),
				GapM, Contact.GetSurfaceHeightM(), State->SiteHeightM));
			TestTrue(TEXT("Launched vessel stands on the pad instead of spawning underground"),
				FMath::Abs(GapM) < 10.0);
			TestTrue(TEXT("Launched vessel is at the base terrain height"),
				FMath::Abs(Contact.GetSurfaceHeightM() - State->SiteHeightM) < 12.0);
		}
		TestTrue(TEXT("Launched vessel starts grounded and landed"), Launched->HasGroundContact());
		return true;
	});

	AddCommand(Scenario);
	return true;
}

// Entering the VAB from a far-away flight (high orbit on the far side of the
// planet) used to fall back to the vessel's own position/attitude for the
// hangar: the pad then sat thousands of metres under the real terrain, PQS
// drifted around the wrong site, and a launch spawned underground where the
// craft seemed glued in place. Entering from far away must anchor the base at
// the selected body-fixed site and launch on the ground there.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmVabFarEntryTest, "CosmFoundry.Flight.VabFarEntryAndLaunch", GameplayFlags)

bool FCosmVabFarEntryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	auto* Scenario = new FGameplayScenario(*this);

	struct FFarState
	{
		TWeakObjectPtr<AVessel> Source;
		FCosmBodyHandle Home;
		FVector SiteBodyDir = FVector::UpVector;
		FVector PlanetWorld0 = FVector::ZeroVector;
		FQuat PlanetQ0 = FQuat::Identity;
		FVector HangarWorld0 = FVector::ZeroVector;
		FVector SiteFixedM = FVector::ZeroVector;
		FQuat HangarFixedRot = FQuat::Identity;
		double SiteHeightM = 0.0;
		double EntryEpochSec = 0.0;
		int32 WaitFrames = 0;
	};
	const TSharedRef<FFarState> State = MakeShared<FFarState>();

	Scenario->AddStep(TEXT("placing the source vessel in a far-side orbit"), [this, State](ACosmPlayerController& PC)
	{
		UWorld& World = *PC.GetWorld();
		UCosmVabSubsystem* Vab = World.GetSubsystem<UCosmVabSubsystem>();
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		AVessel* Ship = Cast<AVessel>(PC.GetPawn());
		if (!TestTrue(TEXT("VAB, orbit, origin, time and source ship exist"),
			Vab && Orbit && Origin && Time && Ship))
		{
			return true;
		}
		if (!TestTrue(TEXT("VAB base hangar is available"), Vab->HasHangar() || Vab->PlaceSunlitEquatorBase()))
		{
			return true;
		}
		const FCosmBodyHandle Home = Vab->GetHomeBodyHandle();
		ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(&World, Home);
		FVector SiteDir = FVector::ZeroVector;
		if (!TestTrue(TEXT("home planet and selected site exist"),
			Planet && Planet->GetPlanetDefinition() && Vab->GetSelectedSiteLocalDir(SiteDir)
			&& !SiteDir.IsNearlyZero()))
		{
			return true;
		}
		State->Home = Home;
		State->SiteBodyDir = SiteDir.GetSafeNormal();
		State->EntryEpochSec = Time->GetUniverseTime();
		FCosmBodyInfo Info;
		if (!TestTrue(TEXT("home body info at entry"), Orbit->GetBodyInfoAtTime(Home, State->EntryEpochSec, Info)))
		{
			return true;
		}
		// Far side of the planet, a thousand kilometres up, on a circular rail
		// orbit with the floating origin anchored on the ship.
		const double FarRadiusM = Info.SurfaceRadiusM + 1000000.0;
		const FVector FarDir = -State->SiteBodyDir;
		const FVector FarRelM = FarDir * FarRadiusM;
		const FVector OrbitTangent = FVector::CrossProduct(FarDir, FVector::RightVector).GetSafeNormal();
		const double OrbitSpeedMps = FMath::Sqrt(Info.GM / FarRadiusM);
		const bool bOnRails = Ship->ForceRailsState(
			Info.UniPosM + FarRelM, Info.UniVelMps + OrbitTangent * OrbitSpeedMps);
		TestTrue(TEXT("Source vessel is placed in a far-side orbit"), bOnRails);
		Origin->SetFocusActor(Ship);
		TestTrue(TEXT("Origin rebases to the far-side ship"),
			Origin->RebaseWorldToUniverseOrigin(Ship->GetUniversePosMeters()));
		State->Source = Ship;
		return true;
	});

	Scenario->AddStep(TEXT("entering the VAB while far from the base"), [this, State](ACosmPlayerController& PC)
	{
		UWorld& World = *PC.GetWorld();
		UCosmVabSubsystem* Vab = World.GetSubsystem<UCosmVabSubsystem>();
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(&World, State->Home);
		if (!TestTrue(TEXT("VAB, orbit, origin, time, planet and source survive"),
			Vab && Orbit && Origin && Time && Planet && State->Source.IsValid()))
		{
			return true;
		}
		State->EntryEpochSec = Time->GetUniverseTime();
		if (!TestTrue(TEXT("Enter VAB from the far side"), Vab->EnterVab(&PC) && Vab->IsInVab() && Vab->GetHangar()))
		{
			return true;
		}
		ACosmVabHangar* Hangar = Vab->GetHangar();
		State->PlanetWorld0 = Planet->GetActorLocation();
		State->PlanetQ0 = Planet->GetActorQuat();
		State->HangarWorld0 = Hangar->GetActorLocation();
		FCosmBodyInfo EntryInfo;
		if (Orbit->GetBodyInfoAtTime(State->Home, State->EntryEpochSec, EntryInfo))
		{
			const FVector SiteUniM = Origin->ToUniverseM(State->HangarWorld0);
			State->SiteFixedM = State->PlanetQ0.UnrotateVector(SiteUniM - EntryInfo.UniPosM);
			State->HangarFixedRot = (State->PlanetQ0.Inverse() * Hangar->GetActorQuat()).GetNormalized();
		}
		// The hangar must stand upright at the selected site, not inherit the
		// orbiting vessel's attitude.
		const FVector ExpectedUp = State->PlanetQ0.RotateVector(State->SiteBodyDir).GetSafeNormal();
		const double UpDot = FVector::DotProduct(Hangar->GetActorUpVector(), ExpectedUp);
		TestTrue(TEXT("Hangar is placed upright at the selected site"), UpDot > 0.999);
		TestTrue(TEXT("Hangar sits at the rebased world origin"), State->HangarWorld0.Size() < 2000.0);
		State->SiteHeightM = Planet->GetHeightAtDirMeters(State->SiteBodyDir);
		TestTrue(TEXT("Site ground height is finite"), FMath::IsFinite(State->SiteHeightM) && FMath::Abs(State->SiteHeightM) < 30000.0);
		AddInfo(FString::Printf(TEXT("VabFar: entry upDot=%.5f hangarWorld=%.1f siteHeight=%.1f siteFixedM=%.1f"),
			UpDot, State->HangarWorld0.Size(), State->SiteHeightM, State->SiteFixedM.Size()));
		// Simulate a long build session (14 minutes like the reported run).
		Time->SetUniverseTime(State->EntryEpochSec + 840.0);
		State->WaitFrames = 2;
		return true;
	});

	Scenario->AddStep(TEXT("advancing frames during the long VAB session"), [State](ACosmPlayerController& PC)
	{
		(void)PC;
		if (State->WaitFrames > 0)
		{
			--State->WaitFrames;
			return false;
		}
		return true;
	});

	Scenario->AddStep(TEXT("checking the pinned site and launching onto the true ground"), [this, State](ACosmPlayerController& PC)
	{
		UWorld& World = *PC.GetWorld();
		UCosmVabSubsystem* Vab = World.GetSubsystem<UCosmVabSubsystem>();
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		ACosmVabHangar* Hangar = Vab ? Vab->GetHangar() : nullptr;
		ACosmPlanetActor* Planet = Vab
			? UCosmPlanetSceneSubsystem::FindPlanet(&World, Vab->GetHomeBodyHandle()) : nullptr;
		if (!TestTrue(TEXT("VAB, hangar, planet and time survive"), Vab && Hangar && Planet && Orbit && Origin && Time))
		{
			return true;
		}
		const double NowSec = Time->GetUniverseTime();
		const double PlanetMoveCm = FVector::Dist(Planet->GetActorLocation(), State->PlanetWorld0);
		TestTrue(TEXT("Clock advanced through the VAB build session"), NowSec > State->EntryEpochSec + 800.0);
		TestTrue(TEXT("Planet visual rotation stays frozen in the VAB"),
			Planet->GetActorQuat().AngularDistance(State->PlanetQ0) < 1.0e-4);
		TestTrue(TEXT("Planet stays fixed under the pinned VAB origin"), PlanetMoveCm < 2.0);
		TestTrue(TEXT("Hangar stays at the local world origin"),
			Hangar->GetActorLocation().Size() < 2000.0);
		// Height field under the hangar must not drift during the long session.
		const FVector HangarUniM = Origin->ToUniverseM(Hangar->GetActorLocation());
		FCosmBodyInfo Info;
		if (!TestTrue(TEXT("body info after VAB wait"), Orbit->GetBodyInfoAtTime(State->Home, NowSec, Info)))
		{
			return true;
		}
		const FVector SiteDirNow = State->PlanetQ0.UnrotateVector(HangarUniM - Info.UniPosM).GetSafeNormal();
		const double SiteHeightNow = Planet->GetHeightAtDirMeters(SiteDirNow);
		TestTrue(TEXT("Site direction matches the selected body-fixed site"),
			FVector::DotProduct(SiteDirNow, State->SiteBodyDir) > 0.999);
		TestTrue(TEXT("PQS height under the VAB site stays constant"),
			FMath::Abs(SiteHeightNow - State->SiteHeightM) < 1.0);
		AddInfo(FString::Printf(TEXT("VabFar: afterWait planetMoveCm=%.2f siteHeight=%.1f (entry %.1f) dirDot=%.5f"),
			PlanetMoveCm, SiteHeightNow, State->SiteHeightM, FVector::DotProduct(SiteDirNow, State->SiteBodyDir)));

		Vab->StartLaunch();
		if (!TestTrue(TEXT("Launch exits the VAB"), !Vab->IsInVab()))
		{
			return true;
		}
		AVessel* Launched = Cast<AVessel>(PC.GetPawn());
		if (!TestTrue(TEXT("A fresh vessel is possessed after launch"), Launched && Launched != State->Source.Get()))
		{
			return true;
		}
		const FVector RelM = Launched->GetManualRelPosM();
		const UPlanetDefinition* Def = Planet->GetPlanetDefinition();
		const FQuat BodyNow = ACosmPlanetActor::RotationAt(*Def, Time->GetUniverseTime());
		const FVector ExpectedPadRelM = BodyNow.RotateVector(
			State->SiteFixedM + State->HangarFixedRot.RotateVector(FVector(280.0, 0.0, 1.0)));
		const double PadErrorM = FVector::Dist(ExpectedPadRelM, RelM);
		FCosmSurfaceSample Contact;
		double GroundHeightM = 0.0;
		double GapM = -1.0e9;
		if (TestTrue(TEXT("Launch site surface sample"),
			CosmFlightSurface::SampleContact(*Planet, State->Home, Time->GetUniverseTime(), RelM, Contact)))
		{
			GroundHeightM = Contact.GetSurfaceHeightM();
			GapM = RelM.Size() - (Contact.DatumRadiusM + GroundHeightM);
		}
		AddInfo(FString::Printf(TEXT("VabFar: launched padErrorM=%.2f gap=%.2f m ground=%.1f (site %.1f)"),
			PadErrorM, GapM, GroundHeightM, State->SiteHeightM));
		TestTrue(TEXT("Launched vessel sits on the true body-fixed pad at the advanced epoch"), PadErrorM < 20.0);
		TestTrue(TEXT("Launched vessel is on the surface at the true site (not thousands of metres underground)"),
			FMath::Abs(GapM) < 15.0);
		TestTrue(TEXT("Launched vessel height matches the pinned site terrain"),
			FMath::Abs(GroundHeightM - State->SiteHeightM) < 15.0);
		TestTrue(TEXT("Launched vessel starts grounded"), Launched->HasGroundContact());
		TestTrue(TEXT("Launched vessel is not damaged"), !Launched->HasImpactDamage());
		return true;
	});

	AddCommand(Scenario);
	return true;
}

#endif
