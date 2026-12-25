set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR riscv32)

# develop.ps1 が導入した .tools 内のツールチェーンを、PATH 未設定でも見つける (IDE からの構成用)
get_filename_component(_ch32_tools_bin "${CMAKE_CURRENT_LIST_DIR}/../.tools/riscv-gcc/bin" ABSOLUTE)
if (EXISTS "${_ch32_tools_bin}")
    set(ENV{PATH} "${_ch32_tools_bin};$ENV{PATH}")
endif ()

# xPack riscv-none-elf-gcc / MounRiver Studio 付属 GCC など PATH 上のツールチェーンを使う
set(CH32_TOOLCHAIN_PREFIX "riscv-none-elf-" CACHE STRING "Toolchain prefix")

set(CMAKE_C_COMPILER   ${CH32_TOOLCHAIN_PREFIX}gcc)
set(CMAKE_CXX_COMPILER ${CH32_TOOLCHAIN_PREFIX}g++)
set(CMAKE_ASM_COMPILER ${CH32_TOOLCHAIN_PREFIX}gcc)
find_program(CH32_OBJCOPY ${CH32_TOOLCHAIN_PREFIX}objcopy)
find_program(CH32_SIZE ${CH32_TOOLCHAIN_PREFIX}size)
set(CMAKE_OBJCOPY      ${CH32_OBJCOPY} CACHE INTERNAL "")
set(CMAKE_SIZE         ${CH32_SIZE} CACHE INTERNAL "")

set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

# QingKe V4F。単精度 FPU を使う (hard-float)。FPU は起動時に mstatus.FS で有効にする (startup.S)。
# double は FPU が無いのでソフトウェア演算のまま。float に統一すると速い
set(CH32_ARCH_FLAGS "-march=rv32imafc_zicsr -mabi=ilp32f -msmall-data-limit=8")
set(CMAKE_C_FLAGS_INIT   "${CH32_ARCH_FLAGS} -ffunction-sections -fdata-sections")
set(CMAKE_CXX_FLAGS_INIT "${CH32_ARCH_FLAGS} -ffunction-sections -fdata-sections -fno-exceptions -fno-rtti")
set(CMAKE_ASM_FLAGS_INIT "${CH32_ARCH_FLAGS}")
