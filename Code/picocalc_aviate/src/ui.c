#include "ui.h"

#include "e6b.h"
#include "keys.h"
#include "plan.h"
#include "wind_graph.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { PAGE_HOME, PAGE_E6B, PAGE_PERF, PAGE_PLAN };
enum { E_WIND, E_AIR, E_ALT, E_TSD, E_XW, E_CLOUD, E_CLIMB, E_CALC, E_COUNT };
enum { P_AC, P_LIM, P_TO, P_LDG, P_CLIMB, P_CRUISE, P_WB, P_COUNT };
enum { L_SETUP, L_LEGS, L_EDIT };
enum { KIND_NUM, KIND_TEXT };

typedef struct {
    const char *label;
    int kind;
    int prec;
    double *num;
    char *text;
    int text_n;
    const char *unit;
} field_bind;

typedef struct {
    const acp_pack *packs;
    int npacks;
    int pack_i;
    int configured_pack;
    const av_io *io;
    const wb_profile *wb_profiles;
    int n_wb_profiles;

    int page;
    int sub;
    int field;
    int nfields;
    int editing;
    int edit_fresh;
    field_bind fields[8];
    char edit[16];

    double wind_tas, wind_crs, wind_from, wind_kt;
    double as_cas, as_pa, as_oat;
    double alt_field, alt_inhg, alt_ind, alt_oat;
    double tsd_nm, tsd_gs, tsd_gph;
    double xw_rwy, xw_from, xw_kt;
    double cb_t, cb_d;
    double cl_gain, cl_fpm, cl_gs, cl_gph;

    double to_pa, to_oat, to_wt;
    double ldg_pa, ldg_oat, ldg_wt;
    double pcl_pa, pcl_oat, pcl_gain, pcl_gs, pcl_gph;
    double cr_pa, cr_oat, cr_pwr;
    double wb_fuel, wb_pilot, wb_parm, wb_bag, wb_barm, wb_pass, wb_passarm;

    av_plan plan;
    int leg_i;
    av_plan_out plan_out;

    double calc_acc;
    int calc_op;
    int calc_fresh;
    char calc_buf[24];

    char status[64];
    int status_bad;
    char results[18][AV_COLS + 1];
    int nresults;
} app;

static app A;

static const acp_pack *current_pack(void) {
    if (A.npacks <= 0 || A.pack_i < 0 || A.pack_i >= A.npacks) {
        return NULL;
    }
    return &A.packs[A.pack_i];
}

static void set_status(int bad, const char *msg) {
    snprintf(A.status, sizeof(A.status), "%s", msg ? msg : "");
    A.status_bad = bad;
}

static void add_result(const char *fmt, ...) {
    va_list ap;

    if (A.nresults >= 18) {
        return;
    }
    va_start(ap, fmt);
    vsnprintf(A.results[A.nresults], sizeof(A.results[0]), fmt, ap);
    va_end(ap);
    A.nresults++;
}

static void line(av_screen *s, int row, int style, const char *fmt, ...) {
    char tmp[96];
    va_list ap;
    size_t n;

    if (row < 0 || row >= AV_ROWS) {
        return;
    }
    va_start(ap, fmt);
    vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    memset(s->text[row], ' ', AV_COLS);
    s->text[row][AV_COLS] = 0;
    n = strlen(tmp);
    if (n > AV_COLS) {
        n = AV_COLS;
    }
    memcpy(s->text[row], tmp, n);
    s->style[row] = (uint8_t)style;
}

static void blank(av_screen *s) {
    int r;

    memset(s, 0, sizeof(*s));
    for (r = 0; r < AV_ROWS; r++) {
        memset(s->text[r], ' ', AV_COLS);
        s->text[r][AV_COLS] = 0;
    }
}

static const char *banner_text(void) {
    const acp_pack *p = current_pack();

    if (!p) {
        return "NO AIRCRAFT PACK";
    }
    if (strcmp(p->ident, "AVEX") == 0 || strstr(p->note, "Synthetic")) {
        return "SYNTHETIC DEMO - NOT FOR FLIGHT";
    }
    if (p->flags & ACP_FLAG_TYPE_REFERENCE) {
        return "TYPE REFERENCE - NOT FOR FLIGHT";
    }
    if (p->flags & ACP_FLAG_PILOT_CHECKED) {
        return "CHECKED EXTRACT - VERIFY AFM";
    }
    return "UNVERIFIED EXTRACT - NOT FOR FLIGHT";
}

static void bind_num(int i, const char *label, double *v, int prec) {
    A.fields[i].label = label;
    A.fields[i].kind = KIND_NUM;
    A.fields[i].prec = prec;
    A.fields[i].num = v;
    A.fields[i].text = NULL;
    A.fields[i].text_n = 0;
    A.fields[i].unit = "";
}

static void bind_text(int i, const char *label, char *text, int text_n) {
    A.fields[i].label = label;
    A.fields[i].kind = KIND_TEXT;
    A.fields[i].prec = 0;
    A.fields[i].num = NULL;
    A.fields[i].text = text;
    A.fields[i].text_n = text_n;
    A.fields[i].unit = "";
}

static void format_num(char *dst, int n, double v, int prec) {
    if (prec <= 0) {
        snprintf(dst, (size_t)n, "%.0f", v);
    } else {
        snprintf(dst, (size_t)n, "%.*f", prec, v);
    }
}

static void load_edit(void) {
    field_bind *f;

    A.edit[0] = 0;
    A.editing = 0;
    A.edit_fresh = 1;
    if (A.nfields <= 0 || A.field < 0 || A.field >= A.nfields) {
        return;
    }
    f = &A.fields[A.field];
    if (f->kind == KIND_TEXT) {
        snprintf(A.edit, sizeof(A.edit), "%s", f->text ? f->text : "");
    } else if (f->num) {
        format_num(A.edit, (int)sizeof(A.edit), *f->num, f->prec);
    }
}

static int commit_edit(void) {
    field_bind *f;
    char *end = NULL;
    double v;

    if (!A.editing || A.nfields <= 0) {
        return 0;
    }
    f = &A.fields[A.field];
    if (f->kind == KIND_TEXT) {
        snprintf(f->text, (size_t)f->text_n, "%s", A.edit);
        return 0;
    }
    if (A.edit[0] == 0) {
        set_status(1, "enter a number");
        return -1;
    }
    v = strtod(A.edit, &end);
    if (end == A.edit || (end && *end != 0) || !isfinite(v)) {
        set_status(1, "bad number");
        return -1;
    }
    *f->num = v;
    return 0;
}

static void abandon_edit(void) {
    A.editing = 0;
    A.status_bad = 0;
    A.status[0] = 0;
}

