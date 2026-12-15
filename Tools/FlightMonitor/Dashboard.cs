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
        void Plot(Graphics g,int x,int y,int w)
        {
            Box(g,Card,x,y,w,232);
            Label(g,"帧耗时    /    ms",x+18,y+13,160,Ink,15,true);
            int end=seek.Value, first=Math.Max(0,end-119);
            double top=20;
            string[] names={"总帧","游戏","渲染","GPU"};
            for(int k=0;k<4;k++) {
                Label(g,names[k]+"  "+Val(Current,Series[k]),x+w-368+k*88,y+15,86,Colors[k],12,true);
                for(int i=first;i<=end;i++) top=Math.Max(top,Num(samples[i],Series[k]));
            }
            top=Math.Ceiling(top/5)*5;
            int left=x+52,right=x+w-18,bottom=y+194;
            for(int i=0;i<=4;i++) {
                int dy=bottom-35*i;
                Label(g,(top*i/4).ToString("0.#"),x+14,dy-9,38,Muted,11);
                Box(g,Line,left,dy,right-left,1);
            }
            g.SmoothingMode=SmoothingMode.AntiAlias;
            for(int k=3;k>=0;k--) {
                PointF? prev=null;
                using(var pen=new Pen(Colors[k],k==0?2f:1.4f))
                for(int i=first;i<=end;i++) {
                    double v=Num(samples[i],Series[k]);
                    if(v<0) { prev=null; continue; }
                    PointF p=new PointF(right-(right-left)*(end-i)/(float)Math.Max(1,end-first),bottom-(float)(140*v/top));
                    if(prev.HasValue) g.DrawLine(pen,prev.Value,p);
                    if(i==end) g.DrawEllipse(pen,p.X-2,p.Y-2,4,4);
                    prev=p;
                }
            }
            Label(g,"最近 "+(end-first+1)+" 次采样     ·     每秒约 4 次",left,bottom+9,w-60,Muted,12);
        }
        void Breakdown(Graphics g,int x,int y,int w,int h)
        {
            Box(g,Card,x,y,w,h);
            Label(g,"游戏线程   /   模块耗时",x+18,y+13,240,Ink,15,true);
            Label(g,"ms / 帧    含子调用",x+w-146,y+15,140,Muted,12);
            var areas=(Row)Current["areas"];
            var keys=areas.Keys.Take(14).ToArray();
            double peak=Math.Max(.01,keys.Select(k=>Num(areas,k)).DefaultIfEmpty(0).Max());
            int col=(w-20)/2;
            for(int i=0;i<keys.Length;i++) {
                int a=x+17+i/7*col,b=y+50+(i%7)*Math.Min(39,(h-48)/7);
                double n=Num(areas,keys[i]);
                Label(g,keys[i],a,b,82,Ink);
                Box(g,Line,a+84,b+7,col-158,6);
                Box(g,n>=peak?Amber:Blue,a+84,b+7,(int)((col-158)*Math.Max(0,n)/peak),6);
                Label(g,Val(areas,keys[i],"0.000"),a+col-64,b,60,Muted,12);
            }
        }
        void Missions(Graphics g,int x,int y,int w,int h)
        {
            Box(g,Card,x,y,w,h);
            object[] tasks=Items(Current,"tasks"), events=Items(Current,"events");
            Label(g,"任务进度    /    "+tasks.Length,x+18,y+13,176,Ink,15,true);
            Label(g,tasks.Length>VisibleRows ? "滚轮浏览  "+(offset+1)+" – "+Math.Min(tasks.Length,offset+VisibleRows) : Str(Current,"career"),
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
                Label(g,Str(t,"step"),x+18,b+21,w-36,Muted,12);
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
            string[] heads={"平均帧率   FPS","P95   ms","P99   ms","内存 / 峰值   MiB","模拟时间   s"};
            string[] values={ms>0?(1000/ms).ToString("0"):"—",Val(r,"p95"),Val(r,"p99"),
                Val(r,"ram","0")+" / "+Val(r,"peak","0"),Val(r,"ut")+"  ×"+Val(r,"warp","0.##")};
            for(int i=0;i<5;i++) {
                int a=18+i*(w-24)/5,d=(w-24)/5-12;
                Box(g,Card,a,63,d,80);
                Label(g,heads[i],a+15,74,d-20,Muted);
                Label(g,values[i],a+15,98,d-18,i==0?Mint:Ink,i>=3?20:25,true);
            }
            int width=(w-48)*60/100;
            Plot(g,18,155,width);
            Breakdown(g,18,399,width,h-475);
            int x=30+width,rw=w-x-18;
            Box(g,Card,x,155,rw,103);
            Label(g,Str(r,"craft")+"    /    "+Val(r,"fleet","0")+" 条记录    "+Val(r,"links","0")+" 终端在线",x+18,168,rw-28,Mint,14,true);
            Label(g,"高度   "+Val(r,"altitude_m")+" m       速度   "+Val(r,"speed_mps")+" m/s",x+18,198,rw-28,Ink);
            Label(g,"燃料   "+Val(r,"fuel_kg")+" kg       电量   "+Val(r,"charge_ec")+" EC",x+18,224,rw-28,Muted);
            Missions(g,x,270,rw,h-346);
            Label(g,"PID "+Str(r,"pid")+"     /     帧 "+Str(r,"frame")+"     /     采样 "+(seek.Value+1)+" / "+samples.Count+
                (Str(r,"recording")=="True"?"     ● 游戏录制中":"")+"      "+notice,19,h-66,w-38,Muted,12);
        }
    }
}
