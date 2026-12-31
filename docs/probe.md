# MT6991 probe, 26300.9457 baseline

The APK ships a JNI DSO (ELF entry zero), not a CLI. Used the normal
[0d20754 Android executable](https://github.com/AnyLaySys/qemu-gzvm/actions/runs/52415754457)
from artifact 18101835574. The artifact JNI and installed JNI hashes differ.
Firmware SHA256: 01897df8a67da51fdc7de78e8ea7f6e95337cc216cef1977afba4b106648bd00.

Device help defaults: hostmem=0, vectors=3, xres=1280, yres=800.
Used virt/gzvm, host CPU, 8 vCPUs, no default devices, no NIC, no ramfb,
display none, one vector per PCI function. Order: blk, keyboard, tablet,
virtio-gpu-kbase-pci,hostmem=256M,vectors=1,xres=1280,yres=720.
Each boot used a fresh qcow2 overlay and -no-reboot.

|QMP region|inclusive GPA|attributes|
|---|---|---|
|1|10010000–10010fff|32, MSI-X|
|2|1000c000–1000ffff|32 prefetchable, common/ISR/device/notify at 4K steps|
|4/5|400000000–40fffffff|64 prefetchable, virtio-kbase-arena RAM|

Both 1536 and 2560 MiB produced these ranges. One registration followed
by kept-mapped events. The smaller run stayed alive through the last
49.5 s sample. At 2560 MiB screendump showed TianoCore at 1280x720 and
BdsDxe boot text, then an inactive display. Serial reported Boot0002 start,
Windows kernel patches and active trampolines. This proves early graphics
and OS loader activity, not the specific GOP handle, desktop, or KMD binding.
Never bake these BAR addresses into the driver.
Repeat 2560 MiB boot reached 58,869,760 guest read bytes and 51,712 written. Host memory guard requested QMP quit at 641 MiB MemAvailable. SHUTDOWN reason host-qmp-quit.

### Experimental cursor and virtual scanline

The default remains the software pointer. Setting the DWORD
`HKLM\SYSTEM\CurrentControlSet\Services\vkbase\Parameters\HardwareCursor`
to 1 before starting the adapter enables the 64×64 color cursor path. Use only
on a test guest with a QEMU display frontend that draws guest cursors. Verify
alpha, hotspot, hide/show, screen edges and a device restart. Remove the value
and restart the adapter to revert. Cursor diagnostics refuse to move a live pointer.
GetScanLine estimates the advertised 60 Hz raster from interrupt time, including
30 blank lines. It does not measure host panel timing or generate a VSync interrupt.

### Live PanVK check

On a Linux Mali host with Vulkan 1.4 and the Khronos validation layer, run
from the repository root on a test system.

```sh
g++ -std=c++17 -Wall -Wextra -Werror tests/panvk_live.cpp -l:libvulkan.so.1 -o /tmp/panvk-live
VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation timeout 180 /tmp/panvk-live 1000
```

Each round recreates the instance and device, verifies 256 compute results,
then draws a triangle with a 32×32 scissor into a 64×64 RGBA target.
Readback checks every channel inside and outside the scissor. The Windows
`--panvk-test` path uses the same workloads. The Linux run does not exercise
the Windows miniport, swapchain or virtual transport.

Regenerate the graphics shaders from `tools/vkbdiag` with
`glslangValidator -V panvk.vert --vn vertShader -o panvk_vert_spv.h`
and `glslangValidator -V panvk.frag --vn fragShader -o panvk_frag_spv.h`.

For 0.3.0.2 and newer, test hostmem=256M, 512M or 1024M on the
MT6991 high window. The translated BAR4 resource, virtio shared-memory
capability and kbase reply must agree. With DebugTrace enabled, run
vkbdiag --info and compare TraceBar4Bytes and TraceLinearBytes. A 1 GiB
BAR leaves 1069481984 bytes for the linear WDDM segment after reserving
4 MiB for context slots and 64 KiB at the tail. The independent vram=1024M
option limits GPU-only allocations. It does not resize BAR4.
Use a disposable overlay with RAMFB for staging before increasing hostmem.

For 0.3.0.3, check DXGI on the Kbase adapter after a cold boot. The
system-memory aperture is a 1 GiB mapping window across allocations.
VidMm limits shared memory further based on guest RAM. With a 1536 MiB
guest expect about 760 MiB shared, up from 64 MiB, and no change in
dedicated bytes at the same BAR4 size. The 64 MiB per-image check remains.
