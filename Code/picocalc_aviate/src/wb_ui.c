#include "ui.h"
#include "keys.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { AIRCRAFT, LOAD, FUEL, RESULTS, ENVELOPE, TABS };
static const char *const tabs[] = {"Aircraft", "Your load", "Fuel & mission", "Results",
                                   "CG envelope"};
static const char *const phases[] = {"Ramp", "Takeoff", "Landing", "Zero fuel"};
static struct {
    wb_load loads[WB_PROFILES];
    char fingerprints[WB_PROFILES][65];
    int selected, tab, field, editing, fresh;
    char edit[16], message[64];
} W;

static void row(av_screen *s, int r, int style, const char *fmt, ...) {
    char buf[128];
    size_t len;
    va_list ap;
    if (r < 0 || r >= AV_ROWS)
        return;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    len = strlen(buf);
    if (len > AV_COLS)
        len = AV_COLS;
    memset(s->text[r], ' ', AV_COLS);
    memcpy(s->text[r], buf, len);
    s->text[r][AV_COLS] = 0;
    s->style[r] = (uint8_t)style;
}
static double *field(wb_load *l, int f) {
    if (W.tab == LOAD)
        return &l->station[f];
    if (W.tab == FUEL) {
        int tank = f / 3;
        return f % 3 == 0 ? &l->ramp[tank] : f % 3 == 1 ? &l->taxi[tank] : &l->trip[tank];
    }
    return NULL;
}
static int count(const wb_profile *p) {
    return W.tab == LOAD ? p->nstations : W.tab == FUEL ? 3 * p->ntanks : 0;
}
static void load_edit(wb_load *l) {
    double *v = field(l, W.field);
    W.editing = 0;
    W.fresh = 1;
    snprintf(W.edit, sizeof(W.edit), "%.1f", v ? *v : 0);
}
static int commit(wb_load *l) {
    if (W.editing) {
        char *end;
        double value = strtod(W.edit, &end), *v = field(l, W.field);
        if (!v || end == W.edit || *end || !isfinite(value) || value < 0 || value > 1e6) {
            snprintf(W.message, sizeof(W.message), "Enter a value from 0 to 1000000");
            return -1;
        }
        *v = value;
        W.editing = 0;
        W.message[0] = 0;
    }
    return 0;
}
static const char *status(const wb_result *r) {
    if (r->problems & ~WB_MISSING)
        return "LOAD OUTSIDE LIMITS";
    if (r->problems & WB_MISSING)
        return "DATA STILL NEEDED";
    return "NUMERIC FIT";
}
static int status_style(const wb_result *r) {
    return r->problems ? AV_STYLE_WARN : AV_STYLE_GOOD;
}
static void paint_aircraft(av_screen *s, const wb_profile *p, int np) {
    int i, r = 6;
    row(s, 4, AV_STYLE_NORM, "Choose a tail number");
    if (!np) {
        row(s, 7, AV_STYLE_WARN, "No saved W&B profiles loaded");
        row(s, 10, AV_STYLE_NORM, "N198JJ    saved profile needed");
        row(s, 11, AV_STYLE_NORM, "N74628    saved profile needed");
        row(s, 14, AV_STYLE_DIM, "Copy offline profiles to the SD card:");
        row(s, 15, AV_STYLE_NORM, "AVIATE/N198JJ.WBP");
        row(s, 16, AV_STYLE_NORM, "AVIATE/N74628.WBP");
        return;
    }
    for (i = 0; i < np; i++) {
        row(s, r++, i == W.selected ? AV_STYLE_WB_SEL : AV_STYLE_NORM, "%c %-8s %.27s",
            i == W.selected ? '>' : ' ', p[i].registration, p[i].name);
    }
    p += W.selected;
    row(s, 12, AV_STYLE_DIM, "Empty condition");
    row(s, 13, AV_STYLE_NORM, "%.1f lb   CG %.3f in", p->empty_weight,
        p->empty_moment / p->empty_weight);
    row(s, 14, AV_STYLE_NORM, "Moment %.1f lb-in", p->empty_moment);
    row(s, 16, AV_STYLE_DIM, "%.40s", p->basis);
    if (strlen(p->basis) > 40)
        row(s, 17, AV_STYLE_DIM, "%.40s", p->basis + 40);
    row(s, 19, AV_STYLE_DIM, "Snapshot %.12s", p->fingerprint);
    row(s, 21, AV_STYLE_NORM, "ENTER to enter your load");
}
static void paint_load(av_screen *s, const wb_profile *p, wb_load *l) {
    int i, offset = W.field >= 10 ? W.field - 9 : 0;
    double total = 0;
    row(s, 4, AV_STYLE_NORM, "What would you like to carry?");
    row(s, 5, AV_STYLE_DIM, "Everyone aboard includes pilot and crew");
    row(s, 7, AV_STYLE_DIM, "  Station                 lb    Arm in");
    for (i = 0; i < p->nstations; i++) {
        const wb_station *st = &p->stations[i];
        total += l->station[i];
        if (i >= offset && i < offset + 10) {
            char value[20];
            if (i == W.field && W.editing)
                snprintf(value, sizeof(value), "%s_", W.edit);
            else
                snprintf(value, sizeof(value), "%.1f", l->station[i]);
            row(s, 8 + i - offset, i == W.field ? AV_STYLE_WB_SEL : AV_STYLE_NORM,
                "%c %-20.20s %7s %6.1f", i == W.field ? '>' : ' ', st->name, value, st->arm);
        }
    }
    row(s, 19, AV_STYLE_WB, "Payload %.1f lb", total);
    row(s, 20, AV_STYLE_DIM, "0 lb = unoccupied / unloaded");
    row(s, 21, AV_STYLE_DIM, "Loads kept until power off");
    if (p->stations[W.field].maximum >= 0)
        row(s, 22, AV_STYLE_DIM, "Selected station limit: %.1f lb", p->stations[W.field].maximum);
    else
        row(s, 22, AV_STYLE_DIM, "Selected station limit: unknown");
}
static void paint_fuel(av_screen *s, const wb_profile *p, wb_load *l) {
    int f, offset = W.field >= 11 ? W.field - 10 : 0;
    double ramp = 0, taxi = 0, trip = 0;
    row(s, 4, AV_STYLE_NORM, "Fuel & mission assumptions");
    row(s, 5, AV_STYLE_DIM, "US gallons; enter burn for each tank");
    for (f = 0; f < count(p); f++)
        if (f >= offset && f < offset + 11) {
            static const char *const kind[] = {"Ramp", "Taxi burn", "Trip burn"};
            char value[20];
            if (f == W.field && W.editing)
                snprintf(value, sizeof(value), "%s_", W.edit);
            else
                snprintf(value, sizeof(value), "%.1f", *field(l, f));
            row(s, 7 + f - offset, f == W.field ? AV_STYLE_WB_SEL : AV_STYLE_NORM,
                "%c %.14s %-9s %7s", f == W.field ? '>' : ' ', p->tanks[f / 3].name, kind[f % 3],
                value);
        }
    for (f = 0; f < p->ntanks; f++) {
        ramp += l->ramp[f];
        taxi += l->taxi[f];
        trip += l->trip[f];
    }
    row(s, 19, AV_STYLE_WB, "Ramp %.1f  Takeoff %.1f gal", ramp, ramp - taxi);
    row(s, 20, AV_STYLE_NORM, "Landing %.1f gal", ramp - taxi - trip);
    row(s, 21, AV_STYLE_DIM, "Trip burn excludes taxi; no auto split");
    row(s, 22, AV_STYLE_DIM, "Tank cap %.1f gal   %.2f lb/gal", p->tanks[W.field / 3].capacity,
        p->tanks[W.field / 3].density);
}
static void paint_results(av_screen *s, const wb_profile *p, const wb_result *r) {
    int i, rr = 14;
    row(s, 4, status_style(r), "%s", status(r));
    row(s, 6, AV_STYLE_DIM, "Phase          lb    CG in   Margin lb");
    for (i = 0; i < WB_PHASES; i++) {
        const wb_condition *c = &r->phase[i];
        char margin[16];
        if (p->not_applicable & (1 << i))
            snprintf(margin, sizeof(margin), "N/A");
        else if (p->maximum[i] < 0)
            snprintf(margin, sizeof(margin), "Unknown");
        else
            snprintf(margin, sizeof(margin), "%+.1f", c->margin);
        row(s, 7 + i, c->problems ? AV_STYLE_WARN : AV_STYLE_NORM, "%-9s %8.1f %8.3f %9s",
            phases[i], c->weight, c->cg, margin);
    }
    row(s, 12, r->problems ? AV_STYLE_WARN : AV_STYLE_GOOD, "%.40s", r->detail);
    if (r->problems & WB_WEIGHT)
        row(s, rr++, AV_STYLE_WARN, "Phase weight maximum exceeded");
    if (r->problems & WB_STATION)
        row(s, rr++, AV_STYLE_WARN, "Station or combined group overloaded");
    if (r->problems & WB_CREW)
        row(s, rr++, AV_STYLE_WARN, "Required crew seat is unoccupied");
    if (r->problems & WB_IMBALANCE)
        row(s, rr++, AV_STYLE_WARN, "Fuel balance rule exceeded");
    if (r->problems & WB_MISSING)
        row(s, rr++, AV_STYLE_WARN, "One or more declared limits are unknown");
    if (!r->path_ok && r->has_failure) {
        row(s, rr++, AV_STYLE_WARN, "Path: %.1f lb / %.3f in", r->failure.weight, r->failure.cg);
        row(s, rr++, AV_STYLE_DIM,
            p->nenvelope ? "CG outside entered envelope on burn" : "CG envelope data needed");
    } else
        row(s, rr++, AV_STYLE_NORM, "Continuous fuel path checked");
    row(s, 21, AV_STYLE_DIM, "Offline snapshot; verify current records");
    row(s, 22, AV_STYLE_DIM, "Numeric assessment is not flight approval");
}
static av_pixel pixel(double cg, double weight, double xlo, double dx, double ylo, double dy) {
    av_pixel p = {(int16_t)lround(40 + 264 * (cg - xlo) / dx),
                  (int16_t)lround(228 - 144 * (weight - ylo) / dy)};
    return p;
}
static void raster(av_screen *s, av_pixel a, av_pixel b, char ch) {
    int x = a.x / 8, y = a.y / 12, x1 = b.x / 8, y1 = b.y / 12;
    int dx = abs(x1 - x), sx = x < x1 ? 1 : -1, dy = -abs(y1 - y), sy = y < y1 ? 1 : -1,
        e = dx + dy;
    for (;;) {
        int e2;
        if (x >= 0 && x < AV_COLS && y >= 7 && y <= 19)
            s->text[y][x] = ch;
        if (x == x1 && y == y1)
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
static void paint_envelope(av_screen *s, const wb_profile *p, const wb_load *l,
                           const wb_result *r) {
    double xlo = 1e30, xhi = -1e30, ylo = 1e30, yhi = -1e30, dx, dy;
    int i;
    av_graph *g = &s->graph;
    row(s, 4, status_style(r), "%s", status(r));
    if (!p->nenvelope) {
        row(s, 10, AV_STYLE_WARN, "CG envelope is missing");
        return;
    }
    for (i = 0; i < p->nenvelope; i++) {
        if (p->envelope[i].forward < xlo)
            xlo = p->envelope[i].forward;
        if (p->envelope[i].aft > xhi)
            xhi = p->envelope[i].aft;
        if (p->envelope[i].weight < ylo)
            ylo = p->envelope[i].weight;
        if (p->envelope[i].weight > yhi)
            yhi = p->envelope[i].weight;
    }
    for (i = 0; i < WB_PHASES; i++) {
        if (r->phase[i].cg < xlo)
            xlo = r->phase[i].cg;
        if (r->phase[i].cg > xhi)
            xhi = r->phase[i].cg;
        if (r->phase[i].weight < ylo)
            ylo = r->phase[i].weight;
        if (r->phase[i].weight > yhi)
            yhi = r->phase[i].weight;
    }
    /* Include variable-arm fuel curve extrema in the plot bounds as well. */
    for (i = 0; i < 65; i++) {
        wb_condition c;
        if (wb_point(p, l, i / 64., &c))
            return;
        if (c.cg < xlo)
            xlo = c.cg;
        if (c.cg > xhi)
            xhi = c.cg;
    }
    if (r->has_failure) {
        if (r->failure.cg < xlo)
            xlo = r->failure.cg;
        if (r->failure.cg > xhi)
            xhi = r->failure.cg;
    }
    dx = xhi - xlo;
    if (dx < 1)
        dx = 1;
    dy = yhi - ylo;
    if (dy < 1)
        dy = 1;
    xlo -= dx * .04;
    dx *= 1.08;
    ylo -= dy * .04;
    dy *= 1.08;
    row(s, 6, AV_STYLE_DIM, "Weight lb: %.0f to %.0f", ylo, ylo + dy);
    row(s, 20, AV_STYLE_DIM, "CG in: %.2f to %.2f", xlo, xlo + dx);
    row(s, 21, AV_STYLE_NORM, "R ramp  T takeoff  L landing  Z no fuel");
    row(s, 22, AV_STYLE_DIM, "Outline: limits; line: fuel burn path");
    g->enabled = 1;
    g->nenvelope = 2 * p->nenvelope;
    g->npath = 65;
    for (i = 0; i < p->nenvelope; i++) {
        g->envelope[i] = pixel(p->envelope[i].forward, p->envelope[i].weight, xlo, dx, ylo, dy);
        g->envelope[2 * p->nenvelope - 1 - i] =
            pixel(p->envelope[i].aft, p->envelope[i].weight, xlo, dx, ylo, dy);
    }
    for (i = 0; i < g->nenvelope; i++)
        raster(s, g->envelope[i], g->envelope[(i + 1) % g->nenvelope], '#');
    for (i = 0; i < 65; i++) {
        wb_condition c;
        wb_point(p, l, i / 64., &c);
        g->path[i] = pixel(c.cg, c.weight, xlo, dx, ylo, dy);
        if (i)
            raster(s, g->path[i - 1], g->path[i], '*');
    }
    for (i = 0; i < WB_PHASES; i++) {
        g->phase[i] = pixel(r->phase[i].cg, r->phase[i].weight, xlo, dx, ylo, dy);
        raster(s, g->phase[i], g->phase[i], "RTLZ"[i]);
    }
    if (r->has_failure) {
        g->has_failure = 1;
        g->failure = pixel(r->failure.cg, r->failure.weight, xlo, dx, ylo, dy);
        raster(s, g->failure, g->failure, 'X');
    }
}

void wb_ui_run(const wb_profile *profiles, int np, const av_io *io) {
    int i;
    if (!io || !io->wait_key)
        return;
    if (!profiles || np < 0)
        np = 0;
    if (np > WB_PROFILES)
        np = WB_PROFILES;
    W.tab = AIRCRAFT;
    W.field = 0;
    W.editing = 0;
    W.fresh = 1;
    W.message[0] = 0;
    if (W.selected >= np)
        W.selected = 0;
    for (i = 0; i < np; i++)
        if (strcmp(W.fingerprints[i], profiles[i].fingerprint)) {
            memset(&W.loads[i], 0, sizeof(W.loads[i]));
            snprintf(W.fingerprints[i], sizeof(W.fingerprints[i]), "%s", profiles[i].fingerprint);
        }
    for (;;) {
        static av_screen screen;
        static wb_result result;
        const wb_profile *p = np ? &profiles[W.selected] : NULL;
        wb_load *l = &W.loads[W.selected];
        char error[64] = {0};
        int ok = p ? wb_compute(p, l, &result, error, sizeof(error)) == 0 : 0, key;
        memset(&screen, 0, sizeof(screen));
        for (i = 0; i < AV_ROWS; i++)
            row(&screen, i, AV_STYLE_NORM, "");
        row(&screen, 0, AV_STYLE_WB, "WEIGHT & BALANCE");
        row(&screen, 1, AV_STYLE_NORM, "%s  %.30s", p ? p->registration : "AVIATION",
            p ? p->name : "Saved aircraft");
        row(&screen, 2, AV_STYLE_DIM, "Offline snapshot | planning workspace");
        row(&screen, 3, AV_STYLE_WB, "< %-22s          %d/%d >", tabs[W.tab], W.tab + 1, TABS);
        if (W.tab == AIRCRAFT)
            paint_aircraft(&screen, profiles, np);
        else if (!p)
            row(&screen, 8, AV_STYLE_WARN, "Choose a saved aircraft first");
        else if (W.tab == LOAD)
            paint_load(&screen, p, l);
        else if (W.tab == FUEL)
            paint_fuel(&screen, p, l);
        else if (!ok) {
            row(&screen, 5, AV_STYLE_WARN, "CHECK YOUR INPUTS");
            row(&screen, 8, AV_STYLE_WARN, "%.40s", error);
        } else if (W.tab == RESULTS)
            paint_results(&screen, p, &result);
        else
            paint_envelope(&screen, p, l, &result);
        if (io->aux) {
            char b[41];
            if (io->aux(io->ctx, b, sizeof(b)))
                row(&screen, 23, AV_STYLE_DIM, "%s", b);
        }
        row(&screen, 24, W.message[0] ? AV_STYLE_WARN : AV_STYLE_DIM, "%s", W.message);
        row(&screen, 25, AV_STYLE_DIM,
            W.tab == AIRCRAFT ? "up/down tail  ENTER load  <> page ESC"
                              : "<> page  up/down field  ENTER  ESC back");
        if (io->paint)
            io->paint(io->ctx, &screen);
        key = io->wait_key(io->ctx);
        if (key == AV_KEY_ESC) {
            if (commit(l) == 0)
                return;
            continue;
        }
        if (key == AV_KEY_LEFT || key == AV_KEY_RIGHT) {
            if (commit(l))
                continue;
            W.tab = (W.tab + (key == AV_KEY_RIGHT ? 1 : TABS - 1)) % TABS;
            W.field = 0;
            load_edit(l);
            continue;
        }
        if (W.tab == AIRCRAFT) {
            if (np && (key == AV_KEY_UP || key == AV_KEY_DOWN))
                W.selected = (W.selected + (key == AV_KEY_DOWN ? 1 : np - 1)) % np;
            if (np && key == AV_KEY_ENTER) {
                W.tab = LOAD;
                W.field = 0;
                load_edit(&W.loads[W.selected]);
            }
            continue;
        }
        if (!p || !count(p))
            continue;
        if (key == AV_KEY_ENTER || key == AV_KEY_UP || key == AV_KEY_DOWN) {
            if (commit(l))
                continue;
            W.field = (W.field + (key == AV_KEY_UP ? count(p) - 1 : 1)) % count(p);
            load_edit(l);
            continue;
        }
        if ((key >= '0' && key <= '9') || key == '.') {
            size_t len;
            if (W.fresh) {
                W.edit[0] = 0;
                W.fresh = 0;
            }
            len = strlen(W.edit);
            if (len < sizeof(W.edit) - 2 && (key != '.' || !strchr(W.edit, '.'))) {
                W.edit[len] = (char)key;
                W.edit[len + 1] = 0;
                W.editing = 1;
            }
        } else if (key == AV_KEY_BACKSPACE) {
            size_t len = strlen(W.edit);
            if (len) {
                W.edit[len - 1] = 0;
                W.editing = 1;
                W.fresh = 0;
            }
        }
    }
}