static void bind_current(void) {
    A.nfields = 0;
    if (A.page == PAGE_E6B) {
        switch (A.sub) {
        case E_WIND:
            bind_num(0, "TAS", &A.wind_tas, 0);
            bind_num(1, "CRS", &A.wind_crs, 0);
            bind_num(2, "WND", &A.wind_from, 0);
            bind_num(3, "SPD", &A.wind_kt, 0);
            A.fields[0].unit = "kt";
            A.fields[1].unit = "deg";
            A.fields[2].unit = "deg";
            A.fields[3].unit = "kt";
            A.nfields = 4;
            break;
        case E_AIR:
            bind_num(0, "CAS", &A.as_cas, 0);
            bind_num(1, "PA", &A.as_pa, 0);
            bind_num(2, "OAT", &A.as_oat, 0);
            A.fields[0].unit = "kt";
            A.fields[1].unit = "ft";
            A.fields[2].unit = "C";
            A.nfields = 3;
            break;
        case E_ALT:
            bind_num(0, "FIELD", &A.alt_field, 0);
            bind_num(1, "ALT SET", &A.alt_inhg, 2);
            bind_num(2, "IND ALT", &A.alt_ind, 0);
            bind_num(3, "OAT", &A.alt_oat, 0);
            A.fields[0].unit = "ft";
            A.fields[1].unit = "in";
            A.fields[2].unit = "ft";
            A.fields[3].unit = "C";
            A.nfields = 4;
            break;
        case E_TSD:
            bind_num(0, "DIST", &A.tsd_nm, 1);
            bind_num(1, "GS", &A.tsd_gs, 0);
            bind_num(2, "FLOW", &A.tsd_gph, 1);
            A.fields[0].unit = "nm";
            A.fields[1].unit = "kt";
            A.fields[2].unit = "gph";
            A.nfields = 3;
            break;
        case E_XW:
            bind_num(0, "RWY", &A.xw_rwy, 0);
            bind_num(1, "WND", &A.xw_from, 0);
            bind_num(2, "SPD", &A.xw_kt, 0);
            A.fields[0].unit = "deg";
            A.fields[1].unit = "deg";
            A.fields[2].unit = "kt";
            A.nfields = 3;
            break;
        case E_CLOUD:
            bind_num(0, "TEMP", &A.cb_t, 0);
            bind_num(1, "DEWPT", &A.cb_d, 0);
            A.fields[0].unit = "C";
            A.fields[1].unit = "C";
            A.nfields = 2;
            break;
        case E_CLIMB:
            bind_num(0, "GAIN", &A.cl_gain, 0);
            bind_num(1, "RATE", &A.cl_fpm, 0);
            bind_num(2, "GS", &A.cl_gs, 0);
            bind_num(3, "FLOW", &A.cl_gph, 1);
            A.fields[0].unit = "ft";
            A.fields[1].unit = "fpm";
            A.fields[2].unit = "kt";
            A.fields[3].unit = "gph";
            A.nfields = 4;
            break;
        default:
            break;
        }
    } else if (A.page == PAGE_PERF) {
        switch (A.sub) {
        case P_TO:
            bind_num(0, "PA ft", &A.to_pa, 0);
            bind_num(1, "OAT C", &A.to_oat, 0);
            bind_num(2, "Weight", &A.to_wt, 0);
            A.nfields = 3;
            break;
        case P_LDG:
            bind_num(0, "PA ft", &A.ldg_pa, 0);
            bind_num(1, "OAT C", &A.ldg_oat, 0);
            bind_num(2, "Weight", &A.ldg_wt, 0);
            A.nfields = 3;
            break;
        case P_CLIMB:
            bind_num(0, "PA ft", &A.pcl_pa, 0);
            bind_num(1, "OAT C", &A.pcl_oat, 0);
            bind_num(2, "Gain ft", &A.pcl_gain, 0);
            bind_num(3, "GS kt", &A.pcl_gs, 0);
            bind_num(4, "GPH", &A.pcl_gph, 1);
            A.nfields = 5;
            break;
        case P_CRUISE:
            bind_num(0, "PA ft", &A.cr_pa, 0);
            bind_num(1, "OAT C", &A.cr_oat, 0);
            bind_num(2, "Power %", &A.cr_pwr, 0);
            A.nfields = 3;
            break;
        case P_WB:
            if (A.n_wb_profiles > 0)
                break;
            bind_num(0, "Fuel gal", &A.wb_fuel, 1);
            bind_num(1, "Pilot lb", &A.wb_pilot, 0);
            bind_num(2, "Pilot arm", &A.wb_parm, 1);
            bind_num(3, "Rear lb", &A.wb_pass, 0);
            bind_num(4, "Rear arm", &A.wb_passarm, 1);
            bind_num(5, "Bag lb", &A.wb_bag, 0);
            bind_num(6, "Bag arm", &A.wb_barm, 1);
            A.nfields = 7;
            break;
        default:
            break;
        }
    } else if (A.page == PAGE_PLAN) {
        if (A.sub == L_SETUP) {
            bind_num(0, "PA ft", &A.plan.pa_ft, 0);
            bind_num(1, "OAT C", &A.plan.oat_c, 0);
            bind_num(2, "Power %", &A.plan.power_pct, 0);
            bind_num(3, "TAS kt", &A.plan.tas_override_kt, 0);
            bind_num(4, "GPH", &A.plan.gph_override, 1);
            bind_num(5, "Rsv min", &A.plan.reserve_min, 0);
            bind_num(6, "Taxi gal", &A.plan.taxi_gal, 1);
            A.nfields = 7;
        } else if (A.sub == L_EDIT && A.plan.n_legs > 0) {
            av_leg *leg = &A.plan.legs[A.leg_i];
            bind_text(0, "Ident", leg->ident, (int)sizeof(leg->ident));
            bind_num(1, "Course", &leg->true_course_deg, 0);
            bind_num(2, "Dist nm", &leg->dist_nm, 1);
            bind_num(3, "Wind from", &leg->wind_from_deg, 0);
            bind_num(4, "Wind kt", &leg->wind_kt, 0);
            A.nfields = 5;
        }
    }
    if (A.field >= A.nfields) {
        A.field = 0;
    }
}

static void enter_page(int page, int sub) {
    A.page = page;
    A.sub = sub;
    A.field = 0;
    bind_current();
    load_edit();
}

static int sub_count(int page) {
    if (page == PAGE_E6B) {
        return E_COUNT;
    }
    if (page == PAGE_PERF) {
        return P_COUNT;
    }
    if (page == PAGE_PLAN) {
        return 2;
    }
    return 1;
}

static void query_from(acp_query *q, double pa, double oat, double weight, int with_weight,
                       double power, int with_power) {
    memset(q, 0, sizeof(*q));
    q->has_pa = 1;
    q->pa_ft = pa;
    q->has_oat = 1;
    q->oat_c = oat;
    if (with_weight) {
        q->has_weight = 1;
        q->weight_lb = weight;
    }
    if (with_power) {
        q->has_power = 1;
        q->power_pct = power;
    }
}

