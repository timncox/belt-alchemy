# Belt follows PROTECTOR's chords

One keyboard runs PROTECTOR and plays the chords; Belt, on the Alchemy Lab,
sings its harmonies from them. The keyboard plugs into the Lab's front
USB-C, and the Lab's USB setting is **Launchpad** (the USB host). In the
Phone modes the Lab is a USB device and no keyboard is hosted.

## Keys ch: channel 16 only

Settings, Firmware page, P5 (**Keys ch**): which MIDI channel the USB
keyboard is heard on. **16** is the default (the knob all the way right):
PROTECTOR sends its parts on channels 1-8 (drums, bass and the rest) and
Belt's chord, key and scale on 16, so Belt follows the chord and nothing
else, whatever the song mutes or unmutes. **All** hears every channel, for
an ordinary keyboard on channel 1. On a change Belt first lets go of what
the keyboard held. Stop (FC) lets go on any setting.

## What Belt takes from a USB-MIDI keyboard

| Message | What Belt does |
|---|---|
| Note on / off (Keys ch) | The held notes become the harmonies, as with any keyboard (Settings, Chord page, **MIDI notes**: Harmony or Target). |
| CC86, 0-11 | KEY: C, C#, D ... B. |
| CC87, 0-7 | PROTECTOR's scale, mapped below, sets SCALE (and KEY where the mode needs it). |
| CC120, CC123, Stop (FC) | Lets go of every note the keyboard holds and lifts the sustain pedal. |

Out-of-range CC86/87 values are ignored. CC86 alone means major. With
**MIDI notes** set to Off the key/scale CCs are ignored too, so a stray knob
on CC86 can't move KEY. KEY and SCALE move exactly as a Launchpad press
would: the stored setting changes, the pots must catch it again, and it is
saved with the rest.

| PROTECTOR scale (CC87) | Belt SCALE | KEY |
|---|---|---|
| 0 minor | Minor | key |
| 1 dorian | Dorian | key |
| 2 phrygian | Major | key + 8 |
| 3 harmonic minor | HarmMinor | key |
| 4 major | Major | key |
| 5 mixolydian | Mixolydian | key |
| 6 lydian | Major | key + 7 |
| 7 locrian | Major | key + 1 |

Phrygian, lydian and locrian share the notes of a major scale, which is the
scale Belt walks; only the root it calls 1 differs.

## What PROTECTOR should send

- The chord's notes on channel 16, note-offs before note-ons at each change.
- CC86 (key) and CC87 (scale) on channel 16, at Start and whenever they change.
- Stop (or CC123) when it stops, so Belt never keeps a chord.

## Tests

- `make test`: `test_usb_keys` (the CCs, Stop, all-notes-off, sustain) and
  `test_chord_src` (the scale map).
- `test_usb_keys` also checks Keys ch: parts on 1-8 and a ch1 key CC are
  ignored, a ch1 note-off never ends the ch16 chord, switching to All lets go.
- Lab emulator (timncox/alchemy-lab `emu`, `keys` command):
  `tests/belt/protector_ch16.emu` plays drums on 10 and bass on 2 over a sung
  A (Belt ignores them), then the ch16 chord (Belt follows), a part's
  note-off and CC123 on other channels (the chord stays), then Stop.
  `tests/belt/protector_chords.emu` sets key and scale and checks the
  Launchpad KEY page, plays F A C on channel 16 over a sung A and checks the
  harmonies move to F, then checks Stop and CC123 let it go.
