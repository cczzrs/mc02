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

## BUG-002 FPGA 两线联测：时钟线串扰进数据线，SPI 收到周期性错误数据

- 日期：2026-12-02
- 场景：FPGA（Icepi Zero）发出 clk_out + sdo，50 MHz 门控时钟，SPI 模式 1、MSB 先；mc02 用 `rx2w/` 接收，SPI1 从机 + DMA
- 接线：FPGA 40 号 clk_out → LCD 接口第 3 脚 PB3（SPI1_SCK）；13 号 sdo → 第 5 脚 PD7（SPI1_MOSI）
- 状态：已解决（425,143,287 字节，0 不一致）

### 现象

- 速率 6,248,17x B/s，和理论值 6,248,551 B/s 一致，说明时钟脉冲数完全正确；ovr、DMA 错误都是 0。
- 收到的字节约 81% 最高位为 1（正常数据最高位全是 0）。不论怎样移位、取反，都和期望位流对不上。

### 定位过程（没有示波器，靠固件读引脚电平和收到的数据）

| 步骤 | 做法 | 结果 | 结论 |
|---|---|---|---|
| 1 | PD7 设下拉，每秒读 PD7、PB3 的 IDR 各 4096 次，算高电平比例 | `pd7_hi` = 44–45% | PD7 不是悬空的，确实在翻转 |
| 2 | 每 3 秒轮换一次 SPI 模式 0–3 | 下降沿采样时约 73% 是 1，上升沿采样时约 28%；位流有 4 位的周期 | PD7 上是一个约 fclk/4 的周期波形，在一个时钟周期内就会翻转，不是 sdo（sdo 每周期最多变一次） |
| 3 | **只拔掉 PB3 的时钟线**（FPGA 仍在发数据） | `pd7_hi` 稳定在 52–53% | 期望数据中 1 的比例正好是 53.7%，说明 sdo 本身在正确驱动 PD7 |

### 根因

clk_out 和 sdo 两根杜邦线并排走，而且只接了一根 GND。50 MHz 时钟的边沿耦合进了数据线，PD7 内部 40 kΩ 下拉挡不住这种耦合。

### 修正

- clk 线和 sdo 线分开走，不并排，也不绞在一起。
- 每根信号线配一根自己的 GND：13 号配 14 号 GND，接到 LCD 接口的 GND；40 号配 39 号 GND，接到 mc02 另一个 GND。
- 改完后，在任意位偏移处抽查 3 段、每段 128 位，都与期望位流 0 位不同；FPGA 断电重新上电对齐后，逐字节 0 不一致。

## BUG-003 rx2w 比对速度跟不上 6.25 MB/s，不一致数虚高

- 日期：2026-12-02
- 涉及代码：`rx2w/main.c` 的 `process()`
- 状态：已解决

### 现象

已经对齐（`sync=ok`，first_hex 正确，`hib=0`），但处理速率只有约 4.68 MB/s，`lag` 不断增长，`mism` 占了约 92%。

### 根因

- DMA 环形缓冲在 AXI SRAM，当时没开 D-cache，CPU 每次读一个字节都要直接访问总线，很慢。
- 计数器是全局变量。编译器认为通过 `uint8_t` 指针读数据可能改到任何内存，于是每个字节都重新读写一遍这些全局变量。
- 处理跟不上时，DMA 会覆盖还没比对的数据，比对位置随之错开，`mism` 就虚高了。

### 修正

- 启动时 `SCB_EnableDCache()`；每次处理前，用 `SCB_InvalidateDCache_by_Addr` 把要读的那段缓冲对应的缓存行作废，保证读到 DMA 新写的数据。CPU 从不写 rxbuf，所以不会产生脏行。
- `process()` 改用局部变量计数，按"缓冲连续段 × 期望表连续段"成段比对。
- 改完后 `lag=0`，速率 6,248,17x B/s，`mism=0`。

## BUG-004 接线时 5V 碰到 GND；之后上电无声、USB 不识别，被误判为板子损坏

- 日期：2026-12-02
- 状态：板子未损坏；原因是固件和操作问题

### 经过

1. 接 FPGA 线时，LCD 接口第 1 脚 `VCC 5VS` 疑似碰到了 GND。之后 Mac 上的 USB 设备成批掉线，这是 Mac USB 口的过流保护。
2. mc02 上电后不响、灯也不亮，USB 识别不到，短接 P14 也进不了 DFU，于是怀疑板子坏了。

### 实际原因

| 现象 | 原因 |
|---|---|
| 上电不响、不亮 | Flash 里已经是 rx2w，而当时的 rx2w **没有开机蜂鸣**，也不控制 LED |
| USB 识别不到 | rx2w 不用 USB，运行时本来就不会出现 USB 设备 |
| 短接 P14 也进不了 DFU | 短接没压实，复位那一刻 BOOT0 不是高电平 |

### 怎么查出来的

- 万用表测量：5VS 为 4.75 V，3V3 正常；P14 一个焊盘是 3.3 V，另一个经 10 kΩ 接地，电路都正常。
- 用 XIAO ESP32S3 做串口透传（`esp32_bridge/`），接到 mc02 的 USART1，收到了 rx2w 每秒一行的统计，证明 MCU 一直在正常运行。

### 修正与规定

