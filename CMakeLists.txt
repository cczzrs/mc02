cmake_minimum_required(VERSION 3.22)

set(CMAKE_C_STANDARD 11)
project(mc02 C ASM)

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

