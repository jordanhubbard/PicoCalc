#include "plan.h"

#include "e6b.h"

#include <stdio.h>
#include <string.h>

static int fail(char *err, int errlen, const char *msg) {
    if (err && errlen > 0) {
        snprintf(err, (size_t)errlen, "%s", msg);
    }
    return -1;
}

static int resolve_cruise(const av_plan *plan, const acp_pack *pack, double *tas, double *gph,
                          char *err, int errlen) {
    acp_query q;
    int clamped = 0;

    memset(&q, 0, sizeof(q));
    q.has_pa = 1;
    q.pa_ft = plan->pa_ft;
    q.has_oat = 1;
    q.oat_c = plan->oat_c;
    q.has_power = 1;
    q.power_pct = plan->power_pct;

    if (plan->tas_override_kt > 0.0) {
        *tas = plan->tas_override_kt;
    } else {
        if (acp_lookup(pack, TAB_CRUISE_KTAS, &q, tas, &clamped, err, errlen) != 0) {
            return -1;
        }
    }
    if (plan->gph_override > 0.0) {
        *gph = plan->gph_override;
    } else {
        if (acp_lookup(pack, TAB_CRUISE_GPH, &q, gph, &clamped, err, errlen) != 0) {
            return -1;
        }
    }
    if (*tas <= 0.0) {
        return fail(err, errlen, "TAS must be positive");
    }
    if (*gph < 0.0) {
        return fail(err, errlen, "fuel flow cannot be negative");
    }
    return 0;
}

int av_plan_compute(const av_plan *plan, const acp_pack *pack, av_plan_out *out,
                    char *err, int errlen) {
    int i;
    char local[64];

    if (!plan || !out) {
        return fail(err, errlen, "no plan");
    }
    memset(out, 0, sizeof(*out));
    if (plan->n_legs < 0 || plan->n_legs > AV_MAX_LEGS) {
        return fail(err, errlen, "leg count is out of range");
    }
    if (plan->reserve_min < 0.0 || plan->taxi_gal < 0.0) {
        return fail(err, errlen, "reserve and taxi cannot be negative");
    }
    if (resolve_cruise(plan, pack, &out->tas_kt, &out->gph, local, (int)sizeof(local)) != 0) {
        snprintf(out->err[0], sizeof(out->err[0]), "%s", local);
        out->any_error = 1;
        if (err && errlen > 0) {
            snprintf(err, (size_t)errlen, "%s", local);
        }
        return -1;
    }

    for (i = 0; i < plan->n_legs; i++) {
        const av_leg *leg = &plan->legs[i];
        e6b_wind wind;
        double minutes = 0.0;
        double gal = 0.0;

        if (leg->dist_nm < 0.0) {
            snprintf(out->err[i], sizeof(out->err[i]), "distance is negative");
            out->ok[i] = 0;
            out->any_error = 1;
            continue;
        }
        if (e6b_wind_triangle(out->tas_kt, leg->true_course_deg, leg->wind_from_deg,
                              leg->wind_kt, &wind, local, (int)sizeof(local)) != 0) {
            snprintf(out->err[i], sizeof(out->err[i]), "%s", local);
            out->ok[i] = 0;
            out->any_error = 1;
            continue;
        }
        if (e6b_time_speed_distance(leg->dist_nm, wind.gs_kt, out->gph, &minutes, &gal,
                                    local, (int)sizeof(local)) != 0) {
            snprintf(out->err[i], sizeof(out->err[i]), "%s", local);
            out->ok[i] = 0;
            out->any_error = 1;
            continue;
        }
        out->ok[i] = 1;
        out->hdg[i] = wind.heading_deg;
        out->gs[i] = wind.gs_kt;
        out->wca[i] = wind.wca_deg;
        out->ete_min[i] = minutes;
        out->fuel_gal[i] = gal;
        out->total_nm += leg->dist_nm;
        out->total_min += minutes;
        out->trip_gal += gal;
    }

    out->reserve_gal = out->gph * (plan->reserve_min / 60.0);
    out->total_gal = out->trip_gal + out->reserve_gal + plan->taxi_gal;
    if (out->any_error) {
        return fail(err, errlen, "one or more legs failed");
    }
    return 0;
}

