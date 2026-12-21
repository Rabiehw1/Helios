// SPDX-License-Identifier: GPL-3.0-or-later
using System;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Threading;
using System.Windows.Forms;
using System.Net.NetworkInformation;
using System.Net;

static class Verify {
    static Form panel;
    static T Field<T>(string name) {
        return (T)panel.GetType().GetField(name,BindingFlags.NonPublic|BindingFlags.Instance).GetValue(panel);
    }
    static void Check(bool passed,string message) {
        if(!passed)throw new Exception(message);
        Console.WriteLine("OK  "+message);
    }
    static void Wait(Func<bool> done, int seconds) {
        var watch=Stopwatch.StartNew();
        while(!done() && watch.Elapsed.TotalSeconds<seconds){Application.DoEvents();Thread.Sleep(35);}
        if(!done())throw new Exception("Timed out in "+Field<Label>("state").Text+" "+Field<Label>("note").Text);
    }
    /// <summary>Exercise preview selection without launching a program or touching the installed library.</summary>
    static void CheckLibrarySelection(Type host,string home) {
        var flags=BindingFlags.NonPublic|BindingFlags.Static;
        var resolve=host.GetMethod("ResolveLauncher",flags);
        var request=host.GetMethod("RequestName",flags);
        var installed=(string)host.GetField("Launcher",flags).GetValue(null);
        Func<string> selected=()=>(string)resolve.Invoke(null,new object[]{home});
        Func<string,string> route=exe=>(string)request.Invoke(null,new object[]{exe});
        Check(selected()==installed && route(installed)=="tv-request.json","Normal installations use the released launcher");
        string marker=Path.Combine(home,"arcadia-preview.txt");
        string path=Path.Combine(home,"Arcadia.exe");
        File.WriteAllText(path,"preview");
        string digest;
        using(var hash=System.Security.Cryptography.SHA256.Create())
            digest=BitConverter.ToString(hash.ComputeHash(File.ReadAllBytes(path))).Replace("-","");
        try {
            File.WriteAllLines(marker,new[]{path,digest});
            Check(selected()==path && route(path)=="tv-preview-request.json","Isolated preview has a distinct launcher and TV request");
            for(int test=0;test<4;test++){
                if(test==0)File.WriteAllText(path,"changed");
                if(test==1)File.Delete(path);
                if(test==2)File.WriteAllLines(marker,new[]{"other.exe",digest});
                if(test==3)File.WriteAllText(marker,"");
                bool refused=false;
                try { selected(); }
                catch(TargetInvocationException ex){refused=ex.InnerException is InvalidDataException || ex.InnerException is IOException;}
                Check(refused,"Invalid preview cannot fall back to the normal library ("+test+")");
            }
        }finally{File.Delete(marker);File.Delete(path);}
    }

