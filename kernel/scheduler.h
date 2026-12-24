#ifndef SCHEDULER_H
#define SCHEDULER_H

#include <stdint.h>
#include "vmm.h"
#include "syscall.h"

#define MAX_TASKS 12

void scheduler_init(void);

int task_create(void (*entry)(void), const char *name);

void task_exit(void);

void scheduler_start(void);

uint64_t schedule(uint64_t current_rsp);

void task_yield(void);

address_space_t scheduler_get_space(int id);

int scheduler_get_uid(int id);
void scheduler_set_uid(int id, int uid);

int scheduler_current_task_id(void);

fd_entry_t *scheduler_current_fds(void);

#define TASK_NAME_MAX 16

typedef struct {
    int id;
    char name[TASK_NAME_MAX];
    const char *state;
} task_info_t;

int scheduler_task_count(void);

int scheduler_get_task(int index, task_info_t *out);

#endif
