#pragma once

#include <stdint.h>
#include "macros.h"

extern_s uint8_t textRand[];
extern_s uint8_t textMarioRando[];

#define CVAR_OBJECT_DRAW_DISTANCE "gEnhancements.ObjectDrawDistance"
extern_s float gObjectDrawDistanceMultiplier;

extern_s void PortEnhancements_Register();
extern_s void PortEnhancements_Init();
extern_s void PortEnhancements_Exit();
