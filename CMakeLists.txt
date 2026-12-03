cmake_minimum_required(VERSION 3.22)

set(CMAKE_C_STANDARD 11)
project(mc02 C ASM)

# HAL 驱动、CMSIS、hal_conf.h、system_stm32h7xx.c 只读引用 sources/CtrBoard-H7_ALL（不修改），供 rx2w 使用
set(REF ${CMAKE_SOURCE_DIR}/sources/CtrBoard-H7_ALL)
set(HAL ${REF}/Drivers/STM32H7xx_HAL_Driver/Src)
add_library(hal OBJECT
    ${REF}/Core/Src/system_stm32h7xx.c
    ${REF}/Core/Src/sysmem.c
    ${HAL}/stm32h7xx_hal.c
    ${HAL}/stm32h7xx_hal_cortex.c
    ${HAL}/stm32h7xx_hal_rcc.c
    ${HAL}/stm32h7xx_hal_rcc_ex.c
    ${HAL}/stm32h7xx_hal_pwr.c
    ${HAL}/stm32h7xx_hal_pwr_ex.c
    ${HAL}/stm32h7xx_hal_gpio.c
    ${HAL}/stm32h7xx_hal_dma.c
    ${HAL}/stm32h7xx_hal_dma_ex.c
    ${HAL}/stm32h7xx_hal_spi.c
    ${HAL}/stm32h7xx_hal_spi_ex.c
    ${HAL}/stm32h7xx_hal_uart.c
    ${HAL}/stm32h7xx_hal_uart_ex.c
)
target_compile_definitions(hal PUBLIC USE_HAL_DRIVER STM32H723xx)
target_include_directories(hal PUBLIC
    ${REF}/Core/Inc
    ${REF}/Drivers/STM32H7xx_HAL_Driver/Inc
    ${REF}/Drivers/CMSIS/Device/ST/STM32H7xx/Include
    ${REF}/Drivers/CMSIS/Include
)

# 每个子目录是一个独立程序，产物：build/<预设>/<名>.elf/.hex/.bin
add_executable(led led/main.c startup_stm32h723xx.s)

add_custom_command(TARGET led POST_BUILD
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:led>
    COMMAND ${CMAKE_OBJCOPY} -O ihex   $<TARGET_FILE:led> led.hex
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:led> led.bin
)

# USB DFU 下载（板子需先短接 P14 BOOT0 再上电）：cmake --build build/Debug --target flash_led
# 必须用 .app 内的真实路径，/usr/local/bin 软链接找不到器件数据库
set(STM32_PROGRAMMER_CLI
    "/Applications/STMicroelectronics/STM32Cube/STM32CubeProgrammer/STM32CubeProgrammer.app/Contents/Resources/bin/STM32_Programmer_CLI"
    CACHE FILEPATH "STM32CubeProgrammer CLI")
add_custom_target(flash_led
    COMMAND "${STM32_PROGRAMMER_CLI}" -c port=usb1 -w led.hex -v -s 0x08000000
    DEPENDS led
)


# rx2w：FPGA 两线输出接收联测（SPI1 从机 + DMA，统计走 USART1 921600）
add_executable(rx2w rx2w/main.c startup_stm32h723xx.s)
target_link_libraries(rx2w hal)
add_custom_command(TARGET rx2w POST_BUILD
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:rx2w>
    COMMAND ${CMAKE_OBJCOPY} -O ihex $<TARGET_FILE:rx2w> rx2w.hex
)
add_custom_target(flash_rx2w
    COMMAND "${STM32_PROGRAMMER_CLI}" -c port=usb1 -w rx2w.hex -v -s 0x08000000
    DEPENDS rx2w
)
