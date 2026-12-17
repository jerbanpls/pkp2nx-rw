# Performance reference: Pokopia on Switch 1

These are measurements from the maintainer's own play sessions on two consoles,
as a reference point for your own setup. They come from the runtime's logs, not
from a benchmark: normal play, in towns, menus, Link Play and Cloud Islands. Your
numbers will differ with your settings, your overclock and where you play.

**Data:** 55 game sessions, about 5.8 hours of play, December 16-17, 2026,
handheld mode only. Docked play is not measured here.

## Setup

| | Switch V1 | Switch Lite |
|---|---|---|
| Firmware | 22.5.0 | 22.5.0 |
| Atmosphère / Hekate | 1.12.3 / 6.5.6 | 1.12.3 / 6.5.6 |
| Overclock | Horizon OC 2.6.2: CPU stock, GPU governor on, RAM 1833/1866 MHz | Horizon OC 2.6.2: CPU stock, GPU governor on, RAM 2000 MHz |
| Game | Pokopia 3.0.0 | Pokopia 3.0.0 |
| Mode | handheld | handheld |

## Settings (PKP2NX settings app)

All 55 sessions used these, except one session at 960x540 (marked in the table at the end).

| Setting | Value |
|---|---|
| Render | 1280x720 |
| Upscaling | Sharp |
| FPS limit | 30 |
| Dynamic resolution | on, down to 704x396 |
| Texture size | 512 |
| Texture detail | 256 colour |
| RAM compression | on |
| Fourth core | service |

## Summary

| | Switch V1 | Switch Lite |
|---|---|---|
| Sessions | 27 | 28 |
| Play time logged | 2.9 h | 2.9 h |
| Average frame rate | 28.9 fps | 28.7 fps |
| Average frame time | 34.6 ms | 34.8 ms |
| Frames on the 30 fps beat (34 ms or less) | 89.6% | 97.4% |
| Frames over 50 ms (a visible hitch) | 0.65% | 0.19% |
| GPU busy per frame | 18.1 ms of 33.3 | 19.7 ms of 33.3 |

How frame times were spread (share of all frames; 20-34 ms is on the 30 fps beat):

| Frame time | <20 | 20-34 | 34-50 | 50-67 | 67-100 | 100-200 | 200+ |
|---|---|---|---|---|---|---|---|
| Switch V1 | 0.12% | 89.46% | 9.78% | 0.42% | 0.16% | 0.03% | 0.03% |
| Switch Lite | 0.13% | 97.29% | 2.39% | 0.10% | 0.05% | 0.01% | 0.03% |

## Charts

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/perf-fps-dark.svg">
  <img alt="Average frame rate per session: almost all sessions between 26 and 30 fps on both consoles, one Lite session at 19.8 fps" src="img/perf-fps-light.svg">
</picture>

One Lite session (2026-12-17-r20) averages 19.8 fps. Its frames were on the beat
98% of the time, so a few very long pauses (over 200 ms, such as loading) pulled
the average down rather than slow play.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/perf-slow-dark.svg">
  <img alt="Frames over 34 ms per session: the Lite stays under 7%, the V1 mostly 3-12% with a few sessions at 20-37%" src="img/perf-slow-light.svg">
</picture>

The Lite holds the 30 fps beat more steadily than the V1. Most of the V1's
missed frames are mild (34-50 ms, a frame shown one refresh late).

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/perf-gpu-dark.svg">
  <img alt="GPU busy per frame: 12 to 24 ms on both consoles, below the 33.3 ms budget" src="img/perf-gpu-light.svg">
</picture>

The GPU is busy 12-24 ms of each 33.3 ms frame, so at these settings the GPU has
headroom. Missed frames come from elsewhere: CPU time, loading or waits.

## What the logs do not tell

- **Resolution during play.** The log records only the smallest and largest
  scene size of each 600 frames, and "smallest" also catches small passes (the
  map, UI), which is why it goes below the 704x396 floor in the table. The largest
  was 1280x720 in every session. An average-resolution line is planned.
- **Clocks during play.** The log has the clocks at boot only, before Horizon OC's
  game profile applies, so they are in the table for completeness, not as the
  overclock used. The overclock profile is in Setup above.
- **Docked play, OLED models, other firmware.** Not measured.

## Add your own numbers

Copy your logs (`sdmc:/switch/ounce2nx/games/pokopia/logs/last.log` and
`prev.log`) to `logs/<date>/<console>/` on your PC, then:

```bash
python3 scripts/perf-summary.py logs --out perf
python3 scripts/perf-charts.py perf/sessions.json --out perf/charts
```

