#include "wb.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

_Static_assert(sizeof(double) == 8, "WBP1 requires binary64 doubles");

static int fail(char *err, int n, const char *s) {
    if (err && n > 0)
        snprintf(err, (size_t)n, "%s", s);
    return -1;
}
static int number(double x, double bound) {
    return isfinite(x) && fabs(x) <= bound;
}
static int text_ok(const char *s, size_t n) {
    size_t i;
    for (i = 0; i < n; i++) {
        if (!s[i])
            return i > 0;
        if ((unsigned char)s[i] < 32 || (unsigned char)s[i] > 126)
            return 0;
    }
    return 0;
}
int wb_validate(const wb_profile *p, char *err, int n) {
    int i, j;
    if (!p || !text_ok(p->registration, sizeof(p->registration)) ||
        !text_ok(p->name, sizeof(p->name)) || !text_ok(p->basis, sizeof(p->basis)) ||
        !text_ok(p->fingerprint, sizeof(p->fingerprint)) || strlen(p->fingerprint) != 64)
        return fail(err, n, "invalid profile identity");
    for (i = 0; i < 64; i++)
        if (!((p->fingerprint[i] >= '0' && p->fingerprint[i] <= '9') ||
              (p->fingerprint[i] >= 'a' && p->fingerprint[i] <= 'f')))
            return fail(err, n, "invalid snapshot fingerprint");
    if (!number(p->empty_weight, 1e6) || p->empty_weight <= 0 || !number(p->empty_moment, 1e12) ||
        p->not_applicable > 15 || p->nstations < 1 || p->nstations > WB_STATIONS || p->ntanks < 1 ||
        p->ntanks > WB_TANKS || p->nenvelope > WB_ENVELOPE || p->nenvelope == 1 ||
        p->ngroups > WB_GROUPS || p->nrules > WB_RULES || p->minimum_crew > 8)
        return fail(err, n, "invalid profile bounds");
    for (i = 0; i < WB_PHASES; i++)
        if (!number(p->maximum[i], 1e6) || p->maximum[i] < -1 ||
            (p->maximum[i] < 0 && p->maximum[i] != -1) ||
            ((p->not_applicable & (1 << i)) && p->maximum[i] != -1))
            return fail(err, n, "invalid phase limit");
    for (i = 0; i < p->nstations; i++) {
        const wb_station *s = &p->stations[i];
        if (!text_ok(s->name, sizeof(s->name)) || !number(s->arm, 1e5) ||
            !number(s->maximum, 1e6) || s->maximum < -1 || (s->maximum < 0 && s->maximum != -1) ||
            s->kind > WB_EQUIPMENT || s->crew > 1 || s->required > 1 ||
            ((s->crew || s->required) && s->kind != WB_OCCUPANT) || (s->required && !s->crew))
            return fail(err, n, "invalid loading station");
    }
    for (i = 0; i < p->ntanks; i++) {
        const wb_tank *t = &p->tanks[i];
        if (!text_ok(t->name, sizeof(t->name)) || !number(t->capacity, 1e5) || t->capacity <= 0 ||
            !number(t->density, 100) || t->density <= 0 || !number(t->arm, 1e5) ||
            t->ncurve > WB_CURVE || t->ncurve == 1)
            return fail(err, n, "invalid fuel tank");
        for (j = 0; j < t->ncurve; j++)
            if (!number(t->curve[j].gallons, t->capacity) || t->curve[j].gallons < 0 ||
                !number(t->curve[j].moment, 1e12) ||
                (j && t->curve[j].gallons <= t->curve[j - 1].gallons))
                return fail(err, n, "invalid fuel moment curve");
        if (t->ncurve &&
            (t->curve[0].gallons != 0 || t->curve[t->ncurve - 1].gallons != t->capacity ||
             t->curve[0].moment != 0))
            return fail(err, n, "fuel curve must cover zero to full");
    }
    for (i = 0; i < p->nenvelope; i++) {
        const wb_envelope_row *e = &p->envelope[i];
        if (!number(e->weight, 1e6) || e->weight <= 0 || !number(e->forward, 1e5) ||
            !number(e->aft, 1e5) || e->forward > e->aft ||
            (i && e->weight <= p->envelope[i - 1].weight))
            return fail(err, n, "invalid CG envelope");
    }
    for (i = 0; i < p->ngroups; i++)
        if (!text_ok(p->groups[i].name, sizeof(p->groups[i].name)) || !p->groups[i].members ||
            (p->groups[i].members >> p->nstations) || !number(p->groups[i].maximum, 1e6) ||
            p->groups[i].maximum < 0)
            return fail(err, n, "invalid station group");
    for (i = 0; i < p->nrules; i++)
        if (!text_ok(p->rules[i].name, sizeof(p->rules[i].name)) || !p->rules[i].members ||
            (p->rules[i].members >> p->ntanks) || !number(p->rules[i].maximum, 1e5) ||
            p->rules[i].maximum < 0)
            return fail(err, n, "invalid fuel rule");
    return 0;
}

