/*
 * Entry point for the 32-bit Raspberry Pi firmware (kernel7.img).
 *
 * The GPU firmware starts core 0 at 0x8000 (Pi 2/3 firmware enters in HYP
 * mode); cores 1-3 stay parked in the firmware's spin loop. Should a loader
 * start them here anyway, they are parked with WFE.
 * SPDX-License-Identifier: Apache-2.0
 */
    .syntax unified
    .arch armv7-a
    .arch_extension virt
    .arch_extension sec
    .fpu neon-vfpv4

    .section .text.boot, "ax"
    .arm
    .global _start
_start:
    mrc     p15, 0, r0, c0, c0, 5       @ MPIDR
    ands    r0, r0, #3
    bne     park

    mrs     r0, cpsr                    @ HYP -> SVC (Pi 2/3 firmware enters in HYP)
    and     r1, r0, #0x1F
    cmp     r1, #0x1A
    bne     in_svc
    bic     r0, r0, #0x1F
    orr     r0, r0, #0xD3               @ SVC, IRQ + FIQ masked
    msr     spsr_hyp, r0
    adr     r0, in_svc
    msr     elr_hyp, r0
    eret

in_svc:
    cpsid   if
    ldr     sp, =__stack_top

    cps     #0x17                       @ abort mode: own stack for the fault reporter
    ldr     sp, =__exc_stack_top
    cps     #0x1B                       @ undefined-instruction mode
    ldr     sp, =__exc_stack_top
    cps     #0x13                       @ back to SVC

    mrc     p15, 0, r0, c1, c0, 2       @ CPACR: full access to CP10/CP11 (VFP/NEON)
    orr     r0, r0, #(0xF << 20)
    mcr     p15, 0, r0, c1, c0, 2
    isb
    mov     r0, #0x40000000             @ FPEXC.EN
    vmsr    fpexc, r0

    ldr     r0, =__bss_start            @ zero .bss (word stores: MMU still off)
    ldr     r1, =__bss_end
    mov     r2, #0
1:  cmp     r0, r1
    strlo   r2, [r0], #4
    blo     1b

    ldr     r0, =_vectors
    mcr     p15, 0, r0, c12, c0, 0      @ VBAR
    isb

    blx     rpi_main
2:  wfe
    b       2b

park:
    wfe
    b       park

/* ------------------------------------------------------------ vectors */
    .balign 32
    .global _vectors
_vectors:
    b       _start                      @ reset
    b       exc_undef
    b       exc_svc
    b       exc_pabort
    b       exc_dabort
    b       .                           @ unused
    b       exc_irq
    b       exc_fiq

exc_undef:  mov r0, #1
            b   exc_common
exc_svc:    mov r0, #2
            b   exc_common
exc_pabort: mov r0, #3
            b   exc_common
exc_dabort: mov r0, #4
            b   exc_common
exc_irq:    mov r0, #6
            b   exc_common
exc_fiq:    mov r0, #7
exc_common:
    mov     r1, lr
    mrs     r2, spsr
    ldr     sp, =__exc_stack_top
    blx     rpi_fatal_exception         @ prints the cause and halts; never returns
3:  wfe
    b       3b
