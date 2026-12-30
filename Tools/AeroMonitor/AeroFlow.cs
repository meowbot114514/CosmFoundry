using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Globalization;
using System.IO;
using System.Text;

namespace CosmFoundry
{
    struct V3
    {
        public double X, Y, Z;
        public V3(double x, double y, double z) { X = x; Y = y; Z = z; }
        public static V3 operator +(V3 a, V3 b) { return new V3(a.X + b.X, a.Y + b.Y, a.Z + b.Z); }
        public static V3 operator -(V3 a, V3 b) { return new V3(a.X - b.X, a.Y - b.Y, a.Z - b.Z); }
        public static V3 operator *(V3 a, double s) { return new V3(a.X * s, a.Y * s, a.Z * s); }
        public double Length() { return Math.Sqrt(X * X + Y * Y + Z * Z); }
        public V3 Normalized() { double l = Length(); return l > 1e-12 ? this * (1.0 / l) : new V3(0, 0, 1); }
        public double Dot(V3 b) { return X * b.X + Y * b.Y + Z * b.Z; }
        public V3 Cross(V3 b) { return new V3(Y * b.Z - Z * b.Y, Z * b.X - X * b.Z, X * b.Y - Y * b.X); }
    }

    sealed class GeoPart
    {
        public string Name = "";
        public int PartStage;
        public double X, Y, Z;
        public double DX, DY, DZ;
        public double QX, QY, QZ, QW = 1.0;
        public double WingArea, TopDiameter;
        public int Flags;
        public bool IsComponent;
        public string Parent = "";
        public int ComponentKind = -1;
        public bool Hidden;
        public bool IsWing { get { return (Flags & 8) != 0; } }
        public bool IsRound { get { return (Flags & 1) != 0; } }
        public bool IsCone { get { return (Flags & 2) != 0; } }
        public bool IsHeatShield { get { return (Flags & 4) != 0; } }
    }

    sealed class GeometryBlock
    {
        public int VesselStage;
        public double ComX, ComY, ComZ;
        public List<GeoPart> Parts = new List<GeoPart>();
        public bool Fallback;
        // Airframe component rows carry the +X up / +Y right / +Z nose aircraft frame.
        public bool IsAircraft;
        public double MinX, MaxX, MinY, MaxY, MinZ, MaxZ, MaxR;
    }

    sealed class Face3
    {
        public List<V3> Cam = new List<V3>();
        public List<PointF> Scr = new List<PointF>();
        public double Depth;
        public Color BaseColor;
        public Color Fill;
        public Color Edge;
        public string PartName = "";
    }

    struct FlowHitRect
    {
        public string Name;
        public RectangleF Rect;
    }

    sealed class FlowHitPoly
    {
        public string Name = "";
        public PointF[] Poly = new PointF[0];
    }

    // 2D / 3D aerodynamic flow views for the external Aero Monitor. They are
    // geometric flow guides driven by live flight telemetry (Mach, AoA, slip,
    // forces, CP) and by the vessel geometry sidecar written by the flight
    // recorder (schematic fallback for older sessions without the sidecar).
    sealed partial class AeroMonitorWindow
    {
        readonly Dictionary<int, GeometryBlock> geometryByStage = new Dictionary<int, GeometryBlock>();
        string geometryLoadedPath = "";
        long geometryFileLength = -1;
        DateTime geometryFileStamp = DateTime.MinValue;
        GeometryBlock currentGeometry;
        GeometryBlock fallbackGeometry;
        int geometryStageActive = 0;

        double orbitYaw = 0.65, orbitPitch = 0.42;
        bool autoOrbit = true;
        bool dragging3d = false;
        int lastMouseX = 0, lastMouseY = 0;
        Rectangle flow2dRect = Rectangle.Empty;
        readonly List<FlowHitRect> flowHits2D = new List<FlowHitRect>();
        readonly List<FlowHitPoly> flowHits3D = new List<FlowHitPoly>();
        void ResetOrbit() { orbitYaw = 0.65; orbitPitch = 0.42; }

        // ------------------------------------------------------- helpers

        static double Frac(double x) { return x - Math.Floor(x); }
        static double Clamp(double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }
        static Color LerpColor(Color a, Color b, double t)
        {
            t = Clamp(t, 0.0, 1.0);
            return Color.FromArgb(a.A, (int)Math.Round(a.R + (b.R - a.R) * t), (int)Math.Round(a.G + (b.G - a.G) * t), (int)Math.Round(a.B + (b.B - a.B) * t));
        }
        static Color ScaleColor(Color c, double k)
        {
            return Color.FromArgb(c.A, (int)Clamp(Math.Round(c.R * k), 0, 255), (int)Clamp(Math.Round(c.G * k), 0, 255), (int)Clamp(Math.Round(c.B * k), 0, 255));
        }
        static Color WithAlpha(Color c, int a) { return Color.FromArgb(a, c.R, c.G, c.B); }

        static V3 RotateByQuat(V3 v, double qx, double qy, double qz, double qw)
        {
            // v' = v + 2*qw*(q x v) + 2*(q x (q x v))
            V3 q = new V3(qx, qy, qz);
            V3 t = q.Cross(v) * 2.0;
            return v + t * qw + q.Cross(t);
        }

        // Aircraft parts are authored +X up, +Y right span, +Z nose; rockets use
        // +Z as the stack/nose axis. Map the aircraft frame into the monitor's
        // rocket render frame so +X(up) becomes render +Z(up) and the nose (+Z)
        // lies horizontally along render +X instead of standing upright.
        static V3 AircraftDisplayVec(V3 v)
        {
            return new V3(v.Z, -v.Y, v.X);
        }

        static V3 PartCorner(GeoPart p, int i)
        {
            V3 local = new V3(
                ((i & 1) == 0 ? -0.5 : 0.5) * p.DX,
                ((i & 2) == 0 ? -0.5 : 0.5) * p.DY,
                ((i & 4) == 0 ? -0.5 : 0.5) * p.DZ);
            V3 r = RotateByQuat(local, p.QX, p.QY, p.QZ, p.QW);
            return new V3(r.X + p.X, r.Y + p.Y, r.Z + p.Z);
        }

        static Color PartBaseColor(GeoPart p, int idx)
        {
            string n = (p.Name ?? "").ToLowerInvariant();
            if (p.IsComponent)
            {
                switch (p.ComponentKind)
                {
                    case 0: return C(0x8fa3b8); // fuselage
                    case 1: return C(0x5f7085); // intake
                    case 2: return C(0x9fb4c8); // LERX
                    case 3: return C(0xc98f54); // wing
                    case 4: return C(0xd19a5c); // stabilator
                    case 5: return C(0xb98550); // vertical tail
                    case 6: return C(0x6b7280); // nozzle
                    default: return C(0x8b9bb0);
                }
            }
            if ((p.Flags & 8) != 0) return C(0xd89a52);
            if (n.Contains("engine")) return C(0x77808f);
            if (n.Contains("nose")) return C(0x74bafa);
            if ((p.Flags & 4) != 0 || n.Contains("heat")) return C(0xb46b4a);
            if ((p.Flags & 16) != 0 || n.Contains("chute") || n.Contains("para")) return C(0xb08ad8);
            if (n.Contains("solar")) return C(0x3c6ea3);
            if (n.StartsWith("tank_l")) return C(0x6f97bb);
            if (n.StartsWith("tank_m")) return C(0x84acce);
            if (n.StartsWith("tank_s") || n.StartsWith("tank_t")) return C(0x97bbd9);
            if (n.Contains("decoupler")) return C(0x5f7288);
            if (n.Contains("tank")) return C(0x7fa6c9);
            if (n.Contains("pod") || n.Contains("mk1")) return C(0x9db2c7);
            if (n.Contains("battery")) return C(0x7f9b7a);
            if (n.Contains("antenna")) return C(0xa7b6c4);
            if (n.Contains("thermo")) return C(0x8b9bb0);
            int[] palette = { 0x7fa6c9, 0x6f93b5, 0x8fb0cd, 0x9aa9b8 };
            return C(palette[Math.Abs(idx) % palette.Length]);
        }

        // Thermal heat map: 300 K steel blue -> 500 K tan -> 800 K orange -> 1100 K red -> 1500 K white-hot.
        static Color TempHeatColor(double k)
        {
            if (double.IsNaN(k) || k <= 0.0) k = 300.0;
            if (k <= 300.0) return LerpColor(C(0x2f4b6a), C(0x3f6a91), Clamp(k / 300.0, 0.0, 1.0));
            if (k < 500.0) return LerpColor(C(0x3f6a91), C(0xd69b52), (k - 300.0) / 200.0);
            if (k < 800.0) return LerpColor(C(0xd69b52), C(0xff6f3c), (k - 500.0) / 300.0);
            if (k < 1100.0) return LerpColor(C(0xff6f3c), C(0xff3b2f), (k - 800.0) / 300.0);
            if (k < 1500.0) return LerpColor(C(0xff3b2f), C(0xffe1a6), (k - 1100.0) / 400.0);
            return C(0xfff3d0);
        }

        // Per-part load heat map relative to the most heavily loaded active part.
        static Color LoadHeatColor(double t)
        {
            t = Clamp(t, 0.0, 1.0);
            if (t < 0.35) return LerpColor(C(0x31506e), Mint, t / 0.35);
            if (t < 0.65) return LerpColor(Mint, Amber, (t - 0.35) / 0.30);
            if (t < 0.85) return LerpColor(Amber, C(0xff5f52), (t - 0.65) / 0.20);
            return LerpColor(C(0xff5f52), C(0xffe9c4), (t - 0.85) / 0.15);
        }

        Color PartDisplayColor(AeroSample s, GeometryBlock geo, int pi, GeoPart p)
        {
            Color baseCol = PartBaseColor(p, pi);
            if (s == null) return baseCol;
            int idx = PartStateIndex(s, geo, pi, p);
            if (colorMode == 0)
            {
                if (s.HasParts && idx >= 0 && idx < s.PartTempsK.Length) return TempHeatColor(s.PartTempsK[idx]);
                if (s.HasThermal) return TempHeatColor(s.HeatTempK);
                return baseCol;
            }
            if (colorMode == 2 && p.IsComponent)
            {
                int ci = AircraftCompIndex(s, p.Name);
                if (ci >= 0 && ci < s.AircraftCompForcesN.Length)
                {
                    double max = MaxAircraftCompForce(s);
                    return LoadHeatColor(max > 1.0e-9 ? s.AircraftCompForcesN[ci].Length() / max : 0.0);
                }
            }
            if (s.HasParts && idx >= 0 && idx < s.PartForcesN.Length)
            {
                double max = MaxPartForceMag(s);
                return LoadHeatColor(max > 1.0e-9 ? s.PartForcesN[idx].Length() / max : 0.0);
            }
            if (s.HasVectors || s.HasParts) return LoadHeatColor(0.0);
            return baseCol;
        }

        static int AircraftCompIndex(AeroSample s, string name)
        {
            if (s == null || s.AircraftCompNames == null || string.IsNullOrEmpty(name)) return -1;
            for (int i = 0; i < s.AircraftCompNames.Length; i++)
            {
                if (string.Equals(s.AircraftCompNames[i], name, StringComparison.Ordinal)) return i;
            }
            return -1;
        }

        static double MaxAircraftCompForce(AeroSample s)
        {
            double m = 0.0;
            if (s != null && s.AircraftCompForcesN != null)
            {
                for (int i = 0; i < s.AircraftCompForcesN.Length; i++)
                    m = Math.Max(m, s.AircraftCompForcesN[i].Length());
            }
            return m;
        }

        double PartThermalGlow(AeroSample s, GeometryBlock geo, int pi, GeoPart p)
        {
            if (s == null || !p.IsHeatShield) return 0.0;
            int idx = PartStateIndex(s, geo, pi, p);
            if (idx < 0 || idx >= s.PartTempsK.Length) return 0.0;
            return Clamp((s.PartTempsK[idx] - 600.0) / 700.0, 0.0, 1.0);
        }

        static V3 AttVec(V3 v, AeroSample s)
        {
            if (s == null) return v;
            return RotateByQuat(v, s.QX, s.QY, s.QZ, s.QW);
        }

        static V3 AttWorldPoint(V3 bodyPoint, V3 bodyPivot, AeroSample s)
        {
            return AttVec(bodyPoint - bodyPivot, s) + bodyPivot;
        }

        static V3 PartCornerWorld(GeoPart p, int i, V3 bodyPivot, AeroSample s)
        {
            return AttWorldPoint(PartCorner(p, i), bodyPivot, s);
        }

        string Regime(out Color col)
        {
            AeroSample s = CurSample();
            if (s == null) { col = Muted; return ""; }
            if (s.QPa <= 0.5 && s.Mach < 0.05) { col = Muted; return "VACUUM"; }
            if (s.Mach < 0.8) { col = Blue; return "SUBSONIC"; }
            if (s.Mach < 1.2) { col = Amber; return "TRANSONIC"; }
            if (s.Mach < 5.0) { col = Pink; return "SUPERSONIC"; }
            col = C(0xff5f6d); return "HYPERSONIC";
        }

        // Unit airflow direction (air moving relative to the vessel) in body axes.
        static V3 AirflowDirBody(AeroSample s)
        {
            double a = s.AoaDeg * Math.PI / 180.0;
            double slip = s.SlipDeg * Math.PI / 180.0;
            double vz = Math.Cos(a);
            double vy = Math.Sin(slip);
            double vx = -Math.Sqrt(Math.Max(0.0, 1.0 - vz * vz - vy * vy));
            // Vessel velocity relative to air is (vx, vy, vz); airflow = -V.
            return new V3(-vx, -vy, -vz).Normalized();
        }

        void PA(V3 v) { }

        // ------------------------------------------------------ geometry

        static string PartsPathFor(string csvPath)
        {
            if (string.IsNullOrEmpty(csvPath)) return "";
            if (csvPath.EndsWith(".csv", StringComparison.OrdinalIgnoreCase)) return csvPath.Substring(0, csvPath.Length - 4) + ".parts.csv";
            return csvPath + ".parts.csv";
        }

        void EnsureGeometry()
        {
            AeroSample cur = CurSample();
            int stage = cur != null ? cur.Stage : 0;
            string expected = PartsPathFor(sourcePath);
            if (!string.Equals(expected, geometryLoadedPath, StringComparison.OrdinalIgnoreCase))
            {
                geometryLoadedPath = expected;
                geometryByStage.Clear();
                geometryFileLength = -1;
                geometryFileStamp = DateTime.MinValue;
                currentGeometry = null;
            }
            if (!string.IsNullOrEmpty(expected) && File.Exists(expected))
            {
                try
                {
                    var fi = new FileInfo(expected);
                    if (fi.Length != geometryFileLength || fi.LastWriteTimeUtc != geometryFileStamp)
                    {
                        geometryFileLength = fi.Length;
                        geometryFileStamp = fi.LastWriteTimeUtc;
                        LoadGeometryFile(expected);
                    }
                }
                catch (Exception) { }
            }
            geometryStageActive = stage;
            currentGeometry = PickGeometry(stage);
        }

        GeometryBlock PickGeometry(int stage)
        {
            GeometryBlock found;
            if (geometryByStage.TryGetValue(stage, out found) && found.Parts.Count > 0) return found;
            GeometryBlock best = null;
            foreach (var kv in geometryByStage)
            {
                if (kv.Value.Parts.Count == 0) continue;
                if (kv.Key <= stage && (best == null || kv.Key > best.VesselStage)) best = kv.Value;
            }
            if (best == null)
            {
                foreach (var kv in geometryByStage)
                {
                    if (kv.Value.Parts.Count == 0) continue;
                    if (best == null || kv.Key < best.VesselStage) best = kv.Value;
                }
            }
            if (best != null) return best;
            if (fallbackGeometry == null) fallbackGeometry = BuildFallbackGeometry();
            return fallbackGeometry;
        }

