#ifndef USERMODE_H
#define USERMODE_H

#include <stdint.h>

void enter_usermode(uint64_t entry, uint64_t user_stack_top);

#endif
