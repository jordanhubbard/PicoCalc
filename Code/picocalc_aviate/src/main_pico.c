#include "acp.h"
#include "board.h"
#include "demo_pack.h"
#include "fat.h"
#include "kbd_codes.h"
#include "keys.h"
#include "sd_spi.h"
#include "ui.h"

#include "hardware/clocks.h"
#include "hardware/gpio.h"
#include "i2ckbd.h"
#include "lcdspi.h"
#include "pico/stdlib.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_PACKS 8

static acp_pack packs[MAX_PACKS];
static int npacks;
static wb_profile wb_profiles[WB_PROFILES];
static int wb_count, wb_errors;
static char aux_line[28];

/* Existing stock driver primitive, with 24-bit RGB colors. */
extern void draw_rect_spi(int x1, int y1, int x2, int y2, int color);
static void plot_line(av_pixel a, av_pixel b, int color) {
    int x = a.x, y = a.y, dx = abs(b.x - a.x), sx = a.x < b.x ? 1 : -1, dy = -abs(b.y - a.y),
        sy = a.y < b.y ? 1 : -1, e = dx + dy;
    for (;;) {
        int e2;
        if (x >= 0 && x < 320 && y >= 0 && y < 320)
            draw_rect_spi(x, y, x, y, color);
        if (x == b.x && y == b.y)
            break;
        e2 = 2 * e;
        if (e2 >= dy) {
            e += dy;
            x += sx;
        }
        if (e2 <= dx) {
            e += dx;
            y += sy;
        }
    }
}
static void plot_graph(const av_graph *g) {
    int i, j;
    draw_rect_spi(0, 84, 319, 239, BLACK);
    /* Scanline shading needs no framebuffer. */
    for (j = 84; j <= 239; j++) {
        int intersections[64], n = 0;
        for (i = 0; i < g->nenvelope; i++) {
            av_pixel a = g->envelope[i], b = g->envelope[(i + 1) % g->nenvelope];
            if ((a.y <= j && j < b.y) || (b.y <= j && j < a.y))
                intersections[n++] = a.x + (j - a.y) * (b.x - a.x) / (b.y - a.y);
        }
        for (i = 1; i < n; i++) {
            int v = intersections[i], k = i;
            while (k && intersections[k - 1] > v) {
                intersections[k] = intersections[k - 1];
                k--;
            }
            intersections[k] = v;
        }
        for (i = 1; i < n; i += 2)
            draw_rect_spi(intersections[i - 1], j, intersections[i], j, RGB(12, 28, 48));
    }
    for (i = 0; i < g->nenvelope; i++)
        plot_line(g->envelope[i], g->envelope[(i + 1) % g->nenvelope], CERULEAN);
    for (i = 1; i < g->npath; i++)
        plot_line(g->path[i - 1], g->path[i], CYAN);
    for (i = 0; i < 4; i++) {
        if (!(g->phase_mask & (1 << i)))
            continue;
        av_pixel p = g->phase[i];
        int label_row = p.y / 12 + (i == 0 ? -2 : i == 2 ? 1 : 0);
        if (label_row < 7)
            label_row = 7;
        if (label_row > 19)
            label_row = 19;
        draw_rect_spi(p.x - 2, p.y - 2, p.x + 2, p.y + 2, i == 3 ? GRAY : WHITE);
        lcd_set_colors(i == 3 ? GRAY : WHITE, BLACK);
        lcd_set_cursor(p.x / 8 < 38 ? p.x / 8 + 1 : 38, label_row);
        lcd_putc(0, "RTLZ"[i]);
    }
    if (g->has_failure) {
        av_pixel a = {g->failure.x - 3, g->failure.y - 3}, b = {g->failure.x + 3, g->failure.y + 3};
        plot_line(a, b, ORANGE);
        a.y += 6;
        b.y -= 6;
        plot_line(a, b, ORANGE);
    }
}

static void plot_drawing(const av_drawing *d) {
    static const int ink[] = {GRAY, WHITE, CYAN, GREEN, ORANGE, CERULEAN};
    if (!d->nlines)
        return;
    draw_rect_spi(d->top_left.x, d->top_left.y, d->bottom_right.x, d->bottom_right.y, BLACK);
    for (int i = 0; i < d->nlines; i++)
        plot_line(d->lines[i].a, d->lines[i].b, ink[d->lines[i].ink]);
    for (int i = 0; i < d->nlabels; i++) {
        const av_graph_label *l = &d->labels[i];
        lcd_set_colors(ink[l->ink], BLACK);
        lcd_set_cursor(l->at.x / 8, l->at.y / 12);
        for (const char *c = l->text; *c; c++)
            lcd_putc(0, (uint8_t)*c);
    }
}

static int map_key(int c) {
    if (c < 0) {
        return AV_KEY_NONE;
    }
    switch (c) {
    case PC_KEY_ENTER:
        return AV_KEY_ENTER;
    case PC_KEY_ESC:
        return AV_KEY_ESC;
    case PC_KEY_BACKSPACE:
        return AV_KEY_BACKSPACE;
    case PC_KEY_UP:
        return AV_KEY_UP;
    case PC_KEY_DOWN:
        return AV_KEY_DOWN;
    case PC_KEY_LEFT:
        return AV_KEY_LEFT;
    case PC_KEY_RIGHT:
        return AV_KEY_RIGHT;
    case PC_KEY_F1:
        return AV_KEY_F1;
    case PC_KEY_F2:
        return AV_KEY_F2;
    case PC_KEY_F3:
        return AV_KEY_F3;
    default:
        if (c >= 32 && c < 127) {
            return c;
        }
        return AV_KEY_NONE;
    }
}

