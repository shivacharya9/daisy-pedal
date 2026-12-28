# pulse_wah

**What it does:** a filter that opens and closes in time with the song, or
with your picking, after the two Roger Linn AdrenaLinn sounds on John
Mayer's "I Don't Trust Myself (With Loving You)" (*Continuum*, 2006): the
pulsing chords and the auto-wah melody.

Not part of the all-effects (multi-effect) build. Flash it alone with
`make flash EFFECT=pulse_wah`.

## Controls

| Control | Does | Range / mapping |
| --- | --- | --- |
| Knob 1 | Tempo (not used in auto-wah) | 42 to 168 BPM, 84 (the song) at noon, log |
| Knob 2 | Depth: how far the filter moves | pulse: 0 to +/-2 octaves; auto-wah: 0 to 4 octaves up |
| Knob 3 | Filter frequency: the middle of the pulse, or where the wah rests | 80 Hz to 5 kHz, log |
| Knob 4 | Resonance | none to nearly whistling, gentle in the first half |
| Knob 5 | Touch: how easily picking opens the filter (not used in pulse) | log |
| Knob 6 | Level | -24 to +24 dB, 0 at noon; low Knob 3 settings are quiet, so turn it up |
| Toggle 1 | Mode | up = pulse, middle = auto-wah, down = pulse + touch |
| Toggle 2 | Speed | up = 1/4 notes or slow wah, middle = 1/8 or medium, down = 1/16 or quick |
| Toggle 3 | Amp model | up = off, middle = clean Bassman-style, down = pushed |
| Footswitch 1 | Tap 1/4 notes for the tempo | a tap also puts the pulse on the beat; turning Knob 1 takes over again |
| LED 1 | Blinks on the beat | |

Toggle 3 up is for playing into your own amp. The other two include a
speaker model, for headphones or an audio interface.

## Three settings to start from

| | K1 | K2 | K3 | K4 | K5 | K6 | T1 | T2 | T3 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 1. Pulsing chords (the intro) | 0.50 | 0.30 | 0.35 | 0.35 | - | to taste | up | mid | mid |
| 2. Auto-wah melody | - | 0.65 | 0.30 | 0.45 | 0.45 | to taste | mid | mid | mid |
| 3. Pulse + touch, pushed (not on the record) | 0.50 | 0.40 | 0.30 | 0.65 | 0.45 | to taste | down | mid | down |

Values are 0 (fully left) to 1 (fully right), 0.5 = noon. For setting 1,
play three-note chords on the D, G and B strings in 1/8 notes with your
fingers, and mute them just before the next one.

## Where the sound comes from

**Published settings.** Roger Linn Design's support pages list settings for
this song, for the original AdrenaLinn and the AdrenaLinn II
([1](https://www.rogerlinndesign.com/support/support-adrenalinn-ii-faqs),
[2](https://www.rogerlinndesign.com/support/support-adrenalinn-2-faqs)):

- Chords: filter tremolo, 4-pole low-pass, frequency 45, resonance 10, sine
  LFO, no delay, 84 BPM. The AdrenaLinn II manual gives this effect's
  default speed as 1/8 notes.
- Melody: auto-wah, 4-pole low-pass, modulation amount 65, resonance 10,
  amp drive 20, bass 11, mid 0, treble 87, no delay. On the AdrenaLinn II
  the amp is AM1, a Fender Bassman model.

All these numbers are out of 99. The original manual says filter frequency
0 is about 100 Hz and 99 about 10 kHz, so 45 is around 800 Hz if the scale
is logarithmic. How modulation amount maps to octaves isn't published.

**The record.** Measured on Apple's 30 s preview, where the chord pulse
runs under the verse (F, A and C at 349, 440 and 524 Hz can be followed one
partial at a time):

- Pulses are 357 ms apart: 1/8 notes at 84 BPM.
- Each one gets louder for about 0.42 of its length, then falls. The pulse
  here peaks at the same place.
- It is dark: second harmonics sit 21-25 dB below the fundamentals and
  third harmonics about 41 dB below. That fits a steep filter that stays
  low, so setting 1 uses a lower frequency than Linn's 45.

**What isn't certain.** The chords are also re-plucked and muted on every
1/8 note, so the recording alone can't say how much of the swell is the
filter and how much is the hand. In a grid of renders a small sweep
(Depth 0.1 to 0.2) matched the swell best; setting 1 uses 0.3 so the pulse
is still clear on chords that ring. The preview has no clean stretch of the
auto-wah melody, so that sound follows the published settings only. The amp
model is an EQ and a soft clipper, not a circuit model of a Bassman.

## How it works

A 4-pole (24 dB/octave) resonant low-pass filter, like a Moog's, whose
cutoff is moved by a sine LFO, by an envelope follower, or both. `effect.h`
explains the ladder, zero-delay feedback, and the pick lock: picks close to
the start of a pulse pull the clock towards you, so the pulse stays with
your playing when there is no drum machine to follow.

Mono: both outputs carry the same signal.

## Review notes

- [x] Tests: 1/8-note timing at 84 BPM, depth in octaves, tap tempo, wah
      opens with picking, 24 dB/octave slope, pick lock.
- [ ] CPU on the pedal (`make flash-log`): avg __ % / max __ %. Not
      measured yet.
- [ ] Known limitations: the pushed amp isn't oversampled; the filter in
      front of it keeps aliasing low, but high Knob 3 + pushed amp may show
      some. No external SDRAM needed.
