#Requires -Version 5.1
#Requires -RunAsAdministrator
# Install a verified package. New LAN rules require explicit approval of a private interface and CIDR.
[CmdletBinding(DefaultParameterSetName='Install')]
param(
    [Parameter(ParameterSetName='Remove',Mandatory=$true)][switch]$Remove,
    [Parameter(ParameterSetName='Install')]
    [Parameter(ParameterSetName='LAN')][string]$PreviewLauncher,
    [Parameter(ParameterSetName='Install')]
    [Parameter(ParameterSetName='LAN')][switch]$PrivateTV,
    [Parameter(ParameterSetName='LAN',Mandatory=$true)][string]$PrivateInterface,
    [Parameter(ParameterSetName='LAN',Mandatory=$true)][string]$PrivateSubnet
)
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$service='ArcadiaHelios'
$product='Arcadia Helios'
$id='helios'
$owner=[Security.Principal.WindowsIdentity]::GetCurrent().User.Value
$root=Join-Path ([Environment]::GetFolderPath('ProgramFiles')) $product
$source=$PSScriptRoot
# Preview selection is local and explicit. Do not put a user-controlled program into the service command line.
if ($PrivateTV -and !$PreviewLauncher) { throw 'Private TV requires a dedicated preview launcher.' }
if($PreviewLauncher){
    if($PreviewLauncher -notmatch '^[a-zA-Z]:\\' -or [IO.Path]::GetFileName($PreviewLauncher) -ne 'arcadia.exe' -or
        [IO.DriveInfo]::new([IO.Path]::GetPathRoot($PreviewLauncher)).DriveType -ne 'Fixed'){
        throw 'Select a local Arcadia preview executable'
    }
    $preview=Get-Item -LiteralPath $PreviewLauncher
    if($preview.PSIsContainer -or ($preview.Attributes -band [IO.FileAttributes]::ReparsePoint) -or
        $preview.FullName -eq (Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Arcadia\arcadia.exe')){
        throw 'The preview must be a separate Arcadia installation'
    }
    $digest=(Get-FileHash -LiteralPath $preview.FullName -Algorithm SHA256).Hash
}
$sc=Join-Path ([Environment]::SystemDirectory) 'sc.exe'
function Invoke-ServiceCommand {
    & $sc @args | Out-Null
    if($LASTEXITCODE -ne 0){throw "Service control failed with Windows error $LASTEXITCODE"}
}
function Assert-PlainDirectory([string]$Path) {
    $item=Get-Item -LiteralPath $Path -Force
    if(!$item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)){throw "Unexpected installation path $Path"}
}
function Protect-Directory([string]$Path,[bool]$Private) {
    $acl=New-Object Security.AccessControl.DirectorySecurity
    $acl.SetAccessRuleProtection($true,$false)
    $admin=New-Object Security.Principal.SecurityIdentifier('S-1-5-32-544')
    $acl.SetOwner($admin)
    foreach($principal in @('S-1-5-18','S-1-5-32-544','S-1-5-32-545')){
        if($Private -and $principal -eq 'S-1-5-32-545'){continue}
        $access=if($principal -eq 'S-1-5-32-545'){'ReadAndExecute'}else{'FullControl'}
        $who=New-Object Security.Principal.SecurityIdentifier($principal)
        $acl.AddAccessRule([Security.AccessControl.FileSystemAccessRule]::new($who,$access,'ContainerInherit,ObjectInherit','None','Allow'))
    }
    Set-Acl -LiteralPath $Path -AclObject $acl
}
$prior=Get-Service -Name $service -ErrorAction SilentlyContinue
if($prior){
    $old=(Get-ItemProperty -LiteralPath "HKLM:\SYSTEM\CurrentControlSet\Services\$service" -Name ImagePath).ImagePath
    if(!$old.Trim('"').StartsWith($root+'\',[StringComparison]::OrdinalIgnoreCase)){throw 'Service name already in use'}
}
# Only manage the two rules created by this installer for the previously registered program.
$ports=@{TCP=@('47984','47989','48010');UDP=@('47998','47999','48000')}
$previousRules=@{}
foreach($protocol in $ports.Keys){
    $name="$service-Home-$protocol"
    $rule=Get-NetFirewallRule -PolicyStore PersistentStore -Name $name -ErrorAction SilentlyContinue
    if(!$rule){continue}
    if(!$prior -or $rule.Group -ne $product){throw "Unrecognized firewall rule $name"}
    $previousHost=Join-Path (Split-Path -Parent $old.Trim('"')) "$id-host.exe"
    if(($rule | Get-NetFirewallApplicationFilter).Program -ne $previousHost){throw "Unexpected program for $name"}
    $previousRules[$protocol]=$rule
}
if($PSCmdlet.ParameterSetName -eq 'LAN'){
    if($previousRules.Count){throw 'Remove the existing Helios home network rules before changing their scope.'}
    if([Management.Automation.WildcardPattern]::ContainsWildcardCharacters($PrivateInterface)){throw 'Specify one network adapter'}
    $cards=@(Get-NetAdapter | Where-Object {$_.Name -eq $PrivateInterface -and $_.Status -eq 'Up'})
    if($cards.Count -ne 1){throw 'Select a connected home network adapter'}
    $index=$cards[0].ifIndex
    if((Get-NetConnectionProfile -InterfaceIndex $index).NetworkCategory -ne 'Private'){throw 'Home network must be Private'}
    # Match the exact directly attached IPv4 prefix. Never accept Any, a route through a VPN, or a wider network.
    $matchesFound=@(foreach($ip in Get-NetIPAddress -InterfaceIndex $index -AddressFamily IPv4 -AddressState Preferred){
        $bytes=[Net.IPAddress]::Parse($ip.IPAddress).GetAddressBytes()
        $bits=$ip.PrefixLength
        if(!(($bytes[0] -eq 10 -and $bits -ge 8) -or
             ($bytes[0] -eq 172 -and $bytes[1] -ge 16 -and $bytes[1] -le 31 -and $bits -ge 12) -or
             ($bytes[0] -eq 192 -and $bytes[1] -eq 168 -and $bits -ge 16))){continue}
        for($i=0;$i -lt 4;$i++){
            $shift=[Math]::Min(8,[Math]::Max(0,8*($i+1)-[int]$bits))
            $bytes[$i]=$bytes[$i] -band (255 -shl $shift)
        }
        if("$($bytes -join '.')/$bits" -eq $PrivateSubnet){$ip.IPAddress}
    })
    if($matchesFound.Count -ne 1){throw 'The requested home subnet must match one private IPv4 subnet on the selected interface'}
}
if($Remove){
    foreach($rule in $previousRules.Values){Remove-NetFirewallRule -InputObject $rule}
    if($prior){Stop-Service -Name $service -ErrorAction Stop; Invoke-ServiceCommand delete $service}
    Write-Output 'Service unregistered. Settings and pairings were retained.'
    return
}
if(Test-Path -LiteralPath $root){
    Assert-PlainDirectory $root
    $security=Get-Acl -LiteralPath $root
    $trusted=@('S-1-5-18','S-1-5-32-544')
    if($security.GetOwner([Security.Principal.SecurityIdentifier]).Value -notin $trusted){throw 'Existing installation has an unexpected owner'}
    foreach($ace in $security.GetAccessRules($true,$true,[Security.Principal.SecurityIdentifier])){
        if($ace.AccessControlType -eq 'Allow' -and $ace.IdentityReference.Value -notin $trusted -and
           ([int64]$ace.FileSystemRights -band 0xD0156)){throw 'Existing installation is writable by a non-administrator'}
    }
}else{
    New-Item -ItemType Directory -Path $root|Out-Null
    Protect-Directory $root $false
}
$private=Join-Path $root 'private'
if(!(Test-Path $private)){
    New-Item -ItemType Directory -Path $private|Out-Null
    Protect-Directory $private $true
}
Assert-PlainDirectory $private
$record=Join-Path $private 'owner.txt'
if(Test-Path $record){
    if((Get-Content -Raw -LiteralPath $record).Trim() -ne $owner){throw 'The service belongs to another Windows account'}
}else{
    [IO.File]::WriteAllText($record,$owner)
}
$profilePath=Join-Path $private $owner
if(!(Test-Path $profilePath)){
    New-Item -ItemType Directory -Path $profilePath|Out-Null
    # Migrate only the server identity and client list. Never import commands or settings from a user-writable file.
    $previous=Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) $product
    $required=@('private.pem','host.pem','helios-state.json')
    $present=@($required | Where-Object {Test-Path -LiteralPath (Join-Path $previous $_) -PathType Leaf})
    if($present.Count -eq 3){
        Assert-PlainDirectory $previous
        foreach($name in $required){
            $f=Get-Item -LiteralPath (Join-Path $previous $name)
            if(($f.Attributes -band [IO.FileAttributes]::ReparsePoint) -or $f.Length -gt 1MB){throw 'Invalid prior identity file'}
            [IO.File]::WriteAllBytes((Join-Path $profilePath $name),[IO.File]::ReadAllBytes($f.FullName))
        }
    }
}
Assert-PlainDirectory $profilePath
$folder=Join-Path $root ('host-'+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $folder|Out-Null
if($PreviewLauncher){
    # Only this versioned installation selects the preview. Ordinary installs target the released launcher.
    [IO.File]::WriteAllLines((Join-Path $folder 'arcadia-preview.txt'),[string[]]@($preview.FullName,$digest))
    if ($PrivateTV) { [IO.File]::WriteAllText((Join-Path $folder 'private-tv.flag'),'Reality') }
}
$assets=Join-Path $folder 'assets'
New-Item -ItemType Directory -Path $assets|Out-Null
foreach($file in @("$id.exe","$id-host.exe","$id-broker.exe","$id-service.exe","$id.ico",'README.md','LICENSE','NOTICE','assets/apps.json','assets/helios.png','assets/box.png','install-service.ps1')){
    $from=Get-Item -LiteralPath (Join-Path $source $file)
    if($from.Attributes -band [IO.FileAttributes]::ReparsePoint){throw 'Unexpected package link'}
    [IO.File]::Copy($from.FullName,(Join-Path $folder $file),$false)
}
$shaders=Join-Path $source 'assets\shaders'
$files=Get-ChildItem -LiteralPath $shaders -File -Recurse -Filter '*.hlsl'
if(!$files){throw 'Missing shaders'}
foreach($file in $files){
    $to=Join-Path $folder $file.FullName.Substring($source.Length+1)
    [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($to))|Out-Null
    [IO.File]::Copy($file.FullName,$to,$false)
}
$controller=Join-Path $source 'controller\ViGEmBus_1.22.0_x64_x86_arm64.exe'
if(Test-Path -LiteralPath $controller){
    if((Get-FileHash -LiteralPath $controller).Hash -ne '89220A7865076B342892F98865F3499FB7C4CFD673159E89D352C360FD014C6A'){throw 'Unexpected controller installer'}
    New-Item -ItemType Directory -Path (Join-Path $folder 'controller')|Out-Null
    [IO.File]::Copy($controller,(Join-Path $folder 'controller\ViGEmBus_1.22.0_x64_x86_arm64.exe'),$false)
}
$binary='"'+(Join-Path $folder "$id-service.exe")+'"'
$newHost=Join-Path $folder "$id-host.exe"
$added=@()
$moved=@()
try {
    if($prior){
        Stop-Service -Name $service
        $key="HKLM:\SYSTEM\CurrentControlSet\Services\$service"
        $svc=Get-CimInstance Win32_Service -Filter "Name='$service'"
        if((Invoke-CimMethod -InputObject $svc -MethodName Change -Arguments @{PathName=$binary}).ReturnValue){throw 'Service update failed'}
    }else{
        New-Service -Name $service -BinaryPathName $binary -DisplayName $product -StartupType Automatic -Description 'Local console streaming for Arcadia and Moonlight. Hosting is off until enabled.'|Out-Null
    }
    Start-Service -Name $service
    (Get-Service $service).WaitForStatus('Running',[TimeSpan]::FromSeconds(15))
    foreach($protocol in $ports.Keys){
        $name="$service-Home-$protocol"
        if($previousRules.ContainsKey($protocol)){
            # Versioned installation paths change. Retain the original profile, address and port restrictions.
            Set-NetFirewallRule -PolicyStore PersistentStore -Name $name -Program $newHost
            $moved+=$name
        }elseif($PSCmdlet.ParameterSetName -eq 'LAN'){
            $options=@{
                Name=$name; DisplayName="$product home streaming ($protocol)"; Group=$product
                Direction='Inbound'; Action='Allow'; Profile='Private'; Enabled='True'
                Program=$newHost; InterfaceAlias=$PrivateInterface; LocalAddress=$matchesFound[0]
                RemoteAddress=$PrivateSubnet; Protocol=$protocol; LocalPort=$ports[$protocol]
                EdgeTraversalPolicy='Block'; PolicyStore='PersistentStore'
            }
            New-NetFirewallRule @options | Out-Null
            $added+=$name
        }
    }
    Write-Output 'Helios service running.'
}catch{
    foreach($name in $added){Remove-NetFirewallRule -PolicyStore PersistentStore -Name $name -ErrorAction Continue}
    foreach($name in $moved){Set-NetFirewallRule -PolicyStore PersistentStore -Name $name -Program $previousHost -ErrorAction Continue}
    if($prior){
        Stop-Service -Name $service -ErrorAction Continue
        $svc=Get-CimInstance Win32_Service -Filter "Name='$service'"
        Invoke-CimMethod -InputObject $svc -MethodName Change -Arguments @{PathName=$old}|Out-Null
        Start-Service $service
    }elseif(Get-Service $service -ErrorAction SilentlyContinue){Invoke-ServiceCommand delete $service}
    throw
}
