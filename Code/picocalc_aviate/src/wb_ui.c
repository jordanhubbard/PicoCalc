#include "ui.h"
#include "keys.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { AIRCRAFT, SETUP, LOAD, FUEL, RESULTS, ENVELOPE, TABS };
static const char *const tabs[] = {"Aircraft",       "Setup",   "Your load",
                                   "Fuel & mission", "Results", "CG envelope"};
static const char *const phases[] = {"Ramp", "Takeoff", "Landing", "Zero fuel"};
static struct {
    wb_load loads[WB_PROFILES];
    char fingerprints[WB_PROFILES][65];
    int selected, tab, field, editing, fresh;
    char edit[16], message[64];
} W;
static const wb_profile *active_profile;

/* Setup indices use the selected profile's declared editable fields only. */
static int arm_field(const wb_profile *p, int field) {
    int i;
    for (i = 0; i < p->nstations; i++)
        if (p->editable_arms & (1 << i)) {
            if (!field--)
                return i;
        }
    return -1;
}
static int arm_count(const wb_profile *p) {
    int n = 0, i;
    for (i = 0; i < p->nstations; i++)
        if (p->editable_arms & (1 << i))
            n++;
    return n;
}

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
    if (W.tab == SETUP && active_profile) {
        int arms = arm_count(active_profile), index = arm_field(active_profile, f);
        if (index >= 0)
            return &l->arm[index];
        f -= arms;
        if (active_profile->oil.enabled) {
            if (!f)
                return &l->oil_qt;
            f--;
        }
        if (active_profile->acro_maximum && !f)
            return &l->acrobatic;
    }
    if (W.tab == LOAD)
        return &l->station[f];
    if (W.tab == FUEL) {
        if (active_profile->scope & WB_SCOPE_TAKEOFF)
            return &l->ramp[f];
        int tank = f / 3;
        return f % 3 == 0 ? &l->ramp[tank] : f % 3 == 1 ? &l->taxi[tank] : &l->trip[tank];
    }
    return NULL;
}
static int count(const wb_profile *p) {
    if (W.tab == SETUP)
        return arm_count(p) + p->oil.enabled + (p->acro_maximum > 0);
    return W.tab == LOAD   ? p->nstations
           : W.tab == FUEL ? ((p->scope & WB_SCOPE_TAKEOFF) ? p->ntanks : 3 * p->ntanks)
                           : 0;
}
static void load_edit(wb_load *l) {
    double *v = field(l, W.field);
    W.editing = 0;
    W.fresh = 1;
    snprintf(W.edit, sizeof(W.edit), "%.3f", v ? *v : 0);
}
static int commit(wb_load *l) {
    if (W.editing) {
        char *end;
        double value = strtod(W.edit, &end), *v = field(l, W.field);
        double minimum = 0;
        int arm = (W.tab == SETUP) ? arm_field(active_profile, W.field) : -1;
        if (arm >= 0)
            minimum = -1e5;
        if (!v || end == W.edit || *end || !isfinite(value) || value < minimum || value > 1e6) {
            snprintf(W.message, sizeof(W.message), "Enter a value from 0 to 1000000");
            return -1;
        }
        *v = value;
        if (arm >= 0)
            l->arm_set |= 1 << arm;
        W.editing = 0;
        W.message[0] = 0;
    }
    return 0;
}
static const char *status(const wb_profile *p, const wb_result *r) {
    if (r->problems & ~WB_MISSING)
        return "LOAD OUTSIDE LIMITS";
    if (r->problems & WB_MISSING)
        return "DATA STILL NEEDED";
    return (p->scope & WB_SCOPE_TAKEOFF) ? "WITHIN TAKEOFF W&B" : "NUMERIC FIT";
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
    row(s, 14, AV_STYLE_NORM, "Moment %.2f lb-in", p->empty_moment);
    row(s, 16, AV_STYLE_DIM, "%.40s", p->basis);
    if (strlen(p->basis) > 40)
        row(s, 17, AV_STYLE_DIM, "%.40s", p->basis + 40);
    row(s, 19, AV_STYLE_DIM, "Snapshot %.12s", p->fingerprint);
    row(s, 21, AV_STYLE_NORM, "ENTER for setup / load");
}
static void paint_setup(av_screen *s, const wb_profile *p, wb_load *l) {
    int i, arms = arm_count(p), nf = count(p);
    row(s, 4, AV_STYLE_NORM, "Aircraft & oil settings");
    for (i = 0; i < nf; i++) {
        int a = arm_field(p, i);
        char name[32], value[24];
        const char *unit;
        if (a >= 0) {
            snprintf(name, sizeof(name), "%.18s arm", p->stations[a].name);
            unit = "in";
        } else if (p->oil.enabled && i == arms) {
            snprintf(name, sizeof(name), "Oil onboard");
            unit = "qt";
        } else {
            snprintf(name, sizeof(name), "Acrobatic (0/1)");
            unit = "";
        }
        if (i == W.field && W.editing)
            snprintf(value, sizeof(value), "%s_", W.edit);
        else if (a >= 0 && !(l->arm_set & (1 << a)))
            snprintf(value, sizeof(value), "REQUIRED");
        else
            snprintf(value, sizeof(value), "%.3f", *field(l, i));
        row(s, 7 + i, i == W.field ? AV_STYLE_WB_SEL : AV_STYLE_NORM, "%c %-23.23s %9s %s",
            i == W.field ? '>' : ' ', name, value, unit);
    }
    if (!nf)
        row(s, 8, AV_STYLE_DIM, "No editable aircraft settings");
    if (p->oil.enabled) {
        double delta = p->oil.base_lb + (l->oil_qt - p->oil.reference_qt) * p->oil.density;
        row(s, 14, AV_STYLE_NORM, "Oil added to record: %+.3f lb", delta);
        row(s, 15, AV_STYLE_DIM, "Oil arm %.2f in; %.3f lb/qt", p->oil.arm, p->oil.density);
        if (p->oil.base_lb == 0)
            row(s, 16, AV_STYLE_DIM, "Oil already in empty: %.2f qt", p->oil.reference_qt);
        else
            row(s, 16, AV_STYLE_DIM, "Full ref %.2f qt adds %.2f lb", p->oil.reference_qt,
                p->oil.base_lb);
    }
    if (p->acro_maximum)
        row(s, 18, AV_STYLE_NORM, "Category: %s",
            l->acrobatic ? "Acrobatic; no baggage" : "Normal");
    if (p->missing_arms & ~l->arm_set)
        row(s, 20, AV_STYLE_WARN, "Enter actual seat-position arm");
    int selected_arm = arm_field(p, W.field);
    if (selected_arm >= 0 && (p->seat_arms & (1 << selected_arm))) {
        row(s, 5, AV_STYLE_DIM, "F: Forward  A: Aft  type: manual arm");
        row(s, 11, AV_STYLE_DIM, "Chart approx: Forward %.1f  Aft %.1f in",
            p->forward_arm[selected_arm], p->aft_arm[selected_arm]);
        row(s, 12, AV_STYLE_DIM, "Select actual position; SL448 p.2");
    }
    row(s, 22, AV_STYLE_DIM, "Recorded empty pair is unchanged");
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
            char arm[16];
            if ((p->missing_arms & ~l->arm_set) & (1 << i))
                snprintf(arm, sizeof(arm), "?");
            else
                snprintf(arm, sizeof(arm), "%.1f",
                         (p->editable_arms & l->arm_set & (1 << i)) ? l->arm[i] : st->arm);
            row(s, 8 + i - offset, i == W.field ? AV_STYLE_WB_SEL : AV_STYLE_NORM,
                "%c %-20.20s %7s %6s", i == W.field ? '>' : ' ', st->name, value, arm);
        }
    }
    row(s, 19, AV_STYLE_WB, "Payload %.1f lb", total);
    row(s, 20, AV_STYLE_DIM, "0 lb = unoccupied / unloaded");
    row(s, 21, AV_STYLE_DIM, "Loads kept until power off");
    if (p->stations[W.field].maximum >= 0)
        row(s, 22, AV_STYLE_DIM, "Selected station limit: %.1f lb", p->stations[W.field].maximum);
    else
        row(s, 22, AV_STYLE_DIM,
            (p->scope & WB_SCOPE_TAKEOFF) ? "Seat/individual limit not assessed"
                                          : "Selected station limit: unknown");
}
static void paint_fuel(av_screen *s, const wb_profile *p, wb_load *l) {
    int f, offset = W.field >= 11 ? W.field - 10 : 0;
    double ramp = 0, taxi = 0, trip = 0;
    row(s, 4, AV_STYLE_NORM, "Fuel & mission assumptions");
    row(s, 5, AV_STYLE_DIM,
        (p->scope & WB_SCOPE_TAKEOFF) ? "Takeoff usable fuel; after taxi"
                                      : "US gallons; enter burn for each tank");
    for (f = 0; f < count(p); f++)
        if (f >= offset && f < offset + 11) {
            static const char *const kind[] = {"Ramp", "Taxi burn", "Trip burn"};
            char value[20];
            if (f == W.field && W.editing)
                snprintf(value, sizeof(value), "%s_", W.edit);
            else
                snprintf(value, sizeof(value), (p->scope & WB_SCOPE_TAKEOFF) ? "%.3f" : "%.1f",
                         *field(l, f));
            if (p->scope & WB_SCOPE_TAKEOFF)
                row(s, 7 + f, f == W.field ? AV_STYLE_WB_SEL : AV_STYLE_NORM, "%c %-20.20s %9s gal",
                    f == W.field ? '>' : ' ', p->tanks[f].name, value);
            else
                row(s, 7 + f - offset, f == W.field ? AV_STYLE_WB_SEL : AV_STYLE_NORM,
                    "%c %.14s %-9s %7s", f == W.field ? '>' : ' ', p->tanks[f / 3].name,
                    kind[f % 3], value);
        }
    for (f = 0; f < p->ntanks; f++) {
        ramp += l->ramp[f];
        taxi += l->taxi[f];
        trip += l->trip[f];
    }
    if (p->scope & WB_SCOPE_TAKEOFF) {
        double fuel_lb = 0;
        for (f = 0; f < p->ntanks; f++)
            fuel_lb += l->ramp[f] * p->tanks[f].density;
        row(s, 19, AV_STYLE_WB, "Takeoff %.3f gal / %.1f lb", ramp, fuel_lb);
        row(s, 21, AV_STYLE_DIM, "Landing and burn path not assessed");
    } else {
        row(s, 19, AV_STYLE_WB, "Ramp %.1f  Takeoff %.1f gal", ramp, ramp - taxi);
        row(s, 20, AV_STYLE_NORM, "Landing %.1f gal", ramp - taxi - trip);
        row(s, 21, AV_STYLE_DIM, "Trip burn excludes taxi; no auto split");
    }
    f = (p->scope & WB_SCOPE_TAKEOFF) ? W.field : W.field / 3;
    row(s, 22, AV_STYLE_DIM, "Fuel cap %.1f gal   %.2f lb/gal", p->tanks[f].capacity,
        p->tanks[f].density);
}
static void paint_results(av_screen *s, const wb_profile *p, const wb_result *r) {
    int i, rr = 14;
    row(s, 4, status_style(r), "%s", status(p, r));
    row(s, 6, AV_STYLE_DIM, "Phase          lb    CG in   Margin lb");
    for (i = 0; i < WB_PHASES; i++) {
        if ((p->scope & WB_SCOPE_TAKEOFF) && i != WB_TAKEOFF) {
            row(s, 7 + i, AV_STYLE_DIM, "%-9s not assessed", phases[i]);
            continue;
        }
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
    } else if (r->path_checked)
        row(s, rr++, AV_STYLE_NORM, "Continuous fuel path checked");
    else {
        row(s, rr++, AV_STYLE_DIM, "Takeoff W&B only, as in workbook");
        row(s, rr++, AV_STYLE_DIM, "Seat limits and burn not assessed");
    }
    row(s, 21, AV_STYLE_DIM, "Offline snapshot; verify current records");
    if (strstr(p->basis, "review flagged"))
        row(s, 22, AV_STYLE_WARN, "Workbook flags source arithmetic");
    else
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
    const wb_envelope_row *env = p->envelope;
    static wb_envelope_row clipped[WB_ENVELOPE];
    int ne = p->nenvelope;
    if (l->acrobatic) {
        ne = 0;
        for (i = 0; i < p->nenvelope; i++) {
            if (p->envelope[i].weight <= p->acro_maximum)
                clipped[ne++] = p->envelope[i];
            else {
                double f, a;
                if (ne && clipped[ne - 1].weight < p->acro_maximum &&
                    wb_limits(p, p->acro_maximum, &f, &a))
                    clipped[ne++] = (wb_envelope_row){p->acro_maximum, f, a};
                break;
            }
        }
        env = clipped;
    }
    row(s, 4, status_style(r), "%s", status(p, r));
    if (ne < 2) {
        row(s, 10, AV_STYLE_WARN, "CG envelope is missing");
        return;
    }
    for (i = 0; i < ne; i++) {
        if (env[i].forward < xlo)
            xlo = env[i].forward;
        if (env[i].aft > xhi)
            xhi = env[i].aft;
        if (env[i].weight < ylo)
            ylo = env[i].weight;
        if (env[i].weight > yhi)
            yhi = env[i].weight;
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
    row(s, 21, AV_STYLE_NORM,
        (p->scope & WB_SCOPE_TAKEOFF) ? "T takeoff; other phases not assessed"
                                      : "R ramp  T takeoff  L landing  Z no fuel");
    row(s, 22, AV_STYLE_DIM,
        (p->scope & WB_SCOPE_TAKEOFF) ? (l->acrobatic ? "Outline: acrobatic CG envelope"
                                                      : "Outline: normal-category CG envelope")
                                      : "Outline: limits; line: fuel burn path");
    g->enabled = 1;
    g->nenvelope = 2 * ne;
    g->npath = 65;
    g->phase_mask = (p->scope & WB_SCOPE_TAKEOFF) ? 1 << WB_TAKEOFF : 15;
    for (i = 0; i < ne; i++) {
        g->envelope[i] = pixel(env[i].forward, env[i].weight, xlo, dx, ylo, dy);
        g->envelope[2 * ne - 1 - i] = pixel(env[i].aft, env[i].weight, xlo, dx, ylo, dy);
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
        if (g->phase_mask & (1 << i))
            raster(s, g->phase[i], g->phase[i], "RTLZ"[i]);
    }
    if (p->scope & WB_SCOPE_TAKEOFF) {
        g->npath = 1;
        g->path[0] = g->phase[WB_TAKEOFF];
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
            wb_load_init(&profiles[i], &W.loads[i]);
            snprintf(W.fingerprints[i], sizeof(W.fingerprints[i]), "%s", profiles[i].fingerprint);
        }
    for (;;) {
        static av_screen screen;
        static wb_result result;
        const wb_profile *p = np ? &profiles[W.selected] : NULL;
        active_profile = p;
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
        else if (W.tab == SETUP)
            paint_setup(&screen, p, l);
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
                active_profile = &profiles[W.selected];
                W.tab = (active_profile->editable_arms || active_profile->oil.enabled ||
                         active_profile->acro_maximum)
                            ? SETUP
                            : LOAD;
                W.field = 0;
                load_edit(&W.loads[W.selected]);
            }
            continue;
        }
        if (!p || !count(p))
            continue;
        int selected_arm = W.tab == SETUP ? arm_field(p, W.field) : -1;
        if (selected_arm >= 0 && (p->seat_arms & (1 << selected_arm)) &&
            (key == 'f' || key == 'F' || key == 'a' || key == 'A')) {
            int forward = key == 'f' || key == 'F';
            l->arm[selected_arm] =
                forward ? p->forward_arm[selected_arm] : p->aft_arm[selected_arm];
            l->arm_set |= 1 << selected_arm;
            W.message[0] = 0;
            load_edit(l);
            continue;
        }
        if (key == AV_KEY_ENTER || key == AV_KEY_UP || key == AV_KEY_DOWN) {
            if (commit(l))
                continue;
            W.field = (W.field + (key == AV_KEY_UP ? count(p) - 1 : 1)) % count(p);
            load_edit(l);
            continue;
        }
        if ((key >= '0' && key <= '9') || key == '.' || (key == '-' && W.tab == SETUP)) {
            size_t len;
            if (W.fresh) {
                W.edit[0] = 0;
                W.fresh = 0;
            }
            len = strlen(W.edit);
            if (len < sizeof(W.edit) - 2 && (key != '.' || !strchr(W.edit, '.')) &&
                (key != '-' || !len)) {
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
