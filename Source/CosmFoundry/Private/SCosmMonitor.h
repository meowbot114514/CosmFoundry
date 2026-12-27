#pragma once

#include "CosmMonitorSubsystem.h"
#include "Widgets/SLeafWidget.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"

/**
 * In-game F4 monitor panel: frame pacing, module breakdown, fleet roster, mission
 * runner and the S14 flight telemetry / visualization summary (task phase,
 * autopilot ownership, resources, alarms, recent flight events, visualization
 * windows and the independent automatic telemetry export).
 */
class SCosmMonitor : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SCosmMonitor) {}
		SLATE_ARGUMENT(UCosmMonitorSubsystem*, Monitor)
	SLATE_END_ARGS()

	static constexpr float PanelW = 500.0f;
	static constexpr float PanelH = 700.0f;
	static constexpr float MissionY = 596.0f;
	static constexpr float MissionH = 24.0f;
	static constexpr float BottomY = 674.0f;
	static constexpr float BottomH = 24.0f;

	void Construct(const FArguments& Args) { Source = Args._Monitor; }
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(PanelW, PanelH); }

	virtual FReply OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E) override
	{
		auto* M = Source.Get();
		if (!M || E.GetEffectingButton() != EKeys::LeftMouseButton) { return FReply::Unhandled(); }
		const auto P = G.AbsoluteToLocal(E.GetScreenSpacePosition());
		if (P.Y < 32 && P.X > 454)
		{
			M->Toggle();
		}
		else if (P.Y >= BottomY && P.Y <= BottomY + BottomH)
		{
			if (P.X < 122) { M->Record(); }
			else if (P.X < 206)
			{
				if (!M->bFrozen) { Frozen = M->View; Plot = M->History; }
				M->bFrozen = !M->bFrozen;
			}
			else if (P.X < 310) { M->Reload(); }
			else if (P.X < 420) { M->FlushTelemetryExport(); }
			else if (P.X < 486) { M->ToggleVisualizationHub(); }
		}
		else if (P.Y >= MissionY && P.Y < MissionY + MissionH && M->Runtime.Tasks.Num())
		{
			if (P.X < 46)
			{
				M->Selected = (M->Selected - 1 + M->Runtime.Tasks.Num()) % M->Runtime.Tasks.Num();
			}
			else if (P.X < 82)
			{
				M->Selected = (M->Selected + 1) % M->Runtime.Tasks.Num();
			}
			else if (P.X >= 394)
			{
				M->Run(M->Selected);
			}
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
		const FLinearColor White(0.87f, 0.94f, 1.0f), Dim(0.39f, 0.53f, 0.66f), Teal(0.06f, 0.86f, 0.67f),
			Amber(1.0f, 0.57f, 0.15f), Track(0.028f, 0.057f, 0.094f), Blue(0.19f, 0.52f, 1.0f),
			Red(1.0f, 0.32f, 0.36f);

		auto Box = [&](float X, float Y, float W, float Height, FLinearColor C)
		{
			if (W > 0.0f && Height > 0.0f)
			{
				FSlateDrawElement::MakeBox(List, Layer++, G.ToPaintGeometry(FVector2f(W, Height),
					FSlateLayoutTransform(FVector2f(X, Y))), FCoreStyle::Get().GetBrush("WhiteBrush"),
					ESlateDrawEffect::None, C);
			}
		};
		auto Label = [&](float X, float Y, const FString& S, FLinearColor C, int32 Size = 10, bool bBold = false, float MaxWidth = -1.0f)
		{
			if (S.IsEmpty()) { return; }
			const float Width = MaxWidth > 0.0f ? MaxWidth : FMath::Max(PanelW - X - 14.0f, 16.0f);
			const FString Fitted = FitText(S, Size, bBold, Width);
			if (Fitted.IsEmpty()) { return; }
			FSlateDrawElement::MakeText(List, Layer++, G.ToPaintGeometry(FVector2f(Width + 8.0f, Size + 14.0f),
				FSlateLayoutTransform(FVector2f(X, Y))), Fitted,
				FCoreStyle::GetDefaultFontStyle(bBold ? TEXT("Bold") : TEXT("Regular"), Size),
				ESlateDrawEffect::None, C);
		};
		auto Button = [&](float X, float Y, float W, float Height, const FString& S, FLinearColor C)
		{
			Box(X, Y, W, Height, Track);
			Label(X + 8.0f, Y + 4.0f, S, C, 9, false, W - 12.0f);
		};

		Box(0, 0, PanelW, PanelH, FLinearColor(0.005f, 0.012f, 0.024f, 0.97f));
		Box(0, 0, PanelW, 2, Teal);
		Label(16, 10, TEXT("COSM   /   FLIGHT MONITOR"), White, 12, true, 320.0f);
		Label(386, 12, M->bFrozen ? TEXT("HOLD") : M->IsRecording() ? TEXT("REC") : TEXT("LIVE"),
			M->bFrozen ? Amber : Teal, 10, true, 62.0f);
		Button(460, 7, 28, 24, TEXT("X"), Dim);

		// ---- frame pacing / modules ----
		Label(16, 40, V.Ms > 0 ? FString::Printf(TEXT("%.0f FPS"), 1000. / V.Ms) : TEXT("-- FPS"), Teal, 19, true, 104.0f);
		Label(128, 44, FString::Printf(TEXT("%.2f ms   P95 %.1f   P99 %.1f"), V.Ms, V.P95, V.P99), White, 11, true, 350.0f);
		Box(16, 72, 468, 48, Track);
		const auto& W = V.Window;
		double Max = W.BudgetMs * 1.3;
		for (const auto& D : H) { Max = FMath::Max(Max, D.WorstMs); }
		Box(16, 119 - 46 * W.BudgetMs / Max, 468, 1, Dim * 0.55f);
		for (int32 I = 0; I < H.Num(); ++I)
		{
			const float Height = FMath::Max(1., H[I].WorstMs * 46 / Max);
			const float Width = 468.f / H.Num();
			Box(16 + I * Width, 119 - Height, Width - 0.5f, Height,
				H[I].Hitches ? FLinearColor(1, 0.18f, 0.22f) : H[I].Over ? Amber : Teal);
		}
		auto Ms = [](double X) { return X < 0 ? FString(TEXT("--")) : FString::Printf(TEXT("%.2f"), X); };
		Label(16, 127, FString::Printf(TEXT("GT %s    RT %s    GPU %s ms    1%% low %.0f"), *Ms(V.Gt), *Ms(V.Rt), *Ms(V.Gpu), V.Low), White, 10, false);
		Label(16, 145, FString::Printf(TEXT("RAM %.0f / peak %.0f MiB     %.0f records    %.0f linked"), V.Ram, V.Peak, V.Metrics.FindRef(TEXT("fleet")), V.Metrics.FindRef(TEXT("links"))), Dim, 10, false);
		Label(16, 165, TEXT("GAME THREAD   ms/frame"), Blue, 10, true, 176.0f);
		Label(196, 165, V.Diagnosis, V.Diagnosis == TEXT("No alert") ? Dim : Amber, 9, false, 290.0f);
		double ModuleMax = 0.01;
		for (double Duration : V.Modules) { ModuleMax = FMath::Max(ModuleMax, Duration); }
		for (int32 I = 0; I < CosmLive::Count; ++I)
		{
			const float X = 16 + (I / 7) * 236;
			const float Y = 183 + (I % 7) * 16;
			Label(X, Y, CosmLive::Label(CosmLive::EArea(I)), Dim, 9, false, 72.0f);
			Box(X + 78, Y + 6, 62, 5, Track);
			Box(X + 78, Y + 6, 62 * FMath::Clamp(V.Modules[I] / ModuleMax, 0., 1.), 5, V.Modules[I] >= ModuleMax ? Amber : Blue);
			Label(X + 146, Y, Ms(V.Modules[I]), White, 9, false, 52.0f);
		}
		Label(16, 300, FString::Printf(TEXT("Max %.1f ms   >%.1f ms  %d/%d   Hitch %.0f+  %d / %llu"),
			W.WorstMs, W.BudgetMs, W.Over, W.Count, W.HitchMs, W.Hitches, V.TotalHitches), W.Hitches ? Amber : White, 9, false);
		Label(16, 318, FString::Printf(TEXT("UT %.1f    x%.1f    %s   /   %s"), V.Epoch, V.Metrics.FindRef(TEXT("warp")),
			*V.Vessel.Left(15), *V.Career.Left(16)), Teal, 10, false);
		// SOI plus the surface-relative numbers: altitude alone cannot say
		// whether a craft is parked on a spinning body or skimming over it.
		Label(16, 334, FString::Printf(TEXT("SOI %s   alt %.1f km   orb %.1f m/s   surf %.1f m/s   Ap/Pe %.0f/%.0f km"),
			*V.Soi, V.Metrics.FindRef(TEXT("altitude_m")) / 1000.0, V.Metrics.FindRef(TEXT("speed_mps")),
			V.Metrics.FindRef(TEXT("surface_speed_mps")), V.Metrics.FindRef(TEXT("orbit_apo_m")) / 1000.0,
			V.Metrics.FindRef(TEXT("orbit_peri_m")) / 1000.0), Teal, 9, false);
		Label(16, 350, FString::Printf(TEXT("FLEET %d vessels / %d debris   nearest %s @ %.1f km, %.0f m/s"),
			V.VesselCount, V.DebrisCount, V.Entities.Num() > 0 ? *V.Entities[0].Id.Left(12) : TEXT("-"),
			V.Entities.Num() > 0 ? V.Entities[0].DistanceM / 1000.0 : -1.0,
			V.Entities.Num() > 0 ? V.Entities[0].SpeedMps : 0.0), Amber, 9, false);

		// ---- fleet roster (nearest 3) ----
		Label(16, 366, TEXT("FLEET ROSTER   nearest 3"), Amber, 9, true, 176.0f);
		Label(192, 366, TEXT("SOI"), Dim, 8, false, 82.0f);
		Label(278, 366, TEXT("ALT km"), Dim, 8, false, 56.0f);
		Label(338, 366, TEXT("SPEED"), Dim, 8, false, 56.0f);
		Label(398, 366, TEXT("DIST km"), Dim, 8, false, 48.0f);
		Label(450, 366, TEXT("STATE"), Dim, 8, false, 40.0f);
		for (int32 I = 0; I < 3 && I < V.Entities.Num(); ++I)
		{
			const FCosmEntitySample& E = V.Entities[I];
			const float Y = 380 + I * 14;
			const bool bDebris = E.Kind == TEXT("debris");
			Label(16, Y, E.Id.Left(24), bDebris ? Amber : White, 9, false, 176.0f);
			Label(192, Y, E.Soi.Left(12), Dim, 9, false, 82.0f);
			Label(278, Y, FString::Printf(TEXT("%.0f"), E.AltitudeM / 1000.0), White, 9, false, 56.0f);
			Label(338, Y, FString::Printf(TEXT("%.0f"), E.SpeedMps), White, 9, false, 56.0f);
			Label(398, Y, E.DistanceM >= 0 ? FString::Printf(TEXT("%.1f"), E.DistanceM / 1000.0) : FString(TEXT("-")), White, 9, false, 48.0f);
			Label(450, Y, (E.State & 1) ? TEXT("RAILS") : (E.State & 2) ? TEXT("MAN") : TEXT("LIVE"), Dim, 8, false, 40.0f);
		}

		// ---- S14 flight telemetry / visualization ----
		Box(16, 422, 468, 1, Track);
		Label(16, 427, TEXT("FLIGHT TELEMETRY"), Teal, 9, true, 131.0f);
		Label(152, 427, FString::Printf(TEXT("JOINT %.2f   dV %.0f / cur %.0f m/s"),
			V.MaxJointUtilization, V.TotalDeltaVMps, V.CurrentStageDeltaVMps), White, 9, false, 214.0f);
		Label(372, 427, V.bTelemetryValid ? TEXT("LIVE SNAPSHOT") : TEXT("NO DATA"), V.bTelemetryValid ? Teal : Dim, 8, false, 110.0f);

		const FString TaskKind = V.TaskKind.IsEmpty() ? FString(TEXT("MANUAL")) : V.TaskKind;
		const FString TaskPhase = V.TaskPhase.IsEmpty() ? FString(TEXT("-")) : V.TaskPhase;
		Label(16, 441, FString::Printf(TEXT("TASK  %s  [%s]"), *TaskKind, *TaskPhase), White, 9, true, 468.0f);
		Label(16, 454, FString::Printf(TEXT("NEXT  %s"), V.NextEvent.IsEmpty() ? TEXT("no scheduled event") : *V.NextEvent),
			Amber, 9, false, 468.0f);

		const FString AutoName = V.AutopilotProgram.IsEmpty() ? FString(TEXT("MANUAL CONTROL")) : V.AutopilotProgram;
		const FString AutoPhase = V.AutopilotPhase.IsEmpty() ? FString(TEXT("-")) : V.AutopilotPhase;
		const FString Attitude = V.bHasAttitude
			? FString::Printf(TEXT("%.1f deg"), V.AutopilotAttitudeErrorDeg) : FString(TEXT("--"));
		Label(16, 467, FString::Printf(TEXT("AUTO  %s [%s]  %s  att %s"), *AutoName, *AutoPhase,
			V.bAutopilotOwns ? TEXT("ONBOARD") : TEXT("MANUAL"), *Attitude),
			V.bAutopilotOwns ? Amber : Dim, 9, false, 468.0f);

		Label(16, 480, FString::Printf(TEXT("EC %.0f/%.0f %+.1f/s   HEAT %.0f/%.0f K   ABLATOR %.0f%%   BLOCKED %.0f%%  %s"),
			V.ChargeEC, V.ChargeCapacityEC, V.NetPowerECPerSec, V.HeatTempK, V.HeatLimitK,
			100.0 * V.AblatorRemaining01, 100.0 * V.CriticalShieldProtection01,
			V.CriticalPartId.IsNone() ? TEXT("--") : *V.CriticalPartId.ToString()), White, 9, false, 468.0f);

		{
			FString AlarmText;
			int32 Shown = 0;
			for (const FCosmVizAlarm& Alarm : V.Alarms)
			{
				if (Shown >= 2) { break; }
				if (!AlarmText.IsEmpty()) { AlarmText += TEXT("  |  "); }
				AlarmText += Alarm.Text;
				++Shown;
			}
			if (V.Alarms.Num() > 2) { AlarmText += FString::Printf(TEXT("  +%d"), V.Alarms.Num() - 2); }
			const bool bCritical = V.Alarms.ContainsByPredicate([](const FCosmVizAlarm& A) { return A.Severity >= 2; });
			Label(16, 493, FString::Printf(TEXT("ALARMS  %s"), AlarmText.IsEmpty() ? TEXT("none") : *AlarmText),
				!V.Alarms.IsEmpty() ? (bCritical ? Red : Amber) : Dim, 9, !V.Alarms.IsEmpty(), 468.0f);
		}

		const FString VizNames = V.VizPanelsText.IsEmpty() ? FString(TEXT("none")) : V.VizPanelsText;
		Label(16, 506, FString::Printf(TEXT("VIZ  %d/6 open [%s]   HUB %s   snapshot %.2f ms   paint %.2f ms"),
			V.VizPanelsOpen, *VizNames, V.bVizHubOpen ? TEXT("ON") : TEXT("OFF"), V.VizSnapshotMs, V.VizPaintMs),
			V.VizPanelsOpen > 0 ? Blue : Dim, 9, false, 468.0f);

		Label(16, 519, FString::Printf(TEXT("EXPORT  %s   %s"), V.bTelemetryExportOn ? TEXT("ON ") : TEXT("OFF"),
			V.ExportFile.IsEmpty() ? TEXT("(no file)") : *V.ExportFile),
			V.bTelemetryExportOn ? Teal : Dim, 9, false, 468.0f);
		Label(16, 532, FString::Printf(TEXT("   rows %lld   events %lld   rotations %d   ring %d samples / %d events"),
			V.ExportedSamples, V.ExportedEvents, V.TelemetryRotations, V.TelemetryRingSamples, V.TelemetryRingEvents),
			Dim, 9, false, 468.0f);

		// ---- recent flight events (newest first, up to 3) ----
		Label(16, 545, TEXT("RECENT FLIGHT EVENTS"), Teal, 9, true, 220.0f);
		if (V.RecentEvents.IsEmpty())
		{
			Label(16, 557, TEXT("No flight events yet"), Dim, 9, false, 468.0f);
		}
		for (int32 I = 0; I < 3 && I < V.RecentEvents.Num(); ++I)
		{
			const FCosmMonitorEvent& Ev = V.RecentEvents[V.RecentEvents.Num() - 1 - I];
			Label(16, 557 + I * 13, FString::Printf(TEXT("UT %.0f   %s   %s   %s"),
				Ev.EpochSec, *Ev.Kind, *Ev.Vessel.Left(14), *Ev.Detail),
				Ev.bWarning ? Amber : White, 9, false, 468.0f);
		}

		// ---- mission runner ----
		if (M->Runtime.Tasks.IsValidIndex(M->Selected))
		{
			const auto& T = M->Runtime.Tasks[M->Selected];
			Button(16, MissionY, 28, MissionH, TEXT("<"), White);
			Button(48, MissionY, 28, MissionH, TEXT(">"), White);
			Label(84, MissionY + 5, T.Title, White, 10, true, 300.0f);
			Button(396, MissionY, 88, MissionH,
				T.Status == CosmObjectives::EStatus::Running ? TEXT("CANCEL") : TEXT("RUN"), Teal);
			Label(16, 625, T.StateName(), Amber, 9, false, 84.0f);
			Label(104, 625, T.Detail(), White, 9, false, 380.0f);
			Box(16, 640, 468, 5, Track);
			Box(16, 640, 468 * FMath::Clamp(static_cast<float>(T.Progress), 0.0f, 1.0f), 5, Teal);
		}
		const auto& Events = M->Runtime.History;
		Label(16, 651, Events.Num() ? FString::Printf(TEXT("MISSION  %s"), *Events.Last()) : FString(TEXT("MISSION  no events yet")),
			Dim, 9, false, 468.0f);
		Label(16, 663, M->bObjects ? FString::Printf(TEXT("New UObject %d   Survived 2 GC %d"), M->NewObjects, M->Survivors) : M->Message,
			Blue, 9, false, 468.0f);

		// ---- bottom actions: existing runner + S14 export / visualization ----
		Button(16, BottomY, 104, BottomH, M->IsRecording() ? TEXT("STOP + SAVE") : TEXT("RECORD"), Amber);
		Button(126, BottomY, 78, BottomH, M->bFrozen ? TEXT("RESUME") : TEXT("FREEZE"), White);
		Button(210, BottomY, 98, BottomH, TEXT("RELOAD TASKS"), White);
		Button(314, BottomY, 104, BottomH, TEXT("FLUSH EXPORT"), Teal);
		Button(424, BottomY, 60, BottomH, TEXT("VIZ HUB"), Blue);
		return Layer;
	}

private:
	/** Clip text to the pixel width using the Slate font measure (fallback when headless). */
	static FString FitText(const FString& Text, int32 Size, bool bBold, float MaxWidth)
	{
		if (Text.IsEmpty() || MaxWidth <= 0.0f) { return FString(); }
		const FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle(bBold ? TEXT("Bold") : TEXT("Regular"), Size);
		if (!FSlateApplication::IsInitialized())
		{
			const int32 MaxChars = FMath::Max(1, FMath::FloorToInt(MaxWidth / FMath::Max(Size * 0.55f, 1.0f)));
			return Text.Len() <= MaxChars ? Text : Text.Left(FMath::Max(0, MaxChars - 3)) + TEXT("...");
		}
		const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		if (Measure->Measure(Text, Font).X <= MaxWidth) { return Text; }
		FString Out = Text;
		while (Out.Len() > 1 && Measure->Measure(Out + TEXT("..."), Font).X > MaxWidth)
		{
			Out.LeftChopInline(1);
		}
		return Out + TEXT("...");
	}

	TWeakObjectPtr<UCosmMonitorSubsystem> Source;
	FCosmMonitorSample Frozen;
	TArray<FCosmFrameWindow> Plot;
};
