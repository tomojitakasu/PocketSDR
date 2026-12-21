# MBOC early-to-late spacing on recorded L1 signals

2026-12-20 · Pocket SDR v0.23 · [PR #110](https://github.com/tomojitakasu/PocketSDR/pull/110)

The wideband recording showed metre-scale pilot-to-data code differences
for both Galileo E1C and GPS/QZSS L1CP at 0.25 chip. Narrowing the spacing
helped both. The best setting changed with bandwidth, signal and sampling
rate. Keep the existing loop gain and make spacing selectable.

Set `sp_corr_mboc` before starting the receiver. It sets the full Early-to-Late
distance on E1B, E1C and L1CP only. Zero inherits `sp_corr`. B1CP currently
uses a BOC(1,1) replica and still follows `sp_corr`. A starting point for a
wideband recording is `sp_corr_mboc = 0.125`. For narrow bands also test
0.15–0.25 chip. Check the signal pairs separately.

## Replay results

Each entry is the **median across satellites of the time RMS code difference
in metres**, with no mean removed. Columns give spacing in chips. The last
column uses 1/12 chip with a different DLL gain. All other columns keep the
v0.23 gain. See [per-satellite results](mboc_spacing.csv) for all eight settings.

| Recording | Pair | PRNs | 0.25 | 0.20 | 0.15 | 0.125 | 0.10 | 1/12 | 1/12 scaled |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| USRP, 60 s | E1C − E1B | 3 | 6.92 | 0.68 | 0.18 | 0.16 | 0.11 | 0.07 | 0.05 |
| USRP, 60 s | L1CP − L1CD | 2 | 6.32 | 1.06 | 0.32 | 0.32 | 0.33 | 0.34 | 0.32 |
| FE16, 60 s | E1C − E1B | 3 | 3.87 | 0.67 | 0.19 | 0.15 | 0.12 | 0.10 | 0.11 |
| FE16, 60 s | L1CP − L1CD | 4 | 4.15 | 1.23 | 0.55 | 0.76 | 0.85 | 0.89 | 0.86 |
| FE24, 20 s | E1C − E1B | 4 | 0.18 | 0.11 | 0.13 | 0.23 | 0.35 | 0.42 | 0.50 |
| FE24, 20 s | L1CP − L1CD | 4 | 0.59 | 0.61 | 0.44 | 0.55 | 0.77 | 0.93 | 0.96 |
| FE32, 20 s | E1C − E1B | 3 | 0.23 | 0.14 | 0.09 | 0.18 | 0.31 | 0.40 | 0.41 |
| FE32, 20 s | L1CP − L1CD | 3 | 0.69 | 0.75 | 0.40 | 0.33 | 0.44 | 0.58 | 0.59 |

FE24 PRN 193 was an outlier at every spacing (19.85–69.48 m RMS).
It remained in the median and failed to synchronize the L1CP secondary
code. The cause is unresolved. The channels reported tracking lock for
all selected pairs, which alone does not establish correct code tracking.

## Controlled bandwidth and sampling-rate comparison

The following runs use the **same first 20 s of USRP data**. Each cell
shows E1C − E1B / L1CP − L1CD in metres using the same metric as above.
The digital bandwidth is twice the low-pass cutoff. A symmetric 193-tap
Kaiser FIR (beta 8) was applied at 32 MS/s with delay compensation, followed
by integer decimation where indicated. These filters approximate bandwidth
changes without reproducing a particular analog front end.

| Digital bandwidth | MS/s | 0.25 | 0.15 | 0.125 | 1/12 | 1/12 scaled |
|---|---:|---:|---:|---:|---:|---:|
| Native | 32 | 5.71 / 4.28 | 0.18 / 0.36 | 0.14 / 0.33 | 0.07 / 0.37 | 0.08 / 0.34 |
| 16.4 MHz | 32 | 7.12 / 6.02 | 0.13 / 0.37 | 0.11 / 0.38 | 0.08 / 0.41 | 0.07 / 0.38 |
| 8.7 MHz | 32 | 0.14 / 0.26 | 0.12 / 0.32 | 0.10 / 0.33 | 0.09 / 0.34 | 0.11 / 0.26 |
| 8.7 MHz | 16 | 0.11 / 0.26 | 0.11 / 0.33 | 0.08 / 0.34 | 0.09 / 0.36 | 0.12 / 0.24 |
| 4.2 MHz | 32 | 0.21 / 0.33 | 0.19 / 0.39 | 0.15 / 0.40 | 0.15 / 0.59 | 0.23 / 0.33 |
| 4.2 MHz | 16 | 0.19 / 0.31 | 0.21 / 0.39 | 0.13 / 0.40 | 0.12 / 0.58 | 0.26 / 0.31 |
| 4.2 MHz | 8 | 0.16 / 0.33 | 0.19 / 0.40 | 0.19 / 0.43 | 0.13 / 0.94 | 0.18 / 0.31 |

At 32 MS/s the 0.25-chip discrepancy grew sharply when the passband
included the BOC(6,1) lobes near ±6.138 MHz. At 4.2 MHz, decimating
from 32 to 16 MS/s had little effect. At 8 MS/s the 1/12-chip L1CP
result deteriorated with the original gain. Scaling helped L1CP in this
case but increased the E1 pair discrepancy. Sampling rate alone is a poor
basis for automatic spacing selection.

## Recordings and method

| ID | Input file | MS/s | E1 PRNs | L1C PRNs |
|---|---|---:|---|---|
| USRP | `usrp_32Msps_24MHz.bin`, CS16, nominal 24 MHz bandwidth from filename | 32 | 18, 23, 33 | 194, 195 |
| FE16 | `pocket_20260716_0406.bin`, RAW32 CH1 | 16 | 7, 13, 26 | 11, 20, 21, 195 |
| FE24 | `E1_20220114_005501_24MHz_IQ.bin`, 4.2 MHz per accompanying configuration | 24 | 2, 7, 8, 30 | 23, 193, 194, 196 |
| FE32 | `pocket_20261117_0405.bin`, RAW16 CH1 | 32 | 21, 27, 29 | 28, 194, 196 |

FE16 and FE32 tags do not specify IF bandwidth. Only the controlled
USRP sweeps hold signal, antenna and time fixed. GPS PRNs 11, 20, 21,
23 and 28 and QZSS PRNs 193–196 use the L1CP/L1CD replicas.

- A temporary MSYS2 UCRT64 AVX2 replay program used `sdr_ch_update()`
  on 20 ms blocks with 40 ms Doppler-assisted acquisition, three frequency
  bins, default acquisition decimation and bump jump off. The Doppler
  estimates came from a pilot search on the recording. The USRP I/Q was
  normalized to about 2.3 counts RMS before 4-bit quantization.
- Each spacing used independent closed loops on the same samples. L1CD
  stayed at 0.25 chip. Both E1 signals used the selected spacing. The scaled
  case used the nominal CBOC slope from PR #110 for E1B/E1C. For L1CP it
  used the analogous TMBOC approximation with normalized first sub-chip
  autocorrelation 217/396, ignoring adjacent-chip correlation. No gain
  change is enabled by the new option.
- Subtract the data code offset from the pilot offset at common epochs,
  wrap to the nearest primary-code period and multiply by the speed of
  light. Sample every 100 ms, retaining the final partial block. Use times
  after 8 s for 15/20 s runs and after 30 s for 60 s runs. The CSV also
  includes 15 s replays starting 2 and 5 s into the USRP recording.
- These differences measure agreement between tracking channels. Shared
  biases cancel, and differential hardware delay, multipath, reference
  channel noise and residual settling can all affect the results. The
  selected strong signals and short windows do not establish absolute
  accuracy, weak-signal performance or a universal optimum.
