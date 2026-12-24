#ifndef LOADER_H
#define LOADER_H

#define PROGRAM_LOAD_ADDR   0x0000000010000000ULL
#define PROGRAM_STACK_BASE  0x0000000010800000ULL

int program_load(const char *filename);

void program_task_entry(void);

#endif
