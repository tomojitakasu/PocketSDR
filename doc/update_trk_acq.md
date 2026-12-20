# Tracking and Acquisition Speedups on x86 and ARM

2026-12-20

----

## Summary

PocketSDR now combines carrier wipeoff and code correlation in a single
loop for common tracking channels. Tracking still processes every input
sample. For narrowband signals, the receiver reduces the sampling rate
before the acquisition FFT. At 24 Msps, for example, it searches for GPS
L1 C/A at 6 Msps and starts tracking at 24 Msps.

## Tracking

For real spreading codes, `sdr_corr_std2()` mixes 16 samples at a time and
keeps the signed I/Q values in SIMD registers. All four taps (prompt, early,
late and noise) or six taps (adding very early and very late) reuse those
values without writing and rereading an intermediate buffer.

| Target | Carrier mixing and correlation |
|---|---|
| x86 AVX2 | Two small coefficient tables reproduce all 256 quantized carrier phases. `VPMADDWD` accumulates signed sample and code products. |
| ARM NEON with dot-product support | `SDOT` operates on signed bytes. For six taps, a quarter-cycle shift lets I and Q share the 64-phase carrier table. |

The correlator keeps separate sums on either side of each code boundary.
The general loop handles blocks that cross a boundary, buffer wraps, tails,
complex codes and other tap counts. AVX-512 builds retain the existing
VNNI correlator.

### QZSS L6D/L6E symbol detection

When the last eight prompt correlations provide a reliable carrier phase,
the CSK detector projects the chip samples onto that phase before correlation.
The spreading code is real, so this preserves the coherent score and allows
a 10,800-point real FFT with only 5,401 spectral products. With an unreliable
phase, the detector uses complex correlation power. At 16 Msps, chip binning
also sums the usual three or four samples per time slot directly.

Both PocketFFT and FFTW support the real transforms. For FFTW builds,
[`fftw_wisdom`](command_ref.md#sec-fftw_wisdom) can prepare both L6 paths
in one run with `-n 10800 -r 10800`.

## Acquisition

For decimation by a factor of `D`, the receiver mixes the input at full
rate, then computes one output per `D` input samples with a symmetric
low-pass FIR filter of `10D + 1` taps. The x86
AVX2/FMA, ARM NEON and portable C implementations use the same coefficients.
NEON computes four complex outputs together.

For `N` input samples per code period, the shared forward FFT, each Doppler
bin's inverse FFT and each row of accumulated power shrink from `2N` to
`2N/D` points. The search uses the low-frequency bins of the full-rate
code spectrum. Doppler spacing and integration time stay unchanged. If the
Doppler bins cannot share the shorter FFT, the channel restarts acquisition
at full rate. After detection, a three-point parabolic fit refines an
interior code-phase peak before full-rate tracking starts.

Set `acq_decim` in the [`pocket_trk` options file](command_ref.md#sec-pocket_trk)
or call `sdr_rcv_setopt("acq_decim", value)` before creating channels.

| Value | Signals eligible for decimation |
|---|---|
| `0` | None |
| `1` | L1CA and L1S |
| `2` | L1CA, L1S, E1B and E1C |
| `3` (default) | All narrowband signals listed in the command reference |

Each eligible channel selects the largest factor in {2, 3, 4, 6, 8} that divides
`N` and preserves the signal's minimum rate of 6 or 8 Msps. Otherwise it
uses the input rate. Standalone `pocket_acq` and direct calls to
`sdr_search_code()` continue to use the input rate.

The receiver cannot infer the analog front-end bandwidth.
Decimation can remove useful high-frequency components of wideband E1 or
L1C recordings. **Use `0` or `1` to keep those signals at full rate.**

## Measurements

The table shows median time per tracking correlator call on one core with
16,000 synthetic samples at 16 Msps. Each comparison uses the previous
implementation on the same processor.

| Processor | Taps | Before (µs) | After (µs) | Speedup |
|---|---:|---:|---:|---:|
| AMD Ryzen AI 9 HX 370 (AVX2) | 4 | 5.84 | 3.98 | 1.47× |
| AMD Ryzen AI 9 HX 370 (AVX2) | 6 | 7.25 | 4.98 | 1.46× |
| Raspberry Pi 5 (NEON) | 4 | 14.18 | 7.78 | 1.82× |
| Raspberry Pi 5 (NEON) | 6 | 17.81 | 9.47 | 1.88× |

The x86 test used GCC 15.2 and the median of three runs of nine timed
batches each. The ARM test used GCC 14.2 and 11 batches. Separate checks
on each platform confirmed bit-for-bit agreement with the previous
correlator, including the prompt sums on both sides of a code boundary.

### Acquisition timing

- **Ryzen AI 9 HX 370.** With 24 Msps L1CA input, 21 Doppler bins and 20 ms
  integration, decimation by four reduced median acquisition time from
  126.31 to 22.58 ms (5.6×) over 20 trials per setting.
- **Raspberry Pi 5.** With decimation already enabled at 24 Msps, replacing
  the C filter with NEON reduced the time per L1CA acquisition update by
  3.2% for 21 bins and 13.7% for three assisted bins.
  The filter accounts for a larger share of the work with fewer FFTs.

On both platforms, replaying the first 98 ms of the L1CA recordings with
and without decimation yielded the same 10 satellites at 12 Msps and nine
at 24 Msps. No channel lost lock during those short replays.
