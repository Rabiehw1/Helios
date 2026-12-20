// SPDX-License-Identifier: GPL-3.0-or-later
using System;
using System.Diagnostics;
using System.IO;
using System.IO.Pipes;
using System.Security.Principal;
using System.Text;
using System.ServiceProcess;

internal static class ServiceLink {
    /// <summary>Only use the service bridge in the normal user profile, never in private test profiles.</summary>
    internal static bool Installed(string home) {
        if(home!=Host.Home)return false;
        using(var service=new ServiceController(Brand.Service)){
            try {return service.Status!=ServiceControllerStatus.Stopped ||
                File.Exists(Path.Combine(Host.Root,Brand.Binary+"-service.exe"));}
            catch(InvalidOperationException){return false;}
        }
    }
    /// <summary>Verify the local service identity before sending a PIN or receiving device information.</summary>
    internal static string Request(string command) {
        using(var p=new NamedPipeClientStream(".",Brand.Service+"-"+Process.GetCurrentProcess().SessionId,
              PipeDirection.InOut,PipeOptions.None,TokenImpersonationLevel.Identification)){
            p.Connect(4500);
            var owner=(SecurityIdentifier)p.GetAccessControl().GetOwner(typeof(SecurityIdentifier));
            if(!owner.IsWellKnown(WellKnownSidType.LocalSystemSid) && !owner.IsWellKnown(WellKnownSidType.BuiltinAdministratorsSid))
                throw new UnauthorizedAccessException();
            var b=Encoding.UTF8.GetBytes(command+"\n");
            p.Write(b,0,b.Length);
            using(var input=new StreamReader(p,Encoding.UTF8))return input.ReadLine();
        }
    }
    /// <summary>Bridge the existing dashboard IPC without tying the service lifetime to the UI.</summary>
    internal static int Pump() {
        try {
            string line;
            while((line=Console.ReadLine())!=null) {
                var result=Request(line);
                if(string.IsNullOrWhiteSpace(result))return 2;
                Console.WriteLine("@helios "+result);
                Console.Out.Flush();
            }
            return 0;
        }catch(Exception){return 2;}
    }
}