        void LoadGeometryFile(string path)
        {
            geometryByStage.Clear();
            try
            {
                string text;
                using (var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
                using (var sr = new StreamReader(fs, Encoding.UTF8))
                {
                    text = sr.ReadToEnd();
                }
                foreach (string raw in text.Split('\n'))
                {
                    string line = raw.TrimEnd('\r');
                    if (line.Length == 0) continue;
                    if (line.StartsWith("vessel_stage", StringComparison.Ordinal)) continue;
                    List<string> f = SplitCsv(line);
                    if (f.Count < 19) continue;
                    double vs, comx, comy, comz, pstage, x, y, z, dx, dy, dz, qx, qy, qz, qw, wing, top, flags;
                    if (!D(f, 0, out vs) || !D(f, 1, out comx) || !D(f, 2, out comy) || !D(f, 3, out comz) || !D(f, 5, out pstage)
                        || !D(f, 6, out x) || !D(f, 7, out y) || !D(f, 8, out z) || !D(f, 9, out dx) || !D(f, 10, out dy) || !D(f, 11, out dz)
                        || !D(f, 12, out qx) || !D(f, 13, out qy) || !D(f, 14, out qz) || !D(f, 15, out qw)
                        || !D(f, 16, out wing) || !D(f, 17, out top) || !D(f, 18, out flags)) continue;
                    int key = (int)Math.Round(vs);
                    GeometryBlock block;
                    if (!geometryByStage.TryGetValue(key, out block))
                    {
                        block = new GeometryBlock { VesselStage = key, ComX = comx, ComY = comy, ComZ = comz };
                        geometryByStage[key] = block;
                    }
                    string parent = "";
                    int compKind = -1;
                    if (f.Count >= 21)
                    {
                        parent = (f[19] ?? "").Trim();
                        int.TryParse(f[20], out compKind);
                    }
                    block.Parts.Add(new GeoPart
                    {
                        Name = f[4],
                        PartStage = (int)Math.Round(pstage),
                        X = x, Y = y, Z = z,
                        DX = dx, DY = dy, DZ = dz,
                        QX = qx, QY = qy, QZ = qz, QW = qw,
                        WingArea = wing, TopDiameter = top, Flags = (int)Math.Round(flags),
                        Parent = parent, ComponentKind = compKind, IsComponent = parent.Length > 0
                    });
                }
                foreach (var kv in geometryByStage)
                {
                    // When a part row has modeled airframe component rows, hide the
                    // coarse parent box so the monitor draws the real airframe.
                    var parents = new HashSet<string>(StringComparer.Ordinal);
                    foreach (GeoPart p in kv.Value.Parts) if (p.IsComponent && !string.IsNullOrEmpty(p.Parent)) parents.Add(p.Parent);
                    if (parents.Count > 0) foreach (GeoPart p in kv.Value.Parts) if (!p.IsComponent && parents.Contains(p.Name)) p.Hidden = true;
                    kv.Value.IsAircraft = parents.Count > 0;
                    ComputeBounds(kv.Value);
                }
            }
            catch (Exception) { }
        }

        void ComputeBounds(GeometryBlock b)
        {
            double minX = 1e9, maxX = -1e9, minY = 1e9, maxY = -1e9, minZ = 1e9, maxZ = -1e9, maxR = 0.0;
            foreach (GeoPart p in b.Parts)
            {
                if (p.Hidden) continue;
                for (int i = 0; i < 8; i++)
                {
                    V3 v = PartCorner(p, i);
                    minX = Math.Min(minX, v.X); maxX = Math.Max(maxX, v.X);
                    minY = Math.Min(minY, v.Y); maxY = Math.Max(maxY, v.Y);
                    minZ = Math.Min(minZ, v.Z); maxZ = Math.Max(maxZ, v.Z);
                    bool bLiftingComponent = p.IsComponent && (p.ComponentKind == 2 || p.ComponentKind == 3 || p.ComponentKind == 4 || p.ComponentKind == 5);
                    if (!p.IsWing && !bLiftingComponent) maxR = Math.Max(maxR, Math.Sqrt(v.X * v.X + v.Y * v.Y));
                }
            }
            if (minZ > maxZ) { minX = maxX = minY = maxY = minZ = maxZ = 0.0; }
            b.MinX = minX; b.MaxX = maxX; b.MinY = minY; b.MaxY = maxY; b.MinZ = minZ; b.MaxZ = maxZ;
            b.MaxR = Math.Max(maxR, 0.05);
        }

        static GeoPart MakePart(string name, double x, double y, double z, double dx, double dy, double dz, int flags)
        {
            return new GeoPart { Name = name, X = x, Y = y, Z = z, DX = dx, DY = dy, DZ = dz, Flags = flags };
        }

        GeometryBlock BuildFallbackGeometry()
        {
            var b = new GeometryBlock { VesselStage = -1, Fallback = true, ComX = 0.0, ComY = 0.0, ComZ = 0.5 };
            b.Parts.Add(MakePart("nose_cone_s", 0, 0, 5.5, 1.5, 1.5, 1.9, 1 | 2));
            b.Parts.Add(MakePart("tank_m", 0, 0, 3.55, 1.5, 1.5, 2.2, 1));
            b.Parts.Add(MakePart("adapter", 0, 0, 2.05, 1.9, 1.9, 0.9, 1));
            b.Parts.Add(MakePart("tank_l", 0, 0, -0.75, 1.9, 1.9, 4.7, 1));
            b.Parts.Add(MakePart("engine_main", 0, 0, -3.6, 1.25, 1.25, 1.0, 1));
            b.Parts.Add(MakePart("fin_px", 1.22, 0, -2.55, 1.2, 0.12, 1.8, 8));
            b.Parts.Add(MakePart("fin_nx", -1.22, 0, -2.55, 1.2, 0.12, 1.8, 8));
            b.Parts.Add(MakePart("fin_py", 0, 1.22, -2.55, 0.12, 1.2, 1.8, 8));
            b.Parts.Add(MakePart("fin_ny", 0, -1.22, -2.55, 0.12, 1.2, 1.8, 8));
            ComputeBounds(b);
            return b;
        }

        // ---------------------------------------------------- flow 2D

        void DrawArrow2D(Graphics g, PointF a, PointF b, Color color, float width)
        {
            using (var pen = new Pen(color, width)) { pen.StartCap = LineCap.Round; pen.EndCap = LineCap.Round; g.DrawLine(pen, a, b); }
            double dx = b.X - a.X, dy = b.Y - a.Y;
            double len = Math.Sqrt(dx * dx + dy * dy);
            if (len < 3.0) return;
            double ux = dx / len, uy = dy / len;
            float head = (float)Math.Min(9.0, len * 0.45);
            PointF p1 = new PointF((float)(b.X - ux * head - uy * head * 0.55), (float)(b.Y - uy * head + ux * head * 0.55));
            PointF p2 = new PointF((float)(b.X - ux * head + uy * head * 0.55), (float)(b.Y - uy * head - ux * head * 0.55));
            using (var br = new SolidBrush(color)) g.FillPolygon(br, new PointF[] { b, p1, p2 });
        }

        static string FmtForceShort(double n)
        {
            double kn = n * 0.001;
            if (kn >= 999.5) return (n * 1e-6).ToString("0.00", Inv) + " MN";
            if (kn >= 99.5) return kn.ToString("0", Inv) + " kN";
            if (kn >= 0.995) return kn.ToString("0.0", Inv) + " kN";
            return n.ToString("0", Inv) + " N";
        }

        void PlaceTag(Graphics g, string text, float prefX, float prefY, Color color, Rectangle bounds, List<Rectangle> used)
        {
            Size sz = Measure(g, text, 10f, true);
            int w = sz.Width + 8, h = sz.Height + 2;
            int[] dxs = { 0, 0, 10, -w - 10, 0, 0, 14, -w - 14, 0, 0, 22, -w - 22 };
            int[] dys = { 0, -h - 4, 0, 0, h + 4, -h - 16, -h - 6, -h - 6, -2 * h - 8, 2 * h + 8, 0, 0 };
            Rectangle best = Rectangle.Empty;
            int bestOverlap = int.MaxValue;
            for (int i = 0; i < dxs.Length; i++)
            {
                int x = (int)Math.Round(prefX) + dxs[i], y = (int)Math.Round(prefY) + dys[i];
                Rectangle r = new Rectangle(x, y, w, h);
                if (r.X < bounds.X + 2) r.X = bounds.X + 2;
                if (r.Y < bounds.Y + 2) r.Y = bounds.Y + 2;
                if (r.Right > bounds.Right - 2) r.X = bounds.Right - 2 - r.Width;
                if (r.Bottom > bounds.Bottom - 2) r.Y = bounds.Bottom - 2 - r.Height;
                int overlap = 0;
                foreach (Rectangle u in used)
                {
                    if (!u.IntersectsWith(r)) continue;
                    Rectangle inter = Rectangle.Intersect(u, r);
                    overlap += Math.Max(1, inter.Width * inter.Height);
                }
                if (overlap < bestOverlap) { bestOverlap = overlap; best = r; if (overlap == 0) break; }
            }
            used.Add(best);
            RoundRect(g, Color.FromArgb(195, 0x0b, 0x11, 0x1b), best, 3);
            Label(g, text, best.X + 4, best.Y, best.Width - 5, color, 10f, true);
        }

        void PaintFlow2D(Graphics g, Rectangle r)
        {
            Box(g, Card, r);
            Label(g, "FLOW 2D  /  \u706B\u7BAD\u6C14\u6D41\uFF08\u4FA7\u89C6\uFF09", r.X + 14, r.Y + 10, r.Width - 180, Ink, 13f, true);
            AeroSample cur = CurSample();
            Color regCol;
            string reg = Regime(out regCol);
            Rectangle canvas = new Rectangle(r.X + 10, r.Y + 38, r.Width - 20, r.Height - 38 - 72);
            flow2dRect = canvas;
            flowHits2D.Clear();
            // canvas backdrop
            using (var lg = new LinearGradientBrush(new Rectangle(canvas.X, canvas.Y, canvas.Width, canvas.Height), C(0x101d2e), C(0x0a121d), 90f))
            {
                g.FillRectangle(lg, canvas);
            }
            for (int gx = canvas.X + 34; gx < canvas.Right; gx += 44) Box(g, Color.FromArgb(55, GridLine), gx, canvas.Y, 1, canvas.Height);
            for (int gy = canvas.Y + 34; gy < canvas.Bottom; gy += 44) Box(g, Color.FromArgb(55, GridLine), canvas.X, gy, canvas.Width, 1);
            using (var pen = new Pen(Line, 1f)) g.DrawRectangle(pen, canvas.X, canvas.Y, canvas.Width - 1, canvas.Height - 1);
            if (cur == null || currentGeometry == null)
            {
                EmptyChart(g, new Rectangle(canvas.X + 20, canvas.Y + canvas.Height / 2 - 12, canvas.Width - 40, 24));
                return;
            }
            if (reg.Length > 0)
            {
                int ptw = TextWidth(g, reg, 10f, true);
                Rectangle pr = new Rectangle(r.Right - 14 - (ptw + 18), r.Y + 10, ptw + 18, 20);
                RoundRect(g, Color.FromArgb(40, regCol), Color.FromArgb(120, regCol), pr, 4);
                Label(g, reg, pr.X + 9, pr.Y + 3, ptw + 2, regCol, 10f, true);
            }

            GeometryBlock geo = currentGeometry;
            bool aircraft = geo.IsAircraft;
            double uMin = 1e9, uMax = -1e9, vMin = 1e9, vMax = -1e9;
            foreach (GeoPart p in geo.Parts)
            {
                if (p.Hidden) continue;
                for (int i = 0; i < 8; i++)
                {
                    V3 c = PartCorner(p, i);
                    double u = c.Z, v = aircraft ? c.X : -c.X;
                    if (u < uMin) uMin = u;
                    if (u > uMax) uMax = u;
                    if (v < vMin) vMin = v;
                    if (v > vMax) vMax = v;
                }
            }
            if (uMin > uMax) return;
            double uMid = 0.5 * (uMin + uMax), vMid = 0.5 * (vMin + vMax);
            double L = Math.Max(uMax - uMin, 0.2);
            double Rm = Math.Max(0.5 * (vMax - vMin), 0.05);
            double scale = Math.Min(canvas.Width * 0.56 / L, canvas.Height * 0.26 / Rm);
            double ccx = canvas.X + canvas.Width * 0.5, ccy = canvas.Y + canvas.Height * 0.5;
            double centerU = uMid, centerV = vMid;
            Func<double, double, PointF> Map2 = delegate(double u, double v)
            {
                return new PointF((float)(ccx + (u - centerU) * scale), (float)(ccy - (v - centerV) * scale));
            };

            double phase = Environment.TickCount * 0.001;
            V3 flow = AirflowDirBody(cur);
            double e1x = flow.Z, e1y = aircraft ? flow.X : -flow.X;
            double e1l = Math.Sqrt(e1x * e1x + e1y * e1y);
            if (e1l < 1e-6) { e1x = -1.0; e1y = 0.0; } else { e1x /= e1l; e1y /= e1l; }
            double e2x = -e1y, e2y = e1x;
            bool bFlow = cur.QPa > 0.5 && cur.Speed > 0.05;
            double aoaAbs = Math.Abs(cur.AoaDeg);
            double sep = Clamp((aoaAbs - 12.0) / 55.0, 0.0, 1.0);
            double machClamped = Clamp(cur.Mach, 0.0, 6.0);

            // Sections in the flow frame (for streamline deflection).
            var secA = new List<double>();
            var secH = new List<double>();
            var secR = new List<double>();
            double aMinAll = 1e9, aMaxAll = -1e9, aTip = 1e9, tipL = 0.0;
            foreach (GeoPart p in geo.Parts)
            {
                if (p.Hidden) continue;
                double a0 = 1e9, a1 = -1e9, l0 = 1e9, l1 = -1e9;
                for (int i = 0; i < 8; i++)
                {
                    V3 c = PartCorner(p, i);
                    double du = c.Z - uMid, dv = (aircraft ? c.X : -c.X) - vMid;
                    double a = du * e1x + dv * e1y;
                    double l = du * e2x + dv * e2y;
                    if (a < a0) a0 = a;
                    if (a > a1) a1 = a;
                    if (l < l0) l0 = l;
                    if (l > l1) l1 = l;
                    if (a < aTip) { aTip = a; tipL = l; }
                }
                secA.Add(0.5 * (a0 + a1));
                secH.Add(0.5 * (a1 - a0));
                double rr = Math.Max(Math.Abs(l0), Math.Abs(l1));
                secR.Add(rr);
                if (a0 < aMinAll) aMinAll = a0;
                if (a1 > aMaxAll) aMaxAll = a1;
            }

            GraphicsState stCanvas = g.Save();
            g.SetClip(canvas);

            // Shock lines for supersonic flow.
            if (bFlow && cur.Mach >= 1.05)
            {
                double mu = Math.Asin(Clamp(1.0 / cur.Mach, 0.0, 1.0));
                PointF apex = Map2(uMid + e1x * aTip + e2x * tipL, vMid + e1y * aTip + e2y * tipL);
                for (int side = -1; side <= 1; side += 2)
                {
                    double ang = side * mu;
                    double dx = e1x * Math.Cos(ang) - e1y * Math.Sin(ang);
                    double dy = e1x * Math.Sin(ang) + e1y * Math.Cos(ang);
                    float len = canvas.Width * 0.62f;
                    PointF end = new PointF((float)(apex.X + dx * len), (float)(apex.Y - dy * len));
                    using (var pen = new Pen(Color.FromArgb(130, Amber), 1.3f))
                    {
                        pen.DashStyle = DashStyle.Dash;
                        g.DrawLine(pen, apex, end);
                    }
                    if (side > 0)
                    {
                        string txt = "SHOCK \u03BC " + (mu * 180.0 / Math.PI).ToString("0.0", Inv) + "\u00B0";
                        float tx = (float)Clamp(apex.X + dx * len * 0.55 + 6, canvas.X + 4, canvas.Right - 92);
                        float ty = (float)Clamp(apex.Y - dy * len * 0.55 - 8, canvas.Y + 4, canvas.Bottom - 20);
                        RoundRect(g, Color.FromArgb(195, 0x0b, 0x11, 0x1b), new Rectangle((int)tx, (int)ty, TextWidth(g, txt, 10f, true) + 8, 18), 3);
                        Label(g, txt, (int)tx + 4, (int)ty, TextWidth(g, txt, 10f, true) + 4, Amber, 10f, true);
                    }
                }
            }

            // Streamlines (geometric deflection around the projected silhouette).
            if (bFlow)
            {
                double[] mult = { 0.5, 0.95, 1.45, 2.0, 2.65, 3.4, 4.3, 5.4, 6.6 };
                double sUp = aMinAll - Rm * 4.4 - 0.5;
                double sDown = aMaxAll + Rm * 6.2 + 0.5;
                int count = 64;
                double speedFrac = 0.22 + 0.20 * Clamp(cur.Mach, 0.0, 5.0);
                int laneIndex = 0;
                for (int si = -1; si <= 1; si += 2)
                {
                    for (int j = 0; j < mult.Length; j++)
                    {
                        double L0 = si * mult[j] * Rm;
                        PointF[] pts = new PointF[count];
                        double[] offs = new double[count];
                        double avgOff = 0.0;
                        for (int k = 0; k < count; k++)
                        {
                            double s = sUp + (sDown - sUp) * k / (count - 1);
                            double offset = 0.0;
                            for (int q = 0; q < secA.Count; q++)
                            {
                                double gap = Math.Max(0.0, Math.Abs(s - secA[q]) - secH[q]);
                                double w = Math.Max(0.5 * Rm, secR[q] * 1.6);
                                double val = (secR[q] + 0.04 * Rm) * Math.Exp(-(gap * gap) / (w * w));
                                if (val > offset) offset = val;
                            }
                            double lat = L0 + si * offset * 1.05;
                            if (s > aMaxAll)
                            {
                                double ramp = Math.Min(1.0, (s - aMaxAll) / (2.2 * Rm));
                                lat += si * sep * Rm * 0.36 * ramp;
                                lat += sep * Rm * 0.34 * ramp * Math.Sin((s - aMaxAll) / (0.85 * Rm) - phase * 2.6 + L0 * 3.0 + si * 0.7);
                            }
                            double du = e1x * s + e2x * lat;
                            double dv = e1y * s + e2y * lat;
                            pts[k] = Map2(uMid + du, vMid + dv);
                            offs[k] = offset;
                            avgOff += offset;
                        }
                        avgOff /= count;
                        double t = Clamp(avgOff / (Rm * 1.15), 0.0, 1.0);
                        Color laneCol = LerpColor(WithAlpha(Blue, 105), WithAlpha(Mint, 185), t);
                        using (var pen = new Pen(laneCol, 1.15f))
                        {
                            pen.LineJoin = LineJoin.Round;
                            g.DrawLines(pen, pts);
                        }
                        // moving bright dashes
                        double seed = 0.137 * laneIndex + 0.31 * ((j * 7 + (si > 0 ? 3 : 0)) % 11) / 11.0;
                        Color dartCol = LerpColor(C(0x9fd8ff), C(0xa8ffe6), t);
                        using (var pen = new Pen(dartCol, 2.1f))
                        {
                            pen.StartCap = LineCap.Round;
                            pen.EndCap = LineCap.Round;
                            int dashes = 3;
                            for (int d = 0; d < dashes; d++)
                            {
                                double u = Frac(phase * speedFrac + seed + d / (double)dashes);
                                int k = (int)(u * (count - 2));
                                if (k < 0) k = 0;
                                if (k > count - 5) k = Math.Max(0, count - 5);
                                PointF[] seg = new PointF[4];
                                for (int q = 0; q < 4; q++) seg[q] = pts[Math.Min(count - 1, k + q)];
                                g.DrawLines(pen, seg);
                            }
                        }
                        // small direction arrow at lane end
                        PointF pe = pts[count - 1], pv = pts[count - 2];
                        DrawArrowHead(g, pv, pe, laneCol, 4.5f);
                        laneIndex++;
                    }
                }
            }

            // Exhaust flame behind the tail when thrusting in atmosphere.
            if (cur.Throttle > 0.02 && cur.ThrustN > 1000.0)
            {
                PointF tail = Map2(uMin, vMid);
                PointF ahead = Map2(uMin + 1.0, vMid);
                float fx = tail.X - ahead.X, fy = tail.Y - ahead.Y;
                float fl = (float)Math.Sqrt(fx * fx + fy * fy);
                if (fl > 0.01f)
                {
                    fx /= fl; fy /= fl;
                    float nx = -fy, ny = fx;
                    float len = (float)(18.0 + 42.0 * Clamp(cur.Throttle, 0.0, 1.0)) * (float)(scale / 11.0);
                    len = (float)Clamp(len, 14.0, 70.0) * (float)(0.92 + 0.08 * Math.Sin(phase * 37.0));
                    float w0 = (float)(Rm * scale * 0.55);
                    PointF[] outer = new PointF[]
                    {
                        new PointF(tail.X + nx * w0, tail.Y + ny * w0),
                        new PointF(tail.X + fx * len, tail.Y + fy * len),
                        new PointF(tail.X - nx * w0, tail.Y - ny * w0)
                    };
                    using (var b = new SolidBrush(Color.FromArgb(130, Amber))) g.FillPolygon(b, outer);
                    float w1 = w0 * 0.5f;
                    PointF[] inner = new PointF[]
                    {
                        new PointF(tail.X + nx * w1, tail.Y + ny * w1),
                        new PointF(tail.X + fx * len * 0.62f, tail.Y + fy * len * 0.62f),
                        new PointF(tail.X - nx * w1, tail.Y - ny * w1)
                    };
                    using (var b = new SolidBrush(Color.FromArgb(180, C(0xfff1b8)))) g.FillPolygon(b, inner);
                }
            }

            // Rocket silhouette (projected envelopes along the body Z-X plane).
            for (int pi = 0; pi < geo.Parts.Count; pi++)
            {
                GeoPart p = geo.Parts[pi];
                if (p.Hidden) continue;
                Color baseCol = PartDisplayColor(cur, geo, pi, p);
                double glow = PartThermalGlow(cur, geo, pi, p);
                Color fill = ScaleColor(baseCol, 0.78);
                if (glow > 0.0) fill = LerpColor(fill, C(0xffe6b8), 0.25 * glow);
                Color edge = ScaleColor(baseCol, 1.2);
                if (glow > 0.01)
                {
                    double gu0 = 1e9, gu1 = -1e9, gv0 = 1e9, gv1 = -1e9;
                    for (int i = 0; i < 8; i++)
                    {
                        V3 c = PartCorner(p, i);
                        double gu = c.Z, gv = aircraft ? c.X : -c.X;
                        if (gu < gu0) gu0 = gu; if (gu > gu1) gu1 = gu;
                        if (gv < gv0) gv0 = gv; if (gv > gv1) gv1 = gv;
                    }
                    PointF g0 = Map2(gu0, gv0), g1 = Map2(gu1, gv1);
                    int gx = (int)Math.Min(g0.X, g1.X), gy = (int)Math.Min(g0.Y, g1.Y);
                    int gw = (int)Math.Abs(g1.X - g0.X), gh = (int)Math.Abs(g1.Y - g0.Y);
                    for (int k = 0; k < 3; k++)
                    {
                        int pad = (int)((5 + 7 * k) * (0.7 + 0.5 * glow));
                        int alpha = (int)((72 - 18 * k) * glow);
                        if (alpha <= 2) continue;
                        using (var gb = new SolidBrush(Color.FromArgb(alpha, 0xff, 0x78, 0x32)))
                        {
                            g.FillEllipse(gb, gx - pad, gy - pad, gw + pad * 2, gh + pad * 2);
                        }
                    }
                }
                if (p.IsWing || !p.IsRound)
                {
                    double u0 = 1e9, u1 = -1e9, v0 = 1e9, v1 = -1e9;
                    for (int i = 0; i < 8; i++)
                    {
                        V3 c = PartCorner(p, i);
                        double u = c.Z, v = aircraft ? c.X : -c.X;
                        if (u < u0) u0 = u; if (u > u1) u1 = u;
                        if (v < v0) v0 = v; if (v > v1) v1 = v;
                    }
                    if (u1 - u0 < 0.02) { u0 -= 0.05; u1 += 0.05; }
                    if (v1 - v0 < 0.02) { v0 -= 0.05; v1 += 0.05; }
                    PointF[] poly = { Map2(u0, v0), Map2(u1, v0), Map2(u1, v1), Map2(u0, v1) };
                    using (var b = new SolidBrush(fill)) g.FillPolygon(b, poly);
                    using (var pen = new Pen(edge, 1.2f)) g.DrawPolygon(pen, poly);
                    RectangleF hb = PointsBounds(poly);
                    flowHits2D.Add(new FlowHitRect { Name = p.Name, Rect = hb });
                    DrawPartHitHighlight(g, hb, p.Name);
                }
                else
                {
                    V3 axis3 = RotateByQuat(new V3(0, 0, 1), p.QX, p.QY, p.QZ, p.QW);
                    double half = p.DZ * 0.5;
                    V3 bot3 = new V3(p.X, p.Y, p.Z) - axis3 * half;
                    V3 top3 = new V3(p.X, p.Y, p.Z) + axis3 * half;
                    double rBot = p.DX * 0.5;
                    double rTop = p.IsCone ? 0.025 : (p.TopDiameter > 0.0 ? p.TopDiameter * 0.5 : rBot);
                    PointF bc = Map2(bot3.Z, aircraft ? bot3.X : -bot3.X);
                    PointF tc = Map2(top3.Z, aircraft ? top3.X : -top3.X);
                    float ax = tc.X - bc.X, ay = tc.Y - bc.Y;
                    float alen = (float)Math.Sqrt(ax * ax + ay * ay);
                    if (alen < 1.2f)
                    {
                        float rr = (float)(rBot * scale);
                        using (var b = new SolidBrush(fill)) g.FillEllipse(b, bc.X - rr, bc.Y - rr, rr * 2, rr * 2);
                        using (var pen = new Pen(edge, 1.2f)) g.DrawEllipse(pen, bc.X - rr, bc.Y - rr, rr * 2, rr * 2);
                        RectangleF hb = new RectangleF(bc.X - rr, bc.Y - rr, rr * 2, rr * 2);
                        flowHits2D.Add(new FlowHitRect { Name = p.Name, Rect = hb });
                        DrawPartHitHighlight(g, hb, p.Name);
                    }
                    else
                    {
                        float nx = -ay / alen, ny = ax / alen;
                        float rb = (float)(rBot * scale), rt = (float)(rTop * scale);
                        PointF[] poly =
                        {
                            new PointF(bc.X + nx * rb, bc.Y + ny * rb), new PointF(tc.X + nx * rt, tc.Y + ny * rt),
                            new PointF(tc.X - nx * rt, tc.Y - ny * rt), new PointF(bc.X - nx * rb, bc.Y - ny * rb)
                        };
                        if (!p.IsCone && rb > 1.5f)
                        {
                            using (var b = new SolidBrush(fill)) g.FillEllipse(b, bc.X - rb, bc.Y - rb, rb * 2, rb * 2);
                        }
                        if (!p.IsCone && rt > 1.5f)
                        {
                            using (var b = new SolidBrush(fill)) g.FillEllipse(b, tc.X - rt, tc.Y - rt, rt * 2, rt * 2);
                        }
                        using (var b = new SolidBrush(fill)) g.FillPolygon(b, poly);
                        using (var pen = new Pen(edge, 1.25f))
                        {
                            if (!p.IsCone && rb > 1.5f) g.DrawEllipse(pen, bc.X - rb, bc.Y - rb, rb * 2, rb * 2);
                            if (!p.IsCone && rt > 1.5f) g.DrawEllipse(pen, tc.X - rt, tc.Y - rt, rt * 2, rt * 2);
                            g.DrawLine(pen, poly[0], poly[1]);
                            g.DrawLine(pen, poly[2], poly[3]);
                        }
                        using (var pen = new Pen(Color.FromArgb(70, 235, 246, 255), 1.1f))
                        {
                            g.DrawLine(pen, new PointF(bc.X + nx * rb * 0.42f, bc.Y + ny * rb * 0.42f), new PointF(tc.X + nx * rt * 0.42f, tc.Y + ny * rt * 0.42f));
                        }
                        RectangleF hb = RectangleF.FromLTRB(
                            Math.Min(bc.X - rb, tc.X - rt), Math.Min(bc.Y - rb, tc.Y - rt),
                            Math.Max(bc.X + rb, tc.X + rt), Math.Max(bc.Y + rb, tc.Y + rt));
                        flowHits2D.Add(new FlowHitRect { Name = p.Name, Rect = hb });
                        DrawPartHitHighlight(g, hb, p.Name);
                    }
                }
            }

            // Markers, flow/attitude vectors and force arrows.
            PointF comPx = Map2(geo.ComZ, aircraft ? geo.ComX : -geo.ComX);
            PointF cpPx = Map2(cur.CpZ, aircraft ? cur.CpX : -cur.CpX);
            double vdx = -e1x, vdy = -e1y; // velocity direction in body 2D
            // Real force directions (LastAero.DragDirLocal/LiftDirLocal) projected onto Z-X,
            // falling back to the airflow-relative construction for legacy rows.
            double dsx = e1x, dsy = -e1y;
            double lsx = -e1y, lsy = -e1x;
            if (cur.HasVectors)
            {
                double dl = Math.Sqrt(cur.DragDirZ * cur.DragDirZ + cur.DragDirX * cur.DragDirX);
                if (dl > 0.05) { dsx = cur.DragDirZ / dl; dsy = (aircraft ? -1.0 : 1.0) * cur.DragDirX / dl; }
                double ll = Math.Sqrt(cur.LiftDirZ * cur.LiftDirZ + cur.LiftDirX * cur.LiftDirX);
                if (ll > 0.05) { lsx = cur.LiftDirZ / ll; lsy = (aircraft ? -1.0 : 1.0) * cur.LiftDirX / ll; }
            }
            double fRef = Math.Max(Math.Max(cur.DragN, cur.LiftN), Math.Max(cur.ThrustN, 1.0));
            double maxArm = Clamp(Rm * scale * 3.4, 40.0, 80.0);
            var usedTags = new List<Rectangle>();
            bool bVel = cur.Speed > 0.5;

            // Velocity arrow (flight path) from COM.
            if (bVel)
            {
                float vLen = 60f;
                PointF vTip = new PointF(comPx.X + (float)(vdx * vLen), comPx.Y - (float)(vdy * vLen));
                using (var pen = new Pen(Blue, 1.6f)) { pen.DashStyle = DashStyle.Dash; g.DrawLine(pen, comPx, vTip); }
                DrawArrow2D(g, comPx, vTip, Blue, 1.8f);
                PlaceTag(g, "V", vTip.X + 4, vTip.Y - 16, Blue, canvas, usedTags);
            }
            // Drag arrow from CP along the real drag direction.
            if (cur.DragN > 1.0)
            {
                float dLen = (float)(10.0 + maxArm * Math.Sqrt(cur.DragN / fRef));
                PointF dTip = new PointF(cpPx.X + (float)(dsx * dLen), cpPx.Y + (float)(dsy * dLen));
                DrawArrow2D(g, cpPx, dTip, Amber, 2.3f);
                PlaceTag(g, "D", dTip.X - 6, dTip.Y - 8, Amber, canvas, usedTags);
            }
            // Lift arrow from CP along the real lift direction.
            if (cur.LiftN > 1.0)
            {
                float lLen = (float)(10.0 + maxArm * Math.Sqrt(cur.LiftN / fRef));
                PointF lTip = new PointF(cpPx.X + (float)(lsx * lLen), cpPx.Y + (float)(lsy * lLen));
                DrawArrow2D(g, cpPx, lTip, Mint, 2.3f);
                PlaceTag(g, "L", lTip.X - 6, lTip.Y - 8, Mint, canvas, usedTags);
            }
            // Thrust arrow along body +Z from the tail.
            if (cur.ThrustN > 1.0)
            {
                PointF tFrom = Map2(0.5 * (uMin + uMax) - 0.35 * L, vMid);
                float tLen = (float)(10.0 + maxArm * Math.Sqrt(cur.ThrustN / fRef));
                PointF tTip = new PointF(tFrom.X + tLen, tFrom.Y);
                DrawArrow2D(g, tFrom, tTip, Purple, 2.3f);
                PlaceTag(g, "T", tTip.X + 2, tTip.Y - 18, Purple, canvas, usedTags);
            }

            // CP diamond and COM cross.
            using (var pen = new Pen(Blue, 2f))
            {
                PointF[] dia = { new PointF(cpPx.X, cpPx.Y - 6), new PointF(cpPx.X + 6, cpPx.Y), new PointF(cpPx.X, cpPx.Y + 6), new PointF(cpPx.X - 6, cpPx.Y) };
                using (var b = new SolidBrush(Color.FromArgb(160, Blue))) g.FillPolygon(b, dia);
                g.DrawPolygon(pen, dia);
            }
            using (var pen = new Pen(Amber, 2.2f))
            {
                g.DrawLine(pen, comPx.X - 5, comPx.Y, comPx.X + 5, comPx.Y);
                g.DrawLine(pen, comPx.X, comPx.Y - 5, comPx.X, comPx.Y + 5);
            }
            PlaceTag(g, "COM", comPx.X + 8, comPx.Y + 6, Amber, canvas, usedTags);
            PlaceTag(g, "CP", cpPx.X + 8, cpPx.Y - 8, Blue, canvas, usedTags);

            // COMP LOADS: per airframe component / hull force vectors in the side view.
            if (colorMode == 2 && cur.AircraftCompNames.Length > 0
                && cur.AircraftCompForcesN.Length == cur.AircraftCompNames.Length)
            {
                double maxComp = MaxAircraftCompForce(cur);
                int cn = cur.AircraftCompNames.Length;
                int[] compOrder = new int[cn];
                for (int i = 0; i < cn; i++) compOrder[i] = i;
                Array.Sort(compOrder, delegate(int a, int b)
                {
                    return cur.AircraftCompForcesN[b].Length().CompareTo(cur.AircraftCompForcesN[a].Length());
                });
                for (int rank = 0; rank < cn; rank++)
                {
                    int i = compOrder[rank];
                    double mag = cur.AircraftCompForcesN[i].Length();
                    if (mag < 1.0e-3) continue;
                    V3 cpnt = i < cur.AircraftCompPointsM.Length ? cur.AircraftCompPointsM[i] : new V3(0, 0, 0);
                    PointF from = Map2(cpnt.Z, aircraft ? cpnt.X : -cpnt.X);
                    V3 f = cur.AircraftCompForcesN[i];
                    double fu = f.Z;
                    double fv = aircraft ? f.X : -f.X;
                    double fl = Math.Sqrt(fu * fu + fv * fv);
                    if (fl < 1.0e-6) continue;
                    float lenPx = (float)(10.0 + maxArm * 0.5 * Math.Sqrt(mag / maxComp));
                    PointF tip = new PointF(from.X + (float)(fu / fl * lenPx), from.Y - (float)(fv / fl * lenPx));
                    Color col = LoadHeatColor(mag / maxComp);
                    DrawArrow2D(g, from, tip, col, 1.6f);
                    if (rank < 5)
                    {
                        PlaceTag(g, cur.AircraftCompNames[i] + " " + FmtForceShort(mag),
                            tip.X + 4, tip.Y - 14, col, canvas, usedTags);
                    }
                }
            }
            // CP-COM stability interval (instantaneous centre-of-pressure offset).
            double cpDzM, cpDrM, cpDzD;
            if (CpComMetrics(cur, out cpDzM, out cpDrM, out cpDzD))
            {
                using (var pen = new Pen(Color.FromArgb(150, Mint), 1.4f)) { pen.DashStyle = DashStyle.Dash; g.DrawLine(pen, comPx, cpPx); }
                string stab = "CP-COM " + FmtSigned(cpDzD, "+0.00;-0.00") + " D";
                PlaceTag(g, stab, 0.5f * (comPx.X + cpPx.X) + 6, 0.5f * (comPx.Y + cpPx.Y) - 14, cpDzD >= -1e-6 ? Mint : Amber, canvas, usedTags);
            }

            // AoA arc at COM between body +Z and the velocity vector.
            if (bVel && (cur.AoaDeg > 0.15 || cur.AoaDeg < -0.15))
            {
                float vAng = (float)(Math.Atan2(-vdy, vdx) * 180.0 / Math.PI);
                float rad = 34f;
                using (var pen = new Pen(Mint, 1.6f))
                {
                    g.DrawArc(pen, comPx.X - rad, comPx.Y - rad, rad * 2, rad * 2, 0f, vAng);
                }
                double mid = vAng * 0.5 * Math.PI / 180.0;
                float tx = (float)(comPx.X + (rad + 8) * Math.Cos(mid));
                float ty = (float)(comPx.Y + (rad + 8) * Math.Sin(mid)) - 8;
                PlaceTag(g, "AoA " + FmtSigned(cur.AoaDeg, "0.0") + "\u00B0", tx, ty, Mint, canvas, usedTags);
            }

            // Canvas corner captions / readout.
            Label(g, "GEOMETRIC FLOW GUIDE  \u00B7  NOT CFD", canvas.X + 8, canvas.Bottom - 18, canvas.Width - 16, WithAlpha(Muted, 150), 9.5f);
            int roRight = canvas.Right - 8;
            if (cur.ThrustN > 1.0) roRight = DrawRightText(g, "THRUST " + FmtForceShort(cur.ThrustN), roRight, canvas.Y + 6, Purple, 9.5f, true);
            if (cur.LiftN > 1.0) roRight = DrawRightText(g, "LIFT " + FmtForceShort(cur.LiftN), roRight, canvas.Y + 6, Mint, 9.5f, true);
            if (cur.DragN > 1.0) roRight = DrawRightText(g, "DRAG " + FmtForceShort(cur.DragN), roRight, canvas.Y + 6, Amber, 9.5f, true);
            if (bVel) roRight = DrawRightText(g, "V " + cur.Speed.ToString("0.0", Inv) + " m/s", roRight, canvas.Y + 6, Blue, 9.5f, true);
            string modeTag = colorMode == 0 ? "TEMP HEAT" : (colorMode == 1 ? "LOAD HEAT" : "COMP LOADS");
            Color modeCol = colorMode == 0 ? Amber : (colorMode == 1 ? Purple : Mint);
            DrawRightText(g, modeTag + "  \u00B7  \u03C9 " + cur.OmegaX.ToString("+0.000;-0.000;0.000", Inv) + " " +
                cur.OmegaY.ToString("+0.000;-0.000;0.000", Inv) + " " + cur.OmegaZ.ToString("+0.000;-0.000;0.000", Inv) + " rad/s",
                canvas.Right - 8, canvas.Y + 22, modeCol, 9.5f, true);
            if (!bFlow)
            {
                string note = cur.QPa <= 0.5 && cur.Mach < 0.05 ? "VACUUM \u00B7 NO STREAMLINES" : "LOW SPEED \u00B7 STREAMLINES OFF";
                Label(g, note, canvas.X + 8, canvas.Y + 6, 230, Amber, 9.5f, true);
            }
            g.Restore(stCanvas);

            // Footer.
            int footY = canvas.Bottom + 8;
            Label(g, "M " + cur.Mach.ToString("0.000", Inv) + "    q " + (cur.QPa / 1000.0).ToString("0.00", Inv) + " kPa    AoA " + FmtSigned(cur.AoaDeg, "0.00") + "\u00B0    Slip " + FmtSigned(cur.SlipDeg, "0.00") + "\u00B0",
                r.X + 14, footY, r.Width - 28, Ink, 11.5f, true);
            footY += 20;
            string sideViewTag = aircraft ? "AIRCRAFT SIDE VIEW (NOSE +Z / UP +X)" : "SIDE VIEW (Z\u2013X)";
            Label(g, sideViewTag + "  \u00B7  \u6C14\u6D41\u6309\u6765\u6D41\u65B9\u5411\u7ED5\u6295\u5F71\u8F6E\u5ED3\u504F\u8F6C\uFF0C\u4E0D\u662F CFD", r.X + 14, footY, r.Width - 28, Muted, 10f);
            footY += 18;
            int legX = r.X + 14;
            legX = LegendDot(g, "V", Blue, legX, footY);
            legX = LegendDot(g, "DRAG", Amber, legX, footY);
            legX = LegendDot(g, "LIFT", Mint, legX, footY);
            legX = LegendDot(g, "THRUST", Purple, legX, footY);
            legX = LegendDot(g, "CP", Blue, legX, footY);
            legX = LegendDot(g, "COM", Amber, legX, footY);
        }

        void DrawArrowHead(Graphics g, PointF from, PointF to, Color color, float size)
        {
            double dx = to.X - from.X, dy = to.Y - from.Y;
            double len = Math.Sqrt(dx * dx + dy * dy);
            if (len < 1e-3) return;
            double ux = dx / len, uy = dy / len;
            PointF p1 = new PointF((float)(to.X - ux * size - uy * size * 0.6), (float)(to.Y - uy * size + ux * size * 0.6));
            PointF p2 = new PointF((float)(to.X - ux * size + uy * size * 0.6), (float)(to.Y - uy * size - ux * size * 0.6));
            using (var br = new SolidBrush(color)) g.FillPolygon(br, new PointF[] { to, p1, p2 });
        }

        int LegendDot(Graphics g, string text, Color color, int x, int y)
        {
            Box(g, color, x, y + 4, 7, 7);
            Label(g, text, x + 11, y, 70, Muted, 10f, true);
            return x + 12 + TextWidth(g, text, 10f, true) + 8;
        }

        static RectangleF PointsBounds(PointF[] pts)
        {
            if (pts == null || pts.Length == 0) return RectangleF.Empty;
            float x0 = float.MaxValue, y0 = float.MaxValue, x1 = float.MinValue, y1 = float.MinValue;
            foreach (PointF p in pts)
            {
                if (p.X < x0) x0 = p.X; if (p.X > x1) x1 = p.X;
                if (p.Y < y0) y0 = p.Y; if (p.Y > y1) y1 = p.Y;
            }
            return RectangleF.FromLTRB(x0, y0, x1, y1);
        }

        static bool PointInPoly(Point p, PointF[] poly)
        {
            if (poly == null || poly.Length < 3) return false;
            bool inside = false;
            for (int i = 0, j = poly.Length - 1; i < poly.Length; j = i++)
            {
                float xi = poly[i].X, yi = poly[i].Y, xj = poly[j].X, yj = poly[j].Y;
                bool hit = ((yi > p.Y) != (yj > p.Y)) && (p.X < (xj - xi) * (p.Y - yi) / (yj - yi) + xi);
                if (hit) inside = !inside;
            }
            return inside;
        }

        void DrawPartHitHighlight(Graphics g, RectangleF b, string name)
        {
            bool sel = !string.IsNullOrEmpty(selectedPartName) && name == selectedPartName;
            bool hov = !sel && !string.IsNullOrEmpty(hoverPartName) && name == hoverPartName;
            if (!sel && !hov) return;
            RectangleF rr = RectangleF.Inflate(b, 3f, 3f);
            using (var pen = new Pen(sel ? Mint : Ink, sel ? 2.2f : 1.4f))
            {
                if (hov) pen.DashStyle = DashStyle.Dash;
                g.DrawRectangle(pen, rr.X, rr.Y, rr.Width, rr.Height);
            }
        }

        // Resolve the part under a mouse point from the last painted hit geometry.
        string PartAtPoint(Point p)
        {
            Rectangle card;
            if (!string.IsNullOrEmpty(selectedPartName) && hits.TryGetValue("part_card", out card) && card.Contains(p)) return "";
            if (viewMode == 1)
            {
                if (flow2dRect.Contains(p) && flowHits2D.Count > 0)
                {
                    for (int i = flowHits2D.Count - 1; i >= 0; i--)
                    {
                        if (flowHits2D[i].Rect.Contains(p.X, p.Y)) return flowHits2D[i].Name;
                    }
                }
                Rectangle r3;
                if (hits.TryGetValue("flow3d", out r3) && r3.Contains(p))
                {
                    for (int i = flowHits3D.Count - 1; i >= 0; i--)
                    {
                        if (PointInPoly(p, flowHits3D[i].Poly)) return flowHits3D[i].Name;
                    }
                }
            }
            else if (viewMode == 2)
            {
                int row = PartRowAt(p);
                if (row >= 0) return PartRowHits[row].Name;
            }
            return "";
        }

        // ---------------------------------------------------- flow 3D

        void AddPolygonFace(List<Face3> faces, Face3 f, GeoPart p, V3 a, V3 b, V3 c, Color baseCol)
        {
            f.PartName = p != null ? p.Name : "";
            f.BaseColor = baseCol;
            f.Cam.Add(a); f.Cam.Add(b); f.Cam.Add(c);
            faces.Add(f);
        }

        void AddBoxFaces(List<Face3> faces, GeoPart p, Color baseCol, Func<V3, V3> toCam, V3 bodyPivot, AeroSample attitude)
        {
            V3[] c = new V3[8];
            for (int i = 0; i < 8; i++)
            {
                c[i] = toCam(PartCornerWorld(p, i, bodyPivot, attitude));
            }
            int[][] quads =
            {
                new int[] { 0, 4, 6, 2 }, new int[] { 1, 3, 7, 5 },
                new int[] { 0, 1, 5, 4 }, new int[] { 2, 6, 7, 3 },
                new int[] { 0, 2, 3, 1 }, new int[] { 4, 5, 7, 6 }
            };
            foreach (int[] q in quads)
            {
                Face3 f = new Face3();
                f.PartName = p.Name;
                f.BaseColor = baseCol;
                f.Cam.Add(c[q[0]]); f.Cam.Add(c[q[1]]); f.Cam.Add(c[q[2]]); f.Cam.Add(c[q[3]]);
                faces.Add(f);
            }
        }

        void AddPrismFaces(List<Face3> faces, GeoPart p, Color baseCol, Func<V3, V3> toCam, V3 bodyPivot, AeroSample attitude)
        {
            int n = 12;
            double rB = p.DX * 0.5;
            double rT = p.IsCone ? 0.02 : (p.TopDiameter > 0.0 ? p.TopDiameter * 0.5 : rB);
            V3[] bot = new V3[n];
            V3[] top = new V3[n];
            for (int i = 0; i < n; i++)
            {
                double a = i * 2.0 * Math.PI / n;
                double ca = Math.Cos(a), sa = Math.Sin(a);
                V3 lb = new V3(rB * ca, rB * sa, -p.DZ * 0.5);
                V3 lt = new V3(rT * ca, rT * sa, p.DZ * 0.5);
                V3 wb = AttWorldPoint(RotateByQuat(lb, p.QX, p.QY, p.QZ, p.QW) + new V3(p.X, p.Y, p.Z), bodyPivot, attitude);
                V3 wt = AttWorldPoint(RotateByQuat(lt, p.QX, p.QY, p.QZ, p.QW) + new V3(p.X, p.Y, p.Z), bodyPivot, attitude);
                bot[i] = toCam(wb);
                top[i] = toCam(wt);
            }
            for (int i = 0; i < n; i++)
            {
                int j = (i + 1) % n;
                Face3 f = new Face3();
                f.PartName = p.Name;
                f.BaseColor = baseCol;
                f.Cam.Add(bot[i]); f.Cam.Add(bot[j]); f.Cam.Add(top[j]); f.Cam.Add(top[i]);
                faces.Add(f);
            }
            Face3 fBottom = new Face3();
            fBottom.PartName = p.Name;
            fBottom.BaseColor = ScaleColor(baseCol, 0.85);
            for (int i = n - 1; i >= 0; i--) fBottom.Cam.Add(bot[i]);
            faces.Add(fBottom);
            if (rT > 0.04)
            {
                Face3 fTop = new Face3();
                fTop.PartName = p.Name;
                fTop.BaseColor = ScaleColor(baseCol, 1.08);
                for (int i = 0; i < n; i++) fTop.Cam.Add(top[i]);
                faces.Add(fTop);
            }
        }

        void PaintFlow3D(Graphics g, Rectangle r)
        {
            Box(g, Card, r);
            Label(g, "FLOW 3D  /  \u706B\u7BAD\u6C14\u6D41\uFF08\u53EF\u62D6\u52A8\u65CB\u8F6C\uFF09", r.X + 14, r.Y + 10, r.Width - 190, Ink, 13f, true);
            AeroSample cur = CurSample();
            Color regCol;
            string reg = Regime(out regCol);
            // Header buttons: AUTO and RESET.
            Rectangle resetRect = new Rectangle(r.Right - 14 - 50, r.Y + 9, 50, 22);
            Rectangle autoRect = new Rectangle(resetRect.X - 6 - 44, r.Y + 9, 44, 22);
            hits["orbit_reset"] = resetRect;
            hits["orbit_auto"] = autoRect;
            DrawMiniButton(g, "orbit_reset", resetRect, "RESET", Blue, false);
            DrawMiniButton(g, "orbit_auto", autoRect, "AUTO", Mint, autoOrbit);
            if (cur != null && reg.Length > 0 && autoRect.X - 10 - (TextWidth(g, reg, 9.5f, true) + 16) > r.X + 180)
            {
                int ptw = TextWidth(g, reg, 9.5f, true);
                Rectangle pr = new Rectangle(autoRect.X - 8 - (ptw + 16), r.Y + 10, ptw + 16, 20);
                RoundRect(g, Color.FromArgb(40, regCol), Color.FromArgb(120, regCol), pr, 4);
                Label(g, reg, pr.X + 8, pr.Y + 4, ptw + 2, regCol, 9.5f, true);
            }

            Rectangle canvas = new Rectangle(r.X + 10, r.Y + 38, r.Width - 20, r.Height - 38 - 58);
            hits["flow3d"] = canvas;
            flowHits3D.Clear();
            using (var lg = new LinearGradientBrush(new Rectangle(canvas.X, canvas.Y, canvas.Width, canvas.Height), C(0x101d2e), C(0x0a121d), 90f))
            {
                g.FillRectangle(lg, canvas);
            }
            using (var pen = new Pen(Line, 1f)) g.DrawRectangle(pen, canvas.X, canvas.Y, canvas.Width - 1, canvas.Height - 1);
            // Turntable rings under the model.
            using (var pen = new Pen(Color.FromArgb(110, Line), 1.2f))
            {
                g.DrawEllipse(pen, canvas.X + canvas.Width * 0.20f, canvas.Y + canvas.Height * 0.80f, canvas.Width * 0.60f, canvas.Height * 0.085f);
            }
            using (var pen = new Pen(Color.FromArgb(70, Line), 1.0f))
            {
                g.DrawEllipse(pen, canvas.X + canvas.Width * 0.28f, canvas.Y + canvas.Height * 0.825f, canvas.Width * 0.44f, canvas.Height * 0.058f);
            }
            if (cur == null || currentGeometry == null)
            {
                EmptyChart(g, new Rectangle(canvas.X + 20, canvas.Y + canvas.Height / 2 - 12, canvas.Width - 40, 24));
                return;
            }
            GeometryBlock geo = currentGeometry;
            bool aircraft = geo.IsAircraft;
            V3 bodyCenter = new V3(0.5 * (geo.MinX + geo.MaxX), 0.5 * (geo.MinY + geo.MaxY), 0.5 * (geo.MinZ + geo.MaxZ));
            V3 center = bodyCenter;
            // Aircraft parts are authored +X up / +Z nose; display them upright and
            // horizontal in the monitor's +Z-up render frame (D * attitude * body).
            V3 centerDisp = aircraft ? AircraftDisplayVec(bodyCenter) : bodyCenter;
            double yaw = orbitYaw, pitch = orbitPitch;
            double cyaw = Math.Cos(yaw), syaw = Math.Sin(yaw), cpit = Math.Cos(pitch), spit = Math.Sin(pitch);
            double halfLen = 0.5 * (geo.MaxZ - geo.MinZ) + geo.MaxR;
            double rad = Math.Max(0.6, Math.Sqrt(halfLen * halfLen + geo.MaxR * geo.MaxR));
            double camDist = rad * 3.0 + 0.25;
            double targetHalf = Math.Min(canvas.Width * 0.86, canvas.Height) * 0.56;
            double focal = targetHalf * (camDist - rad) / rad;
            double ccx = canvas.X + canvas.Width * 0.5, ccy = canvas.Y + canvas.Height * 0.5;
            Func<V3, V3> ToCam = delegate(V3 b)
            {
                V3 pb = aircraft ? AircraftDisplayVec(b) : b;
                V3 p = pb - centerDisp;
                double x0 = p.X, y0 = p.Z, z0 = -p.Y;
                double x1 = x0 * cyaw + z0 * syaw;
                double z1 = -x0 * syaw + z0 * cyaw;
                double y1 = y0 * cpit - z1 * spit;
                double z2 = y0 * spit + z1 * cpit;
                return new V3(x1, y1, z2);
            };
            Func<V3, PointF> Project = delegate(V3 cam)
            {
                double denom = camDist - cam.Z;
                if (denom < 0.25) denom = 0.25;
                double k = focal / denom;
                return new PointF((float)(ccx + cam.X * k), (float)(ccy - cam.Y * k));
            };

            double phase = Environment.TickCount * 0.001;
            // Real attitude rotates the hull while the airflow stays expressed in the
            // render frame: flow_render = Q_body_to_render * flow_body.
            V3 flowBody = AirflowDirBody(cur);
            V3 flow = AttVec(flowBody, cur).Normalized();
            V3 upRef = Math.Abs(flow.Z) > 0.9 ? new V3(1, 0, 0) : new V3(0, 0, 1);
            V3 U = flow.Cross(upRef).Normalized();
            V3 W = flow.Cross(U).Normalized();
            double R = geo.MaxR;
            bool bFlow = cur.QPa > 0.5 && cur.Speed > 0.05;
            double sep = Clamp((Math.Abs(cur.AoaDeg) - 12.0) / 55.0, 0.0, 1.0);

            // Projected extents along the render-frame airflow for slices, shock apex and wake.
            double minProj = 1e9, maxProj = -1e9, tipProj = 1e9;
            V3 tipWorld = center;
            foreach (GeoPart p in geo.Parts)
            {
                if (p.Hidden) continue;
                for (int i = 0; i < 8; i++)
                {
                    V3 wc = PartCornerWorld(p, i, bodyCenter, cur);
                    double pr = (wc - center).Dot(flow);
                    if (pr < minProj) minProj = pr;
                    if (pr > maxProj) maxProj = pr;
                    if (pr < tipProj) { tipProj = pr; tipWorld = wc; }
                }
            }
            if (maxProj < minProj) { minProj = -0.1; maxProj = 0.1; }
            double L = Math.Max(maxProj - minProj, 0.2);

            // Slices along the airflow direction for the hull profile radius.
            var sliceS = new List<double>();
            var sliceR = new List<double>();
            int slices = 44;
            for (int i = 0; i <= slices; i++)
            {
                double sVal = minProj + (maxProj - minProj) * i / slices;
                double rr = 0.0;
                foreach (GeoPart p in geo.Parts)
                {
                    if (p.Hidden) continue;
                    if (p.IsWing) continue;
                    if (p.IsComponent && (p.ComponentKind == 3 || p.ComponentKind == 4)) continue;
                    double minPs = 1e9, maxPs = -1e9;
                    for (int k = 0; k < 8; k++)
                    {
                        double pr = (PartCornerWorld(p, k, bodyCenter, cur) - center).Dot(flow);
                        if (pr < minPs) minPs = pr;
                        if (pr > maxPs) maxPs = pr;
                    }
                    if (sVal >= minPs - 0.06 && sVal <= maxPs + 0.06) rr = Math.Max(rr, Math.Max(p.DX, p.DY) * 0.5);
                }
                sliceS.Add(sVal);
                sliceR.Add(rr);
            }
            double sUp = minProj - (R * 4.0 + 0.4);
            double sDown = maxProj + (R * 5.0 + 0.6);
            double sTail = maxProj + 0.2;
            double depthSplit = R * 0.55;

            // Build 3D streamlines.
            double[] ringMult = { 0.55, 1.05, 1.65, 2.4, 3.3 };
            int laneCount = ringMult.Length * 8;
            int nPts = 28;
            var lanesScr = new List<PointF[]>();
            var lanesZ = new List<double[]>();
            var lanesPush = new List<double[]>();
            var laneSeed = new List<double>();
            if (bFlow)
            {
                int li = 0;
                for (int ri = 0; ri < ringMult.Length; ri++)
                {
                    for (int ai = 0; ai < 8; ai++)
                    {
                        double theta = ai * Math.PI / 4.0 + (ri % 2) * (Math.PI / 8.0);
                        double r0 = ringMult[ri] * (R + 0.25);
                        V3 radial = (U * Math.Cos(theta) + W * Math.Sin(theta));
                        V3 tang = (U * -Math.Sin(theta) + W * Math.Cos(theta));
                        PointF[] spts = new PointF[nPts];
                        double[] zs = new double[nPts];
                        double[] pushes = new double[nPts];
                        for (int k = 0; k < nPts; k++)
                        {
                            double s = sUp + (sDown - sUp) * k / (nPts - 1);
                            double push = 0.0;
                            for (int q = 0; q < sliceS.Count; q++)
                            {
                                double gap = Math.Abs(s - sliceS[q]);
                                double w = Math.Max(0.55 * R, sliceR[q] * 1.8);
                                double val = (sliceR[q] + 0.05 * R) * Math.Exp(-(gap * gap) / (w * w));
                                if (val > push) push = val;
                            }
                            V3 rel = flow * s + radial * (r0 + push * 1.02);
                            if (s > sTail)
                            {
                                double ramp = Math.Min(1.0, (s - sTail) / (2.2 * R));
                                rel = rel + radial * (sep * R * 0.30 * ramp);
                                rel = rel + tang * (sep * R * 0.42 * ramp * Math.Sin((s - sTail) / (0.85 * R) - phase * 2.4 + theta * 2.0 + r0));
                            }
                            V3 cam = ToCam(center + rel);
                            zs[k] = cam.Z;
                            pushes[k] = push;
                            spts[k] = Project(cam);
                        }
                        lanesScr.Add(spts);
                        lanesZ.Add(zs);
                        lanesPush.Add(pushes);
                        laneSeed.Add(0.173 * li + 0.29 * ((li * 5) % 7) / 7.0);
                        li++;
                    }
                }
            }
            double speedFrac = 0.22 + 0.20 * Clamp(cur.Mach, 0.0, 5.0);
            DrawFlow3DLanes(g, lanesScr, lanesZ, lanesPush, laneSeed, 0, depthSplit, phase, speedFrac, R);

            // Shock cone lines for supersonic flow (3D guide).
            if (bFlow && cur.Mach >= 1.05)
            {
                double mu = Math.Asin(Clamp(1.0 / cur.Mach, 0.0, 1.0));
                PointF tipPx = Project(ToCam(tipWorld));
                double coneLen = (L * 0.9 + R * 2.0);
                using (var pen = new Pen(Color.FromArgb(85, Amber), 1.1f))
                {
                    pen.DashStyle = DashStyle.Dash;
                    for (int ai = 0; ai < 8; ai++)
                    {
                        double phi = ai * Math.PI / 4.0;
                        V3 dir = flow * Math.Cos(mu) + (U * Math.Cos(phi) + W * Math.Sin(phi)) * Math.Sin(mu);
                        PointF endPx = Project(ToCam(tipWorld + dir * coneLen));
                        g.DrawLine(pen, tipPx, endPx);
                    }
                }
            }

            // Build rocket faces in the integrated attitude frame.
            var faces = new List<Face3>();
            for (int pi = 0; pi < geo.Parts.Count; pi++)
            {
                GeoPart p = geo.Parts[pi];
                if (p.Hidden) continue;
                Color baseCol = PartDisplayColor(cur, geo, pi, p);
                double glow = PartThermalGlow(cur, geo, pi, p);
                Color faceBase = glow > 0.01 ? LerpColor(baseCol, C(0xffe6b8), 0.22 * glow) : baseCol;
                if (glow > 0.01)
                {
                    float gx0 = float.MaxValue, gy0 = float.MaxValue, gx1 = float.MinValue, gy1 = float.MinValue;
                    for (int k = 0; k < 8; k++)
                    {
                        PointF sp = Project(ToCam(PartCornerWorld(p, k, bodyCenter, cur)));
                        if (sp.X < gx0) gx0 = sp.X; if (sp.Y < gy0) gy0 = sp.Y;
                        if (sp.X > gx1) gx1 = sp.X; if (sp.Y > gy1) gy1 = sp.Y;
                    }
                    float gw = gx1 - gx0, gh = gy1 - gy0;
                    for (int k = 0; k < 3; k++)
                    {
                        float pad = (float)((5 + 7 * k) * (0.7 + 0.5 * glow));
                        int alpha = (int)((72 - 18 * k) * glow);
                        if (alpha <= 2) continue;
                        using (var gb = new SolidBrush(Color.FromArgb(alpha, 0xff, 0x78, 0x32)))
                        {
                            g.FillEllipse(gb, gx0 - pad, gy0 - pad, gw + pad * 2, gh + pad * 2);
                        }
                    }
                }
                if (p.IsWing || !p.IsRound) AddBoxFaces(faces, p, faceBase, ToCam, bodyCenter, cur);
                else AddPrismFaces(faces, p, faceBase, ToCam, bodyCenter, cur);
            }
            V3 light = new V3(0.35, 0.78, 0.52).Normalized();
            foreach (Face3 f in faces)
            {
                double zsum = 0.0;
                foreach (V3 v in f.Cam) { f.Scr.Add(Project(v)); zsum += v.Z; }
                f.Depth = zsum / Math.Max(1, f.Cam.Count);
                V3 n = new V3(0, 0, 0);
                if (f.Cam.Count >= 3)
                {
                    n = (f.Cam[1] - f.Cam[0]).Cross(f.Cam[2] - f.Cam[0]).Normalized();
                }
                double lit = Math.Abs(n.Dot(light));
                double intensity = 0.42 + 0.68 * lit;
                f.Fill = ScaleColor(f.BaseColor, intensity);
                f.Edge = WithAlpha(ScaleColor(f.BaseColor, Math.Min(1.45, intensity + 0.3)), 150);
            }
            faces.Sort(delegate(Face3 a, Face3 b) { return a.Depth.CompareTo(b.Depth); });
            foreach (Face3 f in faces)
            {
                if (f.Scr.Count < 3) continue;
                bool sel = !string.IsNullOrEmpty(selectedPartName) && f.PartName == selectedPartName;
                bool hov = !sel && !string.IsNullOrEmpty(hoverPartName) && f.PartName == hoverPartName;
                Color fill = sel ? LerpColor(f.Fill, Mint, 0.22) : (hov ? LerpColor(f.Fill, Ink, 0.16) : f.Fill);
                using (var b = new SolidBrush(fill)) g.FillPolygon(b, f.Scr.ToArray());
                using (var pen = sel ? new Pen(Mint, 2.0f) : (hov ? new Pen(Ink, 1.4f) : new Pen(f.Edge, 0.9f)))
                {
                    g.DrawPolygon(pen, f.Scr.ToArray());
                }
                flowHits3D.Add(new FlowHitPoly { Name = f.PartName, Poly = f.Scr.ToArray() });
            }

            // Near streamlines drawn over the rocket.
            DrawFlow3DLanes(g, lanesScr, lanesZ, lanesPush, laneSeed, 1, depthSplit, phase, speedFrac, R);

            // CP / COM markers in the rotated attitude frame.
            var usedTags = new List<Rectangle>();
            V3 noseWorld = AttVec(new V3(0, 0, 1), cur).Normalized();
            V3 comWorld = AttWorldPoint(new V3(geo.ComX, geo.ComY, geo.ComZ), bodyCenter, cur);
            V3 cpWorld = AttWorldPoint(new V3(cur.CpX, cur.CpY, cur.CpZ), bodyCenter, cur);
            PointF comPx = Project(ToCam(comWorld));
            PointF cpPx = Project(ToCam(cpWorld));
            bool hasCp = Math.Abs(cur.CpX) > 1e-9 || Math.Abs(cur.CpY) > 1e-9 || Math.Abs(cur.CpZ) > 1e-9;
            using (var pen = new Pen(Amber, 2.2f))
            {
                g.DrawLine(pen, comPx.X - 5, comPx.Y, comPx.X + 5, comPx.Y);
                g.DrawLine(pen, comPx.X, comPx.Y - 5, comPx.X, comPx.Y + 5);
            }
            if (hasCp)
            {
                PointF[] dia = { new PointF(cpPx.X, cpPx.Y - 6), new PointF(cpPx.X + 6, cpPx.Y), new PointF(cpPx.X, cpPx.Y + 6), new PointF(cpPx.X - 6, cpPx.Y) };
                using (var b = new SolidBrush(Color.FromArgb(170, Blue))) g.FillPolygon(b, dia);
                using (var pen = new Pen(Blue, 1.8f)) g.DrawPolygon(pen, dia);
            }
            PlaceTag(g, "COM", comPx.X + 8, comPx.Y + 6, Amber, canvas, usedTags);
            if (hasCp) PlaceTag(g, "CP", cpPx.X + 8, cpPx.Y - 8, Blue, canvas, usedTags);
            double cp3DzM, cp3DrM, cp3DzD;
            if (hasCp && CpComMetrics(cur, out cp3DzM, out cp3DrM, out cp3DzD))
            {
                using (var pen = new Pen(Color.FromArgb(150, Mint), 1.4f)) { pen.DashStyle = DashStyle.Dash; g.DrawLine(pen, comPx, cpPx); }
                string stab = "CP-COM " + FmtSigned(cp3DzD, "+0.00;-0.00") + " D";
                PlaceTag(g, stab, 0.5f * (comPx.X + cpPx.X) + 6, 0.5f * (comPx.Y + cpPx.Y) - 14, cp3DzD >= -1e-6 ? Mint : Amber, canvas, usedTags);
            }

            // Real force vectors in 3D: drag/lift directions come from LastAero
            // (falling back to airflow geometry only for legacy rows); per-part
            // arrows appear in LOAD HEAT mode, per-component/hull arrows in COMP LOADS.
            double maxArm3 = Clamp(targetHalf * 0.55, 34.0, 88.0);
            double fRef = Math.Max(Math.Max(cur.DragN, cur.LiftN), Math.Max(cur.ThrustN, 1.0));
            Func<V3, V3, float, PointF> ArrowTip = delegate(V3 fromW, V3 dirW, float lenPx)
            {
                PointF p0 = Project(ToCam(fromW));
                V3 d = dirW.Normalized();
                PointF p1 = Project(ToCam(fromW + d * 0.6));
                float dx = p1.X - p0.X, dy = p1.Y - p0.Y;
                float ll = (float)Math.Sqrt(dx * dx + dy * dy);
                if (ll < 1.0e-4f) return p0;
                return new PointF(p0.X + dx / ll * lenPx, p0.Y + dy / ll * lenPx);
            };
            V3 dragLocal = new V3(cur.DragDirX, cur.DragDirY, cur.DragDirZ);
            V3 liftLocal = new V3(cur.LiftDirX, cur.LiftDirY, cur.LiftDirZ);
            V3 dragDirW = cur.HasVectors && dragLocal.Length() > 0.2 ? AttVec(dragLocal, cur).Normalized() : flow;
            V3 liftDirW;
            if (cur.HasVectors && liftLocal.Length() > 0.2) liftDirW = AttVec(liftLocal, cur).Normalized();
            else
            {
                liftDirW = noseWorld - flow * flow.Dot(noseWorld);
                liftDirW = liftDirW.Length() > 1.0e-3 ? liftDirW.Normalized() : W;
            }
            V3 forceOrigin = hasCp ? cpWorld : comWorld;
            if (cur.DragN > 1.0)
            {
                float dLen = (float)(10.0 + maxArm3 * Math.Sqrt(cur.DragN / fRef));
                PointF from = Project(ToCam(forceOrigin));
                PointF tip = ArrowTip(forceOrigin, dragDirW, dLen);
                DrawArrow2D(g, from, tip, Amber, 2.2f);
                PlaceTag(g, "D " + FmtForceShort(cur.DragN), tip.X + 4, tip.Y - 14, Amber, canvas, usedTags);
            }
            if (cur.LiftN > 1.0)
            {
                float lLen = (float)(10.0 + maxArm3 * Math.Sqrt(cur.LiftN / fRef));
                PointF from = Project(ToCam(forceOrigin));
                PointF tip = ArrowTip(forceOrigin, liftDirW, lLen);
                DrawArrow2D(g, from, tip, Mint, 2.2f);
                PlaceTag(g, "L " + FmtForceShort(cur.LiftN), tip.X + 4, tip.Y - 14, Mint, canvas, usedTags);
            }
            if (cur.ThrustN > 1.0)
            {
                V3 tailWorld = AttWorldPoint(new V3(0, 0, geo.MinZ), bodyCenter, cur);
                float tLen = (float)(10.0 + maxArm3 * Math.Sqrt(cur.ThrustN / fRef));
                PointF from = Project(ToCam(tailWorld));
                PointF tip = ArrowTip(tailWorld, noseWorld, tLen);
                DrawArrow2D(g, from, tip, Purple, 2.2f);
                PlaceTag(g, "T " + FmtForceShort(cur.ThrustN), tip.X + 4, tip.Y - 14, Purple, canvas, usedTags);
            }
            if (colorMode >= 1 && cur.AircraftCompNames.Length > 0 && cur.AircraftCompForcesN.Length == cur.AircraftCompNames.Length)
            {
                // Distributed airframe component/hull loads: an arrow per modeled
                // surface or section. LOAD HEAT labels the top 3; COMP LOADS labels
                // the top 8 and adds the ranked overlay panel below.
                double maxCompMag = 1.0e-9;
                foreach (V3 cf in cur.AircraftCompForcesN) maxCompMag = Math.Max(maxCompMag, cf.Length());
                int nComp = cur.AircraftCompNames.Length;
                int[] compOrder = new int[nComp];
                for (int i = 0; i < nComp; i++) compOrder[i] = i;
                Array.Sort(compOrder, delegate(int a, int b)
                {
                    return cur.AircraftCompForcesN[b].Length().CompareTo(cur.AircraftCompForcesN[a].Length());
                });
                int labelCount = colorMode == 2 ? 8 : 3;
                bool[] labelled = new bool[nComp];
                for (int rank = 0; rank < nComp && rank < labelCount; rank++) labelled[compOrder[rank]] = true;
                for (int i = 0; i < nComp; i++)
                {
                    double mag = cur.AircraftCompForcesN[i].Length();
                    if (mag < 1.0e-3) continue;
                    V3 localPoint = i < cur.AircraftCompPointsM.Length ? cur.AircraftCompPointsM[i] : new V3(0, 0, geo.ComZ);
                    V3 pointW = AttWorldPoint(localPoint, bodyCenter, cur);
                    V3 forceW = AttVec(cur.AircraftCompForcesN[i], cur).Normalized();
                    float lenPx = (float)(10.0 + maxArm3 * 0.5 * Math.Sqrt(mag / maxCompMag));
                    PointF from = Project(ToCam(pointW));
                    PointF tip = ArrowTip(pointW, forceW, lenPx);
                    Color col = LoadHeatColor(mag / maxCompMag);
                    DrawArrow2D(g, from, tip, col, colorMode == 2 ? 1.9f : 1.5f);
                    if (labelled[i])
                    {
                        PlaceTag(g, cur.AircraftCompNames[i] + " " + FmtForceShort(mag), tip.X + 4, tip.Y - 14, col, canvas, usedTags);
                    }
                }
            }
            else if (colorMode == 1 && cur.HasParts && cur.PartIds.Length > 0)
            {
                double maxMag = MaxPartForceMag(cur);
                if (maxMag > 1.0e-6)
                {
                    var order = new List<int>();
                    for (int i = 0; i < cur.PartForcesN.Length; i++) order.Add(i);
                    order.Sort(delegate(int a, int b) { return cur.PartForcesN[b].Length().CompareTo(cur.PartForcesN[a].Length()); });
                    int drawn = 0;
                    foreach (int idx in order)
                    {
                        if (drawn >= 4) break;
                        double mag = cur.PartForcesN[idx].Length();
                        if (mag < 1.0e-3) continue;
                        V3 localPoint = idx < cur.PartPointsM.Length ? cur.PartPointsM[idx] : new V3(0, 0, geo.ComZ);
                        V3 pointW = AttWorldPoint(localPoint, bodyCenter, cur);
                        V3 forceW = AttVec(cur.PartForcesN[idx], cur).Normalized();
                        float lenPx = (float)(12.0 + maxArm3 * 0.55 * Math.Sqrt(mag / maxMag));
                        PointF from = Project(ToCam(pointW));
                        PointF tip = ArrowTip(pointW, forceW, lenPx);
                        Color col = LoadHeatColor(mag / maxMag);
                        DrawArrow2D(g, from, tip, col, 1.7f);
                        PlaceTag(g, "F" + (idx + 1).ToString(Inv) + " " + FmtForceShort(mag), tip.X + 4, tip.Y - 14, col, canvas, usedTags);
                        drawn++;
                    }
                }
            }

            // Orientation triad (bottom-left): nose +Z, velocity V, airflow F (all render frame).
            DrawOrientationTriad(g, canvas, ToCam, center, flow, noseWorld);
            if (colorMode == 2) DrawAircraftLoadsPanel(g, canvas, cur);

            // Canvas captions.
            Label(g, "GEOMETRIC FLOW GUIDE  \u00B7  NOT CFD", canvas.X + 8, canvas.Y + 6, canvas.Width - 16, WithAlpha(Muted, 170), 9.5f);
            Label(g, "DRAG TO ORBIT  \u00B7  DOUBLE CLICK RESET", canvas.X + 8, canvas.Y + 22, canvas.Width - 16, WithAlpha(Muted, 130), 9.5f);
            if (!bFlow)
            {
                string note = cur.QPa <= 0.5 && cur.Mach < 0.05 ? "VACUUM \u00B7 NO STREAMLINES" : "LOW SPEED \u00B7 STREAMLINES OFF";
                LabelRight(g, note, canvas.Right - 8, canvas.Y + 6, Amber, 9.5f, true);
            }

            // Footer.
            int fy = canvas.Bottom + 7;
            string vname = string.IsNullOrEmpty(cur.Vessel) ? "VESSEL" : cur.Vessel;
            string geoTag = geo.Fallback ? "schematic" : (geo.Parts.Count + " parts");
            Label(g, vname + "  \u00B7  " + geoTag + "  \u00B7  STAGE " + (cur.Stage + 1).ToString(Inv) + "  \u00B7  " +
                (colorMode == 0 ? "TEMP HEAT" : (colorMode == 1 ? "LOAD HEAT" : "COMP LOADS")),
                r.X + 14, fy, r.Width - 28, Ink, 11f, true);
            fy += 18;
            Label(g, "M " + cur.Mach.ToString("0.000", Inv) + "   q " + (cur.QPa / 1000.0).ToString("0.00", Inv) + " kPa   AoA " + FmtSigned(cur.AoaDeg, "0.00") + "\u00B0   Slip " + FmtSigned(cur.SlipDeg, "0.00") + "\u00B0   v " + cur.Speed.ToString("0.0", Inv) + " m/s" +
                "   \u03C9 " + cur.OmegaX.ToString("+0.00;-0.00;0.00", Inv) + "/" + cur.OmegaY.ToString("+0.00;-0.00;0.00", Inv) + "/" + cur.OmegaZ.ToString("+0.00;-0.00;0.00", Inv) + " rad/s",
                r.X + 14, fy, r.Width - 28, Muted, 10.5f);
            fy += 17;
            Label(g, (geo.Fallback ? "SCHEMATIC \u661F\u7BAD" : "RECORDER GEOMETRY") + "  \u00B7  \u6D41\u7EBF\u4E3A\u51E0\u4F55\u504F\u8F6C\u793A\u610F  \u00B7  " + (geo.Fallback ? "no parts sidecar" : "flight-aero-*.parts.csv"),
                r.X + 14, fy, r.Width - 28, WithAlpha(Muted, 150), 9.5f);
        }

        void DrawAircraftLoadsPanel(Graphics g, Rectangle canvas, AeroSample cur)
        {
            if (cur == null || cur.AircraftCompNames.Length == 0
                || cur.AircraftCompForcesN.Length != cur.AircraftCompNames.Length) return;
            int n = cur.AircraftCompNames.Length;
            int[] order = new int[n];
            for (int i = 0; i < n; i++) order[i] = i;
            Array.Sort(order, delegate(int a, int b)
            {
                return cur.AircraftCompForcesN[b].Length().CompareTo(cur.AircraftCompForcesN[a].Length());
            });
            double maxMag = MaxAircraftCompForce(cur);
            int rows = Math.Min(8, n);
            int pw = Math.Min(186, Math.Max(152, canvas.Width * 2 / 5));
            int extra = n > rows ? 14 : 0;
            int ph = 24 + rows * 16 + extra + 4;
            Rectangle pr = new Rectangle(canvas.Right - pw - 10, canvas.Bottom - ph - 32, pw, ph);
            RoundRect(g, Color.FromArgb(218, 0x0b, 0x11, 0x1b), Color.FromArgb(150, Line), pr, 5);
            Label(g, "COMPONENT LOADS  n=" + n.ToString(Inv), pr.X + 8, pr.Y + 5, pw - 16, Mint, 9.5f, true);
            int y = pr.Y + 22;
            for (int r = 0; r < rows; r++)
            {
                int i = order[r];
                double mag = cur.AircraftCompForcesN[i].Length();
                Color col = LoadHeatColor(maxMag > 1.0e-9 ? mag / maxMag : 0.0);
                Box(g, col, pr.X + 8, y + 4, 5, 5);
                string val = FmtForceShort(mag);
                int valW = TextWidth(g, val, 9.5f, true);
                Label(g, cur.AircraftCompNames[i], pr.X + 17, y, pw - 26 - valW, Ink, 9.5f);
                Label(g, val, pr.X + pw - 8 - valW, y, valW + 2, col, 9.5f, true);
                y += 16;
            }
            if (n > rows)
            {
                Label(g, "+" + (n - rows).ToString(Inv) + " more  \u00B7  color=load/max", pr.X + 8, y, pw - 16, WithAlpha(Muted, 170), 8.5f);
            }
        }

        void DrawMiniButton(Graphics g, string key, Rectangle r, string text, Color accent, bool active)
        {
            bool hover = hoverKey == key;
            Color fill = active ? Color.FromArgb(46, accent) : (hover ? BtnHover : Btn);
            Color border = active ? Color.FromArgb(150, accent) : Line;
            RoundRect(g, fill, border, r, 4);
            Color fg = active ? accent : (hover ? Ink : C(0xc4d4e4));
            Size sz = Measure(g, text, 9.5f, true);
            Label(g, text, r.X + (r.Width - sz.Width) / 2, r.Y + (r.Height - sz.Height) / 2 - 1, sz.Width + 2, fg, 9.5f, true);
        }

        void DrawFlow3DLanes(Graphics g, List<PointF[]> lanesScr, List<double[]> lanesZ, List<double[]> lanesPush,
            List<double> laneSeed, int pass, double depthSplit, double phase, double speedFrac, double R)
        {
            if (lanesScr.Count == 0) return;
            int alphaBase = pass == 0 ? 50 : 108;
            float widthBase = pass == 0 ? 1.0f : 1.2f;
            for (int li = 0; li < lanesScr.Count; li++)
            {
                PointF[] pts = lanesScr[li];
                double[] zs = lanesZ[li];
                double[] pushes = lanesPush[li];
                int n = pts.Length;
                double u = Frac(phase * speedFrac + laneSeed[li]);
                double dartPos = u * (n - 1);
                float lx = 0, ly = 0;
                bool hasPrev = false;
                double prevZ = 0, prevPush = 0;
                for (int k = 0; k < n; k++)
                {
                    double zMid = hasPrev ? 0.5 * (prevZ + zs[k]) : zs[k];
                    bool near = zMid > depthSplit;
                    if ((pass == 1) == near)
                    {
                        double pushMid = hasPrev ? 0.5 * (prevPush + pushes[k]) : pushes[k];
                        double t = Clamp(pushMid / (R * 1.35), 0.0, 1.0);
                        bool dart = hasPrev && k >= dartPos && k <= dartPos + 2.6;
                        Color baseCol = lerpFlowBlueMint(t);
                        if (dart)
                        {
                            baseCol = LerpColor(C(0xbfe6ff), C(0xb0fff0), t);
                            using (var pen = new Pen(WithAlpha(baseCol, 218), 2.0f))
                            {
                                pen.StartCap = LineCap.Round;
                                pen.EndCap = LineCap.Round;
                                if (hasPrev) g.DrawLine(pen, lx, ly, pts[k].X, pts[k].Y);
                            }
                        }
                        else if (hasPrev)
                        {
                            using (var pen = new Pen(WithAlpha(baseCol, alphaBase), widthBase))
                            {
                                g.DrawLine(pen, lx, ly, pts[k].X, pts[k].Y);
                            }
                        }
                    }
                    lx = pts[k].X;
                    ly = pts[k].Y;
                    prevZ = zs[k];
                    prevPush = pushes[k];
                    hasPrev = true;
                }
            }
        }

        static Color lerpFlowBlueMint(double t) { return LerpColor(C(0x74bafa), C(0x4be6c2), t); }

        void DrawOrientationTriad(Graphics g, Rectangle canvas, Func<V3, V3> toCam, V3 center, V3 flow, V3 noseWorld)
        {
            float ox = canvas.X + 46, oy = canvas.Bottom - 46;
            V3 camCenter = toCam(center);
            V3[] dirs = { noseWorld, flow * -1.0, flow };
            string[] labels = { "Z", "V", "F" };
            Color[] cols = { Mint, Blue, C(0x8fd8ff) };
            for (int i = 0; i < 3; i++)
            {
                V3 camDir = toCam(center + dirs[i]) - camCenter;
                float dx = (float)camDir.X, dy = (float)(-camDir.Y);
                float len = (float)Math.Sqrt(dx * dx + dy * dy);
                if (len < 1e-4f) continue;
                dx /= len; dy /= len;
                float ex = ox + dx * 24f, ey = oy + dy * 24f;
                if (i == 2)
                {
                    using (var pen = new Pen(WithAlpha(cols[i], 200), 1.4f)) { pen.DashStyle = DashStyle.Dash; g.DrawLine(pen, ox, oy, ex, ey); }
                }
                else DrawArrow2D(g, new PointF(ox, oy), new PointF(ex, ey), cols[i], 1.6f);
                Label(g, labels[i], (int)(ex + dx * 4 - 3), (int)(ey + dy * 4 - 6), 16, cols[i], 9.5f, true);
            }
            Label(g, "AXES", (int)(ox - 16), (int)(oy - 22), 40, WithAlpha(Muted, 160), 8.5f);
        }
    }
}
