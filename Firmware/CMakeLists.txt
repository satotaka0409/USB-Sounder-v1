cmake_minimum_required(VERSION 3.20)

# ツールチェーン指定は project() より前に必要（プリセットでも指定）
if (NOT CMAKE_TOOLCHAIN_FILE)
    set(CMAKE_TOOLCHAIN_FILE ${CMAKE_CURRENT_LIST_DIR}/cmake/ch32v307.cmake)
endif ()

# VERSION ファイルを唯一のバージョン元とする
file(STRINGS ${CMAKE_CURRENT_LIST_DIR}/VERSION USB_SOUNDER_FW_VERSION LIMIT_COUNT 1)

project(usb_sounder_fw VERSION ${USB_SOUNDER_FW_VERSION} LANGUAGES C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# リリース識別用の git 情報（取得できない場合は unknown）
find_package(Git QUIET)
set(USB_SOUNDER_FW_GIT_HASH "unknown")
if (GIT_FOUND)
    execute_process(
        COMMAND ${GIT_EXECUTABLE} describe --always --dirty
        WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}
        OUTPUT_VARIABLE _hash
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET)
    if (_hash)
        set(USB_SOUNDER_FW_GIT_HASH ${_hash})
    endif ()
endif ()
configure_file(src/version.h.in ${CMAKE_CURRENT_BINARY_DIR}/generated/version.h @ONLY)

# 基本初期化（クロック・UART・LED）。本体とテストで共用
add_library(usb_sounder_board STATIC src/board.cpp src/io/uart.cpp src/startup.S)
target_include_directories(usb_sounder_board PUBLIC src ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_compile_options(usb_sounder_board PRIVATE -Wall -Wextra)

# 実行ファイル共通設定: リンカスクリプト・.bin/.hex 生成
function(usb_sounder_add_firmware name)
    add_executable(${name} ${ARGN})
    target_compile_options(${name} PRIVATE -Wall -Wextra)
    target_link_libraries(${name} PRIVATE usb_sounder_board)
    target_link_options(${name} PRIVATE
        -T${CMAKE_SOURCE_DIR}/ld/ch32v307.ld
        -nostartfiles --specs=nano.specs
        -Wl,--gc-sections -Wl,--no-warn-rwx-segments -Wl,-Map=${name}.map)
    set_target_properties(${name} PROPERTIES SUFFIX ".elf"
        LINK_DEPENDS ${CMAKE_SOURCE_DIR}/ld/ch32v307.ld)
    add_custom_command(TARGET ${name} POST_BUILD
        COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${name}> $<TARGET_FILE_DIR:${name}>/${name}.bin
        COMMAND ${CMAKE_OBJCOPY} -O ihex $<TARGET_FILE:${name}> $<TARGET_FILE_DIR:${name}>/${name}.hex
        COMMAND ${CMAKE_SIZE} $<TARGET_FILE:${name}>
        VERBATIM)
endfunction()

usb_sounder_add_firmware(usb_sounder_fw src/main.cpp)

add_library(usb_sounder_chips STATIC
    src/io/i2c_master.cpp
    src/io/spi1.cpp
    src/io/i2s_in.cpp
    src/io/i2s_out.cpp
    src/io/usb_hs.cpp
    src/io/ch32v307.cpp
    src/io/sd_detect.cpp
    src/chips/chips.cpp
    src/chips/tac5212.cpp
    src/chips/mcp4651.cpp
    src/chips/ssd1306.cpp
    src/chips/w25q16.cpp
    src/chips/sd_card.cpp
    src/chips/ws2812.cpp
    src/display/display.cpp
    src/display/font.cpp
    src/display/print_string.cpp
    src/display/scroll_text.cpp
    src/file_sys/sd_block_device.cpp
    src/file_sys/fat32.cpp
    src/file_sys/track_list.cpp
    src/sound/sound.cpp
    src/sound/usb_capture.cpp
    src/sound/usb_playback.cpp
    src/labo/signal_generator.cpp
    src/usb/usb_device.cpp
    src/usb/usb_audio.cpp
    src/usb/usb_update_link.cpp
    src/decode/arena.cpp
    src/game/game_bundle.cpp
    src/game/game_host.cpp
    src/io/buttons.cpp
    src/sound/tone_synth.cpp
    src/app/boot_request.cpp
    src/app/all_buttons_reset.cpp
    src/app/game_mode.cpp
    src/app/menu.cpp
    src/app/sd_player_mode.cpp
    src/app/dac_adc_mode.cpp
    src/app/usb_update_service.cpp
    src/app/bypass_mode.cpp
    src/app/flash_mode.cpp
    src/flash_store/flash_store.cpp
    src/flash_store/settings_log.cpp
    src/flash_store/self_update.cpp
    src/flash_store/stream_writer.cpp
    src/decode/mp3_decoder.cpp
    src/decode/flac_decoder.cpp
    src/decode/wav_decoder.cpp
    src/decode/minimp3_impl.c
    src/decode/dr_flac_impl.c)
target_include_directories(usb_sounder_chips PUBLIC src src/chips PRIVATE third_party/minimp3 third_party/dr_flac)
# デコーダ設定: ヒープ・ファイル I/O・Ogg・CRC・SIMD を使わない。MP3 は 24bit 出力のため float
target_compile_definitions(usb_sounder_chips PRIVATE
    DR_FLAC_NO_STDIO DR_FLAC_NO_OGG DR_FLAC_NO_CRC DR_FLAC_NO_SIMD DR_FLAC_BUFFER_SIZE=2048
    MINIMP3_FLOAT_OUTPUT MINIMP3_NO_SIMD)
target_link_libraries(usb_sounder_chips PUBLIC usb_sounder_board)
target_compile_options(usb_sounder_chips PRIVATE -Wall -Wextra)
target_link_libraries(usb_sounder_fw PRIVATE usb_sounder_chips)

# リリース成果物: usb_sounder_fw-<version>.bin
add_custom_command(TARGET usb_sounder_fw POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy
        $<TARGET_FILE_DIR:usb_sounder_fw>/usb_sounder_fw.bin
        $<TARGET_FILE_DIR:usb_sounder_fw>/usb_sounder_fw-${PROJECT_VERSION}.bin
    VERBATIM)

option(USB_SOUNDER_BUILD_TESTS "Build sample/test programs under test/" ON)
if (USB_SOUNDER_BUILD_TESTS)
    add_subdirectory(test)
endif ()
