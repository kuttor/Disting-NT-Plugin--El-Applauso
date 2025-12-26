# El Applauso v1.0.0

### A Multi-Clapper Percussion Synthesizer for Expert Sleepers Disting NT

---

```
    ███████╗██╗          █████╗ ██████╗ ██████╗ ██╗      █████╗ ██╗   ██╗███████╗ ██████╗ 
    ██╔════╝██║         ██╔══██╗██╔══██╗██╔══██╗██║     ██╔══██╗██║   ██║██╔════╝██╔═══██╗
    █████╗  ██║         ███████║██████╔╝██████╔╝██║     ███████║██║   ██║███████╗██║   ██║
    ██╔══╝  ██║         ██╔══██║██╔═══╝ ██╔═══╝ ██║     ██╔══██║██║   ██║╚════██║██║   ██║
    ███████╗███████╗    ██║  ██║██║     ██║     ███████╗██║  ██║╚██████╔╝███████║╚██████╔╝
    ╚══════╝╚══════╝    ╚═╝  ╚═╝╚═╝     ╚═╝     ╚══════╝╚═╝  ╚═╝ ╚═════╝ ╚══════╝ ╚═════╝ 
                                        
                            👏 The Sound of Many Hands 👏
```

---

## Overview

**El Applauso** is a sophisticated handclap synthesizer that goes far beyond simple sample playback. It synthesizes crowds of up to 8 individual "clappers," each with their own unique timing, pitch, velocity, and tonal characteristics—creating everything from tight, punchy electronic claps to sprawling, organic crowd applause.

Three distinct synthesis models capture the character of classic drum machines and real acoustic phenomena:

- **Helmholtz** — Physical modeling based on hand cavity resonance
- **TR-808** — The iconic filtered noise burst with 4-tap attack
- **TR-909** — Snappier, crunchier with initial click transient

---

## Features

### 🎛️ Three Synthesis Engines

| Model | Character | Best For |
|-------|-----------|----------|
| **Helmholtz** | Warm, organic, woody | Acoustic music, natural textures |
| **TR-808** | Classic, punchy, smooth | House, hip-hop, electro |
| **TR-909** | Snappy, aggressive, crunchy | Techno, industrial, hard styles |

### 👥 Crowd Simulation

Transform a single clap into a crowd of up to 8 independent clappers:

- **Spread** — Distribute claps across time (0-300ms window)
- **Humanize** — Add timing jitter for natural feel
- **Per-Clapper Variation** — Each hand sounds different

### 🎭 Deep Variation Control

Six parameters to humanize your crowd:

| Parameter | Effect |
|-----------|--------|
| **Velocity** | Volume differences between clappers |
| **Mute** | Random chance of silent hands |
| **Pitch** | Pitch variation per clapper |
| **Decay** | Length variation per clapper |
| **Intensity** | Tonal variation (808/909 only) |
| **Humanize** | Timing jitter within spread window |

### 👏 Applause Mode

Set **Clappers** to "Applause" for continuous, self-generating crowd applause—no trigger needed. Perfect for:
- Audience simulation
- Textural soundscapes
- Live performance endings
- Generative compositions

### 🎚️ Built-in Schroeder Reverb

Warm room reverb with natural decay, specifically tuned for percussive transients.

---

## Installation

1. Copy `elApplauso.instruments` to your Disting NT SD card:
   ```
   /plugins/elApplauso.instruments
   ```

2. Power cycle your Disting NT

3. Navigate to **Instruments → El Applauso**

---

## Parameters

### Sound Page

| Parameter | Range | Description |
|-----------|-------|-------------|
| **Model** | Helmholtz / TR-808 / TR-909 | Synthesis engine selection |
| **Pitch** | -12 to +12 st | Global pitch offset in semitones |
| **Gain** | 0-106 | Output level (100 = unity, 106 = +0.6dB boost) |
| **Decay** | 0-10 | Clap tail length |
| **Reverb** | 0-100% | Room reverb mix |
| **Hand Style** | 0-100% | Cupped vs flat hand (Helmholtz only) |
| **Tone** | 0-100% | Brightness (808/909 only) |
| **Body** | 0-100% | Low-mid resonance (808/909 only) |
| **Noise** | 0-100% | Raw noise mix (808/909 only) |

