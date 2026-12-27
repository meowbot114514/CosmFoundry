#if WITH_DEV_AUTOMATION_TESTS

#include "CosmAeroLab.h"
#include "CosmFlightAeroRecorder.h"
#include "CosmGameplayScenario.h"
#include "CosmOrbitalTypes.h"
#include "CosmPlayerController.h"
#include "CosmVesselAero.h"
#include "CosmVesselTypes.h"
#include "Engine/Engine.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

// Standalone Aero Lab window data path: bodies come straight from Config/CosmSystem.json
// and the stock Foundry Launch Vehicle is assembled from the catalog without a VAB.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAeroLabStandaloneWindowTest, "CosmFoundry.AeroLab.StandaloneWindow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmAeroLabStandaloneWindowTest::RunTest(const FString&)
{
	using namespace CosmAeroLab;
	const FString Path = FPaths::ProjectConfigDir() / TEXT("CosmSystem.json");
	FString HomeName;
	const TArray<FCosmBodyInfo> Bodies = LoadStandaloneBodies(GetTransientPackage(), Path, &HomeName);
	if (!TestTrue(TEXT("Standalone bodies load from CosmSystem.json"), Bodies.Num() >= 5 && HomeName == TEXT("Foundry-1")))
	{
		return false;
	}
	const FCosmBodyInfo* Home = Bodies.FindByPredicate([](const FCosmBodyInfo& B) { return B.Name == TEXT("Foundry-1"); });
	const FCosmBodyInfo* Ceria = Bodies.FindByPredicate([](const FCosmBodyInfo& B) { return B.Name == TEXT("Ceria"); });
	if (!TestTrue(TEXT("Foundry-1 and Ceria are available"), Home && Ceria))
	{
		return false;
	}
	// Foundry-1 uses the atmosphereTemperature override (15 C) and the Earth-like calibration.
	TestTrue(TEXT("Foundry-1 sea-level air is 288.15 K"), FMath::IsNearlyEqual(Home->SeaTemperatureK, 288.15, 1.0e-6));
	const FCosmAirSample Sea = Home->SampleAir(1200.0);
	TestTrue(TEXT("Foundry-1 sea-level density is 1.225 kg/m3"), FMath::IsNearlyEqual(Sea.DensityKgM3, 1.225, 2.0e-4));
	TestTrue(TEXT("Ceria keeps its authored cold atmosphere"), Ceria->AtmosphereTopM > 0.0 && Ceria->SeaTemperatureK < 260.0);

	UVesselDefinition* Craft = MakeStandaloneCraft(GetTransientPackage());
	if (!TestTrue(TEXT("Standalone stock craft is built from the catalog"), Craft && Craft->Parts.Num() > 10))
	{
		return false;
	}
	bool bPod = false, bInstrument = false;
	int32 WingCount = 0;
	for (const FCosmVesselPartInstance& Inst : Craft->Parts)
	{
		if (Inst.Part && Inst.Part->CrewCapacity > 0) { bPod = true; }
		if (Inst.Part && Inst.Part->PartId == FName(TEXT("antenna_omni"))) { bInstrument = true; }
		if (Inst.Part && Inst.Part->PartId == TEXT("fin_basic"))
		{
			++WingCount;
			const FVector Location = Inst.RelTransform.GetLocation();
			const FVector Radial(Location.X, Location.Y, 0.);
			TestTrue(TEXT("Default fin spans outward and seats on the 3.75 m tank"),
				Inst.RelTransform.GetUnitAxis(EAxis::Y).Equals(Radial.GetSafeNormal(), 1.e-6)
				&& FMath::IsNearlyEqual(Radial.Size() - Inst.Part->Physics.SizeM.Y * 50., 187.5, 1.e-4));
		}
		if (Inst.Part && Inst.Part->HasEngine())
		{
			TestTrue(TEXT("Bell points toward the pad"), Inst.RelTransform.GetUnitAxis(EAxis::Z).Equals(FVector::UpVector));
		}
	}
	TestEqual(TEXT("Four radial stock fins"), WingCount, 4);
	TestTrue(TEXT("Stock craft keeps the command pod and mounted instruments"), bPod && bInstrument);

	FTunnel Tunnel;
	FSettings Input;
	Input.AltitudeKm = 5.0;
	Input.Mach = 0.8;
	Input.Alpha = 6.0;
	Tunnel.Evaluate(*Craft, *Home, Input);
	TestTrue(TEXT("Stock craft evaluates in the standalone tunnel"),
		Tunnel.Result.DynamicPressurePa > 1000.0 && Tunnel.Result.Mach > 0.7 && Tunnel.Result.Mach < 0.9);
	TestTrue(TEXT("Atmosphere at 5 km follows the calibrated Foundry-1 profile"),
		Tunnel.Air.DensityKgM3 > 0.80 && Tunnel.Air.DensityKgM3 < 0.87
		&& Tunnel.Air.TemperatureK > 258.0 && Tunnel.Air.TemperatureK < 268.0);
	TestTrue(TEXT("Drag sweep and coefficient are produced"),
		Tunnel.Drag.Num() > 10 && FMath::IsFinite(Tunnel.Coeff.Cd) && Tunnel.Coeff.Cd > 0.0);

	UVesselDefinition* Reducer = MakeReducerStack();
	FTunnel Adapters;
	if (TestTrue(TEXT("Reducer stack still assembles"), Reducer != nullptr))
	{
		Adapters.Evaluate(*Reducer, *Home, Input);
		TestTrue(TEXT("Reducer stack evaluates eight parts"), Adapters.Parts.Num() == 8 && Adapters.Result.DragN > 0.0);
	}
	return true;
}

