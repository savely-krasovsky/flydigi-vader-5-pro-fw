# Classic Bluetooth

[SI 3.6.0.5](../README.md)

The Classic controller keeps up to two links. The tests model the radio, so
they say nothing about timing on air or about work with a real device.
[Radio and controller](radio.md) covers what Classic and LE share.

| Path | Files |
| --- | --- |
| HCI commands | [classic_device.c](../sdk/btctrler/classic_device.c), [link_control.c](../sdk/btctrler/link_control.c), [link_policy.c](../sdk/btctrler/link_policy.c) |
| Choice of the next activity | [activity.c](../sdk/btctrler/activity.c), [exchange.c](../sdk/btctrler/exchange.c) |
| Interrupts | [classic_radio.c](../sdk/btctrler/classic_radio.c) (27, receive), [classic_clock.c](../sdk/btctrler/classic_clock.c) (28, slots) |
| Link manager | [lmp_receive.c](../sdk/btctrler/lmp_receive.c), [lmp_master.c](../sdk/btctrler/lmp_master.c), [lmp_slave.c](../sdk/btctrler/lmp_slave.c) |
| Data | [bulk.c](../sdk/btctrler/bulk.c), [radio_rx.c](../sdk/btctrler/radio_rx.c), [acl_receive.c](../sdk/btctrler/acl_receive.c) |

## Radio memory

The radio and the CPU share [exchange memory](../sdk/btctrler/exchange.h): 16
schedule words, three frames and two receive banks of 1 KiB for each link.
Each schedule word selects a frame for one slot. Discovery and links share the
three frames. The words and DMA descriptors are offsets from the exchange base.
[Tests](../tests/diff/test_diff_exchange.py)

## Discovery and links

[Inquiry](../sdk/btctrler/inquiry.c) counts in units of 1.28 s. An event without
extended data carries the low byte of the clock offset as its RSSI. The filter
for duplicates holds 30 peers. [Tests](../tests/diff/test_diff_inquiry.py)

* Create Connection ignores the clock offset that the host gives.
* Read Remote Extended Features always returns page 1 of 1.
* QoS Setup is answered with the event code of Inquiry Complete.

| Limit | Value |
| --- | --- |
| Links | 2, with handles from 48 |
| Time to connect | 5 s |
| ACL packet in the queue | 10 s |
| L2CAP frame | Shorter than 2,048 bytes |

## Link manager

A state is a stage and a step in it. An LMP packet, a command of the host or a
timer advances the [link](../sdk/btctrler/lmp_machine.c), often by several steps.
A role switch can hand the same input to the other role.

The [master](../sdk/btctrler/lmp_master.c) requests timing accuracy once. In
`WAIT_TIMING` it starts negotiating slots as soon as the reply arrives.
Without a reply it waits two passes and proceeds on the third without
retransmitting. [Tests](../tests/diff/test_diff_lmp_master.py)

The [link manager](../sdk/btctrler/lmp_information.c) copies 14 bytes from each
fragment of the remote name, including the last, and reports 64 bytes to the
host. [Tests](../tests/diff/test_diff_lmp_receive.py)

When the host accepts an incoming link, the controller queues the acceptance
and [Setup Complete](../sdk/btctrler/lmp.c). No channel map or name request
follows. [Tests](../tests/diff/test_diff_lmp_slave.py)

The transaction bit follows the role of the SI in a request, and the incoming
packet in a response. During pairing it belongs to the initiator of the
pairing, which need not be the master. [Tests](../tests/diff/test_diff_lmp_role.py)

* As a slave the SI cannot start PIN pairing, simple pairing or a key change.
  These three stages end in an assertion.
* The host accepts or refuses a number comparison before the SI reports the
  result, also when the peer has refused already.

[Pairing](../tests/diff/test_diff_lmp_association.py) and
[encryption](../tests/diff/test_diff_lmp_legacy.py) are tested between two
emulated controllers with made-up addresses and keys.

## Packets

