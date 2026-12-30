using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Globalization;
using System.IO;
using System.Windows.Forms;

namespace CosmFoundry
{
    // Visual layer of the external Aero Monitor window (see AeroMonitor.cs).
    sealed partial class AeroMonitorWindow
    {
        static Color C(int rgb) { return Color.FromArgb(unchecked((int)0xff000000) | rgb); }
        static readonly Color Bg = C(0x0b111b), Card = C(0x131e2e), Line = C(0x243448), Ink = C(0xe5eff9), Muted = C(0x98b0c6),
            Mint = C(0x4be6c2), Blue = C(0x74bafa), Amber = C(0xffbd74), Pink = C(0xf68caa), Purple = C(0xc792ea),
            GridLine = C(0x1c2a3d), Btn = C(0x17273a), BtnHover = C(0x213a55);

        static readonly Dictionary<string, Font> fontCache = new Dictionary<string, Font>();

        static Font F(float px, bool bold)
        {
            string k = px.ToString("0.##", Inv) + (bold ? "b" : "r");
            Font f;
            if (!fontCache.TryGetValue(k, out f))
            {
                f = new Font("Microsoft YaHei UI", px, bold ? FontStyle.Bold : FontStyle.Regular, GraphicsUnit.Pixel);
                fontCache[k] = f;
            }
            return f;
        }

        static void Box(Graphics g, Color c, int x, int y, int w, int h)
        {
            if (w <= 0 || h <= 0) return;
            using (var b = new SolidBrush(c)) g.FillRectangle(b, x, y, w, h);
        }

        static void Box(Graphics g, Color c, Rectangle r)
        {
            Box(g, c, r.X, r.Y, r.Width, r.Height);
        }

        static void Label(Graphics g, string s, int x, int y, int w, Color color, float px, bool bold = false, TextFormatFlags extra = TextFormatFlags.NoPrefix)
        {
            TextRenderer.DrawText(g, s ?? "", F(px, bold), new Rectangle(x, y, Math.Max(1, w), (int)px + 8), color,
                TextFormatFlags.NoPrefix | TextFormatFlags.EndEllipsis | TextFormatFlags.SingleLine | TextFormatFlags.NoPadding | extra);
        }

        static Size Measure(Graphics g, string s, float px, bool bold)
        {
            return TextRenderer.MeasureText(g, s ?? "", F(px, bold), new Size(int.MaxValue, int.MaxValue),
                TextFormatFlags.NoPrefix | TextFormatFlags.SingleLine | TextFormatFlags.NoPadding);
        }

        static int TextWidth(Graphics g, string s, float px, bool bold)
        {
            return Measure(g, s, px, bold).Width;
        }

        static void LabelRight(Graphics g, string s, int right, int y, Color color, float px, bool bold = false)
        {
            int w = TextWidth(g, s, px, bold);
            Label(g, s, right - w, y, w + 2, color, px, bold);
        }

        int DrawRightText(Graphics g, string s, int right, int y, Color color, float px, bool bold)
        {
            int w = TextWidth(g, s, px, bold);
            Label(g, s, right - w, y, w + 2, color, px, bold);
            return right - w - 12;
        }

        static void RoundRect(Graphics g, Color fill, Color border, Rectangle r, int radius)
        {
            using (var path = new GraphicsPath())
            {
                int d = Math.Min(radius * 2, Math.Min(r.Width, r.Height));
                path.AddArc(r.X, r.Y, d, d, 180, 90);
                path.AddArc(r.Right - d, r.Y, d, d, 270, 90);
                path.AddArc(r.Right - d, r.Bottom - d, d, d, 0, 90);
                path.AddArc(r.X, r.Bottom - d, d, d, 90, 90);
                path.CloseFigure();
                using (var b = new SolidBrush(fill)) g.FillPath(b, path);
                if (border.A > 0)
                {
                    using (var p = new Pen(border, 1f)) g.DrawPath(p, path);
                }
            }
        }

        static void RoundRect(Graphics g, Color fill, Rectangle r, int radius)
        {
            RoundRect(g, fill, Color.FromArgb(0, 0, 0, 0), r, radius);
        }

        // ---------------------------------------------------------- helpers

        static string FmtKN(double n)
        {
            if (n >= 1e6) return (n / 1000.0).ToString("N0", Inv);
            return (n / 1000.0).ToString("0.0", Inv);
        }

        static string FmtFlux(double wm2)
        {
            if (wm2 >= 1.0e6) return (wm2 / 1.0e6).ToString("0.00", Inv) + " MW/m\u00B2";
            if (wm2 >= 1.0e3) return (wm2 / 1.0e3).ToString("0.0", Inv) + " kW/m\u00B2";
            return wm2.ToString("0", Inv) + " W/m\u00B2";
        }

        static string FmtSigned(double v, string fmt)
        {
            if (Math.Abs(v) < 1e-9) v = 0.0;
            return (v >= 0 ? "+" : "") + v.ToString(fmt, Inv);
        }

        string ShortGuid(string g)
        {
            if (string.IsNullOrEmpty(g)) return "";
            return g.Length <= 8 ? g : g.Substring(0, 8);
        }

        static void NiceTop(double maxValue, out double top)
        {
            double v = Math.Max(maxValue, 1e-9) / 4.0;
            double exp = Math.Floor(Math.Log10(v));
            double b = Math.Pow(10.0, exp);
            double f = v / b;
            double nf;
            if (f <= 1.0) nf = 1.0;
            else if (f <= 1.5) nf = 1.5;
            else if (f <= 2.0) nf = 2.0;
            else if (f <= 2.5) nf = 2.5;
            else if (f <= 3.0) nf = 3.0;
            else if (f <= 4.0) nf = 4.0;
            else if (f <= 5.0) nf = 5.0;
            else if (f <= 6.0) nf = 6.0;
            else if (f <= 8.0) nf = 8.0;
            else nf = 10.0;
            top = nf * b * 4.0;
        }

        static string StepFormat(double step)
        {
            step = Math.Abs(step);
            if (step >= 10.0) return "0";
            if (step >= 1.0) return "0.##";
            if (step >= 0.02) return "0.###";
            return "0.####";
        }

        static void PadRange(ref double lo, ref double hi)
        {
            double span = hi - lo;
            if (span < 1e-9)
            {
                double c = lo;
                double d = Math.Max(Math.Abs(c) * 0.05, 0.001);
                lo = c - d;
                hi = c + d;
                return;
            }
            double pad = span * 0.08;
            lo -= pad;
            hi += pad;
        }

        void WindowIndices(out int first, out int end)
        {
            if (samples.Count == 0) { first = 0; end = 0; return; }
            end = Math.Max(0, Math.Min(cursorIdx, samples.Count - 1));
            double tStart = RelAt(end) - windowSec;
            first = end;
            while (first > 0 && RelAt(first - 1) >= tStart - 1e-9) first--;
        }

        void TimeWindow(int end, out double x0, out double x1)
        {
            double tc = RelAt(end);
            x0 = Math.Max(0.0, tc - windowSec);
            x1 = x0 + windowSec;
        }

        // Series selectors (method groups converted to Func<AeroSample,double>).
        double XRel(AeroSample s) { return s.Time - tBase; }
        static double XMach(AeroSample s) { return s.Mach; }
        static double YAoa(AeroSample s) { return s.AoaDeg; }
        static double YSlip(AeroSample s) { return s.SlipDeg; }
        static double YMach(AeroSample s) { return s.Mach; }
        static double YQKpa(AeroSample s) { return s.QPa / 1000.0; }
        static double YCd(AeroSample s) { return s.Cd; }
        static double YCl(AeroSample s) { return s.Cl; }
        static double YCm(AeroSample s) { return s.Cm; }

        static PointF MapPoint(Rectangle plot, double x0, double x1, double y0, double y1, double xv, double yv)
        {
            double u = (xv - x0) / Math.Max(1e-12, x1 - x0);
            double v = (yv - y0) / Math.Max(1e-12, y1 - y0);
            float px = plot.Left + (float)(u * plot.Width);
            float py = plot.Bottom - (float)(v * plot.Height);
            py = Math.Max(plot.Top, Math.Min(plot.Bottom, py));
            return new PointF(px, py);
        }

        static void DrawDashed(Graphics g, int x0, int y0, int x1, int y1, Color c, float w)
        {
            using (var p = new Pen(c, w))
            {
                p.DashStyle = DashStyle.Dash;
                g.DrawLine(p, x0, y0, x1, y1);
            }
        }

        // ----------------------------------------------------------- paint

        protected override void OnPaint(PaintEventArgs e)
        {
            Graphics g = e.Graphics;
            g.SmoothingMode = SmoothingMode.AntiAlias;
            int W = ClientSize.Width, H = ClientSize.Height;
            g.Clear(Bg);
            hits.Clear();
            tBase = samples.Count > 0 ? samples[0].Time : 0.0;
            if (cursorIdx >= samples.Count) cursorIdx = Math.Max(0, samples.Count - 1);
            if (cursorIdx < 0) cursorIdx = 0;
            EnsureGeometry();

            PaintHeader(g, W);
            int kpiY = 54, kpiH = 80;
            PaintKpis(g, kpiY, kpiH);
            int tabY = kpiY + kpiH + 4;
            PaintViewTabs(g, W, tabY);
            int mainTop = tabY + 28;
            int bottomTop = H - 92;
            int mainBottom = bottomTop - 8;
            int rightW = 348, rightX = W - 12 - rightW;
            int leftX = 12, leftW = rightX - 24;
            int chartW = (leftW - 8) / 2;
            int mainH = mainBottom - mainTop;
            if (viewMode == 0)
            {
                Array.Clear(partSortRects, 0, 3);
                int chartH = (mainH - 8) / 2;
                PaintMach(g, new Rectangle(leftX, mainTop, chartW, chartH));
                PaintQ(g, new Rectangle(leftX + chartW + 8, mainTop, chartW, chartH));
                PaintAngles(g, new Rectangle(leftX, mainTop + chartH + 8, chartW, chartH));
                PaintPolar(g, new Rectangle(leftX + chartW + 8, mainTop + chartH + 8, chartW, chartH));
            }
            else if (viewMode == 2)
            {
                Array.Clear(polarTabRects, 0, 3);
                int tableW = (int)(leftW * 0.62);
                PaintPartTable(g, new Rectangle(leftX, mainTop, tableW, mainH));
                PaintSystems(g, new Rectangle(leftX + tableW + 8, mainTop, leftW - tableW - 8, mainH));
            }
            else
            {
                Array.Clear(polarTabRects, 0, 3);
                Array.Clear(partSortRects, 0, 3);
                hits.Remove("flow3d");
                PaintFlow2D(g, new Rectangle(leftX, mainTop, chartW, mainH));
                PaintFlow3D(g, new Rectangle(leftX + chartW + 8, mainTop, chartW, mainH));
            }
            int c1 = 176, c2 = 258;
            int avail = mainH - 16;
            int c3 = avail - c1 - c2;
            if (c3 < 150)
            {
                int deficit = 150 - c3;
                int take2 = Math.Min(deficit, 258 - 216);
                c2 -= take2;
                deficit -= take2;
                if (deficit > 0)
                {
                    int take1 = Math.Min(deficit, 176 - 146);
                    c1 -= take1;
                }
                c3 = avail - c1 - c2;
            }
            PaintVehicle(g, new Rectangle(rightX, mainTop, rightW, c1));
            PaintForces(g, new Rectangle(rightX, mainTop + c1 + 8, rightW, c2));
            PaintSession(g, new Rectangle(rightX, mainTop + c1 + c2 + 16, rightW, c3));
            PaintTimeline(g, W, H, bottomTop);
        }

