/**
 * XIAO ESP32S3 串口透传：USB CDC（Mac）⇄ UART（mc02 USART1）。
 * 接线：XIAO D6 = GPIO43（TX）→ mc02 PA10；XIAO D7 = GPIO44（RX）← mc02 PA09；GND ↔ GND；VCC 不接。
 * UART 参数编译时选：默认 115200 8E1（STM32 ROM 引导程序要求偶校验）；
 * -DMON 时 921600 8N1（读 rx2w 的统计输出）。USB 端波特率设置被忽略。
 */
#include <Arduino.h>

#ifdef MON
#define UART_BAUD 921600
#define UART_CFG  SERIAL_8N1
#else
#define UART_BAUD 115200
#define UART_CFG  SERIAL_8E1
#endif

static uint8_t buf[256];

void setup()
{
    Serial.begin(115200);
    Serial1.begin(UART_BAUD, UART_CFG, 44, 43); /* RX = GPIO44，TX = GPIO43 */
}

void loop()
{
    int n;
    while ((n = Serial.available()) > 0) {
        n = Serial.read(buf, n > (int)sizeof buf ? (int)sizeof buf : n);
        Serial1.write(buf, n);
    }
    while ((n = Serial1.available()) > 0) {
        n = Serial1.read(buf, n > (int)sizeof buf ? (int)sizeof buf : n);
        Serial.write(buf, n);
    }
}
