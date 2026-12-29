#include "acp.h"

#include <stdio.h>
#include <string.h>

static int fail(char *err, int errlen, const char *msg) {
    if (err && errlen > 0) {
        snprintf(err, (size_t)errlen, "%s", msg);
    }
    return -1;
}

static uint16_t ru16(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static int16_t ri16(const uint8_t *p) {
    return (int16_t)ru16(p);
}

static uint16_t crc16(const uint8_t *data, uint32_t len) {
    uint16_t crc = 0xFFFF;
    uint32_t i;
    int b;

    for (i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (b = 0; b < 8; b++) {
            if (crc & 0x8000) {
                crc = (uint16_t)((crc << 1) ^ 0x1021);
            } else {
                crc = (uint16_t)(crc << 1);
            }
        }
    }
    return crc;
}

static void copy_field(char *dst, int dstlen, const uint8_t *src, int n) {
    int i;
    int end = n;

    if (end > dstlen - 1) {
        end = dstlen - 1;
    }
    for (i = 0; i < end; i++) {
        char c = (char)src[i];
        if (c == 0) {
            break;
        }
        dst[i] = c;
    }
    dst[i] = 0;
}

static int divisor_for_kind(uint8_t kind) {
    if (kind == VAL_GPH || kind == VAL_GAL || kind == VAL_INCHES) {
        return 10;
    }
    if (kind == VAL_FEET || kind == VAL_FPM || kind == VAL_KT) {
        return 1;
    }
    return 0;
}

int acp_parse(acp_pack *out, const uint8_t *bytes, uint32_t len, char *err, int errlen) {
    uint16_t version;
    uint16_t flags;
    uint16_t body;
    uint32_t i;
    uint8_t nlim;
    uint8_t ntab;
    uint8_t note_len;
    int t;

    if (!out) {
        return fail(err, errlen, "no output");
    }
    memset(out, 0, sizeof(*out));
    if (!bytes || len < ACP_HEADER_BYTES + 3) {
        return fail(err, errlen, "pack is too small");
    }
    if (bytes[0] != ACP_MAGIC_0 || bytes[1] != ACP_MAGIC_1 ||
        bytes[2] != ACP_MAGIC_2 || bytes[3] != ACP_MAGIC_3) {
        return fail(err, errlen, "not an ACP1 pack");
    }
    version = ru16(bytes + 4);
    flags = ru16(bytes + 6);
    nlim = bytes[32];
    ntab = bytes[33];
    body = ru16(bytes + 34);
    if (version != ACP_VERSION) {
        return fail(err, errlen, "unsupported pack version");
    }
    if ((uint32_t)ACP_HEADER_BYTES + body + 2u != len) {
        return fail(err, errlen, "pack length does not match the header");
    }
    if (crc16(bytes, len - 2) != ru16(bytes + len - 2)) {
        return fail(err, errlen, "pack checksum failed");
    }
    if (nlim > 24 || ntab > ACP_MAX_TABLES) {
        return fail(err, errlen, "pack has too many records");
    }

    copy_field(out->ident, (int)sizeof(out->ident), bytes + 8, 8);
    copy_field(out->name, (int)sizeof(out->name), bytes + 16, 16);
    out->flags = flags;

    i = ACP_HEADER_BYTES;
    for (t = 0; t < nlim; t++) {
        uint8_t id;
        uint8_t div;
        if (i + 4 > len - 2) {
            return fail(err, errlen, "limit record is truncated");
        }
        id = bytes[i];
        div = bytes[i + 1];
        if (id == 0 || id >= ACP_LIM_SLOTS) {
            return fail(err, errlen, "limit id is out of range");
        }
        if (div != 1 && div != 10 && div != 100) {
            return fail(err, errlen, "limit divisor is not 1, 10, or 100");
        }
        if (out->lim[id].present) {
            return fail(err, errlen, "duplicate limit");
        }
        out->lim[id].present = 1;
        out->lim[id].divisor = div;
        out->lim[id].raw = ri16(bytes + i + 2);
        i += 4;
    }

    for (t = 0; t < ntab; t++) {
        acp_table *tab = &out->tab[t];
        int r;
        int c;
        int cells;
        int div;

        if (i + 6 > len - 2) {
            return fail(err, errlen, "table header is truncated");
        }
        tab->id = bytes[i];
        tab->row_kind = bytes[i + 1];
        tab->col_kind = bytes[i + 2];
        tab->value_kind = bytes[i + 3];
        tab->n_rows = bytes[i + 4];
        tab->n_cols = bytes[i + 5];
        i += 6;
        div = divisor_for_kind(tab->value_kind);
        if (div == 0) {
            return fail(err, errlen, "unknown table value kind");
        }
        tab->value_divisor = (uint8_t)div;
        if (tab->n_rows < 1 || tab->n_rows > ACP_MAX_ROWS ||
            tab->n_cols < 1 || tab->n_cols > ACP_MAX_COLS) {
            return fail(err, errlen, "table is larger than the device allows");
        }
        if (tab->col_kind == AX_NONE && tab->n_cols != 1) {
            return fail(err, errlen, "a one-axis table needs one column");
        }
        cells = (int)tab->n_rows * (int)tab->n_cols;
        if (i + (uint32_t)(tab->n_rows + tab->n_cols + cells) * 2u > len - 2) {
            return fail(err, errlen, "table body is truncated");
        }
        for (r = 0; r < tab->n_rows; r++) {
            tab->row_axis[r] = ri16(bytes + i);
            i += 2;
            if (r > 0 && tab->row_axis[r] <= tab->row_axis[r - 1]) {
                return fail(err, errlen, "table rows are not increasing");
            }
        }
        for (c = 0; c < tab->n_cols; c++) {
            tab->col_axis[c] = ri16(bytes + i);
            i += 2;
            if (tab->col_kind != AX_NONE && c > 0 && tab->col_axis[c] <= tab->col_axis[c - 1]) {
                return fail(err, errlen, "table columns are not increasing");
            }
        }
        for (r = 0; r < cells; r++) {
            tab->values[r] = ri16(bytes + i);
            i += 2;
        }
        for (r = 0; r < t; r++) {
            if (out->tab[r].id == tab->id) {
                return fail(err, errlen, "duplicate table");
            }
        }
    }
    out->n_tabs = ntab;

    if (i >= len - 2) {
        return fail(err, errlen, "note is missing");
    }
    note_len = bytes[i++];
    if (note_len > ACP_NOTE_MAX || i + note_len != len - 2) {
        return fail(err, errlen, "note length does not match the pack");
    }
    memcpy(out->note, bytes + i, note_len);
    out->note[note_len] = 0;
    return 0;
}

int acp_limit(const acp_pack *pack, int id, double *value) {
    if (!pack || !value || id <= 0 || id >= ACP_LIM_SLOTS) {
        return 0;
    }
    if (!pack->lim[id].present || pack->lim[id].divisor == 0) {
        return 0;
    }
    *value = (double)pack->lim[id].raw / (double)pack->lim[id].divisor;
    return 1;
}

const char *acp_limit_label(int id) {
    switch (id) {
    case LIM_VNE: return "Vne";
    case LIM_VNO: return "Vno";
    case LIM_VA: return "Va";
    case LIM_VS: return "Vs";
    case LIM_VSO: return "Vso";
    case LIM_VX: return "Vx";
    case LIM_VY: return "Vy";
    case LIM_VFE: return "Vfe";
    case LIM_MAX_RAMP_LB: return "Max ramp";
    case LIM_MAX_TO_LB: return "Max TO";
    case LIM_MAX_LDG_LB: return "Max ldg";
    case LIM_EMPTY_LB: return "Empty";
    case LIM_FUEL_GAL: return "Fuel";
    case LIM_EMPTY_ARM_IN: return "Empty arm";
    case LIM_FUEL_ARM_IN: return "Fuel arm";
    case LIM_CEILING_FT: return "Ceiling";
    case LIM_CG_FWD_IN: return "CG fwd";
    case LIM_CG_AFT_IN: return "CG aft";
    case LIM_FUEL_PPG: return "Fuel dens";
    case LIM_MAX_ACRO_LB: return "Max acro";
    case LIM_PILOT_ARM_IN: return "Pilot arm";
    case LIM_PASSENGER_ARM_IN: return "Rear arm";
    case LIM_BAG_ARM_IN: return "Bag arm";
    case LIM_MAX_BAG_LB: return "Max bag";
    default: return "Limit";
    }
}

const char *acp_limit_unit(int id) {
    switch (id) {
    case LIM_VNE:
    case LIM_VNO:
    case LIM_VA:
    case LIM_VS:
    case LIM_VSO:
    case LIM_VX:
    case LIM_VY:
    case LIM_VFE:
        return "kt";
    case LIM_MAX_RAMP_LB:
    case LIM_MAX_TO_LB:
    case LIM_MAX_LDG_LB:
    case LIM_EMPTY_LB:
    case LIM_MAX_ACRO_LB:
    case LIM_MAX_BAG_LB:
        return "lb";
    case LIM_FUEL_GAL:
        return "gal";
    case LIM_EMPTY_ARM_IN:
    case LIM_FUEL_ARM_IN:
    case LIM_CG_FWD_IN:
    case LIM_CG_AFT_IN:
    case LIM_PILOT_ARM_IN:
    case LIM_PASSENGER_ARM_IN:
    case LIM_BAG_ARM_IN:
        return "in";
    case LIM_CEILING_FT:
        return "ft";
    case LIM_FUEL_PPG:
        return "lb/gal";
    default:
        return "";
    }
}

const char *acp_table_label(int id) {
    switch (id) {
    case TAB_TO_ROLL: return "TO ground roll";
    case TAB_TO_50FT: return "TO over 50 ft";
    case TAB_LDG_ROLL: return "LDG ground roll";
    case TAB_LDG_50FT: return "LDG over 50 ft";
    case TAB_CLIMB_FPM: return "Climb";
    case TAB_CRUISE_KTAS: return "Cruise TAS";
    case TAB_CRUISE_GPH: return "Cruise flow";
    case TAB_CG_FORWARD_IN: return "CG forward";
    default: return "Table";
    }
}

const char *acp_axis_label(int kind) {
    switch (kind) {
    case AX_NONE: return "none";
    case AX_PA_FT: return "pressure altitude";
    case AX_OAT_C: return "temperature";
    case AX_WEIGHT_LB: return "weight";
    case AX_POWER_PCT: return "power";
    default: return "axis";
    }
}

const acp_table *acp_find_table(const acp_pack *pack, int table_id) {
    int i;

    if (!pack) {
        return NULL;
    }
    for (i = 0; i < pack->n_tabs; i++) {
        if (pack->tab[i].id == table_id) {
            return &pack->tab[i];
        }
    }
    return NULL;
}

static int bracket(const int16_t *axis, int n, double x, int *i0, double *t, int *clamped) {
    int i;

    if (n <= 0) {
        return -1;
    }
    if (n == 1) {
        *i0 = 0;
        *t = 0.0;
        if (x != (double)axis[0]) {
            *clamped = 1;
        }
        return 0;
    }
    if (x <= (double)axis[0]) {
        *i0 = 0;
        *t = 0.0;
        if (x < (double)axis[0]) {
            *clamped = 1;
        }
        return 0;
    }
    if (x >= (double)axis[n - 1]) {
        *i0 = n - 2;
        *t = 1.0;
        if (x > (double)axis[n - 1]) {
            *clamped = 1;
        }
        return 0;
    }
    for (i = 0; i < n - 1; i++) {
        if (x <= (double)axis[i + 1]) {
            double span = (double)axis[i + 1] - (double)axis[i];
            *i0 = i;
            *t = (span == 0.0) ? 0.0 : (x - (double)axis[i]) / span;
            return 0;
        }
    }
    return -1;
}

static int axis_value(const acp_query *query, int kind, double *out, char *err, int errlen) {
    switch (kind) {
    case AX_NONE:
        *out = 0.0;
        return 0;
    case AX_PA_FT:
        if (!query->has_pa) {
            return fail(err, errlen, "need pressure altitude");
        }
        *out = query->pa_ft;
        return 0;
    case AX_OAT_C:
        if (!query->has_oat) {
            return fail(err, errlen, "need temperature");
        }
        *out = query->oat_c;
        return 0;
    case AX_WEIGHT_LB:
        if (!query->has_weight) {
            return fail(err, errlen, "need weight");
        }
        *out = query->weight_lb;
        return 0;
    case AX_POWER_PCT:
        if (!query->has_power) {
            return fail(err, errlen, "need power");
        }
        *out = query->power_pct;
        return 0;
    default:
        return fail(err, errlen, "unknown axis");
    }
}

int acp_lookup(const acp_pack *pack, int table_id, const acp_query *query,
               double *value, int *clamped, char *err, int errlen) {
    const acp_table *tab;
    double row_x;
    double col_x;
    double tr;
    double tc;
    int ir;
    int ic;
    int local_clamp = 0;
    double v00;
    double v01;
    double v10;
    double v11;
    double result;

    if (clamped) {
        *clamped = 0;
    }
    if (!value || !query) {
        return fail(err, errlen, "no output");
    }
    tab = acp_find_table(pack, table_id);
    if (!tab) {
        return fail(err, errlen, "table is not in this pack");
    }
    if ((pack->flags & (ACP_FLAG_TYPE_REFERENCE | ACP_FLAG_STRICT_PERFORMANCE)) &&
        table_id >= TAB_TO_ROLL && table_id <= TAB_LDG_50FT &&
        tab->row_kind != AX_WEIGHT_LB && tab->col_kind != AX_WEIGHT_LB) {
        double fixed_weight;
        if (!acp_limit(pack, LIM_MAX_TO_LB, &fixed_weight) ||
            !query->has_weight || query->weight_lb != fixed_weight) {
            return fail(err, errlen, "use reference gross weight");
        }
    }
    if (((pack->flags & ACP_FLAG_CRUISE_ISA) &&
         (table_id == TAB_CRUISE_KTAS || table_id == TAB_CRUISE_GPH)) ||
        ((pack->flags & ACP_FLAG_CLIMB_ISA) && table_id == TAB_CLIMB_FPM)) {
        double isa = 15.0 - 0.0019812 * query->pa_ft;
        double delta = query->oat_c - isa;
        if (!query->has_pa || !query->has_oat || delta < -0.6 || delta > 0.6) {
            return fail(err, errlen, "table needs ISA temperature");
        }
    }
    if (axis_value(query, tab->row_kind, &row_x, err, errlen) != 0) {
        return -1;
    }
    if (axis_value(query, tab->col_kind, &col_x, err, errlen) != 0) {
        return -1;
    }
    if (bracket(tab->row_axis, tab->n_rows, row_x, &ir, &tr, &local_clamp) != 0) {
        return fail(err, errlen, "row axis is empty");
    }
    if (bracket(tab->col_axis, tab->n_cols, col_x, &ic, &tc, &local_clamp) != 0) {
        return fail(err, errlen, "column axis is empty");
    }

    if (local_clamp && table_id <= TAB_CRUISE_GPH &&
        (pack->flags & (ACP_FLAG_TYPE_REFERENCE | ACP_FLAG_STRICT_PERFORMANCE))) {
        return fail(err, errlen, "outside reference table");
    }
    v00 = (double)tab->values[ir * tab->n_cols + ic];
    v01 = (double)tab->values[ir * tab->n_cols + (tab->n_cols == 1 ? ic : ic + 1)];
    v10 = (double)tab->values[(tab->n_rows == 1 ? ir : ir + 1) * tab->n_cols + ic];
    v11 = (double)tab->values[(tab->n_rows == 1 ? ir : ir + 1) * tab->n_cols +
                              (tab->n_cols == 1 ? ic : ic + 1)];
    result = (v00 * (1.0 - tc) + v01 * tc) * (1.0 - tr) +
             (v10 * (1.0 - tc) + v11 * tc) * tr;
    if (tab->value_divisor == 0) {
        return fail(err, errlen, "table divisor is missing");
    }
    *value = result / (double)tab->value_divisor;
    if (clamped) {
        *clamped = local_clamp;
    }
    return 0;
}
