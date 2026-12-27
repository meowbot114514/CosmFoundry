using System;
using System.Collections.Generic;
using System.Drawing;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using System.Windows.Forms;

namespace CosmFoundry
{
    sealed class AeroSample
    {
        public double Time, AltM, Density, Pressure, TempK, SoundSpeed, Speed, Mach, QPa, AoaDeg, SlipDeg;
        public double MassKg, FuelKg, Throttle, ThrustN, DragN, LiftN, InducedDragN, LoadN;
        public double TorqueX, TorqueY, TorqueZ, CpX, CpY, CpZ, Cd, Cl, Cm, RefArea, RefDiameter;
        public int Stage;
        public bool Limited;
        public string Body = "", Vessel = "", Guid = "";
    }

    // CosmFoundry / Aero Monitor: external, read-only flight aerodynamics
    // monitoring window. It tails the real-time CSV written by
    // UCosmFlightAeroRecorder under Saved/AeroLab/Flight (or replays a file),
    // without starting Unreal or talking to the game process.
    sealed partial class AeroMonitorWindow : Form
    {
        static readonly CultureInfo Inv = CultureInfo.InvariantCulture;
        static readonly double[] WindowSteps = { 15, 30, 60, 120, 300, 600, 1200, 2400 };

        readonly string folder;
        readonly string snapshotPath;
        readonly string argFile;
        readonly string cursorArg;
        bool cursorApplied = false;
        readonly int snapshotSamples;
        readonly double snapshotTimeoutSec;
        readonly DateTime startedUtc = DateTime.UtcNow;
        readonly Timer timer = new Timer { Interval = 125 };

        string sourcePath = "";
        bool followLatest = true;
        bool tail = true;
        bool paused = false;
        double windowSec = 120.0;
        int cursorIdx = 0;
        long offset = 0;
        bool headerSeen = false;
        int skipped = 0;
        readonly List<byte> pendingBytes = new List<byte>();
        readonly List<AeroSample> samples = new List<AeroSample>();
        List<string> sessionFiles = new List<string>();

        int maxMachIdx = -1, maxQIdx = -1, maxLoadIdx = -1, maxAltIdx = -1, limitedCount = 0;
        double maxMachVal, maxQVal, maxLoadVal, maxAltVal;
        double tBase = 0.0;

        readonly Dictionary<string, Rectangle> hits = new Dictionary<string, Rectangle>();
        Rectangle timelineRect;
        Rectangle[] polarTabRects = new Rectangle[3];
        int polarMode = 0;
        int viewMode = 1; // 0 = telemetry charts, 1 = flow 2D + 3D
        string hoverKey = "";
        int hoverPolar = -1;
        bool draggingTimeline = false;

        [STAThread]
        static int Main(string[] args)
        {
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            using (var app = new AeroMonitorWindow(args)) Application.Run(app);
            return Environment.ExitCode;
        }

        static string Arg(string[] args, string name)
        {
            int i = Array.IndexOf(args, name);
            return i < 0 || i + 1 >= args.Length ? null : args[i + 1];
        }

