# Read-only check of an opted-in Windows LAN installation while streaming is enabled.
[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$PrivateInterface,
    [Parameter(Mandatory=$true)][string]$PrivateSubnet,
    [Parameter(Mandatory=$true)][ipaddress]$Address
)
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$target=$Address.IPAddressToString
$service=Get-CimInstance Win32_Service -Filter "Name='ArcadiaHelios'"
if($service.State -ne 'Running'){throw 'Service stopped'}
$path=Join-Path (Split-Path -Parent $service.PathName.Trim('"')) 'helios-host.exe'
if((Get-NetConnectionProfile -InterfaceAlias $PrivateInterface).NetworkCategory -ne 'Private'){throw 'Expected a private adapter'}
# Windows may return the prefix as a dotted subnet mask instead of CIDR.
$parts=$PrivateSubnet.Split('/')
if($parts.Count -ne 2 -or [int]$parts[1] -notin (1..32)){throw 'Expected a CIDR prefix'}
$mask=foreach($i in 0..3){
    $shift=[Math]::Min(8,[Math]::Max(0,8*($i+1)-[int]$parts[1]))
    (255 -shl $shift) -band 255
}
$expectedScopes=@($PrivateSubnet,"$($parts[0])/$($mask -join '.')")
$ports=@{TCP=@(47984,47989,48010);UDP=@(47998,47999,48000)}
foreach($protocol in $ports.Keys){
    $r=Get-NetFirewallRule -PolicyStore ActiveStore -Name "ArcadiaHelios-Home-$protocol"
    if($r.Profile -ne 'Private' -or $r.Enabled -ne 'True' -or $r.Direction -ne 'Inbound' -or $r.Action -ne 'Allow' -or $r.EdgeTraversalPolicy -ne 'Block'){throw "Wrong $protocol policy"}
    if(($r | Get-NetFirewallApplicationFilter).Program -ne $path){throw 'Rule targets the wrong host version'}
    if((($r | Get-NetFirewallInterfaceFilter).InterfaceAlias -join ',') -ne $PrivateInterface){throw 'Wrong interface'}
    $ips=$r | Get-NetFirewallAddressFilter
    if(($ips.LocalAddress -join ',') -ne $target -or ($ips.RemoteAddress -join ',') -notin $expectedScopes){throw 'Wrong address scope'}
    $p=$r | Get-NetFirewallPortFilter
    $actual=@(foreach($range in $p.LocalPort){
        if($range -match '^(\d+)-(\d+)$'){[int]$Matches[1]..[int]$Matches[2]}else{[int]$range}
    })
    if($p.Protocol -ne $protocol -or (Compare-Object $ports[$protocol] $actual)){throw 'Unexpected ports'}
    Write-Output "$protocol program, interface, address, port and profile restrictions passed."
}
$listeners=@(Get-NetTCPConnection -State Listen -LocalPort $ports.TCP)
if($listeners.Count -ne 3 -or ($listeners | Where-Object {$_.LocalAddress -ne $target -or (Get-Process -Id $_.OwningProcess).Name -ne 'helios-host'})){throw 'Wrong streaming listener'}
$req=[Net.HttpWebRequest]::Create("http://$($target):47989/serverinfo")
$req.Proxy=$null
$req.Timeout=5000
$res=$req.GetResponse()
try{
    [xml]$doc=[IO.StreamReader]::new($res.GetResponseStream()).ReadToEnd()
    if($doc.root.hostname -ne 'Arcadia Helios' -or $doc.root.status_code -ne '200'){throw 'Unexpected GameStream response'}
    Write-Output "GameStream returned Arcadia Helios at $target."
}finally{$res.Dispose()}
