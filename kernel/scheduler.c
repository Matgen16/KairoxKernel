#include "scheduler.h"
#include "win.h"
#include "pit.h"
#include "kprintf.h"
#include "vmm.h"
#include "tss.h"
#include <stddef.h>

#define TASK_STACK_SIZE 16384
#define KERNEL_CS       0x08
#define KERNEL_DS       0x10
#define INITIAL_RFLAGS  0x202

#define TASK_KERNEL_STACK_SIZE 4096

#define UID_KERNEL 0

typedef enum {
    TASK_UNUSED = 0,
    TASK_READY,
    TASK_RUNNING,
    TASK_BLOCKED
} task_state_t;

typedef struct {
    uint64_t r15, r14, r13, r12, r11, r10, r9, r8;
    uint64_t rbp, rdi, rsi, rdx, rcx, rbx, rax;
    uint64_t rip, cs, rflags, rsp, ss;
} task_frame_t;

typedef struct {
    uint64_t rsp;
    address_space_t space;
    task_state_t state;
    const char *name;
    int uid;
    fd_entry_t fds[MAX_FDS];
    uint8_t stack[TASK_STACK_SIZE] __attribute__((aligned(16)));

    uint8_t kernel_stack[TASK_KERNEL_STACK_SIZE] __attribute__((aligned(16)));
} task_t;

static task_t tasks[MAX_TASKS];
static int num_tasks = 0;
static int current_task = -1;
static volatile int scheduler_active = 0;

void scheduler_init(void)
{
    for (int i = 0; i < MAX_TASKS; i++) {
        tasks[i].state = TASK_UNUSED;
        tasks[i].name = "unnamed";
        tasks[i].rsp = 0;
        tasks[i].space = (address_space_t)0;
        tasks[i].uid = UID_KERNEL;
    }
    num_tasks = 0;
    current_task = -1;
    scheduler_active = 0;
}

int task_create(void (*entry)(void), const char *name)
{

    int idx = -1;
    for (int i = 0; i < num_tasks; i++) {
        if (tasks[i].state == TASK_UNUSED) {
            idx = i;
            break;
        }
    }

    if (idx < 0) {
        if (num_tasks >= MAX_TASKS) {
            return -1;
        }
        idx = num_tasks++;
    }

    address_space_t space = vmm_new_address_space();
    if (!space) {
        return -1;
    }

    task_t *t = &tasks[idx];
    t->name = name;
    t->state = TASK_READY;
    t->space = space;
    t->uid = UID_KERNEL;
    syscall_init_fd_table(t->fds);

    uint8_t *stack_top = t->stack + TASK_STACK_SIZE;
    uint64_t rsp = (uint64_t)(uintptr_t)stack_top - sizeof(task_frame_t);
    task_frame_t *frame = (task_frame_t *)(uintptr_t)rsp;

    uint64_t *words = (uint64_t *)frame;
    for (size_t i = 0; i < sizeof(task_frame_t) / sizeof(uint64_t); i++) {
        words[i] = 0;
    }

    frame->rip    = (uint64_t)(uintptr_t)entry;
    frame->cs     = KERNEL_CS;
    frame->rflags = INITIAL_RFLAGS;

    uint64_t *ret_slot = (uint64_t *)(uintptr_t)(stack_top - 8);
    *ret_slot = 0;
    frame->rsp    = (uint64_t)(uintptr_t)ret_slot;
    frame->ss     = KERNEL_DS;

    t->rsp = rsp;
    return idx;
}

void scheduler_start(void)
{
    scheduler_active = 1;

    for (;;) {
        __asm__ volatile ("hlt");
    }
}

static int pick_next(void)
{
    if (num_tasks == 0) {
        return -1;
    }

    int start = (current_task < 0) ? 0 : current_task;
    for (int i = 1; i <= num_tasks; i++) {
        int candidate = (start + i) % num_tasks;
        if (tasks[candidate].state == TASK_READY || tasks[candidate].state == TASK_RUNNING) {
            return candidate;
        }
    }
    return -1;
}

uint64_t schedule(uint64_t current_rsp)
{

    pit_handler();

    if (!scheduler_active || num_tasks == 0) {

        return current_rsp;
    }

    if (current_task >= 0 && tasks[current_task].state != TASK_UNUSED) {
        tasks[current_task].rsp = current_rsp;
        if (tasks[current_task].state == TASK_RUNNING) {
            tasks[current_task].state = TASK_READY;
        }
    }

    int next = pick_next();
    if (next < 0) {

        return current_rsp;
    }

    current_task = next;
    tasks[current_task].state = TASK_RUNNING;

    vmm_switch_address_space(tasks[current_task].space);

    tss_set_kernel_stack((uint64_t)(uintptr_t)(tasks[current_task].kernel_stack + TASK_KERNEL_STACK_SIZE));

    return tasks[current_task].rsp;
}

void task_yield(void)
{

    __asm__ volatile ("sti; hlt");
}

void task_exit(void)
{

    if (current_task >= 0 && tasks[current_task].state != TASK_UNUSED) {
        win_release_task(current_task);
    }

    if (current_task >= 0 && tasks[current_task].state != TASK_UNUSED) {

        vmm_free_address_space(tasks[current_task].space);
        tasks[current_task].space = (address_space_t)0;
        tasks[current_task].state = TASK_UNUSED;
    }

    for (;;) {
        __asm__ volatile ("sti; hlt");
    }
}

address_space_t scheduler_get_space(int id)
{
    if (id < 0 || id >= num_tasks) {
        return (address_space_t)0;
    }
    return tasks[id].space;
}

int scheduler_get_uid(int id)
{
    if (id < 0 || id >= num_tasks) {
        return -1;
    }
    return tasks[id].uid;
}

void scheduler_set_uid(int id, int uid)
{
    if (id < 0 || id >= num_tasks) {
        return;
    }
    tasks[id].uid = uid;
}

int scheduler_task_count(void)
{
    return num_tasks;
}

int scheduler_current_task_id(void)
{
    return current_task;
}

fd_entry_t *scheduler_current_fds(void)
{

    static fd_entry_t boot_fds[MAX_FDS];
    static int boot_fds_ready = 0;

    if (current_task < 0) {
        if (!boot_fds_ready) {
            syscall_init_fd_table(boot_fds);
            boot_fds_ready = 1;
        }
        return boot_fds;
    }
    return tasks[current_task].fds;
}

int scheduler_get_task(int index, task_info_t *out)
{
    if (index < 0 || index >= num_tasks) {
        return -1;
    }

    out->id = index;

    uint32_t i = 0;
    for (; i + 1 < TASK_NAME_MAX && tasks[index].name[i]; i++) {
        out->name[i] = tasks[index].name[i];
    }
    out->name[i] = '\0';

    switch (tasks[index].state) {
        case TASK_READY:   out->state = "READY";   break;
        case TASK_RUNNING: out->state = "RUNNING"; break;
        case TASK_BLOCKED: out->state = "BLOCKED"; break;
        default:           out->state = "UNUSED";  break;
    }

    return 0;
}