static void lookup_line(int table_id, const acp_query *q, const char *label, const char *unit) {
    double v = 0.0;
    int clamped = 0;
    char err[64];
    const acp_table *tab = acp_find_table(current_pack(), table_id);

    if (!tab) {
        return;
    }
    if (acp_lookup(current_pack(), table_id, q, &v, &clamped, err, (int)sizeof(err)) != 0) {
        add_result("%s", err);
        set_status(1, err);
        return;
    }
    if (clamped) {
        add_result("%s %.0f %s CLAMPED", label, v, unit);
        set_status(1, "outside the table, clamped");
    } else {
        add_result("%s %.0f %s", label, v, unit);
    }
    (void)tab;
}

static void compute_e6b(void) {
    char err[64];

    switch (A.sub) {
    case E_WIND: {
        e6b_wind w;
        if (e6b_wind_triangle(A.wind_tas, A.wind_crs, A.wind_from, A.wind_kt, &w, err,
                              (int)sizeof(err)) != 0) {
            set_status(1, err);
            return;
        }
        add_result("HDG  %03.0f deg", w.heading_deg);
        add_result("GS   %.0f kt", w.gs_kt);
        add_result("WCA  %+.0f", w.wca_deg);
        add_result("XW   %.0f %s", fabs(w.crosswind_kt),
                   (w.crosswind_kt > 0.5) ? "R" : (w.crosswind_kt < -0.5) ? "L" : "");
        break;
    }
    case E_AIR: {
        double tas = 0.0;
        double da = 0.0;
        double isa = 0.0;
        if (e6b_tas_from_cas(A.as_cas, A.as_pa, A.as_oat, &tas, err, (int)sizeof(err)) != 0 ||
            e6b_density_altitude(A.as_pa, A.as_oat, &da, err, (int)sizeof(err)) != 0 ||
            e6b_isa_c(A.as_pa, &isa, err, (int)sizeof(err)) != 0) {
            set_status(1, err);
            return;
        }
        add_result("TAS %.0f kt", tas);
        add_result("DA %.0f ft", da);
        add_result("ISA %.0f C", isa);
        add_result("compressibility omitted");
        break;
    }
    case E_ALT: {
        double pa = 0.0;
        double ta = 0.0;
        if (e6b_pressure_altitude(A.alt_field, A.alt_inhg, &pa, err, (int)sizeof(err)) != 0) {
            set_status(1, err);
            return;
        }
        add_result("PA %.0f ft", pa);
        if (e6b_true_altitude(A.alt_ind, A.alt_field, A.alt_oat, &ta, err, (int)sizeof(err)) != 0) {
            set_status(1, err);
            return;
        }
        add_result("True alt %.0f ft", ta);
        break;
    }
    case E_TSD: {
        double minutes = 0.0;
        double gal = 0.0;
        if (e6b_time_speed_distance(A.tsd_nm, A.tsd_gs, A.tsd_gph, &minutes, &gal, err,
                                    (int)sizeof(err)) != 0) {
            set_status(1, err);
            return;
        }
        add_result("Time %.1f min", minutes);
        add_result("Fuel %.1f gal", gal);
        break;
    }
    case E_XW: {
        double hw = 0.0;
        double xw = 0.0;
        if (e6b_runway_wind(A.xw_rwy, A.xw_from, A.xw_kt, &hw, &xw, err, (int)sizeof(err)) != 0) {
            set_status(1, err);
            return;
        }
        add_result("Headwind %.0f kt", hw);
        add_result("Crosswind %.0f %s", fabs(xw), (xw > 0.5) ? "R" : (xw < -0.5) ? "L" : "");
        break;
    }
    case E_CLOUD: {
        double agl = 0.0;
        if (e6b_cloud_base_agl(A.cb_t, A.cb_d, &agl, err, (int)sizeof(err)) != 0) {
            set_status(1, err);
            return;
        }
        add_result("Base %.0f ft AGL", agl);
        add_result("rule of thumb, not a forecast");
        break;
    }
    case E_CLIMB: {
        double minutes = 0.0;
        double nm = 0.0;
        double gal = 0.0;
        if (e6b_climb(A.cl_gain, A.cl_fpm, A.cl_gs, A.cl_gph, &minutes, &nm, &gal, err,
                      (int)sizeof(err)) != 0) {
            set_status(1, err);
            return;
        }
        add_result("%s %.1f min", A.cl_gain < 0 ? "Descent" : "Climb", minutes);
        add_result("Dist %.1f nm", nm);
        add_result("Fuel %.1f gal", gal);
        break;
    }
    default:
        break;
    }
}

