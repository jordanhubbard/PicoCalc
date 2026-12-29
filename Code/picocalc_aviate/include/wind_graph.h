#ifndef AVIATE_WIND_GRAPH_H
#define AVIATE_WIND_GRAPH_H

#include "screen.h"

/* North up; all bearings must use the same reference. Wind direction is FROM. */
int av_wind_triangle_graph(av_screen *screen, double tas, double course, double from, double speed);
int av_crosswind_graph(av_screen *screen, double runway, double from, double speed);

#endif
