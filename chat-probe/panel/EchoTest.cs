using System;
using System.IO;
using System.Drawing;
using System.Drawing.Imaging;
using System.Threading.Tasks;
using System.Collections.Generic;
using System.Linq;
internal static class EchoTest {
    static void Assert(bool ok){if(!ok)throw new Exception("echo panel assertion");}
    static void Main() {
        string prefix="2026-12-27T08:17:35.634Z pid=1234 tid=101 ECHO8 ";
        string code=Marker.Make(67477,102);
        string msg="backup ABCDEFGHIJK 102 1 3 1 "+code+" 2 - - -1 indexed object undefined absent";
        Snapshot view=Snapshot.FromLine(prefix+msg,1234);
        Assert(view!=null && !view.Native && view.CanRead && view.Digits==code);
        Assert(Snapshot.FromLine(prefix+msg,333)==null);
        Assert(Snapshot.FromLine(prefix+msg.Replace(" 102 "," 113 "),1234)==null);
        Assert(!Snapshot.FromLine(prefix+msg.Replace("1 3","1 2"),1234).CanRead);
        string wire=prefix+"match ABCDEFGHIJK 102 1 2 1 - -1 C model 1 ADJ1 object undefined absent";
        Assert(Snapshot.FromLine(wire,1234).Native);
        Assert(!Snapshot.FromLine(wire.Replace("model 1","model 0"),1234).Native);
        Assert(view.ModelNote.Contains("占位符") && view.DataNote.Contains("无界面扩展"));
        Assert(!Snapshot.FromLine(wire.Replace("C model","C reverse"),1234).Native);
        Assert(!Snapshot.FromLine(wire.Replace("C model","C data"),1234).Native);
        Assert(Snapshot.FromLine(wire.Replace("C model","C data").Replace("absent","line"),1234).Native);
        Assert(Snapshot.FromLine(wire.Replace("ECHO8","ECHO7"),1234)==null);
        List<string> matches=new List<string>();
        Marker.Parse("玩家：747 67477 102 95",matches.Add);
        Marker.Parse("747 67477 102 94",matches.Add);
        Assert(matches.Count==1 && matches[0]==code);
        var region=GameCrop.Region(new Rectangle(0,0,1920,1080));
        Assert(region.Width>500 && region.X>960 && region.Bottom<800);
        Console.WriteLine("PASS 0.8 panel parser, process ID, missing new row, numeric checksum, sample crop");
        using(var b=new Bitmap(376,272))
        using(var g=Graphics.FromImage(b)){
            EchoPanel.Draw(g,view,3,2,true,"","");
            b.Save("visible.png",ImageFormat.Png);
            EchoPanel.Draw(g,Snapshot.FromLine(wire,1234),0,0,false,"","");
            b.Save("native.png",ImageFormat.Png);
        }
        using(var b=new Bitmap(700,220))
        using(var g=Graphics.FromImage(b))
        using(var font=new Font("Arial",25,FontStyle.Bold,GraphicsUnit.Pixel)){
            g.Clear(Color.FromArgb(18,25,45));
            g.DrawString("TestA: 747 67477 102 95",font,Brushes.White,30,55);
            g.DrawString("TestB: 747 27566 113 45",font,Brushes.Yellow,30,113);
            matches.Clear();
            var read=new VisibleRead();
            int lines=read.Run(b,matches.Add).GetAwaiter().GetResult();
            Console.WriteLine("Synthetic Windows OCR lines={0} decoded={1}",lines,matches.Count);
            Assert(matches.Contains(code) && matches.Contains(Marker.Make(27566,113)));
            Console.WriteLine("PASS Windows OCR on synthetic 102 / 113 image");
        }
    }
}
