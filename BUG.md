# BUG 记录

## BUG-001 寄存器版 SPI6 驱动 WS2812 不亮 / 只亮不灭

- 日期：2026-12-02
- 板子：DM-MC-Board02（STM32H723VGT6），只接 USB-C，USB DFU 下载
- 涉及代码：`led/main.c`
- 状态：已解决

### 现象

| 阶段 | 现象 |
|---|---|
| 1 | 用寄存器写 SPI6（PA7 = SPI6_MOSI）驱动 WS2812，程序在运行（蜂鸣器能响），SPI 发送也走完了，但灯完全不亮 |
| 2 | 修正根因 1 后，灯亮绿色但不灭，主循环里的蜂鸣器提示也不再响，程序卡在第一帧 |
| 3 | 修正根因 2 后，正常闪烁 |

同一块板子上，`sources/CtrBoard-H7_ALL`（HAL 版）的 WS2812 能正常闪，说明硬件没问题。

### 根因 1：先写 CFG2.MASTER，后置 CR1.SSI，触发 MODF

错误写法：

```c
SPI6_CFG2 = SSM | CPHA | MASTER | COMM_TX;  /* 此刻 CR1.SSI = 0 */
SPI6_CR1  = SSI;
```

软件 NSS（SSM=1）下，内部 NSS 电平取自 SSI。写 CFG2 那一刻 SSI 还是 0，等于 NSS 被拉低。主机这时会判定"多主冲突"：置位 `SR.MODF`，并由**硬件自动清除 MASTER**。SPI6 于是变成从机，PA7 不再输出。

证据（寄存器快照写入 Flash 扇区 7，再用 DFU 读回）：

| 寄存器 | HAL 初始化后 | 只跑手写初始化 |
|---|---|---|
| SPI6_CFG2 | `0x45420000` | `0x45020000`（缺少 bit22 MASTER） |
| SPI6_SR | `0x00001002` | `0x00001202`（bit9 MODF = 1） |

`HAL_SPI_Init` 的顺序是先 `SET_BIT(CR1, SPI_CR1_SSI)`，再 `WRITE_REG(CFG2, ...)`，所以 HAL 版没有这个问题。

修正：先置 SSI，再写 CFG2。

```c
SPI6_CR1  = 1u << 12;   /* SSI：必须先于 MASTER 置位 */
SPI6_CFG1 = ...;
SPI6_CFG2 = ... | (1u << 22) /* MASTER */ | ...;
```

### 根因 2：没有把 PC12 配成 SPI6_SCK，最后一帧发不出去，EOT 永不置位

WS2812 只用 MOSI，所以一开始没有配置 SCK 引脚（PC12，AF5）。结果主机把前面的帧都发出去了，**最后 1 帧卡住**，`TXC` 和 `EOT` 都不置位。程序在 `while (!(SR & EOT));` 处卡死，灯停在第一帧的颜色上。

证据（等待 EOT 超时后读 SR，用蜂鸣器嘀声个数报告）：

| 位 | 值 | 含义 |
|---|---|---|
| CR2.TSIZE 读回 | = 写入值 | TSIZE 已生效 |
| SR.TXTF | 1 | TSIZE 个数据已全部写进 FIFO |
| SR.TXC | 0 | FIFO 没有发空 |
| SR.CTSIZE | 1 | 还剩 1 帧 |
| SR.MODF / SUSP | 0 / 0 | 没有模式错误，也没有挂起 |

