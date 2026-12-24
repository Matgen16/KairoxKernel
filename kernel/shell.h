#ifndef SHELL_H
#define SHELL_H

void shell_task(void);

void shell_exec(char *line);

int shell_run_program(const char *filename);

#endif
