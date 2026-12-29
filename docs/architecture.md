# MT6991 / GZVM / Windows ARM64 GPU 设计评审 0

核查基线：ALS 76dfa64、QEMU 0d20754、virtio-kbase 1434208、Mesa d72e8fb、EDK2 661edcbc2。以下路径相对各仓库。仅静态调研，未运行 Windows、WDK 或 GPU。所有工期、性能门槛均为规划值。

## 选择与否决条件

保留一个宿主协议 virtio-gpu-kbase-pci。Windows 实现单适配器 WDDM 2.x full miniport，以 2.2 为首个评估目标，提供 VidPN、VidMm、VidSch、共享分配和复位。PanVK 与 D3D UMD 共用用户态设备和资源层。首版不承诺 GpuMmu 已能工作。若不能把 VidMm VA、驻留和隔离落实到真实 Mali 地址空间，停止扩展 API，先修协议。禁止虚报能力、全局关闭抢占或 TDR、把 BasicDisplay 当最终桌面、添加旁路设备拷帧。

### PCI 与中断证据

* QEMU hw/display/virtio-gpu-pci-kbase.c:25 将子设备接到 GPU PCI base。virtio-gpu-pci.c:29 强制 modern。hw/virtio/virtio-pci.c:2213、include/hw/pci/pci.h 和 virtio_ids.h 给出 1AF4:(1040h+16)=1050h。与普通 virtio GPU 共 ID。实验 INF 限定专用镜像，安装前核验设备拓扑，StartDevice 必查 DRM capset 6 和 VIRTGPU_DRM_CONTEXT_KBASE。正式发行前申请独立 subsystem ID，保留现有 Linux 默认值，避免通用 INF 抢绑。
* 指定非零 hostmem 才能保证在 PCI 父类 realize 前进入 hostmem 分支。BAR1 MSI-X table/PBA，BAR2 modern common/notify/ISR/device，GZVM 下是 32 位 prefetchable（virtio-pci.c:2261），BAR4/5 为一个 64 位 prefetchable host-visible SHM，cap 指向 BAR4 offset 0。BAR0 勿假设有 legacy 寄存器，按 capability 遍历，包括可选 PIO。后端默认 256 MiB 不能替代显式参数。virtio-gpu-kbase.c:1192 把单一 memfd Arena 注册为一个 memslot。
* hw/arm/virt-gzvm.c:56–109、docs/gzvm-limitations.md：ECAM 0x0f000000，常规低窗 [0x10000000,0x3e000000)，EL2 转发有 [0x3ffd0000,0x40000000) 空洞。>=0x7fc00000 不可依赖寄存器 trap。高窗基址 max(16 GiB,align_up(RAM 顶,4 GiB))，长 4 GiB。不要设置 GZVM_MMIO64_BASE=0 或 GZVM_LEGACY_MMIO32=1。Windows 的 ACPI _CRS、桥窗、重平衡和 Stage-2 slot 更新仍须用资源实值核对。错误地址在访问前拒绝，禁止试读高位 MMIO。
* DxgkCbGetDeviceInformation 取 translated resources，解析 Memory/LargeMemory 长度与 64 位地址，通过 PCI bus data 和 SHM cap 对照，不能按资源数组下标猜 BAR。寄存器用 DxgkCbMapMemory 内核非缓存映射及 READ/WRITE_REGISTER，按回调配对释放。MmMapIoSpace 也只接受合法已分配资源，不能修复 EL2 转发。Arena 独立 segment，先验证 CPU 属性、S2 Normal、宿主映射及 BO_SYNC 可见性，禁止 WB/WC/Device 混叠。不能把整 BAR 直接映入进程，也不能把 I/O PFN 当普通 RAM 造 MDL。按分配授权、撤销、清零和压力复读通过后才开放 CPU-visible segment。[微软映射契约](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkcb_map_memory)
* include/hw/virtio/virtio-gpu-pci.h 默认 3 vectors。virtio-gpu-base.c:242 在 3D 下 control 256、cursor 16，读取实际 queue_size。virtio-gpu.c:218/1383 使用 virtio_notify。kbase.c:508–541 的 SUBMIT_3D 通过 sync_file fd handler 单独退休，:1250 禁止统一清 fenceq。现有路径不要求独立 fence IRQ。KMD 设置 config_msix_vector、queue_msix_vector[0,1] 全为 0 并读回，拒绝 NO_VECTOR。ISR 识别共用 message，DPC 排空两个 used ring 和 config pending，重新启用通知后再查，按预算续排。MSI-X 不依赖读 ISR 字节判空。按 node/engine 维护连续完成前缀，乱序 fd、超时、reset 不得伪造成功。DMA 完成和显示翻转完成独立。预计无需改 QEMU 队列，待测单条 MSI-X 枚举与 Windows 资源分配。
* 先用实际出货 QEMU 的 -device virtio-gpu-kbase-pci,help 验证属性。区分 MT6991 丢跨核 MSI 和队列本身不工作。ALS qemu/gzvm/Cmd.kt 的 GPU 分支也须显式带 vectors=1，不能只改网卡。

