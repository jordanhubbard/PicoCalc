#ifndef AVIATE_UI_H
#define AVIATE_UI_H

#include "acp.h"
#include "screen.h"
#include "wb.h"

typedef struct {
    void (*paint)(void *ctx, const av_screen *screen);
    int (*wait_key)(void *ctx);
    /* Optional one-line status such as battery and SD. Return 0 to skip. */
    int (*aux)(void *ctx, char *buf, int n);
    void *ctx;
} av_io;

/* Blocks until the user leaves the home screen. packs may be NULL. */
void av_ui_run(const acp_pack *packs, int npacks, const wb_profile *profiles, int nprofiles,
               const av_io *io);
void wb_ui_run(const wb_profile *profiles, int nprofiles, const av_io *io);

#endif