// Flight aero recorder: CSV contract plus the new aero result fields it publishes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAeroFlightRecorderTest, "CosmFoundry.AeroLab.FlightRecorder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmAeroFlightRecorderTest::RunTest(const FString&)
{
	const FString Header = UCosmFlightAeroRecorder::CsvHeader();
	TArray<FString> HeaderCols;
	Header.TrimEnd().ParseIntoArray(HeaderCols, TEXT(","), false);
	TestEqual(TEXT("Flight aero CSV has 35 columns"), HeaderCols.Num(), 35);
	TestTrue(TEXT("Header names time, density, drag and coefficients"),
		Header.Contains(TEXT("universe_s")) && Header.Contains(TEXT("air_density_kg_m3"))
		&& Header.Contains(TEXT("drag_n")) && Header.Contains(TEXT("cd")) && Header.Contains(TEXT("limited")));

	FCosmFlightAeroSample Sample;
	Sample.UniverseTimeSec = 123.5;
	Sample.Body = TEXT("Foundry-1");
	Sample.VesselName = TEXT("Foundry Launch Vehicle");
	Sample.VesselGuid = TEXT("11111111-2222-3333-4444-555555555555");
	Sample.Stage = 2;
	Sample.AltitudeM = 5123.0;
	Sample.DensityKgM3 = 0.8;
	Sample.PressurePa = 50000.0;
	Sample.TemperatureK = 262.0;
	Sample.SoundSpeedMps = 324.0;
	Sample.SpeedMps = 260.0;
	Sample.Mach = 0.8;
	Sample.DynamicPressurePa = 27040.0;
	Sample.AoaDeg = 6.0;
	Sample.SlipDeg = -1.25;
	Sample.MassKg = 150000.0;
	Sample.FuelKg = 100000.0;
	Sample.Throttle = 1.0;
	Sample.ThrustN = 2500000.0;
	Sample.DragN = 300000.0;
	Sample.LiftN = 40000.0;
	Sample.InducedDragN = 1200.0;
	Sample.LoadN = 2840000.0;
	Sample.TorqueNm = FVector(1.0, 2.0, 3.0);
	Sample.CenterOfPressureM = FVector(0.1, 0.2, 0.3);
	Sample.Cd = 0.42;
	Sample.Cl = 0.05;
	Sample.Cm = 0.01;
	Sample.RefAreaM2 = 12.5;
	Sample.RefDiameterM = 4.0;
	Sample.bLimited = true;
	const FString Row = UCosmFlightAeroRecorder::FormatCsvRow(Sample);
	TestTrue(TEXT("Row starts with time and ends with the limit flag"),
		Row.StartsWith(TEXT("123.500000000,\"Foundry-1\"")) && Row.EndsWith(TEXT(",1\n")));
	TArray<FString> RowCols;
	FString Trimmed = Row;
	Trimmed.TrimEnd().ParseIntoArray(RowCols, TEXT(","), false);
	TestEqual(TEXT("Formatted row has the same column count"), RowCols.Num(), HeaderCols.Num());
	TestEqual(TEXT("Mach column position"), RowCols[11], TEXT("0.8"));
	TestEqual(TEXT("Slip column position"), RowCols[14], TEXT("-1.250000"));
	TestEqual(TEXT("Cd column position"), RowCols[29], TEXT("0.42"));
	TestTrue(TEXT("Commas in names are CSV-quoted"),
		UCosmFlightAeroRecorder::FormatCsvRow([&]() { FCosmFlightAeroSample S = Sample; S.VesselName = TEXT("A,\"B\""); return S; }())
			.Contains(TEXT("\"A,\"\"B\"\"\"")));

	// Reference area/diameter matches Aero Lab: non-wing max diameter, else wing area.
	TArray<FCosmAeroPart> Parts;
	FCosmAeroPart& Body = Parts.AddDefaulted_GetRef();
	Body.DimsM = FVector(2.0, 2.0, 6.0);
	FCosmAeroPart& Wing = Parts.AddDefaulted_GetRef();
	Wing.DimsM = FVector(0.1, 2.0, 1.0);
	Wing.WingAreaM2 = 1.5;
	double Area = 0.0, Diameter = 0.0;
	UCosmFlightAeroRecorder::MeasureReference(Parts, Area, Diameter);
	TestTrue(TEXT("Reference area is pi/4 D^2 of the widest non-wing part"),
		FMath::IsNearlyEqual(Diameter, 2.0, 1.0e-9) && FMath::IsNearlyEqual(Area, UE_DOUBLE_PI, 1.0e-9));
	Wing.WingAreaM2 = 0.0;
	Body.DimsM = FVector(0.0, 0.0, 0.0);
	Wing.DimsM = FVector(0.0, 0.0, 0.0);
	Wing.WingAreaM2 = 2.0;
	UCosmFlightAeroRecorder::MeasureReference({Wing}, Area, Diameter);
	TestTrue(TEXT("Wing-only article uses planform area and equivalent diameter"),
		FMath::IsNearlyEqual(Area, 2.0, 1.0e-9) && FMath::IsNearlyEqual(Diameter, FMath::Sqrt(8.0 / UE_DOUBLE_PI), 1.0e-9));

	// Geometry sidecar contract used by the external Aero Monitor (2D/3D flow views).
	const FString PartsHeader = UCosmFlightAeroRecorder::PartsCsvHeader();
	TArray<FString> PartsHeaderCols;
	PartsHeader.TrimEnd().ParseIntoArray(PartsHeaderCols, TEXT(","), false);
	TestEqual(TEXT("Parts sidecar CSV has 19 columns"), PartsHeaderCols.Num(), 19);
	FCosmAeroPart Geo;
	Geo.DefinitionIndex = 3;
	Geo.Stage = 1;
	Geo.RelPosM = FVector(0.0, 0.0, 3.25);
	Geo.DimsM = FVector(1.9, 1.9, 4.5);
	Geo.Orientation = FQuat::Identity;
	Geo.WingAreaM2 = 0.0;
	Geo.TopDiameterM = 0.0;
	Geo.bRound = true;
	Geo.bCone = false;
	Geo.bHeatShield = false;
	Geo.ParachuteAreaM2 = 0.0;
	const FString GeoRow = UCosmFlightAeroRecorder::FormatPartRow(2, FVector(0.1, -0.2, 0.3), Geo, TEXT("tank, \"core\""));
	TestTrue(TEXT("Parts row carries vessel stage, COM and quoted part name"),
		GeoRow.StartsWith(TEXT("2,0.100000,-0.200000,0.300000,\"tank, \"\"core\"\"\",1,")));
	TestTrue(TEXT("Parts row carries dims, quaternion, areas and flags"),
		GeoRow.EndsWith(TEXT(",1.900000,1.900000,4.500000,0,0,0,1,0.000000,0.000000,1\n")));
	Geo.WingAreaM2 = 1.5;
	Geo.bRound = false;
	Geo.bHeatShield = true;
	Geo.ParachuteAreaM2 = 0.6;
	const FString WingRow = UCosmFlightAeroRecorder::FormatPartRow(0, FVector::ZeroVector, Geo, TEXT("wing_l"));
	TestTrue(TEXT("Wing, heat shield and parachute bits are encoded in flags"),
		WingRow.EndsWith(TEXT(",1.500000,0.000000,28\n")));

	// New solver fields: lateral slip angle, sound speed and limiter flag.
	FCosmAeroFlow Flow;
	Flow.DensityKgM3 = 1.0;
	Flow.SoundSpeedMps = 340.0;
	Flow.VelocityMps = FVector(30.0, 40.0, 100.0);
	Flow.MaxForceN = TNumericLimits<double>::Max();
	FCosmAeroPart Part;
	Part.AxialAreaM2 = 1.0;
	Part.SideAreaXM2 = Part.SideAreaYM2 = 4.0;
	Part.AxialCd = 0.25;
	Part.ReverseCd = 1.0;
	const FCosmAeroResult Free = CosmVesselAero::SolveParts({Part}, Flow);
	const double ExpectedSlip = FMath::RadiansToDegrees(FMath::Asin(40.0 / FMath::Sqrt(30.0 * 30.0 + 40.0 * 40.0 + 100.0 * 100.0)));
	TestTrue(TEXT("Slip angle follows V_y / |V|"), FMath::IsNearlyEqual(Free.SlipDeg, ExpectedSlip, 1.0e-6));
	TestEqual(TEXT("Sound speed is reported"), Free.SoundSpeedMps, 340.0, 1.0e-9);
	TestFalse(TEXT("Uncapped solve is not marked limited"), Free.bLimited);
	Flow.MaxForceN = 1.0;
	const FCosmAeroResult Capped = CosmVesselAero::SolveParts({Part}, Flow);
	TestTrue(TEXT("Capped solve is marked limited"), Capped.bLimited && Capped.LoadN > 0.0);
	return true;
}

