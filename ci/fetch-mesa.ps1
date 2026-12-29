$ErrorActionPreference='Stop'
$repo='Alhkxsj/mesa-virtio'
$base="https://api.github.com/repos/$repo/actions"
$headers=@{Authorization="Bearer $env:GH_TOKEN"}
function GetMetadata($url){
 Invoke-RestMethod -Uri $url -Headers $headers -MaximumRetryCount 2 -RetryIntervalSec 3
}
if($env:MESA_RUN){
 if($env:MESA_RUN -notmatch '^\d+$'){throw 'Invalid Mesa run ID'}
 $runs=@(GetMetadata "$base/runs/$env:MESA_RUN")
}else{
 $runs=(GetMetadata "$base/runs?branch=main&status=success&per_page=100").workflow_runs
}
foreach($run in $runs){
 if($run.conclusion -ne 'success' -or $run.head_branch -ne 'main' -or
    $run.head_repository.full_name -ne $repo -or $run.event -notin 'push','workflow_dispatch'){continue}
 $list=(GetMetadata "$base/runs/$($run.id)/artifacts").artifacts
 $pair=@{}
 foreach($kind in 'panvk','panfrost-wgl'){
  $a=$list|Where-Object {$_.name -eq "virtio-kbase-win-arm64-$kind" -and !$_.expired}|Select-Object -First 1
  if($a){$pair[$kind]=$a}
 }
 if($pair.Count -ne 2){continue}
 Write-Host "Mesa run $($run.id) commit $($run.head_sha)"
 foreach($kind in $pair.Keys){
  $a=$pair[$kind]
  $zip="$kind.zip"
  try{
   Invoke-WebRequest "$base/artifacts/$($a.id)/zip" -Headers $headers -OutFile $zip
  }catch{
   # Public download mirror. Authenticate the archive against GitHub metadata below.
   Invoke-WebRequest "https://nightly.link/$repo/actions/artifacts/$($a.id).zip" -OutFile $zip -MaximumRetryCount 2
  }
  if("sha256:$((Get-FileHash $zip).Hash)" -ne $a.digest){throw "Invalid digest for $kind"}
  Expand-Archive $zip "mesa/$kind"
 }
 return
}
throw 'No successful main run with both unexpired Mesa artifacts'