        AeroMonitorWindow(string[] args)
        {
            folder = Path.GetFullPath(Arg(args, "--dir") ?? Path.Combine(AppDomain.CurrentDomain.BaseDirectory, @"..\AeroLab\Flight"));
            snapshotPath = Arg(args, "--snapshot");
            argFile = Arg(args, "--file");
            cursorArg = Arg(args, "--cursor");
            if (!int.TryParse(Arg(args, "--samples"), NumberStyles.Integer, Inv, out snapshotSamples) || snapshotSamples < 1) snapshotSamples = 1;
            if (!double.TryParse(Arg(args, "--timeout"), NumberStyles.Float, Inv, out snapshotTimeoutSec) || snapshotTimeoutSec <= 0) snapshotTimeoutSec = 30.0;

            Text = "CosmFoundry   /   Aero Monitor";
            BackColor = Bg;
            ForeColor = Ink;
            Font = new Font("Microsoft YaHei UI", 9);
            DoubleBuffered = true;
            ResizeRedraw = true;
            KeyPreview = true;
            StartPosition = FormStartPosition.CenterScreen;
            MinimumSize = new Size(1140, 820);
            ClientSize = new Size(1360, 900);
            TopMost = args.Contains("--topmost");
            string viewArg = Arg(args, "--view");
            if (viewArg != null)
            {
                string va = viewArg.ToLowerInvariant();
                if (va == "telemetry" || va == "charts" || va == "0") viewMode = 0;
                else if (va == "flow" || va == "1") viewMode = 1;
            }
            string sizeArg = Arg(args, "--size");
            if (sizeArg != null)
            {
                string[] parts = sizeArg.ToLowerInvariant().Split('x');
                int sw, sh;
                if (parts.Length == 2 && int.TryParse(parts[0], NumberStyles.Integer, Inv, out sw)
                    && int.TryParse(parts[1], NumberStyles.Integer, Inv, out sh) && sw >= 1000 && sh >= 700)
                {
                    ClientSize = new Size(sw, sh);
                }
            }

            if (argFile != null)
            {
                LoadPinned(Path.GetFullPath(argFile));
                ApplyCursorArg();
            }
            else
            {
                Poll();
            }
            timer.Tick += OnTick;
            timer.Start();
            FormClosed += delegate { timer.Dispose(); };
        }

        // ---------------------------------------------------------------- data

        void OnTick(object sender, EventArgs e)
        {
            Poll();
            if (viewMode == 1 && autoOrbit && !dragging3d) orbitYaw += 0.024;
            if (snapshotPath != null)
            {
                if (samples.Count >= snapshotSamples && samples.Count > 0)
                {
                    SaveSnapshot();
                    return;
                }
                if ((DateTime.UtcNow - startedUtc).TotalSeconds > snapshotTimeoutSec)
                {
                    Environment.ExitCode = 2;
                    Close();
                    return;
                }
            }
            Invalidate();
        }

        void ApplyCursorArg()
        {
            if (cursorApplied || cursorArg == null || samples.Count == 0) return;
            cursorApplied = true;
            string c = cursorArg.ToLowerInvariant();
            if (c == "maxq") { if (maxQIdx >= 0) cursorIdx = maxQIdx; }
            else if (c == "maxmach") { if (maxMachIdx >= 0) cursorIdx = maxMachIdx; }
            else
            {
                double sec;
                if (double.TryParse(c, NumberStyles.Float, Inv, out sec))
                {
                    int best = 0;
                    double bestD = double.MaxValue;
                    for (int i = 0; i < samples.Count; i++)
                    {
                        double d = Math.Abs(RelAt(i) - sec);
                        if (d < bestD) { bestD = d; best = i; }
                    }
                    cursorIdx = best;
                }
            }
        }

        void SaveSnapshot()
        {
            ApplyCursorArg();
            Invalidate();
            Update();
            string dir = Path.GetDirectoryName(snapshotPath);
            if (!string.IsNullOrEmpty(dir)) Directory.CreateDirectory(dir);
            using (var bmp = new Bitmap(Width, Height))
            {
                DrawToBitmap(bmp, new Rectangle(0, 0, Width, Height));
                bmp.Save(snapshotPath, System.Drawing.Imaging.ImageFormat.Png);
            }
            WriteSnapshotJson(Path.ChangeExtension(snapshotPath, ".json"));
            Close();
        }

        List<string> ScanFiles()
        {
            var list = new List<string>();
            try
            {
                if (Directory.Exists(folder))
                {
                    FileInfo[] infos = new DirectoryInfo(folder).GetFiles("*.csv");
                    Array.Sort(infos, delegate(FileInfo a, FileInfo b)
                    {
                        int c = b.LastWriteTimeUtc.CompareTo(a.LastWriteTimeUtc);
                        return c != 0 ? c : string.CompareOrdinal(b.Name, a.Name);
                    });
                    foreach (FileInfo fi in infos)
                    {
                        if (fi.Length > 0) list.Add(fi.FullName);
                    }
                }
            }
            catch (Exception) { }
            return list;
        }