/* WBP1 is a little-endian stream, independent of compiler struct layout. */
typedef struct {
    const uint8_t *p, *end;
    int bad;
} reader;
static unsigned byte(reader *r) {
    if (r->p == r->end) {
        r->bad = 1;
        return 0;
    }
    return *r->p++;
}
static unsigned word(reader *r) {
    unsigned a = byte(r);
    return a | (byte(r) << 8);
}
static double real(reader *r) {
    uint64_t bits = 0;
    double d;
    int i;
    for (i = 0; i < 8; i++)
        bits |= (uint64_t)byte(r) << (i * 8);
    memcpy(&d, &bits, sizeof(d));
    return d;
}
static void string(reader *r, char *dst, size_t n) {
    size_t i;
    for (i = 0; i < n; i++)
        dst[i] = (char)byte(r);
    if (dst[n - 1])
        r->bad = 1;
    dst[n - 1] = 0;
}
static uint32_t crc32(const uint8_t *p, size_t n) {
    uint32_t c = UINT32_MAX;
    size_t i;
    int b;
    for (i = 0; i < n; i++) {
        c ^= p[i];
        for (b = 0; b < 8; b++)
            c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1u)));
    }
    return ~c;
}
int wb_parse(wb_profile *p, const uint8_t *data, size_t size, char *err, int n) {
    reader r;
    int i, j;
    uint32_t stored;
    if (!p || !data || size < 12 || size > WB_MAX_BYTES || memcmp(data, "WBP1", 4))
        return fail(err, n, "not a WBP1 profile");
    r = (reader){data + 4, data + size, 0};
    if (word(&r) != size || word(&r) != 1)
        return fail(err, n, "unsupported WBP1 header");
    stored = (uint32_t)data[8] | ((uint32_t)data[9] << 8) | ((uint32_t)data[10] << 16) |
             ((uint32_t)data[11] << 24);
    if (stored != crc32(data + 12, size - 12))
        return fail(err, n, "profile checksum mismatch");
    r.p = data + 12;
    memset(p, 0, sizeof(*p));
    string(&r, p->registration, sizeof(p->registration));
    string(&r, p->name, sizeof(p->name));
    string(&r, p->basis, sizeof(p->basis));
    string(&r, p->fingerprint, sizeof(p->fingerprint));
    p->empty_weight = real(&r);
    p->empty_moment = real(&r);
    for (i = 0; i < WB_PHASES; i++)
        p->maximum[i] = real(&r);
    p->not_applicable = byte(&r);
    p->minimum_crew = byte(&r);
    p->nstations = byte(&r);
    p->ntanks = byte(&r);
    p->nenvelope = byte(&r);
    p->ngroups = byte(&r);
    p->nrules = byte(&r);
    if (p->nstations > WB_STATIONS || p->ntanks > WB_TANKS || p->nenvelope > WB_ENVELOPE ||
        p->ngroups > WB_GROUPS || p->nrules > WB_RULES)
        return fail(err, n, "profile exceeds device limits");
    for (i = 0; i < p->nstations; i++) {
        wb_station *s = &p->stations[i];
        string(&r, s->name, sizeof(s->name));
        s->arm = real(&r);
        s->maximum = real(&r);
        s->kind = byte(&r);
        s->crew = byte(&r);
        s->required = byte(&r);
    }
    for (i = 0; i < p->ntanks; i++) {
        wb_tank *t = &p->tanks[i];
        string(&r, t->name, sizeof(t->name));
        t->capacity = real(&r);
        t->density = real(&r);
        t->arm = real(&r);
        t->ncurve = byte(&r);
        if (t->ncurve > WB_CURVE)
            return fail(err, n, "too many fuel curve points");
        for (j = 0; j < t->ncurve; j++) {
            t->curve[j].gallons = real(&r);
            t->curve[j].moment = real(&r);
        }
    }
    for (i = 0; i < p->nenvelope; i++) {
        p->envelope[i].weight = real(&r);
        p->envelope[i].forward = real(&r);
        p->envelope[i].aft = real(&r);
    }
    for (i = 0; i < p->ngroups; i++) {
        string(&r, p->groups[i].name, sizeof(p->groups[i].name));
        p->groups[i].members = word(&r);
        p->groups[i].maximum = real(&r);
    }
    for (i = 0; i < p->nrules; i++) {
        string(&r, p->rules[i].name, sizeof(p->rules[i].name));
        p->rules[i].members = byte(&r);
        p->rules[i].maximum = real(&r);
    }
    if (r.bad || r.p != r.end)
        return fail(err, n, "truncated or extra profile data");
    return wb_validate(p, err, n);
}

