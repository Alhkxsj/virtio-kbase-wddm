# ARM64 graphics test package

Run from the repository root in PowerShell on the Windows build machine.

```powershell
pwsh ./ci/build.ps1 -TestSign -D3dUmdPath C:\mesa\vkbase_d3d11.dll -PanvkDir C:\mesa\vulkan -WglDir C:\mesa\wgl
```

Each option is independent. Supply flat directories containing only the ARM64 ICD and its DLL dependencies. Put panfrost_icd.aarch64.json beside the Vulkan DLL. The build rewrites the staged manifest to reference the local DLL. D3D dependencies must already be available or included in the supplied directories. The script signs staged copies and generates the catalog after signing.

After installation run `vkbdiag.exe --d3d11-probe`. Module flags indicate process module presence. Clear and Flush return void, so the final HRESULT reports the first resource creation failure or GetDeviceRemovedReason after Flush. This does not verify pixel output or GPU completion.

## First boot on Windows ARM64

Use a disposable test-signing overlay. Boot with RAMFB as the only display device.
Windows can otherwise select the generic viogpudo driver before the matching
Kbase package is staged. The MT6991 test image crashed during display removal.

Run the following in elevated Windows PowerShell with the expected signer
thumbprint from the build. The staging path verifies the package, checks for
a connected virtio GPU and adds the INF to the driver store without removing
drivers or requesting live installation.

```powershell
.\install-test.ps1 -DisposableOverlay -StageOnly -Thumbprint $expectedThumbprint
```

After successful staging, shut down fully. Replace RAMFB with
`virtio-gpu-kbase-pci` and cold boot the same overlay. Verify the selected
driver with `pnputil /enum-devices /connected /class Display /drivers` and
run `vkbdiag.exe --info`. Staging alone cannot verify the active driver.
