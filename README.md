# MC02 — 达妙 DM-MC-Board02（CtrBoard-H7）开发资料

本仓库汇集达妙科技 DM-MC-Board02 电机开发板（主控 STM32H723VGT6）的官方资料和参考项目（`sources/`，只读），以及根目录下的测试程序（CMake + arm-none-eabi-gcc）。

## 1. 目录结构

```
mc02/
├── README.md
├── BUG.md                               # 问题记录（根因、证据、排查经验）
├── CMakeLists.txt / CMakePresets.json   # 构建配置（见第 6 节）
├── cmake/gcc-arm-none-eabi.cmake        # 工具链文件（复制自 CtrBoard-H7_ALL）
├── STM32H723xG_flash.ld                 # 链接脚本（复制自 CtrBoard-H7_ALL）
├── startup_stm32h723xx.s                # 启动文件（复制自 CtrBoard-H7_ALL）
├── led/main.c                           # WS2812 闪烁测试
├── rx2w/                                # FPGA 两线输出接收联测
├── esp32_bridge/                        # XIAO ESP32S3 串口透传（读 mc02 输出）
├── 达妙科技DM-MC-Board02电机开发板使用说明书V1.1.pdf   # 使用说明书（与 sources 内两份副本 MD5 相同）
└── sources/                             # 只读，不修改
    ├── CtrBoard-H7_ALL/                    # 机械臂控制项目（初步实现）（可被参考）
    └── dm-mc02-master 3/         # 官方资料包（gitee: kit-miao/dm-mc02），约 482 MB
        ├── README.md / README.en.md   # 官方说明（en 版为 Gitee 模板，无实际内容）
        ├── 达妙科技DM-MC-Board02电机开发板使用说明书V1.1.pdf
        ├── image/                # 渲染图 DM_H7.png、管脚标注图、参数表 参数.png
        ├── 原理图/               # 原理图 + 管脚标注图（PDF）
        ├── 数据手册/             # 芯片/模块数据手册
        ├── LCD模块/              # 配套 TFT 屏资料
        ├── 3D文件/               # PCB 3D 模型（STEP + SolidWorks 装配体）
        ├── 3D外壳/               # 外壳 3D 模型
        ├── 封装库-仅供参考/      # Altium 集成库
        └── 例程/                 # 18 个 Keil MDK 例程 + 清理脚本
```

## 2. 板载资源

来源：`sources/dm-mc02-master 3/image/参数.png`

| 资源 | 数量 | 说明 |
|---|---|---|
| MCU | — | STM32H723VGT6 |
| 可控电源 | ×2 | PMOS（XT30 2+2） |
| CAN FD | ×3 | 最大 5 Mbps |
| RS485 | ×2 | 最大 10 Mbps |
| USB | ×1 | |
| SBUS | ×1 | |
| PWM | ×4 | |
| 串口 | ×3 | |
| SWD | ×1 | |
| WS2812 彩灯 | ×1 | |
| 蜂鸣器 | ×1 | |
| 按键 | ×2 | |
| IMU | ×1 | BMI088 |
| LCD 扩展口 | ×1 | SPI + IIC |
| QSPI Flash | 8 Mb | W25Q64JV |
| DCMI 接口 | ×1 | 24 Pin，无需转接 |
| 扩展接口 | ×1 | 2 串口、1 SPI、1 IIC |

存储布局（来源：根目录 `STM32H723xG_flash.ld`）：

| 区域 | 起始地址 | 大小 |
|---|---|---|
| FLASH | 0x08000000 | 1024 KB |
| ITCMRAM | 0x00000000 | 64 KB |
| DTCMRAM（栈顶、.data、.bss 所在） | 0x20000000 | 128 KB |
| RAM_D1（AXI SRAM） | 0x24000000 | 320 KB |
| RAM_D2 | 0x30000000 | 32 KB |
| RAM_D3 | 0x38000000 | 16 KB |

## 3. 引脚分配

