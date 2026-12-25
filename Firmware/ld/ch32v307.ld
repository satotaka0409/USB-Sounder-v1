/* CH32V307RCT6: Flash 256KB @0x08000000 / SRAM 64KB @0x20000000 (工場出荷時の配分)
   オプションバイトで配分を変えた場合は FLASH_SIZE / RAM_SIZE を -Wl,--defsym で上書きする */
FLASH_SIZE = DEFINED(FLASH_SIZE) ? FLASH_SIZE : 256K;
RAM_SIZE   = DEFINED(RAM_SIZE)   ? RAM_SIZE   : 64K;

ENTRY(_start)

MEMORY
{
    /* リセット時は 0x00000000 (Flash のエイリアス) から実行されるため WCH 純正と同じくここに配置 */
    FLASH (rx)  : ORIGIN = 0x00000000, LENGTH = FLASH_SIZE
    RAM   (xrw) : ORIGIN = 0x20000000, LENGTH = RAM_SIZE
}

STACK_SIZE = 2K;

SECTIONS
{
    .text :
    {
        KEEP(*(.init))
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(4);
        __init_array_start = .;
        KEEP(*(.init_array))
        KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*)))
        __init_array_end = .;
        . = ALIGN(4);
    } > FLASH

    .eh_frame : { KEEP(*(.eh_frame*)) } > FLASH

    _sidata = LOADADDR(.data);

    .data : ALIGN(4)
    {
        _sdata = .;
        __global_pointer$ = . + 0x800;
        *(.sdata .sdata.* .data .data.*)
        . = ALIGN(4);
        *(.ramfunc .ramfunc.*)  /* 内蔵 Flash を書き換える関数 (self_update.cpp) は RAM から実行する */
        . = ALIGN(4);
        _edata = .;
    } > RAM AT > FLASH

    /* ソフトウェアリセットをまたいで残す領域 (起動要求など)。電源投入直後の値は不定 */
    .noinit (NOLOAD) : ALIGN(4)
    {
        *(.noinit .noinit.*)
    } > RAM

    .bss (NOLOAD) : ALIGN(4)
    {
        _sbss = .;
        *(.sbss .sbss.* .bss .bss.* COMMON)
        . = ALIGN(4);
        _ebss = .;
    } > RAM

    .heap (NOLOAD) : ALIGN(8)
    {
        _end = .;
        PROVIDE(end = .);
    } > RAM

    /* デコーダの Arena とゲームの固定ロード番地 (game::kRamBase) を兼ねる 40KB。スタックの直前 */
    ARENA_SIZE = 40K;
    .arena ORIGIN(RAM) + LENGTH(RAM) - STACK_SIZE - ARENA_SIZE (NOLOAD) :
    {
        _arena_start = .;
        *(.arena .arena.*)
        . = _arena_start + ARENA_SIZE;
    } > RAM

    ASSERT(_end <= _arena_start, "RAM: .data/.bss が .arena (40KB) と重なる")
    ASSERT(_arena_start == 0x20005800, "game::kRamBase (0x20005800) と .arena の先頭が一致しない")

    .stack ORIGIN(RAM) + LENGTH(RAM) - STACK_SIZE (NOLOAD) :
    {
        _stack_bottom = .;
        _estack = . + STACK_SIZE;
    } > RAM

    /DISCARD/ : { *(.note .note.* .comment) }
}