        void PaintViewTabs(Graphics g, int W, int y)
        {
            string[] labels = { "FLOW  /  2D \u00B7 3D \u6C14\u6D41\u6F14\u793A", "TELEMETRY  /  \u9065\u6D4B\u66F2\u7EBF", "PARTS  /  \u70ED \u00B7 \u7ED3\u6784 \u00B7 \u9010\u4EF6" };
            int[] modes = { 1, 0, 2 };
            int x = 12;
            for (int i = 0; i < 3; i++)
            {
                Size sz = Measure(g, labels[i], 11f, true);
                Rectangle r = new Rectangle(x, y, sz.Width + 24, 24);
                hits["view" + modes[i]] = r;
                bool active = viewMode == modes[i];
                bool hover = hoverKey == "view" + modes[i];
                Color fill = active ? Color.FromArgb(42, Mint) : (hover ? BtnHover : Btn);
                Color border = active ? Color.FromArgb(140, Mint) : Line;
                RoundRect(g, fill, border, r, 5);
                Label(g, labels[i], r.X + 12, r.Y + 5, sz.Width + 2, active ? Mint : (hover ? Ink : Muted), 11f, true);
                x = r.Right + 6;
            }
            if (viewMode == 1)
            {
                x += 8;
                string[] cls = { "TEMP HEAT", "LOAD HEAT", "COMP LOADS" };
                for (int i = 0; i < 3; i++)
                {
                    Size sz = Measure(g, cls[i], 10f, true);
                    Rectangle r = new Rectangle(x, y + 1, sz.Width + 16, 22);
                    hits["color" + i] = r;
                    bool active = colorMode == i;
                    bool hover = hoverKey == "color" + i;
                    Color accent = i == 0 ? Amber : (i == 1 ? Purple : Mint);
                    RoundRect(g, active ? Color.FromArgb(45, accent) : (hover ? BtnHover : Btn), active ? Color.FromArgb(140, accent) : Line, r, 4);
                    Label(g, cls[i], r.X + 8, r.Y + 4, sz.Width + 2, active ? accent : (hover ? Ink : Muted), 10f, true);
                    x = r.Right + 4;
                }
            }
            int hintRight = W - 12 - 348 - 10;
            string hint = viewMode == 1 ? "TAB \u5207\u6362  \u00B7  3D \u62D6\u52A8\u65CB\u8F6C  \u00B7  \u6EDA\u8F6E\u4EC5 TELEMETRY/PARTS" : "TAB \u5207\u6362\u89C6\u56FE  \u00B7  PARTS \u89C6\u56FE\u53EF\u6EDA\u8F6E\u6EDA\u52A8\u9010\u4EF6\u8868";
            if (hintRight - x > 120 && TextWidth(g, hint, 10f, false) < hintRight - x - 8)
                LabelRight(g, hint, hintRight, y + 6, Muted, 10f);
        }

        void DrawButton(Graphics g, string key, Rectangle r, string text, Color accent, bool active)
        {
            bool hover = hoverKey == key;
            Color fill = active ? Color.FromArgb(46, accent) : (hover ? BtnHover : Btn);
            Color border = active ? Color.FromArgb(150, accent) : Line;
            RoundRect(g, fill, border, r, 5);
            Color fg = active ? accent : (hover ? Ink : C(0xc4d4e4));
            Size sz = Measure(g, text, 11.5f, true);
            Label(g, text, r.X + (r.Width - sz.Width) / 2, r.Y + (r.Height - sz.Height) / 2 - 1, sz.Width + 2, fg, 11.5f, true);
        }

        int PaintButtons(Graphics g, int W)
        {
            int comboW = 238, gap = 6, h = 26, y = 10;
            int xCombo = W - 12 - comboW;
            int xTop = xCombo - gap - 62;
            int xOpen = xTop - gap - 92;
            int xLatest = xOpen - gap - 62;
            int xPause = xLatest - gap - 70;
            hits["pause"] = new Rectangle(xPause, y, 70, h);
            hits["latest"] = new Rectangle(xLatest, y, 62, h);
            hits["open"] = new Rectangle(xOpen, y, 92, h);
            hits["top"] = new Rectangle(xTop, y, 62, h);
            hits["session"] = new Rectangle(xCombo, y, comboW, h);
            DrawButton(g, "pause", hits["pause"], paused ? "\u7EE7\u7EED" : "\u51BB\u7ED3", Amber, paused);
            DrawButton(g, "latest", hits["latest"], "\u6700\u65B0", Mint, false);
            DrawButton(g, "open", hits["open"], "\u6253\u5F00\u56DE\u653E", Blue, false);
            DrawButton(g, "top", hits["top"], "\u7F6E\u9876", Mint, TopMost);
            Rectangle sr = hits["session"];
            RoundRect(g, hoverKey == "session" ? BtnHover : Btn, Line, sr, 5);
            string name = string.IsNullOrEmpty(sourcePath) ? "(\u7B49\u5F85\u8BB0\u5F55\u2026)" : Path.GetFileName(sourcePath);
            Label(g, name, sr.X + 10, sr.Y + 6, sr.Width - 30, string.IsNullOrEmpty(sourcePath) ? Muted : Ink, 11f, false);
            LabelRight(g, "\u25BC", sr.Right - 10, sr.Y + 6, Muted, 10f, true);
            return xPause;
        }

        string HeaderCaption(string st)
        {
            if (st == "LIVE")
            {
                double age = FreshAgeSec();
                return "\u81EA\u52A8\u8DDF\u968F\u6700\u65B0\u8BB0\u5F55  \u00B7  " + (age >= 0 ? age.ToString("0.0", Inv) + " s \u524D\u66F4\u65B0" : "\u5DF2\u8FDE\u63A5");
            }
            if (st == "PAUSED") return "\u5DF2\u51BB\u7ED3\u753B\u9762  \u00B7  \u540E\u53F0\u7EE7\u7EED\u8BFB\u53D6\u65B0\u6837\u672C";
            if (st == "HISTORY") return "\u5386\u53F2\u56DE\u653E  \u00B7  \u70B9\u51FB\u300C\u6700\u65B0\u300D\u8FD4\u56DE\u5B9E\u65F6";
            if (st == "IDLE")
            {
                double age = FreshAgeSec();
                return age >= 0 ? "\u7B49\u5F85\u65B0\u6837\u672C  \u00B7  \u6587\u4EF6 " + age.ToString("0", Inv) + " s \u672A\u66F4\u65B0" : "\u7B49\u5F85\u65B0\u6837\u672C";
            }
            return "\u7B49\u5F85\u6E38\u620F\u5199\u5165 flight-aero-*.csv\u2026";
        }

        void PaintHeader(Graphics g, int W)
        {
            int bx = PaintButtons(g, W);
            string title = "AERO MONITOR";
            Label(g, title, 16, 12, 240, Mint, 20f, true);
            int tx = 16 + TextWidth(g, title, 20f, true) + 10;
            string sub = "/  FLIGHT AERODYNAMICS MONITOR";
            Label(g, sub, tx, 19, 260, Muted, 11.5f, false);
            tx += TextWidth(g, sub, 11.5f, false) + 18;
            string st = StateKey();
            Color sc = StateColor(st);
            int ptw = TextWidth(g, st, 11f, true);
            int pw = ptw + 30, ph = 24;
            Rectangle pr = new Rectangle(tx, 11, pw, ph);
            RoundRect(g, Color.FromArgb(36, sc), Color.FromArgb(110, sc), pr, 5);
            bool blink = ((DateTime.UtcNow.Millisecond / 500) % 2) == 0;
            Color dot = st == "LIVE" ? (blink ? Mint : Color.FromArgb(90, Mint)) : sc;
            using (var b = new SolidBrush(dot)) g.FillEllipse(b, pr.X + 9, pr.Y + 8, 8, 8);
            Label(g, st, pr.X + 21, pr.Y + 4, ptw + 2, sc, 11f, true);
            int cx = pr.Right + 12;
            int right = bx - 10;
            AeroSample cur = CurSample();
            string alarmText = cur != null ? AlarmSummary(cur) : "";
            if (alarmText.Length > 0)
            {
                int aw = Math.Min(260, TextWidth(g, alarmText, 10.5f, true) + 20);
                int sev = WorstAlarmSeverity(cur);
                Color ac = sev >= 2 ? Pink : Amber;
                Rectangle ar = new Rectangle(right - aw, pr.Y, aw, ph);
                RoundRect(g, Color.FromArgb(48, ac), Color.FromArgb(150, ac), ar, 5);
                Label(g, alarmText, ar.X + 10, ar.Y + 4, aw - 16, ac, 10.5f, true);
                right = ar.X - 8;
            }
            int cw = right - cx;
            if (cw > 30) Label(g, HeaderCaption(st), cx, 16, cw, st == "PAUSED" ? Amber : Muted, 11f, false);
        }

