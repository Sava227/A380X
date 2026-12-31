# CPDLC and ATC datalink

Text messages between the crew and air traffic control, as on the real A380: the **ATCCOM** pages of the MFD, the **ATC
mailbox** at the bottom of the lower centre screen and the **ATC MSG** lights and tone. The messages go over Hoppie's ACARS
(VATSIM, IVAO), SayIntentions.AI or BeyondATC. Rules and texts follow FlyByWire's datalink
(`fbw-common/src/systems/datalink`, GPL-3.0), the pages FlyByWire's ATCCOM prototype.

## Using it

1. **flyPad → Settings → ATSU / AOC**: choose the service. Hoppie and SayIntentions.AI need your own private code: type it once,
   the field then says *Saved* (*Forget* deletes it). *Datalink* says what is still missing (the code, electrical power, VHF 3);
   *Test* asks the service whether it answers and accepts the code. For Hoppie the network (VATSIM, IVAO or none) is chosen in
   your account on Hoppie's website; only stations of the same network see each other.
   *Training* needs no network and no code: an invented controller answers, and the mailbox says **DEMO**.
2. **FLT NBR** on MFD FMS → ACTIVE → INIT must be the callsign you fly with (2 to 8 letters and digits).
3. **VHF 3** has to be in DATA mode on the radio panel (it is by default) and the aircraft powered.
4. **Departure clearance**: MFD ATCCOM → REQUEST → CLEARANCE → DEPARTURE. Airports, D-ATIS letter and aircraft type are filled
   in when known. XFR TO MAILBOX puts the message into the mailbox, SEND there sends it. No notification is needed for this.
5. **Connection**: ATCCOM → CONNECT, type the code of the ATC unit (or choose one of the last five), NOTIFY. Hoppie is asked
   first whether the unit is on line (LOOKING FOR). ACTIVE ATC shows it when the controller has accepted; without an answer the
   notification ends after 5 minutes. A hand-over to the next unit happens by itself: open messages first, then LOGOFF and a
   new notification.
6. **Requests**: ATCCOM → REQUEST: up to five elements in one message (levels, direct to, weather deviation, offset, heading,
   track, speed, when can we expect, voice contact, free text) with reasons; then XFR TO MAILBOX and SEND.
   OCEANIC is next to DEPARTURE under CLEARANCE. Without a connection the page says NO ACTIVE ATC, and only these two can be sent.
7. **Messages of the controller** light ATC MSG on both sides until the light is pressed, or a key of the mailbox for each new
   message. The tone comes after 10 seconds and again every 15 seconds, at once and every 5 seconds for an urgent one. Light and
   tone wait during take-off and landing. An answer takes two presses: WILCO (UNABLE, STANDBY, ROGER, AFFIRM, NEGATIVE), then
   SEND or CANCEL. A text of several pages can be answered when its last page was shown (PG). After WILCO or ROGER to
   CONTACT / MONITOR the frequency is on **VHF 1 standby**.
8. **The mailbox** keeps the message that is on it: MSG 1/2 says that there is another one, PREV and NEXT show it. What was sent
   or answered leaves by itself after 5 seconds, a question with STANDBY stays. CLOSE puts away a message that needs no answer;
   it is grey as long as the controller waits for one. RECALL shows the message closed last once more, for up to 5 minutes;
   CLOSE ends that.
9. **Reports**: REPLY in the mailbox writes the report ATC asked for when the aircraft knows it, otherwise it opens
   ATCCOM → REPORT & MODIFY on the captain's MFD. **MSG RECORD** keeps the last 50 messages, its key `>` opens the whole text.
   PRINT writes a text file into `X-Plane 12/Output` (`A380X-XP12_FMS_ATC_...txt`).