来源：`例程/CtrBoard-H7_ALL/CtrBoard-H7_ALL.ioc`（综合例程，覆盖最全）。完整图见 `原理图/CtrBoard-H7_V1.0-管脚标注图240127.pdf`。

| 功能 | 外设 | 引脚 |
|---|---|---|
| CAN FD 1 | FDCAN1 | PD0 RX / PD1 TX |
| CAN FD 2 | FDCAN2 | PB5 RX / PB6 TX |
| CAN FD 3 | FDCAN3 | PD12 RX / PD13 TX |
| RS485 1 | USART2 | PD5 TX / PD6 RX / PD4 DE |
| RS485 2 | USART3 | PD8 TX / PD9 RX / PB14 DE |
| 串口 | USART1 | PA9 TX / PA10 RX |
| 串口 | UART7 | PE8 TX / PE7 RX |
| 串口 | USART10 | PE3 TX / PE2 RX |
| SBUS（DBUS 例程） | UART5 | PD2 RX（PB13 TX） |
| USB | USB_OTG_HS | PA11 DM / PA12 DP |
| IMU BMI088 | SPI2 | PB13 SCK / PC1 MOSI / PC2_C MISO；PC0 ACC_CS / PC3_C GYRO_CS；PE10 ACC_INT / PE12 GYRO_INT |
| IMU 加热 | TIM3_CH4 | PB1 |
| LCD | SPI1 | PB3 SCK / PD7 MOSI；PE15 CS / PD10 DC / PB11 RES / PB10 BLK |
| QSPI Flash W25Q64 | OCTOSPI2（Port1） | PB2 CLK / PE11 NCS / PD11 IO0 / PB0 IO1 / PA3 IO2 / PA1 IO3 |
| WS2812 | SPI6 | MOSI PA7（SCK：ALL 例程为 PC12，WS2812 例程为 PA5） |
| 蜂鸣器 | TIM12_CH2 | PB15 |
| PWM | TIM1_CH1 / CH3、TIM2_CH1 / CH3 | PE9 / PE13、PA0 / PA2 |
| 用户按键 | GPIO 输入 | PA15 |
| ADC | ADC1 | PA5（INP19，VBUS 分压）、PC4（INP4） |
| 可控电源 | GPIO 输出 | PC13 POWER_24V_2、PC14 POWER_24V_1、PC15 POWER_5V |
| DCMI 摄像头 | DCMI | D0–D7: PC6 PC7 PC8 PC9 PE4 PD3 PE5 PE6；PA4 HSYNC / PB7 VSYNC / PA6 PIXCLK；PB8 SCL / PB9 SDA（软件 SCCB）；PB12 RESET / PC5 PWDN；PA8 MCO1 为 XCLK |
| 调试 | SWD | PA13 SWDIO / PA14 SWCLK |

注意：可控电源标签在各例程中不一致——RS485 例程 PC13=POWER_OUT1、PC14=POWER_OUT2；WS2812 例程 PC13=POWER_OUT2、PC14=POWER_OUT1；ALL 例程 PC13=POWER_24V_2、PC14=POWER_24V_1。以原理图为准。

## 4. 例程（`sources/dm-mc02-master 3/例程/`）

通用信息：
- 工具链：Keil MDK-ARM（工程文件 `MDK-ARM/*.uvprojx`），由 STM32CubeMX 生成（`*.ioc`），固件包 STM32Cube FW_H7 V1.11.1 / V1.11.2。
- 系统时钟：480 MHz（OV5640 例程为 504 MHz）。
- 结构：`Core/`（CubeMX 生成代码）、`Drivers/`（HAL + CMSIS）、`MDK-ARM/`（Keil 工程、启动文件、编译产物 .hex），用户代码在 `User/`、`Device(s)/`、`App/`、`Bsp/`、`Algorithm/` 等目录。
- 源码中文注释多为 GBK 编码，用 UTF-8 打开会乱码。
- `keilkilll.bat`：Windows 批处理，递归删除 Keil 编译中间文件（.o .d .axf .map .lst 等）。

