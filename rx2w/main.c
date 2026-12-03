/**
 * rx2w：接收 FPGA（Icepi Zero）两线输出（clk_out + sdo，门控时钟 50 MHz，SPI 模式 1，MSB 先，无 CS），
 * 逐字节与 expect_pass.bin（一遍 1618 字节，循环）比对，统计经 USART1 每秒输出。
 *
 * 接收口由 RX_SPI 选择：
 *   4（默认）：clk_out → PE2 SPI4_SCK（USART10 插座 RX 脚）；sdo → PE13 SPI4_MISO（舵机排针 TIM1_CH3），
 *              开 IOSWP 让 MISO 脚作数据输入；两根信号各配一根 GND、分开走线。
 *   1：clk_out → PB3 SPI1_SCK（LCD 接口第 3 脚）；sdo → PD7 SPI1_MOSI（LCD 接口第 5 脚）。已实测 0 错（BUG-002）。
 * 输出：USART1 TX = PA9（P10 插座）→ XIAO ESP32S3 透传 → Mac，921600 8N1。
 * 接收：SPI 从机、仅接收、8 bit、CPOL=0 CPHA=1、软件 NSS（SSI=0 即选中）；DMA1 Stream0 环形写入 AXI SRAM。
 * 对齐：时钟连续停 ≥100 ms 即复位 SPI+DMA、清本轮计数（复位后从下一个时钟脉冲重新数位）。
 * 开机蜂鸣器（PB15）响 3 声。
 * 时钟、SPI/DMA/UART 初始化用 HAL（只读引用 sources/CtrBoard-H7_ALL 的驱动与配置）。
 */
#include "stm32h7xx_hal.h"
#include <stdio.h>
#include "expect_pass.h"

#define BUF_SIZE  65532u                 /* DMA NDTR 最大 65535 */
#define IDLE_MS   100u

#ifndef RX_SPI
#define RX_SPI 4
#endif
#if RX_SPI == 4
#define RX_INST      SPI4
#define RX_CLK_EN()  __HAL_RCC_SPI4_CLK_ENABLE()
#define RX_AF        GPIO_AF5_SPI4
#define RX_DMA_REQ   DMA_REQUEST_SPI4_RX
#define SCK_PORT     GPIOE
#define SCK_PIN      2u                  /* PE2：USART10 插座 */
#define DIN_PORT     GPIOE
#define DIN_PIN      13u                 /* PE13：舵机排针，MISO 脚 + IOSWP 作输入 */
#define RX_IOSWAP    SPI_IO_SWAP_ENABLE
#define RX_NAME      "SPI4 PE2=SCK PE13=DIN(IOSWP)"
#else
#define RX_INST      SPI1
#define RX_CLK_EN()  __HAL_RCC_SPI1_CLK_ENABLE()
#define RX_AF        GPIO_AF5_SPI1
#define RX_DMA_REQ   DMA_REQUEST_SPI1_RX
#define SCK_PORT     GPIOB
#define SCK_PIN      3u                  /* PB3：LCD 接口第 3 脚 */
#define DIN_PORT     GPIOD
#define DIN_PIN      7u                  /* PD7：LCD 接口第 5 脚 */
#define RX_IOSWAP    SPI_IO_SWAP_DISABLE
#define RX_NAME      "SPI1 PB3=SCK PD7=MOSI"
#endif

static uint8_t rxbuf[BUF_SIZE] __attribute__((section(".ram_d1"), aligned(32)));

static SPI_HandleTypeDef  hspi;
static DMA_HandleTypeDef  hdma_rx;
static UART_HandleTypeDef huart1;

void SysTick_Handler(void)
{
    HAL_IncTick();
}

