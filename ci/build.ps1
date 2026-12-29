param([ValidateSet('ARM64')]$Arch='ARM64',[ValidateSet('Release','Debug')]$Config='Release',[switch]$TestSign,[switch]$Analyze,[string]$D3dUmdPath,[string]$PanvkDir,[string]$WglDir)
$ErrorActionPreference='Stop'
$PSNativeCommandUseErrorActionPreference=$true
foreach($argName in "D3dUmdPath","PanvkDir","WglDir"){
 $path=Get-Variable $argName -ValueOnly
 if($path){Set-Variable $argName (Resolve-Path -LiteralPath $path).Path}
}
Set-Location "$PSScriptRoot/.."
$root=$PWD.Path
$vs=& "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.ARM64 -property installationPath
if(!$vs){throw 'ARM64 tools missing'}
Import-Module "$vs\Common7\Tools\Microsoft.VisualStudio.DevShell.dll"
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=arm64 -host_arch=x64 -vcvars_ver=14.44 -winsdk=10.0.26100.0'
$kit="${env:ProgramFiles(x86)}\Windows Kits\10"
$ver='10.0.26100.0'
$bin="$kit\bin\$ver\x64"
$km="$kit\Include\$ver\km"
$lib="$kit\Lib\$ver\km\arm64"
$wdk=$bin
if(!(Test-Path "$km/dispmprt.h") -or !(Test-Path "$lib/displib.lib") -or !(Test-Path "$bin/InfVerif.exe")){
 foreach($t in 'x64','arm64'){
  nuget install "Microsoft.Windows.WDK.$t" -Version 10.0.26100.6584 -OutputDirectory out/kits -DirectDownload -NonInteractive -Source https://api.nuget.org/v3/index.json -DependencyVersion Lowest
 }
 $km=(Get-ChildItem out/kits -Recurse -Filter dispmprt.h | Select-Object -First 1).DirectoryName
 $lib=(Get-ChildItem out/kits -Recurse -Filter displib.lib | Where-Object FullName -Match 'km[\\/]arm64'|Select-Object -First 1).DirectoryName
 $wdk=(Get-ChildItem out/kits -Recurse -Filter infverif.exe|Where-Object FullName -Match 'x64[\\/]infverif'|Select-Object -First 1).DirectoryName
}
$inc="$kit/Include/$ver/shared"
if(!(Test-Path "$km/../shared/d3dkmddi.h")){throw 'Missing d3dkmddi.h'}
Write-Host "$lib $wdk"
foreach($f in "$km/dispmprt.h","$lib/displib.lib","$wdk/InfVerif.exe","$bin/signtool.exe"){if(!(Test-Path $f)){throw "Missing $f"}}
$cat=(Get-ChildItem $wdk,$bin,"$kit/bin/$ver/x86","$root/out/kits" -Filter Inf2Cat.exe -Recurse -ErrorAction SilentlyContinue|Select-Object -First 1).FullName
if(!$cat){throw 'Inf2Cat missing'}
$dir="$root/out/$Config"
New-Item $dir,dist -ItemType Directory -Force|Out-Null
Push-Location $dir
$opt=if($Config -eq 'Debug'){'/Od'}else{'/O2'}
$warnings=@('/W4','/WX','/external:anglebrackets','/external:W0')
if($Analyze){
 # /WX also makes PREfast diagnostics fatal.
 $warnings+='/analyze','/analyze:external-'
}
Remove-Item *.obj -ErrorAction SilentlyContinue
$src=(Get-ChildItem "$root/kmd/*.cpp").FullName
cl /nologo /c /kernel /Oi /std:c++17 @warnings $opt /GS /GR- /Zl /D_ARM64_ /DARM64 /D_WIN64 /D_WIN32_WINNT=0x0A00 /DNTDDI_VERSION=0x0A000008 "/I$km" "/I$km/crt" "/I$inc" "/I$km/../shared" @src
link /nologo /driver /subsystem:native /machine:arm64 /entry:GsDriverEntry /nodefaultlib /out:vkbase_kmd.sys "/libpath:$lib" *.obj ntoskrnl.lib hal.lib displib.lib BufferOverflowFastFailK.lib arm64rt.lib libcntpr.lib
$ddi=@("/I$km/../um","/I$km/../shared")
cl /nologo /std:c++17 /EHsc /MT /LD @warnings $opt @ddi "$root/umd11/driver.cpp" /link "/def:$root/umd11/vkbase.def" /out:vkbase_umd11.dll /implib:../vkbase_umd11.lib
$headers=dumpbin /headers vkbase_umd11.dll
if(!($headers -match 'AA64 machine')){throw 'Not ARM64'}
$exports=dumpbin /exports vkbase_umd11.dll
$exports | Out-Host
$names=@($exports | Where-Object {$_ -match '^\s*\d+\s+[0-9a-f]+\s+[0-9a-f]{8}\s+\S+'} | ForEach-Object {($_.Trim() -split '\s+')[3]})
if(($names -join ',') -cne 'OpenAdapter10,OpenAdapter10_2'){throw 'UMD exports'}
cl /nologo /std:c++17 /EHsc @warnings /MT $opt @ddi "$root/tools/vkbdiag/main.cpp" /Fe:vkbdiag.exe gdi32.lib advapi32.lib
Remove-Item *.obj
Copy-Item "$root/package/vkbase.inf","$root/package/install-test.ps1" .
. "$root/ci/graphics.ps1"
& "$wdk/InfVerif.exe" /w vkbase.inf
if(!$TestSign){Pop-Location;return}
$c=New-SelfSignedCertificate -Type CodeSigningCert -Subject 'CN=Vkbase ephemeral test' -CertStoreLocation Cert:\CurrentUser\My -KeyExportPolicy NonExportable
Export-Certificate -Cert $c -FilePath vkbase.cer
try {
 Import-Certificate -FilePath vkbase.cer -CertStoreLocation Cert:\LocalMachine\Root
 function SignFile($f){
  & "$bin/signtool.exe" sign /fd SHA256 /sha1 $c.Thumbprint $f
  & "$bin/signtool.exe" verify /pa /v $f
  if((Get-AuthenticodeSignature $f).SignerCertificate.Thumbprint -ne $c.Thumbprint){throw "Unexpected signer: $f"}
  # A test-only certificate must not be trusted for retail kernel loading.
  $PSNativeCommandUseErrorActionPreference=$false
  $policy=& "$bin/signtool.exe" verify /kp /v $f 2>&1
  $code=$LASTEXITCODE
  $PSNativeCommandUseErrorActionPreference=$true
  $policy | Out-Host
  if($code -ne 1 -or ($policy -join ' ') -notmatch 'Signing Cert does not chain to a Microsoft Root Cert' -or ($policy -join ' ') -notmatch 'Number of errors: 1\b'){throw "Unexpected retail policy result for $f"}
  Write-Host "Test-only $f verified. Retail kernel trust rejected as required."
  $global:LASTEXITCODE=0
 }
 SignFile vkbase_kmd.sys
 SignFile vkbdiag.exe
 SignFile vkbase_umd11.dll
 foreach($file in $extra){if($file -like "*.dll"){SignFile $file}}
 & $cat "/driver:$dir" /os:10_CO_ARM64
 SignFile vkbase.cat
}finally{
 Remove-Item "Cert:\LocalMachine\Root\$($c.Thumbprint)" -ErrorAction SilentlyContinue
 Remove-Item "Cert:\CurrentUser\My\$($c.Thumbprint)" -DeleteKey
}
$files='vkbase_umd11.dll','vkbase_kmd.sys','vkbase.inf','vkbase.cat','vkbase.cer','vkbdiag.exe','install-test.ps1'
$files+=$extra
$files | ForEach-Object {"$((Get-FileHash $_).Hash)  $_"}|Set-Content SHA256SUMS.txt -Encoding ascii
Compress-Archive -Path ($files+'SHA256SUMS.txt') -DestinationPath "$root/dist/vkbase-wddm-arm64-$($Config.ToLower()).zip" -Force
Pop-Location
