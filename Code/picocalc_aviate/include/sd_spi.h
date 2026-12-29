#ifndef AVIATE_SD_SPI_H
#define AVIATE_SD_SPI_H

#include <stdint.h>

/* SPI0 SD reader for the PicoCalc socket. 0 on success. */
int sd_init(void);
const char *sd_last_error(void);
int sd_read(void *ctx, uint32_t lba, uint8_t *dst, uint32_t count);

#endif