        void Poll()
        {
            List<string> files = ScanFiles();
            sessionFiles = files;
            if (!followLatest) return;
            if (files.Count == 0) return;
            string newest = files[0];
            if (!string.Equals(newest, sourcePath, StringComparison.OrdinalIgnoreCase))
            {
                SwitchSource(newest, true);
                return;
            }
            ReadAppended();
        }

        void SwitchSource(string path, bool liveTail)
        {
            sourcePath = path;
            tail = liveTail;
            offset = 0;
            headerSeen = false;
            pendingBytes.Clear();
            samples.Clear();
            skipped = 0;
            cursorIdx = 0;
            ResetStats();
            if (tail) ReadAppended(); else ReadWhole();
            cursorIdx = samples.Count > 0 ? samples.Count - 1 : 0;
        }

        void LoadPinned(string path)
        {
            followLatest = false;
            paused = false;
            SwitchSource(path, false);
        }

        void ReadWhole()
        {
            if (string.IsNullOrEmpty(sourcePath) || !File.Exists(sourcePath)) return;
            try
            {
                using (var fs = new FileStream(sourcePath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
                {
                    byte[] buf = new byte[64 * 1024];
                    int n;
                    while ((n = fs.Read(buf, 0, buf.Length)) > 0)
                    {
                        for (int i = 0; i < n; i++) pendingBytes.Add(buf[i]);
                    }
                    offset = fs.Length;
                }
            }
            catch (IOException) { return; }
            catch (UnauthorizedAccessException) { return; }
            ProcessPending();
            // A missing trailing newline on the last line of a replay file still counts.
            if (pendingBytes.Count > 0)
            {
                byte[] rest = pendingBytes.ToArray();
                pendingBytes.Clear();
                HandleLine(Encoding.UTF8.GetString(rest).TrimEnd('\r'));
            }
        }

        void ReadAppended()
        {
            if (string.IsNullOrEmpty(sourcePath) || !File.Exists(sourcePath)) return;
            try
            {
                using (var fs = new FileStream(sourcePath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
                {
                    if (fs.Length < offset)
                    {
                        offset = 0;
                        headerSeen = false;
                        pendingBytes.Clear();
                        samples.Clear();
                        skipped = 0;
                        cursorIdx = 0;
                        ResetStats();
                    }
                    if (fs.Length == offset) return;
                    fs.Seek(offset, SeekOrigin.Begin);
                    byte[] buf = new byte[64 * 1024];
                    int n;
                    while ((n = fs.Read(buf, 0, buf.Length)) > 0)
                    {
                        for (int i = 0; i < n; i++) pendingBytes.Add(buf[i]);
                        offset += n;
                    }
                }
            }
            catch (IOException) { return; }
            catch (UnauthorizedAccessException) { return; }
            ProcessPending();
            if (!paused && samples.Count > 0) cursorIdx = samples.Count - 1;
            if (cursorIdx >= samples.Count) cursorIdx = Math.Max(0, samples.Count - 1);
            if (cursorIdx < 0) cursorIdx = 0;
        }

        void ProcessPending()
        {
            int start = 0;
            for (int i = 0; i < pendingBytes.Count; i++)
            {
                if (pendingBytes[i] != (byte)'\n') continue;
                int len = i - start;
                if (len > 0)
                {
                    byte[] lineBytes = new byte[len];
                    pendingBytes.CopyTo(start, lineBytes, 0, len);
                    string line = Encoding.UTF8.GetString(lineBytes).TrimEnd('\r');
                    HandleLine(line);
                }
                start = i + 1;
            }
            if (start > 0) pendingBytes.RemoveRange(0, start);
        }

        void HandleLine(string line)
        {
            if (line.Length == 0) return;
            if (!headerSeen && line.StartsWith("universe_s", StringComparison.Ordinal))
            {
                headerSeen = true;
                return;
            }
            headerSeen = true;
            AeroSample s = ParseLine(line);
            if (s == null) { skipped++; return; }
            samples.Add(s);
            UpdateStats(s, samples.Count - 1);
        }

        static List<string> SplitCsv(string line)
        {
            var fields = new List<string>();
            var sb = new StringBuilder();
            bool quoted = false;
            for (int i = 0; i < line.Length; i++)
            {
                char ch = line[i];
                if (quoted)
                {
                    if (ch == '"')
                    {
                        if (i + 1 < line.Length && line[i + 1] == '"') { sb.Append('"'); i++; }
                        else quoted = false;
                    }
                    else sb.Append(ch);
                }
                else if (ch == '"') quoted = true;
                else if (ch == ',') { fields.Add(sb.ToString()); sb.Length = 0; }
                else sb.Append(ch);
            }
            fields.Add(sb.ToString());
            return fields;
        }

        static bool D(List<string> f, int i, out double v)
        {
            v = 0.0;
            if (i >= f.Count) return false;
            if (!double.TryParse(f[i].Trim(), NumberStyles.Float, Inv, out v)) return false;
            return !double.IsNaN(v) && !double.IsInfinity(v);
        }

        static AeroSample ParseLine(string line)
        {
            List<string> f = SplitCsv(line);
            if (f.Count < 35) return null;
            var s = new AeroSample();
            if (!D(f, 0, out s.Time) || !D(f, 5, out s.AltM) || !D(f, 6, out s.Density) || !D(f, 7, out s.Pressure)
                || !D(f, 8, out s.TempK) || !D(f, 9, out s.SoundSpeed) || !D(f, 10, out s.Speed) || !D(f, 11, out s.Mach)
                || !D(f, 12, out s.QPa) || !D(f, 13, out s.AoaDeg) || !D(f, 14, out s.SlipDeg) || !D(f, 15, out s.MassKg)
                || !D(f, 16, out s.FuelKg) || !D(f, 17, out s.Throttle) || !D(f, 18, out s.ThrustN) || !D(f, 19, out s.DragN)
                || !D(f, 20, out s.LiftN) || !D(f, 21, out s.InducedDragN) || !D(f, 22, out s.LoadN) || !D(f, 23, out s.TorqueX)
                || !D(f, 24, out s.TorqueY) || !D(f, 25, out s.TorqueZ) || !D(f, 26, out s.CpX) || !D(f, 27, out s.CpY)
                || !D(f, 28, out s.CpZ) || !D(f, 29, out s.Cd) || !D(f, 30, out s.Cl) || !D(f, 31, out s.Cm)
                || !D(f, 32, out s.RefArea) || !D(f, 33, out s.RefDiameter)) return null;
            double stage, limited;
            if (!D(f, 4, out stage) || !D(f, 34, out limited)) return null;
            s.Stage = (int)Math.Round(stage);
            s.Limited = limited != 0.0;
            s.Body = f[1];
            s.Vessel = f[2];
            s.Guid = f[3];
            return s;
        }

        void ResetStats()
        {
            maxMachIdx = maxQIdx = maxLoadIdx = maxAltIdx = -1;
            maxMachVal = maxQVal = maxLoadVal = maxAltVal = 0.0;
            limitedCount = 0;
        }

        void UpdateStats(AeroSample s, int idx)
        {
            if (maxMachIdx < 0 || s.Mach > maxMachVal) { maxMachVal = s.Mach; maxMachIdx = idx; }
            if (maxQIdx < 0 || s.QPa > maxQVal) { maxQVal = s.QPa; maxQIdx = idx; }
            if (maxLoadIdx < 0 || s.LoadN > maxLoadVal) { maxLoadVal = s.LoadN; maxLoadIdx = idx; }
            if (maxAltIdx < 0 || s.AltM > maxAltVal) { maxAltVal = s.AltM; maxAltIdx = idx; }
            if (s.Limited) limitedCount++;
        }

        // -------------------------------------------------------------- state

        double FreshAgeSec()
        {
            try
            {
                if (!string.IsNullOrEmpty(sourcePath) && File.Exists(sourcePath))
                    return (DateTime.UtcNow - File.GetLastWriteTimeUtc(sourcePath)).TotalSeconds;
            }
            catch (Exception) { }
            return -1.0;
        }

        string StateKey()
        {
            if (samples.Count == 0) return "WAITING";
            if (!followLatest) return "HISTORY";
            if (paused) return "PAUSED";
            double age = FreshAgeSec();
            return age >= 0 && age < 3.0 ? "LIVE" : "IDLE";
        }

        Color StateColor(string st)
        {
            if (st == "LIVE") return Mint;
            if (st == "PAUSED") return Amber;
            if (st == "HISTORY") return Blue;
            return Muted;
        }

        AeroSample CurSample()
        {
            if (samples.Count == 0) return null;
            int i = Math.Max(0, Math.Min(cursorIdx, samples.Count - 1));
            return samples[i];
        }

        double RelAt(int i)
        {
            if (samples.Count == 0) return 0.0;
            i = Math.Max(0, Math.Min(i, samples.Count - 1));
            return samples[i].Time - tBase;
        }

        double SessionDuration()
        {
            return samples.Count > 1 ? samples[samples.Count - 1].Time - samples[0].Time : 0.0;
        }

        // ----------------------------------------------------------- actions

        void FollowLatest()
        {
            followLatest = true;
            paused = false;
            List<string> files = ScanFiles();
            sessionFiles = files;
            if (files.Count > 0)
            {
                SwitchSource(files[0], true);
            }
            else if (!tail)
            {
                sourcePath = "";
                samples.Clear();
                skipped = 0;
                cursorIdx = 0;
                ResetStats();
            }
            Invalidate();
        }

        void TogglePause()
        {
            paused = !paused;
            if (!paused && followLatest && samples.Count > 0)
            {
                ReadAppended();
                cursorIdx = samples.Count - 1;
            }
            Invalidate();
        }

        void StepCursor(int dir)
        {
            if (samples.Count == 0) return;
            paused = true;
            cursorIdx = Math.Max(0, Math.Min(samples.Count - 1, cursorIdx + dir));
            Invalidate();
        }

        void PickSession(string path)
        {
            paused = false;
            LoadPinned(path);
            Invalidate();
        }

        void OpenDialog()
        {
            using (var dlg = new OpenFileDialog())
            {
                dlg.Title = "打开气动记录 CSV（历史回放）";
                dlg.Filter = "Aero CSV (*.csv)|*.csv|All files (*.*)|*.*";
                string initial = !string.IsNullOrEmpty(sourcePath) ? Path.GetDirectoryName(sourcePath) : folder;
                if (Directory.Exists(initial)) dlg.InitialDirectory = initial;
                if (dlg.ShowDialog(this) == DialogResult.OK)
                {
                    paused = false;
                    LoadPinned(dlg.FileName);
                    Invalidate();
                }
            }
        }

        void ShowSessionMenu()
        {
            List<string> files = ScanFiles();
            sessionFiles = files;
            var menu = new ContextMenuStrip();
            menu.RenderMode = ToolStripRenderMode.System;
            menu.BackColor = Card;
            menu.ForeColor = Ink;
            menu.ShowImageMargin = false;
            if (files.Count == 0)
            {
                var none = new ToolStripMenuItem("(暂无 CSV 记录)");
                none.Enabled = false;
                menu.Items.Add(none);
            }
            foreach (string path in files)
            {
                string p = path;
                string text = p;
                try
                {
                    var fi = new FileInfo(p);
                    text = fi.Name + "    " + (fi.Length / 1024.0).ToString("0.0", Inv) + " KB    " + fi.LastWriteTime.ToString("HH:mm:ss", Inv);
                }
                catch (Exception) { }
                var item = new ToolStripMenuItem(text);
                if (string.Equals(p, sourcePath, StringComparison.OrdinalIgnoreCase))
                {
                    item.Checked = true;
                    item.Font = new Font(item.Font, FontStyle.Bold);
                }
                item.Click += delegate { PickSession(p); };
                menu.Items.Add(item);
            }
            menu.Items.Add(new ToolStripSeparator());
            var liveItem = new ToolStripMenuItem("跟随最新记录（实时）");
            liveItem.Click += delegate { FollowLatest(); };
            menu.Items.Add(liveItem);
            Rectangle r;
            int x = 12, y = 44;
            if (hits.TryGetValue("session", out r)) { x = r.Left; y = r.Bottom + 4; }
            menu.Show(this, new Point(x, y));
        }

        // ------------------------------------------------------------- input

        protected override void OnMouseMove(MouseEventArgs e)
        {
            base.OnMouseMove(e);
            if (dragging3d)
            {
                int dx = e.X - lastMouseX, dy = e.Y - lastMouseY;
                lastMouseX = e.X;
                lastMouseY = e.Y;
                orbitYaw += dx * 0.012;
                orbitPitch = Math.Max(-1.25, Math.Min(1.25, orbitPitch + dy * 0.010));
                Invalidate();
                return;
            }
            if (draggingTimeline) { ScrubTo(e.X); return; }
            string key = HitAt(e.Location);
            int ph = PolarTabAt(e.Location);
            string newHover = key ?? "";
            if (newHover != hoverKey || ph != hoverPolar)
            {
                hoverKey = newHover;
                hoverPolar = ph;
                Cursor = (key != null || ph >= 0) ? Cursors.Hand : Cursors.Default;
                Invalidate();
            }
        }

        protected override void OnMouseLeave(EventArgs e)
        {
            base.OnMouseLeave(e);
            if (hoverKey != "" || hoverPolar != -1)
            {
                hoverKey = "";
                hoverPolar = -1;
                Cursor = Cursors.Default;
                Invalidate();
            }
        }

        bool ViewHit(string key, Point p)
        {
            Rectangle r;
            return hits.TryGetValue(key, out r) && r.Contains(p);
        }

        protected override void OnMouseDown(MouseEventArgs e)
        {
            base.OnMouseDown(e);
            if (e.Button != MouseButtons.Left) return;
            if (e.Clicks >= 2)
            {
                if (timelineRect.Contains(e.Location)) { FollowLatest(); return; }
                if (ViewHit("flow3d", e.Location)) { ResetOrbit(); Invalidate(); return; }
            }
            if (ViewHit("view0", e.Location)) { viewMode = 0; Invalidate(); return; }
            if (ViewHit("view1", e.Location)) { viewMode = 1; Invalidate(); return; }
            if (ViewHit("orbit_auto", e.Location)) { autoOrbit = !autoOrbit; Invalidate(); return; }
            if (ViewHit("orbit_reset", e.Location)) { ResetOrbit(); Invalidate(); return; }
            if (ViewHit("flow3d", e.Location))
            {
                dragging3d = true;
                lastMouseX = e.X;
                lastMouseY = e.Y;
                Cursor = Cursors.SizeAll;
                return;
            }
            int ph = PolarTabAt(e.Location);
            if (ph >= 0) { polarMode = ph; Invalidate(); return; }
            if (timelineRect.Contains(e.Location) && samples.Count > 0)
            {
                draggingTimeline = true;
                paused = !followLatest ? paused : true;
                ScrubTo(e.X);
                return;
            }
            string key = HitAt(e.Location);
            if (key == "pause") TogglePause();
            else if (key == "latest") FollowLatest();
            else if (key == "open") OpenDialog();
            else if (key == "top") { TopMost = !TopMost; Invalidate(); }
            else if (key == "session") ShowSessionMenu();
        }

        protected override void OnMouseUp(MouseEventArgs e)
        {
            base.OnMouseUp(e);
            draggingTimeline = false;
            if (dragging3d)
            {
                dragging3d = false;
                Cursor = Cursors.Default;
                Invalidate();
            }
        }

        protected override void OnMouseWheel(MouseEventArgs e)
        {
            base.OnMouseWheel(e);
            if (viewMode != 0) return;
            int dir = e.Delta > 0 ? -1 : 1;
            int idx = Array.IndexOf(WindowSteps, windowSec);
            if (idx < 0) idx = 3;
            idx = Math.Max(0, Math.Min(WindowSteps.Length - 1, idx + dir));
            windowSec = WindowSteps[idx];
            Invalidate();
        }

        protected override void OnKeyDown(KeyEventArgs e)
        {
            base.OnKeyDown(e);
            if (e.KeyCode == Keys.Space) { TogglePause(); e.Handled = true; }
            else if (e.KeyCode == Keys.End) { FollowLatest(); e.Handled = true; }
            else if (e.KeyCode == Keys.Tab) { viewMode = 1 - viewMode; Invalidate(); e.Handled = true; }
            else if (e.KeyCode == Keys.D1) { viewMode = 0; Invalidate(); e.Handled = true; }
            else if (e.KeyCode == Keys.D2) { viewMode = 1; Invalidate(); e.Handled = true; }
            else if (e.KeyCode == Keys.R && viewMode == 1) { ResetOrbit(); Invalidate(); e.Handled = true; }
            else if (e.KeyCode == Keys.Left || e.KeyCode == Keys.Right)
            {
                StepCursor(e.KeyCode == Keys.Left ? -1 : 1);
                e.Handled = true;
            }
        }

        string HitAt(Point p)
        {
            foreach (var kv in hits)
            {
                if (kv.Value.Contains(p)) return kv.Key;
            }
            return null;
        }

        int PolarTabAt(Point p)
        {
            if (samples.Count == 0 || viewMode != 0) return -1;
            for (int i = 0; i < polarTabRects.Length; i++)
            {
                if (polarTabRects[i].Width > 0 && polarTabRects[i].Contains(p)) return i;
            }
            return -1;
        }

        void ScrubTo(int x)
        {
            if (samples.Count == 0 || timelineRect.Width <= 0) return;
            double u = (x - timelineRect.Left) / (double)timelineRect.Width;
            u = Math.Max(0.0, Math.Min(1.0, u));
            cursorIdx = Math.Max(0, Math.Min(samples.Count - 1, (int)Math.Round(u * (samples.Count - 1))));
            if (followLatest) paused = true;
            Invalidate();
        }

        // ---------------------------------------------------- snapshot JSON

        static string Esc(string s)
        {
            if (s == null) return "";
            var sb = new StringBuilder();
            foreach (char ch in s)
            {
                if (ch == '\\') sb.Append("\\\\");
                else if (ch == '"') sb.Append("\\\"");
                else if (ch == '\n') sb.Append("\\n");
                else if (ch == '\r') sb.Append("\\r");
                else if (ch == '\t') sb.Append("\\t");
                else sb.Append(ch);
            }
            return sb.ToString();
        }

        static string J(double v)
        {
            return v.ToString("R", Inv);
        }

        void WriteSnapshotJson(string path)
        {
            AeroSample cur = CurSample();
            var sb = new StringBuilder();
            sb.Append("{\n");
            sb.Append("  \"mode\": \"").Append(followLatest ? "live" : "history").Append("\",\n");
            sb.Append("  \"state\": \"").Append(StateKey()).Append("\",\n");
            sb.Append("  \"source\": \"").Append(Esc(sourcePath)).Append("\",\n");
            sb.Append("  \"rows\": ").Append(samples.Count).Append(",\n");
            sb.Append("  \"skipped\": ").Append(skipped).Append(",\n");
            sb.Append("  \"cursor\": ").Append(cursorIdx).Append(",\n");
            sb.Append("  \"window_s\": ").Append(J(windowSec)).Append(",\n");
            sb.Append("  \"view\": \"").Append(viewMode == 1 ? "flow" : "telemetry").Append("\",\n");
            sb.Append("  \"geometry\": ");
            if (currentGeometry == null)
            {
                sb.Append("null,\n");
            }
            else
            {
                sb.Append("{");
                sb.Append("\"source\": \"").Append(currentGeometry.Fallback ? "fallback" : "parts").Append("\", ");
                sb.Append("\"vessel_stage\": ").Append(geometryStageActive).Append(", ");
                sb.Append("\"block_stage\": ").Append(currentGeometry.VesselStage).Append(", ");
                sb.Append("\"part_count\": ").Append(currentGeometry.Parts.Count).Append(", ");
                sb.Append("\"max_radius_m\": ").Append(J(currentGeometry.MaxR)).Append(", ");
                sb.Append("\"length_m\": ").Append(J(currentGeometry.MaxZ - currentGeometry.MinZ));
                sb.Append("},\n");
            }
            sb.Append("  \"duration_s\": ").Append(J(SessionDuration())).Append(",\n");
            sb.Append("  \"stats\": {");
            sb.Append("\"max_mach\": ").Append(J(maxMachVal));
            sb.Append(", \"max_mach_alt_m\": ").Append(maxMachIdx >= 0 ? J(samples[maxMachIdx].AltM) : "0");
            sb.Append(", \"max_q_pa\": ").Append(J(maxQVal));
            sb.Append(", \"max_q_alt_m\": ").Append(maxQIdx >= 0 ? J(samples[maxQIdx].AltM) : "0");
            sb.Append(", \"max_q_time_s\": ").Append(maxQIdx >= 0 ? J(RelAt(maxQIdx)) : "0");
            sb.Append(", \"max_load_n\": ").Append(J(maxLoadVal));
            sb.Append(", \"max_alt_m\": ").Append(J(maxAltVal));
            sb.Append(", \"limited_rows\": ").Append(limitedCount);
            sb.Append("},\n");
            sb.Append("  \"latest\": ");
            if (cur == null)
            {
                sb.Append("null\n");
            }
            else
            {
                sb.Append("{");
                sb.Append("\"universe_s\": ").Append(J(cur.Time));
                sb.Append(", \"body\": \"").Append(Esc(cur.Body)).Append("\"");
                sb.Append(", \"vessel\": \"").Append(Esc(cur.Vessel)).Append("\"");
                sb.Append(", \"vessel_guid\": \"").Append(Esc(cur.Guid)).Append("\"");
                sb.Append(", \"stage\": ").Append(cur.Stage);
                sb.Append(", \"alt_m\": ").Append(J(cur.AltM));
                sb.Append(", \"air_density_kg_m3\": ").Append(J(cur.Density));
                sb.Append(", \"air_pressure_pa\": ").Append(J(cur.Pressure));
                sb.Append(", \"air_temperature_k\": ").Append(J(cur.TempK));
                sb.Append(", \"sound_speed_mps\": ").Append(J(cur.SoundSpeed));
                sb.Append(", \"speed_mps\": ").Append(J(cur.Speed));
                sb.Append(", \"mach\": ").Append(J(cur.Mach));
                sb.Append(", \"q_pa\": ").Append(J(cur.QPa));
                sb.Append(", \"aoa_deg\": ").Append(J(cur.AoaDeg));
                sb.Append(", \"slip_deg\": ").Append(J(cur.SlipDeg));
                sb.Append(", \"mass_kg\": ").Append(J(cur.MassKg));
                sb.Append(", \"fuel_kg\": ").Append(J(cur.FuelKg));
                sb.Append(", \"throttle\": ").Append(J(cur.Throttle));
                sb.Append(", \"thrust_n\": ").Append(J(cur.ThrustN));
                sb.Append(", \"drag_n\": ").Append(J(cur.DragN));
                sb.Append(", \"lift_n\": ").Append(J(cur.LiftN));
                sb.Append(", \"induced_drag_n\": ").Append(J(cur.InducedDragN));
                sb.Append(", \"load_n\": ").Append(J(cur.LoadN));
                sb.Append(", \"cd\": ").Append(J(cur.Cd));
                sb.Append(", \"cl\": ").Append(J(cur.Cl));
                sb.Append(", \"cm\": ").Append(J(cur.Cm));
                sb.Append(", \"ref_area_m2\": ").Append(J(cur.RefArea));
                sb.Append(", \"ref_diameter_m\": ").Append(J(cur.RefDiameter));
                sb.Append(", \"limited\": ").Append(cur.Limited ? 1 : 0);
                sb.Append("}\n");
            }
            sb.Append("}\n");
            File.WriteAllText(path, sb.ToString(), new UTF8Encoding(false));
        }
    }
}
