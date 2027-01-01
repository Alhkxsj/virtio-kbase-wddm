param([Parameter(Mandatory)][string]$Thumbprint,[switch]$DisposableOverlay,[switch]$Uninstall,[switch]$StageOnly)
$ErrorActionPreference='Stop'
if(!$DisposableOverlay -or $env:PROCESSOR_ARCHITECTURE -ne 'ARM64'){throw 'Only for an ARM64 disposable overlay'}
if($StageOnly -and $Uninstall){throw 'StageOnly cannot uninstall drivers'}
Set-Location $PSScriptRoot
$c=Get-PfxCertificate ./vkbase.cer
if($Thumbprint -ne $c.Thumbprint){throw 'Unexpected signing identity'}
function RemoveVkbaseDriver {
 Get-WindowsDriver -Online | Where-Object { (Split-Path $_.OriginalFileName -Leaf) -eq 'vkbase.inf' -and $_.ProviderName -eq 'Alhkxsj' } | ForEach-Object {
  pnputil /delete-driver $_.Driver /uninstall
  if($LASTEXITCODE){throw 'Remove failed'}
 }
}
if($Uninstall){
 RemoveVkbaseDriver
 foreach($s in 'Root','TrustedPublisher'){Remove-Item "Cert:\LocalMachine\$s\$Thumbprint" -ErrorAction SilentlyContinue}
 return
}
$verified=@{}
foreach($row in Get-Content SHA256SUMS.txt){
 if($row -notmatch '^([0-9a-f]{64})  ([a-z0-9_.-]+)$'){throw 'Malformed SHA256SUMS.txt'}
 $hash=$Matches[1]
 $file=$Matches[2]
 if((Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -ne $hash){throw "Checksum mismatch: $file"}
 if($file -match '\.(sys|cat|exe|dll)$' -and (Get-AuthenticodeSignature $file).SignerCertificate.Thumbprint -ne $Thumbprint){throw $file}
 $verified[$file]=$true
}
foreach($file in 'vkbase.inf','vkbase.cat','vkbase_kmd.sys','vkbase.cer','vkbdiag.exe','install-test.ps1'){
 if(!$verified[$file]){throw "Missing checksum: $file"}
}
$inFiles=$false
foreach($row in Get-Content vkbase.inf){
 $t=$row.Trim()
 if($t -match '^\[(.+)\]$'){$inFiles=($Matches[1] -eq 'SourceDisksFiles');continue}
 if($inFiles -and $t -match '^([a-z0-9_.-]+)=1$' -and !$verified[$Matches[1]]){throw "Missing checksum: $t"}
}
if($verified['panfrost_icd.aarch64.json']){
 & .\vkbdiag.exe --check-loader
 if($LASTEXITCODE){
  Write-Warning 'Install the Windows ARM64 Vulkan 1.4 runtime from https://vulkan.lunarg.com/sdk/home before running --vk-triangle or vkcube. Driver staging and direct --panvk-test can proceed.'
 }
}
# Never detach an active display driver during first-boot provisioning.
if($StageOnly){
 $gpu=Get-CimInstance Win32_PnPEntity -Filter 'Present = TRUE' -ErrorAction Stop |
  Where-Object { $_.DeviceID -like 'PCI\VEN_1AF4&DEV_1050*' }
 if($gpu){throw 'Shut down and boot this overlay with RAMFB only before staging'}
}
# Stripped ARM64 images may lack the TrustedPublisher store. Opening it
# read/write creates it if absent. Keep the old driver until trust is ready.
foreach($s in 'TrustedPublisher','Root'){
 $store=[System.Security.Cryptography.X509Certificates.X509Store]::new($s,[System.Security.Cryptography.X509Certificates.StoreLocation]::LocalMachine)
 try {
  $store.Open([System.Security.Cryptography.X509Certificates.OpenFlags]::ReadWrite)
  $store.Add($c)
  if($store.Certificates.Find('FindByThumbprint',$Thumbprint,$false).Count -eq 0){throw "Certificate missing from $s"}
 } finally {
  $store.Close()
 }
}
if($StageOnly){
 pnputil /add-driver vkbase.inf
 if($LASTEXITCODE -notin 0,3010){throw "Staging failed ($LASTEXITCODE)"}
 Write-Output 'Driver staged. Shut down fully before switching from RAMFB to Kbase.'
 return
}
RemoveVkbaseDriver
pnputil /add-driver vkbase.inf /install
if($LASTEXITCODE -eq 3010){Write-Output 'Driver installed. Restart required.';return}
if($LASTEXITCODE){throw "Install failed ($LASTEXITCODE)"}
