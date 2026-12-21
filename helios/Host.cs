// SPDX-License-Identifier: GPL-3.0-or-later
using System;
using System.Net;
using System.Net.NetworkInformation;
using System.Diagnostics;
using System.Linq;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.IO;
using System.Text;
using System.Security.Cryptography;
using System.Web.Script.Serialization;
using System.Windows.Forms;

public sealed class GameTile {
    public string id {get;set;}
    public string name {get;set;}
    public string cover {get;set;}
}
public sealed class Device {
    public bool connected {get;set;}
    public string id {get;set;}
    public string uuid {get;set;}
    public string name {get;set;}
    public string address {get;set;}
    public override string ToString() {
        string label = new string((name ?? "").Where(c => c >= ' ' && c < 127).Take(40).ToArray());
        return (string.IsNullOrWhiteSpace(label) ? "Moonlight" : label) + (address == null ? "" : "   /   " + address);
    }
}
public sealed class Reply {
    public bool ok {get;set;}
    public bool streaming {get;set;}
    public bool active {get;set;}
    public string error {get;set;}
    public int bitrate {get;set;}
    public string address {get;set;}
    public bool desktop {get;set;}
    public Device[] pending {get;set;}
    public Device[] clients {get;set;}
}

internal static class Host {
    internal static readonly string Root = Path.GetDirectoryName(typeof(Host).Assembly.Location);
    internal static readonly string Home = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),Brand.Product);
    internal static readonly string Launcher = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86),Brand.Publisher,Brand.Publisher+".exe");
    internal static bool PrivateTV {get {return File.Exists(Path.Combine(Root,"private-tv.flag"));}}
    internal const string PreviewFile = "arcadia-preview.txt";
    internal const string Loopback = "127.0.0.1";
    internal static readonly JavaScriptSerializer Json = new JavaScriptSerializer();

    /// <summary>Enumerate active private IPv4 addresses only. Never select an interface automatically.</summary>
    internal static IEnumerable<KeyValuePair<string,string>> Interfaces() {
        yield return new KeyValuePair<string,string>(Loopback,"This PC only");
        foreach (var card in NetworkInterface.GetAllNetworkInterfaces()) {
            if (card.OperationalStatus != OperationalStatus.Up ||
                (card.NetworkInterfaceType != NetworkInterfaceType.Ethernet &&
                 card.NetworkInterfaceType != NetworkInterfaceType.Wireless80211)) continue;
            foreach (var uni in card.GetIPProperties().UnicastAddresses) {
                byte[] b = uni.Address.GetAddressBytes();
                if (b.Length == 4 && (b[0]==10 || (b[0]==192 && b[1]==168) || (b[0]==172 && b[1]>=16 && b[1]<32)))
                    yield return new KeyValuePair<string,string>(uni.Address.ToString(),card.Name+"   /   "+uni.Address);
            }
        }
    }

    /// <summary>Only restore known quality presets. Every launch still requires explicit network selection.</summary>
    internal static int QualityIndex(string home) {
        try {
            string path=Path.Combine(home,Brand.Binary+".conf");
            if(File.Exists(path)) foreach(var line in File.ReadLines(path)) {
                if(line=="max_bitrate = 15000")return 0;
                if(line=="max_bitrate = 50000")return 2;
            }
        } catch(IOException){} catch(UnauthorizedAccessException){}
        return 1;
    }

    /// <summary>Publish a single known app, with optional desktop access expressly selected by the player.</summary>
    internal static void Configure(string home, string address, int bitrate, bool desktop) {
        ConfigureSession(home,address,bitrate,desktop,"none",null);
    }
    /// <summary>Restrict registrations to the fixed helper and small opaque library IDs.</summary>
    internal static void ConfigureSession(string home,string address,int bitrate,bool desktop,string mode,GameTile[] games) {
        if(mode!="none" && mode!="favourites" && mode!="recent")throw new InvalidDataException();
        if (!Interfaces().Any(p => p.Key == address) || (bitrate != 15000 && bitrate != 25000 && bitrate != 50000))
            throw new ArgumentException("Select an available connection and quality.");
        if (!desktop && !File.Exists(Path.Combine(Root,PreviewFile)) && !File.Exists(Launcher))
            throw new FileNotFoundException(Brand.Publisher+" was not found in Program Files (x86).");
        Directory.CreateDirectory(home);
        var tile = new Dictionary<string,object> {
            {"name",desktop ? "Desktop" : Brand.Publisher},{"image-path", Brand.Binary+".png"},
            {"auto-detach",false},{"wait-all",false}
        };
        if (!desktop) {
            tile["detached"] = new[]{ "\""+Path.Combine(Root, Brand.Binary+".exe")+"\" --session" };
            tile["working-dir"] = Root.TrimEnd('\\');
        }
        var tiles = new List<Dictionary<string,object>>{tile};
        if(games!=null && games.Length>6)throw new InvalidDataException();
        if(!desktop && games!=null && mode!="none")foreach(var game in games){
            if(game==null || !ValidId(game.id) || string.IsNullOrWhiteSpace(game.name) || game.name.Length>90 ||
                game.name.Any(c=>c<' ' || c=='$'))throw new InvalidDataException();
            var entry=new Dictionary<string,object>(tile);
            entry["name"]=game.name;
            entry["detached"]=new[]{ "\""+Path.Combine(Root,Brand.Binary+".exe")+"\" --session "+game.id };
            if(!string.IsNullOrEmpty(game.cover)){
                byte[] bytes=Convert.FromBase64String(game.cover);
                if(bytes.Length>56000 || !bytes.Take(8).SequenceEqual(new byte[]{137,80,78,71,13,10,26,10}))throw new InvalidDataException();
                var path=Path.Combine(home,"tile-"+(tiles.Count-1)+".png");
                File.WriteAllBytes(path,bytes);
                entry["image-path"]=path;
            }
            tiles.Add(entry);
        }
        string settings = "sunshine_name = "+Brand.Product+"\naddress_family = ipv4\nbind_address = "+address+
            "\nport = 47989\nupnp = disabled\nlan_encryption_mode = 2\nwan_encryption_mode = 2\nsystem_tray = disabled"+
            "\nkeyboard = disabled\nmouse = disabled\nnative_pen_touch = disabled\ncontroller = enabled\ngamepad_driver = vigembus"+
            "\ngamepad = x360\nback_button_timeout = -1\ninstall_steam_audio_drivers = disabled\ndd_configuration_option = disabled"+
            "\nnvenc_opengl_vulkan_on_dxgi = disabled\nnvenc_latency_over_power = disabled\nmax_bitrate = "+bitrate+
            "\nfile_apps = apps.json\nfile_state = "+Brand.Binary+"-state.json\npkey = private.pem\ncert = host.pem\nlog_path = "+Brand.Binary+".log\n";
        var utf8 = new UTF8Encoding(false);
        File.WriteAllText(Path.Combine(home,"apps.json"),Json.Serialize(new {env=new Dictionary<string,string>(),apps=tiles}),utf8);
        File.WriteAllText(Path.Combine(home,Brand.Binary+".conf"),settings,utf8);
    }

    /// <summary>Start a child host with private redirected control pipes. No service or shell launch.</summary>
    internal static Process Create(string home, bool desktop=false) {
        bool service=ServiceLink.Installed(home);
        var psi = new ProcessStartInfo(Path.Combine(Root,Brand.Binary+(service?".exe":"-host.exe")),service?"--attach":"") {
            UseShellExecute=false, CreateNoWindow=true, WorkingDirectory=Root, RedirectStandardInput=true,
            RedirectStandardError=true, RedirectStandardOutput=true, StandardOutputEncoding=Encoding.UTF8
        };
        psi.EnvironmentVariables["HELIOS_HOME"]=home;
        // The protected broker only reads its own installer marker. The player helper
        // checks the selected executable and digest before each launch.
        psi.EnvironmentVariables.Remove("HELIOS_TV_LAUNCHER");
        psi.EnvironmentVariables.Remove("HELIOS_PRIVATE_TV");
        if (!service && PrivateTV) {
            if (desktop || !File.Exists(Path.Combine(Root,PreviewFile)))
                throw new InvalidDataException("Private TV requires game-only mode and a preview.");
            psi.EnvironmentVariables["HELIOS_PRIVATE_TV"]="1";
        }
        if(!service && !desktop){
            string marker=Path.Combine(Root,PreviewFile);
            string path=File.Exists(marker)?File.ReadLines(marker).First():Launcher;
            if(String.IsNullOrWhiteSpace(path) || !Path.IsPathRooted(path))throw new InvalidDataException();
            psi.EnvironmentVariables["HELIOS_TV_LAUNCHER"]=path;
        }
        return new Process{StartInfo=psi,EnableRaisingEvents=true};
    }

    [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] static extern bool IsIconic(IntPtr h);
    [DllImport("user32.dll")] static extern bool ShowWindowAsync(IntPtr h,int command);

    /// <summary>Resolve a local, installer-selected preview only in the player helper. Fail closed on a stale selection.</summary>
    internal static string ResolveLauncher(string root) {
        string marker=Path.Combine(root,PreviewFile);
        string[] lines;
        try { lines=File.ReadAllLines(marker); }
        catch(FileNotFoundException) { return Launcher; }
        if(lines.Length!=2 || lines[0].Length<4 || lines[0][1]!=':' || lines[0][2]!='\\' ||
           !String.Equals(Path.GetFileName(lines[0]),Brand.Publisher+".exe",StringComparison.OrdinalIgnoreCase) ||
           lines[1].Length!=64)throw new InvalidDataException("Invalid Arcadia preview selection.");
        string path=Path.GetFullPath(lines[0]);
        if(!String.Equals(path,lines[0],StringComparison.OrdinalIgnoreCase) ||
            String.Equals(path,Launcher,StringComparison.OrdinalIgnoreCase) ||
            new DriveInfo(Path.GetPathRoot(path)).DriveType!=DriveType.Fixed ||
            (File.GetAttributes(path)&FileAttributes.ReparsePoint)!=0)
            throw new InvalidDataException("Invalid Arcadia preview location.");
        using(var input=File.OpenRead(path))
        using(var hash=SHA256.Create()) {
            if(!String.Equals(BitConverter.ToString(hash.ComputeHash(input)).Replace("-",""),lines[1],StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException("The selected Arcadia preview has changed.");
        }
        return path;
    }

    /// <summary>Give only the intended library the request, even if both builds are open.</summary>
    internal static string RequestName(string launcher) {
        return String.Equals(launcher,Launcher,StringComparison.OrdinalIgnoreCase) ? "tv-request.json" : "tv-preview-request.json";
    }

    /// <summary>Only reuse an exact executable match in the player's Windows session.</summary>
    internal static Process FindLibrary(string launcher) {
        int session;
        using(var current=Process.GetCurrentProcess())session=current.SessionId;
        foreach (var p in Process.GetProcessesByName(Brand.Publisher)) {
            try {
                if (p.SessionId == session &&
                    String.Equals(p.MainModule.FileName,launcher,StringComparison.OrdinalIgnoreCase)) return p;
            } catch (InvalidOperationException) {} catch (System.ComponentModel.Win32Exception) {}
            p.Dispose();
        }
        return null;
    }

    /// <summary>Keep Moonlight connected when the launcher is minimized or restarts during a game.</summary>
    internal static bool ValidId(string id) {
        return id!=null && id.Length==64 && id.All(c=>(c>='a' && c<='f') || (c>='0' && c<='9'));
    }
    /// <summary>Only a user process may hand a TV request to the installed library.</summary>
    internal static int StartSession(string game, bool resume=false) {
        if(System.Security.Principal.WindowsIdentity.GetCurrent().IsSystem || (game!="" && !ValidId(game)))return 2;
        string launcher;
        try { launcher=ResolveLauncher(Root); }
        catch(InvalidDataException){return 3;}
        catch(IOException){return 3;}
        catch(UnauthorizedAccessException){return 3;}
        catch(ArgumentException){return 3;}
        catch(NotSupportedException){return 3;}
        int width,height;
        int.TryParse(Environment.GetEnvironmentVariable("SUNSHINE_CLIENT_WIDTH"),out width);
        int.TryParse(Environment.GetEnvironmentVariable("SUNSHINE_CLIENT_HEIGHT"),out height);
        Directory.CreateDirectory(Home);
        string handoff=Path.Combine(Home,PrivateTV?"tv-private-request.json":RequestName(launcher));
        string tmp=handoff+"."+Guid.NewGuid().ToString("N");
        File.WriteAllText(tmp,Json.Serialize(new{width=width,height=height,game=game,privateTV=PrivateTV}),new UTF8Encoding(false));
        if(File.Exists(handoff))File.Replace(tmp,handoff,null);else File.Move(tmp,handoff);
        using(var library=FindLibrary(launcher)) {
            if (library==null) {
                Process.Start(new ProcessStartInfo(launcher,PrivateTV?"--helios-private":"--helios"){
                    WorkingDirectory=Path.GetDirectoryName(launcher),UseShellExecute=false
                }).Dispose();
            } else if(!resume && !PrivateTV) {
                // Arcadia handles a reconnect itself. Do not raise a minimized library over an active game.
                IntPtr window=library.MainWindowHandle;
                if (IsIconic(window)) ShowWindowAsync(window,9);
                SetForegroundWindow(window);
            }
        }
        return 0;
    }
}
