#ifndef AVIATE_ACP_H
#define AVIATE_ACP_H

#include <stdint.h>

/*
 * Aviate Compact Pack (ACP1), little-endian.
 *
 * The RP2040 keeps aircraft data in a few kilobytes, not a PDF. Every number
 * is an int16. Weights are whole pounds (max 32767). Speeds are whole knots.
 * Fuel, arms, CG-table values and fuel flow keep one decimal (stored x10). Fuel density, if
 * present, is stored x100. Tables are at most 8 by 6 because that is what a
 * 40-column screen and a few kilobytes of pack storage can show honestly.
 *
 * File layout:
 *   36-byte header
 *   n_limits records of 4 bytes: id u8, divisor u8, value i16
 *   n_tables:
 *     6 bytes: id, row_kind, col_kind, value_kind, n_rows, n_cols
 *     i16 row axis[n_rows], col axis[n_cols], values[n_rows * n_cols]
 *   u8 note_len, note bytes (ASCII, 80 max)
 *   crc16/ccitt-false of everything before the crc
 *
 * Flags additionally distinguish a generic type reference from a registration,
 * KCAS limit speeds, and ISA-only cruise. Type references require chart gross
 * weight for fixed-weight distance tables and reject out-of-axis lookups.
 * The device always treats a pack as something to check against the AFM/POH.
 * ACP_FLAG_PILOT_CHECKED only changes the banner wording.
 */

#define ACP_MAGIC_0 'A'
#define ACP_MAGIC_1 'C'
#define ACP_MAGIC_2 'P'
#define ACP_MAGIC_3 '1'
#define ACP_VERSION 1
#define ACP_HEADER_BYTES 36
#define ACP_MAX_BYTES 4096
#define ACP_MAX_TABLES 8
#define ACP_MAX_ROWS 8
#define ACP_MAX_COLS 6
#define ACP_LIM_SLOTS 25
#define ACP_NOTE_MAX 80

#define ACP_FLAG_NOT_FOR_FLIGHT 0x0001u
#define ACP_FLAG_PILOT_CHECKED 0x0002u
#define ACP_FLAG_TYPE_REFERENCE 0x0004u
#define ACP_FLAG_SPEEDS_CAS 0x0008u
#define ACP_FLAG_CRUISE_ISA 0x0010u
#define ACP_FLAG_STRICT_PERFORMANCE 0x0020u
#define ACP_FLAG_CLIMB_ISA 0x0040u
#define ACP_FLAG_FULL_OIL_BASE 0x0080u

enum {
    LIM_VNE = 1,
    LIM_VNO = 2,
    LIM_VA = 3,
    LIM_VS = 4,
    LIM_VSO = 5,
    LIM_VX = 6,
    LIM_VY = 7,
    LIM_VFE = 8,
    LIM_MAX_RAMP_LB = 9,
    LIM_MAX_TO_LB = 10,
    LIM_MAX_LDG_LB = 11,
    LIM_EMPTY_LB = 12,
    LIM_FUEL_GAL = 13,
    LIM_EMPTY_ARM_IN = 14,
    LIM_FUEL_ARM_IN = 15,
    LIM_CEILING_FT = 16,
    LIM_CG_FWD_IN = 17,
    LIM_CG_AFT_IN = 18,
    LIM_FUEL_PPG = 19,
    LIM_MAX_ACRO_LB = 20,
    LIM_PILOT_ARM_IN = 21,
    LIM_PASSENGER_ARM_IN = 22,
    LIM_BAG_ARM_IN = 23,
    LIM_MAX_BAG_LB = 24
};

enum {
    AX_NONE = 0,
    AX_PA_FT = 1,
    AX_OAT_C = 2,
    AX_WEIGHT_LB = 3,
    AX_POWER_PCT = 4
};

enum {
    VAL_FEET = 1,
    VAL_FPM = 2,
    VAL_KT = 3,
    VAL_GPH = 4,
    VAL_GAL = 5,
    VAL_INCHES = 6
};

enum {
    TAB_TO_ROLL = 1,
    TAB_TO_50FT = 2,
    TAB_LDG_ROLL = 3,
    TAB_LDG_50FT = 4,
    TAB_CLIMB_FPM = 5,
    TAB_CRUISE_KTAS = 6,
    TAB_CRUISE_GPH = 7,
    TAB_CG_FORWARD_IN = 8
};

typedef struct {
    uint8_t id;
    uint8_t row_kind;
    uint8_t col_kind;
    uint8_t value_kind;
    uint8_t value_divisor;
    uint8_t n_rows;
    uint8_t n_cols;
    int16_t row_axis[ACP_MAX_ROWS];
    int16_t col_axis[ACP_MAX_COLS];
    int16_t values[ACP_MAX_ROWS * ACP_MAX_COLS];
} acp_table;

typedef struct {
    uint8_t present;
    uint8_t divisor;
    int16_t raw;
} acp_lim;

typedef struct {
    char ident[9];
    char name[17];
    char note[ACP_NOTE_MAX + 1];
    uint16_t flags;
    acp_lim lim[ACP_LIM_SLOTS];
    acp_table tab[ACP_MAX_TABLES];
    uint8_t n_tabs;
} acp_pack;

typedef struct {
    int has_pa;
    int has_oat;
    int has_weight;
    int has_power;
    double pa_ft;
    double oat_c;
    double weight_lb;
    double power_pct;
} acp_query;

int acp_parse(acp_pack *out, const uint8_t *bytes, uint32_t len, char *err, int errlen);

int acp_limit(const acp_pack *pack, int id, double *value);
const char *acp_limit_label(int id);
const char *acp_limit_unit(int id);
const char *acp_table_label(int id);
const char *acp_axis_label(int kind);

const acp_table *acp_find_table(const acp_pack *pack, int table_id);

/* Bilinear (or linear) interpolation. Values outside the axes clamp and
 * *clamped is set. Clamping is reported because a POH table must not be
 * silently extended. */
int acp_lookup(const acp_pack *pack, int table_id, const acp_query *query,
               double *value, int *clamped, char *err, int errlen);

#endif