### Crowd Page

| Parameter | Range | Description |
|-----------|-------|-------------|
| **Clappers** | 1-8 / Applause | Number of simultaneous clappers |
| **Spread** | 0-100% | Time distribution window (0-300ms) |
| **Envelope** | Off / Hamming / Up Ramp / Triangle / Exp Down / Square | Amplitude shape across crowd |

### Variation Page

All parameters range **0-10**. At 0, minimal variation. At 10, maximum humanization.

| Parameter | Description |
|-----------|-------------|
| **Velocity** | Per-clapper volume randomization |
| **Mute** | Probability of random silence (never mutes first clapper) |
| **Pitch** | Per-clapper pitch deviation |
| **Decay** | Per-clapper decay length variation |
| **Intensity** | Tone/body variation for 808/909 |
| **Humanize** | Timing jitter (works even at Spread=0) |

### Routing Page

| Parameter | Description |
|-----------|-------------|
| **Trigger** | CV input for triggering claps |
| **Output L** | Left audio output bus |
| **Output R** | Right audio output bus (optional, mono if not set) |
| **Out Mode** | Add (mix with bus) or Replace (overwrite bus) |

---

## Usage Tips

### Getting Started

1. Set **Model** to TR-808 for classic sound
2. Set **Clappers** to 1, **Spread** to 0
3. Trigger with a gate signal
4. Adjust **Decay** and **Gain** to taste

### Building a Crowd

1. Increase **Clappers** to 4-8
2. Set **Spread** to 30-50% for rhythmic flam
3. Add **Humanize** at 3-5 for natural timing
4. Set **Velocity** variation to 4-6 for dynamics

### Natural Acoustic Claps

1. Use **Helmholtz** model
2. **Hand Style** around 70%
3. **Clappers** at 3-5 with **Spread** 20-40%
4. All variation parameters at 3-4
5. **Reverb** at 20-40%

### Tight Electronic Claps

1. Use **TR-808** or **TR-909**
2. **Clappers** at 1-2, **Spread** at 0-10%
3. **Humanize** at 0-2
4. **Reverb** at 0-15%

### Stadium Applause

1. Set **Clappers** to "Applause"
2. **Spread** at 60-80%
3. All variation parameters at 6-8
4. **Reverb** at 40-60%
5. No trigger needed—continuous output

### Layering with Other Drums

- Use **Out Mode: Add** to layer with existing bus content
- Route to a separate bus and mix externally for more control
- Stack multiple El Applauso instances for massive crowds

---

## Display

The custom UI provides real-time feedback:

```
┌─────────────────────────────────────────┐
│            EL APPLAUSO                  │
│              TR-808                     │
│  PITCH +0    GAIN 100    DECAY 5        │
│  HANDS 4     SPREAD 50   REVERB 20      │
│  V▓▓░░ M░░░░ P▓░░░ D▓▓░░ I░░░░ H▓▓▓░    │
│  OUT ▓▓▓▓░░░░░░ ▓▓▓░░░░░░  ████░░░░     │
└─────────────────────────────────────────┘
```

- **Row 1**: Plugin name
- **Row 2**: Current model
- **Row 3**: Pitch, Gain, Decay values
- **Row 4**: Hands count, Spread, Reverb
- **Row 5**: Variation bars (V=Velocity, M=Mute, P=Pitch, D=Decay, I=Intensity, H=Humanize)
- **Row 6**: Stereo output meters + active clapper indicators

---

## Technical Specifications

| Specification | Value |
|---------------|-------|
| Max Polyphony | 8 simultaneous clappers |
| Sample Rate | Follows system (48kHz typical) |
| CPU Usage | Low-moderate |
| Latency | Zero (direct synthesis) |
| Trigger Threshold | >1.0V |

