param([Parameter(Mandatory)][string]$Thumbprint,[switch]$DisposableOverlay,[switch]$Uninstall)
$ErrorActionPreference='Stop'
if(!$DisposableOverlay -or $env:PROCESSOR_ARCHITECTURE -ne 'ARM64'){throw 'Only for an ARM64 disposable overlay'}
Set-Location $PSScriptRoot
$c=Get-PfxCertificate ./vkbase.cer
if($Thumbprint -ne $c.Thumbprint){throw 'Unexpected signing identity'}
if($Uninstall){
 Get-WindowsDriver -Online | Where-Object { (Split-Path $_.OriginalFileName -Leaf) -eq 'vkbase.inf' -and $_.ProviderName -eq 'Alhkxsj' } | ForEach-Object {
  pnputil /delete-driver $_.Driver /uninstall
  if($LASTEXITCODE){throw 'Remove failed'}
 }
 foreach($s in 'Root','TrustedPublisher'){Remove-Item "Cert:\LocalMachine\$s\$Thumbprint" -ErrorAction SilentlyContinue}
 return
}
foreach($file in 'vkbase_kmd.sys','vkbase.cat','vkbdiag.exe'){
 if((Get-AuthenticodeSignature $file).SignerCertificate.Thumbprint -ne $Thumbprint){throw $file}
}
foreach($s in 'Root','TrustedPublisher'){Import-Certificate -FilePath ./vkbase.cer -CertStoreLocation "Cert:\LocalMachine\$s"}
pnputil /add-driver vkbase.inf /install
if($LASTEXITCODE){throw 'Install failed'}
