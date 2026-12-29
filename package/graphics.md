# ARM64 graphics test package

Run from the repository root in PowerShell on the Windows build machine.

```powershell
pwsh ./ci/build.ps1 -TestSign -D3dUmdPath C:\mesa\vkbase_d3d11.dll -PanvkDir C:\mesa\vulkan -WglDir C:\mesa\wgl
```

Each option is independent. Supply flat directories containing only the ARM64 ICD and its DLL dependencies. Put panfrost_icd.aarch64.json beside the Vulkan DLL. The build rewrites the staged manifest to reference the local DLL. D3D dependencies must already be available or included in the supplied directories. The script signs staged copies and generates the catalog after signing.

After installation run `vkbdiag.exe --d3d11-probe`. Module flags indicate process module presence. Clear and Flush return void, so the final HRESULT reports the first resource creation failure or GetDeviceRemovedReason after Flush. This does not verify pixel output or GPU completion.