        void PaintKpis(Graphics g, int y, int h)
        {
            int W = ClientSize.Width;
            int gap = 8, margin = 12;
            int cw = (W - margin * 2 - gap * 5) / 6;
            AeroSample s = CurSample();
            string[] titles = { "MACH", "DYNAMIC PRESSURE", "ANGLE OF ATTACK", "AERO LOAD", "DRAG COEFF  Cd", "MASS" };
            Color[] colors = { Blue, Amber, Mint, Pink, Purple, Ink };
            for (int i = 0; i < 6; i++)
            {
                int x = margin + i * (cw + gap);
                Box(g, Card, x, y, cw, h);
                Label(g, titles[i], x + 12, y + 8, cw - 22, Muted, 10.5f, true);
                string val = "\u2014", unit = "", sub = "\u7B49\u5F85\u6570\u636E";
                if (s != null)
                {
                    switch (i)
                    {
                        case 0:
                            val = s.Mach.ToString("0.000", Inv); unit = "Mach";
                            sub = "speed " + s.Speed.ToString("0.0", Inv) + " m/s";
                            break;
                        case 1:
                            val = (s.QPa / 1000.0).ToString(s.QPa < 10000.0 ? "0.00" : "0.0", Inv); unit = "kPa";
                            sub = s.Density.ToString("0.0000", Inv) + " kg/m\u00B3";
                            break;
                        case 2:
                            val = FmtSigned(s.AoaDeg, "0.00") + "\u00B0"; unit = "";
                            sub = "slip " + FmtSigned(s.SlipDeg, "0.00") + "\u00B0";
                            break;
                        case 3:
                            val = FmtKN(s.LoadN); unit = "kN";
                            sub = "D " + FmtKN(s.DragN) + " \u00B7 L " + FmtKN(s.LiftN) + " kN";
                            break;
                        case 4:
                            val = s.Cd.ToString("0.0000", Inv); unit = "";
                            sub = "Cl " + FmtSigned(s.Cl, "0.000") + " \u00B7 Cm " + FmtSigned(s.Cm, "0.000");
                            break;
                        case 5:
                            val = (s.MassKg / 1000.0).ToString("0.0", Inv); unit = "t";
                            sub = "fuel " + (s.FuelKg / 1000.0).ToString("0.0", Inv) + " t \u00B7 " + (s.Throttle * 100.0).ToString("0", Inv) + "%";
                            break;
                    }
                }
                Color vc = s != null ? colors[i] : Muted;
                Label(g, val, x + 12, y + 25, cw - 22, vc, 22f, true);
                if (unit != "" && s != null)
                {
                    int vw = TextWidth(g, val, 22f, true);
                    Label(g, unit, x + 12 + vw + 6, y + 36, 50, Muted, 11f, true);
                }
                Label(g, sub, x + 12, y + 59, cw - 20, Muted, 10.5f);
            }
        }

        Rectangle ChartFrame(Graphics g, Rectangle r, string title, out int titleRight)
        {
            Box(g, Card, r);
            Label(g, title, r.X + 14, r.Y + 10, r.Width - 40, Ink, 13f, true);
            titleRight = r.X + 14 + TextWidth(g, title, 13f, true);
            return new Rectangle(r.X + 54, r.Y + 42, r.Width - 54 - 18, r.Height - 42 - 28);
        }

        // Draws right-aligned legend parts, dropping lower-priority trailing parts
        // when the chart title leaves too little room (narrow window).
        int LegendRoom(Rectangle r, int titleRight)
        {
            return r.Right - 14 - (titleRight + 14);
        }

        int LegendWidth(Graphics g, params string[] texts)
        {
            int w = 0;
            foreach (string s in texts) w += TextWidth(g, s, 12f, true) + 12;
            return w;
        }

        void EmptyChart(Graphics g, Rectangle plot)
        {
            Label(g, "\u7B49\u5F85\u98DE\u884C\u6570\u636E\u2026", plot.X, plot.Y + plot.Height / 2 - 10, plot.Width, Muted, 12f, false, TextFormatFlags.HorizontalCenter);
        }

        void DrawYAxis(Graphics g, Rectangle plot, double lo, double hi, string fmt)
        {
            for (int i = 0; i <= 4; i++)
            {
                double v = lo + (hi - lo) * i / 4.0;
                if (Math.Abs(v) < 1e-12) v = 0.0;
                int y = plot.Bottom - (int)Math.Round(plot.Height * i / 4.0);
                Box(g, GridLine, plot.Left, y, plot.Width, 1);
                string s = v.ToString(fmt, Inv);
                Size sz = Measure(g, s, 10f, false);
                Label(g, s, plot.Left - 8 - sz.Width, y - 7, sz.Width + 2, Muted, 10f);
            }
        }

        void DrawTimeAxis(Graphics g, Rectangle plot, double x0, double x1)
        {
            string fmt = (x1 - x0) >= 30.0 ? "0" : "0.##";
            for (int i = 0; i <= 4; i++)
            {
                double v = x0 + (x1 - x0) * i / 4.0;
                if (Math.Abs(v) < 1e-12) v = 0.0;
                int x = plot.Left + (int)Math.Round(plot.Width * i / 4.0);
                Box(g, GridLine, x, plot.Top, 1, plot.Height);
                string s = v.ToString(fmt, Inv) + " s";
                Size sz = Measure(g, s, 10f, false);
                if (i == 0) Label(g, s, x, plot.Bottom + 7, sz.Width + 4, Muted, 10f);
                else if (i == 4) Label(g, s, x - sz.Width, plot.Bottom + 7, sz.Width + 2, Muted, 10f);
                else Label(g, s, x - sz.Width / 2, plot.Bottom + 7, sz.Width + 4, Muted, 10f);
            }
        }

        void DrawValueXAxis(Graphics g, Rectangle plot, double lo, double hi, string fmt)
        {
            for (int i = 0; i <= 4; i++)
            {
                double v = lo + (hi - lo) * i / 4.0;
                if (Math.Abs(v) < 1e-12) v = 0.0;
                int x = plot.Left + (int)Math.Round(plot.Width * i / 4.0);
                Box(g, GridLine, x, plot.Top, 1, plot.Height);
                string s = v.ToString(fmt, Inv);
                Size sz = Measure(g, s, 10f, false);
                if (i == 0) Label(g, s, x, plot.Bottom + 6, sz.Width + 4, Muted, 10f);
                else if (i == 4) Label(g, s, x - sz.Width, plot.Bottom + 6, sz.Width + 2, Muted, 10f);
                else Label(g, s, x - sz.Width / 2, plot.Bottom + 6, sz.Width + 4, Muted, 10f);
            }
        }

        void PlotLine(Graphics g, Rectangle plot, int first, int end, double x0, double x1, double y0, double y1,
            Func<AeroSample, double> xf, Func<AeroSample, double> yf, Color color, float penW, bool fill, double fillBase)
        {
            if (samples.Count == 0) return;
            first = Math.Max(0, Math.Min(first, samples.Count - 1));
            end = Math.Max(first, Math.Min(end, samples.Count - 1));
            int count = end - first + 1;
            int maxPts = Math.Max(64, plot.Width * 2);
            int step = Math.Max(1, count / maxPts);
            var pts = new List<PointF>();
            int lastAdded = -1;
            for (int i = first; i <= end; i += step)
            {
                AeroSample s = samples[i];
                pts.Add(MapPoint(plot, x0, x1, y0, y1, xf(s), yf(s)));
                lastAdded = i;
            }
            if (lastAdded != end)
            {
                AeroSample s = samples[end];
                pts.Add(MapPoint(plot, x0, x1, y0, y1, xf(s), yf(s)));
            }
            if (pts.Count == 0) return;
            GraphicsState st = g.Save();
            g.SetClip(plot);
            if (fill && pts.Count >= 2)
            {
                double u = (fillBase - y0) / Math.Max(1e-12, y1 - y0);
                float baseY = (float)Math.Max(plot.Top, Math.Min(plot.Bottom, plot.Bottom - u * plot.Height));
                var poly = new List<PointF>(pts);
                poly.Add(new PointF(pts[pts.Count - 1].X, baseY));
                poly.Add(new PointF(pts[0].X, baseY));
                using (var b = new SolidBrush(Color.FromArgb(32, color))) g.FillPolygon(b, poly.ToArray());
            }
            if (pts.Count >= 2)
            {
                using (var pen = new Pen(color, penW))
                {
                    pen.LineJoin = LineJoin.Round;
                    g.DrawLines(pen, pts.ToArray());
                }
            }
            PointF last = pts[pts.Count - 1];
            using (var b = new SolidBrush(color)) g.FillEllipse(b, last.X - 3.4f, last.Y - 3.4f, 6.8f, 6.8f);
            using (var b = new SolidBrush(Card)) g.FillEllipse(b, last.X - 1.3f, last.Y - 1.3f, 2.6f, 2.6f);
            g.Restore(st);
        }

        void PaintMach(Graphics g, Rectangle r)
        {
            int titleRight;
            Rectangle plot = ChartFrame(g, r, "MACH  /  \u9A6C\u8D6B\u6570", out titleRight);
            AeroSample cur = CurSample();
            if (cur == null) { EmptyChart(g, plot); return; }
            int first, end;
            WindowIndices(out first, out end);
            double wMax = 0.0;
            for (int i = first; i <= end; i++) wMax = Math.Max(wMax, samples[i].Mach);
            double hi;
            NiceTop(Math.Max(Math.Max(wMax, cur.Mach) * 1.08, 1.12), out hi);
            double x0, x1;
            TimeWindow(end, out x0, out x1);
            DrawYAxis(g, plot, 0.0, hi, StepFormat(hi / 4.0));
            DrawTimeAxis(g, plot, x0, x1);
            if (hi >= 1.0)
            {
                int y1 = plot.Bottom - (int)Math.Round(plot.Height * 1.0 / hi);
                DrawDashed(g, plot.Left, y1, plot.Right, y1, Color.FromArgb(150, Pink), 1f);
                Label(g, "M 1.0", plot.Right - 44, y1 - 16, 42, Pink, 10f, true);
            }
            PlotLine(g, plot, first, end, x0, x1, 0.0, hi, XRel, YMach, Blue, 2.2f, true, 0.0);
            int rr = r.Right - 14, ry = r.Y + 11;
            string legNow = "M " + cur.Mach.ToString("0.000", Inv);
            string legMax = "MAX " + maxMachVal.ToString("0.00", Inv);
            int room = LegendRoom(r, titleRight);
            if (LegendWidth(g, legNow, legMax) <= room) rr = DrawRightText(g, legMax, rr, ry, Muted, 11f, false);
            if (TextWidth(g, legNow, 12f, true) <= room) DrawRightText(g, legNow, rr, ry, Blue, 12f, true);
        }