    /// <summary>Inspect packaged assets and configuration. Optional interactive loopback uses the real Windows controls.</summary>
    [STAThread] static int Main(string[] args) {
        string dist=args[0];
        var path=Path.Combine(dist,"helios.exe");
        var a=Assembly.LoadFrom(path);
        var product=FileVersionInfo.GetVersionInfo(path).ProductName;
        foreach(string file in new[]{path,Path.Combine(dist,"helios-host.exe")}) {
            using(var icon=Icon.ExtractAssociatedIcon(file)) Check(icon!=null && FileVersionInfo.GetVersionInfo(file).ProductName==product,"Branded "+Path.GetFileName(file));
        }
        using(var reader=new BinaryReader(File.OpenRead(Path.Combine(dist,"helios.ico")))) {
            Check(reader.ReadInt32()==65536 && reader.ReadUInt16()==10,"10 Windows icon frames");
            foreach(int size in new[]{16,20,24,32,40,48,64,96,128,256}) {
                if(reader.ReadByte()!=size%256 || reader.ReadByte()!=size%256)throw new Exception("Missing icon size");
                reader.ReadBytes(14);
            }
        }
        var home=Path.Combine(Path.GetDirectoryName(dist),"test-"+Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(home);
        var host=a.GetType("Host");
        var configure=host.GetMethod("Configure",BindingFlags.NonPublic|BindingFlags.Static);
        try {
            CheckLibrarySelection(host,home);
            var make=host.GetMethod("Create",BindingFlags.NonPublic|BindingFlags.Static);
            using(var games=(Process)make.Invoke(null,new object[]{home,false}))
            using(var desktop=(Process)make.Invoke(null,new object[]{home,true})){
                Check(!String.IsNullOrWhiteSpace(games.StartInfo.EnvironmentVariables["HELIOS_TV_LAUNCHER"]) &&
                    desktop.StartInfo.EnvironmentVariables["HELIOS_TV_LAUNCHER"]==null,"Only game mode selects the library for process audio");
            }
            var flag=Path.Combine(dist,"private-tv.flag");
            var preview=Path.Combine(dist,"arcadia-preview.txt");
            if(File.Exists(flag)||File.Exists(preview))throw new Exception("Use a clean packaging directory.");
            try {
                File.WriteAllText(flag,"Reality");
                File.WriteAllLines(preview,new[]{Path.Combine(home,"Arcadia.exe"),new string('0',64)});
                using(var games=(Process)make.Invoke(null,new object[]{home,false}))
                    Check(games.StartInfo.EnvironmentVariables["HELIOS_PRIVATE_TV"]=="1","Private preview selects the virtual monitor");
                bool desktopBlocked=false;
                try {make.Invoke(null,new object[]{home,true});}
                catch(TargetInvocationException ex){desktopBlocked=ex.InnerException is InvalidDataException;}
                Check(desktopBlocked,"Private TV refuses desktop mode");
            }finally{File.Delete(flag);File.Delete(preview);}
            foreach(string ip in new[]{"0.0.0.0","::","8.8.8.8","127.0.0.1\nupnp = enabled"}) {
                bool refused=false;
                try {configure.Invoke(null,new object[]{home,ip,25000,true});}
                catch(TargetInvocationException ex){refused=ex.InnerException is ArgumentException;}
                Check(refused,"Unsafe address refused");
            }
            configure.Invoke(null,new object[]{home,"127.0.0.1",15000,true});
            var settings=File.ReadAllLines(Path.Combine(home,"helios.conf"));
            Check(new[]{"upnp = disabled","bind_address = 127.0.0.1","lan_encryption_mode = 2","wan_encryption_mode = 2","max_bitrate = 15000","keyboard = disabled","mouse = disabled"}.All(v=>settings.Contains(v)),"Restricted host settings");
            Check((int)host.GetMethod("QualityIndex",BindingFlags.NonPublic|BindingFlags.Static).Invoke(null,new object[]{home})==0,"Quality survives restart");
            string apps=File.ReadAllText(Path.Combine(home,"apps.json"));
            Check(apps.Contains("Desktop") && !apps.Contains("cmd") && !apps.Contains("detached"),"Desktop has no executable");
            if(Environment.GetEnvironmentVariable("HELIOS_TEST_WINDOWS")!="1")return 0;
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            panel=(Form)Activator.CreateInstance(a.GetType("Dashboard"),BindingFlags.Instance|BindingFlags.NonPublic,null,new object[]{home},null);
            panel.Show();
            Application.DoEvents();
            using(var img=new Bitmap(panel.Width,panel.Height)){
                panel.DrawToBitmap(img,new Rectangle(0,0,panel.Width,panel.Height));
                img.Save(Path.Combine(Path.GetDirectoryName(dist),"dashboard.png"),System.Drawing.Imaging.ImageFormat.Png);
            }
            var power=Field<Button>("power");
            var state=Field<Label>("state");
            Check(state.Text=="Offline" && Field<Process>("child")==null,"Starts offline");
            power.PerformClick();
            Wait(()=>state.Text=="Ready",45);
            var listeners=IPGlobalProperties.GetIPGlobalProperties().GetActiveTcpListeners();
            Check(new[]{47984,47989,48010}.All(p=>listeners.Any(ep=>ep.Port==p && IPAddress.IsLoopback(ep.Address))) &&
                !listeners.Any(ep=>ep.Port==47990),"Only loopback, no management port");
            apps=File.ReadAllText(Path.Combine(home,"apps.json"));
            Check(apps.Contains("Arcadia") && apps.Contains("--session") && !apps.Contains("Desktop"),"Arcadia advertised without Desktop");
            string moon=Environment.GetEnvironmentVariable("HELIOS_TEST_MOONLIGHT");
            if(!String.IsNullOrEmpty(moon)) {
                var client=new ProcessStartInfo(moon){UseShellExecute=false,WorkingDirectory=Path.GetDirectoryName(moon),CreateNoWindow=true};
                client.EnvironmentVariables["SDL_AUDIODRIVER"]="dummy";
                client.EnvironmentVariables["SDL_AUDIO_DRIVER"]="dummy";
                string code;
                using(var random=System.Security.Cryptography.RandomNumberGenerator.Create()){
                    byte[] b=new byte[2];random.GetBytes(b);code=(1000+BitConverter.ToUInt16(b,0)%9000).ToString();
                }
                client.Arguments="pair 127.0.0.1 --pin "+code;
                using(var p=Process.Start(client)){
                    try {
                        Wait(()=>Field<TextBox>("pin").Enabled,18);
                        Field<TextBox>("pin").Text=code;
                        Wait(()=>Field<Button>("pair").Enabled,2);
                        Field<Button>("pair").PerformClick();
                        Wait(()=>Field<ComboBox>("devices").Enabled,15);
                        Check(true,"Dashboard approved stock Moonlight request");
                    } finally {if(!p.HasExited){p.CloseMainWindow();if(!p.WaitForExit(1600))p.Kill();}}
                }
                var before=Process.GetProcessesByName("Arcadia").Select(p=>p.Id).ToList();
                Console.WriteLine("Running library processes before test = "+before.Count);
                client.Arguments="stream 127.0.0.1 Arcadia --1080 --fps 60 --bitrate 25000 --display-mode windowed --video-codec H.264 --no-hdr --no-yuv444 --quit-after --audio-on-host --capture-system-keys never";
                using(var p=Process.Start(client)){
                    try {
                        Wait(()=>state.Text=="Streaming" && Process.GetProcessesByName("Arcadia").Any(x=>x.MainWindowHandle!=IntPtr.Zero),35);
                        Check(true,before.Count==0 ? "Streaming started with a newly opened Arcadia window" : "Streaming started with Arcadia already open");
                        var until=DateTime.UtcNow.AddSeconds(4);
                        Wait(()=>DateTime.UtcNow>until,6);
                    } finally {
                        if(!p.HasExited){p.CloseMainWindow();if(!p.WaitForExit(3000))p.Kill();}
                        Wait(()=>state.Text=="Ready",18);
                        Check(Process.GetProcessesByName("Arcadia").Any(x=>x.MainWindowHandle!=IntPtr.Zero),"Arcadia window survived stream end");
                        foreach(var item in Process.GetProcessesByName("Arcadia").Where(x=>!before.Contains(x.Id))) {
                            Check(!item.HasExited,"Disconnect preserves Arcadia");
                            item.CloseMainWindow();
                        }
                    }
                }
            }
            power.PerformClick();
            Wait(()=>state.Text=="Offline",20);
            Check(Field<Process>("child")==null && !Field<TextBox>("pin").Enabled,"Stop host and clear controls");
            string log=File.ReadAllText(Path.Combine(home,"helios.log"));
            Check(!log.Contains("NvEncUnregisterAsyncEvent() failed"),"No premature NVENC completion event release");
            panel.Close();
            return 0;
        } catch(Exception ex) {
            Console.Error.WriteLine(ex);
            return 1;
        } finally {
            if(panel!=null && !panel.IsDisposed) {
                panel.Close();
                Wait(()=>panel.IsDisposed,45);
            }
            foreach(var fn in new[]{"private.pem","host.pem","helios-state.json"})File.Delete(Path.Combine(home,fn));
        }
    }
}
