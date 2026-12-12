# UKE Wi-Fi 的 S4 修复与验收

## 2026-12-12 实机结论

Xiaomi Pad 7 在 Windows ARM64 上使用 **uke-wpss 2.0.37.7**（`3f255c1`）和 **Adreno732 2.18.4.6**（Adreno740-KMD 的 `d9c1803`）。两包应配套部署。测试保留了原有图形用户态文件，未修改 UEFI、ACPI、存储驱动或分区。以下是本轮样机实测，未覆盖其他固件版本和长时间循环。

| 场景 | 固件启动序号 | 当前代扫描 AP 数 | 网关 | GPU_INIT_REGS 等待 | 蓝牙命令写入 / 事件完成累计 |
|---|---|---:|---|---:|---|
| S0 低功耗 | 1 → 1 | 17 | 3/3 | 未重新启动 | 45 / 46 |
| 已连接进入 S4 | 1 → 2 | 16 | 3/3 | 61.067 ms | 71 / 72 |
| 无关联进入 S4 | 2 → 3 | 19 | 3/3 | 75.150 ms | 105 / 109 |
| 扫描中进入 S4 | 3 → 4 | 25 | 3/3 | 64.192 ms | 131 / 135 |

三次连续 S4 的 Kernel-Power 42 和 107 均为状态 5。Power-Troubleshooter 分别报告写入 204190、325590、336770 页并读回休眠文件。系统 BootId 始终为 220，驱动实例和事件序号连续，未新增启动事件。第二轮 WMI 的 LastBootUpTime 变动约 87.5 秒，与 Kernel-General 1 记录的系统校时相符。仅看墙钟时间会误判。

每轮只执行一次正常停机、一次固件启动和一次就绪发布。STOP_ACK 有效，PAS、QMI、WMI 成功，无 WDOG 重启、框架恢复、意外移除、Wi-Fi 5002 或 1010。末轮扫描任务 0x43 在休眠前被接收，Suspend 后只完成一次取消。联网和扫描中两轮自动重新关联。无关联一轮在进入休眠前主动断开，待新 D0 就绪后用原配置显式连接。最终 IPv4 地址有效，Wi-Fi、Adreno、仲裁、蓝牙控制器和 BthMini 均为 CM_PROB_NONE。蓝牙核对了控制器命令与事件，未做外设音频或 ACL 吞吐测试。

### 唤醒后网络列表短暂为空

以驱动记录的单调时钟计算，起点是设备进入 D0。屏幕点亮和桌面出现的时间另计。`Pil → Qmi` 是 `Enter → Ready` 的一部分。最后一列取当前 D0 内第一次成功的扫描完成事件。

| 同一组 S4 的 ETW 记录 | Enter → Ready | Pil → Qmi | Ready → 扫描成功 |
|---|---:|---:|---:|
| 已连接 | 8.86 秒 | 7.31 秒 | 4.09 秒 |
| 无关联 | 9.19 秒 | 7.63 秒 | 11.67 秒 |
| 扫描中 | 9.30 秒 | 7.74 秒 | 4.04 秒 |

退出 D0 时驱动清空 BSS 缓存。恢复时，启动任务和扫描任务在同一队列串行执行。`UkeQmiRunMissionBringup` 在固件尚未报告就绪时执行射频校准。现有事件只覆盖整个 QMI 阶段，不能单独测出校准耗时。`UkeWifiHandleTaskScan` 调用 `UkeWmiRunScan` 扫描默认的 38 个信道，返回后才向 Windows 上报网络。无关联轮次中 WiFiCx 取消了第一条扫描任务，第二条完成后才有结果。

另两轮带 G309 的 S4 保留了蓝牙配对，唤醒后 GATT 读取成功，鼠标输入节点在线，Wi-Fi 自动关联，末次采样的 WifiFreshBss 分别为 25、19，网关各通过 3/3。末轮一次采样出现 `WifiLastScanErr=28`（扫描取消），随后新扫描成功。测试脚本也调用了 WlanScan，现有记录无法确认这次取消的触发方。

如需缩短空窗，先在不主动调用 WlanScan 的条件下复测。在 `uke_wpss_qmi.c` 的 `UkeQmiRunMissionBringup` 分别记录固件初始化、校准和就绪时刻，在 `uke_wpss_wificx.cpp` 的 `UkeWifiHandleTaskScan` 记录请求信道及首次新鲜 BSS 上报。优先验证按请求信道扫描的收益，保留全频扫描回退和 DFS 被动扫描约束。验收应覆盖原 AP 换信道、离开覆盖区、扫描被取消以及重复 S4，避免将旧缓存当作本轮扫描结果。

### 故障链和改动

