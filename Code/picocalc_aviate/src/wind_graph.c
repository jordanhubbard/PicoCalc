#include "wind_graph.h"
#include "e6b.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RAD (3.14159265358979323846 / 180.0)
#define CX 104
#define CY 144

static av_pixel point(double x, double y) {
    return (av_pixel){(int16_t)lround(x), (int16_t)lround(y)};
}
static av_pixel bearing(double degrees, double length) {
    degrees = fmod(degrees, 360);
    return point(CX + sin(degrees * RAD) * length, CY - cos(degrees * RAD) * length);
}
static void stroke(av_drawing *d, av_pixel a, av_pixel b, int ink) {
    if (d->nlines < AV_DRAW_LINES)
        d->lines[d->nlines++] = (av_stroke){a, b, (uint8_t)ink};
}
static void arrow(av_drawing *d, av_pixel a, av_pixel b, int ink) {
    double dx = b.x - a.x, dy = b.y - a.y, length = hypot(dx, dy);
    if (length < 1)
        return;
    double head = fmin(6, length * .4), ux = dx / length, uy = dy / length;
    stroke(d, a, b, ink);
    stroke(d, b, point(b.x - head * ux + head * .5 * uy, b.y - head * uy - head * .5 * ux), ink);
    stroke(d, b, point(b.x - head * ux - head * .5 * uy, b.y - head * uy + head * .5 * ux), ink);
}
static void label(av_drawing *d, int x, int y, const char *text) {
    if (d->nlabels >= AV_DRAW_LABELS)
        return;
    av_graph_label *l = &d->labels[d->nlabels++];
    l->at = point(x, y);
    l->ink = AV_INK_WHITE;
    snprintf(l->text, sizeof(l->text), "%s", text);
}
static void compass(av_drawing *d) {
    memset(d, 0, sizeof(*d));
    d->top_left = point(0, 72);
    d->bottom_right = point(183, 215);
    for (int angle = 0; angle < 360; angle += 10)
        stroke(d, bearing(angle, 56), bearing(angle + 10, 56), AV_INK_DIM);
    for (int angle = 0; angle < 360; angle += 30)
        stroke(d, bearing(angle, 52), bearing(angle, 56), AV_INK_DIM);
    label(d, 100, 72, "N");
    label(d, 168, 138, "E");
    label(d, 100, 204, "S");
    label(d, 32, 138, "W");
}
/* A compact terminal equivalent. The hardware erases this region before drawing
 * the vector overlay, keeping the terminal and LCD on the same geometry. */
static void terminal(av_screen *s) {
    const av_drawing *d = &s->drawing;
    const char symbols[] = ".#agwb";
    for (int i = 0; i < d->nlines; i++) {
        const av_stroke *l = &d->lines[i];
        int dx = l->b.x - l->a.x, dy = l->b.y - l->a.y;
        int steps = (int)fmax(abs(dx), abs(dy));
        for (int j = 0; j <= steps; j++) {
            double t = steps ? (double)j / steps : 0;
            int col = (int)lround(l->a.x + dx * t) / 8;
            int row = (int)lround(l->a.y + dy * t) / 12;
            if (row >= 6 && row <= 17 && col >= 2 && col <= 22)
                s->text[row][col] = symbols[l->ink];
        }
    }
    for (int i = 0; i < d->nlabels; i++) {
        const av_graph_label *l = &d->labels[i];
        s->text[l->at.y / 12][l->at.x / 8] = l->text[0];
    }
}
int av_wind_triangle_graph(av_screen *s, double tas, double course, double from, double speed) {
    e6b_wind wind;
    char error[64];
    memset(&s->drawing, 0, sizeof(s->drawing));
    if (e6b_wind_triangle(tas, course, from, speed, &wind, error, sizeof(error)))
        return -1;
    compass(&s->drawing);
    double maximum = fmax(tas, fmax(wind.gs_kt, speed));
    av_pixel origin = point(CX, CY), air = bearing(wind.heading_deg, 48 * (tas / maximum)),
             ground = bearing(course, 48 * (wind.gs_kt / maximum));
    /* Air velocity + wind velocity = ground velocity. The orange wind vector
     * points TO, opposite the entered meteorological FROM direction. */
    arrow(&s->drawing, origin, ground, AV_INK_GROUND);
    arrow(&s->drawing, origin, air, AV_INK_AIR);
    arrow(&s->drawing, air, ground, AV_INK_WIND);
    terminal(s);
    return 0;
}
int av_crosswind_graph(av_screen *s, double runway, double from, double speed) {
    double headwind, crosswind;
    char error[64];
    memset(&s->drawing, 0, sizeof(s->drawing));
    if (e6b_runway_wind(runway, from, speed, &headwind, &crosswind, error, sizeof(error)))
        return -1;
    compass(&s->drawing);
    runway = fmod(runway, 360);
    double ux = sin(runway * RAD), uy = -cos(runway * RAD), rx = cos(runway * RAD),
           ry = sin(runway * RAD);
    for (int side = -1; side <= 1; side += 2)
        stroke(&s->drawing, point(CX - 46 * ux + side * 4 * rx, CY - 46 * uy + side * 4 * ry),
               point(CX + 46 * ux + side * 4 * rx, CY + 46 * uy + side * 4 * ry), AV_INK_WHITE);
    arrow(&s->drawing, point(CX, CY), bearing(runway, 46), AV_INK_WHITE);
    if (speed > 0) {
        av_pixel origin = point(CX, CY), along = bearing(runway, -46 * (headwind / speed)),
                 wind_to = bearing(from, -46);
        stroke(&s->drawing, origin, along, AV_INK_GROUND);
        stroke(&s->drawing, along, wind_to, AV_INK_AIR);
        arrow(&s->drawing, bearing(from, 46), wind_to, AV_INK_WIND);
    }
    terminal(s);
    return 0;
}
