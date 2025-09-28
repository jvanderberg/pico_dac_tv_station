# == DO NOT EDIT THE FOLLOWING LINES for the Raspberry Pi Pico VS Code Extension to work ==
if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.1.1)
set(toolchainVersion 14_2_Rel1)
set(picotoolVersion 2.1.1)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()
# ====================================================================================
set(PICO_BOARD pico2_w CACHE STRING "Board type")

cmake_minimum_required(VERSION 3.12)

# Import the Pico SDK (ensure the PICO_SDK_PATH environment variable is set)
include(pico_sdk_import.cmake)

# Set the project name and language
project(function_gen C CXX ASM)

# Initialize the Pico SDK
pico_sdk_init()

# Add the executable target from the stub main file
add_executable(function_gen
    src/main.c
)
pico_enable_stdio_usb(function_gen 1)
pico_enable_stdio_uart(function_gen 0)
# Link the Pico standard library
add_library(fonts src/fonts.c)
add_library(images src/images.c)
add_library(doompic src/doom.c)
target_link_libraries(function_gen fonts images doompic pico_stdlib pico_multicore hardware_pwm hardware_pio hardware_dma hardware_adc)

pico_generate_pio_header(function_gen ${CMAKE_CURRENT_LIST_DIR}/src/dac_high.pio OUTPUT_DIR ${CMAKE_CURRENT_LIST_DIR}/generated)

# Create additional outputs such as UF2 for flashing to the Pico
pico_add_extra_outputs(function_gen)

# Optional: auto-generate 4bpp C image(s) from PNG with the bundled encoder
option(GENERATE_IMAGES "Generate 4bpp C sources from PNG assets" OFF)
if(GENERATE_IMAGES)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    set(GEN_IMG_DIR ${CMAKE_CURRENT_BINARY_DIR}/generated_images)
    file(MAKE_DIRECTORY ${GEN_IMG_DIR})

    set(SRC_PNG ${CMAKE_CURRENT_LIST_DIR}/src/assets/sample_320x240.png)
    set(GEN_IMG_C ${GEN_IMG_DIR}/sample_320x240.c)

    add_custom_command(
        OUTPUT ${GEN_IMG_C}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${GEN_IMG_DIR}
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_LIST_DIR}/src/png_to_4bpp.py
                ${SRC_PNG} --out ${GEN_IMG_C} --var sample_320x240 --style 2d
        DEPENDS ${SRC_PNG} ${CMAKE_CURRENT_LIST_DIR}/src/png_to_4bpp.py
        COMMENT "Generating 4bpp C image from ${SRC_PNG}"
        VERBATIM
    )

    add_library(images_gen ${GEN_IMG_C})
    target_link_libraries(function_gen images_gen)
endif()