static int wait_key(void *ctx) {
    (void)ctx;
    for (;;) {
        int key = map_key(read_i2c_kbd());
        if (key != AV_KEY_NONE) {
            return key;
        }
    }
}

static void paint(void *ctx, const av_screen *screen) {
    int r;
    int c;

    (void)ctx;
    for (r = 0; r < AV_ROWS; r++) {
        switch (screen->style[r]) {
        case AV_STYLE_TITLE:
            lcd_set_colors(GOLD, BLACK);
            break;
        case AV_STYLE_WARN:
            lcd_set_colors(BLACK, ORANGE);
            break;
        case AV_STYLE_SEL:
            lcd_set_colors(BLACK, GOLD);
            break;
        case AV_STYLE_DIM:
            lcd_set_colors(GRAY, BLACK);
            break;
        case AV_STYLE_GOOD:
            lcd_set_colors(GREEN, BLACK);
            break;
        case AV_STYLE_WB:
            lcd_set_colors(WHITE, RGB(15, 50, 90));
            break;
        case AV_STYLE_WB_SEL:
            lcd_set_colors(WHITE, RGB(20, 78, 130));
            break;
        default:
            lcd_set_colors(WHITE, BLACK);
            break;
        }
        lcd_set_cursor(0, r);
        for (c = 0; c < AV_COLS; c++) {
            char ch = screen->text[r][c];
            lcd_putc(0, ch == 0 ? ' ' : (uint8_t)ch);
        }
    }
    if (screen->graph.enabled)
        plot_graph(&screen->graph);
    plot_drawing(&screen->drawing);
}

static int aux(void *ctx, char *buf, int n) {
    int raw = read_battery();
    int pct = -1;
    int charging = 0;

    (void)ctx;
    if (raw >= 0) {
        int hi = (raw >> 8) & 0xFF;
        charging = (hi & 0x80) ? 1 : 0;
        pct = hi & 0x7F;
    }
    if (pct >= 0) {
        snprintf(buf, (size_t)n, "%s %s%d%%", aux_line, charging ? "CHG" : "BAT", pct);
    } else {
        snprintf(buf, (size_t)n, "%s BAT --", aux_line);
    }
    return 1;
}

static int remember(const uint8_t *bytes, uint32_t len) {
    acp_pack parsed;
    char err[64];
    int i;

    if (acp_parse(&parsed, bytes, len, err, (int)sizeof(err)) != 0) {
        return -1;
    }
    for (i = 0; i < npacks; i++) {
        if (strcmp(packs[i].ident, parsed.ident) == 0) {
            packs[i] = parsed;
            return 0;
        }
    }
    if (npacks >= MAX_PACKS) {
        return -1;
    }
    packs[npacks++] = parsed;
    return 0;
}

static void load_sd(void) {
    av_blockdev dev;
    char names[32][13];
    int count = 0;
    int i;
    const char *err = NULL;

    snprintf(aux_line, sizeof(aux_line), "SD none");
    if (sd_init() != 0) {
        snprintf(aux_line, sizeof(aux_line), "SD off");
        return;
    }
    dev.read = sd_read;
    dev.ctx = NULL;
    if (av_fat_list(&dev, "AVIATE", names, 32, &count, &err) != 0) {
        snprintf(aux_line, sizeof(aux_line), "SD no AVIATE");
        return;
    }
    for (i = 0; i < count; i++) {
        char path[24];
        static uint8_t buf[WB_MAX_BYTES];
        uint32_t len = 0;
        size_t name_len = strlen(names[i]);

        int is_wb = name_len >= 5 && strcmp(names[i] + name_len - 4, ".WBP") == 0;
        if (name_len < 5 || (!is_wb && strcmp(names[i] + name_len - 4, ".ACP") != 0)) {
            continue;
        }
        snprintf(path, sizeof(path), "AVIATE/%s", names[i]);
        if (av_fat_read(&dev, path, buf, sizeof(buf), &len, &err) == 0) {
            if (is_wb) {
                char error[64];
                int j;
                if (wb_count >= WB_PROFILES ||
                    wb_parse(&wb_profiles[wb_count], buf, len, error, sizeof(error))) {
                    wb_errors++;
                    continue;
                }
                for (j = 0; j < wb_count; j++)
                    if (!strcmp(wb_profiles[j].registration, wb_profiles[wb_count].registration))
                        break;
                if (j < wb_count) {
                    wb_errors++;
                    continue;
                }
                wb_count++;
            } else
                remember(buf, len);
        } else if (is_wb) {
            wb_errors++;
        }
    }
    snprintf(aux_line, sizeof(aux_line), "SD %d WB %d%s", npacks, wb_count,
             wb_errors ? " ERR" : "");
}

int main(void) {
    av_io io;
    char err[64];

    set_sys_clock_khz(133000, true);
    stdio_init_all();
    init_i2c_kbd();
    lcd_init();
    lcd_set_colors(WHITE, BLACK);
    lcd_clear();
    lcd_print_string("AVIATE\n");
    set_kbd_backlight(40);

    gpio_init(AVIATE_LED);
    gpio_set_dir(AVIATE_LED, GPIO_OUT);
    gpio_put(AVIATE_LED, 1);

    if (acp_parse(&packs[0], aviate_demo_pack, aviate_demo_pack_len, err, (int)sizeof(err)) == 0) {
        npacks = 1;
    }
    load_sd();

    io.paint = paint;
    io.wait_key = wait_key;
    io.aux = aux;
    io.ctx = NULL;
    av_ui_run(packs, npacks, wb_profiles, wb_count, &io);
    return 0;
}
