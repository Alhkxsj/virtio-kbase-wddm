# Run in the staging directory after copying the standalone INF.
$extra=@()
$settings=@()
function StageGraphics($source,$name){
 if($name -notmatch '^[a-zA-Z0-9_.-]+\.(dll|json)$'){throw "Unsafe INF filename $name"}
 if($name -eq 'vkbase_umd11.dll'){throw "Reserved filename $name"}
 if($name -in $extra){
  if((Get-FileHash $source).Hash -ne (Get-FileHash $name).Hash){throw "Conflicting $name"}
  return
 }
 Copy-Item -LiteralPath $source -Destination $name -Force
 if($name -like '*.dll' -and !((dumpbin /headers $name) -match 'AA64 machine')){throw "Not ARM64: $name"}
 $script:extra+=$name
}
$inf=Get-Content vkbase.inf -Raw
if($D3dUmdPath){
 StageGraphics $D3dUmdPath 'vkbase_d3d11.dll'
 $exports=dumpbin /exports vkbase_d3d11.dll
 foreach($symbol in 'OpenAdapter10','OpenAdapter10_2'){
  if(!($exports -match "\s$symbol\s*$")){throw "Missing $symbol"}
 }
 $inf=$inf.Replace('"<>","<>","<>","<>"','"<>","%13%\vkbase_d3d11.dll","%13%\vkbase_d3d11.dll","<>"')
}
foreach($folder in @($PanvkDir,$WglDir)){
 if(!$folder){continue}
 Get-ChildItem -LiteralPath $folder -File -Filter '*.dll' | ForEach-Object {StageGraphics $_.FullName $_.Name}
}
if($PanvkDir){
 $json='panfrost_icd.aarch64.json'
 StageGraphics (Join-Path $PanvkDir $json) $json
 $manifest=Get-Content $json -Raw|ConvertFrom-Json
 $dll=[IO.Path]::GetFileName($manifest.ICD.library_path)
 if(!$dll -or $dll -notin $extra){throw 'Missing Vulkan ICD library'}
 $manifest.ICD.library_path=".\$dll"
 $manifest|ConvertTo-Json -Depth 16|Set-Content $json -Encoding ascii
 $settings+='HKR,,VulkanDriverName,0x00000000,"%13%\panfrost_icd.aarch64.json"'
}
if($WglDir){
 if('libgallium_wgl.dll' -notin $extra){throw 'Missing WGL ICD'}
 $settings+='HKR,,OpenGLDriverName,0x00010000,"%13%\libgallium_wgl.dll"','HKR,,OpenGLVersion,0x00010001,1','HKR,,OpenGLFlags,0x00010001,3'
}
if($extra){
 $inf=$inf.Replace('[DriverSettings]',(@('[DriverSettings]')+$settings -join "`r`n"))
 $inf=$inf.Replace('[DriverFiles]',(@('[DriverFiles]')+$extra -join "`r`n"))
 $sources=@($extra|ForEach-Object {"$_=1"})
 $inf.Replace('[SourceDisksFiles]',(@('[SourceDisksFiles]')+$sources -join "`r`n"))|Set-Content vkbase.inf -Encoding ascii
}
