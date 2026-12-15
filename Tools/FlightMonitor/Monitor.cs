using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.IO;
using System.Linq;
using System.Web.Script.Serialization;
using System.Windows.Forms;
using Row = System.Collections.Generic.Dictionary<string,object>;

namespace CosmFoundry
{
    sealed partial class MonitorWindow : Form
    {
        readonly string folder;
        readonly JavaScriptSerializer json = new JavaScriptSerializer { MaxJsonLength=1048576 };
        readonly List<Row> samples = new List<Row>();
        readonly ComboBox sources = new ComboBox();
        readonly TrackBar seek = new TrackBar();
        readonly Timer timer = new Timer { Interval=250 };
        readonly Button pause, open, save;
        DateTime pulse, last;
        string source="", notice="";
        bool offline, frozen, online;
        int offset;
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
        MonitorWindow(string[] args)
        {
            folder=Path.GetFullPath(Arg(args,"--dir") ?? Path.Combine(AppDomain.CurrentDomain.BaseDirectory,@"..\Telemetry"));
            screenshot=Arg(args,"--snapshot");
            pid=Arg(args,"--pid");
            int.TryParse(Arg(args,"--samples"),out takeAfter);
            Text="CosmFoundry   /   Flight Monitor";
            BackColor=Bg;
            ForeColor=Ink;
            Font=new Font("Microsoft YaHei UI",9);
            DoubleBuffered=true;
            ResizeRedraw=true;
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
            sources.SelectionChangeCommitted+=delegate { source=""; Poll(); };
            Controls.Add(sources);
            pause=Action("冻结",330,delegate { frozen=!frozen; UpdateControls(); });
            save=Action("保存历史",224,Save);
            open=Action("打开回放",118,Open);
            seek.SetBounds(18,ClientSize.Height-41,ClientSize.Width-36,32);
            seek.Anchor=AnchorStyles.Left|AnchorStyles.Right|AnchorStyles.Bottom;
            seek.TickStyle=TickStyle.None;
            seek.Scroll+=delegate { offset=0; Invalidate(); };
            Controls.Add(seek);
            MouseWheel+=delegate(object sender,MouseEventArgs e) {
                if(samples.Count==0) return;
                int n=Items(Current,"tasks").Length;
                offset=Math.Min(Math.Max(0,n-VisibleRows),Math.Max(0,offset-Math.Sign(e.Delta)));
                Invalidate();
            };
            string file=Arg(args,"--file");
            if(file!=null) LoadFile(file);
            UpdateControls();
            var start=DateTime.UtcNow;
            timer.Tick+=delegate {
                Poll();
                if(screenshot==null) return;
                if(samples.Count>=Math.Max(1,takeAfter)) {
                    using(var bmp=new Bitmap(Width,Height)) {
                        DrawToBitmap(bmp,new Rectangle(0,0,Width,Height));
                        bmp.Save(screenshot,System.Drawing.Imaging.ImageFormat.Png);
                    }
                    if(!offline) WriteFile(Path.ChangeExtension(screenshot,"jsonl"));
                    Close();
                } else if((DateTime.UtcNow-start).TotalSeconds>60) { Environment.ExitCode=2; Close(); }
            };
            timer.Start();
            FormClosed+=delegate { timer.Dispose(); };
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
            Invalidate();
        }
        void ClearData()
        {
            offset=0; samples.Clear(); last=DateTime.MinValue; seek.Value=0;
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
            if(offline) { offline=false; source=""; ClearData(); Poll(); return; }
            using(var dlg=new OpenFileDialog {Filter="监测历史|*.jsonl;*.json"})
                if(dlg.ShowDialog(this)==DialogResult.OK) LoadFile(dlg.FileName);
        }
        void WriteFile(string path)
        {
            File.WriteAllLines(path,samples.Select(r=>json.Serialize(r)));
        }
        void Save(object sender,EventArgs e)
        {
            using(var dlg=new SaveFileDialog {Filter="监测历史|*.jsonl",FileName="Cosm-"+DateTime.Now.ToString("yyyyMMdd-HHmmss")+".jsonl"})
                if(dlg.ShowDialog(this)==DialogResult.OK) {
                    try { WriteFile(dlg.FileName); notice="已保存 "+Path.GetFileName(dlg.FileName); }
                    catch(Exception ex) { notice=ex.Message; }
                    Invalidate();
                }
        }
        void Poll()
        {
            if(offline) return;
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
                var files=new DirectoryInfo(folder).GetFiles("live-*.json")
                    .Where(f=>pid==null || f.Name=="live-"+pid+".json")
                    .Where(f=>(now-f.LastWriteTimeUtc).Duration().TotalSeconds<4)
                    .OrderBy(f=>f.Name).ToArray();
                var names=files.Select(f=>f.Name).ToArray();
                if(!names.SequenceEqual(sources.Items.Cast<string>())) {
                    sources.Items.Clear(); sources.Items.AddRange(names);
                    if(files.Length>0) sources.SelectedIndex=Math.Max(0,Array.IndexOf(names,source));
                }
                online=files.Length>0;
                if(!online) return;
                FileInfo file=files[sources.SelectedIndex];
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
                samples.Add(r);
                if(samples.Count>Limit) samples.RemoveAt(0);
                if(notice.StartsWith("读取失败")) notice="";
            } catch(Exception e) { online=false; notice="读取失败  "+e.Message; }
            finally { UpdateControls(); }
        }
    }
}
