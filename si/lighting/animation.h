#ifndef SI_ANIMATION_H
#define SI_ANIMATION_H

#include "lighting/patterns.h"

typedef enum { ANIMATION_LOOP, ANIMATION_ONCE } AnimationMode;
void animation_select(AnimationBank bank, AnimationMode mode);
void animation_loop(AnimationBank bank);

#endif
