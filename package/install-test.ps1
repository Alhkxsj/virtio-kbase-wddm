param([Parameter(Mandatory)][string]$Thumbprint,[switch]$DisposableOverlay,[switch]$Uninstall)
$ErrorActionPreference='Stop'
if(!$DisposableOverlay -or $env:PROCESSOR_ARCHITECTURE -ne 'ARM64'){throw 'Only for an ARM64 disposable overlay'}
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
foreach($file in 'vkbase.inf','vkbase.cat','vkbase_kmd.sys','vkbase.cer','vkbase_umd11.dll','vkbdiag.exe','install-test.ps1'){
 if(!$verified[$file]){throw "Missing checksum: $file"}
}
$inFiles=$false
foreach($row in Get-Content vkbase.inf){
 $t=$row.Trim()
 if($t -match '^\[(.+)\]$'){$inFiles=($Matches[1] -eq 'SourceDisksFiles');continue}
 if($inFiles -and $t -match '^([a-z0-9_.-]+)=1$' -and !$verified[$Matches[1]]){throw "Missing checksum: $t"}
}
RemoveVkbaseDriver
foreach($s in 'Root','TrustedPublisher'){Import-Certificate -FilePath ./vkbase.cer -CertStoreLocation "Cert:\LocalMachine\$s"}
pnputil /add-driver vkbase.inf /install
if($LASTEXITCODE){throw 'Install failed'}
