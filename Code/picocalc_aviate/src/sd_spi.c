#include "sd_spi.h"

#include "board.h"

#include "hardware/gpio.h"
#include "hardware/spi.h"
#include "pico/stdlib.h"

static int sd_ready;
static int sd_block;
static const char *sd_err = "SD not started";

const char *sd_last_error(void) {
    return sd_err ? sd_err : "";
}

static uint8_t xfer(uint8_t b) {
    uint8_t in = 0xFF;
    spi_write_read_blocking(spi0, &b, &in, 1);
    return in;
}

static void cs_high(void) {
    gpio_put(AVIATE_SD_CS, 1);
    xfer(0xFF);
}

static void cs_low(void) {
    gpio_put(AVIATE_SD_CS, 0);
    xfer(0xFF);
}

/* CRC7 with the stop bit, matching CMD0 = 0x95 and CMD8 = 0x87. */
static uint8_t crc7(const uint8_t *data, int n) {
    uint8_t crc = 0;
    int i;
    int bit;

    for (i = 0; i < n; i++) {
        uint8_t b = data[i];
        for (bit = 0; bit < 8; bit++) {
            uint8_t in = (uint8_t)((b >> (7 - bit)) & 1u);
            uint8_t cbit = (uint8_t)((crc >> 6) & 1u);
            crc = (uint8_t)((crc << 1) & 0x7Fu);
            if (in ^ cbit) {
                crc ^= 0x09;
            }
        }
    }
    return (uint8_t)((crc << 1) | 1u);
}

static uint8_t sd_cmd(uint8_t cmd, uint32_t arg) {
    uint8_t frame[5];
    int i;

    frame[0] = (uint8_t)(0x40 | cmd);
    frame[1] = (uint8_t)(arg >> 24);
    frame[2] = (uint8_t)(arg >> 16);
    frame[3] = (uint8_t)(arg >> 8);
    frame[4] = (uint8_t)arg;

    cs_high();
    cs_low();
    for (i = 0; i < 5; i++) {
        xfer(frame[i]);
    }
    xfer(crc7(frame, 5));
    for (i = 0; i < 16; i++) {
        uint8_t r = xfer(0xFF);
        if ((r & 0x80) == 0) {
            return r;
        }
    }
    return 0xFF;
}

static int wait_token(void) {
    uint32_t start = time_us_32();

    while ((time_us_32() - start) < 250000u) {
        uint8_t t = xfer(0xFF);
        if (t == 0xFE) {
            return 0;
        }
        if (t != 0xFF) {
            sd_err = "SD data token error";
            return -1;
        }
    }
    sd_err = "SD data timeout";
    return -1;
}

static int read_block(uint32_t lba, uint8_t *dst) {
    uint32_t arg = sd_block ? lba : lba * 512u;
    uint8_t r = sd_cmd(17, arg);
    int i;

    if (r != 0x00) {
        sd_err = "SD read command failed";
        cs_high();
        return -1;
    }
    if (wait_token() != 0) {
        cs_high();
        return -1;
    }
    for (i = 0; i < 512; i++) {
        dst[i] = xfer(0xFF);
    }
    xfer(0xFF);
    xfer(0xFF);
    cs_high();
    return 0;
}

int sd_read(void *ctx, uint32_t lba, uint8_t *dst, uint32_t count) {
    uint32_t i;

    (void)ctx;
    if (!sd_ready) {
        sd_err = "SD is not mounted";
        return -1;
    }
    for (i = 0; i < count; i++) {
        if (read_block(lba + i, dst + i * 512u) != 0) {
            return -1;
        }
    }
    return 0;
}

int sd_init(void) {
    int i;
    uint32_t start;
    uint8_t r;
    uint8_t ocr[4];

    sd_ready = 0;
    sd_block = 0;
    sd_err = "SD not started";

    spi_init(spi0, 200 * 1000);
    spi_set_format(spi0, 8, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);
    gpio_set_function(AVIATE_SD_SCK, GPIO_FUNC_SPI);
    gpio_set_function(AVIATE_SD_MOSI, GPIO_FUNC_SPI);
    gpio_set_function(AVIATE_SD_MISO, GPIO_FUNC_SPI);
    gpio_pull_up(AVIATE_SD_MISO);
    gpio_init(AVIATE_SD_CS);
    gpio_set_dir(AVIATE_SD_CS, GPIO_OUT);
    gpio_put(AVIATE_SD_CS, 1);

    sleep_ms(10);
    for (i = 0; i < 10; i++) {
        xfer(0xFF);
    }

    r = 0xFF;
    for (i = 0; i < 20; i++) {
        r = sd_cmd(0, 0);
        if (r == 0x01) {
            break;
        }
        sleep_ms(10);
    }
    if (r != 0x01) {
        sd_err = "SD did not enter idle";
        cs_high();
        return -1;
    }

    r = sd_cmd(8, 0x1AAu);
    if (r != 0x01) {
        sd_err = "SD card is not v2";
        cs_high();
        return -1;
    }
    for (i = 0; i < 4; i++) {
        ocr[i] = xfer(0xFF);
    }
    cs_high();
    if (ocr[3] != 0xAA) {
        sd_err = "SD voltage check failed";
        return -1;
    }

    start = time_us_32();
    r = 0xFF;
    while ((time_us_32() - start) < 1000000u) {
        if (sd_cmd(55, 0) > 0x01) {
            sd_err = "SD CMD55 failed";
            cs_high();
            return -1;
        }
        r = sd_cmd(41, 0x40000000u);
        if (r == 0x00) {
            break;
        }
        sleep_ms(20);
    }
    if (r != 0x00) {
        sd_err = "SD left idle too slowly";
        cs_high();
        return -1;
    }

    r = sd_cmd(58, 0);
    if (r != 0x00) {
        sd_err = "SD OCR read failed";
        cs_high();
        return -1;
    }
    for (i = 0; i < 4; i++) {
        ocr[i] = xfer(0xFF);
    }
    cs_high();
    sd_block = (ocr[0] & 0x40) ? 1 : 0;
    if (!sd_block) {
        if (sd_cmd(16, 512) != 0x00) {
            sd_err = "SD block length rejected";
            cs_high();
            return -1;
        }
        cs_high();
    }

    spi_set_baudrate(spi0, 10 * 1000 * 1000);
    sd_ready = 1;
    sd_err = "";
    return 0;
}
