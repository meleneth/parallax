#pragma once
#if defined(FERAL_TRACY_ENABLED)
#include <tracy/Tracy.hpp>
#define FERAL_ZONE() ZoneScoped
#define FERAL_ZONE_NAMED(name) ZoneScopedN(name)
#define FERAL_FRAME() FrameMark
#define FERAL_PLOT(name, value) TracyPlot(name, value)
#else
#define FERAL_ZONE() ((void)0)
#define FERAL_ZONE_NAMED(name) ((void)0)
#define FERAL_FRAME() ((void)0)
#define FERAL_PLOT(name, value) ((void)0)
#endif
