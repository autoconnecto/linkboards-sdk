cmake_minimum_required(VERSION 3.16)

# Standalone CMake library target for integrating Autoconnecto into an existing
# FreeRTOS + coreMQTT + mbedTLS firmware build (STM32Cube CMake, MCUXpresso, etc.)
add_library(autoconnecto_freertos STATIC
    ac_freertos_task.c
    ../core/autoconnecto_rtos.c
)

target_include_directories(autoconnecto_freertos PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../core
)

# Link against your project's FreeRTOS kernel and coreMQTT targets:
if(TARGET freertos_kernel)
    target_link_libraries(autoconnecto_freertos PUBLIC freertos_kernel)
endif()
if(TARGET coreMQTT)
    target_link_libraries(autoconnecto_freertos PUBLIC coreMQTT)
endif()