10. **D-ATIS on the MFD** (flyPad, same page): made from X-Plane's weather, or the text published for VATSIM, IVAO, PilotEdge or
   the real one in the United States (FlyByWire's public service, no code). The sources are never mixed.

The mailbox is worked by touching the screen or its pop-up window, with the KCCU key **MAILBOX** (next message, or the last
closed one), or with the commands below. With the thrust levers at FLX/MCT or TOGA they stand in front of some of its keys.

What the crew sees when something is missing: `SELECT SERVICE ON FLYPAD`, `VHF3 NOT IN DATA`, `NO LOGON CODE`, `CODE REFUSED` (no
further request is made with it), `FLT NBR IN USE` (Hoppie keeps a callsign locked for 100 seconds after the last contact),
`LINK LOST`, `SEND FAILED` with SEND to try again, `NOT ACTIVE ATC` for a message of a station that is not your controller,
`PRINTER NOT AVAIL` when the text file cannot be written.

Not there: the EMER page (its key does nothing), ADS-C, MODIFY MAX UPLINK DELAY, monitored messages, a telex page and loading a
clearance into the flight plan (the routes are free text). Heading, fuel and persons, and top-of-descent reports are written by
the crew.

## Commands and datarefs

`a380x/xp12/atc/<wilco|unable|standby|roger|affirm|negative>`: chooses the answer, the same command again sends it.
`.../<send|cancel|reply|close|recall|previous|next|page|print>`: the other keys.

| Dataref (read-only) | Type | Meaning |
| --- | --- | --- |
| `a380x/xp12/atc/link` | int | 0 off, 1 ready, 2 on line, 3 lost, 4 code refused, 5 callsign in use |
| `a380x/xp12/atc/connection` | int | 0 no ATC, 1 notified, 2 connected, 3 changing to the next unit |
| `a380x/xp12/atc/messages`, `a380x/xp12/atc/unread` | int | Messages in the mailbox, not read yet |
| `a380x/xp12/atc/station`, `a380x/xp12/atc/message` | bytes | Active ATC, text of the shown message |

## How it is built

| File (`native/avionics`) | Role |
| --- | --- |
| `a380x_cpdlc.c` | Messages, answers, connection, hand-over, clearances, record. No X-Plane, no network, no clock |
| `a380x_acars_net.c` | One worker thread with Hoppie's protocol: libcurl on macOS and Linux, WinHTTP on Windows |
| `a380x_cpdlc_box.c` | Picture and keys of the mailbox (y 768 to 1024 of the lower centre screen) |
| `a380x_mfd_page_cpdlc.c` | CONNECT, REQUEST, REPORT & MODIFY, MSG RECORD; registered after `a380x_mfd_page_atccom.c`, which keeps D-ATIS |
| `a380x_cpdlc_demo.c` | The training controller |
| `a380x_cpdlc_adapter.inc` | Settings file, VHF 3, FMS values, lights, radio, commands, datarefs, flyPad part `acars`, network D-ATIS |
| `xp-kit-flypad/src/settings/Acars.tsx` | The rows on the flyPad, in place of FlyByWire's |
| `tools/sd_mailbox_touch.py` | Adds the touch area of the mailbox to the cockpit object (once per aircraft folder; undo: the old object back) |

Rules that must stay:

* **The code is private.** It is only in `Output/preferences/A380X-XP12_acars.prf` (on macOS and Linux readable by this user
  only), never in the aircraft folder, a log, an error text or a file of the flyPad. FlyByWire's own rows save it with every
  key pressed and ask the service from the page; they stay off. Redirects are never followed.
* **Hoppie's rules.** Nothing is asked before the crew sends something. Then one poll every 45 to 75 seconds, random; every 20 to
  23 seconds for 3 minutes after a request; at least 2 seconds between two requests; a refused code is never tried again by itself.
* **Old messages are dropped.** The first poll brings what waited from an earlier flight. A new flight also ends the connection and
  empties the mailbox and the record.
* **Only our controller gets answer keys**: the active ATC, the notified one, or for 90 minutes the unit that was asked for a
  clearance (it answers without a connection and without a message reference). Message numbers may be 0.
* **Hidden keys never act**: no touch while one of our own checklist pages covers the mailbox, no answer before the last page was
  shown. The commands and the KCCU key work all the time.
* Nothing blocks X-Plane. Leaving the aircraft ends the worker, without a LOGOFF: a call that hangs costs about a second, on
  Windows about two.

## Checks

`build.py` runs them all; none reaches the internet. `test_part_cpdlc` (rules, parser, hostile texts), `test_part_cpdlc_adapter`
(settings, lights, radio, touch, secrecy, D-ATIS), `test_mfd_pages_cpdlc` and `test_sd_mailbox` (keys and pictures),
`test_acars_net` (26 situations against `test_data/acars/fake_acars.py`, one of them the Windows side with a stand-in for
WinHTTP) and `test_acars_flight` (a small flight against `fake_station.py`). One by hand:
`python3 test_data/acars/fake_acars.py <test_acars_net> badcode`. All stations, callsigns and messages in them are invented.
