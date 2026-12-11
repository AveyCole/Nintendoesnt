    .section .rodata
    .balign 32
    .globl embedded_nintendont_dol
    .globl embedded_nintendont_dol_end
embedded_nintendont_dol:
    .incbin "build/core_loader.dol"
embedded_nintendont_dol_end:
