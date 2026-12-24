#include <stdint.h>

#if !defined(__x86_64__) || defined(KAIROX_FORCE_STUB_IO)
#define IO_H
static inline void outb(uint16_t p, uint8_t v) { (void)p; (void)v; }
static inline uint8_t inb(uint16_t p) { (void)p; return 0; }
static inline void outw(uint16_t p, uint16_t v) { (void)p; (void)v; }
static inline uint16_t inw(uint16_t p) { (void)p; return 0; }
static inline void outl(uint16_t p, uint32_t v) { (void)p; (void)v; }
static inline uint32_t inl(uint16_t p) { (void)p; return 0; }
static inline void io_wait(void) {}
static inline void cpu_idle(void) {}
static inline uint64_t irq_save(void) { return 0; }
static inline void irq_restore(uint64_t f) { (void)f; }
#else
#include "io.h"
#endif

uint8_t fake_inb(uint16_t port);
void    fake_outb(uint16_t port, uint8_t v);

#define inb(p)        fake_inb(p)
#define outb(p, v)    fake_outb((p), (v))
#define io_wait()     ((void)0)
#define irq_save()    ((uint64_t)0)
#define irq_restore(f) ((void)(f))
