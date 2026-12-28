"""The state that functions of this image take as arguments.

The factory image keeps nearly all of its state in the Controller and reaches
it by address. Here si/profile has its state in one file, and every other
function there gets a pointer to what it uses. A test that calls such a
function in both images names the arguments that both take; Machine.call puts
these in front of them for this image.
"""

MAPPER = ("mapper",)
PROFILE = ("mapper", "mapping")
REPORT = ("mapper", "flashplay_state")

STATE_ARGUMENTS = {
    "axis_normalize": MAPPER,
    "flashplay_send_direct": REPORT,
    "flashplay_send_touch": ("flashplay_state",),
    "flashplay_status": REPORT,
    "mapping_active": MAPPER,
    "mapping_bank": MAPPER,
    "mapping_index": PROFILE,
    "mapping_press": PROFILE,
    "mapping_tick": PROFILE,
    # The factory function takes the profile. Ours has it already, and the
    # argument that follows is of no use to it.
    "mapping_validate": PROFILE,
    "track_clamp": MAPPER,
    "track_ease": MAPPER,
    "track_follow": PROFILE,
    "track_load_step": PROFILE,
    "track_release": MAPPER,
    "track_start_axis": PROFILE,
    "track_start_button": PROFILE,
    "track_start_motion": PROFILE,
    "track_trigger": PROFILE,
}
