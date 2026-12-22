    .section .init, "ax", @progbits
    .globl _start
    .type _start, @function

    /* ベクタテーブル (mtvec = 0x0 | 3: 絶対アドレス方式)。
       エントリ 0 はリセット時に実行される命令、1〜31 は各割り込みのハンドラアドレス。
       IRQ 番号は CH32V30x の割り込みベクタ表に従う
       (EXTI4 = 26、DMA1_Channel5 = 31、TIM2 = 44、TIM4 = 46、USART1 = 53、USBHS = 85) */
_start:
    .option push
    .option norvc
    j reset_handler
    .option pop
    .rept 25
    .word trap_handler
    .endr
    .word EXTI4_IRQEntry
    .rept 4
    .word trap_handler
    .endr
    .word DMA1_Channel5_IRQEntry
    .rept 12
    .word trap_handler
    .endr
    .word TIM2_IRQEntry
    .rept 1
    .word trap_handler
    .endr
    .word TIM4_IRQEntry
    .rept 6
    .word trap_handler
    .endr
    .word USART1_IRQEntry
    .rept 31
    .word trap_handler
    .endr
    .word USBHS_IRQEntry

    /* 割り込みハンドラ本体は通常の C 関数 (interrupt 属性なし)。
       HPE (ハードウェア自動退避/復帰) が ra, t0-t6, a0-a7 の 16 本を退避するので、
       入口は呼び出しと mret だけにする。FPU レジスタは HPE が退避しないため、
       ハンドラ (呼び出し先を含む) では float/double を使わない */
    .macro IRQ_ENTRY name
    .weak \name\()_IRQHandler
    .set \name\()_IRQHandler, trap_handler
    .balign 4
\name\()_IRQEntry:
    call \name\()_IRQHandler
    mret
    .endm

    IRQ_ENTRY EXTI4
    IRQ_ENTRY DMA1_Channel5
    IRQ_ENTRY TIM2
    IRQ_ENTRY TIM4
    IRQ_ENTRY USART1
    IRQ_ENTRY USBHS

    .balign 4
reset_handler:
    .option push
    .option norelax
    la gp, __global_pointer$
    .option pop
    la sp, _estack

    /* FPU を有効化 (mstatus.FS = 11)。浮動小数点命令を使う前 (静的コンストラクタより前) に行う */
    li t0, 0x6000
    csrs mstatus, t0

    /* HPE を有効化 (INTSYSCR.HWSTKEN = 1)。割り込みのネストは使わない */
    li t0, 1
    csrw 0x804, t0

    /* .data を Flash から RAM へコピー */
    la a0, _sidata
    la a1, _sdata
    la a2, _edata
1:  bgeu a1, a2, 2f
    lw t0, 0(a0)
    sw t0, 0(a1)
    addi a0, a0, 4
    addi a1, a1, 4
    j 1b
2:
    /* .bss をゼロクリア */
    la a1, _sbss
    la a2, _ebss
3:  bgeu a1, a2, 4f
    sw zero, 0(a1)
    addi a1, a1, 4
    j 3b
4:
    /* 例外/未使用の割り込みは trap_handler で停止。割り込みはベクタ表 (絶対アドレス方式) で受ける */
    la t0, _start
    ori t0, t0, 3
    csrw mtvec, t0

    /* 静的コンストラクタ */
    la s0, __init_array_start
    la s1, __init_array_end
5:  bgeu s0, s1, 6f
    lw t0, 0(s0)
    jalr t0
    addi s0, s0, 4
    j 5b
6:
    /* グローバル割り込みを許可 (各割り込みの許可は PFIC 側) */
    csrsi mstatus, 8
    li a0, 0
    li a1, 0
    call main
7:  j 7b

    .balign 4
    .globl trap_handler
trap_handler:
    j trap_handler
