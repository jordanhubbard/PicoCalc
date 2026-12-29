#ifndef AVIATE_BOARD_H
#define AVIATE_BOARD_H

/* PicoCalc RP2040 wiring used by the stock SD loader and LCD driver.
 * LCD is SPI1. The SD socket is SPI0. The keyboard is I2C1 at 0x1F. */

#define AVIATE_SD_SCK 18
#define AVIATE_SD_MOSI 19
#define AVIATE_SD_MISO 16
#define AVIATE_SD_CS 17

#define AVIATE_LED 25

#endif
