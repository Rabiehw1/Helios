# Run on an idle Windows desktop after installing the service. No driver or firewall changes.
$ErrorActionPreference='Stop'
$dashboard=Join-Path $PSScriptRoot 'helios.exe'
function Invoke-HostControl([string]$Request) {
    $psi=[Diagnostics.ProcessStartInfo]::new($dashboard,'--attach')
    $psi.UseShellExecute=$false
    $psi.RedirectStandardInput=$true
    $psi.RedirectStandardOutput=$true
    $psi.CreateNoWindow=$true
    $p=[Diagnostics.Process]::Start($psi)
    try {
        $p.StandardInput.WriteLine($Request)
        $p.StandardInput.Close()
        $result=$p.StandardOutput.ReadLineAsync()
        if(!$result.Wait(55000) -or !$p.WaitForExit(4000) -or $p.ExitCode -or !$result.Result.StartsWith('@helios ')){throw 'Service did not respond'}
        return ($result.Result.Substring(8)|ConvertFrom-Json)
    } finally { $p.Dispose() }
}
if((Get-Service ArcadiaHelios).Status -ne 'Running'){throw 'Service is not running'}
$state=Invoke-HostControl '{"action":"status"}'
if(!$state.ok -or $state.active){throw 'This check requires an idle service.'}
if((Invoke-HostControl '{"action":"start","address":"0.0.0.0","bitrate":25000}').ok){throw 'Wildcard listener allowed'}
try {
    $initial=Invoke-HostControl '{"action":"start","address":"127.0.0.1","bitrate":25000}'
    if(!$initial.active){throw 'Loopback start failed'}
    $next=Invoke-HostControl '{"action":"status"}'
    if(!$next.active -or $next.address -ne '127.0.0.1'){throw 'Host did not survive controller exit'}
    $open=@(Get-NetTCPConnection -State Listen|Where-Object LocalPort -in 47984,47989,47990,48010)
    if($open.Count -ne 3 -or ($open|Where-Object {$_.LocalPort -eq 47990 -or $_.LocalAddress -ne '127.0.0.1'})){throw 'Unexpected listener'}
} finally {
    if((Invoke-HostControl '{"action":"stop"}').active){throw 'Service did not stop hosting'}
}
