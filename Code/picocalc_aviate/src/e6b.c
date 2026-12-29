#include "e6b.h"

#include <math.h>
#include <stdio.h>

static const double PI = 3.14159265358979323846;

static int fail(char *err, int errlen, const char *msg) {
    if (err && errlen > 0) {
        snprintf(err, (size_t)errlen, "%s", msg);
    }
    return -1;
}

static double norm_deg(double d) {
    d = fmod(d, 360.0);
    if (d < 0.0) {
        d += 360.0;
    }
    return d;
}

static int troposphere(double pa_ft, char *err, int errlen) {
    if (pa_ft < -2000.0 || pa_ft > 36089.0) {
        return fail(err, errlen, "altitude outside the troposphere model");
    }
    if ((E6B_LAPSE_C_PER_FT * pa_ft) >= E6B_T0_K) {
        return fail(err, errlen, "altitude outside the troposphere model");
    }
    return 0;
}

int e6b_wind_triangle(double tas_kt, double course_deg, double wind_from_deg,
                      double wind_kt, e6b_wind *out, char *err, int errlen) {
    double ang;
    double s;
    double wca;
    double gs;

    if (!out) {
        return fail(err, errlen, "no output");
    }
    if (!isfinite(tas_kt) || !isfinite(course_deg) || !isfinite(wind_from_deg) || !isfinite(wind_kt)) {
        return fail(err, errlen, "wind inputs must be finite");
    }
    if (tas_kt <= 0.0) {
        return fail(err, errlen, "TAS must be positive");
    }
    if (wind_kt < 0.0) {
        return fail(err, errlen, "wind speed cannot be negative");
    }

    course_deg = norm_deg(course_deg);
    wind_from_deg = norm_deg(wind_from_deg);
    ang = (wind_from_deg - course_deg) * (PI / 180.0);
    s = sin(ang) * wind_kt / tas_kt;
    if (s > 1.0 || s < -1.0) {
        if (s > 1.0 && s < 1.0000001) {
            s = 1.0;
        } else if (s < -1.0 && s > -1.0000001) {
            s = -1.0;
        } else {
            return fail(err, errlen, "wind exceeds TAS");
        }
    }

    wca = asin(s) * (180.0 / PI);
    gs = tas_kt * cos(wca * (PI / 180.0)) - wind_kt * cos(ang);
    if (!isfinite(gs) || !isfinite(wca) || gs <= 0.0) {
        return fail(err, errlen, "groundspeed is not positive");
    }

    out->wca_deg = wca;
    out->heading_deg = norm_deg(course_deg + wca);
    out->gs_kt = gs;
    out->headwind_kt = wind_kt * cos(ang);
    out->crosswind_kt = wind_kt * sin(ang);
    return 0;
}

int e6b_pressure_altitude(double field_ft, double altimeter_inhg, double *pa_ft,
                          char *err, int errlen) {
    if (!pa_ft) {
        return fail(err, errlen, "no output");
    }
    if (altimeter_inhg < 25.0 || altimeter_inhg > 35.0) {
        return fail(err, errlen, "altimeter setting looks wrong");
    }
    if (field_ft < -2000.0 || field_ft > 20000.0) {
        return fail(err, errlen, "field elevation looks wrong");
    }
    *pa_ft = field_ft + (E6B_STD_INHG - altimeter_inhg) * 1000.0;
    return 0;
}

int e6b_isa_c(double pressure_alt_ft, double *isa_c, char *err, int errlen) {
    if (!isa_c) {
        return fail(err, errlen, "no output");
    }
    if (troposphere(pressure_alt_ft, err, errlen) != 0) {
        return -1;
    }
    *isa_c = 15.0 - E6B_LAPSE_C_PER_FT * pressure_alt_ft;
    return 0;
}

int e6b_density_altitude(double pressure_alt_ft, double oat_c, double *da_ft,
                         char *err, int errlen) {
    double isa;

    if (!da_ft) {
        return fail(err, errlen, "no output");
    }
    if (e6b_isa_c(pressure_alt_ft, &isa, err, errlen) != 0) {
        return -1;
    }
    if (oat_c < -80.0 || oat_c > 60.0) {
        return fail(err, errlen, "temperature looks wrong");
    }
    *da_ft = pressure_alt_ft + E6B_DA_FT_PER_C * (oat_c - isa);
    return 0;
}

