using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Linq;
using System.Windows.Forms;
using Row = System.Collections.Generic.Dictionary<string,object>;

namespace CosmFoundry
{
    sealed partial class MonitorWindow
    {
        static Color C(int rgb) { return Color.FromArgb(unchecked((int)0xff000000)|rgb); }
        static readonly Color Bg=C(0x0b111b), Card=C(0x131e2e), Line=C(0x243448),
            Ink=C(0xe5eff9), Muted=C(0x98b0c6), Mint=C(0x4be6c2), Blue=C(0x74bafa),
            Amber=C(0xffbd74), Pink=C(0xf68caa);
        static readonly Color[] Colors={Mint,Blue,Amber,Pink};
        static readonly string[] Series={"ms","gt","rt","gpu"};
        static string Str(Row r,string key)
        {
            object v;
            return r.TryGetValue(key,out v) ? Convert.ToString(v) : "—";
        }
        static object[] Items(Row r,string key)
        {
            object value;
            return r.TryGetValue(key,out value) ? (value is System.Collections.IList ? ((System.Collections.IList)value).Cast<object>().ToArray() : new object[0]) : new object[0];
        }
        static double Num(Row r,string key)
        {
            object v;
            if(!r.TryGetValue(key,out v) || !(v is int || v is long || v is decimal || v is double)) return -1;
            double n=Convert.ToDouble(v);
            return double.IsNaN(n) || double.IsInfinity(n) || Math.Abs(n)>1e18 ? -1 : n;
        }
        static string Val(Row r,string key,string format="0.0")
        {
            double n=Num(r,key);
            return n<0 && !(key=="altitude_m" && r.ContainsKey(key)) ? "—" : n.ToString(format);
        }
        static void Box(Graphics g,Color color,int x,int y,int w,int h)
        {
            if(w<=0 || h<=0) return;
            using(var b=new SolidBrush(color)) g.FillRectangle(b,x,y,w,h);
        }
        static void Label(Graphics g,string s,int x,int y,int w,Color color,int size=13,bool bold=false)
        {
            using(var f=new Font("Microsoft YaHei UI",size,bold?FontStyle.Bold:FontStyle.Regular,GraphicsUnit.Pixel))
                TextRenderer.DrawText(g,s,f,new Rectangle(x,y,w,size+10),color,
                    TextFormatFlags.NoPrefix|TextFormatFlags.EndEllipsis|TextFormatFlags.SingleLine|TextFormatFlags.NoPadding);
        }
        int VisibleRows { get { return Math.Min(8,(ClientSize.Height-437)/60); } }
        enum Mode { Frame, Stall, Memory, Module }
        Mode mode;
        string module="Vessel";
        readonly Dictionary<Rectangle,string> rows=new Dictionary<Rectangle,string>();
        readonly string[] tabs={"帧耗时","卡顿","内存","模块"};
        static Row Areas(Row r,bool worst)
        {
            object o;
            return r.TryGetValue(worst?"worst_areas":"areas",out o) ? o as Row : null;
        }
        double Metric(Row r,string key)
        {
            if(key!="avg_area" && key!="slow_area") return Num(r,key);
            var areas=Areas(r,key=="slow_area");
            return areas==null ? -1 : Num(areas,module);
        }
        void Jump(int direction)
        {
            int i=seek.Value;
            if(direction<0 && !offline && !frozen) i++;
            for(i+=direction;i>=0 && i<samples.Count;i+=direction) {
                if(Num(samples[i],"hitches")<1) continue;
                frozen=!offline;
                mode=Mode.Stall;
                seek.Value=i;
                notice="";
                UpdateControls();
                return;
            }
            notice="该方向没有其他卡顿采样";
            Invalidate();
        }
        protected override void OnMouseDown(MouseEventArgs e)
        {
            base.OnMouseDown(e);
            if(samples.Count==0 || e.Button!=MouseButtons.Left) return;
            if(e.Y>=161 && e.Y<=193 && e.X>=32 && e.X<240) {
                mode=(Mode)((e.X-32)/52);
                Invalidate();
                return;
            }
            foreach(var row in rows) if(row.Key.Contains(e.Location)) {
                module=row.Value;
                mode=Mode.Module;
                Invalidate();
                return;
            }
        }
        void Plot(Graphics g,int x,int y,int w)
        {
            Box(g,Card,x,y,w,232);
            for(int i=0;i<4;i++) {
                int a=x+14+i*52;
                Label(g,tabs[i],a,y+12,50,i==(int)mode?Mint:Muted,13,true);
                if(i==(int)mode) Box(g,Mint,a,y+35,40,2);
            }
            int end=seek.Value, first=Math.Max(0,end-119);
            string[] keys=Series, names={"均值","游戏","渲染","GPU"};
            string unit="ms";
            switch(mode) {
                case Mode.Stall:
                    keys=new[]{"worst_ms","budget_ms","hitch_ms"};
                    names=new[]{"最慢","预算","阈值"};
                    break;
                case Mode.Memory:
                    keys=new[]{"ram","peak"}; names=new[]{"当前驻留","进程峰值"}; unit="MiB";
                    break;
                case Mode.Module:
                    keys=new[]{"avg_area","slow_area"}; names=new[]{module+" 均值","最慢帧内"}; break;
            }
            double top=0, low=double.MaxValue;
            int slot=(w-248)/keys.Length;
            for(int k=0;k<keys.Length;k++) {
                double value=Metric(Current,keys[k]);
                Label(g,names[k]+" "+(value<0?"—":value.ToString(mode==Mode.Module?"0.000":"0.#")),
                    x+235+k*slot,y+13,slot-2,Colors[k],12,true);
                for(int i=first;i<=end;i++) {
                    double v=Metric(samples[i],keys[k]);
                    if(v>=0) { top=Math.Max(top,v); low=Math.Min(low,v); }
                }
            }
            if(mode==Mode.Memory && low<=top) { low=Math.Max(0,Math.Floor(low)-1); top=Math.Ceiling(top)+1; }
            else { low=0; top=Math.Max(mode==Mode.Module?.01:1,top*1.08); }
            int left=x+60,right=x+w-18,bottom=y+183;
            for(int i=0;i<=4;i++) {
                int dy=bottom-32*i;
                Label(g,(low+(top-low)*i/4).ToString(top<1?"0.000":top>100?"0":"0.#"),x+12,dy-9,47,Muted,11);
                Box(g,Line,left,dy,right-left,1);
            }
            Label(g,unit,x+12,y+30,48,Muted,11);
            g.SmoothingMode=SmoothingMode.AntiAlias;
            for(int k=keys.Length-1;k>=0;k--) {
                PointF? prev=null;
                using(var pen=new Pen(Colors[k],k==0?2f:1.4f))
                for(int i=first;i<=end;i++) {
                    double v=Metric(samples[i],keys[k]);
                    if(v<0) { prev=null; continue; }
                    PointF p=new PointF(right-(right-left)*(end-i)/(float)Math.Max(1,end-first),bottom-(float)(128*(v-low)/(top-low)));
                    if(prev.HasValue) g.DrawLine(pen,prev.Value,p);
                    if(i==end) g.DrawEllipse(pen,p.X-2,p.Y-2,4,4);
                    if(k==0 && Num(samples[i],"hitches")>0) Box(g,Pink,(int)p.X-2,bottom+4,5,5);
                    prev=p;
                }
            }
            Row r=Current;
            string caption=Num(r,"intervals")>0
                ? "最慢 #"+Str(r,"worst_frame")+"   "+Val(r,"worst_ms")+" ms     超预算 "+Str(r,"over_budget")+"/"+Str(r,"intervals")+
                  "     卡顿 "+Str(r,"hitches")+" 次   /   累计 "+Str(r,"total_hitches")+" 次"
                : "当前采样没有逐帧统计";
            Label(g,caption,x+16,y+199,w-24,Num(r,"hitches")>0?Pink:Muted,12);
        }
        void Breakdown(Graphics g,int x,int y,int w,int h)
        {
            Box(g,Card,x,y,w,h);
            rows.Clear();
            bool slow=mode==Mode.Stall && Areas(Current,true)!=null;
            Label(g,slow?"最慢帧   /   点击模块查看趋势":"周期均值   /   点击模块查看趋势",x+18,y+13,w-170,Ink,15,true);
            Label(g,"ms / 帧    含子调用",x+w-146,y+15,140,Muted,12);
            var areas=Areas(Current,slow);
            var keys=areas.Keys.Take(14).ToArray();
            double peak=Math.Max(.01,keys.Select(k=>Num(areas,k)).DefaultIfEmpty(0).Max());
            int col=(w-20)/2;
            for(int i=0;i<keys.Length;i++) {
                int a=x+17+i/7*col,b=y+50+(i%7)*Math.Min(39,(h-48)/7);
                double n=Num(areas,keys[i]);
                rows[new Rectangle(a,b-2,col-4,23)]=keys[i];
                Label(g,keys[i],a,b,82,mode==Mode.Module && keys[i]==module ? Mint:Ink);
                Box(g,Line,a+84,b+7,col-158,6);
                Box(g,n>=peak?Amber:Blue,a+84,b+7,(int)((col-158)*Math.Max(0,n)/peak),6);
                Label(g,Val(areas,keys[i],"0.000"),a+col-64,b,60,Muted,12);
            }
        }
        void Diagnostics(Graphics g,int x,int y,int w,int h)
        {
            Row r=Current;
            Box(g,Card,x,y,w,h);
            string diagnosis=Str(r,"diagnosis");
            Label(g,"诊断    /    "+diagnosis,x+16,y+13,w-28,diagnosis=="No alert"?Mint:Amber,15,true);
            string rate=r.ContainsKey("ram_rate")?Num(r,"ram_rate").ToString("+0.0;-0.0;0.0")+" MiB/min":"—";
            string[] lines={
                "线程等待    GT "+Val(r,"gt_wait")+"   RT "+Val(r,"rt_wait")+"    RHI 耗时 "+Val(r,"rhi_ms")+" ms",
                "任务图线程 "+Val(r,"workers","0")+"      内存趋势 "+rate,
                "PQS    缓存 "+Val(r,"chunks","0")+"    排队 "+Val(r,"queued","0")+"    在途 "+Val(r,"pending","0")+"    失败 "+Val(r,"failed_builds","0"),
                "地形任务    等待 "+Val(r,"queue_ms","0.00")+"    构建 "+Val(r,"worker_ms","0.00")+" ms",
                "飞行器    实体 "+Val(r,"actors","0")+"    托管实体 "+Val(r,"rails_actors","0")+"    记录 "+Val(r,"fleet","0"),
                "FLEET    飞行器 "+Val(r,"vessels","0")+"    碎块 "+Val(r,"debris","0")+"    最近实体 "+Val(r,"nearest_entity_m","0")+" m",
                "通信    在线 "+Val(r,"links","0")+" / "+Val(r,"terminals","0")+"     最大跳数 "+Val(r,"max_hops","0")
            };
            for(int i=0;i<lines.Length;i++)
                Label(g,lines[i],x+16,y+47+i*24,w-25,i==1 && Num(r,"growth")==1?Pink:Ink,13);
            Box(g,Line,x+16,y+201,w-32,1);
            Row passes=GpuPasses(r);
            Label(g,"GPU    /    忙碌时间均值  ·  ms",x+16,y+215,w-22,Blue,14,true);
            if(passes==null || passes.Count==0) {
                Label(g,"暂无阶段计时。可在游戏控制台执行 stat gpu",x+16,y+250,w-26,Muted,13);
                return;
            }
            int count=Math.Max(1,(h-253)/24);
            passOffset=Math.Min(passOffset,Math.Max(0,passes.Count-count));
            var keys=passes.Keys.OrderByDescending(k=>Num(passes,k)).ToArray();
            double max=Math.Max(0.01,Num(passes,keys[0]));
            int b=y+249;
            foreach(var key in keys.Skip(passOffset).Take(count)) {
                Label(g,key,x+16,b,w-214,Ink,12);
                Box(g,Line,x+w-186,b+7,104,5);
                Box(g,Mint,x+w-186,b+7,(int)(104*Math.Max(0,Num(passes,key))/max),5);
                Label(g,Val(passes,key,"0.000"),x+w-72,b,64,Muted,12);
                b+=24;
            }
            Label(g,(passOffset+1)+" – "+Math.Min(keys.Length,passOffset+count)+" / "+keys.Length,x+w-112,y+214,102,Muted,12);
        }
        void Telemetry(Graphics g,int x,int y,int w,int h)
        {
            Row r=Current;
            Box(g,Card,x,y,w,h);
            string exportOn=Str(r,"telemetry_export_on");
            bool on=exportOn=="True"||exportOn=="true";
            Label(g,"飞行遥测    /    可视化",x+18,y+13,w-190,Ink,15,true);
            Label(g,on?"自动导出 开":"自动导出 关",x+w-150,y+15,140,on?Mint:Amber,12,true);
            int b=y+44;
            string next=Str(r,"next_event");
            Label(g,"任务   "+Str(r,"task_kind")+"   ["+Str(r,"task_phase")+"]",x+18,b,w-36,Ink,13,true); b+=22;
            Label(g,"下一事件   "+((next=="—"||next.Length==0)?"无计划事件":next),x+18,b,w-36,Amber,12); b+=22;
            string owns=Str(r,"autopilot_owns");
            bool board=owns=="True"||owns=="true"||owns=="1";
            string hasAttText=Str(r,"autopilot_has_attitude");
            bool hasAtt=hasAttText=="True"||hasAttText=="true"||hasAttText=="1";
            string att=hasAtt?Val(r,"autopilot_attitude_error_deg")+"°":"—";
            double cmd=Num(r,"autopilot_cmd_throttle"), actual=Num(r,"autopilot_actual_throttle");
            string cmdText=cmd<0?"手动":(cmd*100).ToString("0")+"%";
            string actualText=actual<0?"—":(actual*100).ToString("0")+"%";
            Label(g,"自动驾驶   "+Str(r,"autopilot_program")+"   ["+Str(r,"autopilot_phase")+"]",x+18,b,w-36,board?Amber:Ink,13,true); b+=21;
            Label(g,"控制权   "+(board?"ONBOARD":"MANUAL")+"      姿态误差 "+att+"      油门 命令 "+cmdText+" / 实际 "+actualText,x+18,b,w-36,Muted,12); b+=24;

            double net=Num(r,"net_ec_per_s");
            string netText=r.ContainsKey("net_ec_per_s")&&net>-1e17?((net>=0?"+":"")+net.ToString("0.0")+"/s"):"—";
            Label(g,"电量   "+Val(r,"charge_ec","0")+"/"+Val(r,"charge_capacity_ec","0")+" EC   "+netText+
                "      热量   "+Val(r,"heat_k","0")+"/"+Val(r,"heat_limit_k","0")+" K   隔热 "+Val(r,"heat_shield_coverage","0%"),
                x+18,b,w-36,net<-1e-6?Amber:Ink,12); b+=20;
            double joint=Num(r,"max_joint_utilization");
            Label(g,"接头利用率   "+Val(r,"max_joint_utilization","0.00")+"      总 Δv   "+Val(r,"total_dv_mps","0")+
                " m/s      当前级 Δv   "+Val(r,"current_stage_dv_mps","0")+" m/s",
                x+18,b,w-36,joint>0.35?Amber:Ink,12); b+=22;

            object[] alarms=Items(r,"alarms");
            if(alarms.Length==0) {
                Label(g,"报警   无",x+18,b,w-36,Muted,12); b+=20;
            } else {
                int shown=Math.Min(alarms.Length,3);
                for(int i=0;i<shown;i++) {
                    var a=alarms[i] as Row;
                    if(a==null) continue;
                    bool crit=Num(a,"severity")>=2;
                    Label(g,(i==0?"报警   ":"       ")+Str(a,"text"),x+18,b,w-36,crit?Pink:Amber,12,true);
                    b+=19;
                }
                if(alarms.Length>shown) { Label(g,"       +"+(alarms.Length-shown)+" 条",x+18,b,w-36,Muted,11); b+=19; }
                b+=2;
            }

            string panels=Str(r,"viz_panels");
            if(panels=="—"||panels.Length==0) panels="无";
            string hub=Str(r,"viz_hub_open");
            bool hubOn=hub=="True"||hub=="true"||hub=="1";
            Label(g,"可视化   "+Val(r,"viz_panels_open","0")+"/6 窗口   ["+panels+"]   HUB "+(hubOn?"开":"关"),x+18,b,w-36,Blue,12); b+=20;
            string nav=Str(r,"nav_target");
            Label(g,"快照 "+Val(r,"viz_snapshot_ms","0.00")+" ms   绘制 "+Val(r,"viz_paint_ms","0.00")+" ms   导航目标 "+(nav=="—"?"无":nav),
                x+18,b,w-36,Muted,12); b+=22;

            string exportFile=Str(r,"telemetry_export_file");
            Label(g,"导出  "+(on?"ON   ":"OFF  ")+(exportFile=="—"?"(no file)":exportFile),x+18,b,w-36,on?Mint:Muted,12); b+=19;
            Label(g,"      样本 "+Val(r,"telemetry_samples","0")+"   事件 "+Val(r,"telemetry_events","0")+
                "   轮转 "+Val(r,"telemetry_rotations","0")+"   环 "+Val(r,"telemetry_ring_samples","0")+
                " 样本 / "+Val(r,"telemetry_ring_events","0")+" 事件",x+18,b,w-36,Muted,12); b+=22;

            Label(g,"最近飞行事件",x+18,b,w-36,Ink,14,true); b+=24;
            object[] flight=Items(r,"recent_events");
            if(flight.Length==0) Label(g,"暂无飞行事件",x+18,b,w-36,Muted,12);
            for(int i=flight.Length-1;i>=0 && b+19<=y+h;i--) {
                var ev=flight[i] as Row;
                if(ev==null) continue;
                double ep=Num(ev,"epoch"), ut=Num(r,"ut");
                string dt=ep>=0&&ut>=0?"T-"+Math.Max(0,ut-ep).ToString("0")+"s":"—";
                bool warn=Str(ev,"warning")=="True"||Str(ev,"warning")=="true";
                Label(g,dt+"   "+Str(ev,"kind")+"   "+Str(ev,"vessel")+"   "+Str(ev,"detail"),x+18,b,w-36,warn?Amber:Muted,11);
                b+=19;
            }
        }
        int fleetOffset=0;
        void Fleet(Graphics g,int x,int y,int w,int h)
        {
            Row r=Current;
            Box(g,Card,x,y,w,h);
            var entities=Items(r,"entities");
            Label(g,"舰队   飞行器 "+Val(r,"vessels","0")+"   碎块 "+Val(r,"debris","0")+
                "   最近实体 "+Val(r,"nearest_entity_m","0")+" m",x+16,y+10,w-28,Amber,13,true);
            if(entities.Length==0) {
                Label(g,"暂无其他实体",x+16,y+40,w-26,Muted,12);
                return;
            }
            Label(g,"名称",x+16,y+34,110,Muted,11);
            Label(g,"类型",x+130,y+34,48,Muted,11);
            Label(g,"SOI",x+182,y+34,78,Muted,11);
            Label(g,"距离 km",x+264,y+34,72,Muted,11);
            Label(g,"速度 m/s",x+340,y+34,72,Muted,11);
            Label(g,"质量 kg",x+416,y+34,76,Muted,11);
            int rows=(h-52)/22;
            fleetOffset=Math.Max(0,Math.Min(fleetOffset,Math.Max(0,entities.Length-rows)));
            int b=y+52;
            foreach(var item in entities.Skip(fleetOffset).Take(Math.Max(1,rows))) {
                var e=item as Row;
                if(e==null) continue;
                bool debris=Str(e,"kind")=="debris";
                Label(g,Str(e,"id").Length>14?Str(e,"id").Substring(0,14):Str(e,"id"),x+16,b,110,debris?Amber:Ink,11);
                Label(g,debris?"碎块":"飞船",x+130,b,48,debris?Amber:Ink,11);
                Label(g,Str(e,"soi").Length>9?Str(e,"soi").Substring(0,9):Str(e,"soi"),x+182,b,78,Muted,11);
                Label(g,Val(e,"distance_m","0")=="" ? "" : (Num(e,"distance_m")/1000.0).ToString("0.0"),x+264,b,72,Ink,11);
                Label(g,Num(e,"speed_mps").ToString("0.0"),x+340,b,72,Ink,11);
                Label(g,Num(e,"mass_kg").ToString("0"),x+416,b,76,Muted,11);
                b+=22;
            }
            Label(g,(fleetOffset+1)+" - "+Math.Min(entities.Length,fleetOffset+rows)+" / "+entities.Length,x+16,y+h-20,140,Muted,10);
        }
        protected override void OnMouseWheel(MouseEventArgs e)
        {
            base.OnMouseWheel(e);
            fleetOffset=Math.Max(0,fleetOffset-(e.Delta>0?1:-1)*2);
            Invalidate();
        }
        void Missions(Graphics g,int x,int y,int w,int h)
        {
            Box(g,Card,x,y,w,h);
            object[] tasks=Items(Current,"tasks"), events=Items(Current,"events");
            Label(g,"任务进度    /    "+tasks.Length,x+18,y+13,176,Ink,15,true);
            Label(g,tasks.Length>VisibleRows ? "滚轮浏览  "+(offset+1)+" – "+Math.Min(tasks.Length,offset+VisibleRows) : Str(Current,"career")+(Current.ContainsKey("research_credit")?"   +"+Val(Current,"research_credit","0"):""),
                x+w-161,y+15,148,Muted,12);
            int b=y+49;
            offset=Math.Min(offset,Math.Max(0,tasks.Length-VisibleRows));
            foreach(var t in tasks.Skip(offset).Take(VisibleRows).OfType<Row>()) {
                string status=Str(t,"status");
                Color col=status=="RUNNING"?Blue:status=="COMPLETE"?Mint:status=="FAILED"?Pink:Muted;
                double p=Math.Max(0,Math.Min(1,Num(t,"progress")));
                Label(g,Str(t,"title"),x+18,b,w-168,Ink,14,true);
                Label(g,status,x+w-141,b,90,col,12,true);
                Label(g,p.ToString("0%"),x+w-53,b,50,col,12);
                Label(g,Str(t,"step"),x+18,b+21,w-116,Muted,12);
                if(Num(t,"reward_research")>0) Label(g,"科研 +"+Val(t,"reward_research","0"),x+w-91,b+21,86,Muted,12);
                Box(g,Line,x+18,b+43,w-36,3);
                Box(g,col,x+18,b+43,(int)((w-36)*p),3);
                b+=60;
            }
            Label(g,"最近事件",x+18,b+5,w-36,Ink,14,true);
            b+=34;
            if(events.Length==0) Label(g,"等待任务事件",x+18,b,w-36,Muted);
            foreach(var v in events.Reverse()) {
                if(b+21>y+h) break;
                Label(g,"›   "+v,x+18,b,w-36,Muted,12); b+=21;
            }
        }
        protected override void OnPaint(PaintEventArgs e)
        {
            base.OnPaint(e);
            Graphics g=e.Graphics;
            int w=ClientSize.Width,h=ClientSize.Height;
            Box(g,Mint,20,19,4,24);
            Label(g,"COSM   /   飞行监测",36,16,220,Ink,19,true);
            string state=offline?"回放":frozen?"已冻结":online?"实时连接":samples.Count>0?"已断线 · 最后采样":"等待游戏";
            Label(g,state,248,22,170,offline||frozen||!online?Amber:Mint,13,true);
            if(samples.Count==0) {
                Label(g,"等待 CosmFoundry 发布遥测数据",40,164,w-80,Ink,24,true);
                Label(g,"启动游戏后会自动连接，也可打开保存的 .jsonl 文件回看。",40,218,w-80,Muted,15);
                Label(g,folder,40,269,w-80,Blue);
                Label(g,notice,40,305,w-80,Amber);
                return;
            }
            Row r=Current;
            double ms=Num(r,"ms");
            string taskKind=Str(r,"task_kind"), taskPhase=Str(r,"task_phase");
            string[] heads={"平均帧率   FPS","P95   ms","P99   ms","内存 / 峰值   MiB","模拟时间   s","任务   "+taskKind};
            string[] values={ms>0?(1000/ms).ToString("0"):"—",Val(r,"p95"),Val(r,"p99"),
                Val(r,"ram","0")+" / "+Val(r,"peak","0"),Val(r,"ut")+"  ×"+Val(r,"warp","0.##"),taskPhase=="—"?"—":taskPhase};
            for(int i=0;i<6;i++) {
                int a=18+i*(w-24)/6,d=(w-24)/6-12;
                Box(g,Card,a,63,d,80);
                Label(g,heads[i],a+15,74,d-20,Muted);
                Label(g,values[i],a+15,98,d-18,i==0?Mint:Ink,i>=3?20:25,true);
            }
            int width=(w-48)*60/100;
            Plot(g,18,155,width);
            Breakdown(g,18,399,width,Math.Max(110,h-475-190));
            int x=30+width,rw=w-x-18;
            Box(g,Card,x,155,rw,130);
            Label(g,Str(r,"craft")+"    /    "+Val(r,"fleet","0")+" 条记录    "+Val(r,"links","0")+" 终端在线",x+18,168,rw-28,Mint,14,true);
            // Current body (SOI) first: altitude and speed mean nothing without it.
            Label(g,"当前 SOI   "+Str(r,"soi")+"        SOI 半径   "+Val(r,"soi_radius_m","0.0e0")+" m       自转   "+Val(r,"body_rotation_s","0")+" s",x+18,196,rw-28,Ink,13,true);
            Label(g,"高度   "+Val(r,"altitude_m","0")+" m       轨道速度 "+Val(r,"speed_mps","0")+" m/s       地表速度 "+Val(r,"surface_speed_mps","0")+" m/s",x+18,220,rw-28,Ink,12);
            Label(g,"远点   "+Val(r,"orbit_apo_m","0")+" m       近点   "+Val(r,"orbit_peri_m","0")+" m       偏心率   "+Val(r,"orbit_e","0.###"),x+18,242,rw-28,Muted,12);
            Label(g,"燃料   "+Val(r,"fuel_kg")+" kg       电量   "+Val(r,"charge_ec")+" EC       对接   "+Str(r,"docked")+"       损伤   "+Str(r,"impact_damage"),x+18,264,rw-28,Muted);
            Fleet(g,18,Math.Max(520,h-190),width,170);
            if(side==1) Diagnostics(g,x,292,rw,h-368);
            else if(side==2) Telemetry(g,x,292,rw,h-368);
            else Missions(g,x,292,rw,h-368);
            Label(g,"PID "+Str(r,"pid")+"     /     帧 "+Str(r,"frame")+"     /     采样 "+(seek.Value+1)+" / "+samples.Count+
                (Str(r,"recording")=="True"?"     ● 游戏录制中":"")+"      "+notice,19,h-66,w-246,Muted,12);
        }
    }
}
