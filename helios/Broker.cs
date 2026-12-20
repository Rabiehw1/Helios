// SPDX-License-Identifier: GPL-3.0-or-later
using System;
using System.IO;
using System.IO.Pipes;
using System.Diagnostics;
using System.Linq;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Security.AccessControl;
using System.Security.Principal;
using System.Runtime.InteropServices;
using System.Web.Script.Serialization;
using Microsoft.Win32.SafeHandles;

/// <summary>One local control endpoint per active Windows console. No shell, file or config commands.</summary>
internal static class Broker {
    internal const int Limit=512*1024;
    internal static readonly string Pipe=Brand.Service+"-"+Process.GetCurrentProcess().SessionId;
    internal class Command {
        public string action {get;set;}
        public string address {get;set;}
        public int bitrate {get;set;}
        public string id {get;set;}
        public string pin {get;set;}
        public bool desktop {get;set;}
        public string tiles {get;set;}
        public GameTile[] games {get;set;}
    }
    [DllImport("kernel32.dll")] static extern bool GetNamedPipeClientSessionId(SafePipeHandle pipe,out int session);
    [DllImport("kernel32.dll")] static extern bool DuplicateHandle(IntPtr source,IntPtr original,IntPtr target,out SafeWaitHandle result,uint access,bool inherit,uint options);
    static Process core;
    static Command settings;
    static string folder;
    static string error="";
    static readonly JavaScriptSerializer Json=new JavaScriptSerializer{MaxJsonLength=Limit,RecursionLimit=10};

    /// <summary>The SCM supervisor passes a wait-only copy of its stop event across session boundaries.</summary>
    public static int Main(string[] args) {
        if(args.Length!=4 || args[0]!="--broker" || !WindowsIdentity.GetCurrent().IsSystem)return 2;
        var owner=new SecurityIdentifier(args[1]);
        using(var parent=Process.GetProcessById(int.Parse(args[2])))
        using(var stop=new EventWaitHandle(false,EventResetMode.ManualReset)){
            SafeWaitHandle signal;
            if(!DuplicateHandle(parent.Handle,new IntPtr(long.Parse(args[3])),Process.GetCurrentProcess().Handle,
                   out signal,0x100000,false,0))return 3;
            stop.SafeWaitHandle=signal;
            string root=Path.Combine(Path.GetDirectoryName(Host.Root),"private");
            if(!Directory.Exists(root) || File.ReadAllText(Path.Combine(root,"owner.txt")).Trim()!=owner.Value){
                stop.WaitOne();return 0;
            }
            Run(stop,owner,Path.Combine(root,owner.Value));
        }
        return 0;
    }

    /// <summary>Only the local interactive owner may connect. Reject network tokens, other sessions and stalled readers.</summary>
    internal static void Run(WaitHandle stop,SecurityIdentifier owner,string home) {
        folder=home;
        Directory.CreateDirectory(folder);
        var security=new PipeSecurity();
        security.SetAccessRuleProtection(true,false);
        security.AddAccessRule(new PipeAccessRule(new SecurityIdentifier(WellKnownSidType.NetworkSid,null),PipeAccessRights.FullControl,AccessControlType.Deny));
        security.AddAccessRule(new PipeAccessRule(WindowsIdentity.GetCurrent().User,PipeAccessRights.FullControl,AccessControlType.Allow));
        security.AddAccessRule(new PipeAccessRule(owner,PipeAccessRights.ReadWrite,AccessControlType.Allow));
        string saved=Path.Combine(folder,"enabled.json");
        try {
            if(File.Exists(saved)){
                try {Start(Json.Deserialize<Command>(File.ReadAllText(saved)));}
                catch(Exception){error="Saved connection unavailable. Choose an active network and start again.";}
            }
            using(var pipe=new NamedPipeServerStream(Pipe,PipeDirection.InOut,1,PipeTransmissionMode.Byte,PipeOptions.Asynchronous,65536,65536,security)){
                while(!stop.WaitOne(0)){
                    var open=pipe.BeginWaitForConnection(null,null);
                    if(WaitHandle.WaitAny(new[]{stop,open.AsyncWaitHandle})==0)break;
                    try {
                        pipe.EndWaitForConnection(open);
                        int session;
                        if(!GetNamedPipeClientSessionId(pipe.SafePipeHandle,out session) ||
                            session!=Process.GetCurrentProcess().SessionId)continue;
                        var request=Read(pipe);
                        string response;
                        try { response=Json.Serialize(Dispatch(Json.Deserialize<Command>(request),saved)); }
                        catch(Exception){response="{\"ok\":false,\"error\":\"Host request failed. Check the selected network and try again.\"}";}
                        var bytes=Encoding.UTF8.GetBytes(response+"\n");
                        var send=pipe.BeginWrite(bytes,0,bytes.Length,null,null);
                        if(!send.AsyncWaitHandle.WaitOne(2000))break;
                        pipe.EndWrite(send);
                    } catch(IOException){} catch(TimeoutException){break;}
                    finally{if(pipe.IsConnected)pipe.Disconnect();}
                }
            }
        } finally {Stop();}
    }

