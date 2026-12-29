"""The state of si/profile, which frame.c owns."""

MAPPER = ("mapper",)
PROFILE = ("mapper", "mapping")
REPORT = ("mapper", "flashplay_state")

STATE_ARGUMENTS = {
    "axis_normalize": MAPPER,
    "flashplay_send_direct": REPORT,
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
    "track_start_axis": PROFILE,
    "track_trigger": PROFILE,
}
