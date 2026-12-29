#include "acp.h"
#include "demo_pack.h"
#include "e6b.h"
#include "keys.h"
#include "plan.h"
#include "ui.h"

#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#if defined(__unix__) || defined(__APPLE__)
#include <signal.h>
#include <sys/select.h>
#include <termios.h>
#define AVIATE_HAS_TTY 1
static struct termios saved_term;
static int raw_on;
#endif

static wb_profile wb_profiles[WB_PROFILES];
static int wb_count;

static const char *style_code(int style) {
    switch (style) {
    case AV_STYLE_TITLE:
        return "\033[1;33m";
    case AV_STYLE_WARN:
        return "\033[30;43m";
    case AV_STYLE_SEL:
        return "\033[30;46m";
    case AV_STYLE_DIM:
        return "\033[2m";
    case AV_STYLE_GOOD:
        return "\033[1;32m";
    case AV_STYLE_WB:
        return "\033[1;37;44m";
    case AV_STYLE_WB_SEL:
        return "\033[37;44m";
    default:
        return "\033[0m";
    }
}

static void paint_tty(void *ctx, const av_screen *screen) {
    int r;

    (void)ctx;
    fputs("\033[H", stdout);
    for (r = 0; r < AV_ROWS; r++) {
        fprintf(stdout, "%s%.*s\033[0m\033[K\n", style_code(screen->style[r]), AV_COLS,
                screen->text[r]);
    }
    fflush(stdout);
}

#ifdef AVIATE_HAS_TTY
static void restore_tty(void) {
    if (!raw_on) {
        return;
    }
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &saved_term);
    fputs("\033[?25h\033[0m\n", stdout);
    fflush(stdout);
    raw_on = 0;
}

static void on_signal(int sig) {
    (void)sig;
    restore_tty();
    _exit(130);
}

static int read_key(void) {
    unsigned char b = 0;
    unsigned char seq[8];
    int n = 0;
    fd_set fds;
    struct timeval tv;

    if (read(STDIN_FILENO, &b, 1) != 1) {
        return AV_KEY_NONE;
    }
    if (b != 0x1B) {
        if (b == 0x7F || b == 0x08) {
            return AV_KEY_BACKSPACE;
        }
        if (b == '\r' || b == '\n') {
            return AV_KEY_ENTER;
        }
        return b;
    }
    tv.tv_sec = 0;
    tv.tv_usec = 40000;
    FD_ZERO(&fds);
    FD_SET(STDIN_FILENO, &fds);
    if (select(STDIN_FILENO + 1, &fds, NULL, NULL, &tv) <= 0) {
        return AV_KEY_ESC;
    }
    while (n < (int)sizeof(seq)) {
        tv.tv_sec = 0;
        tv.tv_usec = 20000;
        FD_ZERO(&fds);
        FD_SET(STDIN_FILENO, &fds);
        if (select(STDIN_FILENO + 1, &fds, NULL, NULL, &tv) <= 0) {
            break;
        }
        if (read(STDIN_FILENO, seq + n, 1) != 1) {
            break;
        }
        n++;
    }
    if (n >= 2 && seq[0] == '[') {
        if (seq[1] == 'A') {
            return AV_KEY_UP;
        }
        if (seq[1] == 'B') {
            return AV_KEY_DOWN;
        }
        if (seq[1] == 'C') {
            return AV_KEY_RIGHT;
        }
        if (seq[1] == 'D') {
            return AV_KEY_LEFT;
        }
        if (n >= 3 && seq[1] == '1' && seq[2] == '1') {
            return AV_KEY_F1;
        }
        if (n >= 3 && seq[1] == '1' && seq[2] == '2') {
            return AV_KEY_F2;
        }
        if (n >= 3 && seq[1] == '1' && seq[2] == '3') {
            return AV_KEY_F3;
        }
    }
    if (n >= 2 && seq[0] == 'O') {
        if (seq[1] == 'P') {
            return AV_KEY_F1;
        }
        if (seq[1] == 'Q') {
            return AV_KEY_F2;
        }
        if (seq[1] == 'R') {
            return AV_KEY_F3;
        }
    }
    return AV_KEY_ESC;
}

static int wait_key(void *ctx) {
    (void)ctx;
    return read_key();
}

static int aux(void *ctx, char *buf, int n) {
    (void)ctx;
    snprintf(buf, (size_t)n, "host preview");
    return 1;
}
#endif

