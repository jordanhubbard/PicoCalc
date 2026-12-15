#ifndef AVIATE_FAT_H
#define AVIATE_FAT_H

#include <stdint.h>

/* Read-only FAT16/FAT32, 8.3 names, one or two path components.
 * The block reader is synchronous and returns 0 on success. */

typedef struct {
    int (*read)(void *ctx, uint32_t lba, uint8_t *dst, uint32_t count);
    void *ctx;
} av_blockdev;

int av_fat_read(av_blockdev *dev, const char *path, uint8_t *dst, uint32_t cap,
                uint32_t *out_len, const char **err);

/* dir is "" or a single 8.3 directory name. names[i] is "FILE.EXT". */
int av_fat_list(av_blockdev *dev, const char *dir, char names[][13], int max_names,
                int *count, const char **err);

#endif