static void compute_perf(void) {
    const acp_pack *p = current_pack();
    char err[64];
    acp_query q;

    if (A.sub == P_AC) {
        if (!p) {
            set_status(1, "no aircraft pack");
        }
        return;
    }
    if (A.sub != P_LIM && !p) {
        set_status(1, "no aircraft pack");
        return;
    }
    if (p && A.sub != P_WB && A.sub != P_LIM &&
        (p->flags & (ACP_FLAG_TYPE_REFERENCE | ACP_FLAG_STRICT_PERFORMANCE))) {
        add_result("%.40s", p->note);
        if (strlen(p->note) > 40) add_result("%s", p->note + 40);
    }
    switch (A.sub) {
    case P_LIM: {
        int id;
        if (!p) {
            set_status(1, "no aircraft pack");
            return;
        }
        for (id = 1; id < ACP_LIM_SLOTS; id++) {
            double v;
            if (id >= LIM_PILOT_ARM_IN) continue;
            if (!acp_limit(p, id, &v)) {
                continue;
            }
            const char *label = acp_limit_label(id);
            if ((p->flags & ACP_FLAG_FULL_OIL_BASE) && id == LIM_EMPTY_LB) label = "Base+oil";
            if ((p->flags & ACP_FLAG_FULL_OIL_BASE) && id == LIM_EMPTY_ARM_IN) label = "Base arm";
            if (p->lim[LIM_MAX_ACRO_LB].present && id == LIM_VA) label = "Va normal";
            if (p->lim[id].divisor == 1) {
                add_result("%-10s %6.0f %s", label, v, ((p->flags & ACP_FLAG_SPEEDS_CAS) && id <= LIM_VFE) ? "KCAS" : acp_limit_unit(id));
            } else {
                add_result("%-10s %6.1f %s", label, v, ((p->flags & ACP_FLAG_SPEEDS_CAS) && id <= LIM_VFE) ? "KCAS" : acp_limit_unit(id));
            }
        }
        break;
    }
    case P_TO:
        query_from(&q, A.to_pa, A.to_oat, A.to_wt, 1, 0, 0);
        lookup_line(TAB_TO_ROLL, &q, "Ground roll", "ft");
        lookup_line(TAB_TO_50FT, &q, "Over 50 ft", "ft");
        if (!acp_find_table(p, TAB_TO_ROLL) && !acp_find_table(p, TAB_TO_50FT)) {
            set_status(1, "no takeoff table");
        }
        break;
    case P_LDG:
        query_from(&q, A.ldg_pa, A.ldg_oat, A.ldg_wt, 1, 0, 0);
        lookup_line(TAB_LDG_ROLL, &q, "Ground roll", "ft");
        lookup_line(TAB_LDG_50FT, &q, "Over 50 ft", "ft");
        if (!acp_find_table(p, TAB_LDG_ROLL) && !acp_find_table(p, TAB_LDG_50FT)) {
            set_status(1, "no landing table");
        }
        break;
    case P_CLIMB: {
        double fpm = 0.0;
        double minutes = 0.0;
        double nm = 0.0;
        double gal = 0.0;
        int clamped = 0;
        query_from(&q, A.pcl_pa, A.pcl_oat, 0, 0, 0, 0);
        if (acp_lookup(p, TAB_CLIMB_FPM, &q, &fpm, &clamped, err, (int)sizeof(err)) != 0) {
            set_status(1, err);
            return;
        }
        add_result("Climb %.0f fpm%s", fpm, clamped ? " CLAMPED" : "");
        if (p->flags & ACP_FLAG_CLIMB_ISA)
            add_result("Time/dist/fuel: start-rate estimates");
        if (e6b_climb(A.pcl_gain, fpm, A.pcl_gs, A.pcl_gph, &minutes, &nm, &gal, err,
                      (int)sizeof(err)) != 0) {
            set_status(1, err);
            return;
        }
        add_result("Time %.1f min", minutes);
        add_result("Dist %.1f nm", nm);
        add_result("Fuel %.1f gal", gal);
        if (clamped) {
            set_status(1, "outside the table, clamped");
        }
        break;
    }
    case P_CRUISE: {
        double tas = 0.0;
        double gph = 0.0;
        int c1 = 0;
        int c2 = 0;
        query_from(&q, A.cr_pa, A.cr_oat, 0, 0, A.cr_pwr, 1);
        if (acp_lookup(p, TAB_CRUISE_KTAS, &q, &tas, &c1, err, (int)sizeof(err)) != 0) {
            set_status(1, err);
            return;
        }
        if (acp_lookup(p, TAB_CRUISE_GPH, &q, &gph, &c2, err, (int)sizeof(err)) != 0) {
            set_status(1, err);
            return;
        }
        add_result("TAS %.0f kt", tas);
        add_result("Flow %.1f gph", gph);
        if (c1 || c2) {
            set_status(1, "outside the table, clamped");
        }
        break;
    }
    case P_WB: {
        if (A.n_wb_profiles > 0)
            break;
        av_wb_in in;
        av_wb_out wb;
        memset(&in, 0, sizeof(in));
        in.fuel_gal = A.wb_fuel;
        in.passenger_lb = A.wb_pass;
        in.passenger_arm_in = A.wb_passarm;
        in.pilot_lb = A.wb_pilot;
        in.pilot_arm_in = A.wb_parm;
        in.bag_lb = A.wb_bag;
        in.bag_arm_in = A.wb_barm;
        if (av_weight_balance(p, &in, &wb, err, (int)sizeof(err)) != 0) {
            set_status(1, err);
            return;
        }
        add_result("Weight %.0f lb", wb.weight_lb);
        add_result("CG %.2f in", wb.cg_in);
        if (p->flags & ACP_FLAG_FULL_OIL_BASE)
            add_result("Base includes full oil/unusable fuel");
        if (wb.has_max) {
            add_result("%s %.0f  %s", wb.has_acro ? "Normal max" : "Max TO",
                       wb.max_to_lb, wb.over_weight ? "OVER" : "ok");
        }
        if (wb.outside_cg < 0) {
            add_result("no CG envelope in pack");
        } else {
            add_result("CG %.2f..%.2f %s", wb.cg_forward_in, wb.cg_aft_in,
                       wb.outside_cg ? "OUT" : "in");
        }
        if (wb.has_acro) {
            add_result("Confirm seat arms from POH annotations");
            add_result("Acro %.0f lb / no baggage: %s", wb.max_acro_lb,
                       wb.acro_load_ok ? "in" : "OUT");
            add_result("Loading limits only; verify AFM");
        }
        if (wb.over_weight || wb.outside_cg == 1) {
            set_status(1, "outside a limit in this pack");
        }
        break;
    }
    default:
        break;
    }
}

static void compute_plan(void) {
    char err[64];

    if (av_plan_compute(&A.plan, current_pack(), &A.plan_out, err, (int)sizeof(err)) != 0) {
        if (A.plan_out.err[0][0]) {
            set_status(1, A.plan_out.err[0]);
        } else {
            set_status(1, err);
        }
    }
}

static void configure_selected_pack(void) {
    const acp_pack *p = current_pack();
    const acp_table *cruise;
    double v;
    if (!p || A.configured_pack == A.pack_i) return;
    A.configured_pack = A.pack_i;
    A.wb_parm = 37; A.wb_barm = 95; A.wb_passarm = 37;
    A.wb_pass = 0; A.wb_bag = 0;
    if (acp_limit(p, LIM_PILOT_ARM_IN, &v)) A.wb_parm = v;
    if (acp_limit(p, LIM_PASSENGER_ARM_IN, &v)) A.wb_passarm = v;
    if (acp_limit(p, LIM_BAG_ARM_IN, &v)) A.wb_barm = v;
    if ((p->flags & (ACP_FLAG_TYPE_REFERENCE | ACP_FLAG_STRICT_PERFORMANCE)) &&
        acp_limit(p, LIM_MAX_TO_LB, &v)) A.to_wt = A.ldg_wt = v;
    cruise = acp_find_table(p, TAB_CRUISE_KTAS);
    if ((p->flags & ACP_FLAG_CRUISE_ISA) && cruise &&
        cruise->row_kind == AX_PA_FT && cruise->col_kind == AX_POWER_PCT) {
        A.cr_pa = cruise->row_axis[0];
        A.cr_pwr = cruise->col_axis[0];
        A.cr_oat = 15.0 - 0.0019812 * A.cr_pa;
        A.plan.pa_ft = A.cr_pa; A.plan.oat_c = A.cr_oat;
        A.plan.power_pct = A.cr_pwr;
    }
    if (p->flags & ACP_FLAG_CLIMB_ISA)
        A.pcl_oat = 15.0 - 0.0019812 * A.pcl_pa;
}

static void recompute(void) {
    configure_selected_pack();
    A.nresults = 0;
    if (commit_edit() != 0) {
        return;
    }
    set_status(0, "");
    if (A.page == PAGE_E6B) {
        compute_e6b();
    } else if (A.page == PAGE_PERF) {
        compute_perf();
    } else if (A.page == PAGE_PLAN) {
        compute_plan();
    }
}

static const char *e6b_name(int sub) {
    static const char *names[] = {"HDG/GS", "TAS", "ALT", "TIME", "XWIND", "CLOUD", "CLIMB", "CALC"};
    if (sub < 0 || sub >= E_COUNT) {
        return "";
    }
    return names[sub];
}

static const char *perf_name(int sub) {
    static const char *names[] = {"AIRCRAFT", "LIMITS", "TAKEOFF", "LANDING", "CLIMB", "CRUISE", "W&B"};
    if (sub < 0 || sub >= P_COUNT) {
        return "";
    }
    return names[sub];
}