| 例程 | 外设 | 用户代码 | 功能 |
|---|---|---|---|
| CtrBoard-H7_ADC | ADC1 + DMA（16 bit） | — | 校准后 DMA 采集 2 路，`vbus = adc*3.3/65535*11` 计算母线电压 |
| CtrBoard-H7_BUZZER | TIM12_CH2 PWM | — | 启动 PWM 驱动蜂鸣器（PSC 24-1，ARR 2000-1，CCR 50） |
| CtrBoard-H7_CAN | FDCAN1/2/3 | `User/bsp_fdcan.c` | 外设帧格式为 `FDCAN_FRAME_CLASSIC`；三路轮流每 100 ms 发送 ID 0x520、8 字节 |
| CtrBoard-H7_FDCAN | FDCAN1/2/3 | `User/bsp_fdcan.c` | 与 CAN 例程相同，外设帧格式改为 `FDCAN_FRAME_FD_BRS` |
| CtrBoard-H7_DBUS | UART5 + DMA，USART1 | `User/uart_bsp.c` | UART5 100000 bps 空闲中断 DMA 接收，解析 SBUS 帧（头 0x0F，尾 0x00，10 通道，在线标志） |
| CtrBoard-H7_UART | USART1、UART7、USART10（921600） | — | 三路串口每 500 ms 发送 8 字节 |
| CtrBoard-H7_RS485 | USART1（921600）、USART2/3（10 Mbps，硬件 DE） | — | 中断接收比对字符串（"test\n"、"U3TOU2"、"U2TOU3"），实现 USART2↔USART3 互发测试 |
| CtrBoard-H7_TIM | TIM1_CH1/CH3、TIM2_CH1/CH3 | — | 4 路 PWM，注释：定时器时钟 240 MHz，ARR 240000-1，CCR 12000 为 50% 占空比 |
| CtrBoard-H7_KEY | ADC1 + DMA（12 bit），PA15 | `User/key_driver.c`、`key_bsp.c`、`adc_modlue.c` | 按键驱动框架 + ADC 采样，`vbus = adc*3.3/4096*11` |
| CtrBoard-H7_IMU | SPI2 + DMA | `Device/BMI088/` | 初始化 BMI088，每 10 ms 读取陀螺仪、加速度计、温度 |
| CtrBoard-H7_IMU_TempCtrl | SPI2、TIM3_CH4、FreeRTOS | `Device/BMI088/`、`App/imu_temp_ctrl.c` | PID 恒温控制 IMU：目标 40 ℃，KP 100、KI 50、KD 10，输出上限 500，写入 TIM3 CCR4 |
| CtrBoard-H7_LCD | SPI1、ADC1 | `User/lcd.c`、`lcdfont.h`、`pic.h`；`LCD取模教程.zip` | LCD 显示字符串、中文、线条、ADC 数值、图片 |
| CtrBoard-H7_OV5640 | DCMI + DMA、SPI1、USART1 | `User/ov5640.c`、`sccb.c`、`lcd.c` | 配置 MPU（0x24000000，512 KB 可缓存），OV5640 连续自动对焦，DMA 采集帧缓存到 0x24000000 后刷到 LCD |
| CtrBoard-H7_W25Q64 | OCTOSPI2、USART1（921600） | `Devices/W25Q64/w25q64.c` | 擦除 / 写入 / 读取 32 KB 并统计耗时，printf 输出结果 |
| CtrBoard-H7_WS2812 | SPI6 | `Devices/WS2812/ws2812.c` | 用 SPI 时序驱动 WS2812，循环变色（工程文件名为 `CtrlBoard-H7_WS1812`） |
| CtrBoard-H7_USB | USB_OTG_HS（CDC 虚拟串口） | `USB_DEVICE/`、`vofa+/vofa.c` | 通过 USB CDC 向 VOFA+ 上位机发送数据 |
| CtrBoard-H7_MPU | ADC1 + DMA | — | 演示 `_RAM_D1` / `_RAM_D2` / `_RAM_D3` 段属性把变量放到指定 SRAM（宏定义见 `Core/Inc/main.h`） |
| CtrBoard-H7_ALL | 以上大部分外设 + FreeRTOS | `App/`、`Bsp/`、`Algorithm/`、`vofa+/` | 综合测试，见下 |
| LCD | — | — | 空目录 |

