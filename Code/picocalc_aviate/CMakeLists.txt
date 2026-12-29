cmake_minimum_required(VERSION 3.13)

set(AVIATE_PICOCALC_PATH "${CMAKE_CURRENT_LIST_DIR}/../" CACHE PATH "PicoCalc Code directory")
if(NOT EXISTS "${AVIATE_PICOCALC_PATH}/picocalc_helloworld/pico_sdk_import.cmake")
    set(AVIATE_PICOCALC_PATH "${CMAKE_CURRENT_LIST_DIR}/.deps/PicoCalc/Code")
endif()
include(${AVIATE_PICOCALC_PATH}/picocalc_helloworld/pico_sdk_import.cmake)

if (NOT PICO_BOARD)
    set(PICO_BOARD pico)
endif()

project(picocalc_aviate C CXX ASM)
set(CMAKE_C_STANDARD 11)

pico_sdk_init()

set(AVIATE_SOURCES
    src/main_pico.c
    src/e6b.c
    src/wind_graph.c
    src/acp.c
    src/plan.c
    src/fat.c
    src/ui.c
    src/wb.c
    src/wb_ui.c
    src/sd_spi.c
    src/demo_pack.c
)

add_subdirectory(${AVIATE_PICOCALC_PATH}/picocalc_helloworld/i2ckbd i2ckbd)
add_subdirectory(${AVIATE_PICOCALC_PATH}/picocalc_helloworld/lcdspi lcdspi)

# picocalc_aviate.uf2 is a normal image for the BOOTSEL drive.
# picocalc_aviate_sd.bin is linked at flash+200KB for the SD boot menu,
# which copies /firmware/*.bin to that offset and jumps to it.
function(aviate_executable name)
    add_executable(${name} ${AVIATE_SOURCES})
    # Use the complete 4 KB RP2040 scratch bank for the main stack.
    target_compile_definitions(${name} PRIVATE PICO_STACK_SIZE=0x1000)
    target_include_directories(${name} PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}/include
        ${AVIATE_PICOCALC_PATH}/picocalc_helloworld/i2ckbd
        ${AVIATE_PICOCALC_PATH}/picocalc_helloworld/lcdspi
    )
    target_link_libraries(${name}
        pico_stdlib
        hardware_spi
        hardware_i2c
        hardware_gpio
        hardware_clocks
        i2ckbd
        lcdspi
    )
    pico_enable_stdio_usb(${name} 0)
    pico_enable_stdio_uart(${name} 1)
    pico_add_extra_outputs(${name})
endfunction()

aviate_executable(picocalc_aviate)
aviate_executable(picocalc_aviate_sd)
pico_set_linker_script(picocalc_aviate_sd
    ${AVIATE_PICOCALC_PATH}/pico_multi_booter/memmap_default_rp2040.ld)
