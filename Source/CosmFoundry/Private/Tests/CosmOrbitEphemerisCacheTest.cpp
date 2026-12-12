// Ephemeris cache correctness regression (handoff 2026-12-13, S0a).
//
// The cache used to pack the body id into the high 32 bits of an exact-time
// uint64 key with XOR, so (body 2, 2097152 s) and (body 7, 2097162 s) shared
// the key 0x4140000200000000. A hit then returned the other body's sample.
//
// This test picks two registered bodies, derives two instants whose old packed
// keys collide, and queries them in both orders inside one cache lifetime. It
// checks the body identity, the sample epoch and the position/velocity against
// an uncached reference, so a wrong-body hit fails on identity even when the
// two positions happen to be equal.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "CosmOrbitSubsystem.h"
#include "CosmTypes.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"

namespace
{
	constexpr EAutomationTestFlags EphemerisCacheTestFlags =
		EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;

	UWorld* FindEphemerisGameWorld()
	{
		if (!GEngine)
		{
			return nullptr;
		}
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			if (Context.WorldType == EWorldType::Game
				&& Context.World() && Context.World()->HasBegunPlay())
			{
				return Context.World();
			}
		}
		return nullptr;
	}

	/**
	 * Build two sample instants whose legacy packed keys (body << 32) ^ time
	 * collide for the given handles. Returns false when the pair cannot collide
	 * (same handle, non-finite derived instant).
	 */
	bool MakeLegacyCollidingInstants(
		const FCosmBodyHandle& A, const FCosmBodyHandle& B,
		double BaseTimeSec, double& OutTimeA, double& OutTimeB)
	{
		const uint32 BodyXor = static_cast<uint32>(A.Handle) ^ static_cast<uint32>(B.Handle);
		if (BodyXor == 0)
		{
			return false;
		}

		uint64 BaseBits = 0;
		FMemory::Memcpy(&BaseBits, &BaseTimeSec, sizeof(BaseBits));
		const uint64 OtherBits = BaseBits ^ (static_cast<uint64>(BodyXor) << 32);
		double OtherTimeSec = 0.0;
		FMemory::Memcpy(&OtherTimeSec, &OtherBits, sizeof(OtherTimeSec));

		if (!FMath::IsFinite(OtherTimeSec) || OtherTimeSec == BaseTimeSec)
		{
			return false;
		}
		OutTimeA = BaseTimeSec;
		OutTimeB = OtherTimeSec;
		return true;
	}

	void DescribeSample(
		const FString& Label, const FCosmBodyInfo& Info, FAutomationTestBase& Test)
	{
		Test.AddInfo(FString::Printf(
			TEXT("%s: body %d (%s) epoch %.6f pos %s vel %s"),
			*Label, Info.Handle.Handle, *Info.Name.ToString(), Info.UniverseTimeSec,
			*Info.UniPosM.ToString(), *Info.UniVelMps.ToString()));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmOrbitEphemerisCacheTest,
	"CosmFoundry.Orbital.EphemerisCacheKey",
	EphemerisCacheTestFlags)

bool FCosmOrbitEphemerisCacheTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	UWorld* World = FindEphemerisGameWorld();
	if (!World)
	{
		AddError(TEXT("EphemerisCacheKey requires a running game world; run this test with -Game"));
		return false;
	}
	UCosmOrbitSubsystem* Orbit = World->GetSubsystem<UCosmOrbitSubsystem>();
	if (!Orbit)
	{
		AddError(TEXT("EphemerisCacheKey found no UCosmOrbitSubsystem on the game world"));
		return false;
	}

	TArray<FCosmBodyInfo> Bodies;
	Orbit->GetAllBodies(Bodies);
	if (Bodies.Num() < 2)
	{
		AddError(FString::Printf(
			TEXT("EphemerisCacheKey needs at least two registered bodies, found %d"), Bodies.Num()));
		return false;
	}

	const FCosmBodyHandle HandleA = Bodies[0].Handle;
	const FCosmBodyHandle HandleB = Bodies[1].Handle;
	double TimeA = 0.0;
	double TimeB = 0.0;
	if (!MakeLegacyCollidingInstants(HandleA, HandleB, 2097152.0, TimeA, TimeB))
	{
		AddError(TEXT("Could not derive two instants that collide under the legacy key"));
		return false;
	}

	IConsoleVariable* CacheCVar =
		IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.SolarEphemerisCache"));
	if (!CacheCVar)
	{
		AddError(TEXT("cosm.SolarEphemerisCache is not registered"));
		return false;
	}

	// Uncached reference: what each body must report at its own instant.
	FCosmBodyInfo ExpectedA;
	FCosmBodyInfo ExpectedB;
	CacheCVar->Set(0, ECVF_SetByGameSetting);
	const bool bReferenceA = Orbit->GetBodyInfoAtTime(HandleA, TimeA, ExpectedA);
	const bool bReferenceB = Orbit->GetBodyInfoAtTime(HandleB, TimeB, ExpectedB);
	CacheCVar->Set(1, ECVF_SetByGameSetting);
	if (!TestTrue(TEXT("Uncached reference resolves body A"), bReferenceA)
		|| !TestTrue(TEXT("Uncached reference resolves body B"), bReferenceB))
	{
		return false;
	}
	if (!TestTrue(TEXT("Reference instants map to two different bodies"),
		ExpectedA.Handle.Handle != ExpectedB.Handle.Handle))
	{
		return false;
	}
	DescribeSample(TEXT("Reference A"), ExpectedA, *this);
	DescribeSample(TEXT("Reference B"), ExpectedB, *this);

	struct FQueryRun
	{
		bool bOkA = false;
		bool bOkB = false;
		bool bOkRepeat = true;
		FCosmBodyInfo GotA;
		FCosmBodyInfo GotB;
		int64 Hits = 0;
	};

	auto RunPair = [&](bool bQueryBFirst, bool bRepeatFirst) -> FQueryRun
	{
		FQueryRun Run;
		Orbit->ResetEphemerisQueryCounters();
		Orbit->BeginEphemerisCache();
		const FCosmBodyHandle FirstHandle = bQueryBFirst ? HandleB : HandleA;
		const double FirstTime = bQueryBFirst ? TimeB : TimeA;
		if (bQueryBFirst)
		{
			Run.bOkB = Orbit->GetBodyInfoAtTime(HandleB, TimeB, Run.GotB);
			Run.bOkA = Orbit->GetBodyInfoAtTime(HandleA, TimeA, Run.GotA);
		}
		else
		{
			Run.bOkA = Orbit->GetBodyInfoAtTime(HandleA, TimeA, Run.GotA);
			Run.bOkB = Orbit->GetBodyInfoAtTime(HandleB, TimeB, Run.GotB);
		}
		if (bRepeatFirst)
		{
			// Same sample again: this one must be served from the cache.
			FCosmBodyInfo Repeated;
			Run.bOkRepeat = Orbit->GetBodyInfoAtTime(FirstHandle, FirstTime, Repeated);
		}
		Run.Hits = Orbit->GetEphemerisCacheHitCount();
		Orbit->EndEphemerisCache();
		return Run;
	};

	auto CheckRun = [&](const TCHAR* Label, const FQueryRun& Run, bool bExpectHits)
	{
		TestTrue(FString::Printf(TEXT("%s: both samples resolve"), Label),
			Run.bOkA && Run.bOkB && Run.bOkRepeat);
		TestEqual(FString::Printf(TEXT("%s: sample A keeps its body"), Label),
			Run.GotA.Handle.Handle, ExpectedA.Handle.Handle);
		TestEqual(FString::Printf(TEXT("%s: sample B keeps its body"), Label),
			Run.GotB.Handle.Handle, ExpectedB.Handle.Handle);
		TestEqual(FString::Printf(TEXT("%s: sample A keeps its epoch"), Label),
			Run.GotA.UniverseTimeSec, TimeA);
		TestEqual(FString::Printf(TEXT("%s: sample B keeps its epoch"), Label),
			Run.GotB.UniverseTimeSec, TimeB);
		TestTrue(FString::Printf(TEXT("%s: sample A keeps its position"), Label),
			FVector::Dist(Run.GotA.UniPosM, ExpectedA.UniPosM) < 1.0e-6);
		TestTrue(FString::Printf(TEXT("%s: sample B keeps its position"), Label),
			FVector::Dist(Run.GotB.UniPosM, ExpectedB.UniPosM) < 1.0e-6);
		TestTrue(FString::Printf(TEXT("%s: sample A keeps its velocity"), Label),
			FVector::Dist(Run.GotA.UniVelMps, ExpectedA.UniVelMps) < 1.0e-6);
		TestTrue(FString::Printf(TEXT("%s: sample B keeps its velocity"), Label),
			FVector::Dist(Run.GotB.UniVelMps, ExpectedB.UniVelMps) < 1.0e-6);
		if (bExpectHits)
		{
			TestTrue(FString::Printf(TEXT("%s: the repeated sample is served from the cache"), Label),
				Run.Hits >= 1);
		}
		else
		{
			TestEqual(FString::Printf(TEXT("%s: two distinct samples are two cache misses"), Label),
				Run.Hits, static_cast<int64>(0));
		}
		DescribeSample(FString::Printf(TEXT("%s A"), Label), Run.GotA, *this);
		DescribeSample(FString::Printf(TEXT("%s B"), Label), Run.GotB, *this);
	};

	// Same cache lifetime, both query orders, plus a cache-hit repeat.
	CheckRun(TEXT("A then B"), RunPair(false, false), false);
	CheckRun(TEXT("B then A"), RunPair(true, false), false);
	CheckRun(TEXT("A then B with A repeat"), RunPair(false, true), true);
	CheckRun(TEXT("B then A with B repeat"), RunPair(true, true), true);

	CacheCVar->Set(1, ECVF_SetByGameSetting);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS