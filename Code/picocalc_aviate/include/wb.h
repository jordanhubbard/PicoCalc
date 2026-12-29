#ifndef AVIATE_WB_H
#define AVIATE_WB_H

#include <stddef.h>
#include <stdint.h>

#define WB_STATIONS 12
#define WB_TANKS 4
#define WB_ENVELOPE 32
#define WB_CURVE 16
#define WB_GROUPS 8
#define WB_RULES 8
#define WB_MAX_BYTES 8192
#define WB_PROFILES 4

enum { WB_RAMP, WB_TAKEOFF, WB_LANDING, WB_ZERO_FUEL, WB_PHASES };
enum { WB_OCCUPANT, WB_BAGGAGE, WB_EQUIPMENT };
enum { WB_SCOPE_TAKEOFF = 1, WB_SCOPE_POSITIVE_ARMS = 2 };
enum {
    WB_WEIGHT = 1,
    WB_CG = 2,
    WB_RANGE = 4,
    WB_STATION = 8,
    WB_CAPACITY = 16,
    WB_IMBALANCE = 32,
    WB_CREW = 64,
    WB_MISSING = 128
};

typedef struct {
    double weight, forward, aft;
} wb_envelope_row;
typedef struct {
    double gallons, moment;
} wb_curve_row;
typedef struct {
    char name[25];
    double arm, maximum; /* maximum < 0: unknown; zero is a real limit */
    uint8_t kind, crew, required;
} wb_station;
typedef struct {
    char name[25];
    double capacity, density, arm;
    uint8_t ncurve;
    wb_curve_row curve[WB_CURVE];
} wb_tank;
typedef struct {
    char name[25];
    uint16_t members;
    double maximum;
} wb_group;
typedef struct {
    char name[25];
    uint8_t members;
    double maximum;
} wb_rule;

typedef struct {
    uint8_t enabled;
    /* Added mass = base_lb + (onboard_qt - reference_qt) * density. */
    double reference_qt, base_lb, density, arm, minimum_qt, maximum_qt, default_qt;
} wb_oil;

/* A bounded offline snapshot, never an assertion of current source review. */
typedef struct {
    char registration[9], name[41], basis[81], fingerprint[65];
    double empty_weight, empty_moment, maximum[WB_PHASES];
    uint8_t not_applicable, minimum_crew;
    uint8_t nstations, ntanks, nenvelope, ngroups, nrules;
    wb_station stations[WB_STATIONS];
    wb_tank tanks[WB_TANKS];
    wb_envelope_row envelope[WB_ENVELOPE];
    wb_group groups[WB_GROUPS];
    wb_rule rules[WB_RULES];
    /* WBP1 version 2 extensions; version 1 profiles leave these zero. */
    uint8_t scope;
    uint16_t editable_arms, missing_arms;
    wb_oil oil;
    double acro_maximum;
    double default_station[WB_STATIONS], default_fuel[WB_TANKS];
    /* WBP1 version 3: optional chart-derived seat endpoint arms. */
    uint16_t seat_arms;
    double forward_arm[WB_STATIONS], aft_arm[WB_STATIONS];
} wb_profile;

typedef struct {
    double station[WB_STATIONS];
    /* Explicit per-tank states. No automatic tank selection or burn order. */
    double ramp[WB_TANKS], taxi[WB_TANKS], trip[WB_TANKS];
    double arm[WB_STATIONS], oil_qt, acrobatic;
    uint16_t arm_set;
} wb_load;
typedef struct {
    double weight, moment, cg, forward, aft, margin;
    unsigned problems;
    int has_envelope;
} wb_condition;
typedef struct {
    wb_condition phase[WB_PHASES];
    unsigned problems;
    int path_ok, path_checked, has_failure;
    wb_condition failure;
    double failure_progress;
    char detail[64];
} wb_result;

int wb_validate(const wb_profile *p, char *err, int n);
int wb_parse(wb_profile *p, const uint8_t *bytes, size_t size, char *err, int n);
void wb_load_init(const wb_profile *p, wb_load *load);
int wb_limits(const wb_profile *p, double weight, double *forward, double *aft);
int wb_compute(const wb_profile *p, const wb_load *load, wb_result *out, char *err, int n);
/* 0..1 follows ramp -> takeoff -> landing, with takeoff at 0.5. */
int wb_point(const wb_profile *p, const wb_load *load, double progress, wb_condition *out);

#endif
