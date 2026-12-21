#pragma once

#include "CosmMonitorSubsystem.h"
#include "Widgets/SLeafWidget.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"

class SCosmMonitor : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SCosmMonitor) {}
		SLATE_ARGUMENT(UCosmMonitorSubsystem*, Monitor)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args) { Source = Args._Monitor; }
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(422,562); }
	virtual FReply OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E) override
	{
		auto* M = Source.Get();
		if (!M || E.GetEffectingButton() != EKeys::LeftMouseButton) { return FReply::Unhandled(); }
		const auto P = G.AbsoluteToLocal(E.GetScreenSpacePosition());
		if (P.Y<44 && P.X>375) { M->Toggle(); }
		else if (P.Y>=510 && P.Y<=548)
		{
			if (P.X<140) { M->Record(); }
			else if (P.X<261)
			{
				if (!M->bFrozen) { Frozen = M->View; Plot = M->History; }
				M->bFrozen = !M->bFrozen;
			}
			else { M->Reload(); }
		}
		else if (P.Y>=390 && P.Y<430 && M->Runtime.Tasks.Num())
		{
			if (P.X<90) { M->Selected = (M->Selected + (P.X<50 ? -1 : 1) + M->Runtime.Tasks.Num())%M->Runtime.Tasks.Num(); }
			else if (P.X>=307) { M->Run(M->Selected); }
		}
		return FReply::Handled();
	}

	virtual int32 OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& List,
		int32 Layer, const FWidgetStyle&, bool) const override
	{
		const auto* M = Source.Get();
		if (!M) { return Layer; }
		const auto& V = M->bFrozen ? Frozen : M->View;
		const auto& H = M->bFrozen ? Plot : M->History;
		const FLinearColor White(0.87f,0.94f,1), Dim(0.39f,0.53f,0.66f), Teal(0.06f,0.86f,0.67f),
			Amber(1,0.57f,0.15f), Track(0.028f,0.057f,0.094f), Blue(0.19f,0.52f,1);
		auto Box = [&](float X,float Y,float W,float Height,FLinearColor C)
		{
			if (W>0) { FSlateDrawElement::MakeBox(List,Layer++,G.ToPaintGeometry(FVector2f(W,Height),FSlateLayoutTransform(FVector2f(X,Y))),
				FCoreStyle::Get().GetBrush("WhiteBrush"),ESlateDrawEffect::None,C); }
		};
		auto Label = [&](float X,float Y,const FString& S,FLinearColor C,int32 Size=10)
		{
			FSlateDrawElement::MakeText(List,Layer++,G.ToPaintGeometry(FVector2f(400,32),FSlateLayoutTransform(FVector2f(X,Y))),
				S,FCoreStyle::GetDefaultFontStyle(Size>=12 ? "Bold":"Regular", Size),ESlateDrawEffect::None,C);
		};
		auto Button = [&](float X,float Y,float W,const FString& S,FLinearColor C)
		{
			Box(X,Y,W,28,Track); Label(X+10,Y+5,S,C);
		};
		Box(0,0,422,562,FLinearColor(0.005f,0.012f,0.024f,0.97f));
		Box(0,0,422,2,Teal);
		Label(16,12,TEXT("COSM   /   FLIGHT MONITOR"),White,12);
		Label(303,14,M->bFrozen?TEXT("HOLD"):M->IsRecording()?TEXT("REC"):TEXT("LIVE"),M->bFrozen?Amber:Teal);
		Button(375,7,32,TEXT("X"),Dim);
		Label(16,45,V.Ms>0?FString::Printf(TEXT("%.0f FPS"),1000./V.Ms):TEXT("-- FPS"),Teal,19);
		Label(141,48,FString::Printf(TEXT("%.2f ms   P95 %.1f   P99 %.1f"),V.Ms,V.P95,V.P99),White,11);
		Box(16,82,390,58,Track);
		const auto& W = V.Window;
		double Max = W.BudgetMs * 1.3;
		for (const auto& D:H) { Max = FMath::Max(Max,D.WorstMs); }
		Box(16,139-56*W.BudgetMs/Max,390,1,Dim*0.55f);
		for (int32 I=0; I<H.Num(); ++I)
		{
			const float Height = FMath::Max(1.,H[I].WorstMs*56/Max);
			const float Width = 390.f/H.Num();
			Box(16+I*Width,139-Height,Width-0.5f,Height,H[I].Hitches ? FLinearColor(1,0.18f,0.22f) : H[I].Over ? Amber:Teal);
		}
		auto Ms = [](double X) { return X<0 ? FString(TEXT("--")) : FString::Printf(TEXT("%.2f"),X); };
		Label(16,148,FString::Printf(TEXT("GT %s    RT %s    GPU %s ms    1%% low %.0f"),*Ms(V.Gt),*Ms(V.Rt),*Ms(V.Gpu),V.Low),White);
		Label(16,170,FString::Printf(TEXT("RAM %.0f / peak %.0f MiB     %.0f records    %.0f linked"),V.Ram,V.Peak,V.Metrics.FindRef(TEXT("fleet")),V.Metrics.FindRef(TEXT("links"))),Dim);
		Label(16,196,TEXT("GAME THREAD   ms/frame"),Blue);
		Label(211,196,V.Diagnosis,V.Diagnosis==TEXT("No alert") ? Dim : Amber,9);
		double ModuleMax = 0.01;
		for (double Duration : V.Modules) { ModuleMax = FMath::Max(ModuleMax, Duration); }
		for (int32 I=0;I<CosmLive::Count;++I)
		{
			const float X=16+(I/7)*199, Y=216+(I%7)*18;
			Label(X,Y,CosmLive::Label(CosmLive::EArea(I)),Dim,9);
			Box(X+72,Y+6,67,5,Track);
			Box(X+72,Y+6,67*FMath::Clamp(V.Modules[I]/ModuleMax,0.,1.),5,V.Modules[I]>=ModuleMax ? Amber : Blue);
			Label(X+144,Y,Ms(V.Modules[I]),White,9);
		}
		Label(16,345,FString::Printf(TEXT("Max %.1f ms   >%.1f ms  %d/%d   Hitch %.0f+  %d / %llu"),
			W.WorstMs,W.BudgetMs,W.Over,W.Count,W.HitchMs,W.Hitches,V.TotalHitches),W.Hitches ? Amber:White,9);
		Label(16,364,FString::Printf(TEXT("UT %.1f    x%.1f    %s   /   %s"),V.Epoch,V.Metrics.FindRef(TEXT("warp")),*V.Vessel.Left(15),*V.Career.Left(16)),Teal);
			// SOI plus the surface-relative numbers: altitude alone cannot say
			// whether a craft is parked on a spinning body or skimming over it.
			// Frame labels matter: the orbital numbers are body-centred inertial, the surface
			// number subtracts the rotation, and mixing them up reads as nonsense on a
			// spinning planet.
			Label(16,382,FString::Printf(TEXT("SOI %s   alt %.1f km   orbital %.1f m/s   surface %.1f m/s   apo/peri %.0f/%.0f km"),*V.Soi,V.Metrics.FindRef(TEXT("altitude_m"))/1000.0,V.Metrics.FindRef(TEXT("speed_mps")),V.Metrics.FindRef(TEXT("surface_speed_mps")),V.Metrics.FindRef(TEXT("orbit_apo_m"))/1000.0,V.Metrics.FindRef(TEXT("orbit_peri_m"))/1000.0),Teal);
			Label(16,385,FString::Printf(TEXT("FLEET %d vessels / %d debris   nearest %s @ %.1f km, %.0f m/s"),V.VesselCount,V.DebrisCount,V.Entities.Num()>0?*V.Entities[0].Id.Left(12):TEXT("-"),V.Entities.Num()>0?V.Entities[0].DistanceM/1000.0:-1.0,V.Entities.Num()>0?V.Entities[0].SpeedMps:0.0),Amber,9);
		if (M->Runtime.Tasks.IsValidIndex(M->Selected))
		{
			const auto& T=M->Runtime.Tasks[M->Selected];
			Button(16,393,30,TEXT("<"),White); Button(51,393,30,TEXT(">"),White);
			Label(90,396,T.Title.Left(23),White,11);
			Button(307,393,99,T.Status==CosmObjectives::EStatus::Running?TEXT("CANCEL"):TEXT("RUN"),Teal);
			Label(16,429,T.StateName(),Amber,9);
			Label(110,429,T.Detail().Left(39),White,9);
			Box(16,452,390,5,Track); Box(16,452,390*T.Progress,5,Teal);
		}
		const auto& Events=M->Runtime.History;
		Label(16,466,Events.Num()?Events.Last().Left(54):TEXT("No mission events yet"),Dim,9);
		Label(16,485,M->bObjects ? FString::Printf(TEXT("New UObject %d   Survived 2 GC %d"),M->NewObjects,M->Survivors) : M->Message.Left(54),Blue,9);
		Button(16,515,119,M->IsRecording()?TEXT("STOP + SAVE"):TEXT("RECORD"),Amber);
		Button(143,515,112,M->bFrozen?TEXT("RESUME"):TEXT("FREEZE"),White);
		Button(263,515,143,TEXT("RELOAD TASKS"),White);
		return Layer;
	}

private:
	TWeakObjectPtr<UCosmMonitorSubsystem> Source;
	FCosmMonitorSample Frozen;
	TArray<FCosmFrameWindow> Plot;
};