        void PaintQ(Graphics g, Rectangle r)
        {
            int titleRight;
            Rectangle plot = ChartFrame(g, r, "DYN PRESS  /  \u52A8\u538B q", out titleRight);
            AeroSample cur = CurSample();
            if (cur == null) { EmptyChart(g, plot); return; }
            int first, end;
            WindowIndices(out first, out end);
            double wMax = 0.0;
            for (int i = first; i <= end; i++) wMax = Math.Max(wMax, samples[i].QPa / 1000.0);
            double hi;
            NiceTop(Math.Max(Math.Max(wMax, cur.QPa / 1000.0) * 1.1, 0.2), out hi);
            double x0, x1;
            TimeWindow(end, out x0, out x1);
            DrawYAxis(g, plot, 0.0, hi, StepFormat(hi / 4.0));
            DrawTimeAxis(g, plot, x0, x1);
            PlotLine(g, plot, first, end, x0, x1, 0.0, hi, XRel, YQKpa, Amber, 2.2f, true, 0.0);
            if (maxQIdx >= first && maxQIdx <= end)
            {
                PointF p = MapPoint(plot, x0, x1, 0.0, hi, RelAt(maxQIdx), samples[maxQIdx].QPa / 1000.0);
                using (var b = new SolidBrush(Amber))
                {
                    g.FillPolygon(b, new PointF[]
                    {
                        new PointF(p.X, p.Y - 6f), new PointF(p.X - 5f, p.Y - 14f), new PointF(p.X + 5f, p.Y - 14f)
                    });
                }
                string txt = "MAX Q " + (maxQVal / 1000.0).ToString("0.00", Inv) + " kPa";
                int tw = TextWidth(g, txt, 10.5f, true);
                int tx = (int)p.X + 8;
                if (tx + tw > plot.Right - 4) tx = (int)p.X - tw - 8;
                int ty = (int)p.Y - 32;
                if (ty < plot.Top + 2) ty = (int)p.Y + 6;
                Label(g, txt, tx, ty, tw + 4, Amber, 10.5f, true);
            }
            int rr = r.Right - 14, ry = r.Y + 11;
            string legNow = "q " + (cur.QPa / 1000.0).ToString("0.00", Inv) + " kPa";
            string legMax = "MAX " + (maxQVal / 1000.0).ToString("0.00", Inv) + " kPa";
            int room = LegendRoom(r, titleRight);
            if (LegendWidth(g, legNow, legMax) <= room) rr = DrawRightText(g, legMax, rr, ry, Muted, 11f, false);
            if (TextWidth(g, legNow, 12f, true) <= room) DrawRightText(g, legNow, rr, ry, Amber, 12f, true);
        }

        void PaintAngles(Graphics g, Rectangle r)
        {
            int titleRight;
            Rectangle plot = ChartFrame(g, r, "AoA / SLIP  /  \u653B\u89D2\u4E0E\u4FA7\u6ED1", out titleRight);
            AeroSample cur = CurSample();
            if (cur == null) { EmptyChart(g, plot); return; }
            int first, end;
            WindowIndices(out first, out end);
            double m = 5.0;
            for (int i = first; i <= end; i++)
            {
                m = Math.Max(m, Math.Abs(samples[i].AoaDeg));
                m = Math.Max(m, Math.Abs(samples[i].SlipDeg));
            }
            double hi;
            NiceTop(m * 1.1, out hi);
            if (hi < 5.0) hi = 5.0;
            double x0, x1;
            TimeWindow(end, out x0, out x1);
            DrawYAxis(g, plot, -hi, hi, StepFormat(hi / 2.0));
            DrawTimeAxis(g, plot, x0, x1);
            int yz = plot.Bottom - (int)Math.Round(plot.Height * 0.5);
            Box(g, Line, plot.Left, yz, plot.Width, 1);
            PlotLine(g, plot, first, end, x0, x1, -hi, hi, XRel, YSlip, Pink, 1.7f, false, 0.0);
            PlotLine(g, plot, first, end, x0, x1, -hi, hi, XRel, YAoa, Mint, 2.2f, true, 0.0);
            int rr = r.Right - 14, ry = r.Y + 11;
            string legA = "AoA " + FmtSigned(cur.AoaDeg, "0.00") + "\u00B0";
            string legS = "SLIP " + FmtSigned(cur.SlipDeg, "0.00") + "\u00B0";
            string legAc = "AoA " + FmtSigned(cur.AoaDeg, "0.0") + "\u00B0";
            string legSc = "SLIP " + FmtSigned(cur.SlipDeg, "0.0") + "\u00B0";
            int room = LegendRoom(r, titleRight);
            if (LegendWidth(g, legA, legS) <= room)
            {
                rr = DrawRightText(g, legS, rr, ry, Pink, 11.5f, true);
                DrawRightText(g, legA, rr, ry, Mint, 11.5f, true);
            }
            else if (LegendWidth(g, legAc, legSc) <= room)
            {
                rr = DrawRightText(g, legSc, rr, ry, Pink, 11.5f, true);
                DrawRightText(g, legAc, rr, ry, Mint, 11.5f, true);
            }
            else if (TextWidth(g, legAc, 11.5f, true) <= room)
            {
                DrawRightText(g, legAc, rr, ry, Mint, 11.5f, true);
            }
        }

        void PaintPolar(Graphics g, Rectangle r)
        {
            string polarTitle = "POLAR  /  \u6781\u7EBF";
            int titleRight;
            Rectangle plot = ChartFrame(g, r, polarTitle, out titleRight);
            AeroSample cur = CurSample();
            string[] tabs = { "Cd\u2013Mach", "Cl\u2013AoA", "Cm\u2013AoA" };
            int tx = titleRight + 14;
            for (int i = 0; i < 3; i++)
            {
                Size sz = Measure(g, tabs[i], 11f, i == polarMode);
                Rectangle tr = new Rectangle(tx, r.Y + 8, sz.Width + 10, 24);
                polarTabRects[i] = tr;
                bool active = i == polarMode;
                Color c = active ? Mint : (hoverPolar == i ? Ink : Muted);
                Label(g, tabs[i], tx + 5, r.Y + 11, sz.Width + 4, c, 11f, active);
                if (active) Box(g, Mint, tx + 3, r.Y + 30, sz.Width + 2, 2);
                tx += sz.Width + 14;
            }
            if (cur == null)
            {
                Array.Clear(polarTabRects, 0, 3);
                EmptyChart(g, plot);
                return;
            }
            int first, end;
            WindowIndices(out first, out end);
            Func<AeroSample, double> xf, yf;
            Color col;
            string xname, yname, ytag;
            if (polarMode == 0) { xf = XMach; yf = YCd; col = Blue; xname = "MACH"; yname = "Cd"; ytag = cur.Cd.ToString("0.0000", Inv); }
            else if (polarMode == 1) { xf = YAoa; yf = YCl; col = Mint; xname = "AoA deg"; yname = "Cl"; ytag = FmtSigned(cur.Cl, "0.0000"); }
            else { xf = YAoa; yf = YCm; col = Purple; xname = "AoA deg"; yname = "Cm"; ytag = FmtSigned(cur.Cm, "0.0000"); }
            double xmin = double.MaxValue, xmax = double.MinValue, ymin = double.MaxValue, ymax = double.MinValue;
            for (int i = first; i <= end; i++)
            {
                double xv = xf(samples[i]), yv = yf(samples[i]);
                xmin = Math.Min(xmin, xv); xmax = Math.Max(xmax, xv);
                ymin = Math.Min(ymin, yv); ymax = Math.Max(ymax, yv);
            }
            PadRange(ref xmin, ref xmax);
            PadRange(ref ymin, ref ymax);
            DrawYAxis(g, plot, ymin, ymax, StepFormat((ymax - ymin) / 4.0));
            DrawValueXAxis(g, plot, xmin, xmax, StepFormat((xmax - xmin) / 4.0));
            if (ymin < 0 && ymax > 0)
            {
                int yz = plot.Bottom - (int)Math.Round(plot.Height * (0.0 - ymin) / (ymax - ymin));
                DrawDashed(g, plot.Left, yz, plot.Right, yz, Color.FromArgb(130, Muted), 1f);
            }
            if (xmin < 0 && xmax > 0)
            {
                int xz = plot.Left + (int)Math.Round(plot.Width * (0.0 - xmin) / (xmax - xmin));
                DrawDashed(g, xz, plot.Top, xz, plot.Bottom, Color.FromArgb(130, Muted), 1f);
            }
            PlotLine(g, plot, first, end, xmin, xmax, ymin, ymax, xf, yf, col, 2.0f, false, ymin);
            int rr = r.Right - 14, ry = r.Y + 11;
            int room = r.Right - 14 - (tx + 8);
            string legXY = "x " + xname + "  y " + yname;
            string legVal = yname + " " + ytag;
            if (LegendWidth(g, legVal, legXY) <= room)
            {
                rr = DrawRightText(g, legXY, rr, ry, Muted, 10f, false);
                DrawRightText(g, legVal, rr, ry, col, 11.5f, true);
            }
            else if (TextWidth(g, legVal, 11.5f, true) <= room)
            {
                DrawRightText(g, legVal, rr, ry, col, 11.5f, true);
            }
        }

        void KV(Graphics g, string key, string val, int x, int y, int w, int kw = 86, Color? vc = null, float px = 12f)
        {
            Label(g, key, x, y + 1, kw - 4, Muted, 10.5f, true);
            Label(g, val, x + kw, y, w - kw, vc ?? Ink, px, false);
        }

        void Meter(Graphics g, int x, int y, int w, int h, double frac, Color fill)
        {
            if (w <= 0 || h <= 0) return;
            frac = Math.Max(0.0, Math.Min(1.0, frac));
            Box(g, GridLine, x, y, w, h);
            int fw = (int)Math.Round(w * frac);
            if (fw > 0) Box(g, fill, x, y, Math.Min(w, fw), h);
        }

        bool SysLine(Graphics g, ref int y, int bottom, int lineH, string key, string val, int x, int w, Color? vc = null, int kw = 74, float px = 11f)
        {
            if (y + lineH > bottom) return false;
            KV(g, key, val, x, y, w, kw, vc, px);
            y += lineH;
            return true;
        }

        bool SysSection(Graphics g, ref int y, int bottom, int lineH, string title, int x, int w, Color col)
        {
            if (y + lineH + 2 > bottom) return false;
            y += 2;
            Label(g, title, x, y, w, col, 10.5f, true);
            y += lineH - 2;
            Box(g, GridLine, x, y - 2, w, 1);
            return true;
        }

        bool SysBar(Graphics g, ref int y, int bottom, int lineH, int x, int w, double frac, Color col)
        {
            if (y + 8 > bottom) return false;
            Meter(g, x, y + 2, w, 5, frac, col);
            y += 8;
            return true;
        }

