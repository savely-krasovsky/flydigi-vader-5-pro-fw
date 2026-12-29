"""The state of si/apps/gamepad/switch, which session.c owns."""

SESSION = ("switch_session",)
# The session and the last low amplitude of a vibration on each transport.
CONSOLE = ("switch_session", "wireless_level", "usb_level")

STATE_ARGUMENTS = {
    "switch_acknowledge": SESSION,
    "switch_mcu_response": SESSION,
    "switch_rumble_apply": CONSOLE,
    "switch_rumble_receive": CONSOLE,
    "switch_rumble_usb": ("usb_level",),
    "switch_rumble_wireless": ("wireless_level",),
    "switch_send_extended": SESSION,
    "switch_subcommand": CONSOLE,
}
