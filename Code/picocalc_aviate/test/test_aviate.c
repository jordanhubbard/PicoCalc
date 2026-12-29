#include "acp.h"
#include "demo_pack.h"
#include "e6b.h"
#include "fat.h"
#include "plan.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                      \
            fails++;                                                                               \
        }                                                                                          \
    } while (0)

static int near(double a, double b, double tol) {
    double d = a - b;
    if (d < 0) {
        d = -d;
    }
    return d <= tol;
}

static uint8_t *read_all(const char *path, uint32_t *len) {
    FILE *f = fopen(path, "rb");
    long n;
    uint8_t *buf;

    if (!f) {
        fprintf(stderr, "cannot open %s\n", path);
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    rewind(f);
    buf = malloc((size_t)n);
    if (!buf || fread(buf, 1, (size_t)n, f) != (size_t)n) {
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *len = (uint32_t)n;
    return buf;
}

static void test_e6b(void) {
    e6b_wind w;
    double v = 0.0;
    double v2 = 0.0;
    double v3 = 0.0;
    char err[80];
    double isa;

    CHECK(e6b_wind_triangle(100, 90, 45, 20, &w, err, (int)sizeof(err)) == 0);
    CHECK(near(w.wca_deg, -8.130102, 0.02));
    CHECK(near(w.heading_deg, 81.869898, 0.02));
    CHECK(near(w.gs_kt, 84.852814, 0.05));
    CHECK(near(w.headwind_kt, 14.142136, 0.05));
    CHECK(near(w.crosswind_kt, -14.142136, 0.05));

    CHECK(e6b_wind_triangle(100, 90, 90, 20, &w, err, (int)sizeof(err)) == 0);
    CHECK(near(w.gs_kt, 80.0, 0.001));
    CHECK(near(w.heading_deg, 90.0, 0.001));

    CHECK(e6b_wind_triangle(100, 90, 270, 20, &w, err, (int)sizeof(err)) == 0);
    CHECK(near(w.gs_kt, 120.0, 0.001));

    CHECK(e6b_wind_triangle(100, 0, 90, 20, &w, err, (int)sizeof(err)) == 0);
    CHECK(near(w.wca_deg, 11.536959, 0.02));
    CHECK(near(w.heading_deg, 11.536959, 0.02));
    CHECK(near(w.gs_kt, 97.979590, 0.05));

    CHECK(e6b_wind_triangle(120, 90, 240, 30, &w, err, (int)sizeof(err)) == 0);
    CHECK(near(w.wca_deg, 7.180756, 0.02));
    CHECK(near(w.heading_deg, 97.180756, 0.02));
    CHECK(near(w.gs_kt, 145.039571, 0.05));

    CHECK(e6b_wind_triangle(50, 90, 0, 100, &w, err, (int)sizeof(err)) != 0);

    CHECK(e6b_tas_from_cas(100, 0, 15, &v, err, (int)sizeof(err)) == 0);
    CHECK(near(v, 100.0, 0.01));
    CHECK(e6b_tas_from_cas(100, 10000, -4.8, &v, err, (int)sizeof(err)) == 0);
    CHECK(near(v, 116.369969, 0.02));
    CHECK(e6b_tas_from_cas(120, 5000, 5, &v, err, (int)sizeof(err)) == 0);
    CHECK(near(v, 129.252046, 0.02));

    CHECK(e6b_density_altitude(5000, 25, &v, err, (int)sizeof(err)) == 0);
    CHECK(near(v, 7388.72, 0.1));
    isa = 15.0 - E6B_LAPSE_C_PER_FT * 8000.0;
    CHECK(e6b_density_altitude(8000, isa, &v, err, (int)sizeof(err)) == 0);
    CHECK(near(v, 8000.0, 0.05));

    CHECK(e6b_pressure_altitude(1000, 30.12, &v, err, (int)sizeof(err)) == 0);
    CHECK(near(v, 800.0, 0.01));
    CHECK(e6b_true_altitude(10000, 0, 15, &v, err, (int)sizeof(err)) == 0);
    CHECK(near(v, 10738.3226, 0.05));
    isa = 15.0 - E6B_LAPSE_C_PER_FT * 10000.0;
    CHECK(e6b_true_altitude(10000, 500, isa, &v, err, (int)sizeof(err)) == 0);
    CHECK(near(v, 10000.0, 0.05));

    CHECK(e6b_time_speed_distance(45, 90, 8, &v, &v2, err, (int)sizeof(err)) == 0);
    CHECK(near(v, 30.0, 0.01));
    CHECK(near(v2, 4.0, 0.01));

    CHECK(e6b_runway_wind(270, 300, 12, &v, &v2, err, (int)sizeof(err)) == 0);
    CHECK(near(v, 10.392305, 0.02));
    CHECK(near(v2, 6.0, 0.02));

    CHECK(e6b_cloud_base_agl(20, 10, &v, err, (int)sizeof(err)) == 0);
    CHECK(near(v, 4000.0, 0.01));
    CHECK(e6b_cloud_base_agl(10, 12, &v, err, (int)sizeof(err)) != 0);

    CHECK(e6b_climb(3000, 500, 80, 10, &v, &v2, &v3, err, (int)sizeof(err)) == 0);
    CHECK(near(v, 6.0, 0.01));
    CHECK(near(v2, 8.0, 0.01));
    CHECK(near(v3, 1.0, 0.01));
}

static void test_pack(const char *path) {
    uint8_t *file = NULL;
    uint32_t len = 0;
    acp_pack pack;
    char err[80];
    acp_query q;
    double v = 0.0;
    int clamped = 0;
    av_plan plan;
    av_plan_out pout;
    av_wb_in win;
    av_wb_out wb;

    file = read_all(path, &len);
    CHECK(file != NULL);
    if (!file) {
        return;
    }
    CHECK(len == aviate_demo_pack_len);
    CHECK(memcmp(file, aviate_demo_pack, len) == 0);
    CHECK(acp_parse(&pack, file, len, err, (int)sizeof(err)) == 0);
    CHECK(strcmp(pack.ident, "AVEX") == 0);
    CHECK(pack.flags & ACP_FLAG_NOT_FOR_FLIGHT);
    CHECK(acp_limit(&pack, LIM_VNE, &v) == 1);
    CHECK(near(v, 140.0, 0.01));
    CHECK(acp_limit(&pack, LIM_FUEL_GAL, &v) == 1);
    CHECK(near(v, 40.0, 0.01));
    CHECK(acp_limit(&pack, LIM_EMPTY_ARM_IN, &v) == 1);
    CHECK(near(v, 40.0, 0.01));

    memset(&q, 0, sizeof(q));
    q.has_pa = 1;
    q.pa_ft = 1000;
    q.has_oat = 1;
    q.oat_c = 10;
    CHECK(acp_lookup(&pack, TAB_TO_ROLL, &q, &v, &clamped, err, (int)sizeof(err)) == 0);
    CHECK(near(v, 937.5, 0.05));
    CHECK(clamped == 0);
    CHECK(acp_lookup(&pack, TAB_TO_50FT, &q, &v, &clamped, err, (int)sizeof(err)) == 0);
    CHECK(near(v, 1437.5, 0.05));

    q.pa_ft = 0;
    q.oat_c = 0;
    CHECK(acp_lookup(&pack, TAB_TO_ROLL, &q, &v, &clamped, err, (int)sizeof(err)) == 0);
    CHECK(near(v, 800.0, 0.01));
    CHECK(acp_lookup(&pack, TAB_LDG_ROLL, &q, &v, &clamped, err, (int)sizeof(err)) == 0);
    CHECK(near(v, 500.0, 0.01));

    q.pa_ft = -100;
    CHECK(acp_lookup(&pack, TAB_TO_ROLL, &q, &v, &clamped, err, (int)sizeof(err)) == 0);
    CHECK(near(v, 800.0, 0.01));
    CHECK(clamped == 1);

    q.pa_ft = 1000;
    q.has_oat = 0;
    CHECK(acp_lookup(&pack, TAB_CLIMB_FPM, &q, &v, &clamped, err, (int)sizeof(err)) == 0);
    CHECK(near(v, 665.0, 0.05));
    q.pa_ft = 4000;
    CHECK(acp_lookup(&pack, TAB_CLIMB_FPM, &q, &v, &clamped, err, (int)sizeof(err)) == 0);
    CHECK(near(v, 560.0, 0.01));

    memset(&q, 0, sizeof(q));
    q.has_pa = 1;
    q.pa_ft = 0;
    q.has_power = 1;
    q.power_pct = 65;
    CHECK(acp_lookup(&pack, TAB_CRUISE_KTAS, &q, &v, &clamped, err, (int)sizeof(err)) == 0);
    CHECK(near(v, 105.0, 0.01));
    CHECK(acp_lookup(&pack, TAB_CRUISE_GPH, &q, &v, &clamped, err, (int)sizeof(err)) == 0);
    CHECK(near(v, 7.0, 0.01));

    file[len / 2] ^= 0xFF;
    CHECK(acp_parse(&pack, file, len, err, (int)sizeof(err)) != 0);
    file[len / 2] ^= 0xFF;
    CHECK(acp_parse(&pack, file, len - 1, err, (int)sizeof(err)) != 0);
    CHECK(acp_parse(&pack, file, len, err, (int)sizeof(err)) == 0);

    memset(&plan, 0, sizeof(plan));
    plan.tas_override_kt = 100;
    plan.gph_override = 10;
    plan.reserve_min = 30;
    plan.taxi_gal = 1.5;
    plan.n_legs = 1;
    plan.legs[0].true_course_deg = 90;
    plan.legs[0].dist_nm = 80;
    plan.legs[0].wind_from_deg = 90;
    plan.legs[0].wind_kt = 20;
    CHECK(av_plan_compute(&plan, NULL, &pout, err, (int)sizeof(err)) == 0);
    CHECK(near(pout.gs[0], 80.0, 0.01));
    CHECK(near(pout.ete_min[0], 60.0, 0.01));
    CHECK(near(pout.trip_gal, 10.0, 0.01));
    CHECK(near(pout.total_gal, 16.5, 0.01));

    memset(&plan, 0, sizeof(plan));
    plan.pa_ft = 0;
    plan.power_pct = 65;
    plan.reserve_min = 30;
    plan.taxi_gal = 1;
    plan.n_legs = 1;
    plan.legs[0].true_course_deg = 90;
    plan.legs[0].dist_nm = 105;
    plan.legs[0].wind_kt = 0;
    CHECK(av_plan_compute(&plan, &pack, &pout, err, (int)sizeof(err)) == 0);
    CHECK(near(pout.tas_kt, 105.0, 0.01));
    CHECK(near(pout.gph, 7.0, 0.01));
    CHECK(near(pout.total_min, 60.0, 0.05));
    CHECK(near(pout.trip_gal, 7.0, 0.05));
    CHECK(near(pout.total_gal, 11.5, 0.05));

    memset(&win, 0, sizeof(win));
    win.fuel_gal = 10;
    win.pilot_lb = 180;
    win.pilot_arm_in = 37;
    CHECK(av_weight_balance(&pack, &win, &wb, err, (int)sizeof(err)) == 0);
    CHECK(near(wb.weight_lb, 1740.0, 0.01));
    CHECK(near(wb.cg_in, 39.965517, 0.001));
    CHECK(wb.over_weight == 0);
    CHECK(wb.outside_cg == 0);
    win.pilot_lb = 2000;
    win.fuel_gal = 0;
    CHECK(av_weight_balance(&pack, &win, &wb, err, (int)sizeof(err)) == 0);
    CHECK(wb.over_weight == 1);

    free(file);
}

enum { BPS = 512, SPC = 1, RESERVED = 1, NFATS = 2, ROOT_ENT = 512, FAT_SECS = 16, NCLUST = 4086 };
enum { ROOT_SECS = 32, TOTAL = 1 + NFATS * FAT_SECS + ROOT_SECS + NCLUST };

static void put16(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void put_dirent(uint8_t *e, const char *name11, uint8_t attr, uint32_t cluster, uint32_t size) {
    memset(e, 0, 32);
    memcpy(e, name11, 11);
    e[11] = attr;
    put16(e + 20, (cluster >> 16) & 0xFFFF);
    put16(e + 26, cluster & 0xFFFF);
    put32(e + 28, size);
}

static void write_bpb(uint8_t *sec) {
    memset(sec, 0, BPS);
    sec[0] = 0xEB;
    sec[1] = 0x3C;
    sec[2] = 0x90;
    memcpy(sec + 3, "AVIATE  ", 8);
    put16(sec + 11, BPS);
    sec[13] = SPC;
    put16(sec + 14, RESERVED);
    sec[16] = NFATS;
    put16(sec + 17, ROOT_ENT);
    put16(sec + 19, TOTAL);
    sec[21] = 0xF8;
    put16(sec + 22, FAT_SECS);
    memcpy(sec + 54, "FAT16   ", 8);
    sec[510] = 0x55;
    sec[511] = 0xAA;
}

static uint8_t *build_fat16(uint32_t *sectors_out) {
    uint8_t *img = calloc((size_t)TOTAL * BPS, 1);
    uint8_t *fat;
    uint8_t *root;
    uint8_t *dir;
    uint8_t *file;
    uint32_t i;
    const uint32_t data = RESERVED + NFATS * FAT_SECS + ROOT_SECS;

    if (!img) {
        return NULL;
    }
    write_bpb(img);
    fat = img + RESERVED * BPS;
    put16(fat + 0, 0xFFF8);
    put16(fat + 2, 0xFFFF);
    put16(fat + 4, 0xFFFF); /* cluster 2, directory */
    put16(fat + 6, 4);      /* cluster 3 -> 4 */
    put16(fat + 8, 0xFFFF); /* cluster 4 */
    put16(fat + 10, 0xFFFF);
    memcpy(img + (RESERVED + FAT_SECS) * BPS, fat, (size_t)FAT_SECS * BPS);

    root = img + (RESERVED + NFATS * FAT_SECS) * BPS;
    put_dirent(root, "AVIATE     ", 0x10, 2, 0);
    put_dirent(root + 32, "NOTE    TXT", 0x20, 5, 5);

    dir = img + (data + 0) * BPS;
    put_dirent(dir, "_AVEX~1 ACP", 0x22, 3, 600); /* macOS metadata */
    put_dirent(dir + 32, "AVEX    ACP", 0x20, 3, 600);
    file = img + (data + 1) * BPS;
    for (i = 0; i < 600; i++) {
        file[i] = (uint8_t)(i * 3 + 1);
    }
    memcpy(img + (data + 3) * BPS, "hello", 5);
    *sectors_out = TOTAL;
    return img;
}

typedef struct {
    uint8_t *img;
    uint32_t sectors;
} disk;

static int read_img(void *ctx, uint32_t lba, uint8_t *dst, uint32_t count) {
    disk *d = ctx;
    if (lba + count > d->sectors) {
        return -1;
    }
    memcpy(dst, d->img + ((size_t)lba * BPS), (size_t)count * BPS);
    return 0;
}

static void test_fat16(uint8_t *img, uint32_t sectors) {
    disk d;
    av_blockdev dev;
    uint8_t buf[600];
    uint32_t len = 0;
    const char *err = NULL;
    char names[4][13];
    int count = 0;
    uint32_t i;

    d.img = img;
    d.sectors = sectors;
    dev.read = read_img;
    dev.ctx = &d;
    if (av_fat_read(&dev, "AVIATE/AVEX.ACP", buf, sizeof(buf), &len, &err) != 0) {
        fprintf(stderr, "fat read: %s\n", err ? err : "?");
        fails++;
        return;
    }
    CHECK(len == 600);
    for (i = 0; i < 600; i++) {
        if (buf[i] != (uint8_t)(i * 3 + 1)) {
            fprintf(stderr, "fat byte %u is %u\n", i, buf[i]);
            fails++;
            break;
        }
    }
    CHECK(av_fat_read(&dev, "aviate/avex.acp", buf, sizeof(buf), &len, &err) == 0);
    CHECK(av_fat_read(&dev, "NOTE.TXT", buf, sizeof(buf), &len, &err) == 0);
    CHECK(len == 5);
    CHECK(memcmp(buf, "hello", 5) == 0);
    CHECK(av_fat_read(&dev, "NOPE.TXT", buf, sizeof(buf), &len, &err) != 0);
    CHECK(av_fat_list(&dev, "AVIATE", names, 1, &count, &err) == 0);
    CHECK(count == 1);
    CHECK(strcmp(names[0], "AVEX.ACP") == 0);
}

static void test_fat16_mbr(const uint8_t *vol) {
    uint8_t *img = calloc((size_t)(64 + TOTAL) * BPS, 1);
    uint8_t *ent;

    CHECK(img != NULL);
    if (!img) {
        return;
    }
    ent = img + 446;
    ent[4] = 0x06;
    put32(ent + 8, 64);
    put32(ent + 12, TOTAL);
    img[510] = 0x55;
    img[511] = 0xAA;
    memcpy(img + 64 * BPS, vol, (size_t)TOTAL * BPS);
    test_fat16(img, 64 + TOTAL);
    free(img);
}

static int read32(void *ctx, uint32_t lba, uint8_t *dst, uint32_t count) {
    uint8_t **slots = ctx;
    uint32_t i;

    if (count != 1) {
        return -1;
    }
    /* slots: 0 MBR, 1 BPB, 2 FAT, 3 root dir, 4 file. LBAs are fixed below. */
    if (lba == 0) {
        i = 0;
    } else if (lba == 64) {
        i = 1;
    } else if (lba == 96) {
        i = 2;
    } else if (lba == 1120) {
        i = 3;
    } else if (lba == 1121) {
        i = 4;
    } else {
        return -1;
    }
    memcpy(dst, slots[i], 512);
    return 0;
}

static void test_fat32(void) {
    uint8_t mbr[512];
    uint8_t bpb[512];
    uint8_t fat[512];
    uint8_t dir[512];
    uint8_t file[512];
    uint8_t *slots[5];
    av_blockdev dev;
    uint8_t buf[16];
    uint32_t len = 0;
    const char *err = NULL;
    const uint32_t reserved = 32;
    const uint32_t fat_secs = 512;
    const uint32_t total = reserved + 2 * fat_secs + 65525;

    memset(mbr, 0, sizeof(mbr));
    memset(bpb, 0, sizeof(bpb));
    memset(fat, 0, sizeof(fat));
    memset(dir, 0, sizeof(dir));
    memset(file, 0, sizeof(file));
    mbr[446 + 4] = 0x0C;
    put32(mbr + 446 + 8, 64);
    put32(mbr + 446 + 12, total);
    mbr[510] = 0x55;
    mbr[511] = 0xAA;

    bpb[0] = 0xEB;
    bpb[1] = 0x58;
    bpb[2] = 0x90;
    put16(bpb + 11, 512);
    bpb[13] = 1;
    put16(bpb + 14, (uint16_t)reserved);
    bpb[16] = 2;
    bpb[21] = 0xF8;
    put32(bpb + 32, total);
    put32(bpb + 36, fat_secs);
    put32(bpb + 44, 2);
    memcpy(bpb + 82, "FAT32   ", 8);
    bpb[510] = 0x55;
    bpb[511] = 0xAA;

    put32(fat + 0, 0x0FFFFFF8);
    put32(fat + 4, 0x0FFFFFFF);
    put32(fat + 8, 0x0FFFFFFF);
    put32(fat + 12, 0x0FFFFFFF);
    put_dirent(dir, "HELLO   TXT", 0x20, 3, 5);
    memcpy(file, "hello", 5);

    slots[0] = mbr;
    slots[1] = bpb;
    slots[2] = fat;
    slots[3] = dir;
    slots[4] = file;
    dev.read = read32;
    dev.ctx = slots;
    if (av_fat_read(&dev, "HELLO.TXT", buf, sizeof(buf), &len, &err) != 0) {
        fprintf(stderr, "fat32: %s\n", err ? err : "?");
        fails++;
        return;
    }
    CHECK(len == 5);
    CHECK(memcmp(buf, "hello", 5) == 0);
}

static void test_reference(const char *path) {
    uint32_t len = 0;
    uint8_t *bytes = read_all(path, &len);
    acp_pack pack;
    acp_query q;
    av_plan plan;
    av_plan_out out;
    double v, gross;
    int clamp;
    char err[80];
    CHECK(bytes != NULL);
    if (!bytes) return;
    CHECK(acp_parse(&pack, bytes, len, err, sizeof(err)) == 0);
    free(bytes);
    CHECK(pack.flags & ACP_FLAG_TYPE_REFERENCE);
    CHECK(!(pack.flags & ACP_FLAG_PILOT_CHECKED));
    CHECK(acp_limit(&pack, LIM_MAX_TO_LB, &gross));
    CHECK(!pack.lim[LIM_EMPTY_LB].present);
    CHECK(!pack.lim[LIM_EMPTY_ARM_IN].present);
    memset(&q, 0, sizeof(q));
    q.has_pa = q.has_oat = q.has_weight = q.has_power = 1;
    q.pa_ft = 2000; q.oat_c = 20; q.weight_lb = gross;
    CHECK(acp_lookup(&pack, TAB_TO_ROLL, &q, &v, &clamp, err, sizeof(err)) == 0);
    CHECK(near(v, gross == 1800 ? 578 : 1083, 0.001));
    q.pa_ft = 1000; q.oat_c = 10;
    CHECK(acp_lookup(&pack, TAB_TO_ROLL, &q, &v, &clamp, err, sizeof(err)) == 0);
    CHECK(near(v, gross == 1800 ? 515.5 : 903.75, 0.001));
    q.weight_lb = gross - 100;
    CHECK(acp_lookup(&pack, TAB_TO_ROLL, &q, &v, &clamp, err, sizeof(err)) != 0);
    q.weight_lb = gross; q.pa_ft = 4500;
    CHECK(acp_lookup(&pack, TAB_TO_ROLL, &q, &v, &clamp, err, sizeof(err)) != 0);
    q.pa_ft = 4000; q.oat_c = 20;
    CHECK(acp_lookup(&pack, TAB_LDG_50FT, &q, &v, &clamp, err, sizeof(err)) == 0);
    CHECK(near(v, gross == 1800 ? 1141 : 1278, 0.001));
    q.pa_ft = 5000; q.oat_c = 5; q.power_pct = gross == 1800 ? 75 : 66;
    CHECK(acp_lookup(&pack, TAB_CRUISE_KTAS, &q, &v, &clamp, err, sizeof(err)) == 0);
    CHECK(near(v, gross == 1800 ? 128 : 127, 0.001));
    CHECK(acp_lookup(&pack, TAB_CRUISE_GPH, &q, &v, &clamp, err, sizeof(err)) == 0);
    CHECK(near(v, gross == 1800 ? 9.6 : 9.7, 0.001));
    q.oat_c = 15;
    CHECK(acp_lookup(&pack, TAB_CRUISE_KTAS, &q, &v, &clamp, err, sizeof(err)) != 0);
    memset(&plan, 0, sizeof(plan));
    plan.pa_ft = 5000; plan.oat_c = 5; plan.power_pct = gross == 1800 ? 75 : 66;
    CHECK(av_plan_compute(&plan, &pack, &out, err, sizeof(err)) == 0);
    plan.pa_ft = 10000; plan.oat_c = -5;
    CHECK(av_plan_compute(&plan, &pack, &out, err, sizeof(err)) != 0);
}

static void test_n198jj(const char *path) {
    uint32_t len = 0;
    uint8_t *bytes = read_all(path, &len);
    acp_pack p;
    acp_query q;
    av_wb_in in;
    av_wb_out wb;
    char err[80];
    double v;
    int clamp;
    CHECK(bytes != NULL);
    if (!bytes) return;
    CHECK(acp_parse(&p, bytes, len, err, sizeof(err)) == 0);
    free(bytes);
    CHECK(strcmp(p.ident, "N198JJ") == 0);
    CHECK(!(p.flags & ACP_FLAG_TYPE_REFERENCE));
    CHECK(!(p.flags & ACP_FLAG_PILOT_CHECKED));
    CHECK(p.flags & ACP_FLAG_STRICT_PERFORMANCE);
    CHECK(p.flags & ACP_FLAG_FULL_OIL_BASE);
    CHECK(p.n_tabs == 8);
    CHECK(acp_limit(&p, LIM_EMPTY_LB, &v) && v == 1340);
    CHECK(acp_limit(&p, LIM_EMPTY_ARM_IN, &v) && near(v, 11.8, 0.001));
    memset(&q, 0, sizeof(q));
    q.has_pa = q.has_oat = q.has_weight = q.has_power = 1;
    q.pa_ft = 2000; q.oat_c = 20; q.weight_lb = 1950;
    CHECK(acp_lookup(&p, TAB_TO_ROLL, &q, &v, &clamp, err, sizeof(err)) == 0);
    CHECK(v == 678); /* POH 4-3, 1950 lb, not the 1800 lb generic chart. */
    CHECK(acp_lookup(&p, TAB_LDG_50FT, &q, &v, &clamp, err, sizeof(err)) == 0);
    CHECK(v == 1178);
    q.pa_ft = 1000; q.oat_c = 0;
    CHECK(acp_lookup(&p, TAB_TO_50FT, &q, &v, &clamp, err, sizeof(err)) == 0);
    CHECK(v == 1016); /* Preserve the possible source typo, as printed. */
    q.weight_lb = 1800;
    CHECK(acp_lookup(&p, TAB_TO_ROLL, &q, &v, &clamp, err, sizeof(err)) != 0);
    q.weight_lb = 1950; q.pa_ft = 7000;
    CHECK(acp_lookup(&p, TAB_TO_ROLL, &q, &v, &clamp, err, sizeof(err)) != 0);
    q.pa_ft = 4000; q.oat_c = 7;
    CHECK(acp_lookup(&p, TAB_CLIMB_FPM, &q, &v, &clamp, err, sizeof(err)) == 0);
    CHECK(v == 940);
    q.oat_c = 20;
    CHECK(acp_lookup(&p, TAB_CLIMB_FPM, &q, &v, &clamp, err, sizeof(err)) != 0);
    q.pa_ft = 5000; q.oat_c = 5; q.power_pct = 75;
    CHECK(acp_lookup(&p, TAB_CRUISE_KTAS, &q, &v, &clamp, err, sizeof(err)) == 0);
    CHECK(v == 128);
    CHECK(acp_lookup(&p, TAB_CRUISE_GPH, &q, &v, &clamp, err, sizeof(err)) == 0);
    CHECK(near(v, 9.6, .001));
    memset(&in, 0, sizeof(in));
    CHECK(av_weight_balance(&p, &in, &wb, err, sizeof(err)) == 0);
    CHECK(wb.weight_lb == 1340 && near(wb.cg_in, 11.8, .001));
    CHECK(near(wb.cg_forward_in, 11.5, .001));
    in.pilot_lb = 180; in.pilot_arm_in = 15.9;
    in.passenger_lb = 160; in.passenger_arm_in = 44.7;
    in.fuel_gal = 20;
    CHECK(av_weight_balance(&p, &in, &wb, err, sizeof(err)) == 0);
    CHECK(wb.weight_lb == 1800);
    CHECK(near(wb.moment_lb_in, 28946, .001));
    CHECK(near(wb.cg_forward_in, 13.5, .001));
    CHECK(near(wb.cg_in, 28946.0 / 1800, .0001));
    CHECK(!wb.over_weight && !wb.outside_cg && wb.acro_load_ok);
    in.bag_lb = 1; in.bag_arm_in = 70;
    CHECK(av_weight_balance(&p, &in, &wb, err, sizeof(err)) == 0);
    CHECK(!wb.over_weight && !wb.acro_load_ok);
    in.bag_lb = 0; in.passenger_lb = 310;
    CHECK(av_weight_balance(&p, &in, &wb, err, sizeof(err)) == 0);
    CHECK(wb.weight_lb == 1950 && !wb.over_weight && !wb.acro_load_ok);
    CHECK(near(wb.cg_forward_in, 14.7, .001));
    in.passenger_lb = 311;
    CHECK(av_weight_balance(&p, &in, &wb, err, sizeof(err)) == 0);
    CHECK(wb.over_weight && !wb.acro_load_ok);
    /* A forward-CG loading must fail the sloped limit, not use 11.5 everywhere. */
    in.passenger_lb = 0; in.pilot_lb = 460; in.pilot_arm_in = 12;
    in.fuel_gal = 0;
    CHECK(av_weight_balance(&p, &in, &wb, err, sizeof(err)) == 0);
    CHECK(wb.weight_lb == 1800 && wb.outside_cg && !wb.acro_load_ok);
    in.fuel_gal = 40.1;
    CHECK(av_weight_balance(&p, &in, &wb, err, sizeof(err)) != 0);
    in.fuel_gal = 0; in.bag_lb = 101;
    CHECK(av_weight_balance(&p, &in, &wb, err, sizeof(err)) != 0);
    in.bag_lb = 0; in.passenger_lb = -1;
    CHECK(av_weight_balance(&p, &in, &wb, err, sizeof(err)) != 0);
}

int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : "aircraft/avex_demo.acp";
    uint8_t *vol;
    uint32_t sectors = 0;

    test_e6b();
    test_pack(path);
    for (int i = 2; i < argc; i++) {
        if (strstr(argv[i], "N198JJ")) test_n198jj(argv[i]);
        else test_reference(argv[i]);
    }
    vol = build_fat16(&sectors);
    CHECK(vol != NULL);
    CHECK(TOTAL == 4151);
    CHECK(sectors == TOTAL);
    if (vol) {
        test_fat16(vol, sectors);
        test_fat16_mbr(vol);
        free(vol);
    }
    test_fat32();
    if (fails) {
        fprintf(stderr, "%d checks failed\n", fails);
        return 1;
    }
    printf("aviate tests ok\n");
    return 0;
}
