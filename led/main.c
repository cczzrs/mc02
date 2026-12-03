/**
 * LED 闪烁测试：板载 WS2812（LED3，DIN 接 PA7 = SPI6_MOSI，AF8）。
 * 不用 HAL，直接写寄存器；CPU 保持复位默认 HSI 64 MHz。开机蜂鸣器（PB15）响 3 声。
 * 参数对照 sources/CtrBoard-H7_ALL：
 *   PC15（POWER_5V）输出高电平
 *   SPI6 主机、仅发送、8 bit、CPHA 第 2 边沿；内核时钟 HSE 24 MHz /4 = 6 MHz
 *   0 码 0x60、1 码 0x78（1 字节 = 1 个 WS2812 位，1.33 us），GRB 顺序，再发 40 字节 0 复位
 * 实测踩过的两个坑：
 * 1. 必须先置 CR1.SSI 再写 CFG2.MASTER。顺序反了，写 CFG2 时 SSI=0 → 硬件判 MODF、
 *    自动清 MASTER，SPI 变从机，PA7 无输出（快照：CFG2 = 0x45020000，SR.MODF = 1）。
 * 2. 只用 MOSI 也必须把 PC12 配成 SPI6_SCK（AF5）。不配时主机发到最后一帧停住
 *    （SR.CTSIZE = 1，TXC = 0，EOT 永不置位），死等 EOT 卡住，灯只亮不灭。
 */
#include <stdint.h>

#define REG(addr) (*(volatile uint32_t *)(addr))

#define PWR_CSR1      REG(0x58024804)
#define PWR_CR3       REG(0x5802480C)

#define RCC_CR        REG(0x58024400)
#define RCC_D3CCIPR   REG(0x58024458)
#define RCC_AHB4ENR   REG(0x580244E0)
#define RCC_APB4ENR   REG(0x580244F4)

#define GPIOA_MODER   REG(0x58020000)
#define GPIOA_AFRL    REG(0x58020020)
#define GPIOB_MODER   REG(0x58020400)
#define GPIOB_ODR     REG(0x58020414)
#define GPIOC_MODER   REG(0x58020800)
#define GPIOC_BSRR    REG(0x58020818)
#define GPIOC_AFRH    REG(0x58020824)

#define SPI6_CR1      REG(0x58001400)
#define SPI6_CR2      REG(0x58001404)
#define SPI6_CFG1     REG(0x58001408)
#define SPI6_CFG2     REG(0x5800140C)
#define SPI6_SR       REG(0x58001414)
#define SPI6_IFCR     REG(0x58001418)
#define SPI6_TXDR8    (*(volatile uint8_t *)0x58001420)

#define SYST_CSR      REG(0xE000E010)
#define SYST_RVR      REG(0xE000E014)
#define SYST_CVR      REG(0xE000E018)
#define SCB_CPACR     REG(0xE000ED88)

/* startup 文件在 main 之前调用；工程按硬浮点编译，需先打开 FPU */
void SystemInit(void)
{
    SCB_CPACR |= 0xFu << 20;
}

/* SysTick 计 n 个周期（64 MHz） */
static void wait_ticks(uint32_t ticks, uint32_t n)
{
    SYST_RVR = ticks - 1;
    SYST_CVR = 0;
    SYST_CSR = 5;
    while (n--)
        while (!(SYST_CSR & (1u << 16)));
    SYST_CSR = 0;
}

static void delay_ms(uint32_t ms)
{
    wait_ticks(64000, ms);
}

static void beep3(void)
{
    for (int n = 0; n < 3; n++) {
        for (int i = 0; i < 400; i++) { /* 2 kHz × 100 ms */
            GPIOB_ODR ^= 1u << 15;
            wait_ticks(16000, 1);
        }
        GPIOB_ODR &= ~(1u << 15);
        delay_ms(150);
    }
}