/* 同 CtrBoard-H7_ALL：LDO、VOS0、HSE 24 MHz → PLL1 480 MHz；PLL1Q = 120 MHz（SPI1 内核时钟），SPI4 内核时钟为 PCLK2 120 MHz */
static void SystemClock_Config(void)
{
    RCC_OscInitTypeDef o = {0};
    RCC_ClkInitTypeDef c = {0};

    HAL_PWREx_ConfigSupply(PWR_LDO_SUPPLY);
    __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE0);
    while (!__HAL_PWR_GET_FLAG(PWR_FLAG_VOSRDY)) {}

    o.OscillatorType = RCC_OSCILLATORTYPE_HSI48 | RCC_OSCILLATORTYPE_HSI | RCC_OSCILLATORTYPE_HSE;
    o.HSEState = RCC_HSE_ON;
    o.HSIState = RCC_HSI_DIV1;
    o.HSICalibrationValue = 64;
    o.HSI48State = RCC_HSI48_ON;
    o.PLL.PLLState = RCC_PLL_ON;
    o.PLL.PLLSource = RCC_PLLSOURCE_HSE;
    o.PLL.PLLM = 2;
    o.PLL.PLLN = 40;
    o.PLL.PLLP = 1;
    o.PLL.PLLQ = 4;
    o.PLL.PLLR = 2;
    o.PLL.PLLRGE = RCC_PLL1VCIRANGE_3;
    o.PLL.PLLVCOSEL = RCC_PLL1VCOWIDE;
    o.PLL.PLLFRACN = 0;
    if (HAL_RCC_OscConfig(&o) != HAL_OK)
        for (;;);

    c.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_PCLK1
                | RCC_CLOCKTYPE_PCLK2 | RCC_CLOCKTYPE_D3PCLK1 | RCC_CLOCKTYPE_D1PCLK1;
    c.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
    c.SYSCLKDivider = RCC_SYSCLK_DIV1;
    c.AHBCLKDivider = RCC_HCLK_DIV2;
    c.APB3CLKDivider = RCC_APB3_DIV2;
    c.APB1CLKDivider = RCC_APB1_DIV2;
    c.APB2CLKDivider = RCC_APB2_DIV2;
    c.APB4CLKDivider = RCC_APB4_DIV2;
    if (HAL_RCC_ClockConfig(&c, FLASH_LATENCY_3) != HAL_OK)
        for (;;);
}

void HAL_SPI_MspInit(SPI_HandleTypeDef *h)
{
    GPIO_InitTypeDef g = {0};
    if (h->Instance != RX_INST)
        return;
    RX_CLK_EN();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOD_CLK_ENABLE();
    __HAL_RCC_GPIOE_CLK_ENABLE();
    __HAL_RCC_DMA1_CLK_ENABLE();

    g.Mode = GPIO_MODE_AF_PP;
    g.Pull = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    g.Alternate = RX_AF;
    g.Pin = 1u << SCK_PIN;               /* 时钟输入 */
    HAL_GPIO_Init(SCK_PORT, &g);
    g.Pin = 1u << DIN_PIN;               /* 数据输入 */
    g.Pull = GPIO_PULLDOWN;              /* 诊断：下拉，悬空时读 0 */
    HAL_GPIO_Init(DIN_PORT, &g);

    hdma_rx.Instance = DMA1_Stream0;
    hdma_rx.Init.Request = RX_DMA_REQ;
    hdma_rx.Init.Direction = DMA_PERIPH_TO_MEMORY;
    hdma_rx.Init.PeriphInc = DMA_PINC_DISABLE;
    hdma_rx.Init.MemInc = DMA_MINC_ENABLE;
    hdma_rx.Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;
    hdma_rx.Init.MemDataAlignment = DMA_MDATAALIGN_BYTE;
    hdma_rx.Init.Mode = DMA_CIRCULAR;
    hdma_rx.Init.Priority = DMA_PRIORITY_VERY_HIGH;
    hdma_rx.Init.FIFOMode = DMA_FIFOMODE_DISABLE;
    if (HAL_DMA_Init(&hdma_rx) != HAL_OK)
        for (;;);
    __HAL_LINKDMA(h, hdmarx, hdma_rx);
}

void HAL_UART_MspInit(UART_HandleTypeDef *h)
{
    GPIO_InitTypeDef g = {0};
    if (h->Instance != USART1)
        return;
    __HAL_RCC_USART1_CLK_ENABLE();
    __HAL_RCC_GPIOA_CLK_ENABLE();
    g.Pin = GPIO_PIN_9;                  /* PA9 TX */
    g.Mode = GPIO_MODE_AF_PP;
    g.Pull = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    g.Alternate = GPIO_AF7_USART1;
    HAL_GPIO_Init(GPIOA, &g);
}

