# Co-pilot callouts

At take-off and landing the pilot who does not fly calls what he sees on the instruments. flyPad, Settings, Realism:
**Co-Pilot Callouts**, off until you switch it on. V1, RETARD, the heights and the warnings stay the aircraft's own voices.

There is no recording: X-Plane's text-to-speech says the words with the computer's own voice and writes them on the screen. It
must be switched on in X-Plane. When you switch the callouts on, "Co-pilot callouts on" tells you whether it works; if X-Plane says
that its text-to-speech is off, the tablet tells you.

| Call | When | Time for it |
|---|---|---|
| Thrust set | every engine that ran at the start of the roll has the N1 its lever asks for, for half a second | 35 to 80 kt |
| One hundred knots | the captain's speed passes 100 kt | until 104 kt |
| Rotate | it passes VR of the FMS; without a VR there is no call | until VR + 4 kt |
| Positive climb | radio height above 30 ft and more than 300 ft/min for 0.7 s, gear lever still down | until 500 ft |
| Ground spoilers | they are ordered and panels are up on both wings | 3 s |
| No ground spoilers | they should be out and are not, for 3 s. Also when they were forgotten, if brakes, autobrake or reversers show that it is a full stop | 3 s |
| Reverse green | every inner reverser that was asked for shows REV in green | 3 s |
| No reverse, No reverse engine two (three) | it is not open 5 s after it was asked for | 3 s |
| Decel | the DECEL light of the autobrake or BTV, once the aircraft slows down or it has braked for 2.5 s; with the pedals a deceleration of 1.6 m/s2 for a second | 3 s |
| No decel | autobrake LO to HI or RTO is armed and nothing slows the aircraft down; never with BTV, which waits | 3 s |
| Seventy knots | the speed falls through 70 kt; the last call | until 66 kt |

The stopping calls come after a landing and after a take-off that is rejected above 72 kt.

**He is never late and never talks over somebody.** A call waits for the aircraft's voice, for a sentence that X-Plane's voice reads
for the autopilot and for the call before. When its time is over, or it is no longer true, it is left out. A speed goes first: other
words are not begun when 100 kt, VR, the aircraft's V1 or 70 kt would come in the middle of them. So 100 kt is left out when V1 is only
a few knots above it.

**He is silent** outside the cockpit, in a pause, in a replay, while a situation is loaded, faster than twice the normal time, and
while a warning voice goes on. A bounce of up to 10 s is the same landing: nothing comes twice. A touch-and-go is a new take-off.
Switched on during a take-off, he calls the speeds and the climb that are still to come; after a touchdown, he begins with the next
flight.

## How it works

`native/avionics/a380x_copilot.h` has the rules, without X-Plane; `a380x_copilot.inc` brings the values and speaks. It only reads:
speed, height and vertical speed of the captain's side, V1 and VR of the FMS, N1 and reversers of the E/WD, the order of the PRIMs
and the surfaces (of each wing the panels that are out furthest), the autobrake. The words are in the table `cop_calls`, with the
seconds they last on a Mac; "De-cel" has a hyphen, because in one word the Mac's voice says "dessel".

`test_part_copilot.c` flies take-offs, rejections, landings, bounces and touch-and-goes, then 3000 random flights in which no call
may be double, late, untrue or on top of another voice. `test_part_copilot_adapter.c` does it on a stand-in for X-Plane. In the test
bench (TEST_BENCH.md) the whole plugin flew a take-off, a landing and a rejected take-off with the right words.

The words, 100 kt and 70 kt follow Airbus' general practice; no A380 document about callouts was at hand. There is no "Positive
climb" after a go-around that did not touch the runway. Not tried in X-Plane yet, nor with the voices of Windows.
