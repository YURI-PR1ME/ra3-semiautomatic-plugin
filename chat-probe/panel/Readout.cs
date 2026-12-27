using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using Windows.Storage.Streams;
using System.Threading.Tasks;
using System.Text;
using System.Text.RegularExpressions;
using Windows.Media.Ocr;
using Windows.Graphics.Imaging;
using Windows.Globalization;

internal static class Marker {
    // The checksum rejects misreads. It authenticates neither the message nor the sender.
    static readonly Regex digits = new Regex(@"(?<![0-9])7\s*4\s*7(?:\s*[0-9]){10}(?![0-9])", RegexOptions.CultureInvariant);
    internal static string Make(int id, int code) {
        if (id < 10000 || id > 99999 || (code != 102 && code != 113)) throw new ArgumentException();
        string s = "747"+id.ToString("D5")+code.ToString("D3");
        return s + (98-(long.Parse(s)*100)%97).ToString("D2");
    }
    internal static string Display(string s) {
        return s.Substring(0,3)+" "+s.Substring(3,5)+" "+s.Substring(8,3)+" "+s.Substring(11,2);
    }
    internal static bool Valid(string s) {
        long n;
        if(s.Length!=13 || !s.StartsWith("747",StringComparison.Ordinal) || !long.TryParse(s,out n)) return false;
        int id=int.Parse(s.Substring(3,5)),code=int.Parse(s.Substring(8,3));
        return id>=10000 && (code==102 || code==113) && Make(id,code)==s;
    }
    // Never persist recognized labels or unrelated text.
    internal static void Parse(string line, Action<string> record) {
        if(String.IsNullOrWhiteSpace(line))return;
        foreach(Match m in digits.Matches(line.Normalize(NormalizationForm.FormKC))) {
            var code=Regex.Replace(m.Value,@"\s+","");
            if(Valid(code))record(code);
        }
    }
}
internal sealed class VisibleRead {
    OcrEngine engine;
    internal static Bitmap Scale(Bitmap b) {
        int ratio=Math.Max(1,Math.Min(3,Math.Min(3600/b.Width,2400/b.Height)));
        var output=new Bitmap(b.Width*ratio,b.Height*ratio,PixelFormat.Format32bppArgb);
        using(var g=Graphics.FromImage(output)) {
            g.InterpolationMode=InterpolationMode.HighQualityBicubic;
            g.PixelOffsetMode=PixelOffsetMode.HighQuality;
            g.DrawImage(b,0,0,output.Width,output.Height);
        }
        return output;
    }
    internal async Task<int> Run(Bitmap frame,Action<string> record) {
        if(engine==null) {
            foreach(string name in new[]{"en-US","zh-Hans-CN"}) {
                var lang = new Language(name);
                if(!OcrEngine.IsLanguageSupported(lang)) continue;
                engine=OcrEngine.TryCreateFromLanguage(lang);
                if(engine!=null) break;
            }
            if(engine==null) engine=OcrEngine.TryCreateFromUserProfileLanguages();
            if(engine==null) throw new InvalidOperationException("NoOcrLanguage");
        }
        using(Bitmap scaled=Scale(frame)) {
            var data=scaled.LockBits(new Rectangle(Point.Empty,scaled.Size),ImageLockMode.ReadOnly,PixelFormat.Format32bppArgb);
            byte[] bytes=new byte[scaled.Width*scaled.Height*4];
            try { Marshal.Copy(data.Scan0,bytes,0,bytes.Length); } finally { scaled.UnlockBits(data); }
            for(int i=3;i<bytes.Length;i+=4) bytes[i]=255;
            using(var writer=new DataWriter()) {
            writer.WriteBytes(bytes);
            using(var bitmap=SoftwareBitmap.CreateCopyFromBuffer(writer.DetachBuffer(),BitmapPixelFormat.Bgra8,scaled.Width,scaled.Height,BitmapAlphaMode.Ignore)) {
                var op=engine.RecognizeAsync(bitmap);
                while(op.Status==Windows.Foundation.AsyncStatus.Started) await Task.Delay(20);
                var result=op.GetResults();
                foreach(var line in result.Lines) Marker.Parse(line.Text,record);
                return result.Lines.Count;
            }
            }
        }
    }
}
