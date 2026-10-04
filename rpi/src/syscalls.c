/*
 * Minimal newlib support: heap (sbrk up to the ARM memory limit reported by
 * the firmware) and stdout/stderr to the UART. No file system, no processes.
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <stdint.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "rpi.h"

extern char __heap_start[];
static char *s_brk = __heap_start;
static char *s_heap_end;

void syscalls_set_heap_end(uintptr_t end)
{
    s_heap_end = (char *)end;
}

void *_sbrk(ptrdiff_t incr)
{
    if (!s_heap_end) s_heap_end = (char *)(uintptr_t)0x1F000000u; /* conservative until set */
    char *prev = s_brk;
    if (incr < 0 || s_brk + incr > s_heap_end) {
        errno = ENOMEM;
        return (void *)-1;
    }
    s_brk += incr;
    return prev;
}

int _write(int fd, const char *buf, int len)
{
    (void)fd;
    for (int i = 0; i < len; i++) {
        if (buf[i] == '\n') uart_putc('\r');
        uart_putc(buf[i]);
    }
    return len;
}

int _read(int fd, char *buf, int len)
{
    (void)fd;
    (void)buf;
    (void)len;
    return 0;
}

int _close(int fd)
{
    (void)fd;
    return -1;
}

int _lseek(int fd, int off, int whence)
{
    (void)fd;
    (void)off;
    (void)whence;
    return 0;
}

int _fstat(int fd, struct stat *st)
{
    (void)fd;
    st->st_mode = S_IFCHR;
    return 0;
}

int _isatty(int fd)
{
    (void)fd;
    return 1;
}

int _getpid(void)
{
    return 1;
}

int _kill(int pid, int sig)
{
    (void)pid;
    (void)sig;
    errno = EINVAL;
    return -1;
}

void _exit(int status)
{
    rpi_log("exit(%d)\n", status);
    for (;;) __asm__ volatile("wfe");
}
