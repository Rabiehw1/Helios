#Requires -Version 5.1
#Requires -RunAsAdministrator
# Install from a verified Helios package. Does not enable streaming, change firewall rules or install drivers.
[CmdletBinding()]
param([switch]$Remove)
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$service='ArcadiaHelios'
$product='Arcadia Helios'
$id='helios'
$owner=[Security.Principal.WindowsIdentity]::GetCurrent().User.Value
$root=Join-Path ([Environment]::GetFolderPath('ProgramFiles')) $product
$source=$PSScriptRoot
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
if($Remove){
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
    Write-Output 'Helios service running.'
}catch{
    if($prior){
        $svc=Get-CimInstance Win32_Service -Filter "Name='$service'"
        Invoke-CimMethod -InputObject $svc -MethodName Change -Arguments @{PathName=$old}|Out-Null
        Start-Service $service
    }elseif(Get-Service $service -ErrorAction SilentlyContinue){Invoke-ServiceCommand delete $service}
    throw
}