### 数据通路与成本

virtio-kbase/include/kbase_proto.h 为 wire 参照，和 Mesa src/panfrost/lib/kmod/virtio/kbase_proto.h 做字段/偏移对照。src/vkbase_arena.c、vkbase_ccmd.c、vkbase_submit.c、vkbase_events.c 分管共享区、命令解析、提交、事件。现有 fast_ring 为 8192 B SPSC，禁止多 UMD 直接写。初期由 KMD 串行化每上下文提交，先走标准 SUBMIT_3D，独立测量批大小再启用 fast ring。内存模型采用 producer release / consumer acquire，另做设备屏障与必要缓存维护。

|路径|实际工作|跨层代价|
|---|---|---|
|PanVK → kbase|客机编译 shader、生成合法队列工作，宿主按 BO/队列请求执行|无逐 Vulkan API 重放，仍有命令校验、kick、等待和上下文管理，绑定 Mali UAPI|
|Venus → virglrenderer → Android Vulkan|序列化 Vulkan 命令流，宿主解码并调 Vulkan ICD|可批处理，不能按每 draw 一次 VM exit 计算。共享 blob、external memory、modifier、fence 全打通也可免 CPU 拷贝，当前 KBASE capset 不能直接接 Venus|
|Neptune|传 D3D 对象和调用到专用宿主 renderer|需维护另一种对象、共享和同步协议，无法只替换 DLL|

**关键分界**：QEMU virtio-gpu-kbase.c:766 的直接路径是 BO_FLAG_SCANOUT_DMAHEAP + BLOB_ID_DMA_HEAP + SCANOUT_BIND(17) + SET_SCANOUT_BLOB，宿主持 dma-buf，AGL 通过 native fence 等待并采样。Arena 供 CPU-visible 数据，不能由 BAR 映射推导出零拷贝。禁用热路径 guest RAM 上传、Arena framebuffer 上传及 readback。AGL 仍可能绘制到 Android Surface，不能声称直达物理显示控制器。普通窗口允许 DWM GPU 合成；独立翻转另验。

1920×1080 BGRA8 一帧 8,294,400 B，60 Hz 一次全帧复制读写下限 995,328,000 B/s，三缓冲 24,883,200 B。2560×1440@120 同口径 3,538,944,000 B/s。无同机 Venus 对照数据，不能给倍率。先在 Linux 同固件、频点、分辨率和着色器缓存下对比可用后端，再测 Windows。各预热 60 s、采集 3×300 s，报告 draw/submit、kick/frame、传输字节、host/guest CPU-ms、GPU 时间、P50/P95/P99 与温控。用 BO 身份、dma-buf inode、导入/上传计数和 fence 时间线证明每帧路径。选 kbase 的依据是可复用现有路径，性能领先尚待证实。

## 上游边界

