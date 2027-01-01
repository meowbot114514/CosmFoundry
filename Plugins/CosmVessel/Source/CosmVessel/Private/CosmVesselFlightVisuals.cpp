#include "CosmVesselActor.h"
#include "CosmMachVisuals.h"
#include "DrawDebugHelpers.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "ProceduralMeshComponent.h"

namespace
{
	TAutoConsoleVariable<int32> MachFx(TEXT("cosm.Vessel.MachFX"), 1,
		TEXT("Condensation and supersonic shock fronts on the controlled craft. 0 disables."));
	TAutoConsoleVariable<int32> InspectPart(TEXT("cosm.Vessel.AeroPart"), -1,
		TEXT("DrawAero 3/4: filter by zero-based assembly index. -1 shows all."));
	TAutoConsoleVariable<float> ArrowScale(TEXT("cosm.Vessel.AeroScale"), 1.f,
		TEXT("Length multiplier for per-part force arrows (0.1 to 5)."));
}

void AVessel::UpdateFlightVapor(bool bActive)
{
	UWorld* World = GetWorld();
	if (!bActive && !FlightVapor) { return; }
	const auto Effect = CosmMachVisuals::Envelope(LastAero.Mach, LastAero.DensityKgM3, LastAero.DynamicPressurePa);
	if (!bActive || !World || !MachFx.GetValueOnGameThread() || !Effect.Visible()
		|| AeroParts.IsEmpty() || LastAero.DragDirLocal.IsNearlyZero() || LastAero.DragDirLocal.ContainsNaN()
		|| !FApp::CanEverRender())
	{
		if (FlightVapor && FlightVapor->IsVisible()) { FlightVapor->SetVisibility(false); }
		return;
	}
	const double Now = World->GetTimeSeconds();
	if (FlightVapor && FlightVapor->IsVisible() && Now < VaporNextUpdate) { return; }
	if (!FlightVapor)
	{
		if (Now < VaporNextUpdate) { return; }
		auto* Material = LoadObject<UMaterialInterface>(nullptr,
			TEXT("/Game/Cosm/Materials/Flight/M_Cosm_Vapor.M_Cosm_Vapor"));
		if (!Material) { VaporNextUpdate = Now + 10.; return; }
		FlightVapor = NewObject<UProceduralMeshComponent>(this, NAME_None, RF_Transient);
		FlightVapor->ComponentTags.Add(TEXT("CosmFlightVapor"));
		FlightVapor->SetupAttachment(GetRootComponent());
		FlightVapor->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		FlightVapor->SetGenerateOverlapEvents(false);
		FlightVapor->SetCanEverAffectNavigation(false);
		FlightVapor->SetCastShadow(false);
		FlightVapor->SetMaterial(0, Material);
		FlightVapor->RegisterComponent();
	}
	VaporNextUpdate = Now + 1. / 30.;
	const FVector Down = LastAero.DragDirLocal.GetSafeNormal();
	FVector Span = FVector::VectorPlaneProject(FVector::RightVector, Down).GetSafeNormal();
	if (Span.IsNearlyZero()) { Span = FVector::ForwardVector; }
	const FVector Vertical = FVector::CrossProduct(Span, Down).GetSafeNormal();
	double Nose = DBL_MAX, Tail = -DBL_MAX, Radius = .25;
	FVector Axis = FVector::ZeroVector;
	double Weight = 0.;
	for (const FCosmAeroPart& P : AeroParts)
	{
		const double Z = P.RelPosM | Down;
		const double Half = .5 * (P.Orientation.UnrotateVector(Down).GetAbs() | P.DimsM);
		Nose = FMath::Min(Nose, Z - Half);
		Tail = FMath::Max(Tail, Z + Half);
		const double Width = FMath::Max(P.DimsM.X, P.DimsM.Y);
		Radius = FMath::Max(Radius, .5 * Width);
		Axis += P.RelPosM * Width;
		Weight += Width;
	}
	Axis = FVector::VectorPlaneProject(Axis / FMath::Max(.01, Weight), Down);
	const double Length = FMath::Max(.5, Tail - Nose);
	Radius = FMath::Min(Radius, Length * .46);
	// Pick the outermost lifting panel on each side. The emitter follows
	// the actual panel orientation, including sweep, and moves with the craft.
	FVector Tips[2] = {};
	double HalfSpan[2] = {};
	for (const auto& Part : AeroParts)
	{
		if (!Part.bAircraft) { continue; }
		for (const auto& Panel : Part.Aircraft.Components)
		{
			if (Panel.Kind != ECosmAirframeComponent::Wing) { continue; }
			const int32 Side = Panel.CenterM.Y > 0. ? 1 : 0;
			const FVector Edge = Panel.CenterM + Panel.Orientation.RotateVector(
				FVector(0., (Side ? .5 : -.5) * Panel.SizeM.Y, -.16 * Panel.SizeM.Z));
			if (FMath::Abs(Edge.Y) > HalfSpan[Side])
			{
				HalfSpan[Side] = FMath::Abs(Edge.Y);
				Tips[Side] = Part.RelPosM + Part.Orientation.RotateVector(Edge);
			}
		}
	}
	const int32 SheetCount = HalfSpan[0] > 0. && HalfSpan[1] > 0. ? 4 : 2;
	// Both sheets and both tapered tip filaments share one translucent draw.
	constexpr int32 Sides = 48, Rows = 10;
	const int32 Count = ((Sides + 1) * 2 + (SheetCount - 2) * 9) * (Rows + 1);
	TArray<FVector> Positions, Normals;
	TArray<FVector2D> UV;
	TArray<FLinearColor> Tint;
	Positions.Reserve(Count); Normals.Reserve(Count); UV.Reserve(Count); Tint.Reserve(Count);
	for (int32 Layer = 0; Layer < 2; ++Layer)
	{
		const bool bShock = Layer == 1;
		const double Reach = bShock ? FMath::Min(Length * .74, Radius * 2.6) : Radius * 1.30;
		const double Slope = bShock ? FMath::Tan(Effect.AngleRad) : 1.6;
		const double Run = bShock ? Reach / FMath::Max(.25, Slope) : Length * .44;
		for (int32 J = 0; J <= Rows; ++J)
		{
			const double T = double(J) / Rows;
			const double Alpha = (bShock ? .105 * Effect.Shock : .70 * Effect.Mist)
				* FMath::SmoothStep(0., .2, T) * (1. - FMath::SmoothStep(.34, 1., T));
			for (int32 I = 0; I <= Sides; ++I)
			{
				const double U = double(I) / Sides;
				const double A = U * UE_DOUBLE_TWO_PI;
				const FVector Radial = Span * FMath::Cos(A) + Vertical * FMath::Sin(A);
				const double Ripple = .07 * FMath::Sin(5.*A + T*4. - Now*8.) + .035 * FMath::Sin(11.*A - Now*13.);
				const double R = bShock ? Reach * T : Radius * .22 + Reach * T * (1. + Ripple);
				const double Z = Nose + (bShock ? -.015 : .26) * Length + Run * T
					+ (bShock ? 0. : Ripple * Radius * T);
				Positions.Add((Axis + Down * Z + Radial * R) * 100.);
				Normals.Add((Radial - Down * Slope).GetSafeNormal());
				UV.Emplace(U, T);
				Tint.Emplace(.80f, .90f, 1.f, float(Alpha));
			}
		}
	}
	const double TipStrength = (.6 * Effect.Mist + .24 * Effect.Shock)
		* FMath::SmoothStep(0., 6., FMath::Abs(LastAero.AngleOfAttackDeg) + 2.);
	for (int32 Side = 0; Side < SheetCount - 2; ++Side)
	{
		for (int32 J = 0; J <= Rows; ++J)
		{
			const double T = double(J) / Rows;
			const double Drift = FMath::Sin(7.*T - 9.*Now + Side);
			const FVector Core = Tips[Side] + Down * (Length * T * .87)
				+ Vertical * (Radius * T * (.03*Drift - .08))
				+ Span * ((Side ? 1. : -1.) * Radius * T * (.08 + .018*Drift));
			for (int32 I = 0; I <= 8; ++I)
			{
				const double A = I * UE_DOUBLE_TWO_PI / 8.;
				const FVector Radial = Span * FMath::Cos(A) + Vertical * FMath::Sin(A);
				Positions.Add((Core + Radius * (.008 + T * .045) * Radial) * 100.);
				Normals.Add(Radial);
				UV.Emplace(I / 8., T);
				Tint.Emplace(.88f, .94f, 1.f, float(TipStrength * (1.-T) * FMath::SmoothStep(0., .14, T)));
			}
		}
	}
	if (!FlightVapor->GetNumSections() || FlightVapor->GetProcMeshSection(0)->ProcVertexBuffer.Num() != Count)
	{
		TArray<int32> Indices;
		int32 First = 0;
		for (int32 Layer = 0; Layer < SheetCount; ++Layer)
		{
			const int32 Segments = Layer < 2 ? Sides : 8;
			for (int32 J = 0; J < Rows; ++J)
			for (int32 I = 0; I < Segments; ++I)
			{
				const int32 A = First + J * (Segments + 1) + I, B = A + Segments + 1;
				Indices.Append({A,B,A+1,A+1,B,B+1});
			}
			First += (Rows + 1) * (Segments + 1);
		}
		FlightVapor->CreateMeshSection_LinearColor(0, Positions, Indices, Normals, UV, {}, {}, {}, Tint, {}, false);
	}
	else
	{
		FlightVapor->UpdateMeshSection_LinearColor(0, Positions, Normals, UV, {}, {}, {}, Tint, {});
	}
	if (!FlightVapor->IsVisible()) { FlightVapor->SetVisibility(true); }
}

