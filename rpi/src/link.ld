/*
 * CryptPass bare-metal kernel for Raspberry Pi (32-bit, kernel7.img).
 * The GPU firmware loads the image at 0x8000 and jumps to it on core 0.
 * SPDX-License-Identifier: Apache-2.0
 */
ENTRY(_start)

SECTIONS
{
    . = 0x8000;
    __image_start = .;
    .text : {
        KEEP(*(.text.boot))
        *(.text .text.*)
    }
    .rodata : ALIGN(8) { *(.rodata .rodata.*) }
    .ARM.extab : { *(.ARM.extab* .gnu.linkonce.armextab.*) }
    .ARM.exidx : {
        __exidx_start = .;
        *(.ARM.exidx* .gnu.linkonce.armexidx.*)
        __exidx_end = .;
    }
    .init_array : ALIGN(4) {
        __init_array_start = .;
        KEEP(*(SORT(.init_array.*)))
        KEEP(*(.init_array))
        __init_array_end = .;
    }
    .data : ALIGN(8) { *(.data .data.*) }
    __image_end = .;

    .bss (NOLOAD) : ALIGN(16) {
        __bss_start = .;
        *(.bss .bss.* COMMON)
        . = ALIGN(16);
        __bss_end = .;
    }

    /* Survives a watchdog reboot (not zeroed at start); see platform_rpi.c. */
    .noinit (NOLOAD) : ALIGN(16) { *(.noinit .noinit.*) }

    /* One 1 MiB MMU section mapped non-cacheable: mailbox buffers shared with the GPU. */
    .nocache (NOLOAD) : ALIGN(0x100000) {
        __nocache_start = .;
        *(.nocache .nocache.*)
        . = ALIGN(0x100000);
        __nocache_end = .;
    }

    .stack (NOLOAD) : ALIGN(16) {
        . += 0x100000;          /* SVC stack, 1 MiB */
        __stack_top = .;
        . += 0x4000;            /* abort / undefined-instruction stack */
        __exc_stack_top = .;
    }

    . = ALIGN(0x1000);
    __heap_start = .;           /* newlib heap grows up to the ARM memory limit */

    /DISCARD/ : { *(.comment) *(.note*) }
}
