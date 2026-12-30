#include "CosmPlanetScreenLod.h"
#include "CosmPlantGrid.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmPlanetScreenTest, "CosmFoundry.Planetary.ScreenLod",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCosmPlanetScreenTest::RunTest(const FString&)
{
	using namespace CosmPlanetScreenLod;
	TestEqual(TEXT("An extreme zoom out crosses all levels"),Choose(3.,0),4);
	TestEqual(TEXT("Extreme zoom in restores original"),Choose(1400.,4),0);
	TestEqual(TEXT("Downshift is held around the boundary"),Choose(300.,1),1);
	TestEqual(TEXT("Upshift is held around the boundary"),Choose(345.,2),2);
	TestEqual(TEXT("Invalid views retain finest tier"),Choose(DiameterPx(20,19,70,1280),3),0);
	TestTrue(TEXT("Map-scale invariance"),FMath::IsNearlyEqual(DiameterPx(12,100,70,1280),DiameterPx(1200,10000,70,1280)));
	const FVector BodyM(2000123.75, -1754916.5, 2048.);
	const FVector Wrapped = WrapDetailMeters(BodyM);
	TestTrue(TEXT("Detail UVs stay finite in half precision"), Wrapped.GetAbsMax() <= 2048.);
	TestTrue(TEXT("World-sized coordinates preserve material phase across tiers"),
		Wrapped.Equals(WrapDetailMeters(BodyM + FVector(4096., -8192., 4096.)), 1e-6));
	// Compare the column solver against the original exhaustive lattice including poles and seams.
	using namespace CosmPlantGrid;
	for (const FVector& D : {FVector(0,0,1),FVector(1,-1,-1),FVector(-1,.5,.1),FVector(.13,-1,.9)})
	{
		const double Radius = 2000000.;
		const FVector Center = D.GetSafeNormal()*Radius;
		TSet<FIntVector> Found;
		int32 Visits=0;
		Visit(Center,Radius,[&](FIntVector Id,FVector) { ++Visits; Found.Add(Id); });
		TestEqual(TEXT("No duplicate cells"),Visits,Found.Num());
		const FIntVector Mid=CenterCell(Center);
		int32 Expected=0;
		for (int32 X=-10; X<=10; ++X)
		for (int32 Y=-10; Y<=10; ++Y)
		for (int32 Z=-10; Z<=10; ++Z)
		{
			const FIntVector Id=Mid+FIntVector(X,Y,Z);
			const FVector A=FVector(Id)*9.;
			if (FMath::Abs(A.Size()-Radius)<=4.5 && (A-Center).SizeSquared()<=110*110)
			{
				++Expected;
				if (!Found.Contains(Id)) { AddError(TEXT("Missing vegetation seed cell")); return false; }
			}
		}
		TestEqual(TEXT("Equivalent to exhaustive scatter"),Found.Num(),Expected);
	}
	// Coarser distance tiers: unique cells, bounded footprints, deterministic
	// ordering and anchors strictly inside the requested range.
	struct FTierSpec { const TCHAR* Name; double Pitch, RangeMin, RangeMax; };
	for (const FTierSpec& Spec : {
		FTierSpec{TEXT("mid"), 36.0, 80.0, 520.0},
		FTierSpec{TEXT("far"), 128.0, 350.0, 1900.0},
		FTierSpec{TEXT("horizon"), 256.0, 1600.0, 6000.0}})
	{
		for (const FVector& D : {FVector(0,0,1),FVector(1,-1,-1),FVector(-1,.5,.1)})
		{
			const double Radius = 2000000.;
			const FVector Center = D.GetSafeNormal()*Radius;
			TArray<FIntVector> First, Second;
			double MaxDist = 0.0, MaxShellError = 0.0;
			auto Collect = [&](TArray<FIntVector>& Out)
			{
				VisitLattice(Center,Radius,Spec.Pitch,Spec.RangeMax,[&](FIntVector Id,FVector Anchor)
				{
					Out.Add(Id);
					MaxDist = FMath::Max(MaxDist,(Anchor-Center).Size());
					MaxShellError = FMath::Max(MaxShellError,FMath::Abs(Anchor.Size()-Radius));
				});
			};
			Collect(First);
			Collect(Second);
			TSet<FIntVector> Unique(First);
			TestTrue(FString::Printf(TEXT("%s tier has cells"),Spec.Name),First.Num()>0);
			TestEqual(FString::Printf(TEXT("%s tier has no duplicates"),Spec.Name),Unique.Num(),First.Num());
			TestTrue(FString::Printf(TEXT("%s tier stays bounded"),Spec.Name),First.Num()<2200);
			TestTrue(FString::Printf(TEXT("%s tier anchors within range"),Spec.Name),MaxDist<=Spec.RangeMax+1e-6);
			TestTrue(FString::Printf(TEXT("%s tier anchors on shell"),Spec.Name),MaxShellError<=Spec.Pitch*0.5+1e-6);
			TestTrue(FString::Printf(TEXT("%s tier is deterministic"),Spec.Name),First==Second);
		}
	}
	return true;
}
#endif
