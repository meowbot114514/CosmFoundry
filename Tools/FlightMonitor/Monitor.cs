using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.IO;
using System.Linq;
using System.Management;
using System.Web.Script.Serialization;
using System.Windows.Forms;
using Row = System.Collections.Generic.Dictionary<string,object>;

namespace CosmFoundry
{
    sealed partial class MonitorWindow : Form
    {
        string folder;
        readonly bool explicitDir;
        bool autoSource = true;
        DateTime nextDiscover = DateTime.MinValue;
        readonly JavaScriptSerializer json = new JavaScriptSerializer { MaxJsonLength=1048576 };
        readonly List<Row> samples = new List<Row>();
        readonly ComboBox sources = new ComboBox();
        readonly TrackBar seek = new TrackBar();
        readonly Timer timer = new Timer { Interval=125 };
        readonly Button pause, open, save, earlier, later;
        Button diagButton, telemetryButton;
        DateTime pulse, last;
        string source="", notice="";
        bool offline, frozen, online;
        int side;
        int passOffset;
        int offset;
        int diagTab; // 0 = GPU passes, 1 = async jobs, 2 = object scan
        int jobOffset, objectOffset;
        Rectangle chartRect;
        readonly Rectangle[] diagTabRects = new Rectangle[3];
        int hoverSample = -1;
        readonly bool hasHoverProbe, hasClickProbe;
        readonly Point hoverProbe, clickProbe;
        const int Limit=2400;
        readonly string screenshot, pid;
        int takeAfter;

