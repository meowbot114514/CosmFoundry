using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Management;
using System.Text;
using System.Web.Script.Serialization;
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
        public bool HasRawLoads;
        public double RawForceN, RawTorqueNm, AppliedScale;
        public string Body = "", Vessel = "", Guid = "";

        // Extension 2: attitude, real force vectors, orbit/propellant/mass.
        public double OmegaX, OmegaY, OmegaZ;
        public double DragDirX, DragDirY, DragDirZ, LiftDirX, LiftDirY, LiftDirZ;
        public double DragFx, DragFy, DragFz, LiftFx, LiftFy, LiftFz;
        public double VerticalMps, ApoM = -1.0, PeriM = -1.0, Ecc = -1.0, IncDeg;
        public bool OrbitBound;
        public double StageFuelKg, StageFuelCapKg, MassNonFuelKg, PayloadMassKg;
        public double[] StageFuelsKg = new double[0];

        // Extension 1: thermal/structure summary and per-part layers.
        public double HottestShieldK, PeakFluxWm2, TotalLossKg, AblatorFraction, ShieldCoverage;
        public double CriticalK = 300.0, CriticalLimitK = 1500.0, CriticalShieldProt;
        public string CriticalPartId = "";
        public bool ChuteTooHot;
        public double HeatFluxWm2, HeatTempK = 300.0;
        public double MinJointStrengthN, JointUtilization;
        public int DamagedJointCount;
        public string[] PartIds = new string[0];
        public double[] PartTempsK = new double[0], PartAblatedKg = new double[0], PartLimitsK = new double[0],
            PartCoreK = new double[0], PartMassKg = new double[0], PartFuelKg = new double[0];
        public V3[] PartForcesN = new V3[0], PartPointsM = new V3[0];
        // Distributed airframe component loads (single-piece aircraft), vessel-local.
        public string[] AircraftCompNames = new string[0];
        public V3[] AircraftCompForcesN = new V3[0], AircraftCompPointsM = new V3[0];
        public double[] AircraftCompCl = new double[0];

        public bool HasOmega, HasVectors, HasOrbit, HasThermal, HasStructure, HasParts;

        // Integrated body->render attitude quaternion (from omega, body-local rad/s).
        public double QX, QY, QZ, QW = 1.0;
    }

    sealed class TelemetrySample
    {
        public double Time, AltM, SpeedMps, VerticalMps, ApoM, PeriM, Ecc, IncDeg;
        public double MassKg, FuelKg, Throttle, ThrustN, AccelMps2, QPa, EC, ECCap, HeatFluxWm2, HeatK, NodeDvMps;
        public int Stage, GuidanceKind, GuidancePhase, SasMode, Flags;
        public bool Bound;
        public ulong StateVersion;
        public string Utc = "", Body = "", Vessel = "";
    }

    sealed class TelemetryEvent
    {
        public double Time, MassKg, FuelKg;
        public string Utc = "", Kind = "", Detail = "", Vessel = "";
        public bool Warning;
    }

    sealed class AlarmItem
    {
        public int Severity; // 1 warning, 2 critical
        public string Text = "";
    }

    sealed class TelemetryFileTail
    {
        public string Path = "";
        public long Offset = 0;
        public string Pending = "";
    }

    sealed class CfdSurfacePoint
    {
        public double ThetaDeg, XOverD, YOverD, Cp, Mach;
    }

    sealed class CfdContour
    {
        public double Level;
        public bool Major;
        public List<double[]> Polylines = new List<double[]>();
    }

    sealed class CfdDataset
    {
        public string Case = "", Title = "", Shape = "", Solver = "", Scheme = "", Provenance = "", Notes = "", SourceFile = "";
        public double Mach, AlphaDeg, Reynolds, FinalCd, FinalCl, CpMin, CpMax, MachMin, MachMax, RefDiameterM = 1.0, RadiusM = 0.5;
        public int MeshCells, Iterations;
        public int Nx, Ny;
        public double XMin = -2.0, XMax = 2.5, YMin = -2.0, YMax = 2.0;
        public double[] FieldMach = new double[0], FieldCp = new double[0];
        public List<CfdContour> Contours = new List<CfdContour>();
        public List<CfdSurfacePoint> Surface = new List<CfdSurfacePoint>();
        public double[] CutX = new double[0], CutMach = new double[0];
        public double[] ConvIter = new double[0], ConvCd = new double[0];
        public double BodyRadiusOverD { get { return RefDiameterM > 0.0 ? RadiusM / RefDiameterM : 0.5; } }
    }

    // CosmFoundry / Aero Monitor: external, read-only flight aerodynamics
    // monitoring window. It tails the real-time CSV written by
    // UCosmFlightAeroRecorder under Saved/AeroLab/Flight (or replays a file),
    // without starting Unreal or talking to the game process.
    sealed partial class AeroMonitorWindow : Form
    {
        static readonly CultureInfo Inv = CultureInfo.InvariantCulture;
        static readonly double[] WindowSteps = { 15, 30, 60, 120, 300, 600, 1200, 2400 };

        string folder;
        readonly bool explicitDir;
        readonly bool explicitTelemetryDir;
        DateTime nextDiscover = DateTime.MinValue;
        readonly string snapshotPath;
        readonly string argFile;
        readonly string cursorArg;
        bool cursorApplied = false;
        readonly int snapshotSamples;
        readonly double snapshotTimeoutSec;
        readonly DateTime startedUtc = DateTime.UtcNow;
        readonly Timer timer = new Timer { Interval = 125 };

        // Live monitoring is bounded: long flights otherwise grow samples without
        // limit and can exhaust memory alongside the game process. ~13 min at
        // 10 Hz covers the dashboard's shorter windows; older rows are trimmed.
        const int MaxSamples = 8000;
        const int TrimBatch = 200;
        const long LiveTailBytes = 2 * 1024 * 1024;
        const int MaxLineBytes = 1024 * 1024;
        const int MaxTelemetrySamples = 12000;
        const int MaxTelemetryEvents = 2000;
        // Offline SU2 CFD reference datasets (viewMode 3). Read-only, not live telemetry.
        string cfdDir = "";
        readonly string cfdDirArg;
        readonly List<CfdDataset> cfdSets = new List<CfdDataset>();
        readonly Dictionary<string, Bitmap> cfdBitmapCache = new Dictionary<string, Bitmap>();
        int cfdIndex = -1;
        bool cfdPinned = false;

        string sourcePath = "";
        bool followLatest = true;
        bool tail = true;
        bool paused = false;
        double windowSec = 120.0;
        int cursorIdx = 0;
        long offset = 0;
        bool headerSeen = false;
        int skipped = 0;
        // Only the bytes of an unfinished line are retained; file reads are
        // streamed in 64 KiB chunks instead of materialising whole logs.
        readonly MemoryStream pendingLine = new MemoryStream();
        readonly byte[] readBuffer = new byte[64 * 1024];
        readonly List<AeroSample> samples = new List<AeroSample>();
        List<string> sessionFiles = new List<string>();
        // Repeated per-row metadata (part ids, limits, vessel names) is interned
        // by value so 8000 samples share one copy instead of thousands.
        static string[] cachedPartIds = new string[0];
        static double[] cachedPartLimits = new double[0];
        static string[] cachedAircraftNames = new string[0];
        static string cachedBody = "", cachedVessel = "", cachedGuid = "";

        int maxMachIdx = -1, maxQIdx = -1, maxLoadIdx = -1, maxAltIdx = -1, limitedCount = 0;
        int maxHeatIdx = -1, maxCritIdx = -1, maxShieldIdx = -1, maxJointIdx = -1;
        double maxMachVal, maxQVal, maxLoadVal, maxAltVal;
        double maxHeatFluxVal, maxCriticalKVal, maxHottestShieldVal, maxJointUtilVal;
        double tBase = 0.0;
        readonly List<int> alarmSampleIdx = new List<int>();
        readonly List<int> criticalAlarmSampleIdx = new List<int>();

        // Selection / hover part detail (by part_id; resolved against currentGeometry + CurSample).
        string selectedPartName = "";
        string hoverPartName = "";
        readonly string selectArg;

        // Snapshot probes (client pixel coordinates; for automated hover/click verification).
        readonly bool hasClickProbe, hasHoverProbe;
        readonly Point clickProbe, hoverProbe;
        bool probeClicking = false;

        // Extension 3: linked Saved/Telemetry/Flights samples + events.
        string telemetryDir = "";
        bool telemetryResolved = false;
        long telemetryRetryLength = -1;
        readonly HashSet<string> telemetryKnownFiles = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        readonly List<TelemetryFileTail> telemetrySampleTails = new List<TelemetryFileTail>();
        readonly List<TelemetryFileTail> telemetryEventTails = new List<TelemetryFileTail>();
        readonly Dictionary<string, List<TelemetrySample>> telemetryByGuid = new Dictionary<string, List<TelemetrySample>>();
        readonly Dictionary<string, List<TelemetryEvent>> telemetryEventsByGuid = new Dictionary<string, List<TelemetryEvent>>();
        string telemetrySampleFile = "", telemetryEventFile = "";
        string telemetryTargetGuid = "";

        readonly Dictionary<string, Rectangle> hits = new Dictionary<string, Rectangle>();
        Rectangle timelineRect;
        Rectangle[] polarTabRects = new Rectangle[3];
        Rectangle[] partSortRects = new Rectangle[4];
        // TELEMETRY chart geometry captured during paint (hover readout + click-to-jump).
        Rectangle[] chartPlots = new Rectangle[4];
        double[] chartMapX0 = new double[4], chartMapX1 = new double[4], chartMapY0 = new double[4], chartMapY1 = new double[4];
        int polarMode = 0;
        int viewMode = 1; // 0 = telemetry charts, 1 = flow 2D/3D, 2 = parts/thermal/structure
        int colorMode = 0; // 0 = temperature heat, 1 = part load heat, 2 = per-component / hull loads
        int partSort = 0; // 0 = load desc, 1 = temp desc, 2 = moment desc, 3 = part order
        int partScroll = 0;
        string hoverKey = "";
        int hoverPolar = -1;
        int hoverChart = -1;
        int hoverChartIdx = -1;
        bool draggingTimeline = false;

        static void LogFatal(Exception ex, string source)
        {
            try
            {
                string logDir = Path.GetFullPath(Path.Combine(AppDomain.CurrentDomain.BaseDirectory, @"..\Logs"));
                Directory.CreateDirectory(logDir);
                string path = Path.Combine(logDir, "AeroMonitor-crash.log");
                using (Process p = Process.GetCurrentProcess())
                {
                    string text = DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss", Inv) + " [" + source + "] pid="
                        + p.Id + " ws_mb=" + (p.WorkingSet64 / (1024.0 * 1024.0)).ToString("0.0", Inv)
                        + " managed_mb=" + (GC.GetTotalMemory(false) / (1024.0 * 1024.0)).ToString("0.0", Inv)
                        + Environment.NewLine + ex + Environment.NewLine + Environment.NewLine;
                    File.AppendAllText(path, text, Encoding.UTF8);
                }
            }
            catch (Exception) { }
        }

        [STAThread]
        static int Main(string[] args)
        {
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            Application.SetUnhandledExceptionMode(UnhandledExceptionMode.CatchException);
            Application.ThreadException += delegate(object sender, System.Threading.ThreadExceptionEventArgs e)
            {
                LogFatal(e.Exception, "UI thread");
                MessageBox.Show("Aero Monitor encountered an error. Details were written to Saved\\Logs\\AeroMonitor-crash.log:\n\n"
                    + e.Exception.Message, "Aero Monitor", MessageBoxButtons.OK, MessageBoxIcon.Error);
                Environment.ExitCode = 3;
                Application.Exit();
            };
            AppDomain.CurrentDomain.UnhandledException += delegate(object sender, UnhandledExceptionEventArgs e)
            {
                LogFatal(e.ExceptionObject as Exception ?? new Exception("Unhandled exception"), "AppDomain");
            };
            using (var app = new AeroMonitorWindow(args)) Application.Run(app);
            return Environment.ExitCode;
        }

        static string Arg(string[] args, string name)
        {
            int i = Array.IndexOf(args, name);
            return i < 0 || i + 1 >= args.Length ? null : args[i + 1];
        }

        static bool TryParsePoint(string s, out Point p)
        {
            p = Point.Empty;
            if (string.IsNullOrEmpty(s)) return false;
            string[] parts = s.Split(',');
            int x, y;
            if (parts.Length != 2) return false;
            if (!int.TryParse(parts[0].Trim(), NumberStyles.Integer, Inv, out x)) return false;
            if (!int.TryParse(parts[1].Trim(), NumberStyles.Integer, Inv, out y)) return false;
            p = new Point(x, y);
            return true;
        }

        AeroMonitorWindow(string[] args)
        {
            string explicitFolder = Arg(args, "--dir");
            explicitDir = explicitFolder != null;
            folder = Path.GetFullPath(explicitFolder ?? Path.Combine(AppDomain.CurrentDomain.BaseDirectory, @"..\AeroLab\Flight"));
            string telemetryArg = Arg(args, "--telemetry-dir");
            explicitTelemetryDir = !string.IsNullOrEmpty(telemetryArg);
            if (!string.IsNullOrEmpty(telemetryArg))
            {
                telemetryDir = Path.GetFullPath(telemetryArg);
            }
            else
            {
                string nearFolder = Path.GetFullPath(Path.Combine(folder, @"..\..\Telemetry\Flights"));
                string nearExe = Path.GetFullPath(Path.Combine(AppDomain.CurrentDomain.BaseDirectory, @"..\Telemetry\Flights"));
                telemetryDir = Directory.Exists(nearFolder) || !Directory.Exists(nearExe) ? nearFolder : nearExe;
            }
            snapshotPath = Arg(args, "--snapshot");
            argFile = Arg(args, "--file");
            cursorArg = Arg(args, "--cursor");
            selectArg = Arg(args, "--select");
            if (!string.IsNullOrEmpty(selectArg)) selectedPartName = selectArg;
            cfdDirArg = Arg(args, "--cfd-dir");
            string cfdCaseArg = Arg(args, "--cfd-case");
            ResolveAndLoadCfd(cfdDirArg, cfdCaseArg);
            hasClickProbe = TryParsePoint(Arg(args, "--click"), out clickProbe);
            hasHoverProbe = TryParsePoint(Arg(args, "--hover"), out hoverProbe);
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
                else if (va == "parts" || va == "thermal" || va == "2") viewMode = 2;
                else if (va == "cfd" || va == "reference" || va == "3") viewMode = 3;
            }
            string colorArg = Arg(args, "--color");
            if (colorArg != null)
            {
                string ca = colorArg.ToLowerInvariant();
                if (ca == "load" || ca == "force") colorMode = 1;
                else if (ca == "component" || ca == "components" || ca == "comp" || ca == "hull") colorMode = 2;
                else colorMode = 0;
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
            if (Array.IndexOf(args, "--test-live") >= 0)
            {
                string title = Text;
                timer.Tick += delegate
                {
                    string mode = followLatest && !paused ? "FOLLOW" : "PAUSED";
                    string caption = title + " [" + mode + "]";
                    if (Text != caption) Text = caption;
                };
            }
            timer.Tick += OnTick;
            timer.Start();
            FormClosed += delegate { timer.Dispose(); };
        }

        // ---------------------------------------------------------------- CFD reference data

        static object CfdGet(Dictionary<string, object> d, string key)
        {
            object v;
            return d != null && d.TryGetValue(key, out v) ? v : null;
        }

        static Dictionary<string, object> CfdDict(object o) { return o as Dictionary<string, object>; }
        static object[] CfdArr(object o)
        {
            object[] arr = o as object[];
            if (arr != null) return arr;
            System.Collections.IList list = o as System.Collections.IList;
            if (list == null) return null;
            object[] res = new object[list.Count];
            for (int i = 0; i < list.Count; i++) res[i] = list[i];
            return res;
        }

        static double CfdNum(object o, double fallback = 0.0)
        {
            if (o == null) return fallback;
            try { return Convert.ToDouble(o, Inv); } catch { return fallback; }
        }

        static string CfdStr(object o)
        {
            return o == null ? "" : Convert.ToString(o, Inv);
        }

        static double[] CfdNumArray(object o)
        {
            object[] arr = CfdArr(o);
            if (arr == null) return new double[0];
            double[] res = new double[arr.Length];
            for (int i = 0; i < arr.Length; i++) res[i] = arr[i] == null ? double.NaN : CfdNum(arr[i], double.NaN);
            return res;
        }

        static CfdDataset ParseCfdDataset(string file)
        {
            JavaScriptSerializer ser = new JavaScriptSerializer();
            ser.MaxJsonLength = 16 * 1024 * 1024;
            Dictionary<string, object> root = ser.Deserialize<Dictionary<string, object>>(File.ReadAllText(file, Encoding.UTF8));
            if (root == null || CfdStr(CfdGet(root, "format")) != "cosmfoundry.cfd.view.v1") return null;
            CfdDataset d = new CfdDataset();
            d.SourceFile = file;
            d.Case = CfdStr(CfdGet(root, "case"));
            if (d.Case.Length == 0) return null;
            d.Title = CfdStr(CfdGet(root, "title"));
            d.Shape = CfdStr(CfdGet(root, "shape"));
            d.Solver = CfdStr(CfdGet(root, "solver"));
            d.Scheme = CfdStr(CfdGet(root, "scheme"));
            d.Provenance = CfdStr(CfdGet(root, "provenance"));
            d.Notes = CfdStr(CfdGet(root, "notes"));
            d.Mach = CfdNum(CfdGet(root, "mach"));
            d.AlphaDeg = CfdNum(CfdGet(root, "alpha_deg"));
            d.Reynolds = CfdNum(CfdGet(root, "reynolds"));
            d.FinalCd = CfdNum(CfdGet(root, "final_cd"));
            d.FinalCl = CfdNum(CfdGet(root, "final_cl"));
            d.CpMin = CfdNum(CfdGet(root, "cp_min"));
            d.CpMax = CfdNum(CfdGet(root, "cp_max"));
            d.MachMin = CfdNum(CfdGet(root, "mach_min"));
            d.MachMax = CfdNum(CfdGet(root, "mach_max"));
            d.RefDiameterM = CfdNum(CfdGet(root, "ref_diameter_m"), 1.0);
            d.RadiusM = CfdNum(CfdGet(root, "radius_m"), 0.5 * d.RefDiameterM);
            d.MeshCells = (int)Math.Round(CfdNum(CfdGet(root, "mesh_cells")));
            d.Iterations = (int)Math.Round(CfdNum(CfdGet(root, "iterations")));

            object[] surface = CfdArr(CfdGet(root, "surface"));
            if (surface == null) return null;
            foreach (object it in surface)
            {
                Dictionary<string, object> o = CfdDict(it);
                if (o == null) continue;
                CfdSurfacePoint s = new CfdSurfacePoint();
                s.ThetaDeg = CfdNum(CfdGet(o, "theta_deg"));
                s.XOverD = CfdNum(CfdGet(o, "x_over_d"));
                s.YOverD = CfdNum(CfdGet(o, "y_over_d"));
                s.Cp = CfdNum(CfdGet(o, "cp"));
                s.Mach = CfdNum(CfdGet(o, "mach"));
                d.Surface.Add(s);
            }
            if (d.Surface.Count < 8) return null;

            Dictionary<string, object> field = CfdDict(CfdGet(root, "field"));
            if (field == null) return null;
            d.Nx = (int)Math.Round(CfdNum(CfdGet(field, "nx")));
            d.Ny = (int)Math.Round(CfdNum(CfdGet(field, "ny")));
            d.XMin = CfdNum(CfdGet(field, "x_min"), -2.0);
            d.XMax = CfdNum(CfdGet(field, "x_max"), 2.5);
            d.YMin = CfdNum(CfdGet(field, "y_min"), -2.0);
            d.YMax = CfdNum(CfdGet(field, "y_max"), 2.0);
            d.FieldMach = CfdNumArray(CfdGet(field, "mach"));
            d.FieldCp = CfdNumArray(CfdGet(field, "cp"));
            if (d.Nx < 2 || d.Ny < 2 || d.FieldMach.Length != d.Nx * d.Ny || d.FieldCp.Length != d.Nx * d.Ny) return null;

            object[] contours = CfdArr(CfdGet(root, "contours"));
            if (contours != null)
            {
                foreach (object it in contours)
                {
                    Dictionary<string, object> o = CfdDict(it);
                    if (o == null) continue;
                    CfdContour c = new CfdContour();
                    c.Level = CfdNum(CfdGet(o, "level"));
                    object major;
                    c.Major = o.TryGetValue("major", out major) && major is bool && (bool)major;
                    object[] lines = CfdArr(CfdGet(o, "polylines"));
                    if (lines != null)
                    {
                        foreach (object lv in lines)
                        {
                            object[] flat = CfdArr(lv);
                            if (flat == null || flat.Length < 4) continue;
                            double[] pts = new double[flat.Length];
                            for (int i = 0; i < flat.Length; i++) pts[i] = CfdNum(flat[i]);
                            c.Polylines.Add(pts);
                        }
                    }
                    d.Contours.Add(c);
                }
            }

            Dictionary<string, object> cut = CfdDict(CfdGet(root, "cutline"));
            if (cut != null) { d.CutX = CfdNumArray(CfdGet(cut, "x_over_d")); d.CutMach = CfdNumArray(CfdGet(cut, "mach")); }

            object[] conv = CfdArr(CfdGet(root, "convergence"));
            if (conv != null)
            {
                List<double> ci = new List<double>(), cc = new List<double>();
                foreach (object it in conv)
                {
                    object[] pair = CfdArr(it);
                    if (pair == null || pair.Length < 2) continue;
                    ci.Add(CfdNum(pair[0]));
                    cc.Add(CfdNum(pair[1]));
                }
                d.ConvIter = ci.ToArray();
                d.ConvCd = cc.ToArray();
            }
            return d;
        }

        void ResolveAndLoadCfd(string dirArg, string preferredCase)
        {
            string exeDir = AppDomain.CurrentDomain.BaseDirectory;
            string[] candidates;
            if (!string.IsNullOrEmpty(dirArg))
            {
                candidates = new[] { Path.GetFullPath(dirArg) };
            }
            else
            {
                candidates = new[]
                {
                    Path.GetFullPath(Path.Combine(exeDir, @"..\AeroLab\Cfd")),
                    Path.GetFullPath(Path.Combine(exeDir, @"..\..\Tools\AeroReferenceData\cfd")),
                    Path.GetFullPath(Path.Combine(Environment.CurrentDirectory, @"Tools\AeroReferenceData\cfd"))
                };
            }
            cfdDir = candidates[0];
            foreach (string cand in candidates)
            {
                if (Directory.Exists(cand) && Directory.GetFiles(cand, "*.cfd.json").Length > 0) { cfdDir = cand; break; }
            }
            if (!Directory.Exists(cfdDir)) return;
            foreach (string file in Directory.GetFiles(cfdDir, "*.cfd.json").OrderBy(x => x, StringComparer.OrdinalIgnoreCase))
            {
                try
                {
                    CfdDataset d = ParseCfdDataset(file);
                    if (d != null) cfdSets.Add(d);
                }
                catch { }
            }
            cfdSets.Sort(delegate(CfdDataset a, CfdDataset b)
            {
                int c = a.Mach.CompareTo(b.Mach);
                return c != 0 ? c : string.CompareOrdinal(a.Case, b.Case);
            });
            if (!string.IsNullOrEmpty(preferredCase))
            {
                for (int i = 0; i < cfdSets.Count; i++)
                {
                    if (string.Equals(cfdSets[i].Case, preferredCase, StringComparison.OrdinalIgnoreCase))
                    {
                        cfdIndex = i;
                        cfdPinned = true;
                        break;
                    }
                }
            }
            if (cfdIndex < 0 && cfdSets.Count > 0) cfdIndex = 0;
        }

        void EnsureCfdSelection()
        {
            if (cfdSets.Count == 0) { cfdIndex = -1; return; }
            if (cfdIndex < 0 || cfdIndex >= cfdSets.Count) cfdIndex = 0;
            if (cfdPinned) return;
            AeroSample cur = CurSample();
            if (cur == null) return;
            int best = 0;
            double bestD = double.MaxValue;
            for (int i = 0; i < cfdSets.Count; i++)
            {
                double dd = Math.Abs(cfdSets[i].Mach - cur.Mach);
                if (dd < bestD) { bestD = dd; best = i; }
            }
            cfdIndex = best;
        }

        CfdDataset CurrentCfd()
        {
            return cfdIndex >= 0 && cfdIndex < cfdSets.Count ? cfdSets[cfdIndex] : null;
        }

        void CycleCfd(int dir)
        {
            if (cfdSets.Count == 0) return;
            cfdIndex = ((cfdIndex < 0 ? 0 : cfdIndex) + dir + cfdSets.Count) % cfdSets.Count;
            cfdPinned = true;
            Invalidate();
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
                if (hasClickProbe)
                {
                    probeClicking = true;
                    HandleLeftClick(clickProbe, 1);
                    probeClicking = false;
                    draggingTimeline = false;
                    dragging3d = false;
                    Cursor = Cursors.Default;
                    hoverKey = "";
                    hoverPolar = -1;
                    hoverPartName = "";
                    hoverChart = -1;
                    hoverChartIdx = -1;
                    Invalidate();
                    Update();
                    DrawToBitmap(bmp, new Rectangle(0, 0, Width, Height));
                }
                if (hasHoverProbe)
                {
                    UpdateHover(hoverProbe);
                    Invalidate();
                    Update();
                    DrawToBitmap(bmp, new Rectangle(0, 0, Width, Height));
                }
                bmp.Save(snapshotPath, System.Drawing.Imaging.ImageFormat.Png);
            }
            WriteSnapshotJson(Path.ChangeExtension(snapshotPath, ".json"));
            Close();
        }

        static string ExtractProjectPath(string cmd)
        {
            int idx = cmd.IndexOf(".uproject", StringComparison.OrdinalIgnoreCase);
            if (idx < 0) return null;
            int end = idx + ".uproject".Length;
            int start;
            if (idx > 0 && cmd[idx - 1] == '"')
            {
                start = cmd.LastIndexOf('"', idx - 2) + 1;
                if (start < 0) start = 0;
            }
            else
            {
                int sp = cmd.LastIndexOf(' ', idx);
                start = sp < 0 ? 0 : sp + 1;
            }
            return cmd.Substring(start, end - start).Trim('"');
        }

        static string DiscoverGameFolder(string relativeLeaf, string pattern)
        {
            string bestFolder = null;
            DateTime bestWrite = DateTime.MinValue;
            try
            {
                using (var searcher = new ManagementObjectSearcher(
                    "SELECT CommandLine FROM Win32_Process WHERE Name='UnrealEditor.exe' OR Name='UnrealEditor-Cmd.exe'"))
                foreach (ManagementObject proc in searcher.Get())
                {
                    string cmd = proc["CommandLine"] as string;
                    if (string.IsNullOrEmpty(cmd) || cmd.IndexOf("-game", StringComparison.OrdinalIgnoreCase) < 0) continue;
                    string proj = ExtractProjectPath(cmd);
                    if (string.IsNullOrEmpty(proj)) continue;
                    string dir = Path.GetDirectoryName(proj);
                    if (string.IsNullOrEmpty(dir)) continue;
                    string candidate = Path.Combine(dir, relativeLeaf);
                    if (!Directory.Exists(candidate)) continue;
                    DateTime newest = DateTime.MinValue;
                    try
                    {
                        foreach (FileInfo fi in new DirectoryInfo(candidate).GetFiles(pattern))
                            if (fi.LastWriteTimeUtc > newest) newest = fi.LastWriteTimeUtc;
                    }
                    catch (Exception) { }
                    if (bestFolder == null || newest > bestWrite) { bestFolder = candidate; bestWrite = newest; }
                }
            }
            catch (Exception) { }
            return bestFolder;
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
                        if (fi.Length > 0 && !fi.Name.EndsWith(".parts.csv", StringComparison.OrdinalIgnoreCase)) list.Add(fi.FullName);
                    }
                }
            }
            catch (Exception) { }
            return list;
        }

        void Poll()
        {
            if (followLatest && !explicitDir)
            {
                DateTime now = DateTime.UtcNow;
                if (now >= nextDiscover)
                {
                    nextDiscover = now.AddSeconds(2);
                    string discovered = DiscoverGameFolder(@"Saved\AeroLab\Flight", "flight-aero-*.csv");
                    if (discovered != null && !string.Equals(discovered, folder, StringComparison.OrdinalIgnoreCase))
                    {
                        folder = discovered;
                        if (!explicitTelemetryDir)
                        {
                            string nearFolder = Path.GetFullPath(Path.Combine(folder, @"..\..\Telemetry\Flights"));
                            string nearExe = Path.GetFullPath(Path.Combine(AppDomain.CurrentDomain.BaseDirectory, @"..\Telemetry\Flights"));
                            telemetryDir = Directory.Exists(nearFolder) || !Directory.Exists(nearExe) ? nearFolder : nearExe;
                        }
                        sourcePath = "";
                        ResetTelemetryLink();
                    }
                }
            }
            List<string> files = ScanFiles();
            sessionFiles = files;
            if (followLatest)
            {
                if (files.Count == 0) return;
                string newest = files[0];
                if (!string.Equals(newest, sourcePath, StringComparison.OrdinalIgnoreCase))
                {
                    SwitchSource(newest, true);
                }
                else
                {
                    ReadAppended();
                }
            }
            EnsureTelemetryLoaded();
        }

        void ResetTelemetryLink()
        {
            telemetryResolved = false;
            telemetryRetryLength = -1;
            telemetryKnownFiles.Clear();
            telemetrySampleTails.Clear();
            telemetryEventTails.Clear();
            telemetryByGuid.Clear();
            telemetryEventsByGuid.Clear();
            telemetrySampleFile = "";
            telemetryEventFile = "";
            telemetryTargetGuid = "";
        }

        void SwitchSource(string path, bool liveTail)
        {
            sourcePath = path;
            tail = liveTail;
            offset = 0;
            headerSeen = false;
            pendingLine.SetLength(0);
            samples.Clear();
            skipped = 0;
            cursorIdx = 0;
            partScroll = 0;
            ResetStats();
            ResetTelemetryLink();
            if (tail)
            {
                // Start near the tail of a long running flight log instead of
                // reading tens of megabytes of old rows into memory up front.
                try
                {
                    long len = new FileInfo(path).Length;
                    if (len > LiveTailBytes)
                    {
                        using (var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
                        {
                            fs.Seek(len - LiveTailBytes, SeekOrigin.Begin);
                            int b;
                            while ((b = fs.ReadByte()) >= 0)
                            {
                                if (b == (byte)'\n') { offset = fs.Position; break; }
                            }
                            if (offset <= 0) offset = len - LiveTailBytes;
                        }
                    }
                }
                catch (Exception) { offset = 0; }
                ReadAppended();
            }
            else ReadWhole();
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
                    int n;
                    while ((n = fs.Read(readBuffer, 0, readBuffer.Length)) > 0)
                    {
                        offset += n;
                        ProcessBuffer(readBuffer, n);
                    }
                    offset = fs.Position;
                }
            }
            catch (IOException) { return; }
            catch (UnauthorizedAccessException) { return; }
            // A missing trailing newline on the last line of a replay file still counts.
            FlushPendingLine();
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
                        pendingLine.SetLength(0);
                        samples.Clear();
                        skipped = 0;
                        cursorIdx = 0;
                        ResetStats();
                        ResetTelemetryLink();
                    }
                    if (fs.Length == offset) return;
                    fs.Seek(offset, SeekOrigin.Begin);
                    int n;
                    while ((n = fs.Read(readBuffer, 0, readBuffer.Length)) > 0)
                    {
                        offset += n;
                        ProcessBuffer(readBuffer, n);
                    }
                }
            }
            catch (IOException) { return; }
            catch (UnauthorizedAccessException) { return; }
            if (!paused && samples.Count > 0) cursorIdx = samples.Count - 1;
            if (cursorIdx >= samples.Count) cursorIdx = Math.Max(0, samples.Count - 1);
            if (cursorIdx < 0) cursorIdx = 0;
        }

        void DeliverLine(byte[] buf, int offset, int count)
        {
            if (count > 0 && buf[offset + count - 1] == (byte)'\r') count--;
            if (count <= 0) return;
            HandleLine(Encoding.UTF8.GetString(buf, offset, count));
        }

        void ProcessBuffer(byte[] buf, int count)
        {
            int start = 0;
            for (int i = 0; i < count; i++)
            {
                if (buf[i] != (byte)'\n') continue;
                int segLen = i - start;
                if (pendingLine.Length == 0)
                {
                    DeliverLine(buf, start, segLen);
                }
                else
                {
                    if (pendingLine.Length + segLen <= MaxLineBytes)
                    {
                        pendingLine.Write(buf, start, segLen);
                        DeliverLine(pendingLine.GetBuffer(), 0, (int)pendingLine.Length);
                    }
                    else
                    {
                        skipped++;
                    }
                    pendingLine.SetLength(0);
                }
                start = i + 1;
            }
            int remain = count - start;
            if (remain > 0)
            {
                if (pendingLine.Length + remain <= MaxLineBytes)
                {
                    pendingLine.Write(buf, start, remain);
                }
                else
                {
                    pendingLine.SetLength(0);
                    skipped++;
                }
            }
        }

        void FlushPendingLine()
        {
            if (pendingLine.Length <= 0) return;
            DeliverLine(pendingLine.GetBuffer(), 0, (int)pendingLine.Length);
            pendingLine.SetLength(0);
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
            AeroSample prev = samples.Count > 0 ? samples[samples.Count - 1] : null;
            IntegrateAttitude(prev, s);
            samples.Add(s);
            UpdateStats(s, samples.Count - 1);
            if (samples.Count > MaxSamples + TrimBatch)
            {
                int drop = samples.Count - MaxSamples;
                samples.RemoveRange(0, drop);
                if (cursorIdx >= drop) cursorIdx -= drop; else cursorIdx = 0;
                // Indices of recorded maxima shift with the trim; rebuild the
                // stats over the retained window so jump-to-max remains valid.
                ResetStats();
                for (int i = 0; i < samples.Count; i++) UpdateStats(samples[i], i);
            }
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

        static bool ParseDoubleList(string text, out double[] values)
        {
            values = new double[0];
            if (text == null) return false;
            text = text.Trim();
            if (text.Length == 0) return true;
            string[] parts = text.Split('|');
            var list = new double[parts.Length];
            for (int i = 0; i < parts.Length; i++)
            {
                if (!double.TryParse(parts[i].Trim(), NumberStyles.Float, Inv, out list[i])
                    || double.IsNaN(list[i]) || double.IsInfinity(list[i])) return false;
            }
            values = list;
            return true;
        }

        static bool ParseStringList(string text, out string[] values)
        {
            values = new string[0];
            if (text == null) return false;
            text = text.Trim();
            if (text.Length == 0) return true;
            values = text.Split('|');
            return true;
        }

        static string ReuseString(string value, ref string cache)
        {
            if (string.Equals(value, cache, StringComparison.Ordinal)) return cache;
            cache = value;
            return value;
        }

        static bool SameStrings(string[] a, string[] b)
        {
            if (ReferenceEquals(a, b)) return true;
            if (a == null || b == null || a.Length != b.Length) return false;
            for (int i = 0; i < a.Length; i++)
            {
                if (!string.Equals(a[i], b[i], StringComparison.Ordinal)) return false;
            }
            return true;
        }

        static bool SameDoubles(double[] a, double[] b)
        {
            if (ReferenceEquals(a, b)) return true;
            if (a == null || b == null || a.Length != b.Length) return false;
            for (int i = 0; i < a.Length; i++)
            {
                if (a[i] != b[i]) return false;
            }
            return true;
        }

        static string[] ReuseStrings(string[] value, ref string[] cache)
        {
            if (SameStrings(value, cache)) return cache;
            cache = value;
            return value;
        }

        static double[] ReuseDoubles(double[] value, ref double[] cache)
        {
            if (SameDoubles(value, cache)) return cache;
            cache = value;
            return value;
        }

        static bool ParseVectorList(string text, out V3[] values)
        {
            values = new V3[0];
            if (text == null) return false;
            text = text.Trim();
            if (text.Length == 0) return true;
            string[] parts = text.Split('|');
            var list = new V3[parts.Length];
            for (int i = 0; i < parts.Length; i++)
            {
                string[] xyz = parts[i].Split(':');
                if (xyz.Length != 3) return false;
                double x, y, z;
                if (!double.TryParse(xyz[0].Trim(), NumberStyles.Float, Inv, out x)
                    || !double.TryParse(xyz[1].Trim(), NumberStyles.Float, Inv, out y)
                    || !double.TryParse(xyz[2].Trim(), NumberStyles.Float, Inv, out z)) return false;
                list[i] = new V3(x, y, z);
            }
            values = list;
            return true;
        }

        // Column 88: pipe-separated modeled airframe loads "name:fx:fy:fz:px:py:pz:cl".
        static bool ParseAircraftComponents(string text, out string[] names, out V3[] forces, out V3[] points, out double[] cls)
        {
            names = new string[0]; forces = new V3[0]; points = new V3[0]; cls = new double[0];
            if (text == null) return false;
            text = text.Trim();
            if (text.Length == 0) return true;
            string[] parts = text.Split('|');
            var n = new string[parts.Length];
            var f = new V3[parts.Length];
            var p = new V3[parts.Length];
            var c = new double[parts.Length];
            for (int i = 0; i < parts.Length; i++)
            {
                string[] q = parts[i].Split(':');
                if (q.Length < 8) return false;
                double[] v = new double[7];
                for (int k = 0; k < 7; k++)
                {
                    if (!double.TryParse(q[k + 1].Trim(), NumberStyles.Float, Inv, out v[k])
                        || double.IsNaN(v[k]) || double.IsInfinity(v[k])) return false;
                }
                n[i] = q[0].Trim();
                f[i] = new V3(v[0], v[1], v[2]);
                p[i] = new V3(v[3], v[4], v[5]);
                c[i] = v[6];
            }
            names = n; forces = f; points = p; cls = c;
            return true;
        }

        static void IntegrateAttitude(AeroSample prev, AeroSample s)
        {
            if (prev == null || !s.HasOmega || !prev.HasOmega)
            {
                s.QX = 0.0; s.QY = 0.0; s.QZ = 0.0; s.QW = 1.0;
                return;
            }
            double dt = s.Time - prev.Time;
            if (dt <= 0.0 || dt > 5.0)
            {
                s.QX = prev.QX; s.QY = prev.QY; s.QZ = prev.QZ; s.QW = prev.QW;
                return;
            }
            double wx = 0.5 * (prev.OmegaX + s.OmegaX);
            double wy = 0.5 * (prev.OmegaY + s.OmegaY);
            double wz = 0.5 * (prev.OmegaZ + s.OmegaZ);
            double wlen = Math.Sqrt(wx * wx + wy * wy + wz * wz);
            double angle = wlen * dt;
            double dw = 1.0, dx = 0.0, dy = 0.0, dz = 0.0;
            if (angle > 1.0e-12 && wlen > 1.0e-12)
            {
                double half = angle * 0.5;
                double sn = Math.Sin(half) / wlen;
                dw = Math.Cos(half);
                dx = wx * sn; dy = wy * sn; dz = wz * sn;
            }
            double aw = prev.QW, ax = prev.QX, ay = prev.QY, az = prev.QZ;
            // q_next = q_prev * exp(omega_body * dt / 2)
            double rw = aw * dw - ax * dx - ay * dy - az * dz;
            double rx = aw * dx + ax * dw + ay * dz - az * dy;
            double ry = aw * dy - ax * dz + ay * dw + az * dx;
            double rz = aw * dz + ax * dy - ay * dx + az * dw;
            double n = Math.Sqrt(rw * rw + rx * rx + ry * ry + rz * rz);
            if (n < 1.0e-12) { s.QX = 0.0; s.QY = 0.0; s.QZ = 0.0; s.QW = 1.0; return; }
            s.QW = rw / n; s.QX = rx / n; s.QY = ry / n; s.QZ = rz / n;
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
            s.HasRawLoads = f.Count >= 88 && D(f, 85, out s.RawForceN) && D(f, 86, out s.RawTorqueNm)
                && D(f, 87, out s.AppliedScale) && s.RawForceN >= 0 && s.RawTorqueNm >= 0
                && s.AppliedScale >= 0 && s.AppliedScale <= 1;
            s.Body = ReuseString(f[1], ref cachedBody);
            s.Vessel = ReuseString(f[2], ref cachedVessel);
            s.Guid = ReuseString(f[3], ref cachedGuid);

            // Extension 2: attitude, real force vectors, orbit/propellant/mass.
            double v;
            bool omegaOk = false;
            if (f.Count > 37 && D(f, 35, out v))
            {
                s.OmegaX = v;
                omegaOk = D(f, 36, out s.OmegaY) && D(f, 37, out s.OmegaZ);
            }
            s.HasOmega = omegaOk;
            if (!omegaOk) { s.OmegaX = s.OmegaY = s.OmegaZ = 0.0; }
            if (f.Count > 49 && D(f, 38, out s.DragDirX) && D(f, 39, out s.DragDirY) && D(f, 40, out s.DragDirZ)
                && D(f, 41, out s.LiftDirX) && D(f, 42, out s.LiftDirY) && D(f, 43, out s.LiftDirZ)
                && D(f, 44, out s.DragFx) && D(f, 45, out s.DragFy) && D(f, 46, out s.DragFz)
                && D(f, 47, out s.LiftFx) && D(f, 48, out s.LiftFy) && D(f, 49, out s.LiftFz))
            {
                s.HasVectors = true;
            }
            if (f.Count > 60 && D(f, 50, out s.VerticalMps) && D(f, 51, out s.ApoM) && D(f, 52, out s.PeriM)
                && D(f, 53, out s.Ecc) && D(f, 54, out s.IncDeg))
            {
                double bound;
                if (D(f, 55, out bound)) s.OrbitBound = bound != 0.0;
                double curFuel, capFuel, nonFuel, payload;
                if (D(f, 56, out curFuel)) s.StageFuelKg = curFuel;
                if (D(f, 57, out capFuel)) s.StageFuelCapKg = capFuel;
                double[] stageFuels;
                if (ParseDoubleList(f[58], out stageFuels)) s.StageFuelsKg = stageFuels;
                if (D(f, 59, out nonFuel)) s.MassNonFuelKg = nonFuel;
                if (D(f, 60, out payload)) s.PayloadMassKg = payload;
                s.HasOrbit = true;
            }
            // Extension 1: thermal summary.
            if (f.Count > 72 && D(f, 61, out s.HottestShieldK) && D(f, 62, out s.PeakFluxWm2)
                && D(f, 63, out s.TotalLossKg) && D(f, 64, out s.AblatorFraction) && D(f, 65, out s.ShieldCoverage)
                && D(f, 66, out s.CriticalK) && D(f, 67, out s.CriticalLimitK) && D(f, 69, out s.CriticalShieldProt)
                && D(f, 71, out s.HeatFluxWm2) && D(f, 72, out s.HeatTempK))
            {
                double chute;
                if (D(f, 70, out chute)) s.ChuteTooHot = chute != 0.0;
                s.CriticalPartId = f[68];
                s.HasThermal = true;
            }
            // Structure.
            if (f.Count > 75 && D(f, 73, out s.MinJointStrengthN) && D(f, 74, out s.JointUtilization))
            {
                double damaged;
                if (D(f, 75, out damaged)) s.DamagedJointCount = (int)Math.Round(damaged);
                s.HasStructure = true;
            }
            // Per-part lists in AeroParts order.
            if (f.Count > 84)
            {
                string[] ids;
                double[] temps, ablated, limits, core, mass, fuel;
                V3[] forces, points;
                if (ParseStringList(f[76], out ids) && ParseDoubleList(f[77], out temps)
                    && ParseDoubleList(f[78], out ablated) && ParseDoubleList(f[79], out limits)
                    && ParseDoubleList(f[80], out core) && ParseDoubleList(f[81], out mass)
                    && ParseDoubleList(f[82], out fuel) && ParseVectorList(f[83], out forces)
                    && ParseVectorList(f[84], out points))
                {
                    s.PartIds = ReuseStrings(ids, ref cachedPartIds);
                    s.PartTempsK = temps;
                    s.PartAblatedKg = ablated;
                    s.PartLimitsK = ReuseDoubles(limits, ref cachedPartLimits);
                    s.PartCoreK = core;
                    s.PartMassKg = mass;
                    s.PartFuelKg = fuel;
                    s.PartForcesN = forces;
                    s.PartPointsM = points;
                    s.HasParts = ids.Length > 0;
                }
            }
            if (f.Count > 88)
            {
                string[] cn; V3[] cf, cp; double[] cc;
                if (ParseAircraftComponents(f[88], out cn, out cf, out cp, out cc))
                {
                    s.AircraftCompNames = ReuseStrings(cn, ref cachedAircraftNames);
                    s.AircraftCompForcesN = cf;
                    s.AircraftCompPointsM = cp;
                    s.AircraftCompCl = cc;
                }
            }
            return s;
        }

        static string NormGuid(string guid)
        {
            if (string.IsNullOrEmpty(guid)) return "";
            string s = guid.Trim().Trim('"');
            s = s.Replace("-", "").Replace("{", "").Replace("}", "").Replace(" ", "");
            return s.ToUpperInvariant();
        }

        static string EventPathFor(string samplePath)
        {
            if (samplePath.EndsWith("-samples.csv", StringComparison.OrdinalIgnoreCase))
                return samplePath.Substring(0, samplePath.Length - "-samples.csv".Length) + "-events.csv";
            return "";
        }

        static bool ForEachSharedLine(string path, Action<string> action)
        {
            try
            {
                using (var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
                using (var sr = new StreamReader(fs, Encoding.UTF8, true, 64 * 1024))
                {
                    string line;
                    while ((line = sr.ReadLine()) != null) action(line);
                }
                return true;
            }
            catch (Exception) { return false; }
        }

        // Telemetry files contain many vessels. Match the third CSV field
        // (vessel_guid) in place so unrelated rows never allocate a row model.
        static bool ThirdFieldGuidEquals(string line, string normTarget)
        {
            if (string.IsNullOrEmpty(normTarget)) return false;
            int p1 = line.IndexOf(',');
            if (p1 < 0) return false;
            int p2 = line.IndexOf(',', p1 + 1);
            if (p2 < 0) return false;
            int p3 = line.IndexOf(',', p2 + 1);
            int start = p2 + 1;
            int end = p3 < 0 ? line.Length : p3;
            int ti = 0;
            for (int i = start; i < end; i++)
            {
                char c = line[i];
                if (c == '"' || c == ' ' || c == '-' || c == '{' || c == '}') continue;
                if (ti >= normTarget.Length) return false;
                if (char.ToUpperInvariant(c) != normTarget[ti++]) return false;
            }
            return ti == normTarget.Length;
        }

        static void SortAndDedupeSamples(List<TelemetrySample> list)
        {
            if (list == null || list.Count < 2) return;
            list.Sort(delegate(TelemetrySample a, TelemetrySample b) { return a.Time.CompareTo(b.Time); });
            int w = 0;
            for (int i = 0; i < list.Count; i++)
            {
                if (w > 0 && Math.Abs(list[w - 1].Time - list[i].Time) < 1.0e-9) { list[w - 1] = list[i]; continue; }
                list[w++] = list[i];
            }
            if (w < list.Count) list.RemoveRange(w, list.Count - w);
        }

        static void SortAndDedupeEvents(List<TelemetryEvent> list)
        {
            if (list == null || list.Count < 2) return;
            list.Sort(delegate(TelemetryEvent a, TelemetryEvent b) { return a.Time.CompareTo(b.Time); });
        }

        static TelemetrySample ParseTelemetrySampleLine(string line, out string guid)
        {
            guid = "";
            List<string> f = SplitCsv(line);
            if (f.Count < 29) return null;
            double v;
            TelemetrySample t = new TelemetrySample();
            if (!D(f, 1, out t.Time)) return null;
            guid = NormGuid(f[2]);
            if (guid.Length == 0) return null;
            t.Utc = f[0];
            t.Vessel = f[3];
            t.Body = f[4];
            if (!D(f, 5, out t.AltM) || !D(f, 6, out t.SpeedMps) || !D(f, 7, out t.VerticalMps)) return null;
            t.ApoM = t.PeriM = t.Ecc = -1.0;
            if (D(f, 8, out v)) t.ApoM = v;
            if (D(f, 9, out v)) t.PeriM = v;
            if (D(f, 10, out v)) t.Ecc = v;
            if (!D(f, 11, out t.IncDeg)) t.IncDeg = 0.0;
            D(f, 12, out t.MassKg); D(f, 13, out t.FuelKg);
            if (D(f, 14, out v)) t.Stage = (int)Math.Round(v);
            D(f, 15, out t.Throttle); D(f, 16, out t.ThrustN); D(f, 17, out t.AccelMps2);
            D(f, 18, out t.QPa); D(f, 19, out t.EC); D(f, 20, out t.ECCap);
            D(f, 21, out t.HeatFluxWm2); D(f, 22, out t.HeatK);
            if (D(f, 23, out v)) t.GuidanceKind = (int)Math.Round(v);
            if (D(f, 24, out v)) t.GuidancePhase = (int)Math.Round(v);
            D(f, 25, out t.NodeDvMps);
            if (D(f, 26, out v)) t.SasMode = (int)Math.Round(v);
            int flags = 0;
            if (D(f, 27, out v)) flags = (int)Math.Round(v);
            t.Flags = flags;
            t.Bound = (flags & 16) != 0 || (t.ApoM >= 0.0 && t.PeriM >= 0.0 && t.Ecc >= 0.0);
            if (f.Count > 28)
            {
                ulong sv;
                if (ulong.TryParse(f[28].Trim(), NumberStyles.Integer, Inv, out sv)) t.StateVersion = sv;
            }
            return t;
        }

        static TelemetryEvent ParseTelemetryEventLine(string line, out string guid)
        {
            guid = "";
            List<string> f = SplitCsv(line);
            if (f.Count < 9) return null;
            double t;
            if (!D(f, 1, out t)) return null;
            guid = NormGuid(f[2]);
            if (guid.Length == 0) return null;
            TelemetryEvent e = new TelemetryEvent();
            e.Utc = f[0];
            e.Time = t;
            e.Vessel = f[3];
            e.Kind = f[4];
            double warn;
            D(f, 5, out warn);
            e.Warning = warn != 0.0;
            e.Detail = f[6];
            D(f, 7, out e.MassKg);
            D(f, 8, out e.FuelKg);
            return e;
        }

        static void AddTelemetrySample(Dictionary<string, List<TelemetrySample>> store, string guid, TelemetrySample sample)
        {
            List<TelemetrySample> list;
            if (!store.TryGetValue(guid, out list))
            {
                list = new List<TelemetrySample>();
                store[guid] = list;
            }
            if (list.Count > 0 && sample.Time < list[list.Count - 1].Time) SortAndDedupeSamples(list);
            list.Add(sample);
            if (list.Count > MaxTelemetrySamples + 1000)
            {
                list.RemoveRange(0, list.Count - MaxTelemetrySamples);
            }
        }

        static void AddTelemetryEvent(Dictionary<string, List<TelemetryEvent>> store, string guid, TelemetryEvent ev)
        {
            List<TelemetryEvent> list;
            if (!store.TryGetValue(guid, out list))
            {
                list = new List<TelemetryEvent>();
                store[guid] = list;
            }
            if (list.Count > 0 && ev.Time < list[list.Count - 1].Time) SortAndDedupeEvents(list);
            list.Add(ev);
            if (list.Count > MaxTelemetryEvents + 200)
            {
                list.RemoveRange(0, list.Count - MaxTelemetryEvents);
            }
        }

        static long CollectMatchingTelemetrySamples(string path, string targetGuid, List<TelemetrySample> dest)
        {
            long len;
            try { len = new FileInfo(path).Length; } catch (Exception) { return -1; }
            bool added = false;
            bool ok = ForEachSharedLine(path, delegate(string line)
            {
                if (line.Length == 0 || line.StartsWith("utc,", StringComparison.Ordinal)) return;
                if (!ThirdFieldGuidEquals(line, targetGuid)) return;
                string rowGuid;
                TelemetrySample ts = ParseTelemetrySampleLine(line, out rowGuid);
                if (ts == null || !string.Equals(rowGuid, targetGuid, StringComparison.OrdinalIgnoreCase)) return;
                dest.Add(ts);
                added = true;
                if (dest.Count > MaxTelemetrySamples + 2000)
                {
                    dest.RemoveRange(0, dest.Count - MaxTelemetrySamples);
                }
            });
            return ok && added ? len : -1;
        }

        static long CollectMatchingTelemetryEvents(string path, string targetGuid, List<TelemetryEvent> dest)
        {
            long len;
            try { len = new FileInfo(path).Length; } catch (Exception) { return -1; }
            bool added = false;
            bool ok = ForEachSharedLine(path, delegate(string line)
            {
                if (line.Length == 0 || line.StartsWith("utc,", StringComparison.Ordinal)) return;
                if (!ThirdFieldGuidEquals(line, targetGuid)) return;
                string rowGuid;
                TelemetryEvent ev = ParseTelemetryEventLine(line, out rowGuid);
                if (ev == null || !string.Equals(rowGuid, targetGuid, StringComparison.OrdinalIgnoreCase)) return;
                dest.Add(ev);
                added = true;
                if (dest.Count > MaxTelemetryEvents + 200)
                {
                    dest.RemoveRange(0, dest.Count - MaxTelemetryEvents);
                }
            });
            return ok && added ? len : -1;
        }

        void ResolveTelemetry(List<string> sampleCandidates, List<string> eventCandidates, string targetGuid)
        {
            telemetryByGuid.Clear();
            telemetryEventsByGuid.Clear();
            telemetrySampleTails.Clear();
            telemetryEventTails.Clear();
            telemetrySampleFile = "";
            telemetryEventFile = "";
            telemetryTargetGuid = targetGuid;
            int kept = 0;
            foreach (string sf in sampleCandidates)
            {
                if (kept >= 8) break;
                var mine = new List<TelemetrySample>();
                long len = CollectMatchingTelemetrySamples(sf, targetGuid, mine);
                if (len < 0 || mine.Count == 0) continue;
                List<TelemetrySample> dest;
                if (!telemetryByGuid.TryGetValue(targetGuid, out dest))
                {
                    dest = new List<TelemetrySample>();
                    telemetryByGuid[targetGuid] = dest;
                }
                dest.AddRange(mine);
                SortAndDedupeSamples(dest);
                if (dest.Count > MaxTelemetrySamples)
                {
                    dest.RemoveRange(0, dest.Count - MaxTelemetrySamples);
                }
                telemetrySampleTails.Add(new TelemetryFileTail { Path = sf, Offset = len });
                if (telemetrySampleFile.Length == 0) telemetrySampleFile = Path.GetFileName(sf);
                string ef = EventPathFor(sf);
                if (ef.Length > 0 && File.Exists(ef))
                {
                    var events = new List<TelemetryEvent>();
                    long elen = CollectMatchingTelemetryEvents(ef, targetGuid, events);
                    if (elen >= 0 && events.Count > 0)
                    {
                        List<TelemetryEvent> edest;
                        if (!telemetryEventsByGuid.TryGetValue(targetGuid, out edest))
                        {
                            edest = new List<TelemetryEvent>();
                            telemetryEventsByGuid[targetGuid] = edest;
                        }
                        edest.AddRange(events);
                        SortAndDedupeEvents(edest);
                        if (edest.Count > MaxTelemetryEvents)
                        {
                            edest.RemoveRange(0, edest.Count - MaxTelemetryEvents);
                        }
                        telemetryEventTails.Add(new TelemetryFileTail { Path = ef, Offset = elen });
                        if (telemetryEventFile.Length == 0) telemetryEventFile = Path.GetFileName(ef);
                    }
                }
                kept++;
            }
            telemetryRetryLength = -1;
            if (telemetrySampleTails.Count == 0 && sampleCandidates.Count > 0)
            {
                try { telemetryRetryLength = new FileInfo(sampleCandidates[0]).Length; }
                catch (Exception) { }
            }
            telemetryResolved = true;
        }

        bool AppendTelemetryTail(TelemetryFileTail tail, bool events)
        {
            if (!File.Exists(tail.Path)) return true;
            try
            {
                long len = new FileInfo(tail.Path).Length;
                if (len < tail.Offset) return false;
                if (len == tail.Offset) return true;
                byte[] buf;
                int n = 0;
                using (var fs = new FileStream(tail.Path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
                {
                    long remain = fs.Length - tail.Offset;
                    if (remain <= 0) return true;
                    if (remain > 4 * 1024 * 1024) remain = 4 * 1024 * 1024;
                    buf = new byte[(int)remain];
                    fs.Seek(tail.Offset, SeekOrigin.Begin);
                    while (n < buf.Length)
                    {
                        int r = fs.Read(buf, n, buf.Length - n);
                        if (r <= 0) break;
                        n += r;
                    }
                }
                tail.Offset += n;
                string text = tail.Pending + Encoding.UTF8.GetString(buf, 0, n);
                tail.Pending = "";
                int start = 0;
                for (int i = 0; i < text.Length; i++)
                {
                    if (text[i] != '\n') continue;
                    string line = text.Substring(start, i - start).TrimEnd('\r');
                    start = i + 1;
                    if (line.Length == 0 || line.StartsWith("utc,", StringComparison.Ordinal)) continue;
                    if (!ThirdFieldGuidEquals(line, telemetryTargetGuid)) continue;
                    string rowGuid;
                    if (events)
                    {
                        TelemetryEvent ev = ParseTelemetryEventLine(line, out rowGuid);
                        if (ev != null) AddTelemetryEvent(telemetryEventsByGuid, rowGuid, ev);
                    }
                    else
                    {
                        TelemetrySample ts = ParseTelemetrySampleLine(line, out rowGuid);
                        if (ts != null) AddTelemetrySample(telemetryByGuid, rowGuid, ts);
                    }
                }
                if (start < text.Length) tail.Pending = text.Substring(start);
                return true;
            }
            catch (Exception) { return true; }
        }

        void EnsureTelemetryLoaded()
        {
            if (string.IsNullOrEmpty(telemetryDir) || !Directory.Exists(telemetryDir))
            {
                if (telemetryResolved || telemetryByGuid.Count > 0) ResetTelemetryLink();
                telemetryResolved = true;
                return;
            }
            string targetGuid = "";
            AeroSample cur = CurSample();
            if (cur != null) targetGuid = NormGuid(cur.Guid);
            if (targetGuid.Length == 0 && samples.Count > 0) targetGuid = NormGuid(samples[samples.Count - 1].Guid);
            if (targetGuid.Length == 0) return;
            if (telemetryResolved && targetGuid.Length > 0
                && !string.Equals(telemetryTargetGuid, targetGuid, StringComparison.OrdinalIgnoreCase))
            {
                ResetTelemetryLink();
            }

            var sampleCandidates = new List<string>();
            var eventCandidates = new List<string>();
            try
            {
                FileInfo[] infos = new DirectoryInfo(telemetryDir).GetFiles("*-samples.csv");
                DateTime anchor = DateTime.MinValue;
                try { if (!string.IsNullOrEmpty(sourcePath) && File.Exists(sourcePath)) anchor = File.GetLastWriteTimeUtc(sourcePath); }
                catch (Exception) { }
                Array.Sort(infos, delegate(FileInfo a, FileInfo b)
                {
                    if (anchor != DateTime.MinValue)
                    {
                        double da = Math.Abs((a.LastWriteTimeUtc - anchor).TotalSeconds);
                        double db = Math.Abs((b.LastWriteTimeUtc - anchor).TotalSeconds);
                        if (Math.Abs(da - db) > 1.0e-6) return da.CompareTo(db);
                    }
                    int c = b.LastWriteTimeUtc.CompareTo(a.LastWriteTimeUtc);
                    return c != 0 ? c : string.CompareOrdinal(b.Name, a.Name);
                });
                for (int i = 0; i < infos.Length; i++) sampleCandidates.Add(infos[i].FullName);
                FileInfo[] evInfos = new DirectoryInfo(telemetryDir).GetFiles("*-events.csv");
                Array.Sort(evInfos, delegate(FileInfo a, FileInfo b)
                {
                    int c = b.LastWriteTimeUtc.CompareTo(a.LastWriteTimeUtc);
                    return c != 0 ? c : string.CompareOrdinal(b.Name, a.Name);
                });
                int takeE = Math.Min(evInfos.Length, 16);
                for (int i = 0; i < takeE; i++) eventCandidates.Add(evInfos[i].FullName);
            }
            catch (Exception) { return; }

            bool newFile = false;
            foreach (string sf in sampleCandidates)
            {
                if (!telemetryKnownFiles.Contains(sf)) { telemetryKnownFiles.Add(sf); newFile = true; }
            }
            bool needResolve = !telemetryResolved || (newFile && tail);
            if (!needResolve && tail && telemetrySampleTails.Count == 0)
            {
                try
                {
                    long len = sampleCandidates.Count > 0 ? new FileInfo(sampleCandidates[0]).Length : -1;
                    if (len != telemetryRetryLength) needResolve = true;
                }
                catch (Exception) { needResolve = true; }
            }
            if (!needResolve)
            {
                bool truncated = false;
                foreach (TelemetryFileTail t in telemetrySampleTails)
                {
                    try { if (File.Exists(t.Path) && new FileInfo(t.Path).Length < t.Offset) truncated = true; }
                    catch (Exception) { }
                }
                foreach (TelemetryFileTail t in telemetryEventTails)
                {
                    try { if (File.Exists(t.Path) && new FileInfo(t.Path).Length < t.Offset) truncated = true; }
                    catch (Exception) { }
                }
                if (truncated) needResolve = true;
            }
            if (needResolve)
            {
                ResolveTelemetry(sampleCandidates, eventCandidates, targetGuid);
                return;
            }
            bool retry = false;
            foreach (TelemetryFileTail t in telemetrySampleTails) { if (!AppendTelemetryTail(t, false)) retry = true; }
            foreach (TelemetryFileTail t in telemetryEventTails) { if (!AppendTelemetryTail(t, true)) retry = true; }
            if (retry) ResolveTelemetry(sampleCandidates, eventCandidates, targetGuid);
        }

        TelemetrySample TelemetryFor(AeroSample s)
        {
            if (s == null) return null;
            string guid = NormGuid(s.Guid);
            if (guid.Length == 0) return null;
            List<TelemetrySample> list;
            if (!telemetryByGuid.TryGetValue(guid, out list) || list.Count == 0) return null;
            int lo = 0, hi = list.Count - 1, found = -1;
            while (lo <= hi)
            {
                int mid = (lo + hi) / 2;
                double t = list[mid].Time;
                if (t < s.Time) lo = mid + 1;
                else if (t > s.Time) hi = mid - 1;
                else { found = mid; break; }
            }
            int best = -1;
            double bestD = double.MaxValue;
            if (found >= 0) { best = found; bestD = Math.Abs(list[found].Time - s.Time); }
            else
            {
                if (lo < list.Count) { double d = Math.Abs(list[lo].Time - s.Time); if (d < bestD) { bestD = d; best = lo; } }
                if (lo - 1 >= 0) { double d = Math.Abs(list[lo - 1].Time - s.Time); if (d < bestD) { bestD = d; best = lo - 1; } }
            }
            if (best < 0 || bestD > 0.3000001) return null;
            return list[best];
        }

        List<TelemetryEvent> TelemetryEventsFor(AeroSample s)
        {
            var empty = new List<TelemetryEvent>();
            if (s == null) return empty;
            string guid = NormGuid(s.Guid);
            List<TelemetryEvent> list;
            if (guid.Length == 0 || !telemetryEventsByGuid.TryGetValue(guid, out list)) return empty;
            return list;
        }

        List<TelemetrySample> TelemetrySamplesFor(AeroSample s)
        {
            var empty = new List<TelemetrySample>();
            if (s == null) return empty;
            string guid = NormGuid(s.Guid);
            List<TelemetrySample> list;
            if (guid.Length == 0 || !telemetryByGuid.TryGetValue(guid, out list)) return empty;
            return list;
        }

        List<TelemetryEvent> RecentTelemetryEvents(AeroSample s, int max)
        {
            var result = new List<TelemetryEvent>();
            if (s == null || max <= 0) return result;
            List<TelemetryEvent> list = TelemetryEventsFor(s);
            if (list.Count == 0) return result;
            // Events at or before the cursor, newest last; if none precede, show the next ones.
            int idx = 0;
            while (idx < list.Count && list[idx].Time <= s.Time + 0.05) idx++;
            int from = Math.Max(0, idx - max);
            for (int i = from; i < idx; i++) result.Add(list[i]);
            if (result.Count == 0)
            {
                for (int i = idx; i < list.Count && result.Count < max; i++) result.Add(list[i]);
            }
            return result;
        }

        static string SasModeName(int mode)
        {
            switch (mode)
            {
                case 1: return "STABILITY";
                case 2: return "PROGRADE";
                case 3: return "RETROGRADE";
                case 4: return "RADIAL OUT";
                case 5: return "RADIAL IN";
                case 6: return "NORMAL";
                case 7: return "ANTI-NORMAL";
                case 8: return "NODE";
                case 9: return "ANTI-NODE";
                case 10: return "TARGET";
                case 11: return "ANTI-TARGET";
                default: return "OFF";
            }
        }

        static string GuidanceKindName(int kind)
        {
            switch (kind)
            {
                case 1: return "ASCENT";
                case 2: return "LANDING";
                case 3: return "RENDEZVOUS";
                case 4: return "AUTO TRANSFER";
                case 5: return "SCRIPT";
                case 6: return "NODE BURN";
                default: return "NONE";
            }
        }

        static string GuidancePhaseName(int kind, int phase)
        {
            switch (kind)
            {
                case 1:
                    {
                        string[] names = { "Vertical", "GravityTurn", "Coast", "Circularize" };
                        return names[Math.Max(0, Math.Min(3, phase))];
                    }
                case 2:
                    {
                        string[] names = { "Coast", "Approach", "Landed", "Cancelled", "Failed" };
                        return names[Math.Max(0, Math.Min(4, phase))];
                    }
                case 3:
                    {
                        string[] names = { "Departure", "Coast", "MatchVelocity", "Approach", "Closing", "Complete", "Failed", "Cancelled" };
                        return names[Math.Max(0, Math.Min(7, phase))];
                    }
                case 4:
                    switch (phase)
                    {
                        case 0: return "idle";
                        case 1: return "departure";
                        case 2: return "coast/capture";
                        case 3: return "capture burn";
                        case 4: return "next leg";
                        default: return "phase";
                    }
                case 5: return "step " + (phase + 1).ToString(Inv);
                case 6: return phase == 0 ? "aligning" : (phase == 1 ? "waiting" : "burning");
                default: return "manual";
            }
        }

        void ResetStats()
        {
            maxMachIdx = maxQIdx = maxLoadIdx = maxAltIdx = -1;
            maxHeatIdx = maxCritIdx = maxShieldIdx = maxJointIdx = -1;
            maxMachVal = maxQVal = maxLoadVal = maxAltVal = 0.0;
            maxHeatFluxVal = maxCriticalKVal = maxHottestShieldVal = maxJointUtilVal = 0.0;
            limitedCount = 0;
            alarmSampleIdx.Clear();
            criticalAlarmSampleIdx.Clear();
        }

        void UpdateStats(AeroSample s, int idx)
        {
            if (maxMachIdx < 0 || s.Mach > maxMachVal) { maxMachVal = s.Mach; maxMachIdx = idx; }
            if (maxQIdx < 0 || s.QPa > maxQVal) { maxQVal = s.QPa; maxQIdx = idx; }
            if (maxLoadIdx < 0 || s.LoadN > maxLoadVal) { maxLoadVal = s.LoadN; maxLoadIdx = idx; }
            if (maxAltIdx < 0 || s.AltM > maxAltVal) { maxAltVal = s.AltM; maxAltIdx = idx; }
            if (s.Limited) limitedCount++;
            if (s.HasThermal)
            {
                double heat = Math.Max(s.PeakFluxWm2, s.HeatFluxWm2);
                if (maxHeatIdx < 0 || heat > maxHeatFluxVal) { maxHeatFluxVal = heat; maxHeatIdx = idx; }
                double crit = Math.Max(s.CriticalK, s.HeatTempK);
                if (maxCritIdx < 0 || crit > maxCriticalKVal) { maxCriticalKVal = crit; maxCritIdx = idx; }
                if (maxShieldIdx < 0 || s.HottestShieldK > maxHottestShieldVal) { maxHottestShieldVal = s.HottestShieldK; maxShieldIdx = idx; }
            }
            if (s.HasStructure)
            {
                if (maxJointIdx < 0 || s.JointUtilization > maxJointUtilVal) { maxJointUtilVal = s.JointUtilization; maxJointIdx = idx; }
            }
            int alarmSev = WorstAlarmSeverity(s);
            if (alarmSev > 0)
            {
                alarmSampleIdx.Add(idx);
                if (alarmSev >= 2) criticalAlarmSampleIdx.Add(idx);
            }
        }

        static double CriticalRatio(AeroSample s)
        {
            return s != null && s.HasThermal && s.CriticalLimitK > 0.0 ? s.CriticalK / s.CriticalLimitK : 0.0;
        }

        static List<AlarmItem> BuildAlarms(AeroSample s)
        {
            var list = new List<AlarmItem>();
            if (s == null) return list;
            if (s.HasThermal)
            {
                double ratio = CriticalRatio(s);
                if (s.ChuteTooHot)
                {
                    list.Add(new AlarmItem { Severity = 2, Text = "CHUTE HOT" });
                }
                if (ratio >= 1.0)
                {
                    list.Add(new AlarmItem { Severity = 2, Text = "OVERHEAT " + (string.IsNullOrEmpty(s.CriticalPartId) ? "PART" : s.CriticalPartId) + " " + (ratio * 100.0).ToString("0", Inv) + "%" });
                }
                else if (ratio >= 0.8)
                {
                    list.Add(new AlarmItem { Severity = 1, Text = "HEAT " + (ratio * 100.0).ToString("0", Inv) + "%" });
                }
            }
            if (s.HasStructure)
            {
                if (s.JointUtilization >= 1.0)
                {
                    list.Add(new AlarmItem { Severity = 2, Text = "JOINT OVERLOAD " + (s.JointUtilization * 100.0).ToString("0", Inv) + "%" });
                }
                else if (s.JointUtilization >= 0.75)
                {
                    list.Add(new AlarmItem { Severity = 1, Text = "STRESS " + (s.JointUtilization * 100.0).ToString("0", Inv) + "%" });
                }
                if (s.DamagedJointCount > 0)
                {
                    list.Add(new AlarmItem { Severity = s.DamagedJointCount >= 1 && s.JointUtilization >= 1.0 ? 2 : 1, Text = "JOINT DAMAGE x" + s.DamagedJointCount.ToString(Inv) });
                }
            }
            return list;
        }

        static int WorstAlarmSeverity(AeroSample s)
        {
            int worst = 0;
            foreach (AlarmItem a in BuildAlarms(s)) worst = Math.Max(worst, a.Severity);
            return worst;
        }

        static string AlarmSummary(AeroSample s)
        {
            List<AlarmItem> alarms = BuildAlarms(s);
            if (alarms.Count == 0) return "";
            var sb = new StringBuilder();
            for (int i = 0; i < alarms.Count; i++)
            {
                if (i > 0) sb.Append(" / ");
                sb.Append(alarms[i].Text);
            }
            return sb.ToString();
        }

        static double PartForceMag(AeroSample s, int idx)
        {
            if (s == null || idx < 0 || idx >= s.PartForcesN.Length) return 0.0;
            return s.PartForcesN[idx].Length();
        }

        static double MaxPartForceMag(AeroSample s)
        {
            double m = 0.0;
            if (s != null) foreach (V3 f in s.PartForcesN) m = Math.Max(m, f.Length());
            return m;
        }

        // ---- derived aerodynamic metrics (display + snapshot JSON) ----
        const double G0 = 9.80665;

        static double LiftDragRatio(AeroSample s)
        {
            return s == null || Math.Abs(s.DragN) < 1e-6 ? 0.0 : s.LiftN / s.DragN;
        }

        static double DragAreaCdA(AeroSample s)
        {
            return s == null ? 0.0 : s.Cd * s.RefArea;
        }

        static double BallisticCoeffKgM2(AeroSample s)
        {
            double cda = DragAreaCdA(s);
            return s != null && cda > 1e-9 ? s.MassKg / cda : 0.0;
        }

        static double LoadG(AeroSample s)
        {
            return s == null || s.MassKg <= 1e-6 ? 0.0 : s.LoadN / (s.MassKg * G0);
        }

        static double DecelG(AeroSample s)
        {
            return s == null || s.MassKg <= 1e-6 ? 0.0 : s.DragN / (s.MassKg * G0);
        }

        static double ThrustWeight(AeroSample s)
        {
            return s == null || s.MassKg <= 1e-6 ? 0.0 : s.ThrustN / (s.MassKg * G0);
        }

        static bool HasValidCp(AeroSample s)
        {
            return s != null && (s.DragN + s.LiftN) > 0.5 && (Math.Abs(s.CpX) + Math.Abs(s.CpY) + Math.Abs(s.CpZ)) > 1.0e-9;
        }

        static double RefDiameterFor(AeroSample s, GeometryBlock geo)
        {
            if (s != null && s.RefDiameter > 0.05) return s.RefDiameter;
            if (geo != null && geo.MaxR > 0.01) return geo.MaxR * 2.0;
            return 1.0;
        }

        // Longitudinal interval between CP and COM along body Z: (COM.z - CP.z).
        // Positive means the CP sits behind the COM (tail-ward, the stable VAB convention).
        bool CpComMetrics(AeroSample s, out double deltaZM, out double radialM, out double deltaZD)
        {
            deltaZM = radialM = deltaZD = 0.0;
            if (!HasValidCp(s) || currentGeometry == null) return false;
            GeometryBlock geo = currentGeometry;
            deltaZM = geo.ComZ - s.CpZ;
            double dx = s.CpX - geo.ComX, dy = s.CpY - geo.ComY;
            radialM = Math.Sqrt(dx * dx + dy * dy);
            deltaZD = deltaZM / Math.Max(RefDiameterFor(s, geo), 1.0e-6);
            return true;
        }

        static V3 PartArmM(AeroSample s, int idx, GeometryBlock geo)
        {
            if (s == null || idx < 0 || idx >= s.PartPointsM.Length) return new V3(0, 0, 0);
            V3 point = s.PartPointsM[idx];
            double cx = geo != null ? geo.ComX : 0.0;
            double cy = geo != null ? geo.ComY : 0.0;
            double cz = geo != null ? geo.ComZ : 0.0;
            return new V3(point.X - cx, point.Y - cy, point.Z - cz);
        }

        static V3 PartMomentNm(AeroSample s, int idx, GeometryBlock geo)
        {
            if (s == null || idx < 0 || idx >= s.PartForcesN.Length) return new V3(0, 0, 0);
            return PartArmM(s, idx, geo).Cross(s.PartForcesN[idx]);
        }

        int WorstAlarmIndex()
        {
            int best = -1, bestSev = 0;
            double bestScore = -1.0;
            foreach (int i in alarmSampleIdx)
            {
                if (i < 0 || i >= samples.Count) continue;
                AeroSample s = samples[i];
                int sev = WorstAlarmSeverity(s);
                if (sev <= 0) continue;
                double score = CriticalRatio(s) + s.JointUtilization + (s.ChuteTooHot ? 4.0 : 0.0) + (s.DamagedJointCount > 0 ? 4.0 : 0.0);
                if (sev > bestSev || (sev == bestSev && score > bestScore)) { bestSev = sev; bestScore = score; best = i; }
            }
            return best;
        }

        double FirstAlarmTime()
        {
            return alarmSampleIdx.Count > 0 ? RelAt(alarmSampleIdx[0]) : 0.0;
        }

        double LastAlarmTime()
        {
            return alarmSampleIdx.Count > 0 ? RelAt(alarmSampleIdx[alarmSampleIdx.Count - 1]) : 0.0;
        }

        void JumpAdjacentAlarm(int dir)
        {
            if (alarmSampleIdx.Count == 0) return;
            int target = -1;
            if (dir > 0)
            {
                foreach (int idx in alarmSampleIdx) { if (idx > cursorIdx) { target = idx; break; } }
            }
            else
            {
                for (int i = alarmSampleIdx.Count - 1; i >= 0; i--)
                {
                    if (alarmSampleIdx[i] < cursorIdx) { target = alarmSampleIdx[i]; break; }
                }
            }
            if (target >= 0) JumpToSample(target);
        }

        void JumpToSample(int idx)
        {
            if (idx < 0 || idx >= samples.Count) return;
            paused = true;
            cursorIdx = idx;
            Invalidate();
        }

        int PartStateIndex(AeroSample s, GeometryBlock geo, int pi, GeoPart p)
        {
            if (s == null || !s.HasParts) return -1;
            if (p.IsComponent)
            {
                for (int i = 0; i < s.PartIds.Length; i++)
                {
                    if (string.Equals(s.PartIds[i], p.Parent, StringComparison.Ordinal)) return i;
                }
                return -1;
            }
            if (s.PartIds.Length == geo.Parts.Count && pi < s.PartIds.Length
                && string.Equals(s.PartIds[pi], p.Name, StringComparison.Ordinal)) return pi;
            for (int i = 0; i < s.PartIds.Length; i++)
            {
                if (string.Equals(s.PartIds[i], p.Name, StringComparison.Ordinal)) return i;
            }
            if (pi < s.PartIds.Length || (s.PartTempsK.Length == geo.Parts.Count)) return pi;
            return -1;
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
            // A freshly written file can briefly carry an mtime slightly ahead
            // of UtcNow while the writer closes its handle; do not flash IDLE.
            return age >= -5.0 && age < 5.0 ? "LIVE" : "IDLE";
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

        void StepCursorSeconds(double delta)
        {
            if (samples.Count == 0) return;
            paused = true;
            double target = RelAt(cursorIdx) + delta;
            int best = cursorIdx;
            double bestD = double.MaxValue;
            for (int i = 0; i < samples.Count; i++)
            {
                double d = Math.Abs(RelAt(i) - target);
                if (d < bestD) { bestD = d; best = i; }
            }
            cursorIdx = best;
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
            if (UpdateHover(e.Location)) Invalidate();
            Cursor desired = hoverChart >= 0 ? Cursors.Cross
                : ((hoverKey != "" || hoverPolar >= 0 || hoverPartName != "") ? Cursors.Hand : Cursors.Default);
            if (Cursor != desired) Cursor = desired;
        }

        protected override void OnMouseLeave(EventArgs e)
        {
            base.OnMouseLeave(e);
            if (hoverKey != "" || hoverPolar != -1 || hoverPartName != "" || hoverChart != -1 || hoverChartIdx != -1)
            {
                hoverKey = "";
                hoverPolar = -1;
                hoverPartName = "";
                hoverChart = -1;
                hoverChartIdx = -1;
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
            HandleLeftClick(e.Location, e.Clicks);
        }

        void HandleLeftClick(Point location, int clicks)
        {
            if (clicks >= 2)
            {
                if (timelineRect.Contains(location)) { FollowLatest(); return; }
                if (ViewHit("flow3d", location)) { ResetOrbit(); Invalidate(); return; }
            }
            if (ViewHit("view0", location)) { viewMode = 0; Invalidate(); return; }
            if (ViewHit("view1", location)) { viewMode = 1; Invalidate(); return; }
            if (ViewHit("view2", location)) { viewMode = 2; Invalidate(); return; }
            if (ViewHit("view3", location)) { viewMode = 3; Invalidate(); return; }
            if (ViewHit("cfdprev", location)) { CycleCfd(-1); return; }
            if (ViewHit("cfdnext", location)) { CycleCfd(1); return; }
            if (viewMode == 3)
            {
                for (int i = 0; i < cfdSets.Count; i++)
                {
                    if (ViewHit("cfdcase" + i, location))
                    {
                        cfdIndex = i;
                        cfdPinned = true;
                        Invalidate();
                        return;
                    }
                }
            }
            if (ViewHit("color0", location)) { colorMode = 0; Invalidate(); return; }
            if (ViewHit("color1", location)) { colorMode = 1; Invalidate(); return; }
            if (ViewHit("color2", location)) { colorMode = 2; Invalidate(); return; }
            if (ViewHit("psort0", location)) { partSort = 0; partScroll = 0; Invalidate(); return; }
            if (ViewHit("psort1", location)) { partSort = 1; partScroll = 0; Invalidate(); return; }
            if (ViewHit("psort2", location)) { partSort = 2; partScroll = 0; Invalidate(); return; }
            if (ViewHit("psort3", location)) { partSort = 3; partScroll = 0; Invalidate(); return; }
            if (ViewHit("orbit_auto", location)) { autoOrbit = !autoOrbit; Invalidate(); return; }
            if (ViewHit("orbit_reset", location)) { ResetOrbit(); Invalidate(); return; }
            if (ViewHit("alarm_jump", location)) { JumpToSample(WorstAlarmIndex()); return; }
            if (ViewHit("jump_mach", location)) { JumpToSample(maxMachIdx); return; }
            if (ViewHit("jump_q", location)) { JumpToSample(maxQIdx); return; }
            if (ViewHit("jump_load", location)) { JumpToSample(maxLoadIdx); return; }
            if (ViewHit("jump_heat", location)) { JumpToSample(maxHeatIdx); return; }
            if (ViewHit("jump_crit", location)) { JumpToSample(maxCritIdx); return; }
            if (ViewHit("jump_joint", location)) { JumpToSample(maxJointIdx); return; }
            if (ViewHit("part_card", location))
            {
                // Clicking a transient hover card pins its part; a pinned card swallows clicks.
                if (string.IsNullOrEmpty(selectedPartName) && !string.IsNullOrEmpty(hoverPartName))
                {
                    selectedPartName = hoverPartName;
                    hoverPartName = "";
                    Invalidate();
                }
                return;
            }
            if (viewMode == 0)
            {
                int chart = ChartAt(location);
                if (chart >= 0)
                {
                    int idx = ChartSampleAt(chart, location);
                    if (idx >= 0)
                    {
                        hoverChart = -1;
                        hoverChartIdx = -1;
                        JumpToSample(idx);
                    }
                    return;
                }
            }
            if (viewMode == 2)
            {
                int row = PartRowAt(location);
                if (row >= 0)
                {
                    string nm = PartRowHits[row].Name;
                    selectedPartName = (selectedPartName == nm) ? "" : nm;
                    hoverPartName = "";
                    Invalidate();
                    return;
                }
            }
            if (viewMode == 1 && !flow2dRect.IsEmpty && flow2dRect.Contains(location))
            {
                string hitPart = PartAtPoint(location);
                selectedPartName = hitPart ?? "";
                hoverPartName = "";
                Invalidate();
                return;
            }
            if (ViewHit("flow3d", location))
            {
                string hitPart = PartAtPoint(location);
                if (!string.IsNullOrEmpty(hitPart))
                {
                    selectedPartName = hitPart;
                    hoverPartName = "";
                    Invalidate();
                }
                dragging3d = true;
                lastMouseX = location.X;
                lastMouseY = location.Y;
                Cursor = Cursors.SizeAll;
                return;
            }
            int ph = PolarTabAt(location);
            if (ph >= 0) { polarMode = ph; Invalidate(); return; }
            if (timelineRect.Contains(location) && samples.Count > 0)
            {
                draggingTimeline = true;
                paused = !followLatest ? paused : true;
                ScrubTo(location.X);
                return;
            }
            string key = HitAt(location);
            if (key == "pause") TogglePause();
            else if (key == "latest") FollowLatest();
            else if (key == "open") { if (!probeClicking) OpenDialog(); }
            else if (key == "top") { TopMost = !TopMost; Invalidate(); }
            else if (key == "session") { if (!probeClicking) ShowSessionMenu(); }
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
            if (viewMode == 2)
            {
                partScroll = Math.Max(0, partScroll + (e.Delta > 0 ? -1 : 1));
                Invalidate();
                return;
            }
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
            else if (e.KeyCode == Keys.Tab)
            {
                viewMode = viewMode == 1 ? 0 : viewMode == 0 ? 2 : viewMode == 2 ? 3 : 1;
                Invalidate();
                e.Handled = true;
            }
            else if (e.KeyCode == Keys.D1) { viewMode = 0; Invalidate(); e.Handled = true; }
            else if (e.KeyCode == Keys.D2) { viewMode = 1; Invalidate(); e.Handled = true; }
            else if (e.KeyCode == Keys.D3) { viewMode = 2; Invalidate(); e.Handled = true; }
            else if (e.KeyCode == Keys.D4) { viewMode = 3; Invalidate(); e.Handled = true; }
            else if (e.KeyCode == Keys.C && viewMode == 3) { CycleCfd(1); e.Handled = true; }
            else if (e.KeyCode == Keys.Escape)
            {
                if (selectedPartName != "" || hoverPartName != "") { selectedPartName = ""; hoverPartName = ""; Invalidate(); }
                e.Handled = true;
            }
            else if (e.KeyCode == Keys.R && viewMode == 1) { ResetOrbit(); Invalidate(); e.Handled = true; }
            else if (e.KeyCode == Keys.C && viewMode == 1) { colorMode = (colorMode + 1) % 3; Invalidate(); e.Handled = true; }
            else if (e.KeyCode == Keys.Home) { JumpToSample(0); e.Handled = true; }
            else if (e.KeyCode == Keys.OemOpenBrackets) { JumpAdjacentAlarm(-1); e.Handled = true; }
            else if (e.KeyCode == Keys.OemCloseBrackets) { JumpAdjacentAlarm(1); e.Handled = true; }
            else if (e.KeyCode == Keys.Left || e.KeyCode == Keys.Right)
            {
                bool shift = (e.Modifiers & Keys.Shift) == Keys.Shift;
                if (shift) StepCursorSeconds(e.KeyCode == Keys.Left ? -1.0 : 1.0);
                else StepCursor(e.KeyCode == Keys.Left ? -1 : 1);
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

        int ChartAt(Point p)
        {
            if (viewMode != 0) return -1;
            for (int i = 0; i < chartPlots.Length; i++)
            {
                if (!chartPlots[i].IsEmpty && chartPlots[i].Contains(p)) return i;
            }
            return -1;
        }

        bool ChartMapSample(int chart, int idx, out double xv, out double yv)
        {
            xv = yv = 0.0;
            if (idx < 0 || idx >= samples.Count) return false;
            AeroSample s = samples[idx];
            if (chart == 0) { xv = XRel(s); yv = YMach(s); return true; }
            if (chart == 1) { xv = XRel(s); yv = YQKpa(s); return true; }
            if (chart == 2) { xv = XRel(s); yv = YAoa(s); return true; }
            if (chart == 3)
            {
                if (polarMode == 0) { xv = XMach(s); yv = YCd(s); }
                else if (polarMode == 1) { xv = YAoa(s); yv = YCl(s); }
                else { xv = YAoa(s); yv = YCm(s); }
                return true;
            }
            return false;
        }

        int ChartSampleAt(int chart, Point p)
        {
            if (viewMode != 0 || samples.Count == 0 || chart < 0 || chart >= chartPlots.Length) return -1;
            Rectangle plot = chartPlots[chart];
            if (plot.IsEmpty) return -1;
            int first, end;
            WindowIndices(out first, out end);
            if (end < first) return -1;
            int best = -1;
            double bestD = double.MaxValue;
            if (chart == 3)
            {
                for (int i = first; i <= end; i++)
                {
                    double xv, yv;
                    if (!ChartMapSample(3, i, out xv, out yv)) continue;
                    PointF sp = MapPoint(plot, chartMapX0[3], chartMapX1[3], chartMapY0[3], chartMapY1[3], xv, yv);
                    double dx = sp.X - p.X, dy = sp.Y - p.Y, d = dx * dx + dy * dy;
                    if (d < bestD) { bestD = d; best = i; }
                }
            }
            else
            {
                double x0 = chartMapX0[chart], x1 = chartMapX1[chart];
                double u = (p.X - plot.Left) / (double)Math.Max(1, plot.Width);
                u = Math.Max(0.0, Math.Min(1.0, u));
                double target = x0 + u * (x1 - x0);
                for (int i = first; i <= end; i++)
                {
                    double d = Math.Abs(RelAt(i) - target);
                    if (d < bestD) { bestD = d; best = i; }
                }
            }
            return best;
        }

        bool UpdateHover(Point p)
        {
            string key = HitAt(p);
            int ph = PolarTabAt(p);
            string partHover = PartAtPoint(p);
            if (partHover == null) partHover = "";
            int chart = ChartAt(p);
            int chartIdx = -1;
            if (chart >= 0)
            {
                chartIdx = ChartSampleAt(chart, p);
                if (chartIdx < 0) chart = -1;
            }
            if (key != hoverKey || ph != hoverPolar || partHover != hoverPartName || chart != hoverChart || chartIdx != hoverChartIdx)
            {
                hoverKey = key ?? "";
                hoverPolar = ph;
                hoverPartName = partHover;
                hoverChart = chart;
                hoverChartIdx = chartIdx;
                return true;
            }
            return false;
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

        static void AppendNumArray(StringBuilder sb, double[] values)
        {
            sb.Append("[");
            for (int i = 0; i < values.Length; i++)
            {
                if (i > 0) sb.Append(", ");
                sb.Append(J(values[i]));
            }
            sb.Append("]");
        }

        static void AppendStrArray(StringBuilder sb, string[] values)
        {
            sb.Append("[");
            for (int i = 0; i < values.Length; i++)
            {
                if (i > 0) sb.Append(", ");
                sb.Append("\"").Append(Esc(values[i])).Append("\"");
            }
            sb.Append("]");
        }

        static void AppendVecArray(StringBuilder sb, V3[] values)
        {
            sb.Append("[");
            for (int i = 0; i < values.Length; i++)
            {
                if (i > 0) sb.Append(", ");
                sb.Append("[").Append(J(values[i].X)).Append(", ").Append(J(values[i].Y)).Append(", ").Append(J(values[i].Z)).Append("]");
            }
            sb.Append("]");
        }

        static double ArrAt(double[] a, int i)
        {
            return a != null && i >= 0 && i < a.Length ? a[i] : 0.0;
        }

        static void AppendTelemetrySampleJson(StringBuilder sb, TelemetrySample t)
        {
            if (t == null) { sb.Append("null"); return; }
            sb.Append("{");
            sb.Append("\"utc\": \"").Append(Esc(t.Utc)).Append("\"");
            sb.Append(", \"universe_sec\": ").Append(J(t.Time));
            sb.Append(", \"vessel\": \"").Append(Esc(t.Vessel)).Append("\"");
            sb.Append(", \"soi\": \"").Append(Esc(t.Body)).Append("\"");
            sb.Append(", \"altitude_m\": ").Append(J(t.AltM));
            sb.Append(", \"speed_mps\": ").Append(J(t.SpeedMps));
            sb.Append(", \"vertical_mps\": ").Append(J(t.VerticalMps));
            sb.Append(", \"apo_m\": ").Append(J(t.ApoM));
            sb.Append(", \"peri_m\": ").Append(J(t.PeriM));
            sb.Append(", \"ecc\": ").Append(J(t.Ecc));
            sb.Append(", \"inc_deg\": ").Append(J(t.IncDeg));
            sb.Append(", \"bound\": ").Append(t.Bound ? "1" : "0");
            sb.Append(", \"mass_kg\": ").Append(J(t.MassKg));
            sb.Append(", \"fuel_kg\": ").Append(J(t.FuelKg));
            sb.Append(", \"stage\": ").Append(t.Stage);
            sb.Append(", \"throttle\": ").Append(J(t.Throttle));
            sb.Append(", \"thrust_n\": ").Append(J(t.ThrustN));
            sb.Append(", \"accel_mps2\": ").Append(J(t.AccelMps2));
            sb.Append(", \"q_pa\": ").Append(J(t.QPa));
            sb.Append(", \"ec\": ").Append(J(t.EC));
            sb.Append(", \"ec_cap\": ").Append(J(t.ECCap));
            sb.Append(", \"heat_flux_wm2\": ").Append(J(t.HeatFluxWm2));
            sb.Append(", \"heat_k\": ").Append(J(t.HeatK));
            sb.Append(", \"guidance_kind\": ").Append(t.GuidanceKind);
            sb.Append(", \"guidance_phase\": ").Append(t.GuidancePhase);
            sb.Append(", \"guidance_kind_name\": \"").Append(Esc(GuidanceKindName(t.GuidanceKind))).Append("\"");
            sb.Append(", \"guidance_phase_name\": \"").Append(Esc(GuidancePhaseName(t.GuidanceKind, t.GuidancePhase))).Append("\"");
            sb.Append(", \"node_dv_mps\": ").Append(J(t.NodeDvMps));
            sb.Append(", \"sas_mode\": ").Append(t.SasMode);
            sb.Append(", \"sas_name\": \"").Append(Esc(SasModeName(t.SasMode))).Append("\"");
            sb.Append(", \"flags\": ").Append(t.Flags);
            sb.Append(", \"state_version\": ").Append(t.StateVersion.ToString(Inv));
            sb.Append("}");
        }

        void AppendHoverProbeJson(StringBuilder sb)
        {
            if (!hasHoverProbe) { sb.Append("null"); return; }
            sb.Append("{\"x\": ").Append(hoverProbe.X).Append(", \"y\": ").Append(hoverProbe.Y).Append(", \"target\": ");
            if (hoverChart >= 0 && hoverChartIdx >= 0 && hoverChartIdx < samples.Count)
            {
                string[] names = { "mach", "q", "angles", "polar" };
                sb.Append("\"chart\", \"chart\": \"").Append(names[hoverChart]).Append("\", \"chart_index\": ").Append(hoverChart)
                    .Append(", \"sample_index\": ").Append(hoverChartIdx).Append(", \"time_s\": ").Append(J(RelAt(hoverChartIdx)));
            }
            else if (!string.IsNullOrEmpty(hoverPartName))
            {
                sb.Append("\"part\", \"part_id\": \"").Append(Esc(hoverPartName)).Append("\"");
            }
            else if (hoverPolar >= 0)
            {
                sb.Append("\"polar_tab\", \"tab_index\": ").Append(hoverPolar);
            }
            else if (!string.IsNullOrEmpty(hoverKey))
            {
                sb.Append("\"hit\", \"key\": \"").Append(Esc(hoverKey)).Append("\"");
            }
            else
            {
                sb.Append("\"none\"");
            }
            sb.Append("}");
        }

        void WriteSnapshotJson(string path)
        {
            EnsureTelemetryLoaded();
            EnsureGeometry();
            AeroSample cur = CurSample();
            TelemetrySample link = TelemetryFor(cur);
            List<TelemetryEvent> allEvents = TelemetryEventsFor(cur);
            List<TelemetryEvent> recentEvents = RecentTelemetryEvents(cur, 8);
            List<AlarmItem> alarms = BuildAlarms(cur);
            var sb = new StringBuilder();
            sb.Append("{\n");
            sb.Append("  \"mode\": \"").Append(followLatest ? "live" : "history").Append("\",\n");
            sb.Append("  \"state\": \"").Append(StateKey()).Append("\",\n");
            sb.Append("  \"source\": \"").Append(Esc(sourcePath)).Append("\",\n");
            sb.Append("  \"rows\": ").Append(samples.Count).Append(",\n");
            sb.Append("  \"skipped\": ").Append(skipped).Append(",\n");
            using (Process proc = Process.GetCurrentProcess())
            {
                sb.Append("  \"memory\": {\"working_set_mb\": ")
                    .Append(J(proc.WorkingSet64 / (1024.0 * 1024.0)))
                    .Append(", \"managed_mb\": ")
                    .Append(J(GC.GetTotalMemory(false) / (1024.0 * 1024.0)))
                    .Append("},\n");
            }
            sb.Append("  \"cursor\": ").Append(cursorIdx).Append(",\n");
            sb.Append("  \"window_s\": ").Append(J(windowSec)).Append(",\n");
            string viewName = viewMode == 1 ? "flow" : (viewMode == 2 ? "parts" : (viewMode == 3 ? "cfd" : "telemetry"));
            sb.Append("  \"view\": \"").Append(viewName).Append("\",\n");
            sb.Append("  \"color_mode\": \"").Append(colorMode == 0 ? "temp" : (colorMode == 1 ? "load" : "component")).Append("\",\n");
            sb.Append("  \"cfd\": ");
            CfdDataset snapCfd = CurrentCfd();
            if (snapCfd == null)
            {
                sb.Append("null,\n");
            }
            else
            {
                sb.Append("{");
                sb.Append("\"dir\": \"").Append(Esc(cfdDir)).Append("\", ");
                sb.Append("\"loaded\": ").Append(cfdSets.Count).Append(", ");
                sb.Append("\"case\": \"").Append(Esc(snapCfd.Case)).Append("\", ");
                sb.Append("\"title\": \"").Append(Esc(snapCfd.Title)).Append("\", ");
                sb.Append("\"solver\": \"").Append(Esc(snapCfd.Solver)).Append("\", ");
                sb.Append("\"scheme\": \"").Append(Esc(snapCfd.Scheme)).Append("\", ");
                sb.Append("\"mach\": ").Append(J(snapCfd.Mach)).Append(", ");
                sb.Append("\"alpha_deg\": ").Append(J(snapCfd.AlphaDeg)).Append(", ");
                sb.Append("\"cd\": ").Append(J(snapCfd.FinalCd)).Append(", ");
                sb.Append("\"cl\": ").Append(J(snapCfd.FinalCl)).Append(", ");
                sb.Append("\"cp_min\": ").Append(J(snapCfd.CpMin)).Append(", ");
                sb.Append("\"cp_max\": ").Append(J(snapCfd.CpMax)).Append(", ");
                sb.Append("\"field_mach_min\": ").Append(J(snapCfd.MachMin)).Append(", ");
                sb.Append("\"field_mach_max\": ").Append(J(snapCfd.MachMax)).Append(", ");
                sb.Append("\"mesh_cells\": ").Append(snapCfd.MeshCells).Append(", ");
                sb.Append("\"iterations\": ").Append(snapCfd.Iterations).Append(", ");
                sb.Append("\"surface_points\": ").Append(snapCfd.Surface.Count).Append(", ");
                sb.Append("\"field_nx\": ").Append(snapCfd.Nx).Append(", ");
                sb.Append("\"field_ny\": ").Append(snapCfd.Ny).Append(", ");
                sb.Append("\"contours\": ").Append(snapCfd.Contours.Count).Append(", ");
                sb.Append("\"selected_index\": ").Append(cfdIndex).Append(", ");
                sb.Append("\"pinned\": ").Append(cfdPinned ? "true" : "false").Append(", ");
                sb.Append("\"source_file\": \"").Append(Esc(Path.GetFileName(snapCfd.SourceFile))).Append("\"");
                sb.Append("},\n");
            }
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
                sb.Append("\"length_m\": ").Append(J(currentGeometry.MaxZ - currentGeometry.MinZ)).Append(", ");
                sb.Append("\"is_aircraft\": ").Append(currentGeometry.IsAircraft ? "true" : "false");
                sb.Append(", ");
                sb.Append("\"com_m\": [").Append(J(currentGeometry.ComX)).Append(", ").Append(J(currentGeometry.ComY)).Append(", ").Append(J(currentGeometry.ComZ)).Append("]");
                sb.Append("},\n");
            }
            sb.Append("  \"duration_s\": ").Append(J(SessionDuration())).Append(",\n");
            sb.Append("  \"stats\": {");
            sb.Append("\"max_mach\": ").Append(J(maxMachVal));
            sb.Append(", \"max_mach_alt_m\": ").Append(maxMachIdx >= 0 ? J(samples[maxMachIdx].AltM) : "0");
            sb.Append(", \"max_mach_time_s\": ").Append(maxMachIdx >= 0 ? J(RelAt(maxMachIdx)) : "0");
            sb.Append(", \"max_q_pa\": ").Append(J(maxQVal));
            sb.Append(", \"max_q_alt_m\": ").Append(maxQIdx >= 0 ? J(samples[maxQIdx].AltM) : "0");
            sb.Append(", \"max_q_time_s\": ").Append(maxQIdx >= 0 ? J(RelAt(maxQIdx)) : "0");
            sb.Append(", \"max_load_n\": ").Append(J(maxLoadVal));
            sb.Append(", \"max_load_time_s\": ").Append(maxLoadIdx >= 0 ? J(RelAt(maxLoadIdx)) : "0");
            sb.Append(", \"max_alt_m\": ").Append(J(maxAltVal));
            sb.Append(", \"limited_rows\": ").Append(limitedCount);
            sb.Append(", \"max_heat_flux_wm2\": ").Append(J(maxHeatFluxVal));
            sb.Append(", \"max_heat_flux_time_s\": ").Append(maxHeatIdx >= 0 ? J(RelAt(maxHeatIdx)) : "0");
            sb.Append(", \"max_heat_flux_alt_m\": ").Append(maxHeatIdx >= 0 ? J(samples[maxHeatIdx].AltM) : "0");
            sb.Append(", \"max_critical_k\": ").Append(J(maxCriticalKVal));
            sb.Append(", \"max_critical_k_time_s\": ").Append(maxCritIdx >= 0 ? J(RelAt(maxCritIdx)) : "0");
            sb.Append(", \"max_hottest_shield_k\": ").Append(J(maxHottestShieldVal));
            sb.Append(", \"max_hottest_shield_k_time_s\": ").Append(maxShieldIdx >= 0 ? J(RelAt(maxShieldIdx)) : "0");
            sb.Append(", \"max_joint_utilization\": ").Append(J(maxJointUtilVal));
            sb.Append(", \"max_joint_utilization_time_s\": ").Append(maxJointIdx >= 0 ? J(RelAt(maxJointIdx)) : "0");
            sb.Append(", \"alarm_samples\": ").Append(alarmSampleIdx.Count);
            sb.Append(", \"critical_alarm_samples\": ").Append(criticalAlarmSampleIdx.Count);
            sb.Append(", \"first_alarm_time_s\": ").Append(J(FirstAlarmTime()));
            sb.Append(", \"last_alarm_time_s\": ").Append(J(LastAlarmTime()));
            sb.Append("},\n");

            // Derived aerodynamic metrics for the current cursor (display + automation).
            double dLd = LiftDragRatio(cur), dCda = DragAreaCdA(cur), dBeta = BallisticCoeffKgM2(cur);
            double dLoadG = LoadG(cur), dDecelG = DecelG(cur), dTw = ThrustWeight(cur);
            double cpDzM = 0.0, cpDrM = 0.0, cpDzD = 0.0;
            bool hasCpCom = CpComMetrics(cur, out cpDzM, out cpDrM, out cpDzD);
            sb.Append("  \"derived\": {");
            sb.Append("\"ld_ratio\": ").Append(J(dLd));
            sb.Append(", \"cda_m2\": ").Append(J(dCda));
            sb.Append(", \"ballistic_coeff_kg_m2\": ").Append(J(dBeta));
            sb.Append(", \"load_g\": ").Append(J(dLoadG));
            sb.Append(", \"decel_g\": ").Append(J(dDecelG));
            sb.Append(", \"tw_ratio\": ").Append(J(dTw));
            sb.Append(", \"has_cp_offset\": ").Append(hasCpCom ? "true" : "false");
            sb.Append(", \"cp_com_dz_m\": ").Append(J(hasCpCom ? cpDzM : 0.0));
            sb.Append(", \"cp_com_dr_m\": ").Append(J(hasCpCom ? cpDrM : 0.0));
            sb.Append(", \"cp_com_margin_d\": ").Append(J(hasCpCom ? cpDzD : 0.0));
            sb.Append(", \"cp_com_stable\": ").Append(hasCpCom && cpDzD >= 0.0 ? "true" : "false");
            sb.Append("},\n");
            sb.Append("  \"latest\": ");
            if (cur == null)
            {
                sb.Append("null,\n");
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
                sb.Append(", \"torque_x_nm\": ").Append(J(cur.TorqueX));
                sb.Append(", \"torque_y_nm\": ").Append(J(cur.TorqueY));
                sb.Append(", \"torque_z_nm\": ").Append(J(cur.TorqueZ));
                sb.Append(", \"cp_x_m\": ").Append(J(cur.CpX));
                sb.Append(", \"cp_y_m\": ").Append(J(cur.CpY));
                sb.Append(", \"cp_z_m\": ").Append(J(cur.CpZ));
                sb.Append(", \"cd\": ").Append(J(cur.Cd));
                sb.Append(", \"cl\": ").Append(J(cur.Cl));
                sb.Append(", \"cm\": ").Append(J(cur.Cm));
                sb.Append(", \"ref_area_m2\": ").Append(J(cur.RefArea));
                sb.Append(", \"ref_diameter_m\": ").Append(J(cur.RefDiameter));
                sb.Append(", \"limited\": ").Append(cur.Limited ? 1 : 0);
                if (cur.HasRawLoads)
                {
                    sb.Append(", \"raw_force_n\": ").Append(J(cur.RawForceN));
                    sb.Append(", \"raw_torque_nm\": ").Append(J(cur.RawTorqueNm));
                    sb.Append(", \"applied_scale\": ").Append(J(cur.AppliedScale));
                }
                sb.Append(", \"omega_x_rad_s\": ").Append(J(cur.OmegaX));
                sb.Append(", \"omega_y_rad_s\": ").Append(J(cur.OmegaY));
                sb.Append(", \"omega_z_rad_s\": ").Append(J(cur.OmegaZ));
                sb.Append(", \"drag_dir_x\": ").Append(J(cur.DragDirX));
                sb.Append(", \"drag_dir_y\": ").Append(J(cur.DragDirY));
                sb.Append(", \"drag_dir_z\": ").Append(J(cur.DragDirZ));
                sb.Append(", \"lift_dir_x\": ").Append(J(cur.LiftDirX));
                sb.Append(", \"lift_dir_y\": ").Append(J(cur.LiftDirY));
                sb.Append(", \"lift_dir_z\": ").Append(J(cur.LiftDirZ));
                sb.Append(", \"drag_fx_n\": ").Append(J(cur.DragFx));
                sb.Append(", \"drag_fy_n\": ").Append(J(cur.DragFy));
                sb.Append(", \"drag_fz_n\": ").Append(J(cur.DragFz));
                sb.Append(", \"lift_fx_n\": ").Append(J(cur.LiftFx));
                sb.Append(", \"lift_fy_n\": ").Append(J(cur.LiftFy));
                sb.Append(", \"lift_fz_n\": ").Append(J(cur.LiftFz));
                sb.Append(", \"vertical_mps\": ").Append(J(cur.VerticalMps));
                sb.Append(", \"apo_m\": ").Append(J(cur.ApoM));
                sb.Append(", \"peri_m\": ").Append(J(cur.PeriM));
                sb.Append(", \"ecc\": ").Append(J(cur.Ecc));
                sb.Append(", \"inc_deg\": ").Append(J(cur.IncDeg));
                sb.Append(", \"orbit_bound\": ").Append(cur.OrbitBound ? 1 : 0);
                sb.Append(", \"stage_fuel_kg\": ").Append(J(cur.StageFuelKg));
                sb.Append(", \"stage_fuel_cap_kg\": ").Append(J(cur.StageFuelCapKg));
                sb.Append(", \"stage_fuels_kg\": ");
                AppendNumArray(sb, cur.StageFuelsKg);
                sb.Append(", \"mass_nonfuel_kg\": ").Append(J(cur.MassNonFuelKg));
                sb.Append(", \"payload_mass_kg\": ").Append(J(cur.PayloadMassKg));
                sb.Append(", \"hottest_shield_k\": ").Append(J(cur.HottestShieldK));
                sb.Append(", \"peak_flux_wm2\": ").Append(J(cur.PeakFluxWm2));
                sb.Append(", \"total_loss_kg\": ").Append(J(cur.TotalLossKg));
                sb.Append(", \"ablator_fraction\": ").Append(J(cur.AblatorFraction));
                sb.Append(", \"shield_coverage\": ").Append(J(cur.ShieldCoverage));
                sb.Append(", \"critical_k\": ").Append(J(cur.CriticalK));
                sb.Append(", \"critical_limit_k\": ").Append(J(cur.CriticalLimitK));
                sb.Append(", \"critical_part_id\": \"").Append(Esc(cur.CriticalPartId)).Append("\"");
                sb.Append(", \"critical_shield_prot\": ").Append(J(cur.CriticalShieldProt));
                sb.Append(", \"chute_too_hot\": ").Append(cur.ChuteTooHot ? 1 : 0);
                sb.Append(", \"heat_flux_wm2\": ").Append(J(cur.HeatFluxWm2));
                sb.Append(", \"heat_temp_k\": ").Append(J(cur.HeatTempK));
                sb.Append(", \"min_joint_strength_n\": ").Append(J(cur.MinJointStrengthN));
                sb.Append(", \"joint_utilization\": ").Append(J(cur.JointUtilization));
                sb.Append(", \"damaged_joint_count\": ").Append(cur.DamagedJointCount);
                sb.Append(", \"part_ids\": ");
                AppendStrArray(sb, cur.PartIds);
                sb.Append(", \"part_temps_k\": ");
                AppendNumArray(sb, cur.PartTempsK);
                sb.Append(", \"part_ablated_kg\": ");
                AppendNumArray(sb, cur.PartAblatedKg);
                sb.Append(", \"part_limits_k\": ");
                AppendNumArray(sb, cur.PartLimitsK);
                sb.Append(", \"part_core_k\": ");
                AppendNumArray(sb, cur.PartCoreK);
                sb.Append(", \"part_mass_kg\": ");
                AppendNumArray(sb, cur.PartMassKg);
                sb.Append(", \"part_fuel_kg\": ");
                AppendNumArray(sb, cur.PartFuelKg);
                sb.Append(", \"part_forces_n\": ");
                AppendVecArray(sb, cur.PartForcesN);
                sb.Append(", \"part_points_m\": ");
                AppendVecArray(sb, cur.PartPointsM);
                sb.Append("},\n");
            }

            // Distributed airframe component / hull loads (single-piece aircraft).
            sb.Append("  \"aircraft_components\": [");
            if (cur != null && cur.AircraftCompNames.Length > 0
                && cur.AircraftCompForcesN.Length == cur.AircraftCompNames.Length)
            {
                for (int i = 0; i < cur.AircraftCompNames.Length; i++)
                {
                    if (i > 0) sb.Append(", ");
                    V3 cf = cur.AircraftCompForcesN[i];
                    V3 cp = i < cur.AircraftCompPointsM.Length ? cur.AircraftCompPointsM[i] : new V3(0, 0, 0);
                    double cl = i < cur.AircraftCompCl.Length ? cur.AircraftCompCl[i] : 0.0;
                    sb.Append("{\"name\": \"").Append(Esc(cur.AircraftCompNames[i])).Append("\"");
                    sb.Append(", \"force_mag_n\": ").Append(J(cf.Length()));
                    sb.Append(", \"force_n\": [").Append(J(cf.X)).Append(", ").Append(J(cf.Y)).Append(", ").Append(J(cf.Z)).Append("]");
                    sb.Append(", \"point_m\": [").Append(J(cp.X)).Append(", ").Append(J(cp.Y)).Append(", ").Append(J(cp.Z)).Append("]");
                    sb.Append(", \"cl\": ").Append(J(cl)).Append("}");
                }
            }
            sb.Append("],\n");

            sb.Append("  \"alarms\": [");
            for (int i = 0; i < alarms.Count; i++)
            {
                if (i > 0) sb.Append(", ");
                sb.Append("{\"severity\": ").Append(alarms[i].Severity)
                    .Append(", \"level\": \"").Append(alarms[i].Severity >= 2 ? "critical" : "warning")
                    .Append("\", \"text\": \"").Append(Esc(alarms[i].Text)).Append("\"}");
            }
            sb.Append("],\n");

            // Per-part table rows (empty when the CSV is a legacy 35-column file).
            sb.Append("  \"parts\": [");
            if (cur != null && cur.PartIds.Length > 0)
            {
                for (int i = 0; i < cur.PartIds.Length; i++)
                {
                    if (i > 0) sb.Append(", ");
                    V3 f = i < cur.PartForcesN.Length ? cur.PartForcesN[i] : new V3(0, 0, 0);
                    V3 p = i < cur.PartPointsM.Length ? cur.PartPointsM[i] : new V3(0, 0, 0);
                    sb.Append("{");
                    sb.Append("\"part_id\": \"").Append(Esc(cur.PartIds[i])).Append("\"");
                    sb.Append(", \"temp_k\": ").Append(J(ArrAt(cur.PartTempsK, i)));
                    sb.Append(", \"ablated_kg\": ").Append(J(ArrAt(cur.PartAblatedKg, i)));
                    sb.Append(", \"limit_k\": ").Append(J(ArrAt(cur.PartLimitsK, i)));
                    sb.Append(", \"core_k\": ").Append(J(ArrAt(cur.PartCoreK, i)));
                    sb.Append(", \"mass_kg\": ").Append(J(ArrAt(cur.PartMassKg, i)));
                    sb.Append(", \"fuel_kg\": ").Append(J(ArrAt(cur.PartFuelKg, i)));
                    sb.Append(", \"force_mag_n\": ").Append(J(f.Length()));
                    sb.Append(", \"force_n\": [").Append(J(f.X)).Append(", ").Append(J(f.Y)).Append(", ").Append(J(f.Z)).Append("]");
                    sb.Append(", \"point_m\": [").Append(J(p.X)).Append(", ").Append(J(p.Y)).Append(", ").Append(J(p.Z)).Append("]");
                    V3 arm = PartArmM(cur, i, currentGeometry);
                    V3 mom = PartMomentNm(cur, i, currentGeometry);
                    sb.Append(", \"arm_m\": [").Append(J(arm.X)).Append(", ").Append(J(arm.Y)).Append(", ").Append(J(arm.Z)).Append("]");
                    sb.Append(", \"moment_nm\": [").Append(J(mom.X)).Append(", ").Append(J(mom.Y)).Append(", ").Append(J(mom.Z)).Append("]");
                    sb.Append(", \"moment_y_nm\": ").Append(J(mom.Y));
                    sb.Append("}");
                }
            }
            sb.Append("],\n");

            // Selected part detail (hover/pin in the UI, or --select <part_id> for snapshots).
            sb.Append("  \"selected_part\": ");
            PartCardInfo selInfo;
            if (string.IsNullOrEmpty(selectedPartName) || !BuildPartCard(selectedPartName, out selInfo))
            {
                sb.Append("null,\n");
            }
            else
            {
                GeoPart sg = selInfo.Geo;
                bool hasSample = selInfo.SampleIdx >= 0;
                sb.Append("{");
                sb.Append("\"part_id\": \"").Append(Esc(selInfo.Name)).Append("\"");
                sb.Append(", \"stage\": ").Append(sg != null ? sg.PartStage : -1);
                sb.Append(", \"flags\": ").Append(sg != null ? sg.Flags : 0);
                sb.Append(", \"dims_m\": [").Append(sg != null ? J(sg.DX) : "0").Append(", ").Append(sg != null ? J(sg.DY) : "0").Append(", ").Append(sg != null ? J(sg.DZ) : "0").Append("]");
                sb.Append(", \"sample_index\": ").Append(selInfo.SampleIdx);
                sb.Append(", \"temp_k\": ").Append(J(hasSample ? selInfo.Temp : 0.0));
                sb.Append(", \"core_k\": ").Append(J(hasSample ? selInfo.Core : 0.0));
                sb.Append(", \"limit_k\": ").Append(J(hasSample ? selInfo.Limit : 0.0));
                sb.Append(", \"ablated_kg\": ").Append(J(hasSample ? selInfo.Ablated : 0.0));
                sb.Append(", \"mass_kg\": ").Append(J(hasSample ? selInfo.Mass : 0.0));
                sb.Append(", \"fuel_kg\": ").Append(J(hasSample ? selInfo.Fuel : 0.0));
                sb.Append(", \"force_mag_n\": ").Append(J(selInfo.Force.Length()));
                sb.Append(", \"force_n\": [").Append(J(selInfo.Force.X)).Append(", ").Append(J(selInfo.Force.Y)).Append(", ").Append(J(selInfo.Force.Z)).Append("]");
                sb.Append(", \"point_m\": [").Append(J(selInfo.Point.X)).Append(", ").Append(J(selInfo.Point.Y)).Append(", ").Append(J(selInfo.Point.Z)).Append("]");
                sb.Append(", \"arm_m\": [").Append(J(selInfo.Arm.X)).Append(", ").Append(J(selInfo.Arm.Y)).Append(", ").Append(J(selInfo.Arm.Z)).Append("]");
                sb.Append(", \"moment_nm\": [").Append(J(selInfo.Moment.X)).Append(", ").Append(J(selInfo.Moment.Y)).Append(", ").Append(J(selInfo.Moment.Z)).Append("]");
                sb.Append(", \"moment_y_nm\": ").Append(J(selInfo.Moment.Y));
                sb.Append("},\n");
            }

            sb.Append("  \"thermal\": {");
            if (cur != null)
            {
                sb.Append("\"hottest_shield_k\": ").Append(J(cur.HottestShieldK));
                sb.Append(", \"peak_flux_wm2\": ").Append(J(cur.PeakFluxWm2));
                sb.Append(", \"total_loss_kg\": ").Append(J(cur.TotalLossKg));
                sb.Append(", \"ablator_fraction\": ").Append(J(cur.AblatorFraction));
                sb.Append(", \"shield_coverage\": ").Append(J(cur.ShieldCoverage));
                sb.Append(", \"critical_k\": ").Append(J(cur.CriticalK));
                sb.Append(", \"critical_limit_k\": ").Append(J(cur.CriticalLimitK));
                sb.Append(", \"critical_part_id\": \"").Append(Esc(cur.CriticalPartId)).Append("\"");
                sb.Append(", \"critical_shield_prot\": ").Append(J(cur.CriticalShieldProt));
                sb.Append(", \"chute_too_hot\": ").Append(cur.ChuteTooHot ? 1 : 0);
                sb.Append(", \"heat_flux_wm2\": ").Append(J(cur.HeatFluxWm2));
                sb.Append(", \"heat_temp_k\": ").Append(J(cur.HeatTempK));
            }
            sb.Append("},\n");

            sb.Append("  \"structure\": {");
            if (cur != null)
            {
                sb.Append("\"min_joint_strength_n\": ").Append(J(cur.MinJointStrengthN));
                sb.Append(", \"joint_utilization\": ").Append(J(cur.JointUtilization));
                sb.Append(", \"damaged_joint_count\": ").Append(cur.DamagedJointCount);
            }
            sb.Append("},\n");

            sb.Append("  \"attitude\": {");
            sb.Append("\"frame\": \"").Append(currentGeometry != null && currentGeometry.IsAircraft
                ? "aircraft-up-x" : "rocket-up-z").Append("\", ");
            if (cur != null)
            {
                sb.Append("\"omega_x_rad_s\": ").Append(J(cur.OmegaX));
                sb.Append(", \"omega_y_rad_s\": ").Append(J(cur.OmegaY));
                sb.Append(", \"omega_z_rad_s\": ").Append(J(cur.OmegaZ));
                sb.Append(", \"omega_deg_s\": ").Append(J(Math.Sqrt(cur.OmegaX * cur.OmegaX + cur.OmegaY * cur.OmegaY + cur.OmegaZ * cur.OmegaZ) * 180.0 / Math.PI));
                sb.Append(", \"quat_x\": ").Append(J(cur.QX));
                sb.Append(", \"quat_y\": ").Append(J(cur.QY));
                sb.Append(", \"quat_z\": ").Append(J(cur.QZ));
                sb.Append(", \"quat_w\": ").Append(J(cur.QW));
            }
            sb.Append("},\n");

            sb.Append("  \"orbit\": {");
            if (cur != null)
            {
                sb.Append("\"bound\": ").Append(cur.OrbitBound ? 1 : 0);
                sb.Append(", \"vertical_mps\": ").Append(J(cur.VerticalMps));
                sb.Append(", \"apo_m\": ").Append(J(cur.ApoM));
                sb.Append(", \"peri_m\": ").Append(J(cur.PeriM));
                sb.Append(", \"ecc\": ").Append(J(cur.Ecc));
                sb.Append(", \"inc_deg\": ").Append(J(cur.IncDeg));
                sb.Append(", \"stage_fuel_kg\": ").Append(J(cur.StageFuelKg));
                sb.Append(", \"stage_fuel_cap_kg\": ").Append(J(cur.StageFuelCapKg));
                sb.Append(", \"stage_fuels_kg\": ");
                AppendNumArray(sb, cur.StageFuelsKg);
                sb.Append(", \"mass_nonfuel_kg\": ").Append(J(cur.MassNonFuelKg));
                sb.Append(", \"payload_mass_kg\": ").Append(J(cur.PayloadMassKg));
            }
            sb.Append("},\n");

            sb.Append("  \"hover\": ");
            AppendHoverProbeJson(sb);
            sb.Append(",\n");

            sb.Append("  \"links\": {\n    \"telemetry\": {\n");
            sb.Append("      \"dir\": \"").Append(Esc(telemetryDir)).Append("\",\n");
            sb.Append("      \"samples_file\": \"").Append(Esc(telemetrySampleFile)).Append("\",\n");
            sb.Append("      \"events_file\": \"").Append(Esc(telemetryEventFile)).Append("\",\n");
            sb.Append("      \"linked\": ").Append(link != null ? "true" : "false").Append(",\n");
            sb.Append("      \"delta_s\": ").Append(link != null && cur != null ? J(link.Time - cur.Time) : "0").Append(",\n");
            sb.Append("      \"sample\": ");
            AppendTelemetrySampleJson(sb, link);
            sb.Append(",\n      \"events_total\": ").Append(allEvents.Count).Append(",\n");
            sb.Append("      \"events\": [");
            for (int i = 0; i < recentEvents.Count; i++)
            {
                if (i > 0) sb.Append(", ");
                TelemetryEvent ev = recentEvents[i];
                sb.Append("{");
                sb.Append("\"utc\": \"").Append(Esc(ev.Utc)).Append("\"");
                sb.Append(", \"universe_sec\": ").Append(J(ev.Time));
                sb.Append(", \"kind\": \"").Append(Esc(ev.Kind)).Append("\"");
                sb.Append(", \"warning\": ").Append(ev.Warning ? 1 : 0);
                sb.Append(", \"detail\": \"").Append(Esc(ev.Detail)).Append("\"");
                sb.Append(", \"mass_kg\": ").Append(J(ev.MassKg));
                sb.Append(", \"fuel_kg\": ").Append(J(ev.FuelKg));
                sb.Append("}");
            }
            sb.Append("]\n    }\n  }\n");
            sb.Append("}\n");
            File.WriteAllText(path, sb.ToString(), new UTF8Encoding(false));
        }
    }
}