static void uart_init(void)
{
    huart1.Instance = USART1;
    huart1.Init.BaudRate = 921600;
    huart1.Init.WordLength = UART_WORDLENGTH_8B;
    huart1.Init.StopBits = UART_STOPBITS_1;
    huart1.Init.Parity = UART_PARITY_NONE;
    huart1.Init.Mode = UART_MODE_TX;
    huart1.Init.HwFlowCtl = UART_HWCONTROL_NONE;
    huart1.Init.OverSampling = UART_OVERSAMPLING_16;
    if (HAL_UART_Init(&huart1) != HAL_OK)
        for (;;);
}

static void say(const char *s, int n)
{
    HAL_UART_Transmit(&huart1, (const uint8_t *)s, (uint16_t)n, 100);
}

/* 诊断：SPI 模式（0..3 = CPOL*2 + CPHA）；ROTATE=1 时每 3 秒轮换一次，看哪种模式收到的数据 1 的比例接近引脚上的 ~40% */
static uint32_t spi_mode = 1;
#define ROTATE 0

static void spi_start(void)
{
    hspi.Instance = RX_INST;
    hspi.Init.Mode = SPI_MODE_SLAVE;
    hspi.Init.Direction = SPI_DIRECTION_2LINES_RXONLY;
    hspi.Init.DataSize = SPI_DATASIZE_8BIT;
    hspi.Init.CLKPolarity = (spi_mode & 2) ? SPI_POLARITY_HIGH : SPI_POLARITY_LOW;
    hspi.Init.CLKPhase = (spi_mode & 1) ? SPI_PHASE_2EDGE : SPI_PHASE_1EDGE; /* 期望模式 1：上升沿发、下降沿采 */
    hspi.Init.NSS = SPI_NSS_SOFT;              /* 无 CS；从机 SSI=0 即一直选中 */
    hspi.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_2;
    hspi.Init.FirstBit = SPI_FIRSTBIT_MSB;
    hspi.Init.TIMode = SPI_TIMODE_DISABLE;
    hspi.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
    hspi.Init.NSSPMode = SPI_NSS_PULSE_DISABLE;
    hspi.Init.NSSPolarity = SPI_NSS_POLARITY_LOW;
    hspi.Init.FifoThreshold = SPI_FIFO_THRESHOLD_01DATA;
    hspi.Init.MasterKeepIOState = SPI_MASTER_KEEP_IO_STATE_DISABLE;
    hspi.Init.IOSwap = RX_IOSWAP;
    if (HAL_SPI_Init(&hspi) != HAL_OK)
        for (;;);
    /* NVIC 未开 SPI/DMA 中断：HAL 置的中断使能位只置标志，主循环轮询 */
    if (HAL_SPI_Receive_DMA(&hspi, rxbuf, BUF_SIZE) != HAL_OK)
        for (;;);
}

static void spi_restart(void)
{
    HAL_SPI_Abort(&hspi);
    HAL_SPI_DeInit(&hspi);
    spi_start();
}

/* ---- 统计（本轮 = 自上次对齐复位起） ---- */
static uint32_t rd;
static uint64_t bytes, mism, hib, total_all;
static uint32_t nfirst, pos, synced, nosync;
static uint8_t  first[16];
static uint32_t ovr, dmate, lag, resets;

/* 用开头 16 字节在 expect 里找相位 */
static void try_sync(void)
{
    for (uint32_t p = 0; p < EXPECT_LEN; p++) {
        uint32_t i = 0, q = p;
        while (i < 16 && expect[q] == first[i]) {
            i++;
            if (++q == EXPECT_LEN)
                q = 0;
        }
        if (i == 16) {
            synced = 1;
            pos = q;
            return;
        }
    }
    nosync = 1;
}

/* 失效 rxbuf[r, r+len) 对应的 D-cache 行，保证 CPU 读到 DMA 刚写入的数据（CPU 从不写 rxbuf） */
static void inval(uint32_t r, uint32_t len)
{
    uint32_t a = ((uint32_t)&rxbuf[r]) & ~31u;
    uint32_t e = (uint32_t)&rxbuf[r] + len;
    SCB_InvalidateDCache_by_Addr((void *)a, (int32_t)(e - a));
}