static void paint_e6b_fields(av_screen *s, int row0) {
    int i;

    for (i = 0; i < A.nfields && row0 + i < 23; i++) {
        char shown[16];
        int sel = (i == A.field);
        const char *unit = A.fields[i].unit ? A.fields[i].unit : "";

        if (sel) {
            snprintf(shown, sizeof(shown), "%s", A.edit);
        } else {
            format_num(shown, (int)sizeof(shown), A.fields[i].num ? *A.fields[i].num : 0.0,
                       A.fields[i].prec);
        }
        line(s, row0 + i, sel ? AV_STYLE_SEL : AV_STYLE_NORM, "%c %-8s %8s %-4s", sel ? '>' : ' ',
             A.fields[i].label, shown, unit);
    }
}

static void paint_wind(av_screen *s) {
    int triangle = A.sub == E_WIND;
    if (!A.status_bad) {
        if (triangle) {
            e6b_wind w;
            char error[64];
            e6b_wind_triangle(A.wind_tas, A.wind_crs, A.wind_from, A.wind_kt, &w, error,
                              sizeof(error));
            line(s, 3, AV_STYLE_GOOD, "HDG %03.0f deg     GS %.1f kt", w.heading_deg, w.gs_kt);
            line(s, 4, AV_STYLE_NORM, "WCA %+.1f deg    XW %.1f kt %s", w.wca_deg,
                 fabs(w.crosswind_kt),
                 w.crosswind_kt > .05    ? "R"
                 : w.crosswind_kt < -.05 ? "L"
                                         : "");
            av_wind_triangle_graph(s, A.wind_tas, A.wind_crs, A.wind_from, A.wind_kt);
        } else {
            double hw, xw;
            char error[64];
            e6b_runway_wind(A.xw_rwy, A.xw_from, A.xw_kt, &hw, &xw, error, sizeof(error));
            line(s, 3, hw < -.05 ? AV_STYLE_WARN : AV_STYLE_NORM, "%s %.1f kt",
                 hw < -.05 ? "TAILWIND" : "HEADWIND", fabs(hw));
            line(s, 4, AV_STYLE_NORM, "CROSSWIND %.1f kt %s", fabs(xw),
                 xw > .05    ? "from RIGHT"
                 : xw < -.05 ? "from LEFT"
                             : "");
            av_crosswind_graph(s, A.xw_rwy, A.xw_from, A.xw_kt);
        }
    } else {
        line(s, 3, AV_STYLE_WARN, "CHECK INPUTS");
        line(s, 10, AV_STYLE_DIM, "No valid diagram");
    }
    memcpy(s->text[6] + 24, "SET", 3);
    for (int i = 0; i < A.nfields; i++) {
        char shown[16], panel[17];
        if (i == A.field)
            snprintf(shown, sizeof(shown), "%s", A.edit);
        else
            format_num(shown, sizeof(shown), *A.fields[i].num, A.fields[i].prec);
        snprintf(panel, sizeof(panel), "%-15.15s",
                 i == (triangle ? 2 : 1) ? "WIND FROM" : A.fields[i].label);
        memcpy(s->text[7 + 2 * i] + 24, panel, 15);
        snprintf(panel, sizeof(panel), "%c %8.8s %s", i == A.field ? '>' : ' ', shown,
                 A.fields[i].unit);
        memcpy(s->text[8 + 2 * i] + 24, panel, strlen(panel));
        s->style[8 + 2 * i] = i == A.field ? AV_STYLE_SEL : AV_STYLE_NORM;
    }
    line(s, 18, AV_STYLE_DIM, "North up | wind entered FROM");
    line(s, 19, AV_STYLE_NORM,
         triangle ? "a Air (cyan)  g Ground (green)" : "# Runway  g Along  a Across");
    line(s, 20, AV_STYLE_NORM, "w Orange arrow: air moves TO");
    line(s, 21, AV_STYLE_DIM,
         triangle       ? "Triangle auto-scales; speeds in kt"
         : A.xw_kt == 0 ? "CALM: no wind arrow"
                        : "Compass shows wind direction");
    line(s, 22, AV_STYLE_DIM, "Use same angle reference for all inputs");
}

static void paint_fields(av_screen *s, int row0) {
    int i;

    for (i = 0; i < A.nfields && row0 + i < 23; i++) {
        char shown[16];
        int sel = (i == A.field);
        if (sel) {
            snprintf(shown, sizeof(shown), "%s", A.edit);
        } else if (A.fields[i].kind == KIND_TEXT) {
            snprintf(shown, sizeof(shown), "%s", A.fields[i].text ? A.fields[i].text : "");
        } else {
            format_num(shown, (int)sizeof(shown), A.fields[i].num ? *A.fields[i].num : 0.0,
                       A.fields[i].prec);
        }
        line(s, row0 + i, sel ? AV_STYLE_SEL : AV_STYLE_NORM, "%c%-11s %s", sel ? '>' : ' ',
             A.fields[i].label, shown);
    }
}

static void paint_results(av_screen *s, int row0) {
    int i;

    for (i = 0; i < A.nresults; i++) {
        int row = row0 + i;
        if (row >= 23) {
            break;
        }
        line(s, row, AV_STYLE_NORM, "%s", A.results[i]);
    }
}

static void paint_calc(av_screen *s) {
    char shown[AV_COLS + 1];
    const char *op = "";
    if (A.calc_op == 1) {
        op = "+";
    } else if (A.calc_op == 2) {
        op = "-";
    } else if (A.calc_op == 3) {
        op = "*";
    } else if (A.calc_op == 4) {
        op = "/";
    }
    snprintf(shown, sizeof(shown), "%24s", A.calc_buf);
    if (op[0]) {
        line(s, 3, AV_STYLE_DIM, "%24s %s", "", op);
    }
    line(s, 5, AV_STYLE_TITLE, "%s", shown);
    line(s, 8, AV_STYLE_DIM, "+  -  *  /          = enter");
    line(s, 9, AV_STYLE_DIM, "C clear             BS delete");
}

static void paint_perf_identity(av_screen *s) {
    const acp_pack *p = current_pack();

    if (!p) {
        line(s, 2, AV_STYLE_WARN, "No aircraft selected");
        return;
    }
    line(s, 2, AV_STYLE_NORM, "%s %-8s %s",
         (p->flags & ACP_FLAG_TYPE_REFERENCE) ? "TYPE" : "TAIL", p->ident, p->name);
}