static int load_file(const char *path, uint8_t **out, uint32_t *len) {
    FILE *f = fopen(path, "rb");
    long n;
    uint8_t *buf;

    if (!f) {
        fprintf(stderr, "cannot open %s\n", path);
        return -1;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return -1;
    }
    n = ftell(f);
    if (n <= 0 || n > WB_MAX_BYTES) {
        fprintf(stderr, "%s is empty or larger than %d bytes\n", path, WB_MAX_BYTES);
        fclose(f);
        return -1;
    }
    rewind(f);
    buf = malloc((size_t)n);
    if (!buf) {
        fclose(f);
        return -1;
    }
    if (fread(buf, 1, (size_t)n, f) != (size_t)n) {
        free(buf);
        fclose(f);
        return -1;
    }
    fclose(f);
    *out = buf;
    *len = (uint32_t)n;
    return 0;
}

static int cmd_dump(const uint8_t *bytes, uint32_t len) {
    acp_pack pack;
    char err[80];
    int id;
    int t;

    if (acp_parse(&pack, bytes, len, err, (int)sizeof(err)) != 0) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
    printf("%s  %s\n%s\nflags 0x%04x\n", pack.ident, pack.name, pack.note, pack.flags);
    for (id = 1; id < ACP_LIM_SLOTS; id++) {
        double v;
        if (!acp_limit(&pack, id, &v)) {
            continue;
        }
        const char *label = acp_limit_label(id);
        if ((pack.flags & ACP_FLAG_FULL_OIL_BASE) && id == LIM_EMPTY_LB) label = "Base+oil";
        if ((pack.flags & ACP_FLAG_FULL_OIL_BASE) && id == LIM_EMPTY_ARM_IN) label = "Base arm";
        if (pack.lim[LIM_MAX_ACRO_LB].present && id == LIM_VA) label = "Va normal";
        printf("  %-12s %8.2f %s\n", label, v,
               ((pack.flags & ACP_FLAG_SPEEDS_CAS) && id <= LIM_VFE) ? "KCAS" : acp_limit_unit(id));
    }
    for (t = 0; t < pack.n_tabs; t++) {
        printf("  table %s  %dx%d  %s x %s\n", acp_table_label(pack.tab[t].id), pack.tab[t].n_rows,
               pack.tab[t].n_cols, acp_axis_label(pack.tab[t].row_kind),
               acp_axis_label(pack.tab[t].col_kind));
    }
    return 0;
}

static int cmd_demo(const acp_pack *pack) {
    e6b_wind wind;
    double tas = 0.0;
    double roll = 0.0;
    int clamped = 0;
    char err[80];
    acp_query q;
    av_plan plan;
    av_plan_out out;
    av_wb_in wb_in;
    av_wb_out wb;

    printf("AVIATE demo\n%s\n\n", pack->note);
    if (e6b_wind_triangle(100, 90, 45, 20, &wind, err, (int)sizeof(err)) != 0) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
    printf("Wind  TAS 100  course 090  wind 045/20\n");
    printf("  HDG %03.0f  WCA %+.1f  GS %.1f\n", wind.heading_deg, wind.wca_deg, wind.gs_kt);

    if (e6b_tas_from_cas(100, 10000, -4.8, &tas, err, (int)sizeof(err)) != 0) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
    printf("Airspeed  CAS 100 at PA 10000, OAT -4.8 C\n");
    printf("  TAS %.1f kt\n", tas);

    memset(&q, 0, sizeof(q));
    q.has_pa = 1;
    q.pa_ft = 1000;
    q.has_oat = 1;
    q.oat_c = 10;
    if (acp_lookup(pack, TAB_TO_ROLL, &q, &roll, &clamped, err, (int)sizeof(err)) != 0) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
    printf("Takeoff  PA 1000  OAT 10 C\n");
    printf("  ground roll %.1f ft%s\n", roll, clamped ? " (clamped)" : "");

    memset(&plan, 0, sizeof(plan));
    plan.pa_ft = 0;
    plan.oat_c = 15;
    plan.power_pct = 65;
    plan.reserve_min = 45;
    plan.taxi_gal = 1;
    plan.n_legs = 1;
    plan.legs[0].dist_nm = 105;
    plan.legs[0].true_course_deg = 90;
    if (av_plan_compute(&plan, pack, &out, err, (int)sizeof(err)) != 0) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
    printf("Plan  105 nm at table cruise, 45 min reserve, 1 gal taxi\n");
    printf("  TAS %.0f  %.0f min  trip %.1f gal  total %.1f gal\n", out.tas_kt, out.total_min,
           out.trip_gal, out.total_gal);

    memset(&wb_in, 0, sizeof(wb_in));
    wb_in.fuel_gal = 10;
    wb_in.pilot_lb = 180;
    wb_in.pilot_arm_in = 37;
    wb_in.bag_lb = 0;
    wb_in.bag_arm_in = 0;
    if (av_weight_balance(pack, &wb_in, &wb, err, (int)sizeof(err)) != 0) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
    printf("W&B  10 gal + 180 lb at 37 in\n");
    printf("  %.0f lb  CG %.2f in\n", wb.weight_lb, wb.cg_in);
    printf("\nNot for navigation. Check every figure against the current AFM/POH.\n");
    return 0;
}