Transmit has a pool of 3 KiB, receive one of 12 KiB. The link manager takes its
memory from them too. Each link has a limit in the receive pool, which is
checked before a packet is counted, so one packet can exceed it. While a second
link opens, the first gets 60 percent. A sender waits for space in the transmit
pool. [Tests](../tests/diff/test_diff_acl_receive.py)

## Voice

SCO and eSCO are complete in the [controller](../sdk/btctrler/voice.c), but
nothing shows that the product uses them.
[Tests](../tests/diff/test_diff_voice.py)

* The [responder](../sdk/btctrler/lmp_slave_voice.c) allows a retransmission
  window of two slots for EV3. Other packets get six slots, or four if there
  are several links.
* The µ-law and A-law modes end in an assertion after the setup.

## Timing

* [Clock](../sdk/btctrler/classic_clock.c): after 1,000 slots without a packet the
  radio raises its power. Sniff mode adds 6,400 slots to the supervision
  timeout.
* [Sniff](../sdk/btctrler/sniff_window.c): only the slave widens its receive
  window, up to 4,075 µs.
* [Frequency hopping](../sdk/btctrler/afh.c): there is a hardware map for each of
  the three frames. The remapping table lists enabled even channels first, then
  the odd ones.
* [Sleep](../sdk/btctrler/classic_sleep.c): at 311 and 624 µs in a slot the clock
  is set back by one microsecond after waking.

Vendor paging and the search timeout have faults of their own, see the comments
in [random_page.c](../sdk/btctrler/random_page.c) and the
[known differences](verification.md#known-differences).

## Radio test

The [test modes](../sdk/btctrler/radio_test.c) send patterns or return what they
receive. The factory command has six parameter bytes and nine packet types.
[Tests](../tests/diff/test_diff_radio_test.py)

## TWS

The library can join two devices into a stereo pair. The board has no second
radio, and nothing shows that the gamepad uses this code. It is linked in and
some of it runs, so the tests call it directly.

Ten [channels](../linker/tws_channels.ld) exchange data with the peer. The
numbers are those of the SDK's
[tws_event.h](https://github.com/Jieli-Tech/fw-AC63_BT_SDK/blob/fdc018de81629e21e594d677cf05f87d288be0f0/include_lib/btctrler/classic/tws_event.h).
The table is in the order of the linker, which puts 12 before 10.

| ID | Channel | Notes |
| ---: | --- | --- |
| 1 | [Link state](../sdk/btctrler/tws_link.c) | 44 bytes when they change and every 30 polls, eSCO every fifth |
| 2 | [Link manager](../sdk/btctrler/tws_lmp.c) | 48 bytes of a connection, or 4 bytes with a delay |
| 3 | AFH | Empty |
| 6 | [Data](../sdk/btctrler/tws_data.c) | Queued packets and the clocks of missing ones |
| 7 | [SBC](../sdk/btctrler/tws_sbc.c) | Kept until acknowledged |
| 8 | [Keys](../sdk/btctrler/tws_keys.c) | Two banks of 16 bytes |
| 9 | [Calls](../sdk/btctrler/tws_call.c) | At a common slot. No function is registered |
| 10 | [Power](../sdk/btctrler/tws_power.c) | Changes after five high readings |
| 12 | [Media](../sdk/btctrler/tws_media.c) | At most three frames in flight |
| 13 | Slot | |

A request on the data channel names up to 11 missing clocks. With 12 it gives
only the count, and 255 drops the audio. The answer is cut into packets of up
to 679 bytes, the payload of 2-DH5:

| Part | Fields |
| --- | --- |
| Header, 12 bytes | Length (2), channel, type, last, reserved (3), acknowledged clock (4) |
| Fragment, 20 bytes | Type, LLID, length (2), offset (2), reserved (2), clock (4), sequence (4), previous (4) |
| Clock list | Type, count, reserved (2), clocks (4 each) |

Several places use a peer link that does not exist here and so read or write
low RAM. The media channel posts to a task `tws` that is missing.
[Tests](../tests/diff/test_diff_tws_data.py)
