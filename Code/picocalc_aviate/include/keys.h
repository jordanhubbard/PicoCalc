#ifndef AVIATE_KEYS_H
#define AVIATE_KEYS_H

/* Normalized keys. Printable ASCII passes through as itself. */
enum {
    AV_KEY_NONE = 0,
    AV_KEY_BACKSPACE = 8,
    AV_KEY_ENTER = 10,
    AV_KEY_ESC = 27,
    AV_KEY_UP = 0x80,
    AV_KEY_DOWN = 0x81,
    AV_KEY_LEFT = 0x82,
    AV_KEY_RIGHT = 0x83,
    AV_KEY_F1 = 0x84,
    AV_KEY_F2 = 0x85,
    AV_KEY_F3 = 0x86
};

#endif