static void usage(void) {
    fprintf(stderr,
            "usage:\n"
            "  aviate                 interactive kneeboard (needs a terminal)\n"
            "  aviate demo            print a synthetic worked example\n"
            "  aviate dump [file.acp] print a compact pack\n"
            "  aviate file.acp        kneeboard for that pack\n");
    fprintf(stderr, "  aviate wb [files.WBP]   offline saved-aircraft W&B\n"
                    "  aviate wb-calc file.WBP station-lb... ramp taxi trip...\n");
}

static int load_wb(const char *path) {
    uint8_t *data = NULL;
    uint32_t len;
    char err[80];
    int i;
    if (wb_count >= WB_PROFILES || load_file(path, &data, &len))
        return -1;
    if (wb_parse(&wb_profiles[wb_count], data, len, err, sizeof(err))) {
        fprintf(stderr, "%s: %s\n", path, err);
        free(data);
        return -1;
    }
    free(data);
    for (i = 0; i < wb_count; i++)
        if (!strcmp(wb_profiles[i].registration, wb_profiles[wb_count].registration)) {
            fprintf(stderr, "duplicate saved registration\n");
            return -1;
        }
    wb_count++;
    return 0;
}

static int cmd_wb_calc(int argc, char **argv) {
    wb_load l;
    wb_result r;
    const wb_profile *p;
    int i, count = 0;
    double values[WB_STATIONS + 3 * WB_TANKS];
    char err[80];
    if (argc < 3 || load_wb(argv[2]))
        return 1;
    p = &wb_profiles[0];
    wb_load_init(p, &l);
    for (i = 3; i < argc; i++) {
        char *end;
        double value;
        if (!strncmp(argv[i], "--arm=", 6)) {
            long index = strtol(argv[i] + 6, &end, 10);
            if (end == argv[i] + 6 || *end != ':' || index < 0 || index >= p->nstations ||
                !(p->editable_arms & (1 << index))) {
                fprintf(stderr, "invalid editable arm selector\n");
                return 1;
            }
            char *start = end + 1;
            value = strtod(start, &end);
            if (end == start || *end || !isfinite(value) || fabs(value) > 1e5) {
                fprintf(stderr, "invalid arm value\n");
                return 1;
            }
            l.arm[index] = value;
            l.arm_set |= 1 << index;
            continue;
        }
        if (!strncmp(argv[i], "--oil=", 6)) {
            value = strtod(argv[i] + 6, &end);
            if (end == argv[i] + 6 || *end || !isfinite(value)) {
                fprintf(stderr, "invalid oil quantity\n");
                return 1;
            }
            l.oil_qt = value;
            continue;
        }
        if (!strcmp(argv[i], "--acro")) {
            l.acrobatic = 1;
            continue;
        }
        value = strtod(argv[i], &end);
        if (end == argv[i] || *end || !isfinite(value) || count >= WB_STATIONS + 3 * WB_TANKS) {
            fprintf(stderr, "invalid numeric input\n");
            return 1;
        }
        values[count++] = value;
    }
    if (count != p->nstations + 3 * p->ntanks) {
        fprintf(
            stderr,
            "wb-calc: supply %d station weights then ramp/taxi/trip gallons for each of %d tanks\n",
            p->nstations, p->ntanks);
        return 1;
    }
    for (i = 0; i < p->nstations + 3 * p->ntanks; i++) {
        double v = values[i];
        if (i < p->nstations)
            l.station[i] = v;
        else {
            int t = (i - p->nstations) / 3, kind = (i - p->nstations) % 3;
            if (!kind)
                l.ramp[t] = v;
            else if (kind == 1)
                l.taxi[t] = v;
            else
                l.trip[t] = v;
        }
    }
    if (wb_compute(p, &l, &r, err, sizeof(err))) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
    printf("{\"problems\":%u,\"path_checked\":%s,\"path_ok\":%s,\"phase\":[", r.problems,
           r.path_checked ? "true" : "false",
           r.path_checked ? (r.path_ok ? "true" : "false") : "null");
    for (i = 0; i < WB_PHASES; i++)
        printf("%s{\"weight\":%.17g,\"moment\":%.17g,\"cg\":%.17g,\"problems\":%u,\"assessed\":%s}", i ? "," : "",
               r.phase[i].weight, r.phase[i].moment, r.phase[i].cg, r.phase[i].problems,
               (!(p->scope&WB_SCOPE_TAKEOFF)||i==WB_TAKEOFF)?"true":"false");
    printf("]}\n");
    return 0;
}