int e6b_tas_from_cas(double cas_kt, double pressure_alt_ft, double oat_c,
                     double *tas_kt, char *err, int errlen) {
    double delta;
    double theta;
    double sigma;
    double base;

    if (!tas_kt) {
        return fail(err, errlen, "no output");
    }
    if (cas_kt <= 0.0 || cas_kt > 400.0) {
        return fail(err, errlen, "CAS looks wrong");
    }
    if (oat_c < -80.0 || oat_c > 60.0) {
        return fail(err, errlen, "temperature looks wrong");
    }
    if (troposphere(pressure_alt_ft, err, errlen) != 0) {
        return -1;
    }

    base = 1.0 - (E6B_LAPSE_C_PER_FT * pressure_alt_ft) / E6B_T0_K;
    if (base <= 0.0) {
        return fail(err, errlen, "altitude outside the troposphere model");
    }
    delta = pow(base, E6B_PRESSURE_EXP);
    theta = (oat_c + 273.15) / E6B_T0_K;
    if (theta <= 0.0) {
        return fail(err, errlen, "temperature looks wrong");
    }
    sigma = delta / theta;
    if (sigma <= 0.0) {
        return fail(err, errlen, "density ratio is not positive");
    }
    *tas_kt = cas_kt / sqrt(sigma);
    return 0;
}

int e6b_true_altitude(double indicated_ft, double field_ft, double oat_c,
                      double *true_ft, char *err, int errlen) {
    double isa;
    double height;
    double ratio;

    if (!true_ft) {
        return fail(err, errlen, "no output");
    }
    if (oat_c < -80.0 || oat_c > 60.0) {
        return fail(err, errlen, "temperature looks wrong");
    }
    if (e6b_isa_c(indicated_ft, &isa, err, errlen) != 0) {
        return -1;
    }
    if ((isa + 273.15) == 0.0) {
        return fail(err, errlen, "ISA temperature is unusable");
    }
    height = indicated_ft - field_ft;
    ratio = (oat_c + 273.15) / (isa + 273.15);
    *true_ft = field_ft + height * ratio;
    return 0;
}

int e6b_time_speed_distance(double dist_nm, double gs_kt, double gph,
                            double *minutes, double *gal, char *err, int errlen) {
    double hours;

    if (!minutes || !gal) {
        return fail(err, errlen, "no output");
    }
    if (dist_nm < 0.0) {
        return fail(err, errlen, "distance cannot be negative");
    }
    if (gs_kt <= 0.0) {
        return fail(err, errlen, "groundspeed must be positive");
    }
    if (gph < 0.0) {
        return fail(err, errlen, "fuel flow cannot be negative");
    }
    hours = dist_nm / gs_kt;
    *minutes = hours * 60.0;
    *gal = gph * hours;
    return 0;
}

int e6b_runway_wind(double runway_deg, double wind_from_deg, double wind_kt,
                    double *headwind_kt, double *crosswind_kt, char *err, int errlen) {
    double ang;

    if (!headwind_kt || !crosswind_kt) {
        return fail(err, errlen, "no output");
    }
    if (!isfinite(runway_deg) || !isfinite(wind_from_deg) || !isfinite(wind_kt)) {
        return fail(err, errlen, "wind inputs must be finite");
    }
    if (wind_kt < 0.0) {
        return fail(err, errlen, "wind speed cannot be negative");
    }
    ang = (norm_deg(wind_from_deg) - norm_deg(runway_deg)) * (PI / 180.0);
    *headwind_kt = wind_kt * cos(ang);
    *crosswind_kt = wind_kt * sin(ang);
    return 0;
}

int e6b_cloud_base_agl(double temp_c, double dewpoint_c, double *agl_ft,
                       char *err, int errlen) {
    if (!agl_ft) {
        return fail(err, errlen, "no output");
    }
    if (dewpoint_c > temp_c) {
        return fail(err, errlen, "dewpoint is above temperature");
    }
    *agl_ft = (temp_c - dewpoint_c) * E6B_CLOUD_FT_PER_C;
    return 0;
}

int e6b_climb(double gain_ft, double fpm, double gs_kt, double gph,
              double *minutes, double *nm, double *gal, char *err, int errlen) {
    double hours;

    if (!minutes || !nm || !gal) {
        return fail(err, errlen, "no output");
    }
    if (fpm <= 0.0) {
        return fail(err, errlen, "rate must be positive");
    }
    if (gs_kt < 0.0) {
        return fail(err, errlen, "groundspeed cannot be negative");
    }
    if (gph < 0.0) {
        return fail(err, errlen, "fuel flow cannot be negative");
    }
    *minutes = fabs(gain_ft) / fpm;
    hours = *minutes / 60.0;
    *nm = gs_kt * hours;
    *gal = gph * hours;
    return 0;
}