    /// <summary>Read one bounded request. The control channel never carries host keys.</summary>
    static string Read(Stream pipe) {
        var b=new byte[Limit];int size=0;
        var timer=Stopwatch.StartNew();
        while(size<b.Length){
            var op=pipe.BeginRead(b,size,Math.Min(16384,b.Length-size),null,null);
            if(!op.AsyncWaitHandle.WaitOne(Math.Max(0,3000-(int)timer.ElapsedMilliseconds)))throw new TimeoutException();
            int n=pipe.EndRead(op);
            if(n==0)throw new IOException();
            int pos=Array.IndexOf<byte>(b,10,size,n);
            if(pos>=0)return Encoding.UTF8.GetString(b,0,pos);
            size+=n;
        }
        throw new IOException();
    }

    /// <summary>Return only status and friendly device information. Never accept raw core configuration.</summary>
    static object Dispatch(Command c,string saved) {
        if(core!=null && core.HasExited){Stop();error="Video host exited. Check the network and display, then start again.";}
        switch(c.action) {
            case "start":
                if(core!=null)return new {ok=false,error="Stop the current host before changing stream settings."};
                Start(c);
                try{
                    File.WriteAllText(saved+".new",Json.Serialize(settings));
                    if(File.Exists(saved))File.Replace(saved+".new",saved,null);
                    else File.Move(saved+".new",saved);
                }catch{Stop();throw;}
                break;
            case "stop":
                File.Delete(saved);Stop();settings=null;error="";break;
            case "status":break;
            case "pair":
            case "deny":
            case "forget":
                if(core==null || String.IsNullOrEmpty(c.id) || c.id.Length>128)return new{ok=false};
                if(c.action=="pair" && (c.pin==null || c.pin.Length!=4 || !c.pin.All(ch=>ch>='0'&&ch<='9')))return new{ok=false};
                return Exchange(new {action=c.action,id=c.id,pin=c.pin});
            default:return new{ok=false,error="Unsupported request."};
        }
        var r=core==null?new Reply{ok=true,clients=new Device[0],pending=new Device[0]}:Exchange(new{action="status"});
        return new{ok=r.ok,r.streaming,r.pending,r.clients,active=core!=null,
            address=settings==null?"":settings.address,bitrate=settings==null?0:settings.bitrate,
            gameAudio=settings!=null && !settings.desktop,desktop=settings!=null && settings.desktop,tiles=settings==null?"none":settings.tiles,
            version=Brand.Version,error=error};
    }

    /// <summary>Rebuild all files from typed inputs under the protected host folder.</summary>
    static void Start(Command c) {
        if(c==null || c.action!="start")throw new InvalidDataException();
        var next=new Command{action="start",address=c.address,bitrate=c.bitrate,desktop=c.desktop,tiles=c.tiles??"none",games=c.games};
        Host.ConfigureSession(folder,next.address,next.bitrate,next.desktop,next.tiles,next.games);
        core=Host.Create(folder,next.desktop);
        try {
            core.Start();
            core.BeginErrorReadLine();
            settings=next;
            error="";
            if(!Exchange(new{action="status"}).ok)throw new IOException();
        }catch{Stop();throw;}
    }

    /// <summary>Forward one validated request to the service-owned native process.</summary>
    static Reply Exchange(object request) {
        try {
            core.StandardInput.WriteLine(Json.Serialize(request));core.StandardInput.Flush();
            var t=Task.Run(()=>{
                string s;
                while((s=core.StandardOutput.ReadLine())!=null)
                    if(s.StartsWith("@helios ",StringComparison.Ordinal))return Json.Deserialize<Reply>(s.Substring(8));
                throw new IOException();
            });
            if(!t.Wait(32000))throw new TimeoutException();
            return t.Result;
        }catch{Stop();throw;}
    }

    /// <summary>Close the host's control channel before falling back to the supervisor job timeout.</summary>
    static void Stop() {
        var p=core;if(p==null)return;
        core=null;
        try {
            if(!p.HasExited){
                try{p.StandardInput.Close();}catch(IOException){}
                if(!p.WaitForExit(12500)){p.Kill();p.WaitForExit(1500);}
            }
        }catch(InvalidOperationException){}finally{p.Dispose();}
    }
}