        void PaintVehicle(Graphics g, Rectangle r)
        {
            Box(g, Card, r);
            AeroSample s = CurSample();
            Label(g, "VEHICLE / \u98DE\u884C\u5668\u4E0E\u73AF\u5883", r.X + 14, r.Y + 10, r.Width - 130, Ink, 13f, true);
            if (s == null)
            {
                Label(g, "\u7B49\u5F85\u98DE\u884C\u6570\u636E\u2026", r.X + 14, r.Y + 44, r.Width - 28, Muted, 12f);
                return;
            }
            LabelRight(g, s.Body, r.Right - 14, r.Y + 11, Amber, 11.5f, true);
            TelemetrySample link = TelemetryFor(s);
            int x = r.X + 14, w = r.Width - 28;
            bool compact = r.Height < 166;
            int dy = compact ? 19 : 22;
            int y = r.Y + (compact ? 30 : 37);
            int bottom = r.Bottom - 2;
            if (y + 17 > bottom) return;
            KV(g, "VESSEL", s.Vessel + "  \u00B7  " + ShortGuid(s.Guid), x, y, w, 86, null, 11.5f); y += dy;
            if (y + 17 > bottom) return;
            KV(g, "STAGE", (s.Stage + 1).ToString(Inv) + "   \u00B7   sim T+ " + RelAt(cursorIdx).ToString("0.00", Inv) + " s", x, y, w, 86, null, 11.5f); y += dy;
            if (y + 17 > bottom) return;
            string vzText = "\u2014";
            if (s.HasOrbit) vzText = FmtSigned(s.VerticalMps, "0.0") + " m/s";
            else if (link != null) vzText = FmtSigned(link.VerticalMps, "0.0") + " m/s (link)";
            KV(g, "ALTITUDE", (s.AltM / 1000.0).ToString("0.000", Inv) + " km  \u00B7  vz " + vzText, x, y, w, 86, Blue, 11.5f); y += dy;
            if (y + 17 > bottom) return;
            KV(g, "ATMOSPHERE", "\u03C1 " + s.Density.ToString("0.0000", Inv) + " kg/m\u00B3  \u00B7  p " + (s.Pressure / 1000.0).ToString("0.00", Inv) + " kPa  \u00B7  T " + s.TempK.ToString("0.0", Inv) + " K", x, y, w, 86, null, 11f); y += dy;
            if (y + 17 > bottom) return;
            string orbitText = "\u2014";
            if (s.HasOrbit)
            {
                if (s.OrbitBound)
                {
                    orbitText = "apo " + (s.ApoM / 1000.0).ToString("0.0", Inv) + " / peri " + (s.PeriM / 1000.0).ToString("0.0", Inv) + " km  \u00B7  i " + s.IncDeg.ToString("0.0", Inv) + "\u00B0";
                }
                else orbitText = "UNBOUND / ESCAPE";
            }
            else if (link != null && link.Bound)
            {
                orbitText = "apo " + (link.ApoM / 1000.0).ToString("0.0", Inv) + " / peri " + (link.PeriM / 1000.0).ToString("0.0", Inv) + " km (link)";
            }
            KV(g, "ORBIT", orbitText, x, y, w, 86, s.OrbitBound || (link != null && link.Bound) ? Mint : Muted, 11f); y += dy;
            if (y + 17 > bottom) return;
            KV(g, "PROPULSION", "thrust " + FmtKN(s.ThrustN) + " kN  \u00B7  thr " + (s.Throttle * 100.0).ToString("0", Inv) + "%", x, y, w, 86, Amber, 11.5f);
        }

        void ForceCell(Graphics g, string name, string value, string unit, int x, int y, int w, Color color)
        {
            Label(g, name, x, y, w, Muted, 10f, true);
            Label(g, value, x, y + 13, w - 36, color, 17f, true);
            int vw = TextWidth(g, value, 17f, true);
            Label(g, unit, x + Math.Min(vw + 5, w - 34), y + 20, 34, Muted, 10.5f, true);
        }

        void ForceCoeff(Graphics g, string name, string value, int x, int y, int w, Color color)
        {
            Label(g, name, x, y + 1, 26, Muted, 11f, true);
            Label(g, value, x + 26, y, w - 26, color, 13f, true);
        }

        void PaintForces(Graphics g, Rectangle r)
        {
            Box(g, Card, r);
            AeroSample s = CurSample();
            Label(g, "AERO FORCES / \u6C14\u52A8\u8F7D\u8377", r.X + 14, r.Y + 10, r.Width - 130, Ink, 13f, true);
            if (s == null)
            {
                Label(g, "\u7B49\u5F85\u98DE\u884C\u6570\u636E\u2026", r.X + 14, r.Y + 44, r.Width - 28, Muted, 12f);
                return;
            }
            string tag;
            Color tc;
            if (s.Limited)
            {
                tag = s.HasRawLoads ? "12 G / " + (100 * s.AppliedScale).ToString("0.#", Inv) + "% APPLIED" : "12 G LIMITER";
                tc = Pink;
            }
            else if (s.QPa <= 0.5) { tag = "VACUUM"; tc = Muted; }
            else { tag = "NOMINAL"; tc = Mint; }
            int ptw = TextWidth(g, tag, 10f, true);
            int pw = ptw + 18;
            Rectangle pr = new Rectangle(r.Right - 14 - pw, r.Y + 10, pw, 20);
            RoundRect(g, Color.FromArgb(40, tc), Color.FromArgb(120, tc), pr, 4);
            Label(g, tag, pr.X + 9, pr.Y + 3, ptw + 2, tc, 10f, true);

            int x = r.X + 16, w = r.Width - 32;
            int half = w / 2;
            bool compact = r.Height < 232;
            int y = r.Y + (compact ? 32 : 36);
            int bottom = r.Bottom - 3;
            ForceCell(g, "DRAG", FmtKN(s.DragN), "kN", x, y, half - 8, Amber);
            ForceCell(g, "LIFT", FmtKN(s.LiftN), "kN", x + half, y, half - 8, Mint);
            y += compact ? 30 : 34;
            ForceCell(g, "INDUCED DRAG", FmtKN(s.InducedDragN), "kN", x, y, half - 8, Ink);
            ForceCell(g, "LOAD", FmtKN(s.LoadN), "kN", x + half, y, half - 8, Pink);
            y += compact ? 27 : 31;
            Label(g, "TORQUE", x, y + 2, 60, Muted, 10.5f, true);
            Label(g, "X " + FmtSigned(s.TorqueX / 1000.0, "0.0") + "   Y " + FmtSigned(s.TorqueY / 1000.0, "0.0") + "   Z " + FmtSigned(s.TorqueZ / 1000.0, "0.0") + " kN\u00B7m",
                x + 64, y, w - 64, Ink, 11.5f);
            y += 21;
            Box(g, GridLine, x, y, w, 1);
            y += 8;
            int cw = w / 3;
            ForceCoeff(g, "Cd", FmtSigned(s.Cd, "0.0000"), x, y, cw, Blue);
            ForceCoeff(g, "Cl", FmtSigned(s.Cl, "0.0000"), x + cw, y, cw, Mint);
            ForceCoeff(g, "Cm", FmtSigned(s.Cm, "0.0000"), x + cw * 2, y, cw, Purple);
            y += compact ? 23 : 25;

            // Extension 1: compact thermal and structural readouts are always visible.
            double ratio = CriticalRatio(s);
            string thermalText = "\u2014";
            Color thermalCol = Muted;
            if (s.HasThermal)
            {
                thermalText = "crit " + s.CriticalK.ToString("0", Inv) + "/" + s.CriticalLimitK.ToString("0", Inv) + " K  \u00B7  q " + FmtFlux(s.PeakFluxWm2);
                thermalCol = (s.ChuteTooHot || ratio >= 0.95) ? Pink : (ratio >= 0.75 ? Amber : Ink);
            }
            if (y + 16 <= bottom) { KV(g, "THERMAL", thermalText, x, y, w, 66, thermalCol, 11f); y += compact ? 18 : 19; }
            string shieldText = "\u2014";
            if (s.HasThermal)
            {
                shieldText = "sh " + s.HottestShieldK.ToString("0", Inv) + " K  \u00B7  abl " + (s.AblatorFraction * 100.0).ToString("0", Inv) + "%  \u00B7  loss " +
                    s.TotalLossKg.ToString("0.0", Inv) + " kg  \u00B7  cov " + (s.ShieldCoverage * 100.0).ToString("0", Inv) + "%";
            }
            if (y + 16 <= bottom) { KV(g, "SHIELD", shieldText, x, y, w, 66, s.HasThermal ? Amber : Muted, 11f); y += compact ? 18 : 19; }
            string structText = "\u2014";
            Color structCol = Muted;
            if (s.HasStructure)
            {
                structText = "util " + (s.JointUtilization * 100.0).ToString("0", Inv) + "%  \u00B7  min " + FmtForceShort(s.MinJointStrengthN) + "  \u00B7  dmg " + s.DamagedJointCount.ToString(Inv);
                structCol = (s.JointUtilization >= 1.0) ? Pink : ((s.JointUtilization >= 0.75 || s.DamagedJointCount > 0) ? Amber : Ink);
            }
            if (y + 16 <= bottom) { KV(g, "STRUCT", structText, x, y, w, 66, structCol, 11f); y += compact ? 18 : 19; }

            if (y + 16 <= bottom)
            {
                KV(g, "REF", "S " + s.RefArea.ToString("0.###", Inv) + " m\u00B2   \u00B7   D " + s.RefDiameter.ToString("0.###", Inv) + " m", x, y, w, 48, null, 11.5f);
                y += 20;
            }
            if (y + 16 <= bottom)
            {
                KV(g, "CP LOCAL", "x " + FmtSigned(s.CpX, "0.00") + "   y " + FmtSigned(s.CpY, "0.00") + "   z " + FmtSigned(s.CpZ, "0.00") + " m", x, y, w, 70, null, 11f);
            }
        }