int wb_limits(const wb_profile *p, double w, double *fwd, double *aft) {
    int i;
    for (i = 1; i < p->nenvelope; i++) {
        const wb_envelope_row *lo = &p->envelope[i - 1], *hi = &p->envelope[i];
        if (lo->weight <= w && w <= hi->weight) {
            double t = (w - lo->weight) / (hi->weight - lo->weight);
            *fwd = lo->forward + t * (hi->forward - lo->forward);
            *aft = lo->aft + t * (hi->aft - lo->aft);
            return 1;
        }
    }
    return 0;
}
static double fuel_moment(const wb_tank *t, double gal) {
    int j;
    if (!t->ncurve)
        return gal * t->density * t->arm;
    for (j = 1; j < t->ncurve; j++)
        if (gal <= t->curve[j].gallons) {
            const wb_curve_row *a = &t->curve[j - 1], *b = &t->curve[j];
            return a->moment +
                   (gal - a->gallons) / (b->gallons - a->gallons) * (b->moment - a->moment);
        }
    return NAN;
}
static void finish_condition(const wb_profile *p, wb_condition *c) {
    c->cg = c->moment / c->weight;
    c->has_envelope = wb_limits(p, c->weight, &c->forward, &c->aft);
    if (!p->nenvelope)
        c->problems |= WB_MISSING;
    else if (!c->has_envelope)
        c->problems |= WB_RANGE;
    else if (c->moment < c->forward * c->weight || c->moment > c->aft * c->weight)
        c->problems |= WB_CG;
}
int wb_point(const wb_profile *p, const wb_load *l, double progress, wb_condition *c) {
    int i;
    memset(c, 0, sizeof(*c));
    if (!isfinite(progress) || progress < 0 || progress > 1)
        return -1;
    c->weight = p->empty_weight;
    c->moment = p->empty_moment;
    for (i = 0; i < p->nstations; i++) {
        c->weight += l->station[i];
        c->moment += l->station[i] * p->stations[i].arm;
    }
    for (i = 0; i < p->ntanks; i++) {
        double gal = l->ramp[i] - (progress <= .5 ? 2 * progress * l->taxi[i]
                                                  : l->taxi[i] + (2 * progress - 1) * l->trip[i]);
        if (gal < -1e-9 || gal > p->tanks[i].capacity + 1e-9)
            return -1;
        if (gal < 0)
            gal = 0;
        if (gal > p->tanks[i].capacity)
            gal = p->tanks[i].capacity;
        c->weight += gal * p->tanks[i].density;
        c->moment += fuel_moment(&p->tanks[i], gal);
    }
    if (!number(c->weight, 1e8) || c->weight <= 0 || !number(c->moment, 1e15))
        return -1;
    finish_condition(p, c);
    return 0;
}
static void witness(wb_result *o, const wb_condition *c, double t) {
    if (c->problems) {
        o->path_ok = 0;
        o->problems |= c->problems;
        if (!o->has_failure) {
            o->failure = *c;
            o->failure_progress = t;
            o->has_failure = 1;
        }
    }
}
/* On one linear weight/moment interval, split at envelope knots and check
 * the quadratic clearance extrema. Display sampling never decides validity. */