补上 PC12 = AF5 后，EOT 正常置位，超时诊断不再触发。ST 社区有相同现象的报告：[STM32H7A3: SPI not working if SCK disabled](https://community.st.com/stm32-mcus-products-25/stm32h7a3-spi-not-working-if-sck-disabled-35930)。

修正：

```c
GPIOC_AFRH  = (GPIOC_AFRH  & ~(0xFu << 16)) | (5u << 16);  /* PC12 AF5 = SPI6_SCK */
GPIOC_MODER = (GPIOC_MODER & ~(3u << 24)) | (2u << 24);
```

HAL 版同样配了 PC12。另外，`HAL_SPI_Transmit` 等 EOT 时带 100 ms 超时，超时后会继续执行，所以即使 EOT 不来，HAL 版也不会卡住，问题会被掩盖。

### 为什么排查绕了很久

根因 1 让 SPI6 一直处于从机状态，掩盖了其他所有改动的效果。在修正根因 1 之前，下面这些尝试都"没用"，结论因此被误判：

| 尝试 | 结果 | 说明 |
|---|---|---|
| 调 WS2812 时序（8 MHz 0xE0/0xFC → 6 MHz 0x60/0x78） | 不亮 | 时序不是原因 |
| TSIZE=0 连续发送改为按 TSIZE 发送 | 不亮 | 不是原因 |
| CFG1.CRCSIZE 改回复位值 7 | 不亮 | 不是原因 |
| PC15（POWER_5V）置高 | 不亮 | 是否必需未单独验证 |
| PWR_CR3 设为 LDO 供电并等待 ACTVOSRDY | 不亮 | 是否必需未单独验证 |
| 系统时钟改为 HAL 的 480 MHz / VOS0 | 不亮 | 不是原因 |
| 预填 FIFO / 不预填 | 不亮 | 不是原因 |
| **加 PC12 AF5**（此时根因 1 还在） | 不亮 | **被根因 1 掩盖**，实际是根因 2 的修正 |
| SSOM=1 | 不亮 | SSOE=0 时无作用 |
| SPE 与 CSTART 之间加延时（按勘误规避） | 不能让 EOT 置位 | 不是原因，已删除 |

真正定位到问题，靠的是二分法加实测数据：
1. "HAL 初始化 + 手写发送"能亮，说明问题在手写初始化。
2. 寄存器快照对比，找出 MODF 和 MASTER 被清除，即根因 1。
3. 蜂鸣器编码读 SR，看到 CTSIZE=1、TXC=0，结合社区帖子，确认根因 2。

### 经验

1. 写寄存器级驱动时，要把 HAL 源码的**写入顺序**也逐行对照（`HAL_SPI_Init`、`HAL_SPI_Transmit`、`SPI_CloseTransfer`、`HAL_GPIO_Init`），不能只核对写入的值。
2. SPI 主机即使只发 MOSI，也要把 SCK 引脚配成复用功能。
3. 等待硬件标志时，诊断阶段应加超时，避免整个程序卡死、看不出卡在哪里。
4. 板子只能用 DFU 时，没有调试器也可以拿到运行时数据：
   - DFU 只能读 Flash，读 SRAM 会失败。可以把寄存器快照写进 Flash 扇区 7（`0x080E0000`），再用 `STM32_Programmer_CLI -u` 读回。
   - 也可以用蜂鸣器（PB15）按嘀声个数编码寄存器位。
5. 用户项目已经验证能工作时，先照搬它的整条链路跑通，再一次精简一项，每次都上板验证。

## 附：本次遇到的工具问题

| 问题 | 原因 | 解决 |
|---|---|---|
| 下载报 `Database cannot be found`，校验失败 | `/usr/local/bin/STM32_Programmer_CLI` 是软链接，CLI 按软链接所在位置找器件数据库 | 改用 `STM32CubeProgrammer.app/Contents/Resources/bin/STM32_Programmer_CLI` 的真实路径（已写进 `CMakeLists.txt`） |
| 读 SRAM（`0x20000000`、`0x24000000`、`0x30000000`、`0x38000000`）报 `failed to read` | 系统 DFU 只开放 Flash | 把诊断数据写进 Flash 再读 |
| 程序自己写 Flash 失败（读回全是 `0xFF`） | 当时没有配置 PWR 供电（Run* 模式），这一点是推断 | 改用 HAL 的 Flash 接口，并先完成 PWR 配置 |
| 检测 DFU 时显示 `NO DFU` | macOS 没有 `timeout` 命令，命令直接失败 | 改用 `ioreg -p IOUSB -w0 \| grep "DFU in FS Mode"` 检测 |
| CLI 偶尔卡住 | 遗留的 CLI 进程占用了设备 | `pkill -f STM32_Programmer_CLI` 后重试 |
| 用 `-s 0x08000000` 从 DFU 跳转运行，结果和上电运行可能不同 | 跳转时会沿用 Bootloader 留下的时钟等状态 | 关键结论改用断开 P14 后重新上电来验证 |
