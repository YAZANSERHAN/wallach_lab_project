# Underwater Acoustic Stimulus System

A four-channel speaker driver for fish behavior experiments in Dr. Avner Wallach's lab (Technion, Project A).

An Adafruit Grand Central M4 generates the stimulus on its 12-bit DACs at 384 kHz. Each channel passes through an RC reconstruction filter, a 74HC4066 analog switch and an LM386 power amplifier to an 8 Ω speaker in one corner of a 2 × 2 m pool. Each speaker is switched on or off independently, so the researcher controls where the sound comes from.

Author: Yazan Sarhan. Supervisor: Dr. Avner Wallach.

## Repository layout

| Folder | Contents |
| --- | --- |
| `firmware/` | Arduino sketch for the Grand Central M4 |
| `hardware/` | Fusion Electronics schematic and board files, Gerbers, bill of materials |
| `docs/` | Final report, presentation and poster (PDF) |
| `docs/images/` | Schematics and PCB layout |
| `docs/images/scope/` | Oscilloscope captures (breadboard and PCB) |
| `docs/images/pcb/` | Assembly and test bench photos of the PCB |
| `docs/images/enclosure/` | Speaker box design renders, printing, finished boxes and water test |

## Stimulus modes

| Mode | Method | Parameters |
| --- | --- | --- |
| Sine | DDS, phase accumulator over a 1024-point sine table with linear interpolation | Frequency, amplitude, play time |
| White noise | xorshift pseudo-random generator | Amplitude, play time |
| Noise pulse | White noise burst of p ms, repeated every r ms | p, r, number of bursts, amplitude |

Each DAC has its own generator with its own settings, so the two speaker pairs can play different stimuli at the same time. A0 feeds channels 1 and 4, A1 feeds channels 2 and 3, and the 74HC4066 selects which speakers hear them.

| Channel | Control pin | Switch | DAC | Amplifier | Connector |
| --- | --- | --- | --- | --- | --- |
| 1 | D2 (CNTRL1) | A | A0 | U1 | SPKR |
| 2 | D3 (CNTRL2) | B | A1 | U3 | SPKR1 |
| 3 | D4 (CNTRL3) | C | A1 | U2 | SPKR2 |
| 4 | D5 (CNTRL4) | D | A0 | U4 | SPKR3 |

## Serial commands

115200 baud, one command per line.

| Command | Action | Default |
| --- | --- | --- |
| `t0` / `t1` / `tb` | Next settings go to A0 / A1 / both | both |
| `s0` / `s1` / `s2` | Select sine / white noise / noise pulse | `s0` |
| `f<Hz>` | Sine frequency, 10 to 20000 Hz; also sets the highest clean amplitude for that frequency | 1000 |
| `a<0..1>` | Sine amplitude (overrides the automatic value) | set by `f` |
| `auto1` / `auto0` | Automatic amplitude per frequency on / off | on |
| `n<0..1>` | Noise amplitude | 0.3 |
| `p<ms>` | Burst length | 50 ms |
| `r<ms>` | Burst period, from the start of one burst to the start of the next | 500 ms |
| `b<N>` | Number of bursts in `s2`, then silence (0 = forever) | 0 |
| `d<ms>` | Play time for `s0` / `s1`, then silence (0 = forever) | 0 |
| `on1` .. `on4` | Turn one channel on (restarts the timing of its DAC) | |
| `off1` .. `off4` | Turn one channel off | |
| `on` / `off` (or `stop`) | All four channels on / off | |
| `?` | Print the settings of both DACs | |

When a timed play ends, the board prints `done A0: ...` or `done A1: ...`.

Example, one command per line: three noise bursts on channel 1 and a 2 second, 1 kHz tone on channel 2:

```
t0  s2  p50  r500  b3
t1  s0  f1000  d2000
on1  on2
```

Safety: all channels start off at power-up, and each channel turns itself off after 60 s on.

## Hardware summary

