#include "ui.h"
#include "keys.h"
#include "wind_graph.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void geometry(void) {
    av_screen s = {0};
    /* Independent shared-SDK vector: TAS100/course000/wind090@20.
     * Heading 011.537, GS97.980. Air points right of north; wind moves left. */
    assert(!av_wind_triangle_graph(&s, 100, 0, 90, 20));
    assert(s.drawing.nlines == 57);
    av_stroke ground = s.drawing.lines[48], air = s.drawing.lines[51], wind = s.drawing.lines[54];
    assert(ground.b.x == 104 && ground.b.y < 144);
    assert(air.b.x > 104 && air.b.y == ground.b.y);
    assert(wind.a.x == air.b.x && wind.b.x == ground.b.x);
    assert(wind.a.y == wind.b.y && wind.ink == AV_INK_WIND);
    for (int course = 0; course < 360; course += 30)
        for (int from = 0; from < 360; from += 30) {
            assert(!av_wind_triangle_graph(&s, 100, course, from, 20));
            for (int mode = 0; mode < 2; mode++) {
                if (mode)
                    assert(!av_crosswind_graph(&s, course, from, 20));
                assert(s.drawing.nlines < AV_DRAW_LINES);
                assert(s.drawing.nlabels == 4);
                for (int i = 0; i < s.drawing.nlines; i++) {
                    av_stroke l = s.drawing.lines[i];
                    assert(l.a.x >= 48 && l.a.x <= 160 && l.b.x >= 48 && l.b.x <= 160);
                    assert(l.a.y >= 88 && l.a.y <= 200 && l.b.y >= 88 && l.b.y <= 200);
                }
            }
        }
    assert(!av_crosswind_graph(&s, 0, 90, 20));
    wind = s.drawing.lines[s.drawing.nlines - 3];
    assert(wind.a.x > wind.b.x && wind.a.y == wind.b.y);
    assert(!av_crosswind_graph(&s, 360, 0, 0));
    for (int i = 0; i < s.drawing.nlines; i++)
        assert(s.drawing.lines[i].ink != AV_INK_WIND);
    assert(av_wind_triangle_graph(&s, 50, 0, 90, 100));
    assert(!s.drawing.nlines);
    assert(av_wind_triangle_graph(&s, 100, 0, 0, 150));
    assert(!s.drawing.nlines);
    assert(!av_wind_triangle_graph(&s, 1e-308, 0, 90, 0));
    assert(!av_crosswind_graph(&s, 0, 90, 1e-308));
    assert(av_wind_triangle_graph(&s, NAN, 0, 0, 10));
    assert(av_crosswind_graph(&s, INFINITY, 0, 10));
    assert(av_crosswind_graph(&s, 0, 0, -1));
}

typedef struct {
    const int *keys;
    size_t n, i;
    int wind_seen, cross_seen, invalid_seen, tail_seen;
} script;
static void capture(const av_screen *s, const char *name) {
    const char *dir = getenv("AVIATE_E6B_CAPTURE_DIR");
    if (!dir)
        return;
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.json", dir, name);
    FILE *f = fopen(path, "w");
    assert(f);
    fputs("{\"text\":[", f);
    for (int r = 0; r < AV_ROWS; r++) {
        fprintf(f, "%s\"", r ? "," : "");
        for (int c = 0; c < AV_COLS; c++) {
            if (s->text[r][c] == '"' || s->text[r][c] == '\\')
                fputc('\\', f);
            fputc(s->text[r][c], f);
        }
        fputc('"', f);
    }
    fputs("],\"style\":[", f);
    for (int r = 0; r < AV_ROWS; r++)
        fprintf(f, "%s%d", r ? "," : "", s->style[r]);
    const av_drawing *d = &s->drawing;
    fprintf(f, "],\"graph\":{\"enabled\":0},\"drawing\":{\"bounds\":[%d,%d,%d,%d],\"lines\":[",
            d->top_left.x, d->top_left.y, d->bottom_right.x, d->bottom_right.y);
    for (int i = 0; i < d->nlines; i++) {
        av_stroke l = d->lines[i];
        fprintf(f, "%s[%d,%d,%d,%d,%d]", i ? "," : "", l.a.x, l.a.y, l.b.x, l.b.y, l.ink);
    }
    fputs("],\"labels\":[", f);
    for (int i = 0; i < d->nlabels; i++) {
        av_graph_label l = d->labels[i];
        fprintf(f, "%s[%d,%d,%d,\"%s\"]", i ? "," : "", l.at.x, l.at.y, l.ink, l.text);
    }
    fputs("]}}\n", f);
    fclose(f);
}
static void paint(void *ctx, const av_screen *s) {
    script *p = ctx;
    if (strstr(s->text[0], "HDG/GS")) {
        if (s->drawing.nlines) {
            p->wind_seen = 1;
            assert(strstr(s->text[3], "HDG 082") && strstr(s->text[3], "84.9 kt"));
            capture(s, "wind");
        } else if (strstr(s->text[3], "CHECK INPUTS")) {
            p->invalid_seen = 1;
            capture(s, "invalid");
        }
    }
    if (strstr(s->text[0], "XWIND") && s->drawing.nlines) {
        int first = !p->cross_seen;
        p->cross_seen = 1;
        if (strstr(s->text[3], "TAILWIND")) {
            p->tail_seen = 1;
            capture(s, "tailwind");
        } else if (first) {
            capture(s, "crosswind");
        }
    }
    if (s->drawing.nlines)
        assert(strstr(s->text[18], "FROM"));
}
static int key(void *ctx) {
    script *p = ctx;
    assert(p->i < p->n);
    return p->keys[p->i++];
}
static void ui(void) {
    const int keys[] = {AV_KEY_RIGHT, AV_KEY_RIGHT, AV_KEY_RIGHT, AV_KEY_RIGHT, AV_KEY_ENTER,
                        '9',          '0',          AV_KEY_ENTER, AV_KEY_ESC,   'q'};
    script p = {.keys = keys, .n = sizeof(keys) / sizeof(keys[0])};
    av_io io = {.paint = paint, .wait_key = key, .ctx = &p};
    av_ui_run(NULL, 0, NULL, 0, &io);
    assert(p.i == p.n && p.wind_seen && p.cross_seen && p.tail_seen);
    const int invalid[] = {'0', AV_KEY_ENTER, AV_KEY_ESC, 'q'};
    p = (script){.keys = invalid, .n = sizeof(invalid) / sizeof(invalid[0])};
    av_ui_run(NULL, 0, NULL, 0, &io);
    assert(p.invalid_seen);
}
int main(void) {
    geometry();
    ui();
    puts("E6B vector geometry, wind direction, invalid inputs and keyboard UI tests ok");
    return 0;
}