### CtrBoard-H7_ALL 结构

- FreeRTOS（CMSIS-RTOS v1）任务：`defaultTask`、`KeyTask`、`LcdTask`、`ImuTask`、`FunTest`。
- `App/`
  - `key_task.c`：初始化蜂鸣器、ADC；按键按下翻转蜂鸣器；计算 vbus；WS2812 亮绿灯。
  - `lcd_task.c`：LCD 显示（含 vbus）。
  - `imu_task.c`：BMI088 读取 + Mahony AHRS 姿态解算（四元数 / 欧拉角）+ PID 恒温 40 ℃。
  - `fun_test_task.c`：USART1/5/7/10 收发、FDCAN、WS2812 等功能测试。
- `Bsp/`：`BMI088driver`、`BMI088Middleware`、`can_bsp`、`w25q64`、`bsp_buzzer`、`bsp_user_key`、`ov5640`、`sccb`、`lcd`、`ws2812`。
- `Algorithm/`：`MahonyAHRS.c`、`user_lib.c`。
- `main.c` 内含 W25Q64 读写测速函数 `OSPI_W25Qxx_Test`。
- 目录内另有一份说明书 PDF 和 `keilkilll.bat`。

## 5. 硬件资料

| 路径（`sources/dm-mc02-master 3/` 下） | 内容 |
|---|---|
| `原理图/CtrBoard-H7_V1.0-240124.pdf` | 原理图 V1.0 |
| `原理图/CtrBoard-H7_V1.0-管脚标注图240127.pdf` | 管脚标注图 |
| `image/DM_H7.png` | 主控渲染图 |
| `image/H7_管脚标注图.png` | 管脚标注图（图片版） |
| `image/参数.png` | 资源参数表 |
| `数据手册/stm32h723vg.pdf` | STM32H723VG 数据手册 |
| `数据手册/bst-bmi088-ds001.pdf` | BMI088 IMU 数据手册 |
| `数据手册/OV5640_CSP3_DS_1 0_Sida (2).pdf` | OV5640 摄像头传感器数据手册 |
| `数据手册/DCX-5640-AF，78mm规格书.pdf` | OV5640 摄像头模组（AF）规格书 |
| `LCD模块/DM_TFT-V1.1.pdf` / `.step` | 达妙 TFT 屏模块原理图 / 3D |
| `LCD模块/ST7789V2_SPEC_V1.0.pdf` | ST7789V2 LCD 驱动芯片手册 |
| `LCD模块/QT169-TSC12PG01.pdf` | 屏幕规格书 |
| `3D文件/CtrBoard-H7_V1.0-240112A.step` | PCB 3D 模型（STEP） |
| `3D文件/SLDASM/` | SolidWorks 装配体及 878 个零件文件（含大量 `~$` 开头的 SolidWorks 临时锁文件，可删除） |
| `3D外壳/前壳.*`、`后壳.*` | 外壳（SolidWorks `.sldprt` + `.STEP`） |
| `3D外壳/CTRBOARD_001.stp` | 板卡 STEP 模型 |
| `封装库-仅供参考/CtrBoard-H7_V1.0.IntLib` | Altium Designer 集成封装库 |

## 6. 测试程序（根目录 CMake 工程）

每个测试程序一个子目录，共用根目录的构建环境。不用 HAL，直接写寄存器；CPU 保持复位默认 HSI 64 MHz。

