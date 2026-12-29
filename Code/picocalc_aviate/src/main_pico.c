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
#include <string.h>

#define MAX_PACKS 8

static acp_pack packs[MAX_PACKS];
static int npacks;
static char aux_line[28];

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
        static uint8_t buf[ACP_MAX_BYTES];
        uint32_t len = 0;
        size_t name_len = strlen(names[i]);

        if (name_len < 5 || strcmp(names[i] + name_len - 4, ".ACP") != 0) {
            continue;
        }
        snprintf(path, sizeof(path), "AVIATE/%s", names[i]);
        if (av_fat_read(&dev, path, buf, sizeof(buf), &len, &err) == 0) {
            remember(buf, len);
        }
    }
    snprintf(aux_line, sizeof(aux_line), "SD %d", npacks);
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
    av_ui_run(packs, npacks, &io);
    return 0;
}