1. 原版在退出 D0 时允许扫描、断开和重建争用固件。中间版本的 SetupAPI 和 WLAN 日志还捕获到 WlanSvc 请求设备重启。现在由每设备的生命周期管理启动资格、回滚和移除。WiFiCx 在队列关闭前处理旧关联，取消按消息、事务和端口匹配。新会话重新协商 GLINK，QRTR 和 QMI 验证端点与事务，旧消息不能发布新一代就绪。
2. 后续黑屏或离线并非都停在 WLFW 注册。2.0.37.4 在 PAS_AUTH_AND_RESET 收到 3/1，2.0.37.5 同期的旧 Adreno 在 PAS_INIT_IMAGE 收到 2/1，2.0.37.6 则是 WPSS 收到 2/1。按[高通等待队列协议](https://lkml.rescloud.iu.edu/hypermail/linux/kernel/2208.3/08543.html)，这些返回值代表等待队列交接。旧路径把待处理的操作当成已结束，存在提前释放元数据的缺陷。四份 0x124 转储的共同现场为内核后台清零页时的同步外部异常。转储没有提供这些物理页的完整分配历史，无法证明所有蓝屏均由这条路径引起。
3. 两个驱动通过[命名同步事件](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-iocreatesynchronizationevent) `\KernelObjects\UkePasImage` 互斥访问共享服务。仅保护 PAS 加载与停机仍有遗漏，最终版还覆盖 GPU_INIT_REGS 和 CP_SMMU_APERTURE。等待有界，WPSS 在等待 SMP2P 和 QMI 前已释放事件。待处理的安全调用不能直接重发或释放其元数据。只有确认匹配的唤醒才可继续。无有效唤醒时保留故障状态并隔离有关页至重启。最终三轮均无 WAITQ_SLEEP，异常分支另由主机测试覆盖。
4. Wi-Fi 固件输入在 PrepareHardware 读取，ReleaseHardware 释放。常规恢复不在启动锁内读盘。当前代错误、PAS 结果、门锁等待与 WDI 生命周期可分别从诊断项和 ETW 追溯。Wi-Fi 主机测试通过 2385 项断言，Adreno 的 13 个主机测试程序通过。设备端验证两套 SYS 和 CAT 签名有效。

### 休眠后自行开机

上述自动 S4 轮次验证了驱动恢复。设备能否保持关机需要单独验收。[PwrTest 的睡眠测试](https://learn.microsoft.com/en-us/windows-hardware/drivers/devtest/pwrtest-sleep-scenario)在平台不支持休眠唤醒定时器时，会在写完休眠文件后立即重启。此时即使系统 BootId 不变、休眠文件成功读回，也无法证明设备保持过关机状态。

本机在测试中断并重启后发现 `HKLM\SYSTEM\CurrentControlSet\Control\Session Manager` 下的 `PowerPolicySimulate` 为 DWORD `0x1000`。本版 ARM64 内核在每次电源转换时读取该值。置位时，`PopSaveHiberContext` 写完休眠镜像后调用 `HalReturnToFirmware(3)` 重启。启用[快速启动](https://learn.microsoft.com/en-us/windows/win32/power/system-power-states)的菜单关机也使用休眠文件。

实机两次菜单休眠都在无人按键时恢复。备份并清除该位后，保留快速启动和唤醒策略，菜单休眠保持关机，手动开机后恢复原会话。BootId 保持 227，Kernel-Boot 27 的 BootType 为 2，休眠写入 324578 页，Wi-Fi 自动连接且网关响应 3/3。此次仅确认 S4 不再自动开机。首次按键后画面是否短暂消失未确认，菜单关机、完整关机及登录稳定性仍需单独验证。

### 快速启动与传感器退出

手动复测普通 S4 可一次回到桌面。菜单关机后手动开机则在未输入密码时也会黑屏重启。复现轮次中记录到 Kernel-Power 42 的目标状态 6、实际状态 5，Kernel-Boot 27 的 BootType 为 1，之后是异常重启。只看到下一次冷启动的 BootType 0 不能算作通过。

| ADSP / SSC | 与同轮首个 I²C D0Exit 的时间差 | 恢复跟踪 |
| --- | --- | --- |
| 1.0.0.21 / 1.0.0.26 | ADSP 晚约 60 秒，FastRPC 监听直到宿主超时才取消 | D0Entry 后约 5.39 秒跟踪中断 |
| 1.0.0.22 / 1.0.0.27 | 监听在 2 毫秒内取消，ADSP 晚约 31 毫秒退出 | 两条路由和页表通过校验，FastRPC 重新附加成功，约 5.21 秒时跟踪中断 |
| 1.0.0.23 / 1.0.0.27 | ADSP 晚约 19 毫秒退出，释放返回双零 | 映射及附加成功，约 5.08 秒时跟踪中断 |
| 同版本，先注销再关机 | ADSP 正常退出，释放返回双零 | 约 5.26 秒时跟踪中断，无 Explorer 或触控笔助手启动 |

四轮均未产生新的转储。时间差按同一 ETW 会话的事件计算，末次落盘时间不等于故障时刻。第二轮已消除退出阻塞，仍复现硬重启。传输层完成会话释放时，DSP 单独返回了 `0x8000040e`。ADSP 1.0.0.23 将释放请求改为携带与附加请求一致的客户端编号，仅在 DSP 也确认成功后回收对应的未完成缓冲区。

对照包 2.0.37.8 仅在恢复工作线程中延后 WPSS 启动。记录到工作线程进入等待，直到 D0Entry 后约 5.10 秒跟踪中断时，仍未离开等待，也未调用 WPSS PAS。此轮依旧黑屏重启，故障可以在 Wi-Fi 固件启动前发生。该等待只用于本次对照。

2.0.37.9 保留原有启动时序，在 `WifiTransition` 中追加 `UkeLogQmiProgress`，以现有实例、D0、轮次和时间戳关联。Detail 为已到达的 WLFW 消息编号，Value 为最近请求的事务号。依次核对能力响应、设备信息映射完成和固件就绪，最后用原有 `UkeLogQmi` 核对最终状态。固件就绪可来自 READY、校准结束或初始化结束，不能把进入等待当成已收到对应指示。

### 快速启动恢复时的音频 DMA

Adreno 2.18.4.7 使用保留的 ASID 3 做抢占自检，避免与仍持有 ASID 17 的进程混用。实机恢复时自检通过，四队列可用，仍复现锁屏硬重启，最后一条 ETW 在 ADSP D0Entry 后约 5.43 秒。该轮没有新的转储。

音频 1.0.0.67 只在工作线程首次连接仲裁器时配置上下文页表。D3 关闭了播放和录音图，却保留了 SMMU、时钟和管脚就绪标志。仲裁器会恢复两条流路由，音频驱动仍须重建自己持有的页表寄存器。1.0.0.68 在 D3 停止补交静音数据、关闭图，并撤销这些就绪标志。首次音频请求在工作线程内校验两条路由和页表，完成 TLB 同步后再准备时钟、管脚和音频图。

| 同一内核会话内的顺序 | BootType | 首次播放请求距 ADSP D0Entry | 累计页表重建次数 | 播放结果 |
| --- | --- | --- | --- | --- |
| 第一次菜单关机再开机 | 1 | 0.785 秒 | 1 | 完成计数从 432 增到 866，锁屏等待后可登录 |
| 第二次菜单关机再开机 | 1 | 0.846 秒 | 2 | 完成计数增到 1298，可直接登录 |
| 普通休眠后开机 | 2 | 14.126 秒 | 3 | 用户调节音量时听到提示音 |

三轮均保持快速启动和 3D 开启。每轮均实际重建了音频页表，状态为零，播放提交失败计数为零，网关三次应答，无异常重启。快速启动在登录前就请求播放，普通休眠本轮直到用户操作才首次播放。旧版本硬重启没有转储，无法据此确定最后一条故障指令。

另有一次冷启动在桌面使用期间触屏和磁吸键盘同时停止响应。GPIO 54、116 的中断状态均为 1，触屏和键盘中断计数分别停在 55、2137，触屏在轮询期间有效帧数保持 47。键盘认证已完成，不能用自动释放报告或 SPI 传输量替代真实输入计数。上述三轮验收中触屏与键盘中断均持续增长，触屏未进入轮询。

### 复测方法

1. 测试前记录该值是否存在、类型及原值。运行电源测试工具后、异常重启后和交付前均复查。若发现测试位，暂停测试，确认工具已退出并备份当前值。仅撤销确认由测试引入的位，保留其他位并读回核验。不要整键删除或禁用系统休眠。
2. 本地保留跨休眠日志并开启 WPSS ETW，记录 BootId、设备实例、WifiAttempt、WifiD0Number、蓝牙计数和网关。分别在已连接、无关联和扫描中通过开始菜单或 `shutdown.exe /h` 发起 S4，不设置自动唤醒。扫描场景在 WlanScan 后立即休眠，用 ETW 确认 Suspend 时任务仍在途。
3. 用独立时钟从黑屏起观察至少 90 秒，确认未自行出现启动画面，再按电源键。检查 42、107 的状态、休眠文件读写、BootId 和设备代数。重新扫描并检查 WifiFreshScan、WifiFreshBss、网关和图形日志。遇到自动开机、异常重启、额外设备启动、无响应或未确认停机立即停止，保留首次故障日志。
4. 分别验证开始菜单关机和完整关机（保存工作后运行 `shutdown.exe /s /t 0`），重复黑屏观察和手动开机。核对 Kernel-Boot 27 的引导类型，并确认可登录且未发生二次重启。

另有一次 ADSP SSC Sensor Hub 用户态驱动异常，最终设备状态正常。抽取的磁盘事件 51 均为受保护地址范围内的 WRITE(10) 被拒绝，未改变写保护。

---

## 原始审查和重构计划（修复前）

2026-12-12，Windows ARM64，Xiaomi Pad 7。审查基线为 `a0fc9b5`（2.0.36.5），对照 `0f48ebd`（.6）、`88f4bc8`（.7）、`8676939` 和 `573b7d0`（.8）。下文的函数名以 .8 为准。候选版本用于解释已发生的行为，未通过 S4 验收。

## 结论与证据边界

优先修复进入低功耗、设备移除和重新启动之间的交接。现有代码允许多个入口发起固件启动，不能统一撤销在途请求，也不能证明接收的就绪消息属于当前启动。一次启动失败后，后续扫描还会间接触发停机和再启动。上层看到的“零 AP”可能发生在真正向固件发出扫描之前。

已证实两次 S4 在进入低功耗期间就出现 NDIS 错误，恢复时 Wi-Fi 实例又被意外移除。两次的最终失败层不同。仅增加 QMI 等待、重发注册或延后断开通知都无法覆盖这条路径。**还不能确定谁触发了移除**。缺少带时间和实例标识的 WDI 完成记录、WDOG IRQ 增量、框架重启请求和总线枚举记录。不能从时间相关性推导出 NDIS、固件或 ACPI 中的某一方引发了全部故障。

### 实机时间线

时间为设备本地时间。系统事件用事件时间，诊断值用采样时间。注册表值跨启动保留，单次读取不构成原子快照。

| 版本与时间 | 证据 | 能够判断的范围 |
| --- | --- | --- |
| .6 04:32:08 至 04:32:20 | 休眠前 17 个 BSS，网关可达。事件 42 在 04:32:09.923，`uke_wpss` 5002 在 04:32:20.501 | 两者间隔 10.578 秒，早于恢复后 WLFW 超时 |
| .6 04:33:16.861 至 04:33:26.401 | Kernel-PnP Device Management 1010，报告总线缺少 Wi-Fi，移除计数 30。Driver Watchdog 901 记录同设备事件队列耗时 9539 ms。04:33:26.164 采样得到 BootOk=1、LinkLossPublished=2、DiagStep=0x115、接口查询 1168 | 当采到首次重建和断开标记时，PnP 已开始移除，且驱动已走到 D0 退出路径。采样不足以证明断开通知导致重新枚举 |
| .6 04:33:29.369 至 04:33:32.503 | CmdCount=0、消息 0xFFFE，随后 QMI 步骤 11、消息 0x0020、事务 1、错误 13。Regdb/Bdf=0，Mission 未激活 | 新适配器内部启动在 WLFW_IND_REGISTER 等不到有效响应。FW_INIT/READY 标志不能替代事务响应。后续停机 PIL=22、StopAck=0，蓝牙曾报 Code 51 |
| .7 04:48:00.482 至 04:48:11.350 | 事件 42 后 10.868 秒再次出现 5002 | 提前清理 GLINK 本端游标未消除休眠入口异常 |
| .7 04:49:07.614 至 04:49:23.842 | 再次发生 1010，移除计数 34，设备事件队列耗时 9590 ms。04:49:17.172 出现 0xFFFE，随后 PIL=18，旧 TX tail=5792、RX head=3360、RestartWaitPolls=3 | 这次在 PIL 就绪等待超时，未到 QMI。3 是被过滤的采样数，不能换算成等待时长。事务 22 等旧值不能用于解释这次启动 |
| .7 04:50:16 | 17 次唤醒采样都没有可用 BSS，网关验证失败，测试脚本触发恢复性重启 | 此后联网不计入恢复成功。蓝牙和仲裁设备当时没有问题码，Wi-Fi 可独立失败 |
| .8 05:02:49 后 | 新系统启动，05:03:40 只读检查显示 WLAN 版本 .8、Up，Wi-Fi、蓝牙和仲裁均无问题码，SSH 可用。BootOk=1 同时仍能读到 F2bSdPilErr=22 | 仅确认重启后能启动。未取得 .8 的独立 S4 验收记录 |

系统 5002 的二进制错误码为 `0xC000138A`，对应本地 SDK `netevent.h` 的 `EVENT_NDIS_HARDWARE_FAILURE`。两次 S4 附加数据均为 (1,8)。这不等于已确认物理损坏，也与 WMI 协议中数值为 `0x5002` 的 VDEV_STOPPED 不是同一事件。未解码的附加数据不映射为特定 WDI 请求。Kernel-PnP 的 Driver Watchdog 记录设备队列耗时，不能作为 WPSS 固件看门狗中断证据。

### 更新驱动和重启卡住

04:28:35、04:43:25、04:54:20，Kernel-PnP 1000 都记录 `UKEBT\WCN6750_BTHX` 否决对 Wi-Fi 的查询移除，随后 1065 要求重启。最近一次系统 225 指向 bthserv。安装返回 3010 只能证明需要重启，不能据此把当时运行的旧驱动算成新版本。04:54:28 的设备事件队列 900 在所查日志中没有匹配的 901，随后有三次 5002，附加数据依次为 (1,8)、(1,7)、(2,7)。

04:29 的 0x124 转储早于后两轮。04:46 和 05:02 的事件 41 均为 BugcheckCode=0，无对应新转储。移除遭否决有明确记录，重启卡住的等待对象仍未知。进一步部署应保持蓝牙可用，避免反复在线卸载或强制移除设备。安装验证与 S4 验证分开，不在回收网络接口时用同步网络查询阻塞重启流程。

## 驱动审查

按模块和调用路径审查 `drivers/uke-wpss/src` 的 28 个文件，覆盖硬件与 SMC、WiFiCx、PIL、电源、传输、数据面、IOCTL、清理及主机测试。对照 INF、构建检查、蓝牙、SoC 仲裁和 ACPI 的依赖关系。以下区分代码可确认的缺口和需要设备跟踪才能确认的竞态。

### 1. 低功耗入口与请求所有权

- `uke_wpss_wificx.cpp` 的 `UkeWifiEvtSendCommand` 把待完成的请求交给 `UkeWifiEvtCmdWorkItem`。内部启动、CSA 和断开也能入队。.6/.7 的 SelfManagedIoSuspend 先让工作项停止取件，待处理请求到 D0Exit 才排空。两者之间存在队列仍有请求却无人完成的窗口。[KMDF 的 SelfManagedIoSuspend 回调](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdfdevice/nc-wdfdevice-evt_wdf_device_self_managed_io_suspend)还会用于移除等路径，不能据此认定下一步必然是 S4 恢复。
- .8 只提前唤醒 SAE，仍允许新的普通业务入队。`UkeWifiRunSaeConnect` 会清除取消位。`WDI_ABORT_TASK` 直接置位并返回成功，缺少针对目标任务的取消和完成跟踪。`uke_wpss_wmi.c` 中 `UkeWmiRunScan` 的退出条件没有贯穿 `UkeWmiWaitForFlag` 等所有等待。命令仍可能跨越 2 秒排空期限。
- `uke_wpss.c` 的 `UkeWpssEvtD0PreInterruptsDisabled` 忽略 TargetState，关运行时门、全局刷新 DPC、等待 WDOG 工作项，再调用无返回值的 `UkeWifiOnD0Exit`。后者依次给命令、轮询线程和停机 2、3、12 秒。排空失败提前返回，待处理命令和链路清理可能跳过。排空成功时，真正的关机结果只写诊断，没有进入 SuspendDrainStatus。外层始终返回成功。不能把这三段预算简单相加当成实际耗时或 5002 的来源。

### 2. 启动、重新枚举与错误传播

- 恢复时 `UkeWifiOnD0EntryPostInterruptsEnabled` 同步重建固件。新适配器由 `UkeWifiEvtCreateAdapter` 在 NetAdapterStart 后排入内部启动 0xFFFE。Open、CreatePort、Scan、Connect 也可经 `UkeWifiEnsureStackBooted` 请求启动。已有设备锁能串行化部分调用，不能跨设备实例证明上一轮硬件所有权已归还。
- `UkeWpssWifiBootStack` 在 ShutdownIncomplete 时先重试关机。启动中途失败可将清理留给下次命令。BootOk 早于轮询线程和 `UkeWpssWifiPublishReady`，`UkeWpssStackReadyLocked` 只覆盖部分就绪条件。硬件初始化完成、接受业务和无线已关联应分别表示。
- `UkeWifiHandleTaskCreatePort` 忽略启动结果并设置端口状态，Connect 也丢弃该返回值。Scan 在启动失败时可直接走 0xE002，未进入真正的 WMI 扫描。Close 调用无状态返回的停机包装。由此不能把空扫描当作射频问题，也不能把 Close 完成当作 PAS 已停止。
- `UkeWpssWdogWorkItem` 可调用 [WdfDeviceSetFailed](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdfdevice/nf-wdfdevice-wdfdevicesetfailed) 请求重启。WifiWdogRestart 在休眠前已为 1，不能证明本次走过该路径。目前没有独立的 SurpriseRemoval 回调来立即废止失效实例的工作。需按 [KMDF 意外移除回调语义](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdfdevice/nc-wdfdevice-evt_wdf_device_surprise_removal)处理它与电源回调的竞态。

### 3. 固件、共享内存与消息身份

- `uke_wpss_pil.c` 的 `UkePilBoot` 在 PAS AUTH_AND_RESET 成功后即标记 FirmwareRunning。等待 READY 超时仍需停机。WifiBootWasReal=0 不能证明没有执行 PAS。.7 在 PAS 前清理 APSS 拥有的两个游标，过滤旧 STOP_ACK、SHUTDOWN_ACK 和非零远端 TX tail。若旧 tail 本来就是零，这些条件仍不能证明 READY 属于本轮。后续 `UkeGlinkInit` 再次初始化本端游标，需要消除重复写入。
- .8 的 `UkeSmp2pAckRestart` 针对已协商的 SSR 标志切换回应。协议对照 [Linux Qualcomm SMP2P 实现](https://codebrowser.dev/linux/linux/drivers/soc/qcom/smp2p.c.html)，没有移植代码。SSR 确认不能代替 STOP_ACK 或新会话 READY。内核版 `uke_wpss_power.c` 的 `UkePowerProxyArcOff` 只清软件状态，提前交接回调不等于共享电源被切断。
- `uke_wpss_glink.c` 的 `UkeGlinkOpenIpcrtr` 依赖通道和 intent 状态，缺少本轮版本协商完成的独立证明。检查 `UkeGlinkPollRx` 的应答发送失败和半帧消费。`uke_wpss_qrtr.c` 的 `UkeQrtrOnGlinkRx` 仅凭服务和实例就处理 DEL_SERVER，旧端口可撤销新端口。
- `uke_wpss_qmi.c` 的 `UkeQmiOnQrtrData` 丢弃 QRTR 头。响应仅用消息及事务号匹配，重新初始化又从事务 1 开始。指示没有校验来源。多个等待循环忽略 `UkeQrtrPoll` 结果，传输错误可被最后的超时覆盖。服务消失时 `UkeQmiShutdownMission` 直接清 Mission 并返回成功。`UkeWpssWifiShutdownStackEx` 也遗漏 QmiOffError。未确认 OFF、未启动过 Mission、PAS 已停是三种不同事实。

### 4. 移除、数据面和依赖设备

- `UkeWifiStopPollThread` 的超时路径与 `UkeWifiOnReleaseHardware` 依赖 PollLeaked 标记和保留分配。WDM 对象引用不能证明 WDF 上下文和锁仍可用。需消除在退出后仍可能访问 WDF 的执行路径。审计 `UkeWifiEvtRxQueueCancel` 的环索引、适配器清理与链路/MAC 更新之间的引用、清零旧密钥及 BSS 缓存的代际隔离。
- `UkeWpssExecuteF2bShutdownPostLocked` 在 PAS 未确认停止时保留 DMA 页，这项保护必须保留。`UkeWpssExecuteF2bSmmuInitLocked` 在编程前已取得仲裁授权，失败时不能只看 Initialized 判断是否要归还。SMMU 失效同步、仲裁释放和断开结果要可追踪。会重建 SMMU、WMI 或释放主机块的调试 IOCTL 必须走同一硬件所有权检查。
- `UkePeripherals.asl` 中 WCN0 的 _STA 固定为 0x0F，BTH0 的 _DEP 包含 GIO0 和 WCN0。蓝牙 Code 51 与依赖等待相符。安装时的 BTHX 否决是另一条路径。`uke_bt.c` 的 D0 退出会等待初始化工作项、清理 HCI 队列并复位无线电。联合检查其与 `uke_soc_arb.c` 的 D0 恢复顺序，保留共享电源保护。现有证据不足以修改 ACPI 或拆掉依赖。

## 分阶段修复与停止条件

从主线 .5 建立独立分支，先移植可复现实验和必要诊断。分开评审 .6 的断开通知、.7 的游标写入和 .8 的 SSR 确认，不将三者整包叠加。每阶段以独立提交和故障注入验收，合并候选包前完成以下各项。

### 第一阶段　让每条记录能定位到一次尝试

在 `uke_wpss_internal.h` 的设备上下文保存实例标识、D0 序号、固件启动序号、单调时间、请求标识及首个失败。用有界非分页环记录状态变化，向现有跟踪通道输出。实例标识须在同一次系统启动内跨重新枚举可区分。中断路径仅记录计数，禁止等待和写注册表。清除或按序号隔离每次启动的 QMI、WDOG、停机、扫描和通知字段，分别记录 PAS 已调用、已返回、握手完成和业务可用。禁止写凭据、地址和报文内容。

关联以下时间点与 Windows 电源、Kernel-PnP、NDIS 和 WLAN 跟踪。

1. 每条 WDI 请求的入队、取出、响应、任务结束、取消及队列深度。记录最后一个未完成请求、等待对象和剩余预算。
2. 自管理 I/O、电源目标、D0 前后、SurpriseRemoval、ReleaseHardware、适配器创建和删除。单独记录 WDOG 基线、IRQ 增量和调用 WdfDeviceSetFailed 的原因。
3. 每次物理启动前后的 SMP2P 版本、有效条目、标志、STOP/READY/HANDOVER 变化、四个 GLINK 游标、协商状态、服务端点和事务。停机按阶段记录 QMI OFF、STOP_ACK、PAS、DMA 和仲裁结果。

若 5002 前仍有未完成请求，优先定位队列或等待对象。若全部请求已完成，检查 NetAdapterCx 队列取消、框架重启和总线事件。只有记录到同一代的看门狗增量与重启调用，才能将该路径认定为重新枚举来源。

### 第二阶段　统一生命周期与请求完成

将状态转换放入可主机测试的 C 模块，由 `uke_wpss.c` 在 WDF 设备上下文中控制硬件，`uke_wpss_wificx.cpp` 只提交意图和处理框架完成。业务就绪由生命周期派生。保留适配器连接状态的独立锁，去掉重复且可矛盾的启动标志。

| 状态 | 允许的操作 | 退出条件 |
| --- | --- | --- |
| Off | 硬件资源有效、已进 D0、仲裁可用时，由生命周期控制器接受一次启动请求 | 创建新启动序号，转 Starting |
| Starting | 只有一个执行者。重复 Open 或恢复请求复用本次结果。扫描和连接不得直接启动 | 当前代的 PIL、传输、WMI、DP、轮询和发布均完成才转 Online。失败或取消立即转 Quiescing |
| Online | 当前代业务可入队。旧适配器通知只在仍是同一适配器、同一端口且无新关联时发一次 | 离开 D0、Close、移除或 WDOG 原子关闭业务入口，转 Quiescing |
| Quiescing | 允许必要的框架控制和取消，拒绝新业务。一个执行者负责排空与停机，其余调用者复用结果 | 安全释放后转 Off 或 Removed。无法确认线程退出或 DMA 停止时转 StopPending |
| StopPending | 不发布就绪，不重复 PAS 启动。只允许受控完成未完成的清理 | 已确认停机才回 Off。最终移除需完成执行流撤销和资源隔离 |
| Removed | 对旧实例永久拒绝启动、回调发布和硬件访问 | 新实例独立 Prepare，须确认旧硬件授权终止，不能依赖新上下文初值 |

- 在 CmdListLock 下改变准入条件并摘取待取消队列，锁外完成请求。内部命令也携带代号。未响应的请求完成一次，已接受的异步任务发一次终态指示。取消与自然完成竞争时只有一方取得完成权。保留必要的电源、Close 和 Abort 通道，区分可撤销的查询移除与不可逆的意外移除。
- 向 SAE、扫描、WMI、QMI、GLINK 和轮询等待传递取消事件与绝对截止时间。退出时先唤醒再等待，计算整个转换的剩余时间。不要在持有队列锁或硬件锁时等待依赖该锁的线程、回调或文件 I/O。取消时不得再启动新一轮 CE 访问。
- 在 D0EntryPostInterruptsEnabled 和适配器创建路径汇合启动条件，避免两处各自执行完整重建。首启和恢复分别核对 WiFiCx 允许的回调顺序。耗时工作在可取消的 PASSIVE_LEVEL 执行，不能先向框架报告操作成功。提交时核对当前代、D0、移除状态和 WDOG，过期结果只能清理。
- 正常退出按目标状态选择恢复或最终清理。意外移除立即禁止后续设备访问并撤销在途工作，不能假定仍可执行正常 MMIO 停机。由有界可取消的执行流保证在释放 WDF 上下文前完成退出，禁止依赖遗留线程持有的 WDM 引用。新适配器从断开开始，清空旧密钥、RX 和扫描缓存，不向其重放旧断开通知。

### 第三阶段　传输隔离和安全回滚

1. `UkePilBoot` 记录复位前状态，只有旧实例已安全停止才能初始化本端游标，仅初始化一次。保留对端写权限。按协商能力处理 SSR，使用可验证的重启变化和新 GLINK 握手共同排除残留状态。覆盖从未分配描述符、游标原为零、未观察到短暂低电平和不支持 SSR 的情况。不得把某个瞬时读数或固定延时当作启动证明。
2. `UkeGlinkOpenIpcrtr` 验证本轮版本协商和通道握手，保留半帧并报告控制消息失败。`UkeQrtrOnGlinkRx` 按服务、实例、节点和端口处理撤销与替换，匹配的 BYE 或服务变化使旧请求失效。`UkeQmiOnQrtrData` 校验本地目的、当前服务来源、在途状态、消息与事务。DMS 与 WLFW 各自绑定。即使端口和事务号重复，本地序号也无法识别线上旧帧，必须先隔离旧 FIFO 和通道。
3. `UkeQmiShutdownMission` 区分无需 OFF、已确认 OFF 和服务丢失。任一传输错误保留首因，安全停机继续执行。停止请求必须对应本次有效 ACK，禁止用旧高电平授权 PAS。PAS 失败时保留或隔离可能仍有 DMA 的页，禁止开始下一轮。关机状态分别报告业务错误和硬件可否复用。
4. `UkeWpssExecuteF2bShutdown` 和 ReleaseHardware 共用资源台账。记录已获授权、已映射、已启动和已停止，逐阶段逆序回滚。CE/DP 停止投递与回收内存分开。验证 TLB 同步、仲裁归还和故障隔离，禁止在硬件仍拥有 DMA 时释放页。调试 IOCTL 与运行状态互斥。保留共享 VRM 保护。

## 验证记录与验收矩阵

主线 .5 和候选 .8 在 Clang ASan/UBSan 下分别通过 2237 和 2251 项主机断言。ARM64 MSVC /W4 /WX 构建、链接和 InfVerif 通过。Wine 中 Inf2Cat 写目录属性失败，/nocat 校验通过，在设备上生成测试目录并核验签名。上述结果不覆盖 Windows 实际电源和 PnP 时序。

独立静态检查发现 Clang 6 处无用赋值和 MSVC /analyze 23 条项目源码诊断。后者包括 16 条回调注解、两个输出缓冲区、三个分配清理路径、一个可空参数和一个未初始化引用。分别复查 WDF 回调契约、失败时输出长度、BssCache/RxRing/SaeInbox 在部分创建失败时的生命周期、WiFi Direct 可选参数和电源分支。诊断数不等同于确认缺陷数。

在 `uke_wpss_host_test.c` 现有 QRTR 环回夹具中做了两项临时实验。两项都复现了代码缺口，未向设备注入消息。第一阶段先将下表前两项写成要求正确行为的回归测试，确认能在原代码上失败。

| 场景 | 操作和通过条件 |
| --- | --- |
| 旧端口指示 | NEW_SERVER 已发现节点 13、端口 0x123 后，用 UkeQrtrEncodeV1 将来自同节点 0x122 的 FW_READY 送入 Glink.OnRxPacket。当前会置 1，修复后必须保持 0。合法 0x123 的同类消息仍须接受 |
| 服务消失 | MissionModeActive=1、WlfwFound=0 时调用 UkeQmiShutdownMission。当前返回 0 并清活动位，修复后必须保留未确认 OFF 的错误。另测未进入 Mission、正常 OFF 和 PAS 成功后的安全清理 |
| 会话替换 | 注入旧 DEL_SERVER、错误目的、同事务错误来源、同端点旧 FIFO、半帧、BYE、轮询失败和新会话合法首条响应。不得错误唤醒或将原始错误覆盖为 13 |
| 请求与电源竞争 | 在入队前后、任务响应前后、SAE 等待、扫描、连接和启动每个阶段触发 Suspend、Abort、Close、WDOG、取消移除及意外移除。断言无双重完成、无人处理的请求或过期通知 |
| 资源与超时 | 模拟 PAS 已运行但 READY 超时、旧 STOP_ACK、无 ACK、仲裁已授权但编程失败、轮询超时、TLB 失败。断言不重复启动、不触碰已移除设备、不提前复用页、可安全回滚时无泄漏 |
| 实机正常路径 | 分别验证正常重启、S0 低功耗及至少三轮连续 S4。覆盖已连接、无关联和扫描中休眠。核对休眠及恢复事件、系统启动标识和本地持续日志，不能靠重新启动或人工禁用再启用恢复 |
| 实机网络与依赖 | 在已知有 AP 的环境核验当前代 WMI 扫描完成且有新 BSS、自动重新关联、地址有效和连续三次网关响应。蓝牙设备可实际通信，仲裁无错误。常规 S4 无新增 Wi-Fi 5002、1010、Code 51、额外 PAS 启动或遗留线程 |

首轮实机只做一轮有本地记录的受控 S4。禁止测试脚本自动重启后继续计为通过。若出现 5002、意外移除、启动超时、停机未确认或系统卡住，保留首个故障前后的日志并停止后续轮次。按首次失败的状态转换定位，再决定是否需要设备侧改动。
