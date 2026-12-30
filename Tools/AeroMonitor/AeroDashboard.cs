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
        static readonly int[] CfdStops = { 0x050929, 0x0845b8, 0x05b8db, 0x29db85, 0xfadb38, 0xfa5c21, 0xfff5e0 };

        static Color CfdColor(double t)
        {
            if (double.IsNaN(t)) return C(0x05090f);
            t = Math.Max(0.0, Math.Min(1.0, t));
            double scaled = t * (CfdStops.Length - 1);
            int idx = Math.Min(CfdStops.Length - 2, (int)Math.Floor(scaled));
            double u = scaled - idx;
            int a = CfdStops[idx], b = CfdStops[idx + 1];
            int ar = (a >> 16) & 255, ag = (a >> 8) & 255, ab = a & 255;
            int br = (b >> 16) & 255, bg = (b >> 8) & 255, bb = b & 255;
            return Color.FromArgb((int)Math.Round(ar + (br - ar) * u), (int)Math.Round(ag + (bg - ag) * u), (int)Math.Round(ab + (bb - ab) * u));
        }

        static readonly Dictionary<string, Font> fontCache = new Dictionary<string, Font>();

        sealed class PartRowHit
        {
            public int Index;
            public string Name = "";
            public Rectangle Rect;
        }

        readonly List<PartRowHit> PartRowHits = new List<PartRowHit>();

        int PartRowAt(Point p)
        {
            Rectangle card;
            if (hits.TryGetValue("part_card", out card) && card.Contains(p)) return -1;
            for (int i = 0; i < PartRowHits.Count; i++)
            {
                if (PartRowHits[i].Rect.Contains(p)) return i;
            }
            return -1;
        }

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
            string s = v.ToString(fmt, Inv);
            bool negative = s.Length > 0 && s[0] == '-';
            bool allZero = negative;
            if (negative)
            {
                for (int i = 1; i < s.Length; i++)
                {
                    char ch = s[i];
                    if (ch != '0' && ch != '.' && ch != ',') { allZero = false; break; }
                }
            }
            // Rounding tiny negative values can yield "-0.00"; normalize it to positive zero.
            if (allZero) { s = s.Substring(1); negative = false; }
            if (s.Length > 0 && (s[0] == '+' || s[0] == '-')) s = s.Substring(1);
            return (negative ? "-" : "+") + s;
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
            Array.Clear(chartPlots, 0, chartPlots.Length);
            tBase = samples.Count > 0 ? samples[0].Time : 0.0;
            if (cursorIdx >= samples.Count) cursorIdx = Math.Max(0, samples.Count - 1);
            if (cursorIdx < 0) cursorIdx = 0;
            EnsureGeometry();
            EnsureCfdSelection();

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
                Array.Clear(partSortRects, 0, partSortRects.Length);
                PartRowHits.Clear();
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
            else if (viewMode == 1)
            {
                Array.Clear(polarTabRects, 0, 3);
                Array.Clear(partSortRects, 0, partSortRects.Length);
                PartRowHits.Clear();
                hits.Remove("flow3d");
                PaintFlow2D(g, new Rectangle(leftX, mainTop, chartW, mainH));
                PaintFlow3D(g, new Rectangle(leftX + chartW + 8, mainTop, chartW, mainH));
            }
            else
            {
                Array.Clear(polarTabRects, 0, 3);
                Array.Clear(partSortRects, 0, partSortRects.Length);
                PartRowHits.Clear();
                hits.Remove("flow3d");
                PaintCfdField(g, new Rectangle(leftX, mainTop, chartW, mainH));
                PaintCfdSurface(g, new Rectangle(leftX + chartW + 8, mainTop, chartW, mainH));
            }
            if (viewMode == 1 || viewMode == 2)
            {
                Rectangle cardArea = viewMode == 2
                    ? new Rectangle(leftX, mainTop, (int)(leftW * 0.62), mainH)
                    : new Rectangle(leftX, mainTop, chartW, mainH);
                PaintPartCard(g, cardArea);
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
            string[] labels = { "FLOW  /  2D \u00B7 3D \u6C14\u6D41\u6F14\u793A", "TELEMETRY  /  \u9065\u6D4B\u66F2\u7EBF", "PARTS  /  \u70ED \u00B7 \u7ED3\u6784 \u00B7 \u9010\u4EF6", "CFD  /  SU2 \u79BB\u7EBF\u53C2\u8003" };
            int[] modes = { 1, 0, 2, 3 };
            int x = 12;
            for (int i = 0; i < 4; i++)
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
            else if (viewMode == 3)
            {
                x += 8;
                string prevLabel = "\u25C0 CASE";
                Size psz = Measure(g, prevLabel, 10f, true);
                Rectangle prev = new Rectangle(x, y + 1, psz.Width + 16, 22);
                hits["cfdprev"] = prev;
                RoundRect(g, hoverKey == "cfdprev" ? BtnHover : Btn, Line, prev, 4);
                Label(g, prevLabel, prev.X + 8, prev.Y + 4, psz.Width + 2, Muted, 10f, true);
                x = prev.Right + 6;
                string curCase = cfdIndex >= 0 && cfdIndex < cfdSets.Count ? cfdSets[cfdIndex].Case.ToUpperInvariant() : "NO CFD DATA";
                Size csz = Measure(g, curCase, 10f, true);
                Label(g, curCase, x, y + 6, csz.Width + 4, cfdSets.Count > 0 ? Amber : Muted, 10f, true);
                x += csz.Width + 8;
                string nextLabel = "CASE \u25B6";
                Size nsz = Measure(g, nextLabel, 10f, true);
                Rectangle next = new Rectangle(x, y + 1, nsz.Width + 16, 22);
                hits["cfdnext"] = next;
                RoundRect(g, hoverKey == "cfdnext" ? BtnHover : Btn, Line, next, 4);
                Label(g, nextLabel, next.X + 8, next.Y + 4, nsz.Width + 2, Muted, 10f, true);
                x = next.Right + 4;
            }
            int hintRight = W - 12 - 348 - 10;
            string hint = viewMode == 1 ? "TAB \u5207\u6362  \u00B7  3D \u62D6\u52A8\u65CB\u8F6C  \u00B7  \u6EDA\u8F6E\u4EC5 TELEMETRY/PARTS"
                : (viewMode == 3 ? "TAB \u5207\u6362  \u00B7  C \u5207\u7B97\u4F8B  \u00B7  \u70B9\u51FB\u7B97\u4F8B\u5361\u56FA\u5B9A" : "TAB \u5207\u6362\u89C6\u56FE  \u00B7  PARTS \u89C6\u56FE\u53EF\u6EDA\u8F6E\u6EDA\u52A8\u9010\u4EF6\u8868");
            if (hintRight - x > TextWidth(g, hint, 10f, false) + 12) LabelRight(g, hint, hintRight, y + 6, Muted, 10f);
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
            string st = StateKey();
            Color sc = StateColor(st);
            int ptw = TextWidth(g, st, 11f, true);
            int pw = ptw + 30, ph = 24;
            AeroSample cur = CurSample();
            string alarmText = cur != null ? AlarmSummary(cur) : "";
            int right = bx - 10;
            int aw = 0;
            Rectangle ar = Rectangle.Empty;
            if (alarmText.Length > 0)
            {
                aw = Math.Min(260, TextWidth(g, alarmText, 10.5f, true) + 20);
                ar = new Rectangle(right - aw, 11, aw, ph);
                right = ar.X - 8;
            }
            string sub = "/  FLIGHT AERODYNAMICS MONITOR";
            int subW = TextWidth(g, sub, 11.5f, false);
            // Keep the title readable at minimum width: drop the subtitle before it collides with the alarm pill.
            if (tx + subW + 10 + pw + 8 <= right)
            {
                Label(g, sub, tx, 19, 260, Muted, 11.5f, false);
                tx += subW + 18;
            }
            Rectangle pr = new Rectangle(tx, 11, pw, ph);
            RoundRect(g, Color.FromArgb(36, sc), Color.FromArgb(110, sc), pr, 5);
            bool blink = ((DateTime.UtcNow.Millisecond / 500) % 2) == 0;
            Color dot = st == "LIVE" ? (blink ? Mint : Color.FromArgb(90, Mint)) : sc;
            using (var b = new SolidBrush(dot)) g.FillEllipse(b, pr.X + 9, pr.Y + 8, 8, 8);
            Label(g, st, pr.X + 21, pr.Y + 4, ptw + 2, sc, 11f, true);
            int cx = pr.Right + 12;
            if (alarmText.Length > 0)
            {
                int sev = WorstAlarmSeverity(cur);
                Color ac = sev >= 2 ? Pink : Amber;
                RoundRect(g, Color.FromArgb(48, ac), Color.FromArgb(150, ac), ar, 5);
                Label(g, alarmText, ar.X + 10, ar.Y + 4, aw - 16, ac, 10.5f, true);
                hits["alarm_jump"] = ar;
                if (hoverKey == "alarm_jump")
                {
                    using (var pen = new Pen(Color.FromArgb(220, ac), 1.4f)) g.DrawRectangle(pen, ar.X, ar.Y, ar.Width, ar.Height);
                }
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
                            sub = "D " + FmtKN(s.DragN) + " \u00B7 L " + FmtKN(s.LiftN) + " kN \u00B7 " + LoadG(s).ToString("0.00", Inv) + "g";
                            break;
                        case 4:
                            val = s.Cd.ToString("0.0000", Inv); unit = "";
                            sub = "L/D " + FmtSigned(LiftDragRatio(s), "0.00") + " \u00B7 CdA " + DragAreaCdA(s).ToString("0.00", Inv) + " m\u00B2";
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

        static Color PhaseBandColor(int kind)
        {
            switch (kind)
            {
                case 1: return Blue;
                case 2: return Amber;
                case 3: return Purple;
                case 4: return Mint;
                case 5: return Muted;
                case 6: return Pink;
                default: return C(0x33475e);
            }
        }

        // Linked telemetry events as faint vertical markers inside time-series charts.
        void DrawTelemetryEventMarkers(Graphics g, Rectangle plot, double x0, double x1)
        {
            if (samples.Count == 0) return;
            List<TelemetryEvent> events = TelemetryEventsFor(samples[samples.Count - 1]);
            if (events.Count == 0) return;
            double span = Math.Max(1.0e-9, x1 - x0);
            var usedX = new List<float>();
            foreach (TelemetryEvent ev in events)
            {
                double rel = ev.Time - tBase;
                if (rel < x0 - 0.02 || rel > x1 + 0.02) continue;
                float px = plot.Left + (float)((rel - x0) / span * plot.Width);
                bool close = false;
                foreach (float ux in usedX) { if (Math.Abs(ux - px) < 5f) { close = true; break; } }
                if (close) continue;
                usedX.Add(px);
                Color ec = ev.Warning ? Pink : Mint;
                using (var pen = new Pen(Color.FromArgb(90, ec), 1f))
                {
                    pen.DashStyle = DashStyle.Dash;
                    g.DrawLine(pen, px, plot.Top, px, plot.Bottom);
                }
                using (var b = new SolidBrush(Color.FromArgb(220, ec)))
                {
                    g.FillPolygon(b, new PointF[]
                    {
                        new PointF(px, plot.Top + 1f), new PointF(px + 3.5f, plot.Top + 4.5f),
                        new PointF(px, plot.Top + 8f), new PointF(px - 3.5f, plot.Top + 4.5f)
                    });
                }
            }
        }

        void RecordChart(int chart, Rectangle plot, double x0, double x1, double y0, double y1)
        {
            chartPlots[chart] = plot;
            chartMapX0[chart] = x0; chartMapX1[chart] = x1;
            chartMapY0[chart] = y0; chartMapY1[chart] = y1;
        }

        void DrawHoverRing(Graphics g, float x, float y, Color color)
        {
            using (var b = new SolidBrush(Color.FromArgb(50, color))) g.FillEllipse(b, x - 7f, y - 7f, 14f, 14f);
            using (var pen = new Pen(color, 1.8f)) g.DrawEllipse(pen, x - 5f, y - 5f, 10f, 10f);
            using (var b = new SolidBrush(color)) g.FillEllipse(b, x - 2.2f, y - 2.2f, 4.4f, 4.4f);
        }

        // Crosshair + readout box for the sample under the mouse in a TELEMETRY chart.
        void DrawChartHoverOverlay(Graphics g, Rectangle plot, int chart, Color accent, string line1, string line2)
        {
            if (hoverChart != chart || hoverChartIdx < 0 || hoverChartIdx >= samples.Count) return;
            int first, end;
            WindowIndices(out first, out end);
            if (hoverChartIdx < first || hoverChartIdx > end) return;
            double xv, yv;
            if (!ChartMapSample(chart, hoverChartIdx, out xv, out yv)) return;
            PointF pt = MapPoint(plot, chartMapX0[chart], chartMapX1[chart], chartMapY0[chart], chartMapY1[chart], xv, yv);
            GraphicsState st = g.Save();
            g.SetClip(plot);
            if (chart != 3)
            {
                using (var pen = new Pen(Color.FromArgb(160, accent), 1f))
                {
                    pen.DashStyle = DashStyle.Dash;
                    g.DrawLine(pen, pt.X, plot.Top, pt.X, plot.Bottom);
                }
            }
            DrawHoverRing(g, pt.X, pt.Y, accent);
            if (chart == 2)
            {
                AeroSample hs = samples[hoverChartIdx];
                PointF sp = MapPoint(plot, chartMapX0[2], chartMapX1[2], chartMapY0[2], chartMapY1[2], RelAt(hoverChartIdx), hs.SlipDeg);
                DrawHoverRing(g, sp.X, sp.Y, Pink);
            }
            g.Restore(st);

            int w1 = TextWidth(g, line1, 9.3f, false);
            int w2 = TextWidth(g, line2, 10.5f, true);
            int tw = Math.Min(plot.Width - 8, Math.Max(w1, w2) + 18);
            int th = 38;
            int px = (int)Math.Round(pt.X);
            int bx = px + 12;
            if (bx + tw > plot.Right - 4) bx = px - tw - 12;
            if (bx < plot.Left + 4) bx = plot.Left + 4;
            int by = plot.Top + 6;
            Rectangle box = new Rectangle(bx, by, tw, th);
            RoundRect(g, Color.FromArgb(242, 13, 23, 37), Color.FromArgb(180, accent), box, 4);
            Label(g, line1, bx + 9, by + 4, tw - 14, Muted, 9.3f, false);
            Label(g, line2, bx + 9, by + 18, tw - 14, Ink, 10.5f, true);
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
            RecordChart(0, plot, x0, x1, 0.0, hi);
            DrawYAxis(g, plot, 0.0, hi, StepFormat(hi / 4.0));
            DrawTimeAxis(g, plot, x0, x1);
            if (hi >= 1.0)
            {
                int y1 = plot.Bottom - (int)Math.Round(plot.Height * 1.0 / hi);
                DrawDashed(g, plot.Left, y1, plot.Right, y1, Color.FromArgb(150, Pink), 1f);
                Label(g, "M 1.0", plot.Right - 44, y1 - 16, 42, Pink, 10f, true);
            }
            PlotLine(g, plot, first, end, x0, x1, 0.0, hi, XRel, YMach, Blue, 2.2f, true, 0.0);
            DrawTelemetryEventMarkers(g, plot, x0, x1);
            int rr = r.Right - 14, ry = r.Y + 11;
            string legNow = "M " + cur.Mach.ToString("0.000", Inv);
            string legMax = "MAX " + maxMachVal.ToString("0.00", Inv);
            int room = LegendRoom(r, titleRight);
            if (LegendWidth(g, legNow, legMax) <= room) rr = DrawRightText(g, legMax, rr, ry, Muted, 11f, false);
            if (TextWidth(g, legNow, 12f, true) <= room) DrawRightText(g, legNow, rr, ry, Blue, 12f, true);
            if (hoverChart == 0 && hoverChartIdx >= first && hoverChartIdx <= end)
            {
                AeroSample hs = samples[hoverChartIdx];
                DrawChartHoverOverlay(g, plot, 0, Blue,
                    "T+" + RelAt(hoverChartIdx).ToString("0.0", Inv) + " s  \u00B7  " + (hs.AltM / 1000.0).ToString("0.0", Inv) + " km",
                    "Mach " + hs.Mach.ToString("0.000", Inv) + "  \u00B7  V " + hs.Speed.ToString("0.0", Inv) + " m/s");
            }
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
            RecordChart(1, plot, x0, x1, 0.0, hi);
            DrawYAxis(g, plot, 0.0, hi, StepFormat(hi / 4.0));
            DrawTimeAxis(g, plot, x0, x1);
            PlotLine(g, plot, first, end, x0, x1, 0.0, hi, XRel, YQKpa, Amber, 2.2f, true, 0.0);
            DrawTelemetryEventMarkers(g, plot, x0, x1);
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
            if (hoverChart == 1 && hoverChartIdx >= first && hoverChartIdx <= end)
            {
                AeroSample hs = samples[hoverChartIdx];
                DrawChartHoverOverlay(g, plot, 1, Amber,
                    "T+" + RelAt(hoverChartIdx).ToString("0.0", Inv) + " s  \u00B7  " + (hs.AltM / 1000.0).ToString("0.0", Inv) + " km",
                    "q " + (hs.QPa / 1000.0).ToString("0.00", Inv) + " kPa  \u00B7  Mach " + hs.Mach.ToString("0.000", Inv));
            }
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
            RecordChart(2, plot, x0, x1, -hi, hi);
            DrawYAxis(g, plot, -hi, hi, StepFormat(hi / 2.0));
            DrawTimeAxis(g, plot, x0, x1);
            int yz = plot.Bottom - (int)Math.Round(plot.Height * 0.5);
            Box(g, Line, plot.Left, yz, plot.Width, 1);
            PlotLine(g, plot, first, end, x0, x1, -hi, hi, XRel, YSlip, Pink, 1.7f, false, 0.0);
            PlotLine(g, plot, first, end, x0, x1, -hi, hi, XRel, YAoa, Mint, 2.2f, true, 0.0);
            DrawTelemetryEventMarkers(g, plot, x0, x1);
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
            if (hoverChart == 2 && hoverChartIdx >= first && hoverChartIdx <= end)
            {
                AeroSample hs = samples[hoverChartIdx];
                DrawChartHoverOverlay(g, plot, 2, Mint,
                    "T+" + RelAt(hoverChartIdx).ToString("0.0", Inv) + " s  \u00B7  " + (hs.AltM / 1000.0).ToString("0.0", Inv) + " km",
                    "AoA " + FmtSigned(hs.AoaDeg, "0.00") + "\u00B0  \u00B7  Slip " + FmtSigned(hs.SlipDeg, "0.00") + "\u00B0");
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
            RecordChart(3, plot, xmin, xmax, ymin, ymax);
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
            if (hoverChart == 3 && hoverChartIdx >= first && hoverChartIdx <= end)
            {
                AeroSample hs = samples[hoverChartIdx];
                string l2;
                if (polarMode == 0) l2 = "M " + hs.Mach.ToString("0.000", Inv) + "  \u00B7  Cd " + hs.Cd.ToString("0.0000", Inv);
                else if (polarMode == 1) l2 = "AoA " + FmtSigned(hs.AoaDeg, "0.00") + "\u00B0  \u00B7  Cl " + FmtSigned(hs.Cl, "0.0000");
                else l2 = "AoA " + FmtSigned(hs.AoaDeg, "0.00") + "\u00B0  \u00B7  Cm " + FmtSigned(hs.Cm, "0.0000");
                DrawChartHoverOverlay(g, plot, 3, col,
                    "T+" + RelAt(hoverChartIdx).ToString("0.0", Inv) + " s  \u00B7  " + (hs.AltM / 1000.0).ToString("0.0", Inv) + " km",
                    l2);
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
            Label(g, value, x, y + 12, w - 36, color, 15.5f, true);
            int vw = TextWidth(g, value, 15.5f, true);
            Label(g, unit, x + Math.Min(vw + 5, w - 34), y + 18, 34, Muted, 10f, true);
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
            int y = r.Y + (compact ? 31 : 32);
            int bottom = r.Bottom - 3;
            ForceCell(g, "DRAG", FmtKN(s.DragN), "kN", x, y, half - 8, Amber);
            ForceCell(g, "LIFT", FmtKN(s.LiftN), "kN", x + half, y, half - 8, Mint);
            y += compact ? 29 : 32;
            ForceCell(g, "INDUCED DRAG", FmtKN(s.InducedDragN), "kN", x, y, half - 8, Ink);
            ForceCell(g, "LOAD", FmtKN(s.LoadN), "kN", x + half, y, half - 8, Pink);
            y += compact ? 27 : 30;
            Label(g, "TORQUE", x, y + 2, 60, Muted, 10.5f, true);
            Label(g, "X " + FmtSigned(s.TorqueX / 1000.0, "0.0") + "   Y " + FmtSigned(s.TorqueY / 1000.0, "0.0") + "   Z " + FmtSigned(s.TorqueZ / 1000.0, "0.0") + " kN\u00B7m",
                x + 64, y, w - 64, Ink, 11.5f);
            y += 19;
            Box(g, GridLine, x, y, w, 1);
            y += 7;
            int cw = w / 3;
            ForceCoeff(g, "Cd", FmtSigned(s.Cd, "0.0000"), x, y, cw, Blue);
            ForceCoeff(g, "Cl", FmtSigned(s.Cl, "0.0000"), x + cw, y, cw, Mint);
            ForceCoeff(g, "Cm", FmtSigned(s.Cm, "0.0000"), x + cw * 2, y, cw, Purple);
            y += compact ? 21 : 22;
            if (y + 14 <= bottom)
            {
                double ld = LiftDragRatio(s), cda = DragAreaCdA(s), lg = LoadG(s), tw = ThrustWeight(s);
                string derived = "L/D " + FmtSigned(ld, "+0.00;-0.00") + "  \u00B7  CdA " + cda.ToString("0.00", Inv) + " m\u00B2  \u00B7  g " + lg.ToString("0.00", Inv) + "  \u00B7  T/W " + tw.ToString("0.00", Inv);
                KV(g, "DERIVED", derived, x, y, w, 62, Ink, 10f);
                y += compact ? 17 : 18;
            }

            // Extension 1: compact thermal and structural readouts are always visible.
            double ratio = CriticalRatio(s);
            string thermalText = "\u2014";
            Color thermalCol = Muted;
            if (s.HasThermal)
            {
                thermalText = "crit " + s.CriticalK.ToString("0", Inv) + "/" + s.CriticalLimitK.ToString("0", Inv) + " K  \u00B7  q " + FmtFlux(s.PeakFluxWm2);
                thermalCol = (s.ChuteTooHot || ratio >= 0.95) ? Pink : (ratio >= 0.75 ? Amber : Ink);
            }
            if (y + 16 <= bottom) { KV(g, "THERMAL", thermalText, x, y, w, 66, thermalCol, 11f); y += compact ? 17 : 18; }
            string shieldText = "\u2014";
            if (s.HasThermal)
            {
                shieldText = "sh " + s.HottestShieldK.ToString("0", Inv) + " K  \u00B7  abl " + (s.AblatorFraction * 100.0).ToString("0", Inv) + "%  \u00B7  loss " +
                    s.TotalLossKg.ToString("0.0", Inv) + " kg  \u00B7  cov " + (s.ShieldCoverage * 100.0).ToString("0", Inv) + "%";
            }
            if (y + 16 <= bottom) { KV(g, "SHIELD", shieldText, x, y, w, 66, s.HasThermal ? Amber : Muted, 11f); y += compact ? 17 : 18; }
            string structText = "\u2014";
            Color structCol = Muted;
            if (s.HasStructure)
            {
                structText = "util " + (s.JointUtilization * 100.0).ToString("0", Inv) + "%  \u00B7  min " + FmtForceShort(s.MinJointStrengthN) + "  \u00B7  dmg " + s.DamagedJointCount.ToString(Inv);
                structCol = (s.JointUtilization >= 1.0) ? Pink : ((s.JointUtilization >= 0.75 || s.DamagedJointCount > 0) ? Amber : Ink);
            }
            if (y + 16 <= bottom) { KV(g, "STRUCT", structText, x, y, w, 66, structCol, 11f); y += compact ? 17 : 18; }

            double cpDzM, cpDrM, cpDzD;
            bool hasStab = CpComMetrics(s, out cpDzM, out cpDrM, out cpDzD);
            string stabText = hasStab
                ? "CP z " + FmtSigned(s.CpZ, "0.00") + " \u00B7 COM z " + FmtSigned(currentGeometry.ComZ, "0.00") + " \u00B7 \u0394z " + FmtSigned(cpDzD, "+0.00;-0.00") + " D \u00B7 \u0394r " + cpDrM.ToString("0.00", Inv) + " m"
                : "\u2014";
            if (y + 16 <= bottom)
            {
                KV(g, "STAB", stabText, x, y, w, 62, hasStab ? (cpDzD >= -1.0e-6 ? Mint : Amber) : Muted, 10f);
                y += compact ? 17 : 18;
            }
            if (y + 16 <= bottom)
            {
                KV(g, "REF", "S " + s.RefArea.ToString("0.###", Inv) + " m\u00B2  \u00B7  D " + s.RefDiameter.ToString("0.###", Inv) + " m  \u00B7  \u03B2 " + (BallisticCoeffKgM2(s) / 1000.0).ToString("0.0", Inv) + " t/m\u00B2", x, y, w, 48, null, 10.5f);
            }
        }

        void StatRow(Graphics g, string key, int idx, string val, string hitKey, Color col, int x, int y, int w, double dy)
        {
            Rectangle rr = new Rectangle(x, y, w, (int)Math.Max(12.0, dy - 1.0));
            hits[hitKey] = rr;
            if (hoverKey == hitKey) RoundRect(g, BtnHover, rr, 3);
            KV(g, key, idx >= 0 ? val : "\u2014", x, y, w, 76, idx >= 0 ? col : Muted, 9.8f);
            if (idx >= 0) LabelRight(g, "\u25B8", x + w - 2, y, WithAlpha(Muted, 140), 9f, true);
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
            int y = r.Y + 32;
            string fileName = string.IsNullOrEmpty(sourcePath) ? "(\u6682\u65E0\u8BB0\u5F55)" : Path.GetFileName(sourcePath);
            KV(g, "FILE", fileName, x, y, w, 46, Muted, 10f);
            y += 16;
            double dur = SessionDuration();
            double hz = dur > 1e-6 && samples.Count > 1 ? (samples.Count - 1) / dur : 0.0;
            string meta;
            if (samples.Count == 0) meta = "\u7B49\u5F85\u6E38\u620F\u5199\u5165 flight-aero-*.csv";
            else
            {
                int alarmN = alarmSampleIdx.Count, critN = criticalAlarmSampleIdx.Count;
                meta = "ROWS " + samples.Count.ToString("N0", Inv) + "  \u00B7  skip " + skipped + "  \u00B7  " + dur.ToString("0.0", Inv) + " s  \u00B7  " + hz.ToString("0.0", Inv) + " Hz  \u00B7  lim " + limitedCount;
                if (alarmN > 0) meta += "  \u00B7  alarm " + alarmN + (critN > 0 ? " (" + critN + " crit)" : "");
                if (TextWidth(g, meta, 9.5f, false) > w)
                {
                    meta = "ROWS " + samples.Count.ToString("N0", Inv) + "  \u00B7  " + hz.ToString("0.0", Inv) + " Hz  \u00B7  " + dur.ToString("0.0", Inv) + " s  \u00B7  lim " + limitedCount;
                    if (skipped > 0) meta += "  \u00B7  skip " + skipped;
                    if (alarmN > 0) meta += "  \u00B7  alarm " + alarmN + (critN > 0 ? " (" + critN + " crit)" : "");
                }
            }
            if (y + 14 <= bottom) Label(g, meta, x, y, w, Muted, 9.5f);
            y += 17;
            Box(g, GridLine, x, y, w, 1);
            y += 5;
            if (samples.Count == 0) return;
            const int Rows = 6;
            double dy = Math.Max(13.0, Math.Min(18.0, (bottom - y) / (double)Rows));
            StatRow(g, "MAX MACH", maxMachIdx, maxMachVal.ToString("0.000", Inv) + " @ T+" + RelAt(maxMachIdx).ToString("0.0", Inv) + " s (" + (samples[maxMachIdx].AltM / 1000.0).ToString("0.0", Inv) + " km)", "jump_mach", Blue, x, y, w, dy); y += (int)Math.Round(dy);
            if (y + 12 > bottom) return;
            StatRow(g, "MAX Q", maxQIdx, (maxQVal / 1000.0).ToString("0.00", Inv) + " kPa @ T+" + RelAt(maxQIdx).ToString("0.0", Inv) + " s (" + (samples[maxQIdx].AltM / 1000.0).ToString("0.0", Inv) + " km)", "jump_q", Amber, x, y, w, dy); y += (int)Math.Round(dy);
            if (y + 12 > bottom) return;
            StatRow(g, "MAX LOAD", maxLoadIdx, FmtKN(maxLoadVal) + " kN @ T+" + RelAt(maxLoadIdx).ToString("0.0", Inv) + " s (" + (maxLoadVal / Math.Max(1.0, samples[maxLoadIdx].MassKg * G0)).ToString("0.00", Inv) + "g)", "jump_load", Pink, x, y, w, dy); y += (int)Math.Round(dy);
            if (y + 12 > bottom) return;
            StatRow(g, "PEAK HEAT", maxHeatIdx, FmtFlux(maxHeatFluxVal) + " @ T+" + (maxHeatIdx >= 0 ? RelAt(maxHeatIdx).ToString("0.0", Inv) : "\u2014") + " s", "jump_heat", Amber, x, y, w, dy); y += (int)Math.Round(dy);
            if (y + 12 > bottom) return;
            StatRow(g, "PEAK TEMP", maxCritIdx, maxCriticalKVal.ToString("0", Inv) + " K @ T+" + (maxCritIdx >= 0 ? RelAt(maxCritIdx).ToString("0.0", Inv) : "\u2014") + " s", "jump_crit", Pink, x, y, w, dy); y += (int)Math.Round(dy);
            if (y + 12 > bottom) return;
            StatRow(g, "MAX STRESS", maxJointIdx, (maxJointUtilVal * 100.0).ToString("0.0", Inv) + "% @ T+" + (maxJointIdx >= 0 ? RelAt(maxJointIdx).ToString("0.0", Inv) : "\u2014") + " s", "jump_joint", Mint, x, y, w, dy);
        }

        sealed class PartCardInfo
        {
            public string Name = "";
            public GeoPart Geo;
            public int SampleIdx = -1;
            public double Temp, Core, Limit, Ablated, Mass, Fuel;
            public V3 Force = new V3(0, 0, 0), Point = new V3(0, 0, 0);
            public V3 Arm = new V3(0, 0, 0), Moment = new V3(0, 0, 0);
        }

        bool BuildPartCard(string name, out PartCardInfo info)
        {
            info = null;
            AeroSample s = CurSample();
            if (s == null || currentGeometry == null || string.IsNullOrEmpty(name) || !s.HasParts || s.PartIds.Length == 0) return false;
            GeoPart gp = null;
            int gi = -1;
            for (int k = 0; k < currentGeometry.Parts.Count; k++)
            {
                if (currentGeometry.Parts[k].Name == name) { gp = currentGeometry.Parts[k]; gi = k; break; }
            }
            int si = -1;
            if (gp != null) si = PartStateIndex(s, currentGeometry, gi, gp);
            if (si < 0)
            {
                for (int k = 0; k < s.PartIds.Length; k++) { if (s.PartIds[k] == name) { si = k; break; } }
            }
            if (si >= 0 && si < s.PartIds.Length)
            {
                if (gp == null)
                {
                    for (int k = 0; k < currentGeometry.Parts.Count; k++)
                    {
                        if (currentGeometry.Parts[k].Name == s.PartIds[si]) { gp = currentGeometry.Parts[k]; gi = k; break; }
                    }
                }
                info = new PartCardInfo
                {
                    Name = s.PartIds[si], Geo = gp, SampleIdx = si,
                    Temp = ArrAt(s.PartTempsK, si), Core = ArrAt(s.PartCoreK, si), Limit = ArrAt(s.PartLimitsK, si),
                    Ablated = ArrAt(s.PartAblatedKg, si), Mass = ArrAt(s.PartMassKg, si), Fuel = ArrAt(s.PartFuelKg, si),
                    Force = si < s.PartForcesN.Length ? s.PartForcesN[si] : new V3(0, 0, 0),
                    Point = si < s.PartPointsM.Length ? s.PartPointsM[si] : new V3(0, 0, 0)
                };
                info.Arm = PartArmM(s, si, currentGeometry);
                info.Moment = PartMomentNm(s, si, currentGeometry);
                return true;
            }
            // Still allow geometry-only detail when a legacy CSV has no per-part arrays.
            if (gp != null)
            {
                info = new PartCardInfo { Name = name, Geo = gp, SampleIdx = -1 };
                return true;
            }
            return false;
        }

        static string PartFlagsText(GeoPart gp)
        {
            if (gp == null) return "—";
            var names = new List<string>();
            if (gp.IsCone) names.Add("cone");
            else if (gp.IsWing) names.Add("wing");
            else if (!gp.IsRound) names.Add("box");
            else names.Add("round");
            if (gp.IsHeatShield) names.Add("shield");
            if ((gp.Flags & 16) != 0) names.Add("chute");
            return string.Join("+", names.ToArray());
        }

        void PaintPartCard(Graphics g, Rectangle area)
        {
            string name = !string.IsNullOrEmpty(selectedPartName) ? selectedPartName : hoverPartName;
            PartCardInfo info;
            if (!BuildPartCard(name, out info)) return;
            bool pinned = !string.IsNullOrEmpty(selectedPartName) && selectedPartName == info.Name;
            int w = Math.Min(344, Math.Max(286, area.Width - 16));
            int h = 174;
            int x = area.Right - w - 8, y = area.Y + 74;
            Rectangle rect = new Rectangle(x, y, w, h);
            hits["part_card"] = rect;
            RoundRect(g, Color.FromArgb(242, Card), pinned ? Mint : Line, rect, 6);
            Label(g, "PART DETAIL", x + 12, y + 8, 90, pinned ? Mint : Muted, 9.5f, true);
            Label(g, info.Name, x + 88, y + 6, w - 140, Ink, 11.5f, true);
            LabelRight(g, pinned ? "PINNED" : "HOVER", x + w - 12, y + 9, pinned ? Mint : Amber, 9f, true);
            int ly = y + 28;
            GeoPart gp = info.Geo;
            string geoLine;
            if (gp != null)
            {
                string stg = gp.PartStage >= 0 && currentGeometry != null && !currentGeometry.Fallback ? ("STG " + (gp.PartStage + 1).ToString(Inv) + "  ·  ") : "";
                geoLine = stg + PartFlagsText(gp) + "  ·  " + gp.DX.ToString("0.00", Inv) + " × " + gp.DY.ToString("0.00", Inv) + " × " + gp.DZ.ToString("0.00", Inv) + " m";
            }
            else geoLine = "no geometry metadata";
            Label(g, geoLine, x + 12, ly, w - 24, Muted, 9.5f);
            ly += 16;
            if (info.SampleIdx >= 0)
            {
                double limit = info.Limit > 0.0 ? info.Limit : 1500.0;
                double tr = info.Temp / limit;
                Color tcol = tr >= 1.0 ? Pink : (tr >= 0.8 ? Amber : TempHeatColor(info.Temp));
                Label(g, "SKIN", x + 12, ly, 40, Muted, 9.5f, true);
                Label(g, info.Temp.ToString("0", Inv) + " K / " + limit.ToString("0", Inv) + " K", x + 52, ly, 170, tcol, 10.5f, true);
                LabelRight(g, (tr * 100.0).ToString("0", Inv) + "%", x + w - 12, ly, tr >= 0.8 ? tcol : Muted, 9.5f, false);
                Meter(g, x + 12, ly + 14, w - 24, 3, tr, tcol);
                ly += 21;
                bool hasCore = info.Core > 0.0;
                double cr = hasCore ? info.Core / limit : 0.0;
                Color ccol = !hasCore ? Muted : (cr >= 1.0 ? Pink : (cr >= 0.8 ? Amber : Ink));
                string coreTxt = hasCore
                    ? info.Core.ToString("0", Inv) + " K / " + limit.ToString("0", Inv) + " K (" + (cr * 100.0).ToString("0", Inv) + "%)" + (info.Core > info.Temp + 5.0 ? "  ▲ soak" : "")
                    : "— no core";
                Label(g, "CORE", x + 12, ly, 40, Muted, 9.5f, true);
                Label(g, coreTxt, x + 52, ly, w - 64, ccol, 10f, true);
                if (hasCore) Meter(g, x + 12, ly + 14, w - 24, 3, cr, ccol == Muted ? Blue : ccol);
                ly += 21;
                Label(g, "MASS " + (info.Mass / 1000.0).ToString("0.00", Inv) + " t  ·  FUEL " + (info.Fuel / 1000.0).ToString("0.00", Inv) + " t  ·  ABL " + info.Ablated.ToString("0.00", Inv) + " kg", x + 12, ly, w - 24, Ink, 9.3f);
                ly += 15;
                Label(g, "FORCE " + FmtForceShort(info.Force.Length()) + "  ·  x " + FmtSigned(info.Force.X / 1000.0, "0.00") + "  y " + FmtSigned(info.Force.Y / 1000.0, "0.00") + "  z " + FmtSigned(info.Force.Z / 1000.0, "0.00") + " kN", x + 12, ly, w - 24, Ink, 9.3f);
                ly += 15;
                Label(g, "POINT (" + info.Point.X.ToString("0.00", Inv) + ", " + info.Point.Y.ToString("0.00", Inv) + ", " + info.Point.Z.ToString("0.00", Inv) + ")   ARM (" + info.Arm.X.ToString("0.00", Inv) + ", " + info.Arm.Y.ToString("0.00", Inv) + ", " + info.Arm.Z.ToString("0.00", Inv) + ") m", x + 12, ly, w - 24, Muted, 8.8f);
                ly += 15;
                double my = info.Moment.Y / 1000.0, mm = info.Moment.Length() / 1000.0;
                Color mcol = Math.Abs(my) < 1e-4 ? Muted : (my > 0 ? Amber : Blue);
                Label(g, "MOMENT  My " + FmtSigned(my, "+0.00;-0.00") + " kN·m  ·  |M| " + mm.ToString("0.00", Inv) + " kN·m", x + 12, ly, w - 24, mcol, 9.5f, true);
                ly += 15;
                Label(g, "x " + FmtSigned(info.Moment.X / 1000.0, "+0.00;-0.00") + "  y " + FmtSigned(info.Moment.Y / 1000.0, "+0.00;-0.00") + "  z " + FmtSigned(info.Moment.Z / 1000.0, "+0.00;-0.00") + " kN·m  (r × F about COM)", x + 12, ly, w - 24, Muted, 8.8f);
            }
            else
            {
                Label(g, "per-part arrays unavailable (legacy 35-column CSV)", x + 12, ly + 8, w - 24, Muted, 10f);
            }
        }

        // ---------------------------------------------------- CFD reference view

        static double CfdSample(CfdDataset d, double x, double y)
        {
            if (d == null || d.Nx < 2 || d.Ny < 2) return double.NaN;
            if (Math.Sqrt(x * x + y * y) <= d.BodyRadiusOverD) return double.NaN;
            double fx = (x - d.XMin) / Math.Max(1e-9, d.XMax - d.XMin) * (d.Nx - 1);
            double fy = (y - d.YMin) / Math.Max(1e-9, d.YMax - d.YMin) * (d.Ny - 1);
            if (fx < 0 || fy < 0 || fx > d.Nx - 1 || fy > d.Ny - 1) return double.NaN;
            int i0 = Math.Min(d.Nx - 2, (int)Math.Floor(fx));
            int j0 = Math.Min(d.Ny - 2, (int)Math.Floor(fy));
            double tx = fx - i0, ty = fy - j0;
            double v00 = d.FieldMach[j0 * d.Nx + i0], v10 = d.FieldMach[j0 * d.Nx + i0 + 1];
            double v01 = d.FieldMach[(j0 + 1) * d.Nx + i0], v11 = d.FieldMach[(j0 + 1) * d.Nx + i0 + 1];
            if (double.IsNaN(v00) || double.IsNaN(v10) || double.IsNaN(v01) || double.IsNaN(v11)) return double.NaN;
            return v00 * (1 - tx) * (1 - ty) + v10 * tx * (1 - ty) + v01 * (1 - tx) * ty + v11 * tx * ty;
        }

        Bitmap GetCfdBitmap(CfdDataset d, int mapW, int mapH)
        {
            if (d == null) return null;
            int bw = Math.Min(240, Math.Max(100, mapW / 2));
            int bh = Math.Max(40, (int)Math.Round(bw * (double)mapH / Math.Max(1, mapW)));
            string key = d.Case + ":" + bw + "x" + bh;
            Bitmap bmp;
            if (cfdBitmapCache.TryGetValue(key, out bmp)) return bmp;
            bmp = new Bitmap(bw, bh, System.Drawing.Imaging.PixelFormat.Format24bppRgb);
            double maxM = Math.Max(0.05, d.MachMax);
            for (int py = 0; py < bh; py++)
            {
                double y = d.YMax - (py + 0.5) / bh * (d.YMax - d.YMin);
                for (int px = 0; px < bw; px++)
                {
                    double x = d.XMin + (px + 0.5) / bw * (d.XMax - d.XMin);
                    double m = CfdSample(d, x, y);
                    bmp.SetPixel(px, py, double.IsNaN(m) ? C(0x05090f) : CfdColor(m / maxM));
                }
            }
            cfdBitmapCache[key] = bmp;
            return bmp;
        }

        static PointF CfdMapPoint(CfdDataset d, Rectangle map, double xOverD, double yOverD)
        {
            double fx = (xOverD - d.XMin) / Math.Max(1e-9, d.XMax - d.XMin);
            double fy = (yOverD - d.YMin) / Math.Max(1e-9, d.YMax - d.YMin);
            return new PointF((float)(map.X + fx * map.Width), (float)(map.Y + (1.0 - fy) * map.Height));
        }

        void PaintCfdField(Graphics g, Rectangle r)
        {
            Box(g, Card, r);
            using (var p = new Pen(Line, 1f)) g.DrawRectangle(p, r.X, r.Y, r.Width - 1, r.Height - 1);
            Label(g, "CFD REFERENCE  /  MACH FIELD", r.X + 14, r.Y + 10, r.Width - 180, Ink, 13f, true);
            LabelRight(g, "OFFLINE SU2 RANS", r.Right - 14, r.Y + 12, Mint, 10f, true);
            CfdDataset d = CurrentCfd();
            if (d == null)
            {
                Label(g, cfdSets.Count == 0 ? "NO CFD DATASETS" : "NO CASE SELECTED", r.X + 16, r.Y + 80, r.Width - 32, Amber, 12f, true);
                Label(g, "cfd dir: " + cfdDir, r.X + 16, r.Y + 108, r.Width - 32, Muted, 9.5f);
                Label(g, "Run Tools/AeroCfd/export_cfd_view.py to produce *.cfd.json", r.X + 16, r.Y + 130, r.Width - 32, Muted, 9.5f);
                return;
            }
            Label(g, d.Title + "  /  " + d.Solver, r.X + 14, r.Y + 32, r.Width - 28, Muted, 10f);
            int padX = 20;
            int mapW = r.Width - padX * 2;
            int mapH = (int)Math.Round(mapW * (d.YMax - d.YMin) / Math.Max(1e-9, d.XMax - d.XMin));
            int maxH = r.Height - 56 - 190;
            if (mapH > maxH && maxH > 100)
            {
                mapH = maxH;
                mapW = (int)Math.Round(mapH * (d.XMax - d.XMin) / Math.Max(1e-9, d.YMax - d.YMin));
            }
            int mapX = r.X + (r.Width - mapW) / 2;
            int mapY = r.Y + 56;
            Rectangle map = new Rectangle(mapX, mapY, mapW, mapH);
            Box(g, C(0x05090f), map);
            Bitmap bmp = GetCfdBitmap(d, mapW, mapH);
            if (bmp != null)
            {
                InterpolationMode oldInterp = g.InterpolationMode;
                System.Drawing.Drawing2D.PixelOffsetMode oldPixel = g.PixelOffsetMode;
                g.InterpolationMode = InterpolationMode.HighQualityBilinear;
                g.PixelOffsetMode = System.Drawing.Drawing2D.PixelOffsetMode.Half;
                g.DrawImage(bmp, map);
                g.InterpolationMode = oldInterp;
                g.PixelOffsetMode = oldPixel;
            }
            GraphicsState state = g.Save();
            g.SetClip(map);
            foreach (CfdContour c in d.Contours)
            {
                Color col = c.Major ? Mint : Color.FromArgb(112, 226, 240, 255);
                using (var pen = new Pen(col, c.Major ? 2.1f : 1.0f))
                {
                    foreach (double[] poly in c.Polylines)
                    {
                        int n = poly.Length / 2;
                        if (n < 2) continue;
                        PointF[] pts = new PointF[n];
                        for (int i = 0; i < n; i++) pts[i] = CfdMapPoint(d, map, poly[2 * i], poly[2 * i + 1]);
                        g.DrawLines(pen, pts);
                    }
                }
            }
            PointF center = CfdMapPoint(d, map, 0.0, 0.0);
            double rad = d.BodyRadiusOverD / Math.Max(1e-9, d.XMax - d.XMin) * map.Width;
            using (var bodyBrush = new SolidBrush(C(0x05090f)))
                g.FillEllipse(bodyBrush, (float)(center.X - rad), (float)(center.Y - rad), (float)(2 * rad), (float)(2 * rad));
            double cpSpan = Math.Max(1e-6, d.CpMax - d.CpMin);
            for (int i = 0; i < d.Surface.Count; i++)
            {
                CfdSurfacePoint a = d.Surface[i], b = d.Surface[(i + 1) % d.Surface.Count];
                PointF pa = CfdMapPoint(d, map, a.XOverD, a.YOverD);
                PointF pb = CfdMapPoint(d, map, b.XOverD, b.YOverD);
                double ddx = pa.X - pb.X, ddy = pa.Y - pb.Y;
                if (ddx * ddx + ddy * ddy > 400.0) continue;
                using (var pen = new Pen(CfdColor((a.Cp - d.CpMin) / cpSpan), 3.4f))
                {
                    pen.StartCap = LineCap.Round; pen.EndCap = LineCap.Round;
                    g.DrawLine(pen, pa, pb);
                }
            }
            g.Restore(state);
            using (var p = new Pen(Line, 1.2f)) g.DrawRectangle(p, map.X, map.Y, map.Width - 1, map.Height - 1);
            Box(g, Color.FromArgb(230, Card), map.X + 6, map.Y + 6, 86, 18);
            Label(g, "MACH FIELD", map.X + 11, map.Y + 9, 80, Ink, 9f, true);
            Box(g, Color.FromArgb(230, Card), map.Right - 74, map.Bottom - 24, 68, 18);
            Label(g, "FLOW  \u2192", map.Right - 68, map.Bottom - 21, 62, Blue, 9f, true);

            // Legends under the map: Mach field bar and surface Cp ring bar.
            int barY = map.Bottom + 22;
            Label(g, "MACH FIELD", map.X, barY - 16, 140, Muted, 9f, true);
            for (int k = 0; k < 24; k++) Box(g, CfdColor((k + 0.5) / 24.0), map.X + k * 9, barY, 10, 10);
            using (var p = new Pen(Line, 1f)) g.DrawRectangle(p, map.X, barY, 216, 10);
            Label(g, "0.00", map.X, barY + 12, 50, Muted, 9f);
            LabelRight(g, d.MachMax.ToString("0.00", Inv), map.X + 216, barY + 12, Ink, 9f, true);
            int cpBarX = map.X + 250;
            Label(g, "SURFACE Cp (RING)", cpBarX, barY - 16, 170, Muted, 9f, true);
            for (int k = 0; k < 20; k++) Box(g, CfdColor((k + 0.5) / 20.0), cpBarX + k * 6, barY, 7, 10);
            using (var p = new Pen(Line, 1f)) g.DrawRectangle(p, cpBarX, barY, 120, 10);
            Label(g, d.CpMin.ToString("+0.00;-0.00;0.00", Inv), cpBarX, barY + 12, 60, Muted, 9f);
            LabelRight(g, d.CpMax.ToString("+0.00;-0.00;0.00", Inv), cpBarX + 120, barY + 12, Ink, 9f, true);

            int y = barY + 36;
            Label(g, "CASE " + d.Case + "  /  M " + d.Mach.ToString("0.00", Inv) + "  /  AoA " + d.AlphaDeg.ToString("0.0", Inv)
                + " deg  /  Re " + d.Reynolds.ToString("0.00E+00", Inv) + "  /  " + d.MeshCells + " cells  /  " + d.Iterations + " iter",
                r.X + 14, y, r.Width - 28, Ink, 9.5f, true);
            y += 19;
            Label(g, "CD " + d.FinalCd.ToString("0.000", Inv) + "  /  Cl " + d.FinalCl.ToString("+0.0000;-0.0000;0.0000", Inv)
                + "  /  Cp " + d.CpMin.ToString("+0.00;-0.00;0.00", Inv) + " .. " + d.CpMax.ToString("+0.00;-0.00;0.00", Inv)
                + "  /  " + d.Scheme, r.X + 14, y, r.Width - 28, Mint, 9.5f);
            y += 20;
            if (!string.IsNullOrEmpty(d.Notes))
            {
                TextRenderer.DrawText(g, d.Notes, F(9f, false), new Rectangle(r.X + 14, y, r.Width - 28, 42), Amber,
                        TextFormatFlags.WordBreak | TextFormatFlags.NoPrefix | TextFormatFlags.EndEllipsis);
                y += 46;
            }
            Label(g, "OFFLINE SU2 REFERENCE  /  " + (cfdPinned ? "PINNED" : "NEAREST MACH") + "  /  NOT CURRENT VESSEL",
                r.X + 14, r.Bottom - 26, r.Width - 28, Amber, 9f, true);
        }

        void DrawCfdLineChart(Graphics g, Rectangle r, string title, double[] xs, double[] ys, Color tint, string kind)
        {
            Box(g, C(0x0f1928), r);
            using (var p = new Pen(Line, 1f)) g.DrawRectangle(p, r.X, r.Y, r.Width - 1, r.Height - 1);
            Label(g, title, r.X + 9, r.Y + 5, r.Width - 18, tint, 10f, true);
            if (xs == null || ys == null || xs.Length < 2 || ys.Length < 2)
            {
                Label(g, "no data", r.X + 12, r.Y + 30, r.Width - 24, Muted, 9.5f);
                return;
            }
            Rectangle plot = new Rectangle(r.X + 48, r.Y + 26, r.Width - 62, r.Height - 48);
            double x0 = xs[0], x1 = xs[xs.Length - 1];
            if (x1 <= x0) x1 = x0 + 1.0;
            double lo = 0.0, hi = 0.0;
            int n = Math.Min(xs.Length, ys.Length);
            for (int i = 0; i < n; i++)
            {
                if (double.IsNaN(ys[i])) continue;
                lo = Math.Min(lo, ys[i]);
                hi = Math.Max(hi, ys[i]);
            }
            if (hi - lo < 1e-7) { lo -= 0.01; hi += 0.01; }
            using (var gridPen = new Pen(GridLine, 1f))
            {
                for (int k = 0; k <= 4; k++)
                {
                    int gy = plot.Y + plot.Height * k / 4;
                    g.DrawLine(gridPen, plot.X, gy, plot.Right, gy);
                    int gx = plot.X + plot.Width * k / 4;
                    g.DrawLine(gridPen, gx, plot.Y, gx, plot.Bottom);
                }
            }
            using (var axisPen = new Pen(Line, 1f)) g.DrawRectangle(axisPen, plot.X, plot.Y, plot.Width, plot.Height);
            for (int k = 0; k <= 4; k++)
            {
                double xv = x0 + (x1 - x0) * k / 4.0;
                string xsLabel = Math.Abs(xv) >= 1000 ? xv.ToString("0", Inv) : xv.ToString("0.##", Inv);
                int lx = plot.X + plot.Width * k / 4;
                LabelRight(g, xsLabel, lx + 18, plot.Bottom + 4, Muted, 8.5f);
                double yv = lo + (hi - lo) * (4 - k) / 4.0;
                string ysLabel = Math.Abs(yv) >= 100 ? yv.ToString("0", Inv) : yv.ToString("0.##", Inv);
                LabelRight(g, ysLabel, plot.X - 4, plot.Y + plot.Height * k / 4 - 6, Muted, 8.5f);
            }
            if (lo < 0 && hi > 0)
            {
                int zy = plot.Y + (int)Math.Round(plot.Height * hi / (hi - lo));
                using (var zeroPen = new Pen(Color.FromArgb(150, Muted), 1f)) g.DrawLine(zeroPen, plot.X, zy, plot.Right, zy);
            }
            PointF[] pts = new PointF[n];
            for (int i = 0; i < n; i++)
            {
                double xv = xs[i], yv = double.IsNaN(ys[i]) ? 0.0 : ys[i];
                pts[i] = new PointF((float)(plot.X + (xv - x0) / (x1 - x0) * plot.Width),
                    (float)(plot.Y + (hi - yv) / (hi - lo) * plot.Height));
            }
            using (var pen = new Pen(tint, 2f))
            {
                pen.LineJoin = LineJoin.Round;
                g.DrawLines(pen, pts);
            }
        }

        void PaintCfdSurface(Graphics g, Rectangle r)
        {
            Box(g, Card, r);
            using (var p = new Pen(Line, 1f)) g.DrawRectangle(p, r.X, r.Y, r.Width - 1, r.Height - 1);
            Label(g, "SURFACE Cp  /  CASE DATA", r.X + 14, r.Y + 10, r.Width - 150, Ink, 13f, true);
            LabelRight(g, "NOT LIVE VESSEL", r.Right - 14, r.Y + 12, Amber, 10f, true);
            CfdDataset d = CurrentCfd();
            if (d == null)
            {
                Label(g, "No CFD dataset loaded", r.X + 14, r.Y + 70, r.Width - 28, Muted, 10f);
                return;
            }
            int cx = r.X + 14, cy = r.Y + 34;
            for (int i = 0; i < cfdSets.Count && cx < r.Right - 80; i++)
            {
                string cl = cfdSets[i].Case + "  M" + cfdSets[i].Mach.ToString("0.00", Inv);
                Size sz = Measure(g, cl, 9.5f, true);
                Rectangle chip = new Rectangle(cx, cy, sz.Width + 18, 22);
                hits["cfdcase" + i] = chip;
                bool active = i == cfdIndex;
                RoundRect(g, active ? Color.FromArgb(45, Blue) : Btn, active ? Color.FromArgb(150, Blue) : Line, chip, 4);
                Label(g, cl, chip.X + 9, chip.Y + 4, sz.Width + 2, active ? Blue : Muted, 9.5f, true);
                cx = chip.Right + 6;
            }
            List<double> theta = new List<double>(), cp = new List<double>();
            foreach (CfdSurfacePoint s in d.Surface) { theta.Add(s.ThetaDeg); cp.Add(s.Cp); }
            int top = r.Y + 66;
            int totalH = r.Bottom - 10 - top;
            int h1 = Math.Max(120, (int)(totalH * 0.38));
            int h2 = Math.Max(90, (int)(totalH * 0.28));
            int h3 = Math.Max(80, totalH - h1 - h2 - 12);
            DrawCfdLineChart(g, new Rectangle(r.X + 14, top, r.Width - 28, h1), "SURFACE Cp / THETA deg",
                theta.ToArray(), cp.ToArray(), Blue, "cp");
            DrawCfdLineChart(g, new Rectangle(r.X + 14, top + h1 + 6, r.Width - 28, h2), "MACH / X/D  (CUT Y/D 0.75)",
                d.CutX, d.CutMach, Mint, "mach");
            DrawCfdLineChart(g, new Rectangle(r.X + 14, top + h1 + h2 + 12, r.Width - 28, h3), "CD / ITERATION",
                d.ConvIter, d.ConvCd, Amber, "cd");
        }

        void PaintPartTable(Graphics g, Rectangle r)
        {
            Box(g, Card, r);
            PartRowHits.Clear();
            Array.Clear(partSortRects, 0, partSortRects.Length);
            string[] sortLabels = { "LOAD", "TEMP", "MOMENT", "ORDER" };
            int xSort = r.Right - 14;
            for (int i = 3; i >= 0; i--)
            {
                Size sz = Measure(g, sortLabels[i], 9f, true);
                int bw = sz.Width + 14;
                Rectangle br = new Rectangle(xSort - bw, r.Y + 9, bw, 22);
                partSortRects[i] = br;
                hits["psort" + i] = br;
                bool active = partSort == i;
                bool hover = hoverKey == "psort" + i;
                Color accent = i == 0 ? Mint : (i == 1 ? Amber : (i == 2 ? Purple : Blue));
                RoundRect(g, active ? Color.FromArgb(42, accent) : (hover ? BtnHover : Btn), active ? Color.FromArgb(140, accent) : Line, br, 4);
                Label(g, sortLabels[i], br.X + 7, br.Y + 4, sz.Width + 2, active ? accent : (hover ? Ink : Muted), 9f, true);
                xSort = br.X - 4;
            }
            int titleW = Math.Max(40, xSort - 8 - (r.X + 14));
            string tableTitle = titleW >= 220 ? "PART LOADS / \u9010\u4EF6\u8F7D\u8377\u4E0E\u70ED"
                : (titleW >= 148 ? "PARTS / \u9010\u4EF6\u8F7D\u8377" : "\u9010\u4EF6\u8F7D\u8377");
            Label(g, tableTitle, r.X + 14, r.Y + 10, titleW, Ink, 13f, true);
            if (titleW >= 280) LabelRight(g, "SORT", xSort - 4, r.Y + 14, Muted, 9.5f, true);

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
            else if (partSort == 2)
            {
                double[] mags = new double[n];
                for (int i = 0; i < n; i++) mags[i] = PartMomentNm(s, i, currentGeometry).Length();
                Array.Sort(order, delegate(int a, int b)
                {
                    int c = mags[b].CompareTo(mags[a]);
                    return c != 0 ? c : PartForceMag(s, b).CompareTo(PartForceMag(s, a));
                });
            }
            int x = r.X + 14, w = r.Width - 28;
            int idxX = x;
            int nameX = x + 21;
            int nameW = Math.Max(56, (int)(w * 0.19));
            int stgX = nameX + nameW;
            int stgW = 24;
            int tempX = stgX + stgW;
            int tempW = Math.Max(78, (int)(w * 0.195));
            int loadX = tempX + tempW;
            int loadW = Math.Max(48, (int)(w * 0.115));
            int vecX = loadX + loadW;
            int vecW = Math.Max(60, (int)(w * 0.155));
            int momX = vecX + vecW;
            int momW = Math.Max(56, (int)(w * 0.135));
            int massX = momX + momW;
            int massW = Math.Max(40, x + w - massX);

            int headY = r.Y + 40;
            Label(g, "#", idxX, headY, 20, Muted, 9f, true);
            Label(g, "PART", nameX, headY, nameW - 4, Muted, 9f, true);
            Label(g, "STG", stgX, headY, stgW - 2, Muted, 9f, true);
            Label(g, "TEMP K", tempX, headY, tempW - 4, Muted, 9f, true);
            Label(g, "LOAD", loadX, headY, loadW - 4, Muted, 9f, true);
            Label(g, vecW < 86 ? "FORCE kN" : "FORCE kN x/y/z", vecX, headY, vecW - 2, Muted, 8.8f, true);
            Label(g, momW < 76 ? "My kN\u00B7m" : "MOMENT My", momX, headY, momW - 2, Muted, 8.8f, true);
            Label(g, massW < 66 ? "MASS" : "MASS/FUEL", massX, headY, massW, Muted, 8.8f, true);
            Box(g, GridLine, x, headY + 18, w, 1);

            int rowH = 31;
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
                double core = ArrAt(s.PartCoreK, idx);
                V3 f = idx < s.PartForcesN.Length ? s.PartForcesN[idx] : new V3(0, 0, 0);
                double mag = f.Length();
                double fr = maxForce > 1.0e-9 ? mag / maxForce : 0.0;
                Color tcol = tr >= 1.0 ? Pink : (tr >= 0.8 ? Amber : TempHeatColor(temp));
                Color lcol = LoadHeatColor(fr);
                string pid = (idx < s.PartIds.Length && s.PartIds[idx] != null && s.PartIds[idx].Length > 0) ? s.PartIds[idx] : "part";
                bool selRow = !string.IsNullOrEmpty(selectedPartName) && selectedPartName == pid;
                bool hovRow = !selRow && !string.IsNullOrEmpty(hoverPartName) && hoverPartName == pid;
                if (selRow) Box(g, Color.FromArgb(26, Mint), x, y, w, rowH - 1);
                else if (hovRow) Box(g, Color.FromArgb(20, BtnHover), x, y, w, rowH - 1);
                if (selRow) Box(g, Mint, x, y, 2, rowH - 1);

                Label(g, (idx + 1).ToString(Inv), idxX, y + 7, 20, selRow ? Mint : Muted, 9.5f);
                int stg = -1;
                if (currentGeometry != null)
                {
                    for (int k = 0; k < currentGeometry.Parts.Count; k++)
                    {
                        if (string.Equals(currentGeometry.Parts[k].Name, pid, StringComparison.Ordinal)) { stg = currentGeometry.Parts[k].PartStage; break; }
                    }
                    if (stg < 0 && idx < currentGeometry.Parts.Count) stg = currentGeometry.Parts[idx].PartStage;
                }
                Color pcol = tr >= 0.95 ? Pink : (selRow ? Mint : Ink);
                Label(g, pid, nameX, y + 2, nameW - 4, pcol, 10.5f, true);
                if (stg >= 0) Label(g, (stg + 1).ToString(Inv), stgX, y + 7, stgW - 2, Muted, 9.5f);
                else Label(g, "\u2014", stgX, y + 7, stgW - 2, Muted, 9.5f);

                Label(g, temp.ToString("0", Inv) + " K", tempX, y + 1, tempW - 38, tcol, 10f, true);
                LabelRight(g, (tr * 100.0).ToString("0", Inv) + "%", tempX + tempW - 6, y + 2, tr >= 0.8 ? tcol : Muted, 8.8f, false);
                Meter(g, tempX, y + 13, tempW - 10, 3, tr, tcol);
                if (core > 0.0 && idx < s.PartCoreK.Length)
                {
                    double cr = core / limit;
                    Color ccol = cr >= 1.0 ? Pink : (cr >= 0.8 ? Amber : (core > temp + 5.0 ? Blue : Muted));
                    string ct = "core " + core.ToString("0", Inv) + " K" + (core > temp + 5.0 ? " \u25B2" : "");
                    Label(g, ct, tempX, y + 17, tempW - 6, ccol, 8.8f);
                }
                else
                {
                    Label(g, "core \u2014", tempX, y + 17, tempW - 6, WithAlpha(Muted, 130), 8.8f);
                }
                Label(g, FmtForceShort(mag), loadX, y + 2, loadW - 2, lcol, 10f, true);
                Meter(g, loadX, y + 14, loadW - 6, 3, fr, lcol);
                Label(g, FmtSigned(f.X / 1000.0, "0.0") + "/" + FmtSigned(f.Y / 1000.0, "0.0") + "/" + FmtSigned(f.Z / 1000.0, "0.0"),
                    vecX, y + 8, vecW - 2, Muted, 8.8f);
                V3 mom = PartMomentNm(s, idx, currentGeometry);
                double my = mom.Y / 1000.0;
                Color mcol = Math.Abs(my) < 1e-4 ? Muted : (my > 0 ? Amber : Blue);
                Label(g, FmtSigned(my, "+0.0;-0.0"), momX, y + 2, momW - 2, mcol, 9.5f, true);
                Label(g, "|M| " + (mom.Length() / 1000.0).ToString("0.0", Inv), momX, y + 17, momW - 2, WithAlpha(Muted, 160), 8.6f);
                double mass = ArrAt(s.PartMassKg, idx), fuel = ArrAt(s.PartFuelKg, idx), abl = ArrAt(s.PartAblatedKg, idx);
                Label(g, "m" + (mass / 1000.0).ToString("0.00", Inv) + " f" + (fuel / 1000.0).ToString("0.00", Inv), massX, y + 1, massW, Ink, 8.8f);
                Label(g, "abl " + abl.ToString("0.00", Inv) + " kg", massX, y + 16, massW, abl > 0.0 ? Amber : Muted, 8.5f);
                PartRowHits.Add(new PartRowHit { Index = idx, Name = pid, Rect = new Rectangle(x, y, w, rowH - 1) });
            }
            int footY = r.Bottom - footerH + 3;
            string foot = "rows " + (partScroll + 1).ToString(Inv) + "\u2013" + last.ToString(Inv) + " / " + n.ToString(Inv) +
                "  \u00B7  max part load " + FmtForceShort(maxForce) + "  \u00B7  sort " + sortLabels[Math.Max(0, Math.Min(3, partSort))];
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
                TelemetrySample tl = TelemetryFor(CurSample());
                if (tl != null) left += "   \u00B7   " + GuidanceKindName(tl.GuidanceKind) + "/" + GuidancePhaseName(tl.GuidanceKind, tl.GuidancePhase);
            }
            Label(g, left, 26, top + 10, W / 2 + 60, Ink, 11.5f, true);
            string right = "\u7A97\u53E3 " + windowSec.ToString("0", Inv) + " s  \u00B7  \u6EDA\u8F6E\u7F29\u653E  \u00B7  \u62D6\u52A8\u65F6\u95F4\u8F74\u67E5\u770B\u5386\u53F2  \u00B7  \u53CC\u51FB\u56DE\u5230\u6700\u65B0";
            LabelRight(g, right, W - 26, top + 10, Muted, 10.5f);
            int tx = 26, tw = W - 52, ty = top + 36;
            timelineRect = new Rectangle(tx, ty, tw, 18);
            Box(g, GridLine, tx, ty + 6, tw, 4);
            if (samples.Count == 0) return;
            int n = samples.Count;
            // Linked telemetry guidance-kind phase band behind the timeline bar.
            List<TelemetrySample> phaseSamples = TelemetrySamplesFor(samples[n - 1]);
            if (phaseSamples.Count > 0 && n > 1)
            {
                double durPh = SessionDuration();
                if (durPh > 1e-6)
                {
                    for (int pi = 0; pi + 1 < phaseSamples.Count; pi++)
                    {
                        double ta = phaseSamples[pi].Time - tBase;
                        double tb = phaseSamples[pi + 1].Time - tBase;
                        if (tb <= 0.0 || ta >= durPh || tb <= ta) continue;
                        double a = Math.Max(0.0, ta), b2 = Math.Min(durPh, tb);
                        if (b2 <= a) continue;
                        int xa = tx + (int)Math.Round(tw * a / durPh);
                        int xb = tx + (int)Math.Round(tw * b2 / durPh);
                        if (xb - xa < 1) continue;
                        Box(g, Color.FromArgb(165, PhaseBandColor(phaseSamples[pi].GuidanceKind)), xa, ty + 5, xb - xa, 6);
                    }
                }
            }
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
            int lastTick = -1000000;
            for (int i = 0; i < n; i++)
            {
                if (!samples[i].Limited) continue;
                int x = tx + (n > 1 ? (int)Math.Round(tw * i / (double)(n - 1)) : 0);
                if (x - lastTick < 2) continue;
                lastTick = x;
                Box(g, Pink, x, ty + 12, 2, 5);
            }
            // Session alarm samples above the track: amber warning, pink critical.
            if (n > 1 && alarmSampleIdx.Count > 0)
            {
                int lastWarnX = -1000000;
                foreach (int idx in alarmSampleIdx)
                {
                    if (idx < 0 || idx >= n || WorstAlarmSeverity(samples[idx]) >= 2) continue;
                    int x = tx + (int)Math.Round(tw * idx / (double)(n - 1));
                    if (x - lastWarnX < 2) continue;
                    lastWarnX = x;
                    using (var b = new SolidBrush(Amber)) g.FillRectangle(b, x, ty - 5, 2, 6);
                }
                int lastCritX = -1000000;
                foreach (int idx in criticalAlarmSampleIdx)
                {
                    if (idx < 0 || idx >= n) continue;
                    int x = tx + (int)Math.Round(tw * idx / (double)(n - 1));
                    if (x - lastCritX < 2) continue;
                    lastCritX = x;
                    using (var b = new SolidBrush(Pink)) g.FillRectangle(b, x, ty - 5, 2, 6);
                }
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
                    int lastEvX = -1000000;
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
            var lcols = new List<Color>();
            var ltxt = new List<string>();
            lcols.Add(Pink); ltxt.Add("12g limiter");
            lcols.Add(Amber); ltxt.Add("max Q");
            lcols.Add(Blue); ltxt.Add("max Mach");
            if (hasSessionEvents) { lcols.Add(Mint); ltxt.Add("telemetry event"); }
            bool hasAlarmLegend = alarmSampleIdx.Count > 0;
            if (hasAlarmLegend) { lcols.Add(Amber); ltxt.Add("alarm"); }
            int totalW = 0;
            for (int i = 0; i < ltxt.Count; i++) totalW += 11 + TextWidth(g, ltxt[i], 10f, false) + 16;
            totalW -= 16;
            int lx = tx + tw / 2 - totalW / 2;
            for (int i = 0; i < ltxt.Count; i++)
            {
                if (hasAlarmLegend && i == ltxt.Count - 1)
                {
                    bool hasWarn = alarmSampleIdx.Count > criticalAlarmSampleIdx.Count;
                    bool hasCrit = criticalAlarmSampleIdx.Count > 0;
                    if (hasWarn && hasCrit) { Box(g, Amber, lx, labelY + 4, 4, 7); Box(g, Pink, lx + 4, labelY + 4, 3, 7); }
                    else Box(g, hasCrit ? Pink : Amber, lx, labelY + 4, 7, 7);
                }
                else
                {
                    Box(g, lcols[i], lx, labelY + 4, 7, 7);
                }
                int lw = TextWidth(g, ltxt[i], 10f, false);
                Label(g, ltxt[i], lx + 11, labelY, lw + 4, Muted, 10f);
                lx += 11 + lw + 16;
            }
        }
    }
}