        [STAThread]
        static int Main(string[] args)
        {
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            using (var app = new MonitorWindow(args)) Application.Run(app);
            return Environment.ExitCode;
        }
        static string Arg(string[] args, string name)
        {
            int i=Array.IndexOf(args,name);
            return i<0 || i+1>=args.Length ? null : args[i+1];
        }
        static bool TryParsePoint(string s, out Point p)
        {
            p=Point.Empty;
            if(string.IsNullOrEmpty(s)) return false;
            string[] parts=s.Split(',');
            int x,y;
            if(parts.Length!=2) return false;
            if(!int.TryParse(parts[0].Trim(),out x)) return false;
            if(!int.TryParse(parts[1].Trim(),out y)) return false;
            p=new Point(x,y);
            return true;
        }
        MonitorWindow(string[] args)
        {
            string explicitFolder=Arg(args,"--dir");
            explicitDir=explicitFolder!=null;
            folder=Path.GetFullPath(explicitFolder ?? Path.Combine(AppDomain.CurrentDomain.BaseDirectory,@"..\Telemetry"));
            screenshot=Arg(args,"--snapshot");
            pid=Arg(args,"--pid");
            hasHoverProbe=TryParsePoint(Arg(args,"--hover"),out hoverProbe);
            hasClickProbe=TryParsePoint(Arg(args,"--click"),out clickProbe);
            int.TryParse(Arg(args,"--samples"),out takeAfter);
            string dtArg=Arg(args,"--diag-tab");
            if(dtArg!=null) {
                string d=dtArg.ToLowerInvariant();
                diagTab=d=="jobs"?1:d=="objects"||d=="object"?2:0;
            }
            Text="CosmFoundry   /   Flight Monitor";
            BackColor=Bg;
            ForeColor=Ink;
            Font=new Font("Microsoft YaHei UI",9);
            DoubleBuffered=true;
            ResizeRedraw=true;
            KeyPreview=true;
            StartPosition=FormStartPosition.CenterScreen;
            MinimumSize=new Size(1000,740);
            ClientSize=new Size(1180,790);
            sources.DropDownStyle=ComboBoxStyle.DropDownList;
            sources.DrawMode=DrawMode.OwnerDrawFixed;
            sources.DrawItem+=delegate(object sender,DrawItemEventArgs e) {
                Box(e.Graphics,Line,e.Bounds.X,e.Bounds.Y,e.Bounds.Width,e.Bounds.Height);
                if(e.Index>=0) Label(e.Graphics,sources.Items[e.Index].ToString(),e.Bounds.X+4,e.Bounds.Y,138,Ink,12);
            };
            sources.ItemHeight=22;
            sources.BackColor=Line;
            sources.ForeColor=Ink;
            sources.FlatStyle=FlatStyle.Flat;
            sources.SetBounds(ClientSize.Width-490,19,146,30);
            sources.Anchor=AnchorStyles.Top|AnchorStyles.Right;
            sources.SelectionChangeCommitted+=delegate {
                autoSource=false;
                source=sources.SelectedItem==null?"":sources.SelectedItem.ToString();
                last=DateTime.MinValue;
                Poll();
            };
            Controls.Add(sources);
            diagButton=Action(side==1?"查看任务":"性能诊断",604,delegate(object sender,EventArgs e) {
                side=side==1?0:1;
                UpdateSideButtons();
            });
            diagButton.BackColor=C(0x1a4750);
            telemetryButton=Action(side==2?"查看任务":"飞行遥测",708,delegate(object sender,EventArgs e) {
                side=side==2?0:2;
                UpdateSideButtons();
            });
            telemetryButton.BackColor=C(0x1a4750);
            pause=Action("冻结",330,delegate { frozen=!frozen; UpdateControls(); });
            save=Action("保存历史",224,Save);
            open=Action("打开回放",118,Open);
            earlier=Action("上个卡顿",224,delegate { Jump(-1); });
            later=Action("下个卡顿",118,delegate { Jump(1); });
            foreach(var b in new[]{earlier,later}) {
                b.Height=25;
                b.Top=ClientSize.Height-72;
                b.Anchor=AnchorStyles.Bottom|AnchorStyles.Right;
            }
            seek.SetBounds(18,ClientSize.Height-41,ClientSize.Width-36,32);
            seek.Anchor=AnchorStyles.Left|AnchorStyles.Right|AnchorStyles.Bottom;
            seek.TickStyle=TickStyle.None;
            seek.Scroll+=delegate { offset=0; hoverSample=-1; Invalidate(); };
            Controls.Add(seek);
            MouseWheel+=delegate(object sender,MouseEventArgs e) {
                if(samples.Count==0) return;
                if(side==1) {
                    int dir=Math.Sign(e.Delta);
                    if(diagTab==0) passOffset=Math.Max(0,passOffset-dir);
                    else if(diagTab==1) jobOffset=Math.Max(0,jobOffset-dir);
                    else objectOffset=Math.Max(0,objectOffset-dir);
                    Invalidate();
                    return;
                }
                if(side==2) return;
                int n=Items(Current,"tasks").Length;
                offset=Math.Min(Math.Max(0,n-VisibleRows),Math.Max(0,offset-Math.Sign(e.Delta)));
                Invalidate();
            };
            side=args.Contains("--diagnostics")?1:args.Contains("--telemetry")?2:0;
            UpdateSideButtons();
            Enum.TryParse(Arg(args,"--view"),true,out mode);
            if(!Enum.IsDefined(typeof(Mode),mode)) mode=Mode.Frame;
            module=Arg(args,"--module") ?? module;
            string file=Arg(args,"--file");
            if(file!=null) LoadFile(file);
            UpdateControls();
            var start=DateTime.UtcNow;
            bool testLive=args.Contains("--test-live");
            string testTitle=Text;
            timer.Tick+=delegate {
                Poll();
                if(testLive) {
                    string followStatus=!offline && !frozen && autoSource && side==1 ? "FOLLOW" : "PAUSED";
                    string caption=testTitle+" ["+followStatus+"]";
                    if(Text!=caption) Text=caption;
                }
                if(screenshot==null) return;
                if(samples.Count>=Math.Max(1,takeAfter)) {
                    using(var bmp=new Bitmap(Width,Height)) {
                        DrawToBitmap(bmp,new Rectangle(0,0,Width,Height));
                        if(hasClickProbe) {
                            HandleClick(clickProbe);
                            hoverSample=-1;
                            UpdateControls();
                            Invalidate();
                            DrawToBitmap(bmp,new Rectangle(0,0,Width,Height));
                        }
                        if(hasHoverProbe) {
                            UpdateHover(hoverProbe);
                            Invalidate();
                            DrawToBitmap(bmp,new Rectangle(0,0,Width,Height));
                        }
                        bmp.Save(screenshot,System.Drawing.Imaging.ImageFormat.Png);
                    }
                    WriteFile(Path.ChangeExtension(screenshot,"csv"));
                    if(!offline) WriteFile(Path.ChangeExtension(screenshot,"jsonl"));
                    WriteSummary(Path.ChangeExtension(screenshot,"json"));
                    Close();
                } else if((DateTime.UtcNow-start).TotalSeconds>60) { Environment.ExitCode=2; Close(); }
            };
            timer.Start();
            FormClosed+=delegate { timer.Dispose(); };
        }
        void UpdateSideButtons()
        {
            diagButton.Text=side==1?"查看任务":"性能诊断";
            telemetryButton.Text=side==2?"查看任务":"飞行遥测";
            passOffset=0;
            Invalidate();
        }
        Button Action(string title,int right,EventHandler click)
        {
            var b=new Button {Text=title,FlatStyle=FlatStyle.Flat,BackColor=Line,Anchor=AnchorStyles.Top|AnchorStyles.Right};
            b.FlatAppearance.BorderSize=0;
            b.SetBounds(ClientSize.Width-right,15,96,32);
            b.Click+=click;
            Controls.Add(b);
            return b;
        }
        Row Current { get { return samples.Count==0 ? new Row() : samples[seek.Value]; } }
        void UpdateControls()
        {
            pause.Enabled=!offline;
            pause.Text=frozen ? "继续" : "冻结";
            open.Text=offline ? "返回实时" : "打开回放";
            sources.Visible=!offline && sources.Items.Count>1;
            sources.Enabled=!offline && !frozen;
            save.Enabled=samples.Count!=0;
            seek.Maximum=Math.Max(0,samples.Count-1);
            seek.Enabled=offline || frozen;
            if(!seek.Enabled) seek.Value=seek.Maximum;
            earlier.Visible=later.Visible=save.Enabled && Current.ContainsKey("hitches");
            Invalidate();
        }
        void UpdateHover(Point p)
        {
            hoverSample=(samples.Count>0 && chartRect.Contains(p)) ? ChartIndexAt(p.X) : -1;
        }
        int ChartIndexAt(int x)
        {
            if(samples.Count==0 || chartRect.IsEmpty) return -1;
            int end=Math.Max(0,Math.Min(seek.Value,samples.Count-1));
            int first=Math.Max(0,end-119);
            if(end<=first) return end;
            double u=(x-chartRect.Left)/(double)Math.Max(1,chartRect.Width);
            u=Math.Max(0.0,Math.Min(1.0,u));
            int idx=(int)Math.Round(first+u*(end-first));
            return Math.Max(first,Math.Min(end,idx));
        }
        protected override void OnMouseMove(MouseEventArgs e)
        {
            base.OnMouseMove(e);
            if(samples.Count==0) return;
            int next=chartRect.Contains(e.Location) ? ChartIndexAt(e.X) : -1;
            if(next!=hoverSample) { hoverSample=next; Invalidate(); }
            Cursor=next>=0 ? Cursors.Cross : Cursors.Default;
        }
        protected override void OnMouseLeave(EventArgs e)
        {
            base.OnMouseLeave(e);
            if(hoverSample!=-1) { hoverSample=-1; Invalidate(); }
            Cursor=Cursors.Default;
        }
        void HandleClick(Point p)
        {
            if(samples.Count==0) return;
            if(p.Y>=161 && p.Y<=193 && p.X>=32 && p.X<240) {
                mode=(Mode)Math.Max(0,Math.Min(3,(p.X-32)/52));
                hoverSample=-1;
                Invalidate();
                return;
            }
            if(side==1) {
                for(int i=0;i<diagTabRects.Length;i++) {
                    if(diagTabRects[i].Width>0 && diagTabRects[i].Contains(p)) {
                        diagTab=i;
                        Invalidate();
                        return;
                    }
                }
            }
            foreach(var row in rows) if(row.Key.Contains(p)) {
                module=row.Value;
                mode=Mode.Module;
                hoverSample=-1;
                Invalidate();
                return;
            }
            if(chartRect.Contains(p)) {
                int idx=ChartIndexAt(p.X);
                if(idx>=0) {
                    if(!offline && !frozen) frozen=true;
                    seek.Value=idx;
                    hoverSample=-1;
                    UpdateControls();
                    Invalidate();
                }
                return;
            }
        }
        protected override void OnKeyDown(KeyEventArgs e)
        {
            base.OnKeyDown(e);
            if(e.KeyCode==Keys.Space) {
                if(!offline) { frozen=!frozen; UpdateControls(); }
                e.Handled=true; e.SuppressKeyPress=true; return;
            }
            if(e.KeyCode==Keys.D1) { mode=Mode.Frame; Invalidate(); e.Handled=true; return; }
            if(e.KeyCode==Keys.D2) { mode=Mode.Stall; Invalidate(); e.Handled=true; return; }
            if(e.KeyCode==Keys.D3) { mode=Mode.Memory; Invalidate(); e.Handled=true; return; }
            if(e.KeyCode==Keys.D4) { mode=Mode.Module; Invalidate(); e.Handled=true; return; }
            if(samples.Count==0) return;
            if(e.KeyCode==Keys.OemOpenBrackets) { Jump(-1); e.Handled=true; return; }
            if(e.KeyCode==Keys.OemCloseBrackets) { Jump(1); e.Handled=true; return; }
            if(e.KeyCode==Keys.Left || e.KeyCode==Keys.Right || e.KeyCode==Keys.Home || e.KeyCode==Keys.End) {
                if(!offline && !frozen) frozen=true;
                int step=(e.Modifiers & Keys.Shift)==Keys.Shift ? 10 : 1;
                int next=seek.Value;
                if(e.KeyCode==Keys.Home) next=0;
                else if(e.KeyCode==Keys.End) next=samples.Count-1;
                else next += e.KeyCode==Keys.Left ? -step : step;
                seek.Value=Math.Max(0,Math.Min(samples.Count-1,next));
                hoverSample=-1;
                UpdateControls();
                Invalidate();
                e.Handled=true; e.SuppressKeyPress=true;
            }
        }
        void ClearData()
        {
            offset=0; rows.Clear(); samples.Clear(); last=DateTime.MinValue; seek.Value=0;
        }
        Row Parse(string s)
        {
            Row r=json.Deserialize<Row>(s);
            if(r==null || !(r.ContainsKey("areas") && r["areas"] is Row) || Num(r,"pid")<=0 || Num(r,"frame")<0)
                throw new InvalidDataException("无法识别的监测数据");
            return r;
        }
        void LoadFile(string path)
        {
            try {
                if(new FileInfo(path).Length>67108864) throw new InvalidDataException("回放文件超过 64 MiB");
                var data=File.ReadLines(path).Take(Limit+1).Select(Parse).ToList();
                if(data.Count==0 || data.Count>Limit) throw new InvalidDataException("回放需要 1 至 2400 个采样点");
                ClearData(); samples.AddRange(data); source=path; offline=true; frozen=false;
                notice=Path.GetFileName(path);
                UpdateControls(); seek.Value=seek.Maximum;
            } catch(Exception e) { notice=e.Message; Invalidate(); }
        }
        void Open(object sender,EventArgs e)
        {
            if(offline) { offline=false; source=""; notice=""; ClearData(); Poll(); UpdateControls(); return; }
            using(var dlg=new OpenFileDialog {Filter="监测历史|*.jsonl;*.json"})
                if(dlg.ShowDialog(this)==DialogResult.OK) LoadFile(dlg.FileName);
        }
        static Row GpuPasses(Row r)
        {
            object data;
            return r.TryGetValue("gpu_passes",out data) ? data as Row : null;
        }
        void WriteFile(string path)
        {
            if(!String.Equals(Path.GetExtension(path),".csv",StringComparison.OrdinalIgnoreCase)) {
                File.WriteAllLines(path,samples.Select(r=>json.Serialize(r)));
                return;
            }
            // Export only known numeric fields. User-supplied task text stays in JSONL.
            string[] fields=("pid frame ut ms p95 p99 p999 low01 gt rt gpu ram peak budget_ms hitch_ms worst_ms worst_frame "+
                "intervals over_budget hitches total_hitches altitude_m speed_mps fuel_kg charge_ec links fleet actors rails_actors terminals max_hops research_credit chunks queued pending failed_builds queue_ms worker_ms workers gt_wait rt_wait rhi_ms growth ram_rate "+
                "charge_capacity_ec net_ec_per_s heat_k heat_limit_k max_joint_utilization total_dv_mps current_stage_dv_mps attitude_error_deg "+
                "viz_panels_open viz_hub_open viz_snapshot_ms viz_paint_ms auto_export telemetry_samples telemetry_events telemetry_rotations telemetry_ring_samples telemetry_ring_events "+
                "low_fps map eva warp soi_radius_m body_rotation_s stage throttle rails landed soi_geometric surface_speed_mps body_tilt_deg soi_parent "+
                "orbit_apo_m orbit_peri_m orbit_e orbit_period_s docked impact_damage nearest_entity_m heat_shield_coverage charge_cap_ec joint_utilization "+
                "vessels debris object_base object_new object_retained gc_epoch").Split(' ');
            string[] modules="Vessel Fleet Orbit PQS Colony Signal Map Solar HUD Career Save Load Objectives".Split(' ');
            var passes=samples.Select(GpuPasses).Where(v=>v!=null).SelectMany(v=>v.Keys)
                .Distinct(StringComparer.Ordinal).Take(512).OrderBy(k=>k,StringComparer.Ordinal).ToArray();
            using(var writer=new StreamWriter(path,false,System.Text.Encoding.UTF8)) {
                writer.WriteLine(String.Join(",",fields.Concat(modules.Select(k=>"avg_"+k+"_ms")).Concat(modules.Select(k=>"worst_"+k+"_ms"))
                    .Concat(passes.Select(k=>"\"gpu_"+k.Replace("\"","\"\"").Replace("\r"," ").Replace("\n"," ")+"_ms\""))));
                foreach(var r in samples) {
                    var avg=Areas(r,false);
                    var worst=Areas(r,true);
                    var gpu=GpuPasses(r);
                    writer.WriteLine(String.Join(",",fields.Select(k=>CsvValue(r,k))
                        .Concat(modules.Select(k=>CsvValue(avg,k))).Concat(modules.Select(k=>CsvValue(worst,k)))
                        .Concat(passes.Select(k=>CsvValue(gpu,k)))));
                }
            }
        }
        static string CsvValue(Row r,string key)
        {
            if(r==null) return "";
            if(key=="low_fps") {
                double p99=Num(r,"p99");
                return p99>0 ? (1000.0/p99).ToString("R",System.Globalization.CultureInfo.InvariantCulture) : "";
            }
            if(!r.ContainsKey(key)) return "";
            double value=Num(r,key);
            return value<0 && key!="altitude_m" && key!="ram_rate" ? "" : value.ToString("R",System.Globalization.CultureInfo.InvariantCulture);
        }
        static double LowFps(Row r)
        {
            double p99=Num(r,"p99");
            return p99>0 ? 1000.0/p99 : -1;
        }
        Row HoverValues(int idx)
        {
            Row h=new Row();
            h["x"]=hoverProbe.X;
            h["y"]=hoverProbe.Y;
            h["sample_index"]=idx;
            if(idx>=0 && idx<samples.Count) {
                Row sample=samples[idx];
                h["frame"]=Num(sample,"frame");
                h["ut"]=Num(sample,"ut");
                h["ms"]=Num(sample,"ms");
                h["worst_ms"]=Num(sample,"worst_ms");
                h["view"]=mode.ToString().ToLowerInvariant();
            }
            return h;
        }
        void WriteSummary(string path)
        {
            Row root=new Row();
            root["state"]=offline ? "offline" : frozen ? "frozen" : online ? "live" : (samples.Count>0 ? "disconnected" : "waiting");
            root["view"]=mode.ToString().ToLowerInvariant();
            root["module"]=module;
            root["side"]=side==1 ? "diagnostics" : side==2 ? "telemetry" : "tasks";
            root["diag_tab"]=diagTab==1 ? "jobs" : diagTab==2 ? "objects" : "gpu";
            root["samples"]=samples.Count;
            root["cursor"]=seek.Value;
            Row r=Current;
            root["frame"]=Num(r,"frame");
            root["ut"]=Num(r,"ut");
            root["ms"]=Num(r,"ms");
            root["p95"]=Num(r,"p95");
            root["p99"]=Num(r,"p99");
            root["low_fps"]=LowFps(r);
            root["worst_ms"]=Num(r,"worst_ms");
            root["worst_frame"]=Num(r,"worst_frame");
            root["hitches"]=Num(r,"hitches");
            root["total_hitches"]=Num(r,"total_hitches");
            root["ram"]=Num(r,"ram");
            root["peak"]=Num(r,"peak");
            root["growth"]=Num(r,"growth");
            root["diagnosis"]=Str(r,"diagnosis");
            root["jobs"]=Items(r,"jobs").Length;
            root["objects"]=Items(r,"objects").Length;
            Row passes=GpuPasses(r);
            root["gpu_passes"]=passes==null ? 0 : passes.Count;

            double maxWorst=-1, maxMs=-1, maxRam=-1, maxPeak=-1, maxGpu=-1, maxGt=-1, maxRt=-1;
            int worstSample=-1, hitchSamples=0;
            double hitchEvents=0;
            for(int i=0;i<samples.Count;i++) {
                Row q=samples[i];
                double w=Num(q,"worst_ms");
                if(w>maxWorst) { maxWorst=w; worstSample=i; }
                maxMs=Math.Max(maxMs,Num(q,"ms"));
                maxRam=Math.Max(maxRam,Num(q,"ram"));
                maxPeak=Math.Max(maxPeak,Num(q,"peak"));
                maxGpu=Math.Max(maxGpu,Num(q,"gpu"));
                maxGt=Math.Max(maxGt,Num(q,"gt"));
                maxRt=Math.Max(maxRt,Num(q,"rt"));
                double h=Num(q,"hitches");
                if(h>0) { ++hitchSamples; hitchEvents+=h; }
            }
            Row session=new Row();
            session["max_worst_ms"]=maxWorst>=0?maxWorst:0;
            session["worst_sample"]=worstSample;
            if(worstSample>=0) {
                session["worst_sample_frame"]=Num(samples[worstSample],"frame");
                session["worst_frame"]=Num(samples[worstSample],"worst_frame");
                session["worst_fps"]=maxWorst>0?1000.0/maxWorst:-1;
            }
            session["max_ms"]=maxMs>=0?maxMs:0;
            session["max_ram"]=maxRam>=0?maxRam:0;
            session["max_peak"]=maxPeak>=0?maxPeak:0;
            session["max_gpu"]=maxGpu>=0?maxGpu:0;
            session["max_gt"]=maxGt>=0?maxGt:0;
            session["max_rt"]=maxRt>=0?maxRt:0;
            session["hitch_samples"]=hitchSamples;
            session["hitch_events"]=hitchEvents;
            root["session"]=session;

            root["hover"]=hasHoverProbe ? HoverValues(hoverSample) : null;
            File.WriteAllText(path,json.Serialize(root),new System.Text.UTF8Encoding(false));
        }
        void Save(object sender,EventArgs e)
        {
            using(var dlg=new SaveFileDialog {Filter="监测历史|*.jsonl|性能指标表|*.csv",FileName="Cosm-"+DateTime.Now.ToString("yyyyMMdd-HHmmss")+".jsonl"})
                if(dlg.ShowDialog(this)==DialogResult.OK) {
                    try { WriteFile(dlg.FileName); notice="已保存 "+Path.GetFileName(dlg.FileName); }
                    catch(Exception ex) { notice=ex.Message; }
                    Invalidate();
                }
        }
        static string ExtractProjectPath(string cmd)
        {
            int idx=cmd.IndexOf(".uproject",StringComparison.OrdinalIgnoreCase);
            if(idx<0) return null;
            int end=idx+".uproject".Length;
            int start;
            if(idx>0 && cmd[idx-1]=='"') {
                start=cmd.LastIndexOf('"',idx-2)+1;
                if(start<0) start=0;
            } else {
                int sp=cmd.LastIndexOf(' ',idx);
                start=sp<0?0:sp+1;
            }
            return cmd.Substring(start,end-start).Trim('"');
        }
        static string DiscoverGameFolder(string relativeLeaf,string pattern)
        {
            string bestFolder=null;
            DateTime bestWrite=DateTime.MinValue;
            try {
                using(var searcher=new ManagementObjectSearcher(
                    "SELECT CommandLine FROM Win32_Process WHERE Name='UnrealEditor.exe' OR Name='UnrealEditor-Cmd.exe'"))
                foreach(ManagementObject proc in searcher.Get()) {
                    string cmd=proc["CommandLine"] as string;
                    if(String.IsNullOrEmpty(cmd) || cmd.IndexOf("-game",StringComparison.OrdinalIgnoreCase)<0) continue;
                    string proj=ExtractProjectPath(cmd);
                    if(String.IsNullOrEmpty(proj)) continue;
                    string dir=Path.GetDirectoryName(proj);
                    if(String.IsNullOrEmpty(dir)) continue;
                    string candidate=Path.Combine(dir,relativeLeaf);
                    if(!Directory.Exists(candidate)) continue;
                    DateTime newest=DateTime.MinValue;
                    try {
                        foreach(FileInfo fi in new DirectoryInfo(candidate).GetFiles(pattern))
                            if(fi.LastWriteTimeUtc>newest) newest=fi.LastWriteTimeUtc;
                    } catch { }
                    if(bestFolder==null || newest>bestWrite) { bestFolder=candidate; bestWrite=newest; }
                }
            } catch { }
            return bestFolder;
        }
        void Poll()
        {
            if(offline) return;
            bool connected=online;
            DateTime before=last;
            string priorNotice=notice;
            int sourceCount=sources.Items.Count;
            var now=DateTime.UtcNow;
            try {
                if(now>=pulse) {
                    Directory.CreateDirectory(folder);
                    var signal=Path.Combine(folder,"viewer.pulse");
                    using(var f=new FileStream(signal,FileMode.OpenOrCreate,FileAccess.Write,FileShare.ReadWrite)) {}
                    File.SetLastWriteTimeUtc(signal,now);
                    pulse=now.AddSeconds(1);
                }
                if(frozen) return;
                if(!explicitDir && now>=nextDiscover) {
                    nextDiscover=now.AddSeconds(2);
                    string discovered=DiscoverGameFolder(@"Saved\Telemetry","live-*.json");
                    if(discovered!=null && !String.Equals(discovered,folder,StringComparison.OrdinalIgnoreCase)) {
                        folder=discovered; source=""; autoSource=true; last=DateTime.MinValue;
                    }
                }
                var files=new DirectoryInfo(folder).GetFiles("live-*.json")
                    .Where(f=>pid==null || f.Name=="live-"+pid+".json")
                    .Where(f=>{ double age=(now-f.LastWriteTimeUtc).TotalSeconds; return age>=-2 && age<4; })
                    .OrderByDescending(f=>f.LastWriteTimeUtc).ThenBy(f=>f.Name).ToArray();
                FileInfo chosen=null;
                if(files.Length>0) {
                    if(pid==null && autoSource) chosen=files[0];
                    else {
                        chosen=files.FirstOrDefault(f=>f.Name==source);
                        if(chosen==null) { autoSource=true; chosen=files[0]; }
                    }
                }
                var names=files.Select(f=>f.Name).ToArray();
                if(!names.SequenceEqual(sources.Items.Cast<string>())) {
                    sources.Items.Clear(); sources.Items.AddRange(names);
                }
                online=files.Length>0 && chosen!=null;
                if(!online) { if(sources.Items.Count>0) sources.SelectedIndex=-1; return; }
                sources.SelectedIndex=Math.Max(0,Array.IndexOf(names,chosen.Name));
                FileInfo file=chosen;
                if(file.Name==source && file.LastWriteTimeUtc==last) return;
                if(file.Length>1048576) throw new InvalidDataException("数据文件过大");
                Row r;
                using(var stream=file.Open(FileMode.Open,FileAccess.Read,FileShare.ReadWrite|FileShare.Delete))
                using(var reader=new StreamReader(stream)) r=Parse(reader.ReadToEnd());
                if(source!=file.Name || (samples.Count>0 && Num(r,"frame")<Num(Current,"frame"))) {
                    ClearData(); source=file.Name; notice="";
                }
                last=file.LastWriteTimeUtc;
                r["sample_utc"]=last.ToString("o");
                if(samples.Count>0 && Num(Current,"total_hitches")>=0 &&
                    Num(r,"total_hitches")-Num(Current,"total_hitches")>Num(r,"hitches"))
                    notice="部分卡顿发生在未接收的采样周期";
                samples.Add(r);
                if(samples.Count>Limit) samples.RemoveAt(0);
                if(notice.StartsWith("读取失败")) notice="";
            } catch(Exception e) { online=false; notice="读取失败  "+e.Message; }
            finally {
                if(connected!=online || before!=last || priorNotice!=notice || sourceCount!=sources.Items.Count) UpdateControls();
            }
        }
    }
}