- **所有 mc02 固件开机都必须让蜂鸣器（PB15）响 3 声**，rx2w 已补上。
- 进 DFU 更可靠的做法：板子保持上电，用导线压紧 P14 的两个焊盘，再按复位键 MCU RESET。不用拔插 USB-C。
- 接线说明里必须写明：LCD 接口第 1 脚是 5V，不能碰。

### 经验

- 板子"没反应"时，先确认 Flash 里现在跑的是什么程序、这个程序会不会响、会不会出现 USB 设备，再去怀疑硬件。
- 准备一条不依赖 USB 的观测通道：USART1 加串口透传，就能直接看到程序在不在运行。

## BUG-005 中止下载 / DFU 跳转运行带来的假象

- 日期：2026-12-02
- 状态：已规避

| 问题 | 原因 | 处理 |
|---|---|---|
| 下载命令卡住，被强行中止后以为 Flash 已损坏 | CLI 卡在写入之后的步骤，程序其实已经写完；中止时我也没确认写入结果 | 用 `perl -e 'alarm 90; exec …'` 给 CLI 加超时，并把输出写到日志里查看，不再盲目中止（macOS 没有 `timeout` 命令） |
| 用 `-s 0x08000000` 从 DFU 跳转运行后，`HAL_GetTick` 计时快了一倍，有一次跳转后串口完全没有输出 | 跳转时沿用了 Bootloader 留下的时钟、SysTick 等状态 | 需要准确计时或稳定运行时，不用 `-s`；下载后松开 P14、按复位重新启动 |

## BUG-006 rx2w 改到 SPI4 后 DMA 不搬数据，SPI 持续溢出

- 日期：2026-12-02
- 涉及代码：`rx2w/main.c`（新增 `RX_SPI` 开关，默认 SPI4：PE2 = SCK，PE13 = MISO 加 IOSWP 作数据输入）
- 状态：已解决（396,226,000 字节，0 不一致）

### 现象

数据脚 `din_hi=53%`，与期望一致，说明信号已经到了 PE13；但 `bytes=0`，`ovr` 每秒涨约 200 万。

### 定位

报告里加了一行寄存器快照，读出 `DMAMUX1_Channel0->CCR = 0x25`，也就是请求号 37（SPI1_RX），而 SPI4_RX 应该是 83。SPI4 的 CFG1 中 RXDMAEN 已置位，CFG2 中只收、CPHA、SSM、IOSWP 也都对，所以问题只在 DMA 请求号上。

### 根因

我用脚本把 `DMA_REQUEST_SPI1_RX` 替换成宏 `RX_DMA_REQ` 时只替换了第一处。结果宏定义变成了 `#define RX_DMA_REQ RX_DMA_REQ`，而 `MspInit` 里仍然写死的是 SPI1 的请求号。

### 修正与经验

- 宏定义恢复为 `DMA_REQUEST_SPI1_RX`，`MspInit` 改用 `RX_DMA_REQ`。修正后 DMAMUX 读出 `0x53`（83），收发正常。
- 批量替换后要 grep 一遍新旧两个名字，确认每一处都改对了。
- 外设"不工作"时，先读出寄存器的实际值（这次在串口报告里直接打印 CR、CFG、DMAMUX），比反复读代码更快。

## 附：本次遇到的工具问题

| 问题 | 原因 | 解决 |
|---|---|---|
| 下载报 `Database cannot be found`，校验失败 | `/usr/local/bin/STM32_Programmer_CLI` 是软链接，CLI 按软链接所在位置找器件数据库 | 改用 `STM32CubeProgrammer.app/Contents/Resources/bin/STM32_Programmer_CLI` 的真实路径（已写进 `CMakeLists.txt`） |
| 读 SRAM（`0x20000000`、`0x24000000`、`0x30000000`、`0x38000000`）报 `failed to read` | 系统 DFU 只开放 Flash | 把诊断数据写进 Flash 再读 |
| 程序自己写 Flash 失败（读回全是 `0xFF`） | 当时没有配置 PWR 供电（Run* 模式），这一点是推断 | 改用 HAL 的 Flash 接口，并先完成 PWR 配置 |
| 检测 DFU 时显示 `NO DFU` | macOS 没有 `timeout` 命令，命令直接失败 | 改用 `ioreg -p IOUSB -w0 \| grep "DFU in FS Mode"` 检测 |
| CLI 偶尔卡住 | 遗留的 CLI 进程占用了设备 | `pkill -f STM32_Programmer_CLI` 后重试 |
| 用 `-s 0x08000000` 从 DFU 跳转运行，结果和上电运行可能不同 | 跳转时会沿用 Bootloader 留下的时钟等状态 | 关键结论改用断开 P14 后重新上电来验证（见 BUG-005） |
| mc02 或 ESP32S3 插在 USB-C 扩展坞上识别不到 | 扩展坞上部分口不传数据，或线只能充电 | 换扩展坞的口或换线。本机只有两个 USB-C 口时：一个接 FPGA，另一个接扩展坞，mc02 和 ESP32S3 都插扩展坞，实测可用 |
| 经 ESP32S3 透传连 STM32 串口引导程序时没有应答（0x7F 无回复） | 只验证过 mc02 → ESP32 方向；ESP32 D6 → PA10 方向未确认，原因没有查明 | 仍用 USB DFU 下载；透传只用来读 rx2w 输出（`esp32_bridge` 的 `mon` 环境，921600 8N1） |
