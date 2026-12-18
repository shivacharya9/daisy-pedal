# trem_analyze: measure a harmonic tremolo from a recording

Measures a tremolo from its wet recording alone (no time-aligned dry
signal needed), so it works on online demo clips.

How: level of 20 one-third-octave bands (80 Hz to 6.3 kHz) every 10 ms;
remove the slow part (note dynamics) with a high-pass at 0.4x the LFO
rate; find the LFO rate from the spectrum of those level curves; then in
2 s windows fit cosines at 1x, 2x and 3x the rate (a lock-in). Per band
that gives:

- depth: peak-to-peak swing of the fundamental, in dB;
- phase vs the 160 Hz band (0 = moves with the bass, 180 = opposite);
- crossover: where that phase passes 90 degrees;
- 2x/1x and 3x/1x: how far the level curve is from a sine (a moving
  notch at the crossover shows up as a big 2x);
- loudness wobble: ISO 226 70-phon weighted, Zwicker power^0.3 summed,
  in phon (10 = twice as loud), at 1x and 2x the LFO rate.

`shape.py` rebuilds one averaged cycle per band and reports the share of
the cycle spent in the lower half of its dB range (0.5 = sine-like in dB;
lower = sharp dips, longer peaks) and the rise share (0.5 = symmetric).

    python3 tools/trem_analyze/analyze.py clip.wav [more.wav ...]

Noise floor: on a bypass (dry) clip the method reads 1.5-3 dB of "depth",
which is the playing's own rhythm. Results depend on the pedal's settings
and the amp/mic chain, so compare shapes and ratios more than absolute
depth.

## Results, 2026-12-18 (Bonedo review clips)

Sources: Bonedo's tests of the Walrus Audio Monumental (bypass + harmonic,
same Tele and amp), Keeley ZOMA (with a Strymon Flint '61 harmonic clip)
and JAM Harmonious Monk. Ours: harmtrem_* run on the Monumental test's
bypass clip at 3.28 Hz.

| Clip | Crossover | Bass depth | Treble depth (1.3-5 kHz) | Bands apart | Lower-half time (treble) | Loudness wobble 1x / 2x |
| --- | --- | --- | --- | --- | --- | --- |
| Walrus Monumental, harmonic | ~700 Hz | 13 dB | 7-13 dB | ~165 deg | 0.41-0.43 | 4.6 / 0.5 phon |
| Strymon Flint '61 Harm | ~330 Hz | 13 dB | 18-20 dB | ~160 deg | 0.33-0.38 | 5.8 / 2.8 phon |
| JAM Harmonious Monk (analog) | ~210 Hz | 6-11 dB | 16-18 dB | ~175 deg | 0.36-0.40 | 6.2-8.5 / 1.4-2.1 phon |
| Ours, vintage (stock) | ~350 Hz | 6 dB | 6 dB | ~175 deg | 0.49 | 1.7 / 0.5 phon |
| Ours, warm (matched to vintage) | ~285 Hz | 11 dB | 9-10 dB | ~173 deg | 0.31-0.36 | 2.3 / 1.7 phon |
| Ours, modern (Depth 0.8)* | ~460 Hz | 7 dB | 9 dB | ~175 deg | ~0.38 | 1.1 / 0.7 phon |

*Corrected 2026-12-18: the first version of this row was the warm voicing
at Depth 0.8 (fxrender read "middle" as up; it now accepts mid or
middle). The corrected row was measured after the loudness correction
became always-on (half steady), which flattens the bass/treble swing.

Gain law check: for the same dB depth, a linear amplitude law
(g = 1 + a sin) spends more time in the lower half than our equal-power
law (g = sqrt(1 + a sin)): at ~13 dB, 0.39 vs 0.28. The pedals' numbers
fit the linear law.
