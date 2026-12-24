#ifndef SYSCALL_H
#define SYSCALL_H

#include "isr.h"

#define SYS_EXIT  1
#define SYS_WRITE 2
#define SYS_READ  3
#define SYS_OPEN  4
#define SYS_CLOSE 5
#define SYS_UNLINK 6
#define SYS_SLEEP  7
#define SYS_READ_NB 8

#define SYS_FD_STDIN  0
#define SYS_FD_STDOUT 1
#define SYS_FD_STDERR 2

#define MAX_FDS 8

#include <stdint.h>
#include "sfs.h"

typedef struct {
    int in_use;
    int is_file;
    sfs_file_t file;
    uint32_t offset;
    int append;
} fd_entry_t;

#define SYS_OPEN_APPEND 0x1

#define SYS_GFX_INFO 9
#define SYS_GFX_BLIT 10

#define SYS_WIN_CREATE  11
#define SYS_WIN_PUT     12
#define SYS_WIN_FLUSH   13
#define SYS_WIN_TAG     14
#define SYS_WIN_SIZE    15
#define SYS_EVENT_WAIT  16
#define SYS_EVENT_POLL  17
#define SYS_WIN_CLOSE   18

void syscall_init_fd_table(fd_entry_t *fds);

void syscall_handler(isr_frame_t *frame);

#endif
