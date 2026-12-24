cmake_minimum_required(VERSION 3.22)

# Projeto separado da aplicacao. Requer arm-none-eabi-gcc no PATH e a pasta
# Drivers/ criada pelo Generate Code do CubeMX.
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR arm)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(CMAKE_C_COMPILER arm-none-eabi-gcc)
set(CMAKE_ASM_COMPILER arm-none-eabi-gcc)
set(CMAKE_EXECUTABLE_SUFFIX_C .elf)
set(CMAKE_EXECUTABLE_SUFFIX_ASM .elf)

project(PdmBoot_F722 C ASM)

set(protocol ${CMAKE_CURRENT_SOURCE_DIR}/../Core/App/BootProtocol)
set(cmsis ${CMAKE_CURRENT_SOURCE_DIR}/../Drivers/CMSIS)
set(linker ${CMAKE_CURRENT_SOURCE_DIR}/STM32F722_BOOT.ld)

add_executable(PdmBoot_F722
    startup.s
    main.c
    boot_info.c
    boot_update.c
    boot_flash_stm32f7.c
    boot_platform.c
    ${protocol}/boot_crc.c
    ${protocol}/boot_frame.c
    ${protocol}/boot_receiver.c)
target_include_directories(PdmBoot_F722 PRIVATE . ${protocol})
target_include_directories(PdmBoot_F722 SYSTEM PRIVATE
    ${cmsis}/Include ${cmsis}/Device/ST/STM32F7xx/Include)
target_compile_definitions(PdmBoot_F722 PRIVATE STM32F722xx)
target_compile_options(PdmBoot_F722 PRIVATE
    -mcpu=cortex-m7 -mthumb -mfloat-abi=soft
    $<$<COMPILE_LANGUAGE:C>:-std=c11 -Os -g3 -Wall -Wextra -ffreestanding -ffunction-sections -fdata-sections>)
target_link_options(PdmBoot_F722 PRIVATE
    -mcpu=cortex-m7 -mthumb -mfloat-abi=soft -nostartfiles
    LINKER:--gc-sections LINKER:-z,noexecstack
    LINKER:-T,${linker} LINKER:-Map=PdmBoot_F722.map)
set_property(TARGET PdmBoot_F722 APPEND PROPERTY LINK_DEPENDS ${linker})
add_custom_command(TARGET PdmBoot_F722 POST_BUILD
    COMMAND arm-none-eabi-objcopy -O binary $<TARGET_FILE:PdmBoot_F722> PdmBoot_F722.bin
    COMMAND arm-none-eabi-size $<TARGET_FILE:PdmBoot_F722>
    VERBATIM)
