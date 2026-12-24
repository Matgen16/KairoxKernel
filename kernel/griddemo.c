#include <stdint.h>
#include "griddemo.h"
#include "screen.h"
#include "tty.h"
#include "keyboard.h"
#include "kprintf.h"
#include "pit.h"

#define TARGET_FPS 30

static uint32_t rng_state = 0x12345678u;
static uint32_t rnd(void)
{

    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return rng_state;
}

static const uint32_t palette_cp[] = {
    'A','B','C','D','E','F','G','H','I','J','K','L','M','N','O','P','Q','R','S','T','U','V','W','X','Y','Z',
    'a','b','c','d','e','f','g','h','i','j','k','l','m','n','o','p','q','r','s','t','u','v','w','x','y','z',
    '0','1','2','3','4','5','6','7','8','9','#','%','&','@','*','+','=','?',
    0x2500,0x2502,0x250C,0x2510,0x2514,0x2518,0x251C,0x2524,0x252C,0x2534,0x253C,
    0x2550,0x2551,0x2554,0x2557,0x255A,0x255D,
    0x2591,0x2592,0x2593,0x2588,0x2580,0x2584,0x258C,0x2590,
    0x2581,0x2582,0x2583,0x2585,0x2586,0x2587,0x258F,0x258E,0x258D,
    0x2596,0x2597,0x2598,0x259D,0x259A,0x259E,
    0x00E9,
};
#define N_CP ((uint32_t)(sizeof palette_cp / sizeof palette_cp[0]))

static cell_t random_cell(void)
{
    uint32_t cp = palette_cp[rnd() % N_CP];

    uint32_t fg = 0x606060u | (rnd() & 0x9F9F9Fu);
    uint32_t bg = rnd() & 0x303030u;
    uint8_t style = 0;
    uint32_t s = rnd() % 16;
    if (s == 0) style = STYLE_BOLD;
    else if (s == 1) style = STYLE_UNDERLINE;
    else if (s == 2) style = STYLE_REVERSE;
    return cell_make(cp, fg, bg, style);
}

static inline uint64_t rdtsc(void)
{
    uint32_t lo, hi;
    __asm__ volatile ("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

void griddemo_run(int percent, int seconds)
{
    if (!screen_active()) {
        kprintf("griddemo: no framebuffer, nothing to draw on (VGA text mode)\n");
        return;
    }
    if (percent < 1) percent = 1;
    if (percent > 100) percent = 100;
    if (seconds < 1) seconds = 1;
    if (seconds > 60) seconds = 60;

    uint32_t cols = screen_cols(), rows = screen_rows();
    uint32_t total = cols * rows;
    uint32_t per_frame = total * (uint32_t)percent / 100;
    if (per_frame < 1) per_frame = 1;

    screen_set_cursor(-1, -1, 0);
    for (uint32_t r = 0; r < rows; r++)
        for (uint32_t c = 0; c < cols; c++)
            screen_put(r, c, random_cell());
    screen_present();

    uint32_t frame_ms = 1000 / TARGET_FPS;
    uint64_t start_ms = pit_get_millis();
    uint64_t end_ms = start_ms + (uint64_t)seconds * 1000;
    uint64_t deadline = start_ms;

    uint32_t frames = 0, missed = 0;
    uint64_t painted_total = 0;
    uint64_t present_cycles = 0;
    uint64_t t0 = rdtsc();

    key_event_t k;
    int aborted = 0;

    while (pit_get_millis() < end_ms) {
        while (keyboard_poll_event(&k)) {
            if (k.pressed && k.key == KEY_ESC) aborted = 1;
        }
        if (aborted) break;

        for (uint32_t i = 0; i < per_frame; i++) {
            screen_put(rnd() % rows, rnd() % cols, random_cell());
        }

        screen_puts(0, 0, " griddemo ", 0x000000, 0xFFFF55, 0);

        uint64_t p0 = rdtsc();
        painted_total += screen_present();
        present_cycles += rdtsc() - p0;
        frames++;

        deadline += frame_ms;
        uint64_t now = pit_get_millis();
        if (now > deadline) { missed++; deadline = now; }
        while (pit_get_millis() < deadline) __asm__ volatile ("sti; hlt");
    }

    uint64_t total_cycles = rdtsc() - t0;
    uint64_t elapsed_ms = pit_get_millis() - start_ms;
    if (elapsed_ms == 0) elapsed_ms = 1;

    tty_init();

    uint32_t fps_x10 = (uint32_t)((uint64_t)frames * 10000 / elapsed_ms);
    uint32_t avg_painted = frames ? (uint32_t)(painted_total / frames) : 0;
    uint32_t busy_permille = total_cycles ? (uint32_t)(present_cycles * 1000 / total_cycles) : 0;

    kprintf("griddemo: %dx%d grid, %d%% of cells rewritten per frame%s\n",
            (int)cols, (int)rows, percent, aborted ? " (stopped with ESC)" : "");
    kprintf("  %d frames in %d ms = %d.%d fps (target %d)\n",
            (int)frames, (int)elapsed_ms, (int)(fps_x10 / 10), (int)(fps_x10 % 10), TARGET_FPS);
    kprintf("  %d cells painted per frame on average (%d%% of the screen)\n",
            (int)avg_painted, (int)(avg_painted * 100 / total));
    kprintf("  presenting took %d.%d%% of the CPU, %d frame(s) missed their slot\n",
            (int)(busy_permille / 10), (int)(busy_permille % 10), (int)missed);
}