// In-game information window: openable at any time during a normal game world and
// removable again; captured for the verification record.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmAeroInfoViewTest, "CosmFoundry.Rendered.AeroInfo",
	CosmGameplayTest::GameplayFlags | EAutomationTestFlags::NonNullRHI)

bool FCosmAeroInfoViewTest::RunTest(const FString&)
{
	auto* Scenario = new CosmGameplayTest::FGameplayScenario(*this);
	const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Screenshots/AeroInfo.png"));
	Scenario->AddStep(TEXT("Open in-game aero info window"), [this](ACosmPlayerController& PC)
	{
		TestFalse(TEXT("Aero info starts closed"), PC.IsAeroInfoOpen());
		PC.CosmAeroInfo();
		TestTrue(TEXT("Aero info opens in flight"), PC.IsAeroInfoOpen());
		return true;
	});
	Scenario->AddStep(TEXT("Capture live aero info window"), [File, Frames = 0](ACosmPlayerController&) mutable
	{
		if (++Frames < 12) { return false; }
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
		FScreenshotRequest::RequestScreenshot(File, true, false);
		return true;
	});
	Scenario->AddStep(TEXT("Close aero info window"), [this, File](ACosmPlayerController& PC)
	{
		if (FScreenshotRequest::IsScreenshotRequested()) { return false; }
		TestTrue(TEXT("Aero info screenshot saved"), IFileManager::Get().FileSize(*File) > 0);
		PC.CosmAeroInfo();
		TestFalse(TEXT("Aero info closes on second toggle"), PC.IsAeroInfoOpen());
		TestTrue(TEXT("Toggle is repeatable"), (PC.CosmAeroInfo(), PC.IsAeroInfoOpen()));
		PC.CosmAeroInfo();
		return true;
	});
	AddCommand(Scenario);
	return true;
}

#endif