* [virtio-win 主线](https://github.com/virtio-win/kvm-guest-drivers-windows/tree/master/viogpu) 目录含 viogpudo，DOD 只做显示。[PR 943](https://github.com/virtio-win/kvm-guest-drivers-windows/pull/943) 核查时 open。[9ed3aab 源码](https://github.com/max8rr8/kvm-guest-drivers-windows/tree/9ed3aab11fb46e55dc835ff008008623b290a6cf/viogpu/viogpu3d) driver.cpp:83 和 viogpu_adapter.cpp:491 都是 **1.3**。driver 注册 VidPN、分配、OpenAllocation、Escape 等，viogpu_vidpn.cpp 管拓扑，adapter 的 Escape 分派 capset/分辨率等私有请求，viogpu_command.cpp:114/125 通知 DMA_COMPLETED 并通过 device allocation 引用底层 allocation。UMD 经 D3DKMTEscape 进私有 DDI 不等于具备跨进程 NT 共享。未证实该分支完整支持跨进程 keyed mutex/共享 fence。作者展示 VirGL WGL 和 d3d10umd，明确存在系统级抢占 workaround，不采用。
* [UTM d25bb08](https://github.com/utmapp/viogpu-wddm/tree/d25bb08c4a9cfb034f4db9ea9e2982a8be02e86b/viogpu3d) adapter 报 Wddm2=1、DXGKDDI_WDDMv2_2，有 GPU MMU caps、页表和 flip 确认逻辑。viogpu3d.inx 将 UserModeDriverName 指向 neptune_umd，VulkanDriverName 单独指向 virtio_icd.json。可借鉴 DDI、INF 和构建，移植前逐文件核许可证。模拟 VA 页表、宿主资源 ID 与 Mali VA 不能照搬。
* [UTM Mesa 68b837c](https://github.com/utmapp/mesa/tree/68b837cda82b83e4778f60dc40b471b0545ea9c3/src/virtio/neptune/triton) tritonDDI.c 的 OpenAdapter10_2 接受 D3D11_0/11_1，调用 npt_d3d11_create_device_internal。tritonDDI12.c 另有 OpenAdapter12，存在生成 stub，不能推断完整 D3D12。tritonPresent.c、tritonSharedBridge.c 分管提交和共享。[宿主 npt_context.c](https://github.com/utmapp/virglrenderer/blob/HEAD/src/neptune/npt_context.c) 分派 ID3D11Device/Context/Fence。它是 Neptune COM remoting，不能等同于 guest Vulkan 或传统 VirGL GL。宿主实际使用哪套 D3D 实现取决于部署。
* [Mesa 主线镜像](https://github.com/chaotic-cx/mesa-mirror/tree/main/src/virtio) 本次树检未见 Neptune，Gallium frontends 有 WGL，本地同样没有 UTM 的 d3d10umd。D3D12 Gallium 后端方向与实现 Windows D3D12 UMD 相反。不能把 Mesa 的 Windows 可编译性等同于 PanVK 已有 Windows winsys。
* [微软 Win11 要求](https://learn.microsoft.com/en/windows/whats-new/windows-11-requirements) 为 DX12 兼容与 WDDM 2.0，未给出 26300.9457 DWM 必选的最小 DDI 表。D3D feature level、DDI 版本和 OS 合规是三项。不得声称 10.1 足够或 DWM 必走 D3D12。目标 D3D11.1 DDI，记录该版本实际 GetSupportedVersions/CreateDevice、打开共享 primary 和 Present 调用，通过测试包逐级缩减能力、冷启动并记录 WARP 回退边界。UTM 注释有 DWM 翻转确认问题，不能代替本机证明。

## 固定边界与 Windows API 路线

1. KMD 唯一持有 virtqueue、宿主 ctx、分配及队列生命周期。D3DKMTQueryAdapterInfo 返回 adapter LUID、协议 major/minor、feature bits、limits、reset epoch。私有 ABI 头拟定 u32 size、u16 major/minor、u32 op/flags、u64 epoch/cookie，共 32 B，小端，明确对齐，固定宽度，无嵌套用户指针。未知 major/op 拒绝，minor 增量按 size 和 feature 协商。Escape 仅诊断/能力，不成为无调度提交后门。合法提交走 runtime context、allocation list、paging、SubmitCommandVirtual 等版本匹配 DDI。
2. 资源标识分层：进程局部 D3DKMT handle → device open → 全局 WDDM allocation → host BO 引用。描述符含格式、plane、pitch、offset、modifier、usage、size。NT handle 走 OS ACL 与 OpenResource/OpenAllocation，跨 ctx 需宿主导入同 BO 并引用计数，禁止把整数 BO ID 当权能。验证偏移溢出、越权、过期 epoch、重复释放。映射窗口仅限所属 allocation。销毁等待最后 render 与 display release 两种 fence。Linux dma-buf fd 永不传进 Windows。
3. 先验证 Mali VA 能否在要求的 GPUVA 处映射、撤销和重建，特别是多进程不同 VA 指向同一 BO。若当前 BO_ALLOC 仅返回宿主指定地址，先增加协商式 bind/unbind、跨上下文引用和预算查询；无法实现时重新评审 WDDM addressing model。不得伪造 GPU 页表成功。VidMm 管预算、驻留和 eviction，KMD 管 backing、paging fence、设备移除。逐 context 队列有界，禁止不可信 UMD 写宿主 doorbell 或跨 ctx 物理地址。未通过隔离评审只在受控开发机测试。
4. Windows monitored fence 用 OS 分配与 D3DKMT signal/wait，KMD 桥接宿主完成事件，64 位 timeline 按 context/engine 单调。syncobj、sync_file、KCPU 不是同一个对象。CPU 可见性先于 signal。Present 带 acquire 值，AGL 消费完成才可回收；当前 pending fence 只证明 acquire，需增加可协商的 release/present-id 反馈。以真实呈现节奏上报 vsync/flip，不能把 virtqueue ACK 当 vblank。TDR 必须能中止、复位和失效全部旧引用。
5. DWM 走原生 ARM64 D3D11 UMD。以 Triton 的 DDI 表及共享流程做参考，解耦远程 COM，优先验证可复用 D3D11 前端经私有 Vulkan dispatch 到 PanVK，避免系统 DXGI/Vulkan WSI 递归。实现 DXBC 转换、状态缓存、deferred context、共享资源、同步、旋转、颜色空间和 Present 回调。D3D10 检查 10Level9/10.x 所需入口，D3D9 单独验证系统映射或独立 UMD。DXVK 可作应用兼容或内部翻译原型，不能充当系统 UMD。Gallium+Zink 再转 Vulkan 增加状态翻译，保留给 OpenGL。直接共用 NIR/BO 后端仅在 profiling 证明值得后推进。
6. Vulkan ICD 提供 loader 协商、LUID、external_memory_win32/semaphore_win32、Win32 WSI。当前 src/vulkan/wsi/wsi_common_win32.cpp:845 有逐行 memcpy，:865 要 ID3D12CommandQueue。增加 WDDM present bridge，通过受支持的 DXGI 共享分配与 UMD Present 路径导入同一 image，单独证明无隐式 blit，未打通前只发布 headless ICD。窗口合成、独立 flip、resize、丢设备分别计数。
7. D3D12 先验证 VKD3D-Proton 应用级翻译所需扩展、DXIL 和正确性，不能替代系统 OpenAdapter12、PSO、队列和 residency DDI。OpenGL 用 Mesa WGL ICD + Zink，核查 WGL swap 与 Vulkan 共享路径，禁用软件回读作为验收结果。
8. [ARM64EC 进程规则](https://learn.microsoft.com/windows/arm/arm64ec)：原生 ARM64 用 ARM64 DLL，Prism x64 用 ARM64EC 或 x64，不能加载裸 ARM64 DLL。参考 [UTM 打包](https://github.com/utmapp/viogpu-wddm/blob/HEAD/README.md) 为 UMD、ICD 分别构建 ARM64/EC 两套依赖闭包及 ARM64X 入口，统一导出，逐个检查 PE、调用约定和 CRT。WOW64 x86 需要独立 x86 DLL，不属于 ARM64X。INF HKR UserModeDriverName 为按 DDI 定位的 MULTI_SZ，UserModeDriverNameWow 对应 32 位，不能用 Wow 键装 EC。VulkanDriverName 和 VulkanDriverNameWow 指向对应 JSON，library_path 指向匹配 PE，核对 [LoaderDriverInterface](https://github.com/KhronosGroup/Vulkan-Loader/blob/main/docs/LoaderDriverInterface.md) 及 32/64 注册表视图。ExplicitLayers/ImplicitLayers 只用于层。不要依赖环境变量或全局覆盖系统 DLL。每种 ABI 以独立客户端验证 Loader debug、加载模块、LUID、提交计数及帧结果，x86 若缺完整依赖先标未支持。

## Mesa 移植包

以 src/panfrost/lib/kmod/virtio/kbase_virtio.c 为主要断点，不能只改 Vulkan 目录。kbase_virtio.c:60–78 调 DRM syncobj，另查 kbase_kmod.c、kbase_csf.c、kbase_sync.c、src/virtio/vdrm。保持 Linux 实现和 wire 测试。新增 lib/kmod/virtio/os/{kbase_os.h,linux.c,win32.c,mock.c}，接口按设备枚举/查询、ctx、bo_alloc/import/map/unmap/cache、va_bind、submit_batch、wait/signal、present/release、reset 分组。OS handle 是不透明对象，错误统一转换 VkResult，等待用绝对单调时间，禁止把 HANDLE 塞进 int。

|边界|改动及首测|预估人周|
|---|---|---:|
|Meson、工具链|vulkan/meson.build:71,210,232,273,292 拆 dep_libdrm、禁 Windows powerd，交叉构建 host 生成器，先编 util/NIR/compiler|3–6|
|物理设备与 BO|panvk_kbase_device、physical_device、device_memory、kmod。D3DKMT 枚举 LUID 替代 DRM render node，map/unmap 走受控 VidMm 锁定|6–12|
|同步与提交|panvk_kbase_{csf_submit,csf_sync,sync,timeline,semaphore}、csf/*.inc，替换 fd/poll、pthread、时钟，验证并发、超时和 reset|8–16|
|WSI 与跨进程|Win32 surface、NT import/export、呈现桥、ETW 和一致性回归|10–20|

共 27–54 人周为 Mesa 侧初估，不含 KMD、D3D、固件、认证。95% 为目标，以两平台共同参与构建且无 OS 分叉的 PanVK 核心有效行数除以两平台核心并集计，另报 OS glue 行数。保留编译器、描述符、CSF 编码和 shader cache 算法，不能通过删减统计范围达标。

## 构建、包与签名

建议独立 AnyLaySys/virtio-kbase-wddm，放 kmd、umd/d3d、共享 ABI、测试、INF 和打包。virtio-kbase 管宿主及 wire，mesa-virtio 管 winsys、PanVK、Zink，QEMU 仅补协议能力和显示反馈，ALS 只消费已验证 manifest。锁定每仓 SHA、ABI hash、SDK/WDK、工具版本及产物 SHA-256。禁止 CI 用浮动 main 搭配旧包。

[Windows 2025](https://github.com/actions/runner-images/blob/main/images/windows/Windows2025-Readme.md) 与 [Windows 11 ARM](https://github.com/actions/runner-images/blob/main/images/windows/Windows11-Arm64-Readme.md) 清单均列 ARM64/EC 工具，前者见 WDK VS extension，后者另列 WDK 10.1.26100.6584。扩展不能证明完整 kit。windows-latest 可迁移，不能据标签推断版本。固定 windows-2025 x64 交叉构建，windows-11-arm 复验 native 工具与 PE 加载，云 runner 不替代 GZVM。UTM build.bat 在 ARM 主机跳过部分验证，因此在 x64 执行全套检查。

拟交付 pwsh ./ci/build.ps1 -Arch ARM64 -Config Release -TestSign，当前尚无该脚本。步骤：

1. vswhere 定位 VS，VsDevCmd -host_arch=x64 -arch=arm64，记录 cl /Bv、clang-cl --version、MSBuild、Kit 根及 dispmprt.h/d3dkmddi.h、InfVerif、Inf2Cat、SignTool。按 [WDK NuGet](https://learn.microsoft.com/en-us/windows-hardware/drivers/install-the-wdk-using-nuget) 固定匹配 SDK/WDK 包和 lockfile，缺件直接失败。内核 MSVC + WindowsKernelModeDriver10.0，用户态分别探测 MSVC/clang-cl，不能假定 EC 支持所有 Mesa 编译选项。
2. msbuild vkbase.sln /restore /m /p:Configuration=Release /p:Platform=ARM64。Mesa 用 Meson native file 选 x64 Python、Mako、Bison、Flex 和生成器，cross file 选 ARM64 C/C++、llvm-lib、windres 兼容工具，按 fork 实际 option 增加 Windows kbase target，ninja 生成 panvk_icd.dll。Debian 本地跑协议生成、mock、编译器用例、Linux 回归，LLVM 交叉编译无 WDK 部分。完整驱动以 Windows CI 为准。
3. 先签 SYS/DLL，再 InfVerif、Inf2Cat（目标 token 从当前 kit /? 校验）、签 CAT，signtool verify /kp /v 并记录测试信任条件。CI 临时测试证书，仅导出公钥及指纹，长期实验密钥保存在受保护签名环境，不给外部 PR。复现校验比较签名前文件，签名时间戳单独记录。
4. 仅在一次性 overlay 内由管理员核对指纹，导入测试公钥至 LocalMachine Root 和 TrustedPublisher，确认测试签名策略可用，必要时 bcdedit /set testsigning on 后仅重启客机。Secure Boot 或 HVCI 拒绝时停止，不能认为 /debug on 等于已授权。pnputil /add-driver vkbase.inf /install，检查绑定版本和 Code Integrity 日志。卸载按实际 oemNN.inf，清测试信任，最终丢弃 overlay。正式版走微软签名及 HLK，ALS 不修改用户信任链。

## 里程碑与开工顺序

### P1：单适配器、枚举、传输、VidPN

先过 P1a 固件、BAR、IRQ，再做 P1b full KMD 显示。无 D3D UMD 前允许客机诊断模式，禁止以软件 DWM 作为通过。保留宿主串口和 QMP 救援，不同时加 ramfb。首版文件及拟新增函数：

|文件|入口和验证|
|---|---|
|include/vkb_abi.h、tests/abi_layout.cpp|VkbQueryCaps、static_assert，ARM64/x64/x86 同包布局，golden vectors 对照两份 kbase_proto.h|
|kmd/driver.cpp、adapter.cpp|DriverEntry → DxgkInitialize，DxgkDdiAddDevice/StartDevice/StopDevice/RemoveDevice/QueryAdapterInfo，完整错误回滚和 D0/D3|
|kmd/pci.cpp、transport.cpp|VkbParseCaps、VkbMapBars、VkbNegotiate、VkbInitQueues，校验 capability 链、区间和 BAR 编号，协商 VERSION_1、VIRGL、RESOURCE_BLOB、CONTEXT_INIT，先 split ring，禁止裸用户地址|
|kmd/irq.cpp、fence.cpp|DxgkDdiInterruptRoutine、DxgkDdiDpcRoutine、VkbRetirePrefix、DxgkDdiResetFromTimeout，加入超时与乱序 mock|
|kmd/context.cpp、memory.cpp|GET_DISPLAY_INFO、GET_CAPSET_INFO/GET_CAPSET、CTX_CREATE、响应区、NOP/GET_PROPS、ARENA_ALLOC/FREE、BO_ALLOC/FREE，验证 slot 回收；先查 cap 再发私有命令|
|kmd/vidpn.cpp、present.cpp|QueryChildRelations/Status、QueryDeviceDescriptor、IsSupportedVidPn、EnumVidPnCofuncModality、RecommendMonitorModes、CommitVidPn、SetVidPnSourceAddress/Visibility、ControlInterrupt。先单屏 1280×720 BGRA8 linear，协商显示格式和 pitch|
|kmd/vkbase_kmd.vcxproj、package/vkbase.inf、tools/vkbdiag、ci/build.ps1|Display 类，单 message MSI-X，诊断读回 BAR/队列/epoch、事件日志；未实现的调度能力不得上报|
|tests/host/boot-overlay.sh、tests/guest/verify.ps1|生成临时 overlay、日志和 QMP，自动识别资源冲突、Code 10/12/31/43、超时、TDR，输出 JSON|

EDK2 ArmVirtGzvm.fdf:82 引用 ArmVirtQemuFvMain.fdf.inc:185/193，含 VirtioPciDeviceDxe、VirtioGpuDxe。先检查已验收 FD 内实际 GOP 绑定、ACPI 高窗和退出启动服务时的资源交接。QEMU 的 SET_SCANOUT 回落到 simple_process_cmd，不能据此断言 Windows Boot Graphics 可用。若 GOP 失败，先查 OvmfPkg/VirtioGpuDxe 与设备 2D 协商，再评审固件改动。禁止盲开高位寄存器。

拟用参数，基于 scripts/gzvm-win11-26300.sh。首次运行前核对可执行文件支持 kbase 和 agl，编译机与 Android 运行机路径不同，不能拿 -display none 证明零拷贝。下列仅为 P1a 无显示探针，变量须指向已校验文件，P1b 由 ALS 提供 AGL Surface 和同等参数，移除 -display none。

```bash
set -eu
base=/data/local/als/images/tiny-win11-arm64.qcow2
run=$(mktemp -d /data/local/als/tmp/vkb.XXXXXX)
: "${QEMU:?}" "${IMG:?}" "${FD:?}" "${FW_DIR:?}"
"$IMG" create -f qcow2 -F qcow2 -b "$base" "$run/os.qcow2"
"$QEMU" -M virt -accel gzvm -cpu host -smp 8 -m 2560M \
 -bios "$FD" -L "$FW_DIR" -nodefaults -nic none \
 -drive "file=$run/os.qcow2,format=qcow2,if=none,id=dr0,cache=writeback,aio=threads,discard=off" \
 -device virtio-blk-pci,drive=dr0,num-queues=1,disable-legacy=on,disable-modern=off,bootindex=1,vectors=1 \
 -device virtio-keyboard-pci,vectors=1 -device virtio-tablet-pci,vectors=1 \
 -device virtio-gpu-kbase-pci,hostmem=256M,vectors=1,xres=1280,yres=720 \
 -display none -serial "file:$run/serial.log" -qmp "unix:$run/qmp,server=on,wait=off"
```

FD SHA-256 01897df8a67da51fdc7de78e8ea7f6e95337cc216cef1977afba4b106648bd00。先在关闭状态的 overlay 预装测试包或通过独立只读安装盘注入，保留同一 overlay 完成测试签名所需客机重启。QMP query-pci、info mtree、Windows 资源和驱动日志三方比对。检查宿主 swap、空闲空间和旧 VM，达到保护阈值立即停止测试。确认 QEMU 退出后仅删除本次临时目录。禁止操作基准盘、手写 CSF 或刷写固件。

P1a 验收：3 次冷启动均枚举正确，8 vCPU、无 bugcheck，BAR1/2 在低窗，BAR4 256 MiB 单槽，Arena 首尾页隔离与 cache 测试通过。共用向量 0，10 万 NOP、1 万 cursor 更新、config 事件混合，按请求计零丢失/重复/超时。NOP fence 不能替代真实 GPU 完成。P1b 验收：单适配器 VidPN 生效，测试图走原生 blob 路径，100 次 attach/detach、模式重建和 30 分钟驻留无泄漏。若缺写入 scanout 的合法生产者，使用经验证的 Mesa 测试生产者，未具备则标阻塞，不用 CPU 拷帧替代。

### P2：原生 Vulkan 与内存管理

交付 kbase_os、WDDM allocation/VA/residency、PanVK ARM64 headless ICD、真实提交与复位测试。overlay 运行 vulkaninfo、计算校验、离屏三角形和选定 dEQP，确认 Mali ID、真实 GPU 完成、10 万 timeline 操作、两个进程共享同一分配、非法 handle 拒绝、进程退出与 reset 可恢复。无 CPU readback 参与呈现。锁定资源描述符、授权、fence 和 reset 语义。

### P3：硬件桌面与窗口呈现

交付 D3D11 UMD、DXGI 共享桥、Vulkan Win32 WSI、AGL release 和时序反馈。overlay 用 WPR/GPUView、DXGI adapter LUID、dwm.exe 模块及每进程提交追踪交叉验证。3 次登录，窗口移动、透明、resize、锁屏恢复、视频和 Vulkan 并发 60 分钟，无 WARP 回退、黑屏或 TDR。每帧关联 allocation → BO → dma-buf → AGL，CPU 整帧复制和强制 staging 均为零。分别报告合成与 independent flip。锁定 present-id、acquire/release 和颜色空间。

### P4：兼容与发行

交付 ARM64X/EC、x86、WGL/Zink、D3D9/10/12 兼容矩阵、应用级 VKD3D 与真实 D3D12 DDI 分列、ALS 包版本检查。每架构至少一个真实应用和一个特性探针，记录硬件帧时间、软件回退、功耗、8 小时稳定性。每次协议变更回归 Linux PanVK/Zink、旧 Windows 配置、原始单向量启动。未达到兼容门槛不得默认打开。协议只允许协商扩展，不能保证内部实现无需返工。

## 附录：PanVK 文件级扫描

路径相对 mesa-virtio/src/panfrost/vulkan。L 为 Linux/系统头、文件或映射调用，P 为 POSIX/线程/时钟/编译器扩展，D 为 DRM、fd、dma-buf、syncobj，K 为 kbase/kmod/panthor。@首命中行×命中行数。包含注释、间接抽象和条件分支，属于审查候选，不代表 102 个文件全部要改；传递依赖还须由 Windows 编译验证。

|文件|命中|
|---|---|
| 10-panvk-kbase-defaults.conf | K@3×1 |
| bifrost/panvk_vX_meta_desc_copy.c | K@336×1 |
| csf/panvk_cmd_buffer.h | D@62×4 K@1121×1 |
| csf/panvk_event.h | D@22×3 |
| csf/panvk_instr.h | K@133×2 |
| csf/panvk_kbase_compute_queue.inc | L@508×3 P@16×15 D@154×25 K@6×531 |
| csf/panvk_queue.h | D@72×3 K@62×9 |
| csf/panvk_vX_cmd_buffer.c | P@375×2 D@16×9 K@16×23 |
| csf/panvk_vX_cmd_dispatch.c | D@49×2 K@208×3 |
| csf/panvk_vX_cmd_draw.c | P@2637×4 D@21×27 K@21×22 |
| csf/panvk_vX_cmd_event.c | D@146×3 |
| csf/panvk_vX_cmd_precomp.c | K@161×1 |
| csf/panvk_vX_cmd_query.c | P@7×1 D@135×26 |
| csf/panvk_vX_event.c | P@38×1 D@47×14 K@37×21 |
| csf/panvk_vX_exception_handler.c | D@6×2 K@6×4 |
| csf/panvk_vX_gpu_queue.c | P@1412×1 D@9×92 K@9×149 |
| csf/panvk_vX_utrace.c | D@13×2 K@13×2 |
| jm/panvk_cmd_buffer.h | K@46×2 |
| jm/panvk_event.h | D@15×1 |
| jm/panvk_vX_cmd_buffer.c | K@110×7 |
| jm/panvk_vX_cmd_dispatch.c | K@52×2 |
| jm/panvk_vX_cmd_query.c | P@6×1 |
| jm/panvk_vX_event.c | D@24×16 K@28×5 |
| jm/panvk_vX_gpu_queue.c | L@176×1 D@27×37 K@30×24 |
| meson.build | P@229×1 D@232×11 K@71×118 |
| panvk_android.c | L@338×1 D@47×22 |
| panvk_async_bind.c | D@15×20 K@20×33 |
| panvk_bc_emu.h | P@244×1 K@23×8 |
| panvk_bind_queue.c | D@11×5 K@48×2 |
| panvk_buffer.c | K@127×10 |
| panvk_cmd_alloc.h | K@25×1 |
| panvk_cmd_draw.h | D@134×1 K@107×2 |
| panvk_cmd_pool.c | P@105×1 K@105×1 |
| panvk_cmd_query.h | D@17×2 |
| panvk_device.h | D@25×5 K@23×59 |
| panvk_device_memory.c | L@226×1 D@80×14 K@103×61 |
| panvk_device_memory.h | K@17×1 |
| panvk_host_copy.c | L@275×1 D@66×9 K@20×22 |
| panvk_image.c | D@31×45 K@21×31 |
| panvk_instance.c | P@135×1 D@196×5 K@86×35 |
| panvk_instance.h | K@13×7 |
| panvk_kbase_csf_encode.h | K@6×16 |
| panvk_kbase_csf_submit.c | P@30×1 K@10×29 |
| panvk_kbase_csf_submit.h | K@6×10 |
| panvk_kbase_csf_sync.c | P@20×1 K@9×27 |
| panvk_kbase_csf_sync.h | K@6×9 |
| panvk_kbase_device.c | L@19×4 P@18×6 D@169×9 K@8×139 |
| panvk_kbase_device.h | K@6×30 |
| panvk_kbase_dvfs.c | L@15×31 P@14×105 D@52×28 K@6×180 |
| panvk_kbase_dvfs.h | K@6×12 |
| panvk_kbase_power_proto.h | K@5×5 |
| panvk_kbase_powerd.c | L@42×38 P@41×5 D@95×32 K@5×8 |
| panvk_kbase_semaphore.c | K@6×5 |
| panvk_kbase_sync.c | L@21×5 P@16×4 D@551×43 K@14×154 |
| panvk_kbase_sync.h | D@61×2 K@6×20 |
| panvk_kbase_timeline.c | L@14×2 P@9×30 D@1119×2 K@6×199 |
| panvk_kbase_timeline.h | K@6×18 |
| panvk_macros.h | K@24×1 |
| panvk_mempool.c | P@13×2 K@11×20 |
| panvk_mempool.h | K@11×8 |
| panvk_meta.h | D@70×4 |
| panvk_perf_knobs.h | K@36×3 |
| panvk_physical_device.c | L@14×3 D@24×76 K@45×122 |
| panvk_physical_device.h | L@10×1 D@56×3 K@21×17 |
| panvk_priv_bo.c | K@14×38 |
| panvk_priv_bo.h | K@14×2 |
| panvk_utrace.c | K@10×3 |
| panvk_utrace_perfetto.cc | K@91×3 |
| panvk_vX_cmd_draw.c | L@517×1 D@124×1 K@200×3 |
| panvk_vX_cmd_frame_shaders.c | K@838×2 |
| panvk_vX_cmd_meta.c | P@821×2 D@34×4 |
| panvk_vX_descriptor_set.c | L@9×2 K@462×1 |
| panvk_vX_descriptor_set_layout.c | L@9×2 |
| panvk_vX_device.c | L@21×2 D@13×10 K@13×138 |
| panvk_vX_image_view.c | D@224×1 |
| panvk_vX_kbase_csf_encode.c | K@17×30 |
| panvk_vX_physical_device.c | L@12×1 P@721×1 D@99×16 K@28×36 |
| panvk_vX_query_pool.c | P@8×1 D@107×2 K@58×1 |
| panvk_vX_shader.c | P@6250×4 K@560×3 |
| panvk_wsi.c | L@16×2 P@13×7 D@38×59 K@21×79 |
| tests/panvk_kbase_alias_probe.inc | L@307×15 P@355×1 D@55×39 K@17×33 |
| tests/panvk_kbase_binary_wait_test.c | L@53×1 P@52×2 K@217×2 |
| tests/panvk_kbase_cmd_draw_test.c | D@6×8 K@6×44 |
| tests/panvk_kbase_compute_queue_test.c | P@22×1 D@6×6 K@6×197 |
| tests/panvk_kbase_csf_encode_test.c | K@6×11 |
| tests/panvk_kbase_csf_submit_test.c | P@12×1 K@6×31 |
| tests/panvk_kbase_csf_sync_test.c | P@11×1 K@6×21 |
| tests/panvk_kbase_device_probe.inc | L@414×1 D@54×72 K@108×71 |
| tests/panvk_kbase_device_test.c | L@15×1 P@14×2 D@29×13 K@6×95 |
| tests/panvk_kbase_enum_probe.c | L@12×56 P@11×7 D@7×112 K@6×113 |
| tests/panvk_kbase_event_test.c | P@18×1 D@6×9 K@6×29 |
| tests/panvk_kbase_icd_guard.c | L@14×8 P@12×1 K@8×2 |
| tests/panvk_kbase_icd_guard.h | K@6×2 |
| tests/panvk_kbase_icd_test.c | L@14×22 P@13×5 D@7×36 K@6×61 |
| tests/panvk_kbase_instance_test.c | D@24×14 K@23×21 |
| tests/panvk_kbase_physical_device_test.c | L@17×2 D@12×18 K@7×61 |
| tests/panvk_kbase_queue_init_test.c | P@18×3 D@6×19 K@6×145 |
| tests/panvk_kbase_runtime_test.c | L@261×2 P@17×8 D@245×1 K@7×42 |
| tests/panvk_kbase_sync_test.c | L@8×13 P@18×1 D@167×44 K@6×29 |
| tests/panvk_kbase_timeline_gated_test.c | L@54×1 K@8×2 |
| tests/panvk_kbase_timeline_live_test.c | L@366×1 P@27×2 K@62×1 |
| tests/panvk_kbase_timeline_test_stubs.c | K@8×15 |