`perf/sessions.csv` has one line per session. Name a console folder `lite...`
to have it drawn as a Switch Lite.

<details>
<summary>Every session</summary>

| Session | Console | Runtime build | Minutes | Avg fps | Avg frame ms | Over 34 ms | Over 50 ms | GPU ms | Render | Scene size range seen | Clocks at boot (CPU/GPU/mem MHz) |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 2026-12-16-r2 | Switch Lite | c72d9d13 | 8.4 | 26.16 | 38.23 | 4.3% | 0.33% | 15.1 | 1280x720 | 224x126 to 1280x720 | 1020/461/1866 |
| 2026-12-16-r2 | Switch Lite | ef2f34ce | 11.8 | 30.01 | 33.33 | 6.3% | 0.04% | 18.32 | 960x540 | 192x108 to 1280x720 | 612/461/2000 |
| 2026-12-16-r2 | Switch V1 | c72d9d13 | 8.4 | 28.45 | 35.16 | 9.2% | 0.60% | 15.88 | 1280x720 | 167x94 to 1280x720 | 1224/461/1833 |
| 2026-12-16-r2 | Switch V1 | d0e27482 | 8.2 | 29.19 | 34.25 | 8.1% | 0.34% | 15.08 | 1280x720 | 153x86 to 1280x720 | 1224/461/1833 |
| 2026-12-16-r3 | Switch Lite | 21a1696f | 10.0 | 29.62 | 33.77 | 5.4% | 0.35% | 17.65 | 1280x720 | 224x126 to 1280x720 | 1020/461/1866 |
| 2026-12-16-r3 | Switch V1 | 21a1696f | 7.1 | 27.75 | 36.03 | 10.3% | 0.52% | 15.13 | 1280x720 | 185x104 to 1280x720 | 1224/461/1833 |
| 2026-12-16-r5 | Switch Lite | f70e3649 | 5.3 | 29.45 | 33.96 | 1.4% | 0.22% | 18.09 | 1280x720 | 199x112 to 1280x720 | 612/461/2000 |
| 2026-12-16-r5 | Switch V1 | f70e3649 | 5.4 | 29.13 | 34.33 | 12.5% | 0.87% | 18.82 | 1280x720 | 212x119 to 1280x720 | 1020/461/1833 |
| 2026-12-16-r6 | Switch Lite | 65a9fb46 | 4.0 | 27.67 | 36.15 | 1.9% | 0.18% | 14.74 | 1280x720 | 244x137 to 1280x720 | 612/461/2000 |
| 2026-12-16-r6 | Switch V1 | 65a9fb46 | 4.8 | 28.28 | 35.36 | 19.9% | 1.39% | 16.67 | 1280x720 | 185x104 to 1280x720 | 1020/461/1833 |
| 2026-12-16-r7 | Switch Lite | 9ad7161f | 5.4 | 29.98 | 33.36 | 1.6% | 0.08% | 22.59 | 1280x720 | 256x144 to 1280x720 | 612/461/2000 |
| 2026-12-16-r7 | Switch V1 | 9ad7161f | 5.8 | 28.32 | 35.31 | 24.7% | 2.47% | 18.16 | 1280x720 | 185x104 to 1280x720 | 1020/461/1833 |
| 2026-12-16-r8 | Switch Lite | 9ad7161f | 5.9 | 28.87 | 34.64 | 2.0% | 0.13% | 20.47 | 1280x720 | 199x112 to 1280x720 | 612/461/1600 |
| 2026-12-16-r8 | Switch V1 | 9ad7161f | 7.1 | 26.34 | 37.96 | 9.6% | 0.78% | 16.76 | 1280x720 | 199x112 to 1280x720 | 1020/461/1833 |
| 2026-12-17-r9 | Switch Lite | 9ad7161f | 3.3 | 29.92 | 33.42 | 2.3% | 0.20% | 18.18 | 1280x720 | 212x119 to 1280x720 | 1020/461/1600 |
| 2026-12-17-r9 | Switch Lite | 9ad7161f | 1.7 | 27.42 | 36.47 | 2.4% | 0.22% | 12.42 | 1280x720 | 1120x630 to 1280x720 | 612/461/1600 |
| 2026-12-17-r9 | Switch V1 | 9ad7161f | 6.1 | 29.72 | 33.64 | 10.5% | 0.62% | 18.17 | 1280x720 | 212x119 to 1280x720 | 1020/461/1833 |
| 2026-12-17-r9 | Switch V1 | 9ad7161f | 1.7 | 29.98 | 33.36 | 6.1% | 0.07% | 12.38 | 1280x720 | 1216x684 to 1280x720 | 1020/461/1833 |
| 2026-12-17-r10 | Switch Lite | 604d085b | 2.8 | 29.46 | 33.94 | 1.9% | 0.18% | 15.31 | 1280x720 | 244x137 to 1280x720 | 612/461/2000 |
| 2026-12-17-r10 | Switch Lite | 9ad7161f | 3.3 | 29.92 | 33.42 | 2.8% | 0.28% | 16.86 | 1280x720 | 244x137 to 1280x720 | 1020/461/1866 |
| 2026-12-17-r10 | Switch V1 | 604d085b | 2.7 | 25.72 | 38.89 | 8.3% | 1.40% | 14.19 | 1280x720 | 224x126 to 1280x720 | 1020/461/1833 |
| 2026-12-17-r10 | Switch V1 | 9ad7161f | 3.3 | 27.53 | 36.32 | 6.8% | 1.11% | 16.11 | 1280x720 | 199x112 to 1280x720 | 1020/461/1833 |
| 2026-12-17-r11 | Switch Lite | b8e6f4c8 | 3.0 | 27.8 | 35.97 | 1.8% | 0.14% | 14.29 | 1280x720 | 244x137 to 1280x720 | 612/461/2000 |
| 2026-12-17-r11 | Switch V1 | b8e6f4c8 | 2.7 | 29.46 | 33.95 | 8.7% | 1.33% | 14.96 | 1280x720 | 185x104 to 1280x720 | 1020/461/1833 |
| 2026-12-17-r12 | Switch Lite | cbb55fc7 | 3.9 | 29.59 | 33.8 | 1.9% | 0.31% | 19.32 | 1280x720 | 212x119 to 1280x720 | 612/461/1600 |
| 2026-12-17-r12 | Switch V1 | cbb55fc7 | 4.2 | 28.85 | 34.66 | 5.5% | 0.88% | 18.03 | 1280x720 | 199x112 to 1280x720 | 1020/461/1833 |
| 2026-12-17-r13 | Switch Lite | 51f8543b | 3.9 | 29.67 | 33.7 | 2.2% | 0.21% | 18.93 | 1280x720 | 212x119 to 1280x720 | 612/461/1600 |
| 2026-12-17-r13 | Switch V1 | 51f8543b | 3.5 | 28.94 | 34.56 | 4.3% | 0.75% | 16.43 | 1280x720 | 212x119 to 1280x720 | 1020/461/1833 |
| 2026-12-17-r14 | Switch Lite | 8a101366 | 4.2 | 29.73 | 33.63 | 1.9% | 0.19% | 20.91 | 1280x720 | 212x119 to 1280x720 | 612/461/1600 |
| 2026-12-17-r14 | Switch V1 | 8a101366 | 4.3 | 28.71 | 34.83 | 3.8% | 0.78% | 16.92 | 1280x720 | 224x126 to 1280x720 | 1020/461/1833 |
| 2026-12-17-r15 | Switch Lite | 17c9bdff | 5.9 | 29.66 | 33.71 | 3.6% | 0.28% | 21.56 | 1280x720 | 224x126 to 1280x720 | 1020/461/1866 |
| 2026-12-17-r15 | Switch V1 | 17c9bdff | 5.4 | 29.6 | 33.79 | 9.2% | 0.42% | 17.19 | 1280x720 | 185x104 to 1280x720 | 1224/461/1833 |
| 2026-12-17-r16 | Switch Lite | 17c9bdff | 6.7 | 29.33 | 34.09 | 1.3% | 0.10% | 21.54 | 1280x720 | 244x137 to 1280x720 | 612/461/2000 |
| 2026-12-17-r16 | Switch V1 | 17c9bdff | 6.5 | 29.16 | 34.29 | 7.5% | 0.89% | 19.69 | 1280x720 | 199x112 to 1280x720 | 1020/461/1833 |
| 2026-12-17-r17-cloudprobe | Switch Lite | 17c9bdff | 2.7 | 29.92 | 33.42 | 2.3% | 0.15% | 15.24 | 1280x720 | 212x119 to 1280x720 | 612/461/1600 |
| 2026-12-17-r17-cloudprobe | Switch Lite | 17c9bdff | 3.3 | 29.96 | 33.38 | 1.2% | 0.13% | 21.41 | 1280x720 | 256x144 to 1280x720 | 612/461/2000 |
| 2026-12-17-r17-cloudprobe | Switch V1 | 17c9bdff | 2.7 | 29.51 | 33.89 | 6.2% | 1.21% | 17.88 | 1280x720 | 212x119 to 1280x720 | 1020/461/1833 |
| 2026-12-17-r17-cloudprobe | Switch V1 | 17c9bdff | 3.5 | 28.06 | 35.64 | 5.5% | 1.00% | 16.73 | 1280x720 | 212x119 to 1280x720 | 1020/461/1833 |
| 2026-12-17-r18-cloud2 | Switch Lite | 7a7a37c5 | 11.5 | 30.0 | 33.33 | 1.0% | 0.09% | 17.63 | 1280x720 | 212x119 to 1280x720 | 612/461/1600 |
| 2026-12-17-r18-cloud2 | Switch V1 | 7a7a37c5 | 11.4 | 29.12 | 34.34 | 36.9% | 0.77% | 18.52 | 1280x720 | 199x112 to 1280x720 | 1020/461/1833 |
| 2026-12-17-r19 | Switch Lite | 3a1ac260 | 14.7 | 27.29 | 36.65 | 2.8% | 0.15% | 23.57 | 1280x720 | 199x112 to 1280x720 | 1020/461/1600 |
| 2026-12-17-r19 | Switch Lite | 3a1ac260 | 2.6 | 29.91 | 33.43 | 2.7% | 0.28% | 16.34 | 1280x720 | 256x144 to 1280x720 | 612/461/1600 |
| 2026-12-17-r19 | Switch V1 | 3a1ac260 | 20.3 | 29.47 | 33.93 | 3.4% | 0.17% | 20.25 | 1280x720 | 185x104 to 1280x720 | 1224/461/1833 |
| 2026-12-17-r20 | Switch Lite | 8a101366 | 8.6 | 19.77 | 50.59 | 1.9% | 0.36% | 19.19 | 1280x720 | 199x112 to 1280x720 | 612/461/1600 |
| 2026-12-17-r20 | Switch V1 | 87b1f81b | 9.2 | 29.35 | 34.07 | 2.7% | 0.26% | 18.44 | 1280x720 | 167x94 to 1280x720 | 1224/461/1833 |
| 2026-12-17-r21 | Switch Lite | 87b1f81b | 8.0 | 29.01 | 34.47 | 2.1% | 0.24% | 21.03 | 1280x720 | 199x112 to 1280x720 | 612/461/1600 |
| 2026-12-17-r21 | Switch V1 | 87b1f81b | 8.0 | 28.63 | 34.93 | 2.7% | 0.31% | 17.53 | 1280x720 | 185x104 to 1280x720 | 1224/461/1833 |
| 2026-12-17-r22 | Switch Lite | 2a7c659c | 8.0 | 29.94 | 33.4 | 1.7% | 0.15% | 23.2 | 1280x720 | 199x112 to 1280x720 | 612/461/1600 |
| 2026-12-17-r22 | Switch V1 | 2a7c659c | 8.3 | 29.13 | 34.33 | 5.4% | 0.32% | 18.94 | 1280x720 | 167x94 to 1280x720 | 1224/461/1833 |
| 2026-12-17-r24 | Switch Lite | 2bdb3b84 | 13.7 | 29.96 | 33.38 | 1.4% | 0.18% | 23.25 | 1280x720 | 224x126 to 1280x720 | 612/461/1600 |
| 2026-12-17-r24 | Switch V1 | 2bdb3b84 | 13.6 | 29.83 | 33.52 | 10.7% | 0.23% | 21.05 | 1280x720 | 153x86 to 1280x720 | 1224/461/1833 |
| 2026-12-17-r25 | Switch Lite | 8e3b047f | 5.0 | 29.83 | 33.52 | 1.7% | 0.13% | 23.21 | 1280x720 | 256x144 to 1280x720 | 612/461/1600 |
| 2026-12-17-r25 | Switch V1 | 8e3b047f | 5.1 | 29.02 | 34.46 | 25.4% | 1.30% | 22.57 | 1280x720 | 256x144 to 1280x720 | 1020/461/1833 |
| 2026-12-17-r26 | Switch Lite | d4ffc7cf | 4.2 | 29.86 | 33.48 | 2.2% | 0.21% | 19.15 | 1280x720 | 244x137 to 1280x720 | 612/461/2000 |
| 2026-12-17-r26 | Switch V1 | d4ffc7cf | 4.2 | 29.78 | 33.57 | 6.9% | 0.36% | 19.01 | 1280x720 | 185x104 to 1280x720 | 1224/461/1833 |

</details>