        void PaintSession(Graphics g, Rectangle r)
        {
            Box(g, Card, r);
            string st = StateKey();
            Color sc = StateColor(st);
            Label(g, "SESSION / \u8BB0\u5F55\u4E0E\u7EDF\u8BA1", r.X + 14, r.Y + 10, r.Width - 130, Ink, 13f, true);
            int ptw = TextWidth(g, st, 10f, true);
            int pw = ptw + 18;
            Rectangle pr = new Rectangle(r.Right - 14 - pw, r.Y + 10, pw, 20);
            RoundRect(g, Color.FromArgb(40, sc), Color.FromArgb(120, sc), pr, 4);
            Label(g, st, pr.X + 9, pr.Y + 3, ptw + 2, sc, 10f, true);

            int x = r.X + 14, w = r.Width - 28, bottom = r.Bottom - 2;
            int y = r.Y + (r.Height < 166 ? 32 : 36);
            string fileName = string.IsNullOrEmpty(sourcePath) ? "(\u6682\u65E0\u8BB0\u5F55)" : Path.GetFileName(sourcePath);
            KV(g, "FILE", fileName, x, y, w, 46, Muted);
            y += r.Height < 166 ? 18 : 20;
            double dur = SessionDuration();
            double hz = dur > 1e-6 && samples.Count > 1 ? (samples.Count - 1) / dur : 0.0;
            string meta = samples.Count == 0
                ? "\u7B49\u5F85\u6E38\u620F\u5199\u5165 flight-aero-*.csv"
                : "ROWS " + samples.Count.ToString("N0", Inv) + "  \u00B7  skipped " + skipped + "  \u00B7  " + dur.ToString("0.0", Inv) + " s  \u00B7  " + hz.ToString("0.0", Inv) + " Hz";
            if (y + 14 <= bottom) Label(g, meta, x, y, w, Muted, 10.5f);
            y += r.Height < 166 ? 18 : 22;
            Box(g, GridLine, x, y, w, 1);
            y += 8;
            if (samples.Count == 0) return;
            int dy = r.Height < 166 ? 18 : 20;
            if (y + 16 > bottom) return;
            KV(g, "MAX MACH", maxMachVal.ToString("0.000", Inv) + "  @ T+" + RelAt(maxMachIdx).ToString("0.0", Inv) + " s   (" + (samples[maxMachIdx].AltM / 1000.0).ToString("0.0", Inv) + " km)", x, y, w, 74, Blue);
            y += dy;
            if (y + 16 > bottom) return;
            KV(g, "MAX Q", (maxQVal / 1000.0).ToString("0.00", Inv) + " kPa  @ T+" + RelAt(maxQIdx).ToString("0.0", Inv) + " s   (" + (samples[maxQIdx].AltM / 1000.0).ToString("0.0", Inv) + " km)", x, y, w, 74, Amber);
            y += dy;
            if (y + 16 > bottom) return;
            KV(g, "MAX LOAD", FmtKN(maxLoadVal) + " kN   \u00B7   PEAK ALT " + (maxAltVal / 1000.0).ToString("0.0", Inv) + " km", x, y, w, 74, Pink);
            y += dy;
            if (y + 16 > bottom) return;
            double age = FreshAgeSec();
            string ageText = age < 0 ? "\u2014" : age.ToString("0.0", Inv) + " s ago";
            KV(g, "LIMITER", limitedCount.ToString("N0", Inv) + " rows   \u00B7   last write " + ageText, x, y, w, 74, limitedCount > 0 ? Pink : Muted);
        }

        void PaintPartTable(Graphics g, Rectangle r)
        {
            Box(g, Card, r);
            Label(g, "PART LOADS / \u9010\u4EF6\u8F7D\u8377\u4E0E\u70ED", r.X + 14, r.Y + 10, r.Width - 260, Ink, 13f, true);
            Array.Clear(partSortRects, 0, 3);
            string[] sortLabels = { "LOAD", "TEMP", "ORDER" };
            int xSort = r.Right - 14;
            for (int i = 2; i >= 0; i--)
            {
                Size sz = Measure(g, sortLabels[i], 9.5f, true);
                int bw = sz.Width + 16;
                Rectangle br = new Rectangle(xSort - bw, r.Y + 9, bw, 22);
                partSortRects[i] = br;
                hits["psort" + i] = br;
                bool active = partSort == i;
                bool hover = hoverKey == "psort" + i;
                Color accent = i == 0 ? Mint : (i == 1 ? Amber : Blue);
                RoundRect(g, active ? Color.FromArgb(42, accent) : (hover ? BtnHover : Btn), active ? Color.FromArgb(140, accent) : Line, br, 4);
                Label(g, sortLabels[i], br.X + 8, br.Y + 4, sz.Width + 2, active ? accent : (hover ? Ink : Muted), 9.5f, true);
                xSort = br.X - 4;
            }
            LabelRight(g, "SORT", xSort - 4, r.Y + 14, Muted, 9.5f, true);

            AeroSample s = CurSample();
            if (s == null)
            {
                EmptyChart(g, new Rectangle(r.X + 14, r.Y + r.Height / 2 - 12, r.Width - 28, 24));
                return;
            }
            if (!s.HasParts || s.PartIds.Length == 0)
            {
                Label(g, "\u9010\u4EF6\u72B6\u6001\u4E0D\u53EF\u7528\uFF08\u65E7\u7248 35 \u5217 CSV \u6216\u672A\u8BB0\u5F55\u9010\u4EF6\u5B57\u6BB5\uFF09", r.X + 14, r.Y + 64, r.Width - 28, Muted, 12f);
                Label(g, "\u4F7F\u7528\u65B0\u7248\u8BB0\u5F55\u5668\u7684 flight-aero-*.csv \u53EF\u67E5\u770B\u9010\u4EF6\u6E29\u5EA6\u3001\u53D7\u70ED\u70E7\u8680\u3001\u53D7\u529B\u77E2\u91CF\u4E0E\u8D28\u91CF\u5206\u5E03\u3002", r.X + 14, r.Y + 86, r.Width - 28, Muted, 11f);
                return;
            }
            int n = s.PartIds.Length;
            double maxForce = MaxPartForceMag(s);
            int[] order = new int[n];
            for (int i = 0; i < n; i++) order[i] = i;
            if (partSort == 0)
            {
                Array.Sort(order, delegate(int a, int b)
                {
                    int c = PartForceMag(s, b).CompareTo(PartForceMag(s, a));
                    return c != 0 ? c : a.CompareTo(b);
                });
            }
            else if (partSort == 1)
            {
                Array.Sort(order, delegate(int a, int b)
                {
                    int c = ArrAt(s.PartTempsK, b).CompareTo(ArrAt(s.PartTempsK, a));
                    return c != 0 ? c : a.CompareTo(b);
                });
            }
            int x = r.X + 14, w = r.Width - 28;
            int idxX = x;
            int nameX = x + 24;
            int nameW = Math.Max(78, (int)(w * 0.22));
            int stgX = nameX + nameW;
            int stgW = 28;
            int tempX = stgX + stgW;
            int tempW = Math.Max(76, (int)(w * 0.18));
            int loadX = tempX + tempW;
            int loadW = Math.Max(74, (int)(w * 0.17));
            int vecX = loadX + loadW;
            int vecW = Math.Max(78, (int)(w * 0.20));
            int massX = vecX + vecW;
            int massW = Math.Max(48, x + w - massX);

            int headY = r.Y + 40;
            Label(g, "#", idxX, headY, 22, Muted, 9.5f, true);
            Label(g, "PART", nameX, headY, nameW - 4, Muted, 9.5f, true);
            Label(g, "STG", stgX, headY, stgW - 2, Muted, 9.5f, true);
            Label(g, "TEMP K / LIMIT", tempX, headY, tempW - 4, Muted, 9.5f, true);
            Label(g, "LOAD", loadX, headY, loadW - 4, Muted, 9.5f, true);
            Label(g, "FORCE kN x/y/z", vecX, headY, vecW - 2, Muted, 9.5f, true);
            Label(g, "MASS/FUEL", massX, headY, massW, Muted, 9.5f, true);
            Box(g, GridLine, x, headY + 18, w, 1);

            int rowH = 27;
            int tableTop = headY + 24;
            int footerH = 22;
            int bottom = r.Bottom - footerH;
            int maxRows = Math.Max(1, (bottom - tableTop) / rowH);
            if (partScroll < 0) partScroll = 0;
            int maxScroll = Math.Max(0, n - maxRows);
            if (partScroll > maxScroll) partScroll = maxScroll;
            int last = Math.Min(n, partScroll + maxRows);
            for (int row = partScroll; row < last; row++)
            {
                int idx = order[row];
                int y = tableTop + (row - partScroll) * rowH;
                if ((row & 1) == 0) Box(g, C(0x101a29), x, y, w, rowH - 1);
                double temp = ArrAt(s.PartTempsK, idx);
                double limit = ArrAt(s.PartLimitsK, idx);
                if (limit <= 0.0) limit = 1500.0;
                double tr = temp / limit;
                V3 f = idx < s.PartForcesN.Length ? s.PartForcesN[idx] : new V3(0, 0, 0);
                double mag = f.Length();
                double fr = maxForce > 1.0e-9 ? mag / maxForce : 0.0;
                Color tcol = tr >= 1.0 ? Pink : (tr >= 0.8 ? Amber : TempHeatColor(temp));
                Color lcol = LoadHeatColor(fr);

                Label(g, (idx + 1).ToString(Inv), idxX, y + 3, 22, Muted, 10f);
                string pid = (idx < s.PartIds.Length && s.PartIds[idx] != null && s.PartIds[idx].Length > 0) ? s.PartIds[idx] : "part";
                string pname = pid;
                int stg = -1;
                if (currentGeometry != null)
                {
                    for (int k = 0; k < currentGeometry.Parts.Count; k++)
                    {
                        if (string.Equals(currentGeometry.Parts[k].Name, pid, StringComparison.Ordinal)) { stg = currentGeometry.Parts[k].PartStage; break; }
                    }
                    if (stg < 0 && idx < currentGeometry.Parts.Count) stg = currentGeometry.Parts[idx].PartStage;
                }
                Color pcol = tr >= 0.95 ? Pink : Ink;
                Label(g, pname, nameX, y + 3, nameW - 4, pcol, 11f, true);
                Label(g, stg >= 0 ? (stg + 1).ToString(Inv) : "\u2014", stgX, y + 3, stgW - 2, Muted, 10f);
                Label(g, temp.ToString("0", Inv) + " K", tempX, y + 3, tempW - 38, tcol, 11f, true);
                LabelRight(g, (tr * 100.0).ToString("0", Inv) + "%", tempX + tempW - 6, y + 5, tr >= 0.8 ? tcol : Muted, 9.5f, false);
                Meter(g, tempX, y + 19, tempW - 10, 3, tr, tcol);
                Label(g, FmtForceShort(mag), loadX, y + 3, loadW - 4, lcol, 10.5f, true);
                Meter(g, loadX, y + 19, loadW - 10, 3, fr, lcol);
                Label(g, FmtSigned(f.X / 1000.0, "0.0") + "/" + FmtSigned(f.Y / 1000.0, "0.0") + "/" + FmtSigned(f.Z / 1000.0, "0.0"),
                    vecX, y + 4, vecW - 2, Muted, 9.5f);
                double mass = ArrAt(s.PartMassKg, idx), fuel = ArrAt(s.PartFuelKg, idx), abl = ArrAt(s.PartAblatedKg, idx);
                Label(g, "m" + (mass / 1000.0).ToString("0.00", Inv) + " f" + (fuel / 1000.0).ToString("0.00", Inv), massX, y + 1, massW, Ink, 9.5f);
                Label(g, "abl " + abl.ToString("0.00", Inv) + " kg", massX, y + 12, massW, abl > 0.0 ? Amber : Muted, 9f);
            }
            int footY = r.Bottom - footerH + 3;
            string foot = "rows " + (partScroll + 1).ToString(Inv) + "\u2013" + last.ToString(Inv) + " / " + n.ToString(Inv) +
                "  \u00B7  max part load " + FmtForceShort(maxForce) + "  \u00B7  sort " + sortLabels[Math.Max(0, Math.Min(2, partSort))];
            Label(g, foot, x, footY, w, Muted, 10f);
            if (maxScroll > 0) LabelRight(g, "\u6EDA\u8F6E\u6EDA\u52A8 \u00B7 " + maxScroll.ToString(Inv) + " more", r.Right - 14, footY, Amber, 10f, true);
        }

