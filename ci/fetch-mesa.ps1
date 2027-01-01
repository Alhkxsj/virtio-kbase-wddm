$ErrorActionPreference='Stop'
$repo='Alhkxsj/mesa-virtio'
$base="https://api.github.com/repos/$repo/actions"
$headers=@{Authorization="Bearer $env:GH_TOKEN"}
function GetMetadata($url){
 Invoke-RestMethod -Uri $url -Headers $headers -MaximumRetryCount 2 -RetryIntervalSec 3
}
$runId=if($env:MESA_RUN){$env:MESA_RUN}else{'53082053770'}
if($runId -notmatch '^\d+$'){throw 'Invalid Mesa run ID'}
$run=GetMetadata "$base/runs/$runId"
if($run.conclusion -ne 'success' -or $run.head_sha -ne '6500385182d11d33f38c959858e1491ed011e2ff' -or
   $run.head_repository.full_name -ne $repo -or $run.event -notin 'push','workflow_dispatch'){
 throw "Expected a successful build of the pinned Step 1 Mesa commit, got $($run.head_sha) ($($run.status))"
}
Write-Host "Mesa run $($run.id) commit $($run.head_sha)"
$list=(GetMetadata "$base/runs/$runId/artifacts").artifacts
$a=$list | Where-Object {$_.name -eq 'virtio-kbase-win-arm64-panvk' -and !$_.expired} | Select-Object -First 1
if(!$a){throw 'Missing or expired PanVK artifact'}
$zip='panvk.zip'
try{
 Invoke-WebRequest "$base/artifacts/$($a.id)/zip" -Headers $headers -OutFile $zip
}catch{
 Invoke-WebRequest "https://nightly.link/$repo/actions/artifacts/$($a.id).zip" -OutFile $zip -MaximumRetryCount 2
}
if("sha256:$((Get-FileHash $zip).Hash)" -ne $a.digest){throw 'Invalid PanVK digest'}
Expand-Archive $zip mesa/panvk
