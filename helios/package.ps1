# Build the Windows dashboard and stage a portable bundle alongside the native host.
[CmdletBinding()]
param([string]$Build = 'cmake-build-win',[switch]$Test)
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
Push-Location (Join-Path $PSScriptRoot '..')
try {
    $identity = Get-Content -Raw helios/Identity.cs.in
    $names = @{}
    foreach($line in Get-Content helios/branding.cmake) {
        if($line -match '^set\((\w+) "([^"]+)"\)') {
            $names[$Matches[1]] = $Matches[2]
            $identity = $identity.Replace("@$($Matches[1])@",$Matches[2])
        }
    }
    $exe = $names.HELIOS_BINARY
    $version = $names.HELIOS_VERSION
    $dist=Join-Path $Build $names.HELIOS_NAME
    $art="branding\$exe"
    $core="$Build\$exe-host.exe"
    if((Get-Item $core).VersionInfo.ProductName -ne $names.HELIOS_PRODUCT) {throw 'Rebuild the native host first'}
    New-Item -ItemType Directory -Path "$dist/assets" -Force|Out-Null
    $identity | Set-Content "$Build\Identity.cs" -Encoding utf8
    $csc="$env:SystemRoot\Microsoft.NET\Framework64\v4.0.30319\csc.exe"
    $src=@("$Build\Identity.cs",'helios\Host.cs','helios\ServiceLink.cs','helios\Helios.cs')
    $opts=@('/nologo','/optimize+','/platform:x64','/r:System.Windows.Forms.dll','/r:System.Drawing.dll','/r:System.ServiceProcess.dll',
        '/r:System.Web.Extensions.dll',"/win32icon:$art\$exe.ico","/resource:$art\arcadia-$exe.png,Helios.png")
    & $csc @opts /target:winexe "/out:$dist\$exe.exe" @src
    if($LASTEXITCODE){throw 'Dashboard build failed'}
    & $csc @opts /target:winexe "/out:$dist\$exe-broker.exe" "$Build\Identity.cs" helios\Host.cs helios\ServiceLink.cs helios\Broker.cs
    if($LASTEXITCODE){throw 'Broker build failed'}
    Copy-Item "$Build/$exe-service.exe",helios/install-service.ps1,helios/test-service.ps1 $dist -Force
    Copy-Item $core,LICENSE,NOTICE,"$art\$exe.ico" $dist -Force
    Copy-Item src_assets/windows/assets/shaders "$dist/assets" -Recurse -Force
    Copy-Item "$art\arcadia-$exe.png" "$dist/assets/$exe.png" -Force
    Copy-Item src_assets/common/assets/box.png "$dist/assets" -Force
    '{"env":{},"apps":[]}' | Set-Content "$dist/assets/apps.json" -Encoding ascii
    # Keep the original, signed installer intact. Never run it during builds or app startup.
    $driverName='ViGEmBus_1.22.0_x64_x86_arm64.exe'
    $driver="cmake-build-tools/$driverName"
    if(!(Test-Path -LiteralPath $driver)){
        New-Item -ItemType Directory cmake-build-tools -Force|Out-Null
        Invoke-WebRequest -Uri "https://github.com/nefarius/ViGEmBus/releases/download/v1.22.0/$driverName" -OutFile $driver
    }
    if((Get-FileHash $driver).Hash -ne '89220A7865076B342892F98865F3499FB7C4CFD673159E89D352C360FD014C6A') {throw 'Unexpected ViGEmBus package'}
    $signature=Get-AuthenticodeSignature $driver
    if($signature.Status -ne 'Valid' -or $signature.SignerCertificate.Thumbprint -ne '1F431092EC96A80B41AB5317F53AC02EA6F9B89B') {throw 'ViGEmBus signature verification failed'}
    New-Item -ItemType Directory "$dist/controller" -Force|Out-Null
    Copy-Item $driver "$dist/controller" -Force
    if($Test){
        & $csc @opts /target:exe /main:Verify "/out:$dist-test.exe" helios\Verify.cs
        if($LASTEXITCODE){throw 'Test compile failed'}
        & "$dist-test.exe" (Resolve-Path $dist).Path
        if($LASTEXITCODE){throw 'Host checks failed'}
    }
    Copy-Item helios/README.md $dist -Force
    $artifact="$Build\$exe-$version-windows-x64.zip"
    # Construct the archive exclusively from known runtime files, even in a reused build tree.
    $include = @("$exe.exe","$exe-service.exe","$exe-broker.exe","install-service.ps1","test-service.ps1","$exe-host.exe","$exe.ico",'README.md','LICENSE','NOTICE',"controller/$driverName",
                 'assets/apps.json','assets/box.png',"assets/$exe.png")
    $shaderRoot=(Resolve-Path 'src_assets/windows/assets').Path
    $include+=@(Get-ChildItem "$shaderRoot/shaders" -File -Recurse -Filter '*.hlsl' | ForEach-Object {
        'assets/'+[IO.Path]::GetRelativePath($shaderRoot,$_.FullName).Replace('\','/')
    })
    # The elevated setup reads its runtime files from PE resources, so updates
    # never copy loose executables from a user-writable download directory.
    $payload = @($include | Where-Object {$_ -notin 'install-service.ps1','test-service.ps1'})
    $setupDir = (New-Item -ItemType Directory -Path "$Build/setup-resources" -Force).FullName
    $list = Join-Path $setupDir 'payload.txt'
    [IO.File]::WriteAllLines($list, [string[]]$payload, [Text.Encoding]::ASCII)
    $rc = Join-Path $setupDir 'payload.rc'
    $lines = @('100 RCDATA "' + $list.Replace('\','/') + '"')
    $resource = 101
    foreach($leaf in $payload){
        $inputFile = (Resolve-Path -LiteralPath (Join-Path $dist $leaf)).Path.Replace('\','/')
        $lines += "$resource RCDATA " + '"' + $inputFile + '"'
        $resource++
    }
    [IO.File]::WriteAllLines($rc, [string[]]$lines, [Text.UTF8Encoding]::new($false))
    $windres = Get-Command windres.exe -ErrorAction Stop
    $compiler = Get-Command g++.exe -ErrorAction Stop
    $object = Join-Path $setupDir 'payload.o'
    & $windres.Source -c 65001 -i $rc -o $object
    if($LASTEXITCODE){throw 'Setup resource build failed'}
    $setup = Join-Path $dist "$exe-setup.exe"
    & $compiler.Source -std=c++20 -O2 -Wall -Wextra -Werror -static -municode -mwindows helios/install-service.cpp $object -o $setup -ladvapi32 -lole32 -loleaut32 -lshell32 -luuid
    if($LASTEXITCODE){throw 'Native setup build failed'}
    $check = Start-Process -FilePath (Resolve-Path -LiteralPath $setup).Path -ArgumentList '--verify-package' -Wait -PassThru -WindowStyle Hidden
    if($check.ExitCode){throw 'Native setup payload verification failed'}
    $include += "$exe-setup.exe"
    $zip=[IO.Compression.ZipArchive]::new([IO.File]::Create($artifact),[IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach($leaf in $include) {
            [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip,(Join-Path $dist $leaf),$leaf) | Out-Null
        }
    } finally { $zip.Dispose() }
    $sha=(Get-FileHash $artifact -Algorithm SHA256).Hash.ToLowerInvariant()
    "$sha  $(Split-Path $artifact -Leaf)" | Set-Content "$artifact.sha256" -Encoding ascii
    [ordered]@{schema=1;id=$exe;name=$names.HELIOS_PRODUCT;version=$version;package="windows-x86_64";exe="$exe.exe";platform='windows-x64';executable="$exe.exe";archive=(Split-Path $artifact -Leaf);sha256=$sha;size=(Get-Item $artifact).Length} |
        ConvertTo-Json | Set-Content "$Build\$exe-manifest.json" -Encoding utf8
    Write-Output "Packaged $artifact"
} finally { Pop-Location }