        void PaintSystems(Graphics g, Rectangle r)
        {
            Box(g, Card, r);
            Label(g, "THERMAL \u00B7 STRUCTURE \u00B7 ORBIT / \u7CFB\u7EDF", r.X + 14, r.Y + 10, r.Width - 28, Ink, 13f, true);
            AeroSample s = CurSample();
            if (s == null)
            {
                EmptyChart(g, new Rectangle(r.X + 14, r.Y + r.Height / 2 - 12, r.Width - 28, 24));
                return;
            }
            int x = r.X + 14, w = r.Width - 28;
            int bottom = r.Bottom - 6;
            int lineH = r.Height < 560 ? 15 : 17;
            int y = r.Y + 34;

            // Alarm chips (or NOMINAL when both thermal and structural layers are clean).
            List<AlarmItem> alarms = BuildAlarms(s);
            int ax = x;
            if (alarms.Count == 0)
            {
                int aw = TextWidth(g, "NOMINAL", 9.5f, true) + 18;
                RoundRect(g, Color.FromArgb(38, Mint), Color.FromArgb(110, Mint), new Rectangle(ax, y, aw, 20), 4);
                Label(g, "NOMINAL", ax + 9, y + 3, aw, Mint, 9.5f, true);
            }
            else
            {
                foreach (AlarmItem a in alarms)
                {
                    int aw = TextWidth(g, a.Text, 9.5f, true) + 18;
                    if (ax + aw > r.Right - 14) aw = r.Right - 14 - ax;
                    if (aw < 40) break;
                    Color ac = a.Severity >= 2 ? Pink : Amber;
                    RoundRect(g, Color.FromArgb(48, ac), Color.FromArgb(150, ac), new Rectangle(ax, y, aw, 20), 4);
                    Label(g, a.Text, ax + 9, y + 3, aw - 12, ac, 9.5f, true);
                    ax += aw + 5;
                }
            }
            y += 24;

            TelemetrySample link = TelemetryFor(s);
            double ratio = CriticalRatio(s);
            if (SysSection(g, ref y, bottom, lineH, "THERMAL / \u70ED", x, w, Amber))
            {
                string part = string.IsNullOrEmpty(s.CriticalPartId) ? "\u2014" : s.CriticalPartId;
                Color tcol = !s.HasThermal ? Muted : (s.ChuteTooHot || ratio >= 0.95 ? Pink : (ratio >= 0.75 ? Amber : Ink));
                if (SysLine(g, ref y, bottom, lineH, "CRITICAL", s.HasThermal ? part + "  " + s.CriticalK.ToString("0", Inv) + " / " + s.CriticalLimitK.ToString("0", Inv) + " K (" + (ratio * 100.0).ToString("0", Inv) + "%)" : "\u2014", x, w, tcol, 74, 10.5f))
                {
                    if (s.HasThermal) SysBar(g, ref y, bottom, lineH, x + 74, w - 74, ratio, TempHeatColor(s.CriticalK));
                }
                SysLine(g, ref y, bottom, lineH, "PEAK FLUX", s.HasThermal ? FmtFlux(s.PeakFluxWm2) + "  \u00B7  shield " + s.HottestShieldK.ToString("0", Inv) + " K" : "\u2014", x, w, s.HasThermal ? Amber : Muted, 74, 10.5f);
                SysLine(g, ref y, bottom, lineH, "GAUGE", s.HasThermal ? "heat " + s.HeatTempK.ToString("0", Inv) + " K  \u00B7  flux " + FmtFlux(s.HeatFluxWm2) + "  \u00B7  prot " + (s.CriticalShieldProt * 100.0).ToString("0", Inv) + "%" : "\u2014", x, w, s.HasThermal ? Ink : Muted, 74, 10.5f);
                SysLine(g, ref y, bottom, lineH, "ABLATOR", s.HasThermal ? (s.AblatorFraction * 100.0).ToString("0.0", Inv) + "% left  \u00B7  loss " + s.TotalLossKg.ToString("0.0", Inv) + " kg  \u00B7  cov " + (s.ShieldCoverage * 100.0).ToString("0", Inv) + "%" : "\u2014", x, w, s.HasThermal ? Ink : Muted, 74, 10.5f);
                SysLine(g, ref y, bottom, lineH, "CHUTE", s.HasThermal ? (s.ChuteTooHot ? "TOO HOT \u00B7 deploy blocked" : "OK") : "\u2014", x, w, s.HasThermal && s.ChuteTooHot ? Pink : Muted, 74, 10.5f);
            }
            if (SysSection(g, ref y, bottom, lineH, "STRUCTURE / \u7ED3\u6784", x, w, Mint))
            {
                Color scol = !s.HasStructure ? Muted : (s.JointUtilization >= 1.0 ? Pink : (s.JointUtilization >= 0.75 || s.DamagedJointCount > 0 ? Amber : Ink));
                if (SysLine(g, ref y, bottom, lineH, "JOINT", s.HasStructure ? "util " + (s.JointUtilization * 100.0).ToString("1", Inv) + "%  \u00B7  min " + FmtForceShort(s.MinJointStrengthN) : "\u2014", x, w, scol, 74, 10.5f))
                {
                    if (s.HasStructure) SysBar(g, ref y, bottom, lineH, x + 74, w - 74, s.JointUtilization, s.JointUtilization >= 0.75 ? Pink : Mint);
                }
                SysLine(g, ref y, bottom, lineH, "DAMAGE", s.HasStructure ? s.DamagedJointCount.ToString(Inv) + " damaged joints  \u00B7  session max util " + (maxJointUtilVal * 100.0).ToString("0", Inv) + "%" : "\u2014", x, w, s.HasStructure && s.DamagedJointCount > 0 ? Amber : Muted, 74, 10.5f);
            }
            if (SysSection(g, ref y, bottom, lineH, "ATTITUDE & ORBIT / \u59FF\u6001\u00B7\u8F68\u9053", x, w, Blue))
            {
                double wdeg = Math.Sqrt(s.OmegaX * s.OmegaX + s.OmegaY * s.OmegaY + s.OmegaZ * s.OmegaZ) * 180.0 / Math.PI;
                SysLine(g, ref y, bottom, lineH, "OMEGA", "x " + s.OmegaX.ToString("+0.000;-0.000;0.000", Inv) + "  y " + s.OmegaY.ToString("+0.000;-0.000;0.000", Inv) + "  z " + s.OmegaZ.ToString("+0.000;-0.000;0.000", Inv) + " rad/s  (" + wdeg.ToString("0.0", Inv) + "\u00B0/s)", x, w, Ink, 74, 10.5f);
                string orb = "\u2014";
                Color ocol = Muted;
                if (s.HasOrbit)
                {
                    if (s.OrbitBound)
                    {
                        orb = "apo " + (s.ApoM / 1000.0).ToString("0.00", Inv) + " / peri " + (s.PeriM / 1000.0).ToString("0.00", Inv) + " km  \u00B7  e " + s.Ecc.ToString("0.00000", Inv) + "  \u00B7  i " + s.IncDeg.ToString("0.00", Inv) + "\u00B0";
                        ocol = Ink;
                    }
                    else orb = "UNBOUND / ESCAPE";
                }
                else if (link != null && link.Bound)
                {
                    orb = "link: apo " + (link.ApoM / 1000.0).ToString("0.00", Inv) + " / peri " + (link.PeriM / 1000.0).ToString("0.00", Inv) + " km  \u00B7  e " + link.Ecc.ToString("0.00000", Inv) + "  \u00B7  i " + link.IncDeg.ToString("0.00", Inv) + "\u00B0";
                    ocol = Muted;
                }
                SysLine(g, ref y, bottom, lineH, "ORBIT", orb, x, w, ocol, 74, 10.5f);
                string vtxt = s.HasOrbit ? FmtSigned(s.VerticalMps, "0.00") + " m/s" : (link != null ? FmtSigned(link.VerticalMps, "0.00") + " m/s (link)" : "\u2014");
                SysLine(g, ref y, bottom, lineH, "VERTICAL", vtxt, x, w, Ink, 74, 10.5f);
            }
            if (SysSection(g, ref y, bottom, lineH, "MASS & PROPELLANT / \u8D28\u91CF\u00B7\u71C3\u6599", x, w, Purple))
            {
                SysLine(g, ref y, bottom, lineH, "MASS", "wet " + (s.MassKg / 1000.0).ToString("0.00", Inv) + " t  \u00B7  nonfuel " + (s.MassNonFuelKg / 1000.0).ToString("0.00", Inv) + " t  \u00B7  payload " + s.PayloadMassKg.ToString("0", Inv) + " kg", x, w, Ink, 74, 10.5f);
                if (s.HasOrbit)
                {
                    double cap = s.StageFuelCapKg;
                    double fill = cap > 0.0 ? s.StageFuelKg / cap : 0.0;
                    if (SysLine(g, ref y, bottom, lineH, "STAGE FUEL", (s.StageFuelKg / 1000.0).ToString("0.00", Inv) + " / " + (cap / 1000.0).ToString("0.00", Inv) + " t (" + (fill * 100.0).ToString("0", Inv) + "%)", x, w, Ink, 74, 10.5f))
                    {
                        SysBar(g, ref y, bottom, lineH, x + 74, w - 74, fill, Purple);
                    }
                    double maxFuel = 1.0;
                    foreach (double sf in s.StageFuelsKg) maxFuel = Math.Max(maxFuel, sf);
                    int startStage = Math.Max(0, s.Stage);
                    for (int i = startStage; i < s.StageFuelsKg.Length && i < startStage + 4 && y + lineH <= bottom; i++)
                    {
                        if (SysLine(g, ref y, bottom, lineH, "S" + i.ToString(Inv), (s.StageFuelsKg[i] / 1000.0).ToString("0.00", Inv) + " t", x, w, i >= startStage ? Ink : Muted, 74, 10.5f))
                        {
                            SysBar(g, ref y, bottom, lineH, x + 74, w - 74, s.StageFuelsKg[i] / maxFuel, Blue);
                        }
                    }
                }
            }
            if (SysSection(g, ref y, bottom, lineH, "LINKED TELEMETRY / \u8054\u52A8\u9065\u6D4B", x, w, Blue))
            {
                if (link == null)
                {
                    SysLine(g, ref y, bottom, lineH, "LINK", "no match by vessel_guid + universe_sec (\u0394t \u2264 0.30 s)", x, w, Muted, 74, 10.5f);
                    SysLine(g, ref y, bottom, lineH, "DIR", string.IsNullOrEmpty(telemetryDir) ? "\u2014" : telemetryDir, x, w, Muted, 74, 9.5f);
                }
                else
                {
                    SysLine(g, ref y, bottom, lineH, "SOURCE", (string.IsNullOrEmpty(telemetrySampleFile) ? "samples" : telemetrySampleFile) + "  \u0394t " + (link.Time - s.Time).ToString("+0.000;-0.000;0.000", Inv) + " s", x, w, Mint, 74, 10.5f);
                    SysLine(g, ref y, bottom, lineH, "SAS/GUIDE", SasModeName(link.SasMode) + "  \u00B7  " + GuidanceKindName(link.GuidanceKind) + "/" + GuidancePhaseName(link.GuidanceKind, link.GuidancePhase) + "  \u00B7  node " + link.NodeDvMps.ToString("0.0", Inv) + " m/s", x, w, Ink, 74, 10.5f);
                    SysLine(g, ref y, bottom, lineH, "POWER", "EC " + link.EC.ToString("0.0", Inv) + " / " + link.ECCap.ToString("0.0", Inv) + "  \u00B7  a " + link.AccelMps2.ToString("0.00", Inv) + " m/s\u00B2", x, w, Ink, 74, 10.5f);
                    SysLine(g, ref y, bottom, lineH, "TELE HEAT", FmtFlux(link.HeatFluxWm2) + "  \u00B7  " + link.HeatK.ToString("0", Inv) + " K", x, w, Amber, 74, 10.5f);
                    if (link.Bound)
                    {
                        SysLine(g, ref y, bottom, lineH, "TELE ORBIT", "vz " + FmtSigned(link.VerticalMps, "0.00") + " m/s  \u00B7  e " + link.Ecc.ToString("0.00000", Inv) + "  \u00B7  i " + link.IncDeg.ToString("0.00", Inv) + "\u00B0", x, w, Muted, 74, 10.5f);
                        SysLine(g, ref y, bottom, lineH, "APSIDES", "apo " + (link.ApoM / 1000.0).ToString("0.00", Inv) + " / peri " + (link.PeriM / 1000.0).ToString("0.00", Inv) + " km", x, w, Muted, 74, 10.5f);
                    }
                    else
                    {
                        SysLine(g, ref y, bottom, lineH, "TELE ORBIT", "vz " + FmtSigned(link.VerticalMps, "0.00") + " m/s  \u00B7  unbound", x, w, Muted, 74, 10.5f);
                    }
                }
            }
            List<TelemetryEvent> allEvents = TelemetryEventsFor(s);
            List<TelemetryEvent> evs = RecentTelemetryEvents(s, 5);
            if (SysSection(g, ref y, bottom, lineH, "EVENTS / \u4E8B\u4EF6", x, w, Amber))
            {
                if (evs.Count == 0)
                {
                    SysLine(g, ref y, bottom, lineH, "EVENTS", allEvents.Count == 0 ? "no linked telemetry events" : "no events near cursor", x, w, Muted, 74, 10.5f);
                }
                else
                {
                    double t0 = samples.Count > 0 ? samples[0].Time : s.Time;
                    foreach (TelemetryEvent ev in evs)
                    {
                        if (y + lineH > bottom) break;
                        string head = "T+" + (ev.Time - t0).ToString("0.0", Inv) + " [" + ev.Kind + "] ";
                        Label(g, head, x, y, 118, ev.Warning ? Pink : Mint, 9.5f, true);
                        Label(g, ev.Detail, x + 118, y, w - 118, ev.Warning ? Amber : Ink, 10f);
                        y += lineH;
                    }
                }
            }
        }