| Part | Value | Role |
| --- | --- | --- |
| R1, C7 (per channel) | 1 kΩ, 47 nF | RC reconstruction filter, corner about 3.4 kHz |
| 74HC4066 | 3.3 V supply | Analog switch per channel |
| C1, P1 | 1 µF, 10 kΩ pot | Input coupling and level |
| LM386N-4 | Gain 20 | Power amplifier (5 to 18 V supply) |
| C6 | 22 µF | Bypass on LM386 pin 7 |
| R3, C5 | 10 Ω, 47 nF | Zobel network |
| C4 | 220 µF | Output coupling to the speaker |
| D1 | 1N5400, 3 A | Reverse polarity protection on Vin |
| C2 + 100 nF per amplifier | 100 µF | Supply decoupling |

## Getting started

1. Install the Arduino IDE and add the Adafruit SAMD boards package. Select **Adafruit Grand Central M4**.
2. Open `firmware/four_speaker_pcb/four_speaker_pcb.ino` and upload it to the board.
3. Plug the PCB shield onto the Grand Central headers and connect the speakers to SPKR, SPKR1, SPKR2 and SPKR3.
4. Connect the 12.7 V battery to Vin. D1 protects the board if the battery is reversed.
5. Open the Serial Monitor at 115200 baud with "Newline" line ending, and send the commands below.

## Measurements

### PCB (final board, with the RC filter)

Frequency sweep with all four volume pots at max, firmware at 384 kHz, measured at the speaker output. At each frequency `a` is the highest amplitude that still gives a clean sine; spot checks on the other three channels matched, so one table serves all four. These values are the firmware's default amplitude table.

| Frequency | a | Vout (peak-to-peak) | Gain (V/V) | Gain |
| --- | --- | --- | --- | --- |
| 10 Hz | 0.30 | 7.76 V | 8.71 | 18.8 dB |
| 20 Hz | 0.22 | 9.25 V | 14.16 | 23.0 dB |
| 50 Hz | 0.175 | 9.25 V | 17.80 | 25.0 dB |
| 100 Hz | 0.17 | 9.36 V | 18.55 | 25.4 dB |
| 300 Hz | 0.17 | 9.44 V | 18.70 | 25.4 dB |
| 500 Hz | 0.17 | 9.36 V | 18.55 | 25.4 dB |
| 1 kHz | 0.17 | 9.28 V | 18.39 | 25.3 dB |
| 3 kHz | 0.21 | 9.20 V | 14.76 | 23.4 dB |
| 5 kHz | 0.28 | 9.25 V | 11.13 | 20.9 dB |
| 7 kHz | 0.36 | 9.36 V | 8.76 | 18.8 dB |
| 8 kHz | 0.40 | 9.36 V | 7.88 | 17.9 dB |
| 9 kHz | 0.45 | 9.44 V | 7.07 | 17.0 dB |
| 10 kHz | 0.48 | 9.20 V | 6.46 | 16.2 dB |
| 15 kHz | 0.70 | 9.25 V | 4.45 | 13.0 dB |
| 20 kHz | 0.80 | 8.00 V | 3.37 | 10.5 dB |

The gain is flat at about 18.5 (25.4 dB) from 100 Hz to 1 kHz, close to the LM386 gain of 20, falls above the RC corner at about 3.4 kHz, and falls below 50 Hz because of the coupling capacitors. 10 Hz and 20 kHz are the limits of the board: higher `a` clips there. Chart: `docs/images/pcb/frequency_response.png`. Details in Section 9 of the report.

### Breadboard (before the RC filter)

Single channel prototype. Scope captures in `docs/images/scope/` (`breadboard_*`).

| Frequency | Peak-to-peak |
| --- | --- |
| 501 Hz | 7.04 V |
| 1 kHz | 6.80 V |
| 2 kHz | 8.40 V (uncertain scope reading) |
| 15 kHz | 5.28 V |
