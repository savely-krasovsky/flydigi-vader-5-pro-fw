#include "profile/sequence.h"
#include "profile/axis.h"
#include "profile/mapper.h"
#include "profile/track.h"

void track_sequence(unsigned index, unsigned type)
{
    MotionTrack *track = &mapper.tracks[index];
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
    const MappingState *state = &mapper.state;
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
            if (!control->engaged && state->activity[axis] > 0)
                track->engaged = 1;
            if (track->engaged)
                axis_limit(track->ticks, magnitude, &x, &y);
            else
                y = x = 0;

            track->x = track->target_x + (int8_t)x * track->scale_x / 4;
            track->y = track->target_y + (int8_t)y * track->scale_y / 4;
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
