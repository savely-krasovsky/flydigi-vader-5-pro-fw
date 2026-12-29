# Bluetooth Low Energy

[SI 3.6.0.5](../README.md)

The LE controller works as a peripheral: it advertises, accepts one phone and
serves the link. The code for scanning and connecting comes with the vendor
library, but HCI answers those commands with Command Disallowed.
[Radio and controller](radio.md) covers what LE and Classic share.

| Path | Files |
| --- | --- |
| Hardware slots, interrupts | [le_radio.c](../sdk/btctrler/le_radio.c), [le_event_irq.c](../sdk/btctrler/le_event_irq.c), [le_rx.c](../sdk/btctrler/le_rx.c), [le_tx.c](../sdk/btctrler/le_tx.c) |
| Order of slots | [le_scheduler.c](../sdk/btctrler/le_scheduler.c) |
| HCI commands | [le_command.c](../sdk/btctrler/le_command.c), [le_link_command.c](../sdk/btctrler/le_link_command.c) |
| Advertising, connection | [le_adv.c](../sdk/btctrler/le_adv.c), [le_connection.c](../sdk/btctrler/le_connection.c) |
| Work outside interrupts | [le_worker.c](../sdk/btctrler/le_worker.c) |
| Control PDUs | [le_receive.c](../sdk/btctrler/le_receive.c), [le_procedure.c](../sdk/btctrler/le_procedure.c) |

## Hardware

The radio knows eight instances, and this firmware gives memory to two. An
instance has 17 anchor words behind a command port, and two DMA banks in each
direction. The [event interrupt](../sdk/btctrler/le_event_irq.c) has a bit for
every slot, and the receive interrupt has the same bits eight higher.

| Unit | Time |
| --- | --- |
| Slot | 625 µs |
| Connection interval | 1.25 ms |
| Supervision timeout | 10 ms |

Channel frequencies are offsets from 2402 MHz. Channels 37, 38 and 39 are at
2402, 2426 and 2480 MHz, and the data channels skip them.

The receive pool holds seven full packets and the transmit pool fifteen: the
budgets are for eight and sixteen, and rounding costs one. If there is no
buffer for the next packet, a connection leaves the bank with the CPU and tries
again. Advertising delivers the packet it has and goes on without a bank.
[Tests](../tests/diff/test_diff_le_rx.py)

## Sharing the radio

The two slots and Classic take turns. The slot with the highest priority gets
the earliest deadline, and Classic learns how many slots are free until then.

| Priority | Slot |
| ---: | --- |
| 19 | Low |
| 26 | Advertising |
| 28 | Connected |
| 30 | High |

A reserved slot needs a lead of 3 to 13 slots after a guard of four. When a
connection event is missed, the receive window grows by 100 µs on each side, up
to 2 ms. Both slots share that window.
[Tests](../tests/diff/test_diff_le_schedule.py)

[Before sleep](../sdk/btctrler/le_sleep.c) LE keeps a margin of four slots, and
refuses to sleep if an event is waiting or a link update is near. Skipped events
still advance the channel, the latency and the event counter.
[Tests](../tests/diff/test_diff_le_sleep.py)

## Commands

There are two ways in: HCI packets, and messages of the controller mailbox with
word arguments. Advertising commands that come through the mailbox have no
completion event.

* **Not supported**: LE privacy. The commands for the resolving list and the
  radio commands for privacy do nothing.
* **Never completed**: Update Connection, Set Host Channels, Receiver Test, Test
  End and the replies to a connection parameter request. Read Public Key and
  Generate DHKey return only a status.
* **At the next reset**: Write Suggested Default Data Length changes nothing
  before that.

| Limit | Value |
| --- | --- |
| Accept list | 25 entries. Policy bit 0 filters scans, bit 1 connections |
| Connection handles | 16, from `0x50` |
| Data length | 27 to 251 bytes, 328 to 2120 µs |
| ACL packets of the host | 8 of 27 bytes |

Completed Packets counts packets of the host. One of them can take several
radio packets. [Tests](../tests/diff/test_diff_le_worker.py)

High duty cycle advertising ends after 1.28 s with a LE Connection Complete of
status `0x3c`. A new connection has six events to be established.
[Tests](../tests/diff/test_diff_le_adv.py)

## Control procedures

A procedure is a [table](../sdk/btctrler/le_link_command.c) of packets to send and
answers to wait for. Five can wait on a link. Encryption, the version exchange
and disconnection fail after 40 s without an answer.
[Tests](../tests/diff/test_diff_le_procedure.py)

An update of the connection or the channels names the event at which it starts.
The change is made one event earlier. The instant has to be 1 to 32,766 events
ahead, otherwise the link ends.

What a phone gets for a PDU the peripheral does not handle:

| PDU | Reaction |
| --- | --- |
| `LL_PING_REQ`, `LL_PHY_REQ` | `LL_UNKNOWN_RSP` |
| `LL_CONNECTION_PARAM_REQ` | `LL_UNKNOWN_RSP`, then the controller stops at an assertion |
| `LL_ENC_RSP`, `LL_START_ENC_REQ`, `LL_REJECT_IND`, `LL_PERIPHERAL_FEATURE_REQ`, `LL_CONNECTION_PARAM_RSP` | The controller stops at an assertion |
| Unknown opcode | `LL_UNKNOWN_RSP`. On an encrypted link a disconnection with a MIC failure |

The vendor added PDUs of its own, to calibrate the oscillator over the air.
Values are hexadecimal:

| Opcode | Direction | Contents |
| ---: | --- | --- |
| `40` | To SI | Is it calibrated? |
| `41` | From SI | Status twice, `06`. Status is 0 if it is not, 255 if it is |
| `42` | To SI | Status, ignored |
| `44` | From SI | Sent by the HCI vendor command |
| `45` | To SI | Ready. The answer is `48` |
| `48` | From SI | `06 01 00` |
| `49` | To SI | Offset change (4 bytes), save flag. Ignored once calibrated |
| `50` | From SI | The change is made |

With the save flag, [record 110](radio.md#calibration) gets the offset from
before the change.

## Encryption

The nonce is a 39-bit packet counter, a direction bit that is set for packets
from the phone, and the eight bytes of the IV. The MIC has four bytes.
[The receiver](../sdk/btctrler/le_rx.c) removes the MIC of a packet but does not
check it.

The [scheduled host test](../tests/diff/test_diff_hci_host.py) runs a phone
through a whole session: connection, discovery, notifications and a second
phone. The radio is a model, so nothing is known about timing on air. For
faults of the factory see [verification](verification.md#known-differences).