static void paint_aircraft(av_screen *s) {
    const acp_pack *p = current_pack();
    int i;
    int row = 3;

    if (!p) {
        line(s, 3, AV_STYLE_WARN, "No aircraft pack");
        line(s, 5, AV_STYLE_DIM, "Performance needs an aircraft pack.");
        line(s, 8, AV_STYLE_DIM, "Put an .ACP file in");
        line(s, 9, AV_STYLE_DIM, "AVIATE/ on the card.");
        return;
    }
    line(s, row++, AV_STYLE_DIM, "These numbers are for");
    line(s, row++, AV_STYLE_TITLE, "%s  %s",
         (p->flags & ACP_FLAG_TYPE_REFERENCE) ? "TYPE REF" : "TAIL", p->ident);
    line(s, row++, AV_STYLE_TITLE, "TYPE  %s", p->name);
    row++;
    if (p->note[0]) {
        line(s, row++, AV_STYLE_DIM, "%.40s", p->note);
        if (strlen(p->note) > 40) {
            line(s, row++, AV_STYLE_DIM, "%s", p->note + 40);
        }
        row++;
    }
    for (i = 0; i < A.npacks && row < 22; i++) {
        int sel = (i == A.pack_i);
        line(s, row++, sel ? AV_STYLE_SEL : AV_STYLE_NORM, "%c %-8s %s", sel ? '>' : ' ',
             A.packs[i].ident, A.packs[i].name);
    }
}

static void paint_home(av_screen *s) {
    const acp_pack *p = current_pack();

    line(s, 3, AV_STYLE_NORM, "1  E6B flight computer");
    line(s, 4, AV_STYLE_NORM, "2  Aircraft performance");
    line(s, 5, AV_STYLE_NORM, "3  Flight plan");
    line(s, 6, AV_STYLE_NORM, "4  Weight & balance");
    if (p) {
        line(s, 7, AV_STYLE_NORM, "Aircraft %s", p->ident);
        line(s, 8, AV_STYLE_NORM, "%s", p->name);
        line(s, 9, AV_STYLE_DIM, "%s", p->note);
        if (A.npacks > 1) {
            line(s, 11, AV_STYLE_DIM, "pack %d of %d   up/down", A.pack_i + 1, A.npacks);
        }
    } else {
        line(s, 7, AV_STYLE_WARN, "No pack loaded");
        line(s, 8, AV_STYLE_DIM, "E6B still runs");
    }
    line(s, 13, AV_STYLE_DIM, "Tables come from the host");
    line(s, 14, AV_STYLE_DIM, "POH preprocessor. This");
    line(s, 15, AV_STYLE_DIM, "Pico does not run an LLM.");
}

static void paint_legs(av_screen *s) {
    int i;
    int row = 3;

    line(s, row++, AV_STYLE_DIM, "0 TAS/GPH uses the table");
    if (A.plan.tas_override_kt > 0.0) {
        line(s, row++, AV_STYLE_NORM, "TAS %.0f set   GPH %.1f", A.plan_out.tas_kt, A.plan_out.gph);
    } else {
        line(s, row++, AV_STYLE_NORM, "TAS %.0f table GPH %.1f", A.plan_out.tas_kt, A.plan_out.gph);
    }
    for (i = 0; i < A.plan.n_legs && row < 20; i++) {
        const av_leg *leg = &A.plan.legs[i];
        int style = (i == A.leg_i) ? AV_STYLE_SEL : AV_STYLE_NORM;
        if (!A.plan_out.ok[i]) {
            line(s, row++, style, "%d %-5s %s", i + 1, leg->ident, A.plan_out.err[i]);
        } else {
            line(s, row++, style, "%d %-5s h%03.0f g%03.0f %2.0fm %4.1fg", i + 1, leg->ident,
                 A.plan_out.hdg[i], A.plan_out.gs[i], A.plan_out.ete_min[i], A.plan_out.fuel_gal[i]);
        }
    }
    if (row < 22) {
        line(s, row++, AV_STYLE_NORM, "Trip %.0fnm %.0fm %.1fg", A.plan_out.total_nm,
             A.plan_out.total_min, A.plan_out.trip_gal);
        line(s, row, AV_STYLE_TITLE, "Use %.1f gal w/ rsv+taxi", A.plan_out.total_gal);
    }
}

static void paint(av_screen *s) {
    const char *help = "ESC home";
    char title[AV_COLS + 1];
    int field_row = 3;
    int result_row;

    blank(s);
    if (A.page == PAGE_HOME) {
        snprintf(title, sizeof(title), "AVIATE");
        help = "1 2 3 4 or F1-F3   Q quit";
        paint_home(s);
    } else if (A.page == PAGE_E6B) {
        snprintf(title, sizeof(title), "E6B  %-8s              %d/%d", e6b_name(A.sub), A.sub + 1,
                 E_COUNT);
        help = A.sub == E_CALC ? "<> function   ESC menu" : "digits replace   <> function";
        if (A.sub == E_CALC) {
            paint_calc(s);
        } else if (A.sub == E_WIND || A.sub == E_XW) {
            paint_wind(s);
            help = "up/down field  <> function  ESC menu";
        } else {
            paint_results(s, field_row);
            result_row = field_row + A.nresults + 1;
            if (result_row < 22) {
                line(s, result_row, AV_STYLE_DIM, "SET");
            }
            paint_e6b_fields(s, result_row + 1);
        }
    } else if (A.page == PAGE_PERF) {
        snprintf(title, sizeof(title), "PERF %-10s          %d/%d", perf_name(A.sub), A.sub + 1, P_COUNT);
        if (A.sub == P_AC) {
            help = "up/down aircraft   ENTER";
            paint_aircraft(s);
        } else {
            help = "<> page   up/down field";
            paint_perf_identity(s);
            if (A.sub == P_LIM) {
                paint_results(s, 4);
            } else if (A.sub == P_WB && A.n_wb_profiles > 0) {
                line(s, 5, AV_STYLE_NORM, "Saved-aircraft weight & balance");
                line(s, 7, AV_STYLE_DIM, "Choose the exact tail in the workspace.");
                line(s, 9, AV_STYLE_NORM, "ENTER opens saved W&B profiles");
                help = "ENTER saved W&B   <> performance page";
            } else {
                paint_fields(s, 4);
                paint_results(s, 4 + A.nfields + 1);
            }
        }
    } else if (A.page == PAGE_PLAN) {
        if (A.sub == L_SETUP) {
            snprintf(title, sizeof(title), "PLAN SETUP");
            help = "0 TAS/GPH = use table";
            paint_fields(s, 3);
        } else if (A.sub == L_EDIT) {
            snprintf(title, sizeof(title), "LEG %d", A.leg_i + 1);
            help = "ENTER back to legs";
            paint_fields(s, 3);
        } else {
            snprintf(title, sizeof(title), "PLAN LEGS");
            help = "A add  D del  ENTER edit";
            paint_legs(s);
        }
    } else {
        snprintf(title, sizeof(title), "AVIATE");
    }

    line(s, 0, AV_STYLE_TITLE, "%s", title);
    line(s, 1, AV_STYLE_WARN, "%s", banner_text());
    if (A.io && A.io->aux) {
        char aux[AV_COLS + 1];
        aux[0] = 0;
        if (A.io->aux(A.io->ctx, aux, (int)sizeof(aux)) && aux[0]) {
            line(s, 23, AV_STYLE_DIM, "%s", aux);
        }
    }
    line(s, 24, A.status_bad ? AV_STYLE_WARN : AV_STYLE_NORM, "%s", A.status);
    line(s, 25, AV_STYLE_DIM, "%s", help);
}