### Synthesis Details

**Helmholtz Model**
- Band-pass filtered noise through resonant cavity simulation
- Frequency determined by "hand size" (pitch variation)
- Excitation controls attack sharpness
- Physical modeling of cupped hand acoustics

**TR-808 Model**
- 4-tap attack envelope (0ms, 8.5ms, 17ms, 25.5ms)
- Band-pass body + high-pass crack + raw noise
- Exponential decay tail
- Classic filtered noise character

**TR-909 Model**
- 3-tap attack with initial click transient
- Slightly different timing than 808
- Soft saturation for crunch
- More aggressive, snappy character

**Reverb**
- Schroeder topology: 4 parallel comb filters + 2 series allpass diffusers
- RT60: 0.3s to 1.5s based on amount
- Input filtering removes mud and harsh highs
- Optimized for percussive transients

---

## Signal Flow

```
                    ┌──────────────────────────────────────┐
                    │           PER-CLAPPER                │
  TRIGGER ──────────┤  ┌─────────────────────────────────┐ │
                    │  │  Unique Seed (RNG)              │ │
                    │  │         │                       │ │
                    │  │    ┌────┴────┐                  │ │
                    │  │    │ Timing  │◄── Humanize      │ │
                    │  │    │ Jitter  │                  │ │
                    │  │    └────┬────┘                  │ │
                    │  │         │                       │ │
                    │  │    ┌────┴────┐                  │ │
                    │  │    │ Synth   │◄── Pitch Var     │ │
                    │  │    │ Engine  │◄── Decay Var     │ │
                    │  │    │         │◄── Intensity     │ │
                    │  │    └────┬────┘                  │ │
                    │  │         │                       │ │
                    │  │    ┌────┴────┐                  │ │
                    │  │    │Velocity │◄── Velocity Var  │ │
                    │  │    │  VCA    │◄── Mute          │ │
                    │  │    └────┬────┘                  │ │
                    │  │         │                       │ │
                    │  │    ┌────┴────┐                  │ │
                    │  │    │  Pan    │◄── Spread        │ │
                    │  │    └────┬────┘                  │ │
                    │  └─────────│───────────────────────┘ │
                    │            │  (×8 clappers)          │
                    └────────────┼─────────────────────────┘
                                 │
                           ┌─────┴─────┐
                           │   Mixer   │
                           │  (stereo) │
                           └─────┬─────┘
                                 │
                           ┌─────┴─────┐
                           │ DC Block  │
                           └─────┬─────┘
                                 │
                           ┌─────┴─────┐
                           │  Reverb   │
                           │(Schroeder)│
                           └─────┬─────┘
                                 │
                           ┌─────┴─────┐
                           │ Soft Clip │
                           │  (tanh)   │
                           └─────┬─────┘
                                 │
                            OUTPUT L/R
```

---

## Changelog

### v1.0.0 (December 2024)
- 🎉 Initial public release
- Three synthesis models: Helmholtz, TR-808, TR-909
- Up to 8 independent clappers with per-clapper variation
- Applause mode for continuous crowd simulation
- Built-in Schroeder reverb
- Comprehensive variation system (velocity, mute, pitch, decay, intensity, humanize)
- Real-time UI with output metering and activity visualization

---

## Credits

**El Applauso** was developed for the Expert Sleepers Disting NT platform.

Synthesis models inspired by:
- Roland TR-808 and TR-909 drum machines
- Hermann von Helmholtz's acoustic resonance research
- The universal language of appreciation 👏

---

## License

This plugin is provided as-is for use with the Expert Sleepers Disting NT.

---

## Support

For bug reports, feature requests, or general feedback—your input shapes future versions.

---

<div align="center">

```
        👏👏👏👏👏👏👏👏
      👏                👏
     👏   THANK  YOU    👏
      👏                👏
        👏👏👏👏👏👏👏👏
```

**El Applauso** — *Because one clap is never enough.*

</div>
