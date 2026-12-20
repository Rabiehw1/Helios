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
using System.Web.Script.Serialization;
using System.Windows.Forms;

public sealed class Device {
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
    public Device[] pending {get;set;}
    public Device[] clients {get;set;}
}

internal static class Host {
    internal static readonly string Root = Path.GetDirectoryName(typeof(Host).Assembly.Location);
    internal static readonly string Home = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),Brand.Product);
    internal static readonly string Launcher = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86),Brand.Publisher,Brand.Publisher+".exe");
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
        if (!Interfaces().Any(p => p.Key == address) || (bitrate != 15000 && bitrate != 25000 && bitrate != 50000))
            throw new ArgumentException("Select an available connection and quality.");
        if (!desktop && !File.Exists(Launcher)) throw new FileNotFoundException(Brand.Publisher+" was not found in Program Files (x86).");
        Directory.CreateDirectory(home);
        var tile = new Dictionary<string,object> {
            {"name",desktop ? "Desktop" : Brand.Publisher},{"image-path", Brand.Binary+".png"},
            {"auto-detach",false},{"wait-all",false}
        };
        if (!desktop) {
            tile["detached"] = new[]{ "\""+Path.Combine(Root, Brand.Binary+".exe")+"\" --session" };
            tile["working-dir"] = Root.TrimEnd('\\');
        }
        string settings = "sunshine_name = "+Brand.Product+"\naddress_family = ipv4\nbind_address = "+address+
            "\nport = 47989\nupnp = disabled\nlan_encryption_mode = 2\nwan_encryption_mode = 2\nsystem_tray = disabled"+
            "\nkeyboard = disabled\nmouse = disabled\nnative_pen_touch = disabled\ncontroller = enabled\ngamepad_driver = vigembus"+
            "\ngamepad = x360\nback_button_timeout = -1\ninstall_steam_audio_drivers = disabled\ndd_configuration_option = disabled"+
            "\nnvenc_opengl_vulkan_on_dxgi = disabled\nnvenc_latency_over_power = disabled\nmax_bitrate = "+bitrate+
            "\nfile_apps = apps.json\nfile_state = "+Brand.Binary+"-state.json\npkey = private.pem\ncert = host.pem\nlog_path = "+Brand.Binary+".log\n";
        var utf8 = new UTF8Encoding(false);
        File.WriteAllText(Path.Combine(home,"apps.json"),Json.Serialize(new {env=new Dictionary<string,string>(),apps=new[]{tile}}),utf8);
        File.WriteAllText(Path.Combine(home,Brand.Binary+".conf"),settings,utf8);
    }

    /// <summary>Start a child host with private redirected control pipes. No service or shell launch.</summary>
    internal static Process Create(string home) {
        var psi = new ProcessStartInfo(Path.Combine(Root,Brand.Binary+"-host.exe")) {
            UseShellExecute=false, CreateNoWindow=true, WorkingDirectory=Root, RedirectStandardInput=true,
            RedirectStandardError=true, RedirectStandardOutput=true, StandardOutputEncoding=Encoding.UTF8
        };
        psi.EnvironmentVariables["HELIOS_HOME"]=home;
        return new Process{StartInfo=psi,EnableRaisingEvents=true};
    }

    [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] static extern bool IsIconic(IntPtr h);
    [DllImport("user32.dll")] static extern bool ShowWindowAsync(IntPtr h,int command);

    /// <summary>Find only the installed library in this desktop session. Leave it open on disconnect.</summary>
    internal static Process FindLibrary() {
        foreach (var p in Process.GetProcessesByName(Brand.Publisher)) {
            try {
                if (p.SessionId == Process.GetCurrentProcess().SessionId &&
                    String.Equals(p.MainModule.FileName,Launcher,StringComparison.OrdinalIgnoreCase)) return p;
            } catch (InvalidOperationException) {} catch (System.ComponentModel.Win32Exception) {}
            p.Dispose();
        }
        return null;
    }

    /// <summary>Keep Moonlight connected when the launcher is minimized or restarts during a game.</summary>
    internal static int StartSession() {
        var library=FindLibrary();
        if (library==null) {
            Process.Start(new ProcessStartInfo(Launcher){WorkingDirectory=Path.GetDirectoryName(Launcher),UseShellExecute=false}).Dispose();
        } else {
            IntPtr window=library.MainWindowHandle;
            if (IsIconic(window)) ShowWindowAsync(window,9);
            SetForegroundWindow(window);
            library.Dispose();
        }
        return 0;
    }
}