static int accept_num_char(char c, int as_new) {
    if (c >= '0' && c <= '9') {
        return 1;
    }
    if (c == '.' && (as_new || !strchr(A.edit, '.'))) {
        return 1;
    }
    if (c == '-' && (as_new || A.edit[0] == 0)) {
        return 1;
    }
    return 0;
}

static void append_edit(char c) {
    size_t n = strlen(A.edit);
    if (n + 1 >= sizeof(A.edit)) {
        return;
    }
    A.edit[n] = c;
    A.edit[n + 1] = 0;
    A.editing = 1;
}

static int calc_value(double *v) {
    char *end = NULL;
    if (A.calc_buf[0] == 0 || strcmp(A.calc_buf, "-") == 0) {
        return -1;
    }
    *v = strtod(A.calc_buf, &end);
    if (end == A.calc_buf || (end && *end != 0)) {
        return -1;
    }
    return 0;
}

static void calc_format(void) {
    snprintf(A.calc_buf, sizeof(A.calc_buf), "%.8g", A.calc_acc);
}

static int calc_apply(void) {
    double v = 0.0;

    if (calc_value(&v) != 0) {
        set_status(1, "bad number");
        return -1;
    }
    if (A.calc_op == 0) {
        A.calc_acc = v;
        return 0;
    }
    if (A.calc_op == 1) {
        A.calc_acc += v;
    } else if (A.calc_op == 2) {
        A.calc_acc -= v;
    } else if (A.calc_op == 3) {
        A.calc_acc *= v;
    } else if (A.calc_op == 4) {
        if (v == 0.0) {
            set_status(1, "divide by zero");
            return -1;
        }
        A.calc_acc /= v;
    }
    return 0;
}

static void calc_digit(char c) {
    size_t n;

    if (A.calc_fresh) {
        A.calc_buf[0] = 0;
        A.calc_fresh = 0;
    }
    if (c == '.' && strchr(A.calc_buf, '.')) {
        return;
    }
    if (strcmp(A.calc_buf, "0") == 0 && c != '.') {
        A.calc_buf[0] = 0;
    }
    n = strlen(A.calc_buf);
    if (n + 1 >= sizeof(A.calc_buf)) {
        return;
    }
    A.calc_buf[n] = c;
    A.calc_buf[n + 1] = 0;
}

static void calc_op(int op) {
    if (!A.calc_fresh) {
        if (calc_apply() != 0) {
            return;
        }
        calc_format();
    } else if (A.calc_op == 0) {
        if (calc_value(&A.calc_acc) != 0) {
            set_status(1, "bad number");
            return;
        }
    }
    A.calc_op = op;
    A.calc_fresh = 1;
    set_status(0, "");
}

static void calc_equals(void) {
    if (calc_apply() != 0) {
        return;
    }
    A.calc_op = 0;
    calc_format();
    A.calc_fresh = 1;
    set_status(0, "");
}

static void calc_clear(void) {
    A.calc_acc = 0.0;
    A.calc_op = 0;
    A.calc_fresh = 1;
    snprintf(A.calc_buf, sizeof(A.calc_buf), "0");
    set_status(0, "");
}

static int handle_calc(int key) {
    if ((key >= '0' && key <= '9') || key == '.') {
        calc_digit((char)key);
        return 0;
    }
    if (key == AV_KEY_BACKSPACE) {
        size_t n = strlen(A.calc_buf);
        if (!A.calc_fresh && n > 0) {
            A.calc_buf[n - 1] = 0;
            if (A.calc_buf[0] == 0) {
                snprintf(A.calc_buf, sizeof(A.calc_buf), "0");
                A.calc_fresh = 1;
            }
        }
        return 0;
    }
    if (key == '+') {
        calc_op(1);
    } else if (key == '-') {
        if (A.calc_fresh || strcmp(A.calc_buf, "0") == 0) {
            A.calc_fresh = 0;
            snprintf(A.calc_buf, sizeof(A.calc_buf), "-");
        } else {
            calc_op(2);
        }
    } else if (key == '*') {
        calc_op(3);
    } else if (key == '/') {
        calc_op(4);
    } else if (key == '=' || key == AV_KEY_ENTER) {
        calc_equals();
    } else if (key == 'C') {
        calc_clear();
    }
    return 0;
}

static void add_leg(void) {
    av_leg *leg;

    if (A.plan.n_legs >= AV_MAX_LEGS) {
        set_status(1, "6 legs is the maximum");
        return;
    }
    leg = &A.plan.legs[A.plan.n_legs];
    if (A.plan.n_legs > 0) {
        *leg = A.plan.legs[A.plan.n_legs - 1];
    } else {
        memset(leg, 0, sizeof(*leg));
        leg->true_course_deg = 90.0;
        leg->dist_nm = 30.0;
    }
    snprintf(leg->ident, sizeof(leg->ident), "WP%d", A.plan.n_legs + 1);
    A.leg_i = A.plan.n_legs;
    A.plan.n_legs++;
    set_status(0, "");
}

static void delete_leg(void) {
    int i;

    if (A.plan.n_legs <= 0) {
        return;
    }
    for (i = A.leg_i; i < A.plan.n_legs - 1; i++) {
        A.plan.legs[i] = A.plan.legs[i + 1];
    }
    A.plan.n_legs--;
    if (A.leg_i >= A.plan.n_legs) {
        A.leg_i = A.plan.n_legs - 1;
    }
    if (A.leg_i < 0) {
        A.leg_i = 0;
    }
}

