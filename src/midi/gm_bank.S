    .section .rodata.gm_bank, "a"
    .balign 4
    .global gm_bank
gm_bank:
    .incbin "gm_bank.bin"
    .balign 4