int av_weight_balance(const acp_pack *pack, const av_wb_in *in, av_wb_out *out,
                      char *err, int errlen) {
    double empty_lb;
    double empty_arm;
    double fuel_arm;
    double fuel_ppg = E6B_AVGAS_LB_PER_GAL;
    double cg_fwd;
    double cg_aft;
    int have_fwd;
    int have_aft;

    if (!pack || !in || !out) {
        return fail(err, errlen, "no weight and balance input");
    }
    memset(out, 0, sizeof(*out));
    if (!acp_limit(pack, LIM_EMPTY_LB, &empty_lb) ||
        !acp_limit(pack, LIM_EMPTY_ARM_IN, &empty_arm) ||
        !acp_limit(pack, LIM_FUEL_ARM_IN, &fuel_arm)) {
        return fail(err, errlen, "pack is missing empty weight or arms");
    }
    if (in->fuel_gal < 0.0 || in->pilot_lb < 0.0 || in->bag_lb < 0.0 || in->passenger_lb < 0.0) {
        return fail(err, errlen, "weights cannot be negative");
    }
    if (acp_limit(pack, LIM_FUEL_PPG, &fuel_ppg)) {
        if (fuel_ppg <= 0.0) {
            return fail(err, errlen, "fuel density looks wrong");
        }
    }
    {
        double max_fuel, max_bag;
        if (acp_limit(pack, LIM_FUEL_GAL, &max_fuel) && in->fuel_gal > max_fuel)
            return fail(err, errlen, "fuel exceeds usable capacity");
        if (acp_limit(pack, LIM_MAX_BAG_LB, &max_bag) && in->bag_lb > max_bag)
            return fail(err, errlen, "baggage exceeds limit");
    }
    out->fuel_ppg = fuel_ppg;
    out->fuel_lb = in->fuel_gal * fuel_ppg;
    out->weight_lb = empty_lb + out->fuel_lb + in->pilot_lb + in->bag_lb + in->passenger_lb;
    out->moment_lb_in = empty_lb * empty_arm + out->fuel_lb * fuel_arm +
                        in->pilot_lb * in->pilot_arm_in + in->bag_lb * in->bag_arm_in +
                        in->passenger_lb * in->passenger_arm_in;
    if (out->weight_lb <= 0.0) {
        return fail(err, errlen, "weight is not positive");
    }
    out->cg_in = out->moment_lb_in / out->weight_lb;

    if (acp_limit(pack, LIM_MAX_TO_LB, &out->max_to_lb)) {
        out->has_max = 1;
        out->over_weight = out->weight_lb > out->max_to_lb;
    }
    have_fwd = acp_limit(pack, LIM_CG_FWD_IN, &cg_fwd);
    have_aft = acp_limit(pack, LIM_CG_AFT_IN, &cg_aft);
    if (acp_find_table(pack, TAB_CG_FORWARD_IN)) {
        acp_query q;
        int clamped;
        memset(&q, 0, sizeof(q));
        q.has_weight = 1;
        q.weight_lb = out->weight_lb;
        if (acp_lookup(pack, TAB_CG_FORWARD_IN, &q, &cg_fwd, &clamped, err, errlen))
            return -1;
        have_fwd = 1;
    }
    if (have_fwd && have_aft) {
        out->cg_forward_in = cg_fwd;
        out->cg_aft_in = cg_aft;
        out->outside_cg = (out->cg_in < cg_fwd || out->cg_in > cg_aft) ? 1 : 0;
    } else {
        out->outside_cg = -1;
    }
    if (acp_limit(pack, LIM_MAX_ACRO_LB, &out->max_acro_lb)) {
        out->has_acro = 1;
        out->acro_load_ok = out->weight_lb <= out->max_acro_lb &&
                            out->outside_cg == 0 && in->bag_lb == 0.0;
    }
    return 0;
}
