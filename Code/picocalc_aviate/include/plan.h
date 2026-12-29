#ifndef AVIATE_PLAN_H
#define AVIATE_PLAN_H

#include "acp.h"

#define AV_MAX_LEGS 6

typedef struct {
    char ident[6];
    double true_course_deg;
    double dist_nm;
    double wind_from_deg;
    double wind_kt;
} av_leg;

typedef struct {
    double pa_ft;
    double oat_c;
    double power_pct;
    double tas_override_kt; /* 0: use the cruise table */
    double gph_override;    /* 0: use the cruise table */
    double reserve_min;
    double taxi_gal;
    av_leg legs[AV_MAX_LEGS];
    int n_legs;
} av_plan;

typedef struct {
    int ok[AV_MAX_LEGS];
    double hdg[AV_MAX_LEGS];
    double gs[AV_MAX_LEGS];
    double wca[AV_MAX_LEGS];
    double ete_min[AV_MAX_LEGS];
    double fuel_gal[AV_MAX_LEGS];
    char err[AV_MAX_LEGS][40];
    double tas_kt;
    double gph;
    double total_nm;
    double total_min;
    double trip_gal;
    double reserve_gal;
    double total_gal;
    int any_error;
} av_plan_out;

int av_plan_compute(const av_plan *plan, const acp_pack *pack, av_plan_out *out,
                    char *err, int errlen);

typedef struct {
    double fuel_gal;
    double pilot_lb;
    double pilot_arm_in;
    double bag_lb;
    double bag_arm_in;
    double passenger_lb;
    double passenger_arm_in;
} av_wb_in;

typedef struct {
    double weight_lb;
    double moment_lb_in;
    double cg_in;
    double fuel_lb;
    double fuel_ppg;
    double max_to_lb;
    int over_weight;
    int outside_cg; /* 1 out, 0 in, -1 no envelope in the pack */
    int has_max;
    double cg_forward_in;
    double cg_aft_in;
    double max_acro_lb;
    int has_acro;
    int acro_load_ok; /* Weight/CG/no-baggage checks only, not maneuver approval. */
} av_wb_out;

int av_weight_balance(const acp_pack *pack, const av_wb_in *in, av_wb_out *out,
                      char *err, int errlen);

#endif
