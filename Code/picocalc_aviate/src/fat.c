#include "fat.h"

#include <ctype.h>
#include <string.h>

/* One mount at a time. The sector cache lives here so the Pico stack stays small. */
static uint8_t sec_buf[512];
static uint8_t fat_cache[512];
static uint32_t fat_cache_lba = 0xFFFFFFFFu;
static const char *fat_err;

#define FAT_FAIL(msg)                                                                              \
    do {                                                                                           \
        fat_err = (msg);                                                                           \
        return -1;                                                                                 \
    } while (0)

typedef struct {
    av_blockdev *dev;
    uint32_t vol_lba;
    uint8_t spc;
    uint32_t fat_size;
    uint32_t fat_lba;
    uint32_t root_lba;
    uint32_t root_sectors;
    uint32_t data_lba;
    uint32_t nclst;
    int fat_type;
    uint32_t root_cluster;
} mount;

static uint16_t ru16(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t ru32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static int read_lba(mount *m, uint32_t lba) {
    if (m->dev->read(m->dev->ctx, lba, sec_buf, 1) != 0) {
        fat_err = "sector read failed";
        return -1;
    }
    return 0;
}

static int load_fat(mount *m, uint32_t lba) {
    if (fat_cache_lba == lba) {
        return 0;
    }
    if (m->dev->read(m->dev->ctx, lba, fat_cache, 1) != 0) {
        fat_err = "FAT read failed";
        return -1;
    }
    fat_cache_lba = lba;
    return 0;
}

static int looks_like_bpb(const uint8_t *s) {
    uint8_t spc = s[13];
    if (ru16(s + 11) != 512) {
        return 0;
    }
    if (s[510] != 0x55 || s[511] != 0xAA) {
        return 0;
    }
    if (spc == 0 || (spc & (uint8_t)(spc - 1)) != 0) {
        return 0;
    }
    return 1;
}

static int fat_type_ok(uint8_t type) {
    return type == 0x01 || type == 0x04 || type == 0x06 || type == 0x0B || type == 0x0C ||
           type == 0x0E;
}

static int mount_volume(mount *m, uint32_t vol_lba) {
    uint16_t reserved;
    uint16_t root_entries;
    uint16_t total16;
    uint16_t fat16;
    uint32_t total;
    uint32_t root_sectors;
    uint32_t data_sectors;
    uint8_t nfats;

    if (read_lba(m, vol_lba) != 0) {
        return -1;
    }
    if (!looks_like_bpb(sec_buf)) {
        FAT_FAIL("volume is not FAT");
    }
    reserved = ru16(sec_buf + 14);
    nfats = sec_buf[16];
    root_entries = ru16(sec_buf + 17);
    total16 = ru16(sec_buf + 19);
    fat16 = ru16(sec_buf + 22);
    if (reserved == 0 || (nfats != 1 && nfats != 2)) {
        FAT_FAIL("BPB is not usable");
    }
    m->vol_lba = vol_lba;
    m->spc = sec_buf[13];
    m->fat_size = fat16 ? fat16 : ru32(sec_buf + 36);
    total = total16 ? total16 : ru32(sec_buf + 32);
    m->root_cluster = ru32(sec_buf + 44);
    if (m->fat_size == 0 || total == 0) {
        FAT_FAIL("BPB is missing a FAT size");
    }
    root_sectors = ((uint32_t)root_entries * 32u + 511u) / 512u;
    if (total <= (uint32_t)reserved + nfats * m->fat_size + root_sectors) {
        FAT_FAIL("volume is smaller than its metadata");
    }
    data_sectors = total - ((uint32_t)reserved + nfats * m->fat_size + root_sectors);
    m->nclst = data_sectors / m->spc;
    if (m->nclst < 4085u) {
        FAT_FAIL("FAT12 is not supported");
    }
    m->fat_type = (m->nclst < 65525u) ? 16 : 32;
    if (m->fat_type == 32 && root_entries != 0) {
        FAT_FAIL("FAT32 BPB still has a fixed root");
    }
    m->fat_lba = vol_lba + reserved;
    m->root_lba = m->fat_lba + nfats * m->fat_size;
    m->root_sectors = root_sectors;
    m->data_lba = m->root_lba + root_sectors;
    if (m->fat_type == 32 && m->root_cluster < 2) {
        FAT_FAIL("FAT32 root cluster is missing");
    }
    return 0;
}

static int mount_disk(mount *m, av_blockdev *dev) {
    int i;
    int found = 0;
    uint32_t lba = 0;

    memset(m, 0, sizeof(*m));
    m->dev = dev;
    fat_cache_lba = 0xFFFFFFFFu;
    fat_err = NULL;
    if (read_lba(m, 0) != 0) {
        return -1;
    }
    if (sec_buf[510] != 0x55 || sec_buf[511] != 0xAA) {
        FAT_FAIL("no boot signature");
    }
    for (i = 0; i < 4; i++) {
        const uint8_t *ent = sec_buf + 446 + i * 16;
        if (fat_type_ok(ent[4]) && ru32(ent + 8) != 0) {
            lba = ru32(ent + 8);
            found = 1;
            break;
        }
    }
    if (found) {
        return mount_volume(m, lba);
    }
    if (looks_like_bpb(sec_buf)) {
        return mount_volume(m, 0);
    }
    FAT_FAIL("no FAT partition");
}

static int cluster_lba(mount *m, uint32_t cluster, uint32_t *lba) {
    if (cluster < 2 || cluster >= m->nclst + 2) {
        FAT_FAIL("cluster is out of range");
    }
    *lba = m->data_lba + (cluster - 2) * m->spc;
    return 0;
}

static int fat_next(mount *m, uint32_t cluster, uint32_t *next, int *is_end) {
    *is_end = 0;
    if (m->fat_type == 16) {
        uint32_t off = cluster * 2u;
        uint16_t v;
        if (load_fat(m, m->fat_lba + off / 512u) != 0) {
            return -1;
        }
        v = (uint16_t)fat_cache[off % 512u] | ((uint16_t)fat_cache[(off % 512u) + 1] << 8);
        if (v >= 0xFFF8u) {
            *is_end = 1;
            return 0;
        }
        if (v < 2) {
            FAT_FAIL("broken FAT chain");
        }
        *next = v;
        return 0;
    }
    {
        uint32_t off = cluster * 4u;
        uint32_t v;
        if (load_fat(m, m->fat_lba + off / 512u) != 0) {
            return -1;
        }
        v = ru32(fat_cache + (off % 512u)) & 0x0FFFFFFFu;
        if (v >= 0x0FFFFFF8u) {
            *is_end = 1;
            return 0;
        }
        if (v < 2) {
            FAT_FAIL("broken FAT chain");
        }
        *next = v;
        return 0;
    }
}

static int parse_83(const char *comp, uint8_t out[11]) {
    int i;
    int ext = -1;
    char tmp[13];
    int n = 0;

    if (!comp || !comp[0]) {
        return -1;
    }
    for (i = 0; comp[i]; i++) {
        char c = comp[i];
        if (c >= 'a' && c <= 'z') {
            c = (char)(c - 'a' + 'A');
        }
        if (n >= 12) {
            return -1;
        }
        tmp[n++] = c;
    }
    tmp[n] = 0;
    for (i = 0; i < n; i++) {
        if (tmp[i] == '.') {
            if (ext >= 0) {
                return -1;
            }
            ext = i;
        }
    }
    memset(out, ' ', 11);
    if (ext < 0) {
        if (n < 1 || n > 8) {
            return -1;
        }
        memcpy(out, tmp, (size_t)n);
        return 0;
    }
    if (ext < 1 || ext > 8 || n - ext - 1 < 1 || n - ext - 1 > 3) {
        return -1;
    }
    memcpy(out, tmp, (size_t)ext);
    memcpy(out + 8, tmp + ext + 1, (size_t)(n - ext - 1));
    return 0;
}

static void format_83(const uint8_t raw[11], char dst[13]) {
    int i;
    int n = 0;

    for (i = 0; i < 8 && raw[i] != ' '; i++) {
        dst[n++] = (char)raw[i];
    }
    if (raw[8] != ' ') {
        dst[n++] = '.';
        for (i = 8; i < 11 && raw[i] != ' '; i++) {
            dst[n++] = (char)raw[i];
        }
    }
    dst[n] = 0;
}

typedef struct {
    uint32_t cluster;
    uint32_t size;
    int is_dir;
    int found;
} found_ent;

static int scan_sector(const uint8_t want[11], int want_set, found_ent *found, char names[][13],
                       int max_names, int *count, int listing) {
    int e;

    for (e = 0; e < 16; e++) {
        const uint8_t *ent = sec_buf + e * 32;
        uint8_t attr;
        uint32_t cluster;

        if (ent[0] == 0x00) {
            return 1; /* end of directory */
        }
        if (ent[0] == 0xE5) {
            continue;
        }
        attr = ent[11];
        if ((attr & 0x0F) == 0x0F) {
            continue;
        }
        /* Hidden/system metadata must not consume the bounded pack listing. */
        if (attr & 0x0E) {
            continue;
        }
        cluster = ru16(ent + 26);
        cluster |= (uint32_t)ru16(ent + 20) << 16;
        if (listing) {
            if (attr & 0x10) {
                continue;
            }
            if (*count < max_names) {
                format_83(ent, names[*count]);
                (*count)++;
            }
            continue;
        }
        if (want_set && memcmp(ent, want, 11) == 0) {
            found->cluster = cluster;
            found->size = ru32(ent + 28);
            found->is_dir = (attr & 0x10) ? 1 : 0;
            found->found = 1;
            return 1;
        }
    }
    return 0;
}

static int walk_dir(mount *m, int fixed_root, uint32_t cluster, const uint8_t want[11],
                    int want_set, found_ent *found, char names[][13], int max_names, int *count,
                    int listing) {
    int guard = 0;

    if (fixed_root) {
        uint32_t s;
        for (s = 0; s < m->root_sectors; s++) {
            int end;
            if (read_lba(m, m->root_lba + s) != 0) {
                return -1;
            }
            end = scan_sector(want, want_set, found, names, max_names, count, listing);
            if (end) {
                return 0;
            }
        }
        return 0;
    }

    while (guard++ < 64) {
        uint32_t lba;
        uint8_t s;
        int is_end = 0;
        uint32_t next = 0;

        if (cluster_lba(m, cluster, &lba) != 0) {
            return -1;
        }
        for (s = 0; s < m->spc; s++) {
            int end;
            if (read_lba(m, lba + s) != 0) {
                return -1;
            }
            end = scan_sector(want, want_set, found, names, max_names, count, listing);
            if (end) {
                return 0;
            }
        }
        if (fat_next(m, cluster, &next, &is_end) != 0) {
            return -1;
        }
        if (is_end) {
            return 0;
        }
        cluster = next;
    }
    FAT_FAIL("directory chain is too long");
}

static int find_in(mount *m, int fixed_root, uint32_t cluster, const char *comp, found_ent *found) {
    uint8_t name[11];

    if (parse_83(comp, name) != 0) {
        FAT_FAIL("name is not 8.3");
    }
    memset(found, 0, sizeof(*found));
    return walk_dir(m, fixed_root, cluster, name, 1, found, NULL, 0, NULL, 0);
}

static int read_chain(mount *m, uint32_t cluster, uint32_t size, uint8_t *dst, uint32_t cap,
                      uint32_t *out_len) {
    uint32_t got = 0;
    int guard = 0;

    if (size > cap) {
        FAT_FAIL("file is larger than the pack buffer");
    }
    if (size == 0) {
        *out_len = 0;
        return 0;
    }
    while (got < size && guard++ < 64) {
        uint32_t lba;
        uint8_t s;
        int is_end = 0;
        uint32_t next = 0;

        if (cluster_lba(m, cluster, &lba) != 0) {
            return -1;
        }
        for (s = 0; s < m->spc && got < size; s++) {
            uint32_t chunk;
            if (read_lba(m, lba + s) != 0) {
                return -1;
            }
            chunk = size - got;
            if (chunk > 512) {
                chunk = 512;
            }
            memcpy(dst + got, sec_buf, chunk);
            got += chunk;
        }
        if (got >= size) {
            *out_len = got;
            return 0;
        }
        if (fat_next(m, cluster, &next, &is_end) != 0) {
            return -1;
        }
        if (is_end) {
            FAT_FAIL("file ended early");
        }
        cluster = next;
    }
    FAT_FAIL("file chain is too long");
}

static int open_parent(mount *m, const char *path, char *leaf, int leaf_n, int *fixed_root,
                       uint32_t *cluster) {
    const char *slash = NULL;
    const char *p;
    char dir[13];
    int n = 0;
    found_ent found;

    for (p = path; *p; p++) {
        if (*p == '/') {
            if (slash) {
                FAT_FAIL("only one directory level is supported");
            }
            slash = p;
        }
    }
    if (!slash) {
        if ((int)strlen(path) >= leaf_n) {
            FAT_FAIL("name is too long");
        }
        memcpy(leaf, path, strlen(path) + 1);
        *fixed_root = (m->fat_type == 16) ? 1 : 0;
        *cluster = m->root_cluster;
        return 0;
    }
    if (slash == path || slash[1] == 0) {
        FAT_FAIL("path is empty");
    }
    n = (int)(slash - path);
    if (n >= (int)sizeof(dir)) {
        FAT_FAIL("directory name is too long");
    }
    memcpy(dir, path, (size_t)n);
    dir[n] = 0;
    if ((int)strlen(slash + 1) >= leaf_n) {
        FAT_FAIL("name is too long");
    }
    memcpy(leaf, slash + 1, strlen(slash + 1) + 1);
    if (find_in(m, m->fat_type == 16, m->root_cluster, dir, &found) != 0) {
        return -1;
    }
    if (!found.found || !found.is_dir) {
        FAT_FAIL("directory was not found");
    }
    *fixed_root = 0;
    *cluster = found.cluster;
    return 0;
}

static void set_err(const char **err) {
    if (err) {
        *err = fat_err ? fat_err : "FAT error";
    }
}

int av_fat_read(av_blockdev *dev, const char *path, uint8_t *dst, uint32_t cap, uint32_t *out_len,
                const char **err) {
    mount m;
    char leaf[13];
    int fixed = 0;
    uint32_t cluster = 0;
    found_ent found;

    if (err) {
        *err = NULL;
    }
    if (!dev || !dev->read || !path || !dst || !out_len) {
        fat_err = "bad arguments";
        set_err(err);
        return -1;
    }
    if (mount_disk(&m, dev) != 0) {
        set_err(err);
        return -1;
    }
    if (open_parent(&m, path, leaf, (int)sizeof(leaf), &fixed, &cluster) != 0) {
        set_err(err);
        return -1;
    }
    if (find_in(&m, fixed, cluster, leaf, &found) != 0) {
        set_err(err);
        return -1;
    }
    if (!found.found || found.is_dir) {
        fat_err = "file was not found";
        set_err(err);
        return -1;
    }
    if (read_chain(&m, found.cluster, found.size, dst, cap, out_len) != 0) {
        set_err(err);
        return -1;
    }
    return 0;
}

int av_fat_list(av_blockdev *dev, const char *dir, char names[][13], int max_names, int *count,
                const char **err) {
    mount m;
    int fixed = 0;
    uint32_t cluster = 0;
    found_ent found;

    if (err) {
        *err = NULL;
    }
    if (!dev || !dev->read || !names || max_names <= 0 || !count) {
        fat_err = "bad arguments";
        set_err(err);
        return -1;
    }
    *count = 0;
    if (mount_disk(&m, dev) != 0) {
        set_err(err);
        return -1;
    }
    if (!dir || dir[0] == 0) {
        fixed = (m.fat_type == 16) ? 1 : 0;
        cluster = m.root_cluster;
    } else {
        if (find_in(&m, m.fat_type == 16, m.root_cluster, dir, &found) != 0) {
            set_err(err);
            return -1;
        }
        if (!found.found || !found.is_dir) {
            fat_err = "directory was not found";
            set_err(err);
            return -1;
        }
        fixed = 0;
        cluster = found.cluster;
    }
    if (walk_dir(&m, fixed, cluster, NULL, 0, NULL, names, max_names, count, 1) != 0) {
        set_err(err);
        return -1;
    }
    return 0;
}
