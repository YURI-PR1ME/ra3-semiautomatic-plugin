using System;
using System.IO;
using System.Text;
using System.Linq;
using System.Drawing;
using System.Drawing.Imaging;
using System.Windows.Forms;
using System.Diagnostics;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;
using System.Threading.Tasks;
using System.Text.RegularExpressions;

internal sealed class Snapshot {
    internal string Stage="opening",Trial="-",Code="-",Digits="-",Kind="-",Source="-";
    internal string Model="-",Record="-",Field="-",Helper="-";
    internal string ModelNote {
        get {
            if(Model=="indexed")return "行号正确 · 返回占位符";
            if(Model=="token")return "占位符 · 行号未确认";
            if(Model=="undefined" || Model=="null" || Model=="empty")return "没有返回值";
            if(Model=="-")return "等待新行";
            return Model=="ADJ1"?"有 ADJ1 字符串":"有返回值 · 未匹配";
        }
    }
    internal string DataNote {
        get {
            if(Helper=="token")return "字段返回占位符";
            if(Helper=="line" || Helper=="value")return "已读到字段 · 未匹配";
            if(Helper=="empty")return "返回对象的字段为空";
            if(Field=="token")return "控件属性为占位符";
            if(Field=="ADJ1" || Field=="value")return "控件属性可读 · 未匹配";
            if(Record=="object" && Helper=="absent")return "仅对象 · 无界面扩展";
            if(Record=="object")return "仅返回对象";
            return Record=="-"?"等待新行":"字段不可用";
        }
    }
    internal int Before=-1,Rows=-1,BackupBase=-1,MatchRow=-1;
    internal bool Sent;
    internal bool Native {get{return Stage=="match" && Sent && (Kind=="C" || Kind=="N") && MatchRow>=Before && Before>=0 &&
        MatchRow<Rows && (Source=="model" || Source=="text" || Source=="slice" || Source=="property" || Source=="arrayProp" || (Source=="data" && Helper=="line")) && (Kind=="C" || (Digits!="-" && MatchRow>=BackupBase && BackupBase>=0));}}
    internal bool CanRead {get{return Sent && (Stage=="backup" || Stage=="timeout") &&
        Digits!="-" && BackupBase>=0 && Rows>BackupBase;}}
    internal static Snapshot FromLine(string s,int pid) {
        if(s.Length<40 || !s.Substring(24).StartsWith(" pid="+pid+" tid=",StringComparison.Ordinal))return null;
        int ix=s.IndexOf(" ECHO8 ",StringComparison.Ordinal);
        if(ix<24 || !Regex.IsMatch(s.Substring(24,ix-24),@"^ pid=\d+ tid=\d+$"))return null;
        string[] f=s.Substring(ix+7).Trim().Split(' ');
        if(f.Length!=15 || (f[1]!="-" && !Regex.IsMatch(f[1],@"^[A-Za-z0-9_-]{11}$")))return null;
        var v=new Snapshot{Stage=f[0],Trial=f[1],Code=f[2],Sent=f[5]=="1",Digits=f[6],Kind=f[8],Source=f[9],Model=f[11],Record=f[12],Field=f[13],Helper=f[14]};
        if(!int.TryParse(f[3],out v.Before) || !int.TryParse(f[4],out v.Rows) ||
           !int.TryParse(f[7],out v.BackupBase) || !int.TryParse(f[10],out v.MatchRow))return null;
        if(v.Sent && (v.Trial=="-" || (v.Code!="102" && v.Code!="113")))return null;
        if(v.Digits!="-" && (!Regex.IsMatch(v.Digits,"^[0-9]{13}$") ||
            !Marker.Valid(v.Digits) || v.Digits.Substring(8,3)!=v.Code))return null;
        return v;
    }
}
internal static class GameCrop {
    [DllImport("user32.dll")] internal static extern bool SetProcessDPIAware();
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h,out uint id);
    [DllImport("user32.dll")] static extern bool GetClientRect(IntPtr h,out Rectangle r);
    [DllImport("user32.dll")] static extern bool ClientToScreen(IntPtr h,ref Point p);
    [DllImport("user32.dll")] static extern IntPtr WindowFromPoint(Point p);
    [DllImport("user32.dll")] static extern IntPtr GetAncestor(IntPtr h,uint flag);
    internal static Rectangle Region(Rectangle r) {
        return new Rectangle(r.X+r.Width*51/100,r.Y+r.Height*7/100,r.Width*48/100,r.Height*53/100);
    }
    static bool Area(int pid,out Rectangle r) {
        r=Rectangle.Empty;
        IntPtr h=GetForegroundWindow();uint owner;
        if(h==IntPtr.Zero || GetWindowThreadProcessId(h,out owner)==0 || owner!=pid)return false;
        Rectangle client;Point p=Point.Empty;
        if(!GetClientRect(h,out client) || client.Width<640 || client.Height<400 || !ClientToScreen(h,ref p))return false;
        client.Location=p;r=Region(client);
        if(!SystemInformation.VirtualScreen.Contains(r))return false;
        for(int i=0;i<=4;i++)for(int j=0;j<=4;j++)
            if(GetAncestor(WindowFromPoint(new Point(r.X+(r.Width-1)*i/4,r.Y+(r.Height-1)*j/4)),2)!=h)return false;
        return true;
    }
    internal static Bitmap Take(int pid) {
        Rectangle r,check;
        if(!Area(pid,out r))return null;
        var b=new Bitmap(r.Width,r.Height,PixelFormat.Format32bppArgb);
        try {
            using(var g=Graphics.FromImage(b))g.CopyFromScreen(r.Location,Point.Empty,r.Size,CopyPixelOperation.SourceCopy);
            if(Area(pid,out check) && r==check)return b;
        } catch {b.Dispose();throw;}
        b.Dispose();return null;
    }
}
internal sealed class EchoPanel : Form {
    readonly int pid;
    readonly string path=Path.Combine(AppDomain.CurrentDomain.BaseDirectory,"chat_probe.log");
    readonly Stopwatch clock=Stopwatch.StartNew();
    readonly Process game;
    readonly VisibleRead ocr=new VisibleRead();
    readonly Timer timer=new Timer{Interval=300};
    Snapshot view=new Snapshot();
    long offset,last,started,next;
    int frames,hits;
    bool ended,failed,busy,done;
    string partial="",hint="";
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)]
    static extern SafeFileHandle CreateFile(string path,uint access,uint share,IntPtr security,uint disposition,uint flags,IntPtr template);
    [DllImport("kernel32.dll")] static extern bool WriteFile(SafeFileHandle h,byte[] bytes,int count,out int written,IntPtr ov);
    void Record(string tag) {
        try {
            var line=Encoding.ASCII.GetBytes(DateTime.UtcNow.ToString("yyyy-MM-ddTHH:mm:ss.fffZ")+" pid="+pid+
                " PANEL8 "+tag+" trial="+view.Trial+" frames="+frames+" hits="+hits+"\r\n");
            using(var h=CreateFile(path,4,3,IntPtr.Zero,3,0,IntPtr.Zero)){
                int n;if(!h.IsInvalid)WriteFile(h,line,line.Length,out n,IntPtr.Zero);
            }
        } catch(IOException){}
    }
    internal EchoPanel(Process proc,long start) {
        game=proc;pid=proc.Id;offset=start;
        Text="副官   /   单机回显测试   0.8";
        AutoScaleMode=AutoScaleMode.None;
        ClientSize=new Size(376,272);FormBorderStyle=FormBorderStyle.FixedSingle;
        StartPosition=FormStartPosition.Manual;
        var area=Screen.PrimaryScreen.WorkingArea;
        Location=new Point(area.Left+12,area.Top+16);
        MaximizeBox=false;TopMost=true;DoubleBuffered=true;BackColor=Color.FromArgb(19,26,37);
        timer.Tick+=Tick;timer.Start();
        FormClosed+=(s,e)=>{timer.Stop();timer.Dispose();};
    }
    protected override bool ShowWithoutActivation {get{return true;}}
    void Apply(Snapshot v) {
        if(v.Trial!=view.Trial || v.Digits!=view.Digits) {
            frames=hits=0; done=false;hint="";
            started=clock.ElapsedMilliseconds;next=started+650;
        }
        view=v;last=clock.ElapsedMilliseconds;
    }
    void Read() {
        try {
            using(var f=new FileStream(path,FileMode.Open,FileAccess.Read,FileShare.ReadWrite|FileShare.Delete)){
                if(offset>f.Length) {offset=0;partial="";Apply(new Snapshot());}
                f.Position=offset;
                byte[] buf=new byte[65536];int n=f.Read(buf,0,buf.Length);offset+=n;
                var lines=(partial+Encoding.ASCII.GetString(buf,0,n)).Split('\n');
                partial=lines.Last();if(partial.Length>2048)partial="";
                foreach(var line in lines.Take(lines.Length-1)) {
                    var v=Snapshot.FromLine(line,pid);
                    if(v!=null)Apply(v);
                    if(line.Length>24 && line.Substring(24).StartsWith(" pid="+pid+" tid=") &&
                        line.Contains(" END "))failed=true;
                }
            }
        } catch(IOException){} catch(UnauthorizedAccessException){failed=true;}
    }
    bool Stale {get{return clock.ElapsedMilliseconds-last>6500;}}
    async void Tick(object sender,EventArgs args) {
        Read();ended=game.HasExited;Invalidate();
        if(ended || failed){timer.Stop();return;}
        long now=clock.ElapsedMilliseconds;
        if(busy || done || Stale || !view.CanRead || now<next)return;
        if(now-started>16500 || frames>=12) {
            done=true;Record("ocr=timeout");return;
        }
        var trial=view.Trial;var expected=view.Digits;
        busy=true;next=now+800;
        try {
            using(var frame=GameCrop.Take(pid)){
                if(frame==null){hint="请保持游戏前台，移开右侧遮挡";return;}
                bool found=false;
                int count=await ocr.Run(frame,s=>{if(s==expected)found=true;});
                if(IsDisposed || ended || failed || view.Trial!=trial || !view.CanRead || view.Digits!=expected)return;
                frames++;
                if(found)hits++;
                hint=count==0?"未识别到文字，请使用窗口模式":"正在核对本轮数字码";
                if(hits>=2){done=true;Record("ocr=matched");}
                else if(frames==1 || found)Record("ocr=sample lines="+count);
            }
        } catch(Exception e) {
            if(view.Trial==trial && !IsDisposed) {
                done=true;hint="画面读取不可用，请检查日志";
                Record("ocr=error type="+e.GetType().Name);
            }
        } finally {busy=false;if(!IsDisposed)Invalidate();}
    }
    internal static void Draw(Graphics g,Snapshot v,int frames,int hits,bool done,string hint,string fault) {
        var text=Color.FromArgb(238,245,253);var muted=Color.FromArgb(163,186,211);
        var green=Color.FromArgb(89,225,173);var blue=Color.FromArgb(118,204,255);var amber=Color.FromArgb(255,201,118);
        bool live=fault=="",ok=live && v.Native,visual=live && v.CanRead && hits>=2;
        string title="等待进入私人准备房";
        if(!live)title=fault;
        else if(ok)title=v.Kind=="C"?"原生回显成功 · 配置已匹配":"原生回显成功 · 数字码已匹配";
        else if(visual)title="画面回显成功 · 仅 OCR";
        else if(v.Stage=="opening")title="正在连接游戏";
        else if(v.Stage=="settings")title="请检查 102 / 113 设置";
        else if(v.Stage=="failed")title="提交或清空输入框失败";
        else if(v.Stage=="draft")title="有聊天草稿，暂停发送";
        else if(v.Stage=="focus")title="请切回游戏窗口";
        else if(v.Stage=="paused")title="房间界面暂不可用";
        else if(v.Stage=="reset")title="列表已重置，请按 F8 重测";
        else if(v.Stage=="list")title="未读取到聊天列表";
        else if(v.Stage=="waiting")title="正在记录已有聊天行";
        else if(done || v.Stage=="timeout")title="未匹配回显，可按 F8 重测";
        else if(v.CanRead)title="原生未匹配，核对画面中";
        else if(v.Sent)title="已提交，等待聊天列表回显";
        var accent=ok?green:visual?blue:amber;
        g.Clear(Color.FromArgb(19,26,37));
        using(var b=new SolidBrush(accent))g.FillRectangle(b,16,16,4,23);
        Label(g,30,11,20,accent,title,true);
        string preset=v.Code=="102"?"102  全局困难":v.Code=="113"?"113  指定残酷":"—";
        Label(g,17,50,14,muted,"本机     "+preset+"       聊天行     "+(v.Before<0?"—":v.Before+" → "+v.Rows),false);
        bool modelMatch=ok && v.Source=="model";
        string match="第 "+(v.MatchRow+1)+" 行匹配 · "+v.Source;
        string[] head={"本机提交","第 0 列","data 读取","画面备选"};
        string[] desc={v.Digits!="-"?"配置 + 数字码":v.Sent?"配置已提交":"等待提交",
          modelMatch?match:v.ModelNote,ok && !modelMatch?match:v.DataNote,
          visual?"本轮数字码已匹配两帧":ok?"无需识别":v.Digits=="-"?"待命":v.CanRead?
          "命中 "+hits+" / 2     已采样 "+frames+" 帧":"等待新增聊天行"};
        for(int i=0;i<4;i++){
            int y=81+i*37;
            using(var b=new SolidBrush(Color.FromArgb(30,41,56)))g.FillRectangle(b,12,y,352,34);
            Label(g,22,y+6,14,muted,head[i],false);
            Label(g,118,y+5,15,(i==1 && modelMatch) || (i==2 && ok && !modelMatch)?green:i==3 && visual?blue:text,desc[i],true);
        }
        string note=ok?"已从列表读回本轮内容   ·   未测试联机":
            visual?"未验证原生接口   ·   请保留 chat_probe.log":
            hint!="" && live && v.CanRead?hint:"仅限单人私人房   ·   不开局   ·   关窗不会卸载";
        Label(g,17,238,13,muted,note,false);
    }
    static void Label(Graphics g,int x,int y,int size,Color color,string s,bool bold){
        using(var font=new Font("Microsoft YaHei UI",size,bold?FontStyle.Bold:FontStyle.Regular,GraphicsUnit.Pixel))
        using(var brush=new SolidBrush(color))g.DrawString(s,font,brush,x,y);
    }
    protected override void OnPaint(PaintEventArgs e) {
        Draw(e.Graphics,view,frames,hits,done,hint,ended?"游戏已退出":failed?"测试端启动失败":Stale?"等待游戏界面刷新":"");
    }
    [STAThread] static void Main(string[] args) {
        int id;long start;
        if(args.Length!=2 || !int.TryParse(args[0],out id) || !long.TryParse(args[1],out start) || start<0){
            MessageBox.Show("请运行 chat_probe_injector.exe。");return;
        }
        GameCrop.SetProcessDPIAware();
        Application.EnableVisualStyles();
        try {
            using(var p=Process.GetProcessById(id)){
                if(!String.Equals(p.ProcessName,"ra3_1.12.game",StringComparison.OrdinalIgnoreCase))return;
                using(var panel=new EchoPanel(p,start))Application.Run(panel);
            }
        } catch(ArgumentException){MessageBox.Show("请确认游戏仍在运行。");}
    }
}
