#include "profile/axis.h"
#include "profile/track.h"
#include "reconstruction/ram.h"

void track_sequence(unsigned index, unsigned type)
{
    MotionTrack *track = &controller.tracks[index];
    if (mapping_active(track->cancel) == 1) {
        track_release(index);
        return;
    }
    if (type == MAP_SEQUENCE_RELEASE && mapping_active(track->source) == 1) {
        track->ticks = 0;
        return;
    }
    if (type == MAP_SEQUENCE_HELD && !mapping_active(track->source)) {
        track_release(index);
        return;
    }
    if (!track->active) {
        if (track->start_delay) {
            track->start_delay--;
            return;
        }
        track->active = 1;
    }
    if (!track->remaining) {
        track_load_step(index, track->next);
        return;
    }

    track->remaining--;
    const MappingState *state = &controller.mapping;
    /* Sample the signed magnitude before engagement can be changed by a
     * pending profile update. */
    const volatile int8_t *magnitudes = state->magnitude;
    volatile MotionTrack *control = track;
    int8_t x, y, magnitude;
    unsigned axis;
    switch (track->step) {
        case STEP_TOUCH:
            break;
        case STEP_DRAG:
            if (track->ticks) {
                track->x += track->dx;
                track->y += track->dy;
            }
            break;
        case STEP_LEFT:
        case STEP_LEFT_EXCLUSIVE:
            x = state->x[0];
            y = state->y[0];
            magnitude = magnitudes[0];
            axis = 0;
            goto motion;
        case STEP_RIGHT:
            x = state->x[1];
            y = state->y[1];
            magnitude = magnitudes[1];
            axis = 1;
            goto motion;
        case STEP_LEFT_REVERSE:
        case STEP_LEFT_REVERSE_EXCLUSIVE:
            x = -state->x[0];
            y = -state->y[0];
            magnitude = magnitudes[0];
            axis = 0;
            goto motion;
        case STEP_RIGHT_REVERSE:
            x = -state->x[1];
            y = -state->y[1];
            magnitude = magnitudes[1];
            axis = 1;
            goto motion;
        motion:
            /* Carry the sampled byte with its axis through the engagement check. */
            __asm__("" : "+r"(magnitude) : "r"(axis));
            if (!control->engaged && state->activity[axis] > 0)
                track->engaged = 1;
            if (track->engaged)
                axis_limit(track->ticks, magnitude, &x, &y);
            else
                y = x = 0;

            /* Read both axis bytes before sign-extending them for scaling. */
            uint8_t ux = (uint8_t)x, uy = (uint8_t)y;
            __asm__("" : : "r"(ux), "r"(uy));
            track->x = track->target_x + (int8_t)ux * track->scale_x / 4;
            track->y = track->target_y + (int8_t)uy * track->scale_y / 4;
            break;
        case 9:
        case 10:
            track_release(index);
            break;
        default:
            track_release(index);
            break;
    }
    track_advance(track);
}