int main(int argc, char **argv) {
    const uint8_t *bytes = aviate_demo_pack;
    uint32_t len = aviate_demo_pack_len;
    uint8_t *owned = NULL;
    acp_pack pack;
    char err[80];
    int wb_mode = argc >= 2 && strcmp(argv[1], "wb") == 0;
    int i;

    if (argc >= 2 && !strcmp(argv[1], "wb-calc"))
        return cmd_wb_calc(argc, argv);
    if (wb_mode) {
        if (argc > 2 + WB_PROFILES) {
            fprintf(stderr, "at most %d W&B profiles\n", WB_PROFILES);
            return 1;
        }
        for (i = 2; i < argc; i++)
            if (load_wb(argv[i]))
                return 1;
    }
    if (!wb_mode || argc == 2) {
        const char *paths[] = {".deps/wb/N198JJ.WBP", ".deps/wb/N74628.WBP"};
        for (i = 0; i < 2; i++)
            if (access(paths[i], R_OK) == 0 && load_wb(paths[i]))
                return 1;
    }

    if (argc >= 2 && strcmp(argv[1], "-h") == 0) {
        usage();
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "dump") == 0) {
        if (argc >= 3) {
            if (load_file(argv[2], &owned, &len) != 0) {
                return 1;
            }
            bytes = owned;
        }
        return cmd_dump(bytes, len);
    }
    if (argc >= 2 && !wb_mode && strcmp(argv[1], "demo") != 0 && argv[1][0] != '-') {
        if (load_file(argv[1], &owned, &len) != 0) {
            return 1;
        }
        bytes = owned;
    }
    if (acp_parse(&pack, bytes, len, err, (int)sizeof(err)) != 0) {
        fprintf(stderr, "%s\n", err);
        free(owned);
        return 1;
    }
    if (argc >= 2 && strcmp(argv[1], "demo") == 0) {
        int rc = cmd_demo(&pack);
        free(owned);
        return rc;
    }

#ifndef AVIATE_HAS_TTY
    fprintf(stderr, "interactive mode needs a POSIX terminal\n");
    free(owned);
    return 1;
#else
    if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) {
        fprintf(stderr, "aviate: no terminal. Try 'aviate demo'.\n");
        free(owned);
        return 1;
    }
    if (tcgetattr(STDIN_FILENO, &saved_term) != 0) {
        perror("tcgetattr");
        free(owned);
        return 1;
    }
    {
        struct termios raw = saved_term;
        av_io io;
        raw.c_lflag &= ~(tcflag_t)(ICANON | ECHO);
        raw.c_cc[VMIN] = 1;
        raw.c_cc[VTIME] = 0;
        if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) != 0) {
            perror("tcsetattr");
            free(owned);
            return 1;
        }
        raw_on = 1;
        atexit(restore_tty);
        signal(SIGINT, on_signal);
        signal(SIGTERM, on_signal);
        fputs("\033[?25l\033[H\033[2J", stdout);
        fflush(stdout);
        io.paint = paint_tty;
        io.wait_key = wait_key;
        io.aux = aux;
        io.ctx = NULL;
        if (wb_mode)
            wb_ui_run(wb_profiles, wb_count, &io);
        else
            av_ui_run(&pack, 1, wb_profiles, wb_count, &io);
        restore_tty();
    }
    free(owned);
    return 0;
#endif
}