static void linear_path(const wb_profile *p, wb_result *o, wb_condition a, wb_condition b,
                        double start, double end) {
    double cuts[WB_ENVELOPE + 2], dw = b.weight - a.weight, dm = b.moment - a.moment;
    int nc = 2, i, j;
    cuts[0] = 0;
    cuts[1] = 1;
    if (dw != 0)
        for (i = 0; i < p->nenvelope; i++) {
            double t = (p->envelope[i].weight - a.weight) / dw;
            if (t > 0 && t < 1)
                cuts[nc++] = t;
        }
    for (i = 1; i < nc; i++) {
        double v = cuts[i];
        j = i;
        while (j && cuts[j - 1] > v) {
            cuts[j] = cuts[j - 1];
            j--;
        }
        cuts[j] = v;
    }
    for (i = 0; i < nc; i++) {
        wb_condition c = {0};
        c.weight = a.weight + cuts[i] * dw;
        c.moment = a.moment + cuts[i] * dm;
        finish_condition(p, &c);
        witness(o, &c, start + cuts[i] * (end - start));
        if (i + 1 < nc) {
            double left = cuts[i], right = cuts[i + 1], w0 = a.weight + left * dw,
                   w1 = a.weight + right * dw;
            double f0, a0, f1, a1;
            if (wb_limits(p, w0, &f0, &a0) && wb_limits(p, w1, &f1, &a1)) {
                for (j = 0; j < 2; j++) {
                    double l0 = j ? a0 : f0, l1 = j ? a1 : f1;
                    double wd = w1 - w0, md = (right - left) * dm, ld = l1 - l0;
                    double q = -ld * wd, linear = md - l0 * wd - ld * w0;
                    if (q != 0) {
                        double v = -linear / (2 * q);
                        if (v > 0 && v < 1) {
                            double t = left + v * (right - left);
                            wb_condition c = {0};
                            c.weight = a.weight + t * dw;
                            c.moment = a.moment + t * dm;
                            finish_condition(p, &c);
                            witness(o, &c, start + t * (end - start));
                        }
                    }
                }
            }
        }
    }
}
static void problem(wb_result *o, unsigned flag, const char *name) {
    o->problems |= flag;
    if (!o->detail[0])
        snprintf(o->detail, sizeof(o->detail), "%s", name);
}
int wb_compute(const wb_profile *p, const wb_load *l, wb_result *o, char *err, int n) {
    double cuts[2 * WB_TANKS * WB_CURVE + 3];
    int nc = 3, i, j, k, crew = 0;
    if (!l || !o || wb_validate(p, err, n))
        return -1;
    memset(o, 0, sizeof(*o));
    o->path_ok = 1;
    for (i = 0; i < p->nstations; i++) {
        double w = l->station[i];
        const wb_station *s = &p->stations[i];
        if (!number(w, 1e6) || w < 0)
            return fail(err, n, "enter nonnegative finite weights");
        if (w > 0 && s->maximum < 0)
            problem(o, WB_MISSING, s->name);
        else if (s->maximum >= 0 && w > s->maximum)
            problem(o, WB_STATION, s->name);
        if (w > 0 && s->crew)
            crew++;
        if (s->required && w == 0)
            problem(o, WB_CREW, s->name);
    }
    if (!p->minimum_crew)
        problem(o, WB_MISSING, "minimum crew unknown");
    else if (crew < p->minimum_crew)
        problem(o, WB_CREW, "minimum crew not aboard");
    for (i = 0; i < p->ngroups; i++) {
        double w = 0;
        for (j = 0; j < p->nstations; j++)
            if (p->groups[i].members & (1 << j))
                w += l->station[j];
        if (w > p->groups[i].maximum)
            problem(o, WB_STATION, p->groups[i].name);
    }
    cuts[0] = 0;
    cuts[1] = .5;
    cuts[2] = 1;
    for (i = 0; i < p->ntanks; i++) {
        const wb_tank *t = &p->tanks[i];
        if (!number(l->ramp[i], 1e5) || !number(l->taxi[i], 1e5) || !number(l->trip[i], 1e5) ||
            l->ramp[i] < 0 || l->taxi[i] < 0 || l->trip[i] < 0)
            return fail(err, n, "fuel amounts must be nonnegative");
        if (l->ramp[i] > t->capacity)
            return fail(err, n, "ramp fuel exceeds tank capacity");
        if (l->taxi[i] + l->trip[i] > l->ramp[i])
            return fail(err, n, "tank burn exceeds ramp fuel");
        for (j = 0; j < 2; j++) {
            double from = l->ramp[i] - (j ? l->taxi[i] : 0), burn = j ? l->trip[i] : l->taxi[i];
            if (burn > 0)
                for (k = 0; k < t->ncurve; k++) {
                    double fraction = (from - t->curve[k].gallons) / burn;
                    if (fraction > 0 && fraction < 1)
                        cuts[nc++] = .5 * (j + fraction);
                }
        }
    }
    for (i = 1; i < nc; i++) {
        double v = cuts[i];
        j = i;
        while (j && cuts[j - 1] > v) {
            cuts[j] = cuts[j - 1];
            j--;
        }
        cuts[j] = v;
    }
    for (i = 0; i < 3; i++) {
        wb_condition *c = &o->phase[i];
        if (wb_point(p, l, .5 * i, c))
            return fail(err, n, "loading arithmetic out of range");
        if (p->maximum[i] >= 0) {
            c->margin = p->maximum[i] - c->weight;
            if (c->margin < 0)
                c->problems |= WB_WEIGHT;
        } else if (!(p->not_applicable & (1 << i)))
            c->problems |= WB_MISSING;
        o->problems |= c->problems;
    }
    o->phase[WB_ZERO_FUEL].weight = p->empty_weight;
    o->phase[WB_ZERO_FUEL].moment = p->empty_moment;
    for (i = 0; i < p->nstations; i++) {
        o->phase[WB_ZERO_FUEL].weight += l->station[i];
        o->phase[WB_ZERO_FUEL].moment += l->station[i] * p->stations[i].arm;
    }
    {
        wb_condition *c = &o->phase[WB_ZERO_FUEL];
        c->cg = c->moment / c->weight;
        c->has_envelope = wb_limits(p, c->weight, &c->forward, &c->aft);
        /* As in Aviation, zero fuel is a mass check, not an extra burn leg. */
        if (p->maximum[WB_ZERO_FUEL] >= 0) {
            c->margin = p->maximum[WB_ZERO_FUEL] - c->weight;
            if (c->margin < 0)
                c->problems |= WB_WEIGHT;
        } else if (!(p->not_applicable & (1 << WB_ZERO_FUEL)))
            c->problems |= WB_MISSING;
        o->problems |= c->problems;
    }
    for (i = 1; i < nc; i++)
        if (cuts[i] > cuts[i - 1]) {
            wb_condition a, b;
            if (wb_point(p, l, cuts[i - 1], &a) || wb_point(p, l, cuts[i], &b))
                return fail(err, n, "fuel curve arithmetic failed");
            linear_path(p, o, a, b, cuts[i - 1], cuts[i]);
        }
    for (i = 0; i < p->nrules; i++)
        for (j = 0; j < 3; j++) {
            double lo = DBL_MAX, hi = -DBL_MAX;
            for (k = 0; k < p->ntanks; k++)
                if (p->rules[i].members & (1 << k)) {
                    double g = l->ramp[k] - (j > 0 ? l->taxi[k] : 0) - (j > 1 ? l->trip[k] : 0);
                    if (g < lo)
                        lo = g;
                    if (g > hi)
                        hi = g;
                }
            if (hi - lo > p->rules[i].maximum)
                problem(o, WB_IMBALANCE, p->rules[i].name);
        }
    if (!o->detail[0]) {
        const char *d = (o->problems & WB_WEIGHT)    ? "phase weight limit exceeded"
                        : (o->problems & WB_CG)      ? "CG outside entered limits"
                        : (o->problems & WB_RANGE)   ? "weight outside CG envelope"
                        : (o->problems & WB_MISSING) ? "aircraft data incomplete"
                                                     : "entered load checks complete";
        snprintf(o->detail, sizeof(o->detail), "%s", d);
    }
    return 0;
}