static void board_init(void)
{
    /* LDO 供电并锁定，等 ACTVOSRDY（同 HAL_PWREx_ConfigSupply(PWR_LDO_SUPPLY)） */
    PWR_CR3 = (PWR_CR3 & ~7u) | (1u << 1);
    while (!(PWR_CSR1 & (1u << 13)));

    RCC_CR |= 1u << 16;                 /* HSEON（24 MHz 晶振 Y1） */
    while (!(RCC_CR & (1u << 17)));     /* HSERDY */
    RCC_D3CCIPR = (RCC_D3CCIPR & ~(7u << 28)) | (5u << 28); /* SPI6SEL = hse_ck */

    RCC_AHB4ENR |= (1u << 0) | (1u << 1) | (1u << 2); /* GPIOA/B/C */
    (void)RCC_AHB4ENR;
    RCC_APB4ENR |= 1u << 5;             /* SPI6 */
    (void)RCC_APB4ENR;

    GPIOC_BSRR  = 1u << 15;             /* PC15 POWER_5V 高电平 */
    GPIOC_MODER = (GPIOC_MODER & ~(3u << 30)) | (1u << 30);
    GPIOB_MODER = (GPIOB_MODER & ~(3u << 30)) | (1u << 30); /* PB15 蜂鸣器 */
    GPIOA_AFRL  = (GPIOA_AFRL  & ~(0xFu << 28)) | (8u << 28); /* PA7 AF8 */
    GPIOA_MODER = (GPIOA_MODER & ~(3u << 14)) | (2u << 14);
    /* PC12 = SPI6_SCK（AF5）：SCK 引脚不配，主机发到最后一帧停住（CTSIZE=1，EOT/TXC 不置位） */
    GPIOC_AFRH  = (GPIOC_AFRH  & ~(0xFu << 16)) | (5u << 16);
    GPIOC_MODER = (GPIOC_MODER & ~(3u << 24)) | (2u << 24);

    SPI6_CR1  = 1u << 12;               /* SSI：必须先于 MASTER 置位 */
    SPI6_CFG1 = (1u << 28) | (7u << 16) | 7u; /* MBR = /4，CRCSIZE 复位值 7，DSIZE = 8 bit */
    SPI6_CFG2 = (1u << 26)              /* SSM 软件 NSS */
              | (1u << 24)              /* CPHA = 第 2 边沿 */
              | (1u << 22)              /* MASTER */
              | (1u << 17);             /* COMM = 仅发送 */
}

/* 同 HAL_SPI_Transmit：设 TSIZE → SPE → CSTART → 填数据 → 等 EOT → 清标志 → 关 SPE */
static void spi6_send(const uint8_t *buf, uint16_t n)
{
    SPI6_CR2  = n;                      /* TSIZE */
    SPI6_CR1 |= 1u << 0;                /* SPE */
    SPI6_CR1 |= 1u << 9;                /* CSTART */
    for (uint16_t i = 0; i < n; i++) {
        while (!(SPI6_SR & (1u << 1))); /* TXP */
        SPI6_TXDR8 = buf[i];
    }
    while (!(SPI6_SR & (1u << 3)));     /* EOT（PC12 未配成 SCK 时永不置位） */
    SPI6_IFCR = 0x18;                   /* EOTC | TXTFC */
    SPI6_CR1 &= ~(1u << 0);             /* 关 SPE */
}

static void ws2812_set(uint8_t r, uint8_t g, uint8_t b)
{
    static const uint8_t reset_buf[40];
    uint8_t txbuf[24];
    uint32_t grb = ((uint32_t)g << 16) | ((uint32_t)r << 8) | b;
    for (int i = 0; i < 24; i++)
        txbuf[i] = (grb >> (23 - i)) & 1u ? 0x78 : 0x60;
    spi6_send(txbuf, 24);
    spi6_send(reset_buf, 40);
}

int main(void)
{
    board_init();
    beep3();
    for (;;) {
        ws2812_set(0, 32, 0); /* 绿，低亮度 */
        delay_ms(500);
        ws2812_set(0, 0, 0);
        delay_ms(500);
    }
}