void AVessel::DrawPartLoads(int32 Mode) const
{
#if ENABLE_DRAW_DEBUG
	UWorld* World = GetWorld();
	const FQuat Rot = GetActorQuat();
	const FVector Origin = GetActorLocation();
	auto At = [&](FVector M) { return Origin + Rot.RotateVector(M * 100.); };
	const int32 Filter = InspectPart.GetValueOnGameThread();
	const double Scale = FMath::Clamp(double(ArrowScale.GetValueOnGameThread()), .1, 5.);
	const bool bLoads = LastAero.DynamicPressurePa > 0. && !bLandedSleep
		&& AeroForcesLocalN.Num() == AeroParts.Num() && AeroPointsLocalM.Num() == AeroParts.Num();
	const FVector CG = At(CenterOfMassLocalM);
	DrawDebugSphere(World, CG, 22.f, 12, FColor::Green, false, 0, SDPG_Foreground, 2.f);
	DrawDebugString(World, CG + Rot.GetAxisY()*35., TEXT("COM"), nullptr, FColor::Green, 0, true, .85f);
	if (bLoads && !LastAero.RawForceLocalN.IsNearlyZero())
	{
		const FVector CP = At(LastAero.CenterOfPressureLocalM);
		DrawDebugLine(World, CG, CP, FColor::White, false, 0, SDPG_Foreground, 1.f);
		DrawDebugSphere(World, CP, 15.f, 10, FColor::Magenta, false, 0, SDPG_Foreground, 2.f);
		DrawDebugString(World, CP - Rot.GetAxisY()*35., TEXT("CP"), nullptr, FColor::Magenta, 0, true, .85f);
	}
	const auto& Masses = GetPartMassStates();
	int32 M = 0;
	for (int32 I = 0; I < AeroParts.Num(); ++I)
	{
		const auto& Part = AeroParts[I];
		const int32 Id = Part.DefinitionIndex;
		if (Filter >= 0 && Id != Filter) { continue; }
		while (M < Masses.Num() && Masses[M].DefinitionIndex < Id) { ++M; }
		if (!Masses.IsValidIndex(M) || Masses[M].DefinitionIndex != Id) { continue; }
		const auto& Mass = Masses[M];
		const FVector Center = At(Mass.CenterLocalM);
		DrawDebugPoint(World, Center, 8.f, FColor::Green, false, 0, SDPG_Foreground);
		const FVector Force = bLoads ? AeroForcesLocalN[I] : FVector::ZeroVector;
		const FVector Point = bLoads ? At(AeroPointsLocalM[I]) : Center;
		const double N = Force.Size();
		const double ArrowCm = Scale * FMath::Clamp(45. + 42. * FMath::Loge(1. + N / 50.), 45., 540.);
		auto Arrow = [&](FVector V, FColor Color)
		{
			if (V.IsNearlyZero() || N < .001) { return; }
			DrawDebugDirectionalArrow(World, Point, Point + Rot.RotateVector(V) * (ArrowCm / N),
				20.f, Color, false, 0, SDPG_Foreground, 2.f);
		};
		if (N > .001)
		{
			DrawDebugLine(World, Center, Point, FColor::Silver, false, 0, SDPG_Foreground, 1.f);
			DrawDebugPoint(World, Point, 6.f, FColor::Magenta, false, 0, SDPG_Foreground);
			Arrow(Force, FColor::Orange);
			if (Mode >= 4)
			{
				const FVector Drag = LastAero.DragDirLocal * (Force | LastAero.DragDirLocal);
				Arrow(Drag, FColor::Cyan);
				Arrow(Force - Drag, FColor::Yellow);
			}
		}
	}
#endif
}
