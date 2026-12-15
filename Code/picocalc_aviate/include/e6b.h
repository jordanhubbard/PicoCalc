#ifndef AVIATE_E6B_H
#define AVIATE_E6B_H

/*
 * Pilot E6B and standard-atmosphere helpers.
 *
 * These are the same approximations a mechanical E6B uses. They are not a
 * certified air-data computer. Angles are degrees. Wind direction is the
 * direction the wind is FROM. A positive crosswind is from the right.
 * A positive wind-correction angle is a crab to the right.
 */

#define E6B_T0_K 288.15
#define E6B_LAPSE_C_PER_FT 0.0019812
#define E6B_PRESSURE_EXP 5.2559
#define E6B_DA_FT_PER_C 120.0
#define E6B_STD_INHG 29.92
#define E6B_CLOUD_FT_PER_C 400.0
#define E6B_AVGAS_LB_PER_GAL 6.0

typedef struct {
    double wca_deg;
    double heading_deg;
    double gs_kt;
    double headwind_kt;
    double crosswind_kt;
} e6b_wind;

int e6b_wind_triangle(double tas_kt, double course_deg, double wind_from_deg,
                      double wind_kt, e6b_wind *out, char *err, int errlen);

int e6b_pressure_altitude(double field_ft, double altimeter_inhg, double *pa_ft,
                          char *err, int errlen);

int e6b_density_altitude(double pressure_alt_ft, double oat_c, double *da_ft,
                         char *err, int errlen);

int e6b_isa_c(double pressure_alt_ft, double *isa_c, char *err, int errlen);

/* CAS to TAS. Compressibility (CAS vs EAS) is omitted: it is small below
 * about 200 kt, which is the light-aircraft range this device is built for. */
int e6b_tas_from_cas(double cas_kt, double pressure_alt_ft, double oat_c,
                     double *tas_kt, char *err, int errlen);

int e6b_true_altitude(double indicated_ft, double field_ft, double oat_c,
                      double *true_ft, char *err, int errlen);

int e6b_time_speed_distance(double dist_nm, double gs_kt, double gph,
                            double *minutes, double *gal, char *err, int errlen);

int e6b_runway_wind(double runway_deg, double wind_from_deg, double wind_kt,
                    double *headwind_kt, double *crosswind_kt, char *err, int errlen);

/* (temperature - dewpoint) * 400 ft. A rule of thumb, not a ceiling forecast. */
int e6b_cloud_base_agl(double temp_c, double dewpoint_c, double *agl_ft,
                       char *err, int errlen);

/* gain_ft may be negative for a descent. fpm is the rate, always positive. */
int e6b_climb(double gain_ft, double fpm, double gs_kt, double gph,
              double *minutes, double *nm, double *gal, char *err, int errlen);

#endif
