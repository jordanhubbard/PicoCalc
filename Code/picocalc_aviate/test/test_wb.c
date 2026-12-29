#include "wb.h"
#include "ui.h"
#include "keys.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static wb_profile demo;
static char error[80];
static void near(double actual, double expected) {
    assert(fabs(actual - expected) < 1e-8);
}
static wb_load normal(void) {
    wb_load l = {0};
    l.station[0] = 180;
    l.station[1] = 150;
    l.station[3] = 20;
    l.ramp[0] = l.ramp[1] = 20;
    l.taxi[0] = l.taxi[1] = .5;
    l.trip[0] = l.trip[1] = 5;
    return l;
}
static void calculations(void) {
    wb_profile p = demo;
    wb_load l = normal();
    wb_result r;
    double f, a;
    assert(!wb_compute(&p, &l, &r, error, sizeof(error)));
    assert(!r.problems && r.path_ok);
    near(r.phase[0].weight, 2090);
    near(r.phase[0].moment, 85630);
    near(r.phase[1].weight, 2084);
    near(r.phase[2].weight, 2024);
    near(r.phase[3].weight, 1850);
    assert(wb_limits(&p, 2000, &f, &a));
    near(f, 35 + 50. / 450 * 6);
    near(a, 47.5);
    assert(!wb_limits(&p, 1499, &f, &a));
    p.maximum[2] = 2000;
    assert(!wb_compute(&p, &l, &r, error, sizeof(error)));
    assert(r.problems & WB_WEIGHT);
    p = demo;
    p.maximum[2] = -1;
    assert(!wb_compute(&p, &l, &r, error, sizeof(error)));
    assert(r.problems & WB_MISSING);
    p = demo;
    l.station[3] = 121;
    assert(!wb_compute(&p, &l, &r, error, sizeof(error)));
    assert(r.problems & WB_STATION);
    p.ngroups = 1;
    strcpy(p.groups[0].name, "Combined baggage");
    p.groups[0].members = 10;
    p.groups[0].maximum = 160;
    l.station[3] = 20;
    assert(!wb_compute(&p, &l, &r, error, sizeof(error)));
    assert(r.problems & WB_STATION);
    p = demo;
    l = normal();
    l.ramp[1] = 10;
    assert(!wb_compute(&p, &l, &r, error, sizeof(error)));
    assert(r.problems & WB_IMBALANCE);
    l.ramp[1] = 15 - 5e-10;
    assert(!wb_compute(&p, &l, &r, error, sizeof(error)));
    assert(r.problems & WB_IMBALANCE);
    l = normal();
    for (int i = 0; i < p.nenvelope; i++) {
        p.envelope[i].forward = 35;
        p.envelope[i].aft = 85630.0 / 2090.0 - 1e-10;
    }
    assert(!wb_compute(&p, &l, &r, error, sizeof(error)));
    assert(r.phase[WB_RAMP].problems & WB_CG);
    p = demo;
    l = normal();
    l.station[0] = 0;
    assert(!wb_compute(&p, &l, &r, error, sizeof(error)));
    assert(r.problems & WB_CREW);
    l = normal();
    l.trip[0] = 21;
    assert(wb_compute(&p, &l, &r, error, sizeof(error)) < 0);
    l = normal();
    l.ramp[0] = 21;
    assert(wb_compute(&p, &l, &r, error, sizeof(error)) < 0);
    l = normal();
    l.station[0] = NAN;
    assert(wb_compute(&p, &l, &r, error, sizeof(error)) < 0);
    l = normal();
    l.trip[0] = INFINITY;
    assert(wb_compute(&p, &l, &r, error, sizeof(error)) < 0);
    p = demo;
    p.nenvelope = 0;
    l = normal();
    assert(!wb_compute(&p, &l, &r, error, sizeof(error)));
    assert(r.problems & WB_MISSING);
    p = demo;
    p.empty_moment = -p.empty_moment;
    for (int i = 0; i < p.nstations; i++)
        p.stations[i].arm = -p.stations[i].arm;
    for (int i = 0; i < p.ntanks; i++)
        p.tanks[i].arm = -p.tanks[i].arm;
    for (int i = 0; i < p.nenvelope; i++) {
        double old = p.envelope[i].forward;
        p.envelope[i].forward = -p.envelope[i].aft;
        p.envelope[i].aft = -old;
    }
    assert(!wb_compute(&p, &l, &r, error, sizeof(error)));
    assert(!r.problems);
    near(r.phase[0].moment, -85630);
}
static void interior_violation(void) {
    wb_profile p = demo;
    wb_load l = {0};
    wb_result r;
    p.empty_weight = 90;
    p.empty_moment = 80;
    p.nstations = 1;
    p.ntanks = 1;
    p.nrules = 0;
    p.ngroups = 0;
    p.nenvelope = 2;
    p.stations[0].arm = 1;
    p.stations[0].maximum = 1000;
    l.station[0] = 10;
    p.tanks[0].capacity = 100;
    p.tanks[0].density = 1;
    p.tanks[0].arm = 3;
    p.envelope[0] = (wb_envelope_row){100, 0, 1};
    p.envelope[1] = (wb_envelope_row){200, 0, 2};
    for (int i = 0; i < WB_PHASES; i++)
        p.maximum[i] = 1000;
    p.not_applicable = 0;
    l.ramp[0] = 100;
    l.trip[0] = 100;
    assert(!wb_compute(&p, &l, &r, error, sizeof(error)));
    assert(!r.phase[0].problems && !r.phase[2].problems);
    assert(!r.path_ok);
    assert(r.problems & WB_CG);
    near(r.failure.weight, 150);
    near(r.failure.moment, 240);
    p.tanks[0].ncurve = 3;
    p.tanks[0].curve[0] = (wb_curve_row){0, 0};
    p.tanks[0].curve[1] = (wb_curve_row){50, 200};
    p.tanks[0].curve[2] = (wb_curve_row){100, 300};
    assert(!wb_compute(&p, &l, &r, error, sizeof(error)));
    assert(!r.path_ok);
}
static void worksheet_settings(void) {
    wb_profile p = demo;
    wb_load l;
    wb_result r;
    p.scope = WB_SCOPE_TAKEOFF | WB_SCOPE_POSITIVE_ARMS;
    p.editable_arms = p.missing_arms = 1;
    p.stations[0].maximum = -1;
    p.maximum[WB_LANDING] = p.maximum[WB_ZERO_FUEL] = -1;
    p.not_applicable = 0;
    p.oil = (wb_oil){1, 8, 12, 2, -10, 2, 8, 6};
    p.acro_maximum = 2000;
    p.default_station[0] = 180;
    p.default_station[1] = 150;
    p.default_station[3] = 20;
    p.default_fuel[0] = p.default_fuel[1] = 20;
    wb_load_init(&p, &l);
    assert(wb_compute(&p, &l, &r, error, sizeof(error)) < 0);
    l.arm_set |= 1;
    l.arm[0] = 0;
    assert(wb_compute(&p, &l, &r, error, sizeof(error)) < 0);
    l.arm[0] = 37;
    assert(!wb_compute(&p, &l, &r, error, sizeof(error)));
    assert(!r.problems && !r.path_checked);
    near(r.phase[WB_TAKEOFF].weight, 2098);
    near(r.phase[WB_TAKEOFF].moment, 85550);
    l.oil_qt = 9;
    assert(wb_compute(&p, &l, &r, error, sizeof(error)) < 0);
    l.oil_qt = 6;
    l.acrobatic = 1;
    assert(!wb_compute(&p, &l, &r, error, sizeof(error)));
    assert((r.problems & (WB_STATION | WB_WEIGHT)) == (WB_STATION | WB_WEIGHT));
    l.station[3] = 0;
    l.ramp[0] = l.ramp[1] = 10;
    assert(!wb_compute(&p, &l, &r, error, sizeof(error)));
    assert(!r.problems);
    l.acrobatic = 0;
    l.station[3] = 20;
    l.ramp[0] = l.ramp[1] = 20;
    p.oil = (wb_oil){1, 5, 0, 2, 32, 2, 8, 5};
    l.oil_qt = 2;
    assert(!wb_compute(&p, &l, &r, error, sizeof(error)));
    assert(!r.problems);
    near(r.phase[WB_TAKEOFF].weight, 2084);
    near(r.phase[WB_TAKEOFF].moment, 85438);
    l.trip[0] = 1;
    assert(wb_compute(&p, &l, &r, error, sizeof(error)) < 0);
}
typedef struct {
    const int *keys;
    size_t n, index;
    int graph, fit, empty, no_capture;
    av_screen last;
} scripted;
static int key(void *ctx) {
    scripted *s = ctx;
    assert(s->index < s->n);
    return s->keys[s->index++];
}
static void points(FILE *f, const av_pixel *p, int n) {
    fputc('[', f);
    for (int i = 0; i < n; i++)
        fprintf(f, "%s[%d,%d]", i ? "," : "", p[i].x, p[i].y);
    fputc(']', f);
}
static void capture(const av_screen *s) {
    const char *dir = getenv("AVIATE_WB_CAPTURE_DIR");
    char path[512];
    int tab = -1;
    FILE *f;
    const char *names[] = {"Aircraft",       "Setup",   "Your load",
                           "Fuel & mission", "Results", "CG envelope"};
    if (!dir)
        return;
    for (int i = 0; i < 6; i++)
        if (strstr(s->text[3], names[i]))
            tab = i;
    assert(tab >= 0);
    snprintf(path, sizeof(path), "%s/%d.json", dir, tab);
    f = fopen(path, "w");
    assert(f);
    fputs("{\"text\":[", f);
    for (int i = 0; i < AV_ROWS; i++) {
        if (i)
            fputc(',', f);
        fputc('"', f);
        for (int j = 0; j < AV_COLS; j++) {
            char c = s->text[i][j];
            if (c == '"' || c == '\\')
                fputc('\\', f);
            fputc(c, f);
        }
        fputc('"', f);
    }
    fputs("],\"style\":[", f);
    for (int i = 0; i < AV_ROWS; i++)
        fprintf(f, "%s%d", i ? "," : "", s->style[i]);
    fprintf(f, "],\"graph\":{\"enabled\":%d,\"phase_mask\":%d,\"envelope\":", s->graph.enabled,
            s->graph.phase_mask);
    points(f, s->graph.envelope, s->graph.nenvelope);
    fputs(",\"path\":", f);
    points(f, s->graph.path, s->graph.npath);
    fputs(",\"phase\":", f);
    points(f, s->graph.phase, 4);
    fprintf(f, ",\"has_failure\":%d,\"failure\":[%d,%d]}}\n", s->graph.has_failure,
            s->graph.failure.x, s->graph.failure.y);
    fclose(f);
}
static void paint(void *ctx, const av_screen *screen) {
    scripted *s = ctx;
    s->last = *screen;
    s->graph |= screen->graph.enabled;
    if (!s->no_capture)
        capture(screen);
    for (int i = 0; i < AV_ROWS; i++) {
        assert(strlen(screen->text[i]) == AV_COLS);
        if (strstr(screen->text[i], "NUMERIC FIT") || strstr(screen->text[i], "WITHIN TAKEOFF W&B"))
            s->fit = 1;
        if (strstr(screen->text[i], "No saved W&B"))
            s->empty = 1;
    }
}
static void ui(void) {
    const int empty[] = {AV_KEY_RIGHT, AV_KEY_ESC};
    scripted s = {.keys = empty, .n = sizeof(empty) / sizeof(empty[0])};
    av_io io = {.paint = paint, .wait_key = key, .ctx = &s};
    wb_ui_run(NULL, 0, &io);
    assert(s.empty && s.index == s.n);
    const int keys[] = {
        AV_KEY_RIGHT, AV_KEY_RIGHT, '1',          '8',          '0',          AV_KEY_ENTER,
        '1',          '5',          '0',          AV_KEY_ENTER, AV_KEY_ENTER, '2',
        '0',          AV_KEY_ENTER, AV_KEY_RIGHT, '2',          '0',          AV_KEY_ENTER,
        '0',          '.',          '5',          AV_KEY_ENTER, '5',          AV_KEY_ENTER,
        '2',          '0',          AV_KEY_ENTER, '0',          '.',          '5',
        AV_KEY_ENTER, '5',          AV_KEY_ENTER, AV_KEY_RIGHT, AV_KEY_RIGHT, AV_KEY_ESC};
    s = (scripted){.keys = keys, .n = sizeof(keys) / sizeof(keys[0])};
    wb_ui_run(&demo, 1, &io);
    assert(s.index == s.n && s.fit && s.graph);
    assert(s.last.graph.nenvelope == 6 && s.last.graph.npath == 65);
    for (int i = 0; i < s.last.graph.npath; i++) {
        assert(s.last.graph.path[i].x >= 40 && s.last.graph.path[i].x <= 304);
        assert(s.last.graph.path[i].y >= 84 && s.last.graph.path[i].y <= 228);
    }
    /* A fresh visit retains this tail's entered load until power off. */
    const int revisit[] = {AV_KEY_RIGHT, AV_KEY_RIGHT, AV_KEY_RIGHT, AV_KEY_RIGHT, AV_KEY_ESC};
    s = (scripted){.keys = revisit, .n = sizeof(revisit) / sizeof(revisit[0])};
    wb_ui_run(&demo, 1, &io);
    assert(s.fit);
}
static void worksheet_ui(void) {
    wb_profile p = demo;
    memset(p.fingerprint, 'a', 64);
    p.fingerprint[64] = 0;
    p.scope = WB_SCOPE_TAKEOFF | WB_SCOPE_POSITIVE_ARMS;
    p.editable_arms = p.missing_arms = 1;
    p.oil = (wb_oil){1, 8, 12, 2, -10, 2, 8, 6};
    p.acro_maximum = 2000;
    p.default_fuel[0] = p.default_fuel[1] = 10;
    const int keys[] = {AV_KEY_ENTER, '3',          '7',          AV_KEY_ENTER, '6',
                        AV_KEY_ENTER, '1',          AV_KEY_ENTER, AV_KEY_RIGHT, '1',
                        '8',          '0',          AV_KEY_ENTER, '1',          '5',
                        '0',          AV_KEY_ENTER, AV_KEY_RIGHT, AV_KEY_RIGHT, AV_KEY_RIGHT,
                        AV_KEY_ESC};
    scripted s = {.keys = keys, .n = sizeof(keys) / sizeof(keys[0]), .no_capture = 1};
    av_io io = {.paint = paint, .wait_key = key, .ctx = &s};
    wb_ui_run(&p, 1, &io);
    assert(s.fit && s.graph && s.index == s.n);
    assert(s.last.graph.npath == 1 && s.last.graph.phase_mask == (1 << WB_TAKEOFF));
    assert(strstr(s.last.text[22], "acrobatic"));
}
static void seat_preset_ui(void) {
    wb_profile p = demo;
    memset(p.fingerprint, 'b', 64);
    p.fingerprint[64] = 0;
    p.editable_arms = p.missing_arms = p.seat_arms = 1;
    p.forward_arm[0] = 13;
    p.aft_arm[0] = 16;
    assert(!wb_validate(&p, error, sizeof(error)));
    const int keys[] = {AV_KEY_ENTER, 'f', 'A', '1', '4', '.', '5', AV_KEY_ENTER, AV_KEY_ESC};
    scripted s = {.keys = keys, .n = sizeof(keys) / sizeof(keys[0]), .no_capture = 1};
    av_io io = {.paint = paint, .wait_key = key, .ctx = &s};
    wb_ui_run(&p, 1, &io);
    assert(s.index == s.n);
    assert(strstr(s.last.text[7], "14.500"));
    assert(strstr(s.last.text[11], "Forward 13.0  Aft 16.0"));
    const int forward[] = {AV_KEY_ENTER, 'F', AV_KEY_ESC};
    s = (scripted){.keys = forward, .n = sizeof(forward) / sizeof(forward[0]), .no_capture = 1};
    wb_ui_run(&p, 1, &io);
    assert(strstr(s.last.text[7], "13.000"));
    const int aft[] = {AV_KEY_ENTER, 'a', AV_KEY_ESC};
    s = (scripted){.keys = aft, .n = sizeof(aft) / sizeof(aft[0]), .no_capture = 1};
    wb_ui_run(&p, 1, &io);
    assert(strstr(s.last.text[7], "16.000"));
    p.aft_arm[0] = 12;
    assert(wb_validate(&p, error, sizeof(error)) < 0);
    p.aft_arm[0] = NAN;
    assert(wb_validate(&p, error, sizeof(error)) < 0);
}
int main(int argc, char **argv) {
    uint8_t bytes[WB_MAX_BYTES];
    size_t len;
    FILE *f;
    wb_profile p;
    int preview = argc == 3 && !strcmp(argv[1], "--preview");
    assert(argc == 2 || preview);
    f = fopen(argv[preview ? 2 : 1], "rb");
    assert(f);
    len = fread(bytes, 1, sizeof(bytes), f);
    fclose(f);
    assert(!wb_parse(&demo, bytes, len, error, sizeof(error)));
    if (preview) {
        const int keys[] = {AV_KEY_RIGHT, AV_KEY_RIGHT, AV_KEY_RIGHT,
                            AV_KEY_RIGHT, AV_KEY_RIGHT, AV_KEY_ESC};
        scripted s = {.keys = keys, .n = sizeof(keys) / sizeof(keys[0])};
        av_io io = {.paint = paint, .wait_key = key, .ctx = &s};
        wb_ui_run(&demo, 1, &io);
        puts("Captured saved-aircraft software screens");
        return 0;
    }
    for (size_t i = 0; i < len; i++)
        assert(wb_parse(&p, bytes, i, error, sizeof(error)) < 0);
    bytes[len - 1] ^= 1;
    assert(wb_parse(&p, bytes, len, error, sizeof(error)) < 0);
    bytes[len - 1] ^= 1;
    calculations();
    interior_violation();
    worksheet_settings();
    ui();
    worksheet_ui();
    seat_preset_ui();
    puts("W&B math, continuous path, parser and keyboard UI tests ok");
    return 0;
}