static int handle(int key) {
    int nsub;

    if (key >= 'a' && key <= 'z') {
        key = key - 'a' + 'A';
    }
    if (key == AV_KEY_F1 || key == '1') {
        if (A.page == PAGE_HOME || key == AV_KEY_F1) {
            abandon_edit();
            enter_page(PAGE_E6B, E_WIND);
            return 0;
        }
    }
    if (key == AV_KEY_F2 || (key == '2' && A.page == PAGE_HOME)) {
        abandon_edit();
        enter_page(PAGE_PERF, P_AC);
        return 0;
    }
    if (key == AV_KEY_F3 || (key == '3' && A.page == PAGE_HOME)) {
        abandon_edit();
        enter_page(PAGE_PLAN, L_SETUP);
        return 0;
    }
    if (A.page == PAGE_HOME && (key == 'Q' || key == AV_KEY_ESC)) {
        return 1;
    }
    if (A.page == PAGE_HOME && key == '4') {
        wb_ui_run(A.wb_profiles, A.n_wb_profiles, A.io);
        return 0;
    }
    if (A.page == PAGE_PERF && A.sub == P_WB && A.n_wb_profiles > 0 && key == AV_KEY_ENTER) {
        wb_ui_run(A.wb_profiles, A.n_wb_profiles, A.io);
        return 0;
    }
    if (key == AV_KEY_ESC) {
        abandon_edit();
        if (A.page == PAGE_PLAN && A.sub == L_EDIT) {
            enter_page(PAGE_PLAN, L_LEGS);
        } else {
            enter_page(PAGE_HOME, 0);
        }
        return 0;
    }
    if (A.page == PAGE_HOME && A.npacks > 1 && (key == AV_KEY_UP || key == AV_KEY_DOWN)) {
        A.pack_i += (key == AV_KEY_DOWN) ? 1 : -1;
        if (A.pack_i < 0) {
            A.pack_i = A.npacks - 1;
        }
        if (A.pack_i >= A.npacks) {
            A.pack_i = 0;
        }
        return 0;
    }
    if ((key == AV_KEY_LEFT || key == AV_KEY_RIGHT) && A.page != PAGE_HOME) {
        if (A.page == PAGE_PLAN && A.sub == L_EDIT) {
            return 0;
        }
        if (commit_edit() != 0) {
            return 0;
        }
        nsub = sub_count(A.page);
        A.sub += (key == AV_KEY_RIGHT) ? 1 : -1;
        if (A.sub < 0) {
            A.sub = nsub - 1;
        }
        if (A.sub >= nsub) {
            A.sub = 0;
        }
        enter_page(A.page, A.sub);
        return 0;
    }
    if (A.page == PAGE_E6B && A.sub == E_CALC) {
        return handle_calc(key);
    }
    if (A.page == PAGE_PERF && A.sub == P_AC) {
        if (A.npacks > 0 && (key == AV_KEY_UP || key == AV_KEY_DOWN)) {
            A.pack_i += (key == AV_KEY_DOWN) ? 1 : -1;
            if (A.pack_i < 0) {
                A.pack_i = A.npacks - 1;
            }
            if (A.pack_i >= A.npacks) {
                A.pack_i = 0;
            }
            return 0;
        }
        if (key == AV_KEY_ENTER && current_pack()) {
            enter_page(PAGE_PERF, P_LIM);
            return 0;
        }
        return 0;
    }
    if (A.page == PAGE_PLAN && A.sub == L_LEGS) {
        if (key == 'A') {
            add_leg();
            return 0;
        }
        if (key == 'D') {
            delete_leg();
            return 0;
        }
        if (key == AV_KEY_UP || key == AV_KEY_DOWN) {
            if (A.plan.n_legs <= 0) {
                return 0;
            }
            A.leg_i += (key == AV_KEY_DOWN) ? 1 : -1;
            if (A.leg_i < 0) {
                A.leg_i = A.plan.n_legs - 1;
            }
            if (A.leg_i >= A.plan.n_legs) {
                A.leg_i = 0;
            }
            return 0;
        }
        if (key == AV_KEY_ENTER && A.plan.n_legs > 0) {
            enter_page(PAGE_PLAN, L_EDIT);
            return 0;
        }
        return 0;
    }
    if (A.nfields > 0 && (key == AV_KEY_UP || key == AV_KEY_DOWN)) {
        if (commit_edit() != 0) {
            return 0;
        }
        A.field += (key == AV_KEY_DOWN) ? 1 : -1;
        if (A.field < 0) {
            A.field = A.nfields - 1;
        }
        if (A.field >= A.nfields) {
            A.field = 0;
        }
        load_edit();
        return 0;
    }
    if (key == AV_KEY_ENTER && A.page == PAGE_PLAN && A.sub == L_EDIT) {
        if (commit_edit() == 0) {
            enter_page(PAGE_PLAN, L_LEGS);
        }
        return 0;
    }
    if (A.nfields > 0 && key == AV_KEY_BACKSPACE) {
        size_t n = strlen(A.edit);
        A.edit_fresh = 0;
        if (n > 0) {
            A.edit[n - 1] = 0;
            A.editing = 1;
        }
        return 0;
    }
    if (A.nfields > 0 && A.fields[A.field].kind == KIND_TEXT) {
        if ((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9')) {
            if ((int)strlen(A.edit) < A.fields[A.field].text_n - 1) {
                append_edit((char)key);
            }
        }
        return 0;
    }
    if (A.nfields > 0 && accept_num_char((char)key, A.edit_fresh)) {
        if (A.edit_fresh) {
            A.edit[0] = 0;
            A.edit_fresh = 0;
        }
        append_edit((char)key);
        return 0;
    }
    return 0;
}

static void init_models(void) {
    memset(&A, 0, sizeof(A));
    A.wind_tas = 100;
    A.wind_crs = 90;
    A.wind_from = 45;
    A.wind_kt = 20;
    A.as_cas = 100;
    A.as_pa = 5000;
    A.as_oat = 15;
    A.alt_field = 1000;
    A.alt_inhg = 30.12;
    A.alt_ind = 10000;
    A.alt_oat = 15;
    A.tsd_nm = 45;
    A.tsd_gs = 90;
    A.tsd_gph = 8;
    A.xw_rwy = 270;
    A.xw_from = 300;
    A.xw_kt = 12;
    A.cb_t = 20;
    A.cb_d = 10;
    A.cl_gain = 3000;
    A.cl_fpm = 500;
    A.cl_gs = 80;
    A.cl_gph = 8;
    A.to_pa = 1000;
    A.to_oat = 10;
    A.to_wt = 2000;
    A.ldg_pa = 1000;
    A.ldg_oat = 10;
    A.ldg_wt = 2000;
    A.pcl_pa = 2000;
    A.pcl_oat = 15;
    A.pcl_gain = 4000;
    A.pcl_gs = 80;
    A.pcl_gph = 8;
    A.cr_pa = 4000;
    A.cr_oat = 10;
    A.cr_pwr = 65;
    A.wb_fuel = 20;
    A.wb_pilot = 180;
    A.wb_parm = 37;
    A.wb_bag = 10;
    A.wb_barm = 95;
    A.plan.pa_ft = 0;
    A.plan.oat_c = 15;
    A.plan.power_pct = 65;
    A.plan.reserve_min = 45;
    A.plan.taxi_gal = 1.0;
    A.plan.n_legs = 1;
    snprintf(A.plan.legs[0].ident, sizeof(A.plan.legs[0].ident), "DEST");
    A.plan.legs[0].true_course_deg = 90;
    A.plan.legs[0].dist_nm = 60;
    A.plan.legs[0].wind_from_deg = 270;
    A.plan.legs[0].wind_kt = 15;
    snprintf(A.calc_buf, sizeof(A.calc_buf), "0");
    A.calc_fresh = 1;
}

void av_ui_run(const acp_pack *packs, int npacks, const wb_profile *profiles, int nprofiles,
               const av_io *io) {
    init_models();
    A.configured_pack = -1;
    A.packs = packs;
    A.npacks = npacks;
    A.io = io;
    A.wb_profiles = profiles;
    A.n_wb_profiles = nprofiles;
    enter_page(PAGE_E6B, E_WIND);
    for (;;) {
        static av_screen screen;
        int key;

        recompute();
        paint(&screen);
        if (io->paint) {
            io->paint(io->ctx, &screen);
        }
        key = io->wait_key ? io->wait_key(io->ctx) : AV_KEY_NONE;
        if (handle(key)) {
            return;
        }
    }
}