| 目标 | 源码 | 功能 |
|---|---|---|
| `led` | `led/main.c` | 开机蜂鸣器（PB15）响 3 声，然后 WS2812（LED3，PA7 = SPI6_MOSI，AF8）绿灯 0.5 s 亮 / 0.5 s 灭。参数对照 `sources/CtrBoard-H7_ALL`：PC15（POWER_5V）置高；SPI6 主机、仅发送、8 bit、CPHA 第 2 边沿，内核时钟 HSE 24 MHz /4 = 6 MHz；0 码 0x60、1 码 0x78，GRB 顺序，再发 40 字节 0 复位 |
| `rx2w` | `rx2w/main.c`、`rx2w/expect_pass.h` | 接收 FPGA 两线输出（50 MHz 门控时钟，SPI 模式 1）。默认 SPI4 从机：clk_out → PE2（USART10 插座 RX 脚），sdo → PE13（舵机排针 TIM1_CH3，IOSWP 作输入），每根信号配一根 GND；`RX_SPI=1` 时改用 SPI1（LCD 接口 PB3/PD7）。DMA1 环形缓冲 + D-cache，与 expect_pass.bin 逐字节比对，统计每秒经 USART1（PA9，921600）输出。开机响 3 声。实测 SPI1 425,143,287 字节、SPI4 396,226,000 字节均 0 不一致，6,248,17x B/s |
| `esp32_bridge` | `esp32_bridge/`（PlatformIO） | XIAO ESP32S3 串口透传：D6（GPIO43）→ PA10，D7（GPIO44）← PA09。`mon` 环境 921600 8N1，用来读 rx2w 输出；`xiao` 环境 115200 8E1，用于 ROM 串口引导程序（该方向未验证通） |

SPI6 寄存器级驱动实测踩过的两个坑（寄存器快照 + 蜂鸣器编码读 SR 定位）：

1. **必须先置 `CR1.SSI` 再写 `CFG2.MASTER`。** 顺序反了，写 CFG2 时 SSI=0，硬件判定模式错误（`SR.MODF`=1）并自动清除 MASTER，SPI 变从机，PA7 无输出。HAL 的 `HAL_SPI_Init` 是先置 SSI。
2. **只用 MOSI 也必须把 PC12 配成 SPI6_SCK（AF5）。** 不配时主机发到最后一帧停住（`SR.CTSIZE`=1、`TXC`=0），`EOT` 永不置位。死等 EOT 会卡住（灯只亮不灭）；HAL 的 `HAL_SPI_Transmit` 等 EOT 有 100 ms 超时，会掩盖这个问题。参考：[ST 社区 STM32H7A3: SPI not working if SCK disabled](https://community.st.com/stm32-mcus-products-25/stm32h7a3-spi-not-working-if-sck-disabled-35930)。

工具（本机路径）：

| 工具 | 位置 |
|---|---|
| arm-none-eabi-gcc 15.2 | `/opt/homebrew/bin`（已在 PATH） |
| cmake 3.31 | `~/.vcpkg/artifacts/2139c4c6/tools.kitware.cmake/3.31.12/bin` |
| ninja 1.13 | `~/.vcpkg/artifacts/2139c4c6/tools.ninja.build.ninja/1.13.2` |
| STM32_Programmer_CLI 2.23 | `STM32CubeProgrammer.app/Contents/Resources/bin/`（不要用 `/usr/local/bin` 软链接：找不到器件数据库，校验会失败） |

构建与下载：

```bash
export PATH=~/.vcpkg/artifacts/2139c4c6/tools.kitware.cmake/3.31.12/bin:~/.vcpkg/artifacts/2139c4c6/tools.ninja.build.ninja/1.13.2:$PATH
cmake --preset Debug && cmake --build build/Debug
cmake --build build/Debug --target flash_led
```

USB DFU 下载步骤（只接 USB-C 时）：短接 P14（BOOT0）→ 重新上电进入 DFU（设备名 "DFU in FS Mode"）→ 执行 `flash_led`（写入、校验后直接跳转运行）→ 断开 P14，以后上电直接运行程序。

## 7. 外部链接（来自官方 README）

- 购买：https://dmbot.taobao.com/
- 扩展板开源工程：https://oshwhub.com/dmbot/dm_mc02-h7-kai-fa-ban-pei-tao
- 官方仓库：https://gitee.com/kit-miao/dm-mc02