/* 处理 n 个新字节；计数用局部变量（避免 uint8_t 读迫使编译器反复存取全局变量），按连续段比对 */
__attribute__((optimize("O3"))) static void process(uint32_t n)
{
    uint32_t r = rd, p = pos;
    uint64_t mm = 0, hb = 0;
    bytes += n;
    if (r + n <= BUF_SIZE) {
        inval(r, n);
    } else {
        inval(r, BUF_SIZE - r);
        inval(0, r + n - BUF_SIZE);
    }
    while (n && !synced) {               /* 未对齐：逐字节收开头 16 字节 */
        uint8_t b = rxbuf[r];
        if (++r == BUF_SIZE)
            r = 0;
        n--;
        hb += b >> 7;
        if (!nosync) {
            first[nfirst++] = b;
            if (nfirst == 16)
                try_sync();
        }
        p = pos;
    }
    while (n && synced) {                /* 已对齐：连续段逐字节比对 */
        uint32_t seg = n;
        if (seg > BUF_SIZE - r)
            seg = BUF_SIZE - r;
        if (seg > EXPECT_LEN - p)
            seg = EXPECT_LEN - p;
        const uint8_t *a = &rxbuf[r];
        const uint8_t *e = &expect[p];
        for (uint32_t i = 0; i < seg; i++) {
            uint8_t b = a[i];
            hb += b >> 7;
            mm += (b != e[i]);
        }
        r += seg;
        if (r == BUF_SIZE)
            r = 0;
        p += seg;
        if (p == EXPECT_LEN)
            p = 0;
        n -= seg;
    }
    rd = r;
    pos = p;
    mism += mm;
    hib += hb;
}

static int u64s(char *p, uint64_t v)
{
    char t[24];
    int n = 0, k = 0;
    do {
        t[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    while (n)
        p[k++] = t[--n];
    return k;
}

/* 开机蜂鸣器 PB15 响 3 声（每声 100 ms、2 kHz，间隔 150 ms），表示程序在运行 */
static void beep3(void)
{
    GPIO_InitTypeDef g = {0};
    __HAL_RCC_GPIOB_CLK_ENABLE();
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_15, GPIO_PIN_RESET);
    g.Pin = GPIO_PIN_15;
    g.Mode = GPIO_MODE_OUTPUT_PP;
    g.Pull = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOB, &g);

    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->LAR = 0xC5ACCE55;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    uint32_t half = SystemCoreClock / 4000; /* 250 us */
    for (int n = 0; n < 3; n++) {
        for (int i = 0; i < 400; i++) {
            uint32_t t = DWT->CYCCNT;
            while (DWT->CYCCNT - t < half);
            HAL_GPIO_TogglePin(GPIOB, GPIO_PIN_15);
        }
        HAL_GPIO_WritePin(GPIOB, GPIO_PIN_15, GPIO_PIN_RESET);
        HAL_Delay(150);
    }
}