        void PaintTimeline(Graphics g, int W, int H, int top)
        {
            Box(g, Card, 12, top, W - 24, H - 12 - top);
            timelineRect = Rectangle.Empty;
            string left;
            if (samples.Count == 0) left = "TIMELINE    \u7B49\u5F85\u6570\u636E";
            else
            {
                left = "TIMELINE    T+ " + RelAt(cursorIdx).ToString("0.0", Inv) + " s / " + SessionDuration().ToString("0.0", Inv) + " s      \u6837\u672C " + (cursorIdx + 1).ToString("N0", Inv) + " / " + samples.Count.ToString("N0", Inv);
            }
            Label(g, left, 26, top + 10, W / 2 + 60, Ink, 11.5f, true);
            string right = "\u7A97\u53E3 " + windowSec.ToString("0", Inv) + " s  \u00B7  \u6EDA\u8F6E\u7F29\u653E  \u00B7  \u62D6\u52A8\u65F6\u95F4\u8F74\u67E5\u770B\u5386\u53F2  \u00B7  \u53CC\u51FB\u56DE\u5230\u6700\u65B0";
            LabelRight(g, right, W - 26, top + 10, Muted, 10.5f);
            int tx = 26, tw = W - 52, ty = top + 36;
            timelineRect = new Rectangle(tx, ty, tw, 18);
            Box(g, GridLine, tx, ty + 6, tw, 4);
            if (samples.Count == 0) return;
            int n = samples.Count;
            int first, end;
            WindowIndices(out first, out end);
            double x0, x1;
            TimeWindow(end, out x0, out x1);
            if (n > 1)
            {
                double dur = SessionDuration();
                if (dur > 1e-6)
                {
                    int wx0 = tx + (int)Math.Round(tw * Math.Min(x0, dur) / dur);
                    int wx1 = tx + (int)Math.Round(tw * Math.Min(x1, dur) / dur);
                    if (wx1 > wx0) Box(g, C(0x243b57), wx0, ty + 6, wx1 - wx0, 4);
                }
            }
            double u = n > 1 ? cursorIdx / (double)(n - 1) : 0.0;
            int hx = tx + (int)Math.Round(tw * u);
            Box(g, C(0x3b6f93), tx, ty + 6, hx - tx, 4);
            int lastTick = int.MinValue;
            for (int i = 0; i < n; i++)
            {
                if (!samples[i].Limited) continue;
                int x = tx + (n > 1 ? (int)Math.Round(tw * i / (double)(n - 1)) : 0);
                if (x - lastTick < 2) continue;
                lastTick = x;
                Box(g, Pink, x, ty + 12, 2, 5);
            }
            if (maxQIdx >= 0 && n > 1)
            {
                int x = tx + (int)Math.Round(tw * maxQIdx / (double)(n - 1));
                Box(g, Amber, x - 1, ty + 1, 3, 4);
            }
            if (maxMachIdx >= 0 && n > 1 && maxMachIdx != maxQIdx)
            {
                int x = tx + (int)Math.Round(tw * maxMachIdx / (double)(n - 1));
                Box(g, Blue, x - 1, ty + 1, 3, 4);
            }
            List<TelemetryEvent> evList = TelemetryEventsFor(samples[n - 1]);
            bool hasSessionEvents = false;
            if (n > 1)
            {
                double dur = SessionDuration();
                if (dur > 1e-6 && evList.Count > 0)
                {
                    double t0 = samples[0].Time;
                    int lastEvX = int.MinValue;
                    foreach (TelemetryEvent ev in evList)
                    {
                        double rel = ev.Time - t0;
                        if (rel < -0.02 || rel > dur + 0.02) continue;
                        hasSessionEvents = true;
                        int x = tx + (int)Math.Round(tw * Math.Max(0.0, Math.Min(1.0, rel / dur)));
                        if (x - lastEvX < 2) continue;
                        lastEvX = x;
                        Color ec = ev.Warning ? Pink : Mint;
                        using (var b = new SolidBrush(ec))
                        {
                            g.FillPolygon(b, new PointF[] { new PointF(x, ty + 17f), new PointF(x + 3f, ty + 20f), new PointF(x, ty + 23f), new PointF(x - 3f, ty + 20f) });
                        }
                    }
                }
            }
            Box(g, Ink, hx - 1, ty - 2, 2, 14);
            using (var b = new SolidBrush(Mint)) g.FillEllipse(b, hx - 5, ty + 3, 10, 10);
            using (var b = new SolidBrush(Card)) g.FillEllipse(b, hx - 2, ty + 6, 4, 4);

            int labelY = top + 61;
            Label(g, "0.0 s", tx, labelY, 50, Muted, 10f);
            LabelRight(g, SessionDuration().ToString("0.0", Inv) + " s", tx + tw, labelY, Muted, 10f);
            Color[] lc = hasSessionEvents ? new Color[] { Pink, Amber, Blue, Mint } : new Color[] { Pink, Amber, Blue };
            string[] lt = hasSessionEvents ? new string[] { "12g limiter", "max Q", "max Mach", "telemetry event" } : new string[] { "12g limiter", "max Q", "max Mach" };
            int lx = tx + tw / 2 - (hasSessionEvents ? 190 : 150);
            for (int i = 0; i < lc.Length; i++)
            {
                Box(g, lc[i], lx, labelY + 4, 7, 7);
                Label(g, lt[i], lx + 11, labelY, hasSessionEvents ? 92 : 76, Muted, 10f);
                lx += hasSessionEvents ? 96 : 104;
            }
        }
    }
}