static void report(uint32_t t_ms, uint64_t rate)
{
    char s[400];
    int n = 0;
    n += snprintf(s + n, sizeof s - n, "t=%lu.%03lus bytes=", (unsigned long)(t_ms / 1000), (unsigned long)(t_ms % 1000));
    n += u64s(s + n, bytes);
    n += snprintf(s + n, sizeof s - n, " rate=");
    n += u64s(s + n, rate);
    n += snprintf(s + n, sizeof s - n, "B/s mism=");
    n += u64s(s + n, mism);
    n += snprintf(s + n, sizeof s - n, " hib=");
    n += u64s(s + n, hib);
    n += snprintf(s + n, sizeof s - n, " sync=%s first=",
                  synced ? "ok" : (nosync ? "FAIL" : "wait"));
    for (uint32_t i = 0; i < nfirst && i < 16; i++)
        n += snprintf(s + n, sizeof s - n, "%02X", first[i]);
    n += snprintf(s + n, sizeof s - n, " ovr=%lu dmate=%lu lag=%lu resets=%lu all=",
                  (unsigned long)ovr, (unsigned long)dmate, (unsigned long)lag, (unsigned long)resets);
    n += u64s(s + n, total_all);
    /* 诊断：直接读数据脚、时钟脚电平各 4096 次，报高电平比例（%）；有数据时数据脚约 54% */
    uint32_t hd = 0, hb = 0;
    for (int i = 0; i < 4096; i++) {
        hd += (DIN_PORT->IDR >> DIN_PIN) & 1u;
        hb += (SCK_PORT->IDR >> SCK_PIN) & 1u;
    }
    n += snprintf(s + n, sizeof s - n, " din_hi=%lu%% sck_hi=%lu%%",
                  (unsigned long)(hd * 100 / 4096), (unsigned long)(hb * 100 / 4096));
    /* 诊断：当前 SPI 模式、最近 4096 字节里 1 的比例、最近 16 字节 */
    uint32_t ones = 0, q = (rd + BUF_SIZE - 4096) % BUF_SIZE;
    for (int i = 0; i < 4096; i++) {
        ones += (uint32_t)__builtin_popcount(rxbuf[q]);
        if (++q == BUF_SIZE)
            q = 0;
    }
    n += snprintf(s + n, sizeof s - n, " mode=%lu ones=%lu%% last=", (unsigned long)spi_mode,
                  (unsigned long)(ones * 100 / (4096 * 8)));
    q = (rd + BUF_SIZE - 16) % BUF_SIZE;
    for (int i = 0; i < 16; i++) {
        n += snprintf(s + n, sizeof s - n, "%02X", rxbuf[q]);
        if (++q == BUF_SIZE)
            q = 0;
    }
    s[n++] = '\r';
    s[n++] = '\n';
    say(s, n);
    /* 诊断：寄存器快照 */
    n = snprintf(s, sizeof s, "  reg SR=%08lX CR1=%08lX CR2=%08lX CFG1=%08lX CFG2=%08lX DMA_CR=%08lX NDTR=%lu MUX=%08lX LISR=%08lX D2CCIP1R=%08lX\r\n",
                 (unsigned long)RX_INST->SR, (unsigned long)RX_INST->CR1, (unsigned long)RX_INST->CR2,
                 (unsigned long)RX_INST->CFG1, (unsigned long)RX_INST->CFG2,
                 (unsigned long)DMA1_Stream0->CR, (unsigned long)DMA1_Stream0->NDTR,
                 (unsigned long)DMAMUX1_Channel0->CCR, (unsigned long)DMA1->LISR, (unsigned long)RCC->D2CCIP1R);
    say(s, n);
}

int main(void)
{
    SCB_EnableICache();
    SCB_EnableDCache();                  /* rxbuf 读取靠缓存加速；处理前按范围失效 */
    HAL_Init();
    SystemClock_Config();

    beep3();
    uart_init();
    {
        char b[96];
        int k = snprintf(b, sizeof b, "\r\nrx2w start: %s slave mode1, expect 1618 B/pass\r\n", RX_NAME);
        say(b, k);
    }
    spi_start();

    uint32_t last_act = HAL_GetTick(), last_rep = last_act;
    uint64_t rep_bytes = 0;
    uint32_t nrep = 0;
    for (;;) {
        uint32_t now = HAL_GetTick();
        uint32_t wr = BUF_SIZE - __HAL_DMA_GET_COUNTER(&hdma_rx);
        if (wr == BUF_SIZE)
            wr = 0;
        uint32_t avail = (wr + BUF_SIZE - rd) % BUF_SIZE;
        if (avail) {
            if (avail > BUF_SIZE * 3 / 4)
                lag++;                   /* 处理落后，接近被 DMA 覆盖 */
            last_act = now;
            total_all += avail;
            process(avail);
        } else if (now - last_act >= IDLE_MS && bytes) {
            /* 时钟停 ≥100 ms：复位 SPI+DMA，下一个脉冲起重新数位 */
            report(now, 0);
            spi_restart();
            rd = 0;
            bytes = mism = hib = 0;
            nfirst = pos = synced = nosync = 0;
            rep_bytes = 0;
            resets++;
        }

        if (RX_INST->SR & SPI_SR_OVR) {
            ovr++;
            RX_INST->IFCR = SPI_IFCR_OVRC;
        }
        if (DMA1->LISR & DMA_LISR_TEIF0) {
            dmate++;
            DMA1->LIFCR = DMA_LIFCR_CTEIF0;
        }

        if (now - last_rep >= 1000) {
            report(now, (bytes - rep_bytes) * 1000 / (now - last_rep));
            rep_bytes = bytes;
            last_rep = now;
            if (ROTATE && ++nrep % 3 == 0) { /* 诊断：轮换 SPI 模式（ROTATE=1 时） */
                spi_mode = (spi_mode + 1) & 3;
                spi_restart();
                rd = 0;
                bytes = mism = hib = 0;
                nfirst = pos = synced = nosync = 0;
                rep_bytes = 0;
            }
        }
    }
}
