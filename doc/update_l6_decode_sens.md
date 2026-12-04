# L6 CSK Decode Sensitivity Update

Date: 2026-11-14

----

## Adopted implementation

The additional full-symbol likelihood storage and GMD/Chase decoder experiment
was not adopted: its gain was too small for the added complexity. The decoder
has been restored to the implementation present at the start of this work,
including its existing coherent CSK detector, synchronization and ten-pattern
RS retry logic. The original four improvements in the summary below were
already part of that baseline and remain intact.

The CSK-aware acquisition improvement is adopted for L6D/E. Both normal and
assisted acquisition now always use a fixed 20 ms dwell (`T_ACQ_L6`) and a
dedicated hardcoded decision threshold of 22.75 (`THRES_ACQ_L6`). These do not
share or depend on other signals' dwell/threshold settings. Experimental
`t_acq_csk`/`thres_csk` options and the opt-in configuration file were removed;
no option file is required. Native libraries/apps must be rebuilt.

The sections below preserve the experimental record, including intermediate
configurations and discarded decoder changes. Historical threshold sweeps use
the preserved experimental executables/libraries; the adopted-policy check is
`test/python/l6_acq_final.py` with `test/results/l6_adopt/final.exe`.

The adopted build was replayed without acquisition overrides on all 196
changing-symbol inputs and 32 noise spot checks. It produced the same
63 declarations and 61 reference-consistent captures as the evaluated 22.75
point, with no acquisition-coordinate/statistic differences on any of the
228 inputs. Restoring the baseline decoder retained 11 verified first frames;
none mismatched or lacked a clean reference. All 32 noise spot checks were
rejected; the larger 1,000-trial false-alarm measurement below is the previous
full evaluation, not a newly repeated final-build measurement. Results are
in `test/results/l6_adopt/summary.json`.

Final checks passed: UCRT64 library/application builds, C99 syntax checks,
`test_sdr_ch`, `test_sdr_nav`, `test_sdr_rcv`, and Python bytecode compilation.
Tests verify fixed 20 ms L6D/E decisions despite different common normal/
assisted dwell settings, and successful L6 capture despite extremely high
common acquisition thresholds. Other-signal configuration behavior is retained.

## Summary

The QZSS L6D/E navigation data decoding chain was reworked to lower the C/N0
limit of frame decoding. Four changes:

1. **Robust frame sync** (`src/sdr_nav.c`): the common CSK code-shift offset
   is estimated by a majority vote over the 10 known symbols (4 preamble +
   PRN + the next frame's first 5), replacing the all-9-differences-must-match
   gate anchored on a single symbol. Frame sync is held on an RS failure
   when the preamble vote confirms the frame timing.
2. **Coherent CSK symbol detection** (`src/sdr_ch.c`): the correlation-peak
   metric switches from squared magnitude to the real-part projection onto a
   carrier phase reference estimated from the last 8 P-correlator outputs
   (the L6 PLL is non-Costas, so the reference is unambiguous). A phase
   coherence gate (|sum P| / sum |P| >= 0.6) falls back to the power metric
   when the reference is unreliable.
3. **Errors-and-erasures RS decoding with candidate substitution**
   (`src/sdr_fec.c`, `src/sdr_nav.c`): `sdr_decode_rs_eras()` implements the
   standard Berlekamp-Massey algorithm with erasures. On a hard RS failure,
   `decode_L6_soft()` retries up to 10 patterns that erase and/or replace
   the least reliable symbols by their 2nd correlation candidates, both
   recorded per symbol by `CSK()`. The known PRN field is preset before
   decoding. A generalized-distance gate over the reliabilities of the
   corrected positions rejects likely miscorrections.
4. `THRES_CN0_L6` lowered from 32.5 to 30.0 dB-Hz, since the decode limit
   that justified the old value moved down.

Measured on live FE 8CH data with four L6 signals near the old limit
(mean C/N0 35.7 dB-Hz), the frame success rate improves from 52-64 % to
95-99 %. On the measured decode-rate curves (live data pooled with a
calibrated noise-injection sweep, see Verification), the C/N0 for a 50 %
frame decode rate moves from 35.6 to 34.0 dB-Hz (-1.6 dB) and for 90 %
from 37.2 to 34.7 dB-Hz (-2.5 dB). These are measured implementation limits,
not a fundamental single-satellite limit. The RS errors-and-erasures guarantee
is 2t + e <= 32, where t counts errors outside the erased positions; better
soft information and candidate selection can recover additional frames.

## Previous Implementation and Problems

Per 4 ms symbol, `CSK()` picked the maximum squared magnitude among the
candidate shifts and kept only the hard symbol value. `decode_L6_frame()`
required all 9 preamble symbol differences to match, derived the common
code-shift offset from `syms[0]` alone, and dropped frame sync on any RS
failure. RS decoding was errors-only (t <= 16).

At the observed 36 dB-Hz limit the symbol SNR over 4 ms is about 12 dB,
where the union bound for noncoherent 256-ary orthogonal detection gives a
symbol error rate of 3-4 %. The RS code still has margin there (expected
8 errors per frame against 16 correctable), but the probability that all
9 preamble differences survive is only about 0.96^10 = 0.7, so the sync
gate discarded about 30 % of recoverable frames, and each discard forced a
re-sync that needed another clean preamble. The implementation was at its
theoretical limit; the gains had to come from the three algorithm changes
above.

## Verification

### RS errors-and-erasures decoder

Unit-tested against a live L6 codeword with random corruption patterns:
13,800 trials covering t <= 20 errors, e <= 32 erasures and mixed cases on
both sides of the 2t + e = 32 bound. All in-bound cases decoded exactly;
no in-bound miscorrection (guaranteed by the distance properties). Out-of-
bound received words are accepted as a wrong codeword in about 3.6 % of
attempts, which motivates the reliability gate on the soft retries.

### Live data (pocket_20260716_0406.bin, CH8, 302 s)

Frames decoded per PRN (about 300 frames possible each). PRN 199/200
(L6D) and 209/210 (L6E) averaged 35.7 dB-Hz with fading dips to 33.6:

| PRN (sig)  | before | +sync vote | +coherent | +soft RS |
|------------|-------:|-----------:|----------:|---------:|
| 199 (L6D)  |    143 |        165 |       258 |      290 |
| 200 (L6D)  |    163 |        258 |       283 |      284 |
| 209 (L6E)  |    151 |        168 |       279 |      286 |
| 210 (L6E)  |    188 |        253 |       280 |      282 |

The four strong signals (195/196/205/206, 44-46 dB-Hz) stayed at 293-299
frames in all variants.

All QZSS satellites of the same CLAS facility broadcast identical L6D
frames, which gives an independent truth reference: every one of the 289
frames decoded from PRN 199 (including the 32 recovered only by the soft
RS retries) is bit-identical to the corresponding PRN 195 frame. No
miscorrection passed the gate. (Measured grouping on this data set:
L6D 195 = 199 always; 196 is another facility; 200 carries another vendor
ID; L6E 205/209 and 206/210 pair up but match only on about half of the
seconds, so MADOCA-PPP content is only partly common across satellites.)

### Noise-injection sweep

CH8 was extracted to INT8 complex samples and calibrated white noise was
added after a 30 s clean lead-in (L6 cannot be acquired much below about
35 dB-Hz because the CSK shift randomizes the code phase every symbol, so
acquisition must happen before the degradation, as it does for a setting
satellite). Aggregate over the four weak PRNs, frames decoded relative to
tracked time at t > 40 s:

| added noise | reported C/N0 | before | after |
|------------:|--------------:|-------:|------:|
| (none)      | 35.7 dB-Hz    |   55 % |  99 % |
| -1 dB       | 34.5 dB-Hz    |    8 % |  73 % |
| -2 dB       | 33.6 dB-Hz    |    2 % |  20-28 % |
| -3 dB       | 32.7 dB-Hz    |    0 % | about 0 % |

Binning every tracked 1 s frame slot by the C/N0 reported for that second
(0.5 dB bins, all runs above pooled: about 7,900 frame slots per
implementation) gives the frame decode rate curves below. A second not
delivering a frame while the channel is tracking counts as a failure
(data-availability basis), so re-sync time is included; seconds without
tracking are not in the denominator. Hollow markers are bins with zero
frame errors (decode rate > 1 - 1/n); above 38.5 dB-Hz both
implementations decode 98-100 % with no significant difference.

![decode rate comparison](image/update_l6_decode_rate.png)

Interpolating the rising edges: the C/N0 for a 50 % decode rate moves
from 35.6 to 34.0 dB-Hz (-1.6 dB), and for 90 % from 37.2 to 34.7 dB-Hz
(-2.5 dB). The new chain also has a much steeper transition (47 % to 99 %
within 1.5 dB), so near-threshold operation is either good or gone instead
of degrading over several dB.

## Remaining Work

- Port the frame-sync and soft-decode changes to `python/sdr_nav.py`
  (the Python receiver still uses the old all-match preamble gate and
  errors-only RS).
- Evaluate single-satellite likelihood-based decoding on independent captures
  and noise seeds before assigning a general sensitivity gain. Satellite
  combining is outside the scope of the implementation below.

## Additional single-satellite soft decoding (2026-11-14)

### Implementation

The baseline for this comparison is the implementation described above, including
coherent CSK detection and the original ten soft-RS retries, not the older
power-only detector. No satellite combining is used.

- `src/sdr_ch.c` retains all 256 symbol log probabilities in a 256-slot ring,
  allocated only for L6 channels (256 KiB/channel). Coherent metrics use the
  quadrature residual to estimate noise variance and the reported C/N0 to
  estimate signal amplitude. Noncoherent fallback uses a log-I0 likelihood.
  Unreliability is now 1 - P(best symbol), replacing the peak ratio.
- `src/sdr_nav.c` tries GMD erasure counts 0, 2, ..., 32, then all 31 nonempty
  first/second-candidate combinations at the five least reliable positions,
  each with 0, 8 or 16 additional erasures (110 trials maximum).
- All successful soft candidates are scored against the original observation,
  including substituted and erased positions. The lowest negative log
  likelihood wins if its cost over the 245 unknown symbols is below 110.
  This is an empirical acceptance threshold, not a guaranteed error-detection
  bound. Both hard and soft results must preserve the nine shortened zero
  symbols and the known PRN. Corrected-bit counts on soft recovery refer to
  the original hard decisions.

The public function signatures are unchanged; consumers of `sdr_nav_t` must
be rebuilt because its layout now includes the L6 likelihood storage.

### Capture and comparison method

Selected `C:/data_raw/20260716/pocket_20260716_0406.bin` (19,339,904,000 bytes).
Its tag identifies FE 8CH RAW32, 16 Msps, with CH8 at 1273 MHz. Both executables
were built from the working sources using MSYS2 UCRT64 makefiles, PocketFFT,
AVX2 and `USE_SOAPY=0`; the baseline executable and source snapshots were
saved before this additional implementation.

Both versions replayed the original 302 s capture with L6D PRNs
195/196/199/200 and L6E PRNs 205/206/209/210. A second, identical input for
both versions was generated by extracting CH8 as INT8X2 for 300 s. After
30 clean seconds, independent I/Q Gaussian noise increased every 54 s through
nominal degradations of 0.5, 1.0, 1.5, 2.0 and 2.5 dB. NumPy's generator seed
was 20261114. Added variance per component was
`5 * (10^(degradation/10) - 1)`, based on the original 2-bit component variance
of 5. Samples were rounded and clipped to +/-7; 0.1030% of all components
clipped. Nominal injected degradation is approximate because of requantization;
the plot uses receiver-reported C/N0.

For the curve, use PRNs 199/200/209/210 at t > 40 s, one counter increment per
tracked second. Only seconds tracked in both versions are paired. Exclude
pairs whose C/N0 estimates differ by more than 0.5 dB, to avoid assigning a
valid frame to a false-lock C/N0 from the other run. Use the baseline C/N0
for both outcomes and 0.5 dB bins. Error bars are pointwise 95% Wilson intervals;
bins with fewer than 20 pairs are omitted from the plot but retained in CSV.
These intervals do not account for temporal dependence or reuse of the same
capture and are not confidence intervals for the sensitivity improvement.

### Eight-channel replay results

![additional single-satellite decoding](image/update_l6_decode_soft_rate.png)

There are 1,457 paired weak-channel seconds (911 original + 546 noise-added).
The new implementation recovers 18 additional frames but loses 9 previously
decoded frames, a net gain of 9. Linear interpolation between bin centers gives:

| Frame decode rate | Baseline | New | Apparent improvement |
|-------------------|---------:|----:|---------------------:|
| 50% | 34.02 dB-Hz | 33.96 dB-Hz | 0.06 dB |
| 90% | 34.62 dB-Hz | 34.54 dB-Hz | 0.08 dB |

For example, in the 34.0-34.5 dB-Hz bin, decoding increases from 56/76
(73.7%) to 61/76 (80.3%). The confidence intervals overlap substantially.
This experiment does **not** establish the previously estimated additional
0.3-0.7 dB gain; the observed shift is about 0.1 dB and is below the bin width.

Acquisition outcomes differ between runs, especially PRN 199. Original-capture
weak-channel decoded-second counts are 240/249/256/259 before and
165/262/260/261 after, respectively, at t > 40 s. Noise-added counts are
36/74/63/73 before and 0/77/41/73 after. Thus the paired curve is conditional
on comparable tracking and does not demonstrate improved end-to-end data
availability. Raw coverage and counts are preserved in the summary JSON.

Of the new output frames, 2,163 original-capture and 1,383 noise-added frames
have same-PRN, same-epoch baseline-original references. All 246 RS codeword
bytes match, including parity. The four received preamble bytes are excluded
because they are outside RS protection and are not repaired by this decoder.
No mismatch was observed in these 3,546 comparisons; unmatched frames are
not counted as verified, and this finite sample does not establish a low
undetected-error probability.

### Reproduction and checks

As an acquisition cross-check, both versions also replayed the same 300 s
noise-added file with PRN 199 alone and PRN 209 alone (four additional runs).
There were 146 comparable tracked seconds for PRN 199 and only 5 for PRN 209;
the latter suffered different acquisition/false-lock histories even in isolation.
PRN 199 recovered 3 frames and lost 2; PRN 209 had no change in its comparable
seconds. Transition-bin counts are too small to estimate a separate 50%/90%
threshold. These runs do not substantiate a larger sensitivity gain.

![isolated-channel cross-check](image/update_l6_decode_soft_single_rate.png)

The isolated runs add 39 same-PRN RS-codeword comparisons and 55 payload
comparisons for PRN 199 against the strong PRN 195 reference when the weak
baseline reference is unavailable. The latter compares bytes 5 through 217,
excluding the differing PRN and parity. All match. This reference is used for
validation only, never for detection or decoding. Isolated bin counts and
coverage are in the corresponding `update_l6_decode_soft_single_rate` CSV
and summary JSON.

`test/python/l6_decode_sweep.py` generates the noisy CH8 file, runs both
executables, parses receiver logs (including adjacent records without a
newline), and writes the plot, bin-count CSV and summary JSON. The executables
are `test/results/l6_soft/before.exe` and `after.exe`; logs, the baseline source
snapshots, noise parameters and executable SHA-256 hashes remain in that
directory. Plot data are in `doc/image/update_l6_decode_soft_rate.csv` and
`doc/image/update_l6_decode_soft_rate_summary.json`.

Run from the repository root with a Python environment containing NumPy and
Matplotlib:

```
python test/python/l6_decode_sweep.py
python test/python/l6_decode_sweep.py --isolated
python test/python/l6_decode_sweep.py --plot-only
python test/python/l6_decode_sweep.py --plot-only --isolated
```

The first command generates approximately 9.6 GB of temporary input; the
isolated command reuses it. Executables must first be placed at the paths
above. The checks passed: GCC `-std=c99 -fsyntax-only` for the modified C
sources, `test_sdr_ch`, `test_sdr_nav`, and `test_sdr_fec`, plus Python bytecode
compilation. The new public-API navigation test covers 20-symbol soft recovery,
likelihood-based rejection and wrapped likelihood-ring indexing.

## L6 acquisition without fixed-bin noncoherent accumulation (2026-11-14)

### Change and evaluation method

`search_sig()` now sets the acquisition dwell to one code period for L6D/E,
regardless of `t_acq` or `t_acq_ext`. Both normal and assisted L6 searches
therefore decide after one 4 ms correlation; other signals retain their
configured noncoherent dwell. Acquisition thresholds, Doppler bins, tracking
and navigation decoding are unchanged. The immediately preceding implementation
is the baseline here, including the likelihood-based decoder described above.
The default normal baseline dwell is five correlations (20 ms).

Use the same FE 8CH capture and CH8 extraction as above, with the correct
5.75 MHz intermediate frequency (1278.75 MHz L6 carrier minus 1273 MHz LO).
Take 3 s segments starting at capture seconds 40, 60, ..., 280. Generate
0/1/2/3 dB nominal degradation, with Gaussian I/Q noise present from the very
first sample and seed 20261115, then round and clip to the receiver's signed
four-bit sample range. This is an approximate noise calibration because of
requantization. Each input is identical between builds.

For PRNs 199/200/209/210, retain trials with a valid clean-tracking C/N0
reference around the segment start. This produces 200 signal trials, 50 at
each degradation. The C/N0 axis is the clean tracked estimate minus nominal
added degradation, not the acquisition detector's peak-derived estimate.
Each trial creates a fresh receiver channel and makes **one unaided acquisition
attempt**, searching the full default +/-5 kHz Doppler range. If declared
acquired, it tracks the remaining segment. There are no acquisition retries,
external Doppler aids, or clean lead-ins.

Report declared acquisition separately from acquisition followed by a verified
first L6 frame within 3 s. The first frame is compared against the same-PRN,
same-epoch clean reference, excluding its unprotected preamble. A strong
PRN 195 payload reference is available for PRN 199 when necessary; reference
data are never supplied to the receiver. A real acquisition that cannot
deliver a verified frame within 3 s fails the latter, stricter criterion.
This is a controlled one-attempt comparison, not a continuous-search TTFF test.

An additional 100 independent noise-only inputs (24 ms each) test false
declarations at the unchanged 34 dB-Hz normal acquisition threshold. These
contain quantized complex Gaussian noise with component variance 5 before
quantization. They use the same PRN and full Doppler search in both builds.

The harness `test/src/l6_acq_eval.c` uses public channel APIs and links against
each static library. `test/python/l6_acq_eval.py` creates inputs, runs both
builds, validates outputs, and writes plots and trial counts. Build recipes
are in `test/l6_acq/makefile`; executables, baseline archive/source snapshot,
raw results, inputs and SHA-256 manifest are in `test/results/l6_acq`.

```
make -C test/l6_acq SDRLIB=../results/l6_acq/before.a TARGET=../results/l6_acq/before.exe
make -C test/l6_acq
python test/python/l6_acq_eval.py
python test/python/l6_acq_eval.py --reuse-input
python test/python/l6_acq_eval.py --plot-only
```

Save the baseline library as `before.a` before rebuilding with the L6 change.
Input generation requires about 2.5 GB. The clean reference log defaults to
`test/results/l6_soft/before_live.log` and can be overridden with `--reference`.

### Results

![L6 acquisition comparison](image/update_l6_acq_rate.png)

The left panel counts detector declarations, including false locks. The right
panel requires a correct navigation frame within 3 s. Points are 0.5 dB bins
with at least five trials and pointwise 95% Wilson intervals; trials reuse one
capture and are not independent environmental samples. All bins, including
smaller ones, are preserved in `image/update_l6_acq_rate.csv`. Full summary
counts are in `image/update_l6_acq_rate.json`.

| Metric | Baseline: 20 ms | Single block: 4 ms |
|--------|---------------:|------------------:|
| Signal-trial declarations | 59/200 (29.5%) | 200/200 (100%) |
| Verified first frame within 3 s | 31/200 (15.5%) | 6/200 (3.0%) |
| Noise-only false declarations | 0/100 | 100/100 |
| Median first-frame time, successful trials only | 2.332 s | 2.328 s |

| Nominal added degradation | Trials | Verified frames, 20 ms | Verified frames, 4 ms |
|---------------------------|-------:|----------------------:|---------------------:|
| 0 dB | 50 | 25 (50%) | 6 (12%) |
| 1 dB | 50 | 5 (10%) | 0 |
| 2 dB | 50 | 1 (2%) | 0 |
| 3 dB | 50 | 0 | 0 |

All 37 emitted first frames had reference matches; there were no unverified
frames or mismatches. The shorter nominal acquisition dwell does not improve
the successful first-frame time in this test, and it reduces verified yield.

The acquisition statistic itself explains why declaration rate is misleading:
the 4 ms detector reports a median apparent C/N0 of 35.715 dB-Hz on noise
alone. `sdr_corr_max()` estimates C/N0 from the maximum-to-mean power ratio
over a large Doppler/code-phase search. Removing accumulation changes the
noise distribution and its extreme-value bias. At 4 ms, the existing
34 dB-Hz gate corresponds to a peak/mean ratio of only about 11.05, and all
100 noise-only searches exceed it. Zero false declarations in 100 baseline
tests also does not establish a very small false-alarm probability.

Fixed-bin accumulation on L6 was unintended: single-block acquisition is a
bug fix and remains enabled. However, **the unchanged detector threshold is
unsuitable after this fix**. This experiment does not show improved acquisition
sensitivity at that threshold. The results
also do not establish that fixed-bin integration benefits random CSK: the
capture contains real, structured/repeated symbols, and the detector thresholds
have different false-alarm rates. A fair sensitivity comparison next requires
noise-calibrated thresholds at equal false-alarm probability, followed by
CSK-aware accumulation and acquisition confirmation if needed. No threshold
tuning or CSK-aware accumulation is included in this change.

Checks passed: MSYS2 UCRT64 makefile builds, GCC C99 syntax checks, the full
`test_sdr_ch` target and Python bytecode compilation. The new channel test
checks L6D/E normal and assisted searches with 20/100 ms configured dwells:
both finish after one 4 ms update. L1 C/A still retains accumulated power
after one update under the same settings.

## Threshold sweep after the single-block L6 acquisition fix

### Method

The unintended L6 fixed-bin noncoherent accumulation remains removed. This
experiment varies only the standalone evaluator's acquisition threshold;
production defaults are not set from this one capture. The five-correlation
implementation is retained as a historical comparison, not reinstated.

Reuse the same 200 signal trials and clean references from the preceding
experiment. Search a fixed 20 ms of input: the corrected receiver can examine
five successive 4 ms correlations and accepts the first candidate exceeding
the threshold. The historical receiver makes one 20 ms fixed-bin decision.
Both require the same 24 ms of samples including correlation look-ahead.
After an accepted candidate, track to the end of the 3 s segment. There is
no second acquisition after a false lock or tracking loss. This is an offline
comparison at equal RF observation budgets, excluding processing latency and
the receiver scheduler's idle/backoff behavior.

Sweep thresholds 26-40 in 0.25 dB steps. Acquisition candidates are computed
once and their decision values cached; each distinct candidate selected by
any threshold is replayed through the public channel API and tracked. This
is equivalent to rejecting earlier candidates and accepting the first one
above the threshold, because rejected candidates provide no tracking history.
The candidate's first output frame is checked against the same relative-epoch
clean reference as before. The fixed-threshold 34 results can also be checked
against the preceding independent evaluator.

Add 2,000 independent noise-only 24 ms inputs, generated with NumPy seed
20261116 and the same packed/quantized complex Gaussian model as before.
The first 1,000 are used only to select the smallest threshold with at most
10 false declarations (a nominal 1% target per 20 ms search). The other 1,000
are held out to measure false declarations at that selected threshold.
Each implementation is calibrated independently. The 0.25 dB grid and finite
calibration set mean their held-out false-alarm rates need not be identical.
This noise model excludes real interference and does not define a universal
receiver threshold.

Report three signal outcomes separately: detector declaration, acquisition
consistent with the clean reference, and verified first frame within 3 s.
Reference consistency requires Doppler within 125 Hz and cyclic code phase
within 260 chips of a nearby validated clean tracking reference (255 chips
for unknown CSK shifts plus timing-reference tolerance). This is a coarse
acquisition check, not an exact symbol decision or proof of successful pull-in.
The first-frame check is stricter and also depends on tracking and decoding.
Reference data are used only for scoring and never aid the acquisition.

`test/src/l6_acq_threshold.c` and `test/python/l6_acq_threshold.py` reproduce
the sweep; raw threshold results, manifests and executables are stored in
`test/results/l6_acq_threshold`. Four shards per implementation run as eight
separate processes. Build using the existing UCRT64 makefile:

```
make -C test/l6_acq SOURCE=../src/l6_acq_threshold.c SDRLIB=../results/l6_acq/before.a TARGET=../results/l6_acq_threshold/before.exe
make -C test/l6_acq SOURCE=../src/l6_acq_threshold.c TARGET=../results/l6_acq_threshold/after.exe
python test/python/l6_acq_threshold.py
python test/python/l6_acq_threshold.py --reuse-input
python test/python/l6_acq_threshold.py --plot-only
```

The signal inputs and reference log are reused from the preceding test;
the additional noise inputs occupy about 0.77 GB.

### Symbol-pattern audit and changing-symbol trials

The original segment starts were biased toward constant CSK data. Of 50
source cases, 49 had a decoded reference covering the start, and all 49
contained five zero symbols there. A seven-symbol guard around the inferred
position was also constant in every case. Thus those results characterize
repeated-symbol input and cannot test the random/changing-shift premise.
The machine-readable audit is `image/update_l6_acq_threshold_audit.json`.

Add a separate changing-symbol subset from the same raw capture. Using seed
20261117, select actual data/parity positions whose five symbols include at
least four distinct values and whose seven-symbol guard includes at least
five. Exclude the known preamble and PRN field. There are 49 usable source
intervals: 37 start in the data portion and 12 in RS parity. Four noise
levels produce 196 trials. These are selected changing-symbol intervals,
not a claim that all L6 data are uniformly random. Their sample positions
and expected symbol values are saved in the trial manifest and are used only
to select and score input; the receiver has no access to the reference.
Fractional capture start times are accounted for in cyclic code-phase scoring.

Reuse the same independent noise calibration/evaluation results; thresholds
are not selected using signal-trial outcomes. Generate and run this subset:

```
python test/python/l6_acq_threshold.py --work test/results/l6_acq_changing --noise-results test/results/l6_acq_threshold --output-stem update_l6_acq_changing_threshold
python test/python/l6_acq_threshold.py --work test/results/l6_acq_changing --noise-results test/results/l6_acq_threshold --output-stem update_l6_acq_changing_threshold --plot-only
```

Copy the two threshold-evaluator executables into the changing-subset working
directory first. Its additional signal inputs occupy about 9.4 GB. The audit
is `image/update_l6_acq_changing_threshold_audit.json`.

### Threshold results on changing symbols

![threshold sweep on changing symbols](image/update_l6_acq_changing_threshold.png)

| 4 ms threshold | Reference-consistent acquisition / 196 | Verified first frame / 196 | Held-out noise false declarations / 1,000 |
|---------------|--------------------------------------:|---------------------------:|-----------------------------------------:|
| 34.00 | 31 (15.8%) | 7 (3.6%) | 1,000 (100%) |
| 36.00 | 48 (24.5%) | 12 (6.1%) | 686 (68.6%) |
| 36.50 | 42 (21.4%) | 11 (5.6%) | 165 (16.5%) |
| 36.75 | 39 (19.9%) | 13 (6.6%) | 70 (7.0%) |
| 37.00 | 31 (15.8%) | 11 (5.6%) | 24 (2.4%) |
| 37.25 | 24 (12.2%) | 7 (3.6%) | 7 (0.7%) |
| 37.50 | 18 (9.2%) | 6 (3.1%) | 0 |
| 38.00 | 9 (4.6%) | 1 (0.5%) | 0 |

The thresholds above are values of the peak-derived acquisition statistic,
expressed by the existing C/N0 formula; they are not physical signal C/N0.
Raising the threshold prevents an early noise peak from occupying the channel
and allows a subsequent 4 ms candidate within the 20 ms budget to be considered.
This improves correct-candidate counts at intermediate thresholds, but these
settings also admit many noise-only detections. At stricter thresholds, the
number of accepted true signals falls as well.

The calibration-only 1% rule selects 37.25 for the fixed 4 ms receiver and
31.25 for the historical five-block receiver:

| Calibrated comparison, changing symbols | Historical 20 ms | Fixed 4 ms |
|----------------------------------------|-----------------:|-----------:|
| Selected threshold | 31.25 | 37.25 |
| Calibration false declarations / 1,000 | 8 | 2 |
| Held-out false declarations / 1,000 | 6 | 7 |
| Declared acquisitions / 196 | 9 | 25 |
| Reference-consistent acquisitions / 196 | 9 (4.6%) | 24 (12.2%) |
| Verified first frames / 196 | 1 (0.5%) | 7 (3.6%) |

At approximately matched measured false-alarm rates, removing unintended
accumulation increases reference-consistent acquisition by about 2.7x on this
changing-symbol subset. At threshold 37.25, 24 of 25 declarations are consistent
with the reference; this 96% conditional purity must not be confused with the
12.2% acquisition probability per input trial. A 1% calibration target is a
benchmark operating point, not a recommended continuous-search false-alarm
requirement. Zero false declarations at higher thresholds in 1,000 evaluation
trials does not establish zero false-alarm probability.

![calibrated capture rate versus C/N0](image/update_l6_acq_changing_threshold_cn0.png)

![4 ms thresholds versus C/N0](image/update_l6_acq_changing_threshold_sweep_cn0.png)

The first figure uses the independently calibrated thresholds and pointwise
95% Wilson intervals. The second shows several 4 ms thresholds on the same
signal trials; its legend gives the corresponding held-out noise counts.
Bins with fewer than five trials are omitted from figures but retained in CSV.
Temporal dependence, reuse of source cases across noise levels, and selection
of changing symbols limit generalization of these intervals. The nominal
signal-C/N0 axis retains the approximate clean-estimate-minus-noise calibration.

This experiment supports the single-block bug fix with a recalibrated
threshold under changing CSK. It does not yet demonstrate reliable cold-start
acquisition around 34 dB-Hz: at 37.25 threshold, only 3 of 67 trials in the
33.5-35.0 dB-Hz signal bins acquire consistently. No 50%/90% sensitivity
improvement is claimed from this sample.

For completeness, at the same calibrated settings the original repeated-zero
subset yields 136/200 reference-consistent captures and 37/200 verified frames
with historical integration, versus 28/200 and 6/200 with 4 ms. That opposite
result is expected to depend strongly on the repeated symbols and must not
be generalized to changing CSK. Its separate plots and CSVs use the
`update_l6_acq_threshold` stem.

Counts at every threshold, C/N0 bins, and symbol audits are saved under the
`image/update_l6_acq_changing_threshold` stem. All emitted first frames at the
calibrated operating points match the reference; none are unmatched. The
cached evaluator also reproduces the earlier independent 34-threshold
evaluator on all 200 original signal trials for each implementation: acquisition
time, navigation time and frame bytes agree exactly (400 comparisons).
Checks passed: UCRT64 makefile builds, GCC C99 syntax/warning checks for the
new C harness, Python bytecode compilation, and complete/unique trial-by-threshold
coverage checks for all eight shards in both data subsets.

## CSK-aware noncoherent acquisition (20 ms)

### Implementation and controls

`src/sdr_ch.c` now implements a separate CSK-aware acquisition path:

```
S(f, tau) = sum_k max_{s=0,...,255} |C_k(f, tau - s*Tchip)|^2
```

The unknown CSK shift is selected independently in each 4 ms interval, while
the common code-phase hypothesis and Doppler bin remain fixed across intervals.
This is a maximum-over-shifts statistic, not ordinary fixed-bin power summation
and not a phase-coherent combination of different symbols. The evaluation
uses five intervals (20 ms).

Each correlation-power profile is interpolated onto four phase samples per
chip. A cyclic 256-chip sliding maximum is computed separately for each
fractional-chip phase using a monotonic queue, then added to the accumulated
profile. Consequently a candidate uses integer CSK shifts and a common
fractional-chip phase across observations. The maximum-filter work is linear
in profile length rather than multiplying every phase by 256.

After selecting the integrated maximum, Doppler is refined using that profile.
The latest raw correlation peak inside its CSK interval supplies the tracking
code phase. The tracking channel's initial C/N0 is estimated from that raw peak,
not the numerically lower maximum-filter statistic. `sdr_acq_t.stat` retains
the acquisition statistic separately. Changing acquisition mode discards any
partial accumulation, preventing accidental carry-over into single-block mode.

The public option setter accepts `t_acq_csk` (seconds) and `thres_csk` (decision
statistic). `t_acq_csk=0` keeps the previous 4 ms single-block behavior; a value
greater than 0.004 enables the new path on L6D/E only. Both normal and assisted
L6 searches use its dedicated dwell and threshold. Other signals retain their
existing acquisition behavior. The new mode is opt-in by default. Public
function signatures are unchanged; native consumers must be rebuilt for the
extended acquisition struct.

### Paired evaluation

Reuse all 196 changing-symbol trials, 1,000 calibration noise inputs, and
1,000 held-out noise inputs without changing samples, PRNs, Doppler search,
reference checks, or observation budget. Compare the new five-interval
statistic against the corrected single-block receiver's first accepted
candidate in the same 20 ms. The latter reuses the preceding saved results.
The calibration rule remains a maximum of ten false declarations per 1,000
noise searches, selecting the smallest eligible threshold. The new statistic
is swept from 14 to 40 in 0.25 steps; its numerical threshold is not comparable
to the single-block threshold and is not physical signal C/N0.

The evaluator's first-frame horizon remains 3 s. Reference-consistent capture,
verified frame delivery, and noise false declarations remain separate outcomes.
No decoded data or external timing/Doppler reference is supplied to acquisition.

Build and reproduce from MSYS2 UCRT64 with the new static library:

```
make -C lib/build -f libsdr.mk USE_SOAPY=0
cp lib/build/libsdr.a lib/win32/libsdr.a
make -C test/l6_acq SOURCE=../src/l6_acq_threshold.c TARGET=../results/l6_csk_acq/after.exe
python test/python/l6_csk_acq_eval.py
python test/python/l6_csk_acq_eval.py --plot-only
```

The Python runner uses eight processes, enables `t_acq_csk=0.020` in the
standalone evaluator, and reuses the previous manifests. Raw results,
executable hashes, and the preserved single-block static library are in
`test/results/l6_csk_acq`.

### Results

![CSK-aware acquisition threshold sweep](image/update_l6_csk_acq.png)

| Metric | 4 ms standalone | CSK-aware 20 ms, calibration-selected | CSK-aware 20 ms, +0.25 margin |
|--------|----------------:|-------------------------------------:|---------------------------:|
| Decision threshold | 37.25 | 22.50 | 22.75 |
| Calibration noise false / 1,000 | 2 | 2 | 0 |
| Held-out noise false / 1,000 | 7 (0.7%) | 14 (1.4%) | 4 (0.4%) |
| Declared acquisitions / 196 | 25 | 66 | 63 |
| Reference-consistent acquisition / 196 | 24 (12.2%) | 63 (32.1%) | 61 (31.1%) |
| Verified first frame within 3 s / 196 | 7 (3.6%) | 11 (5.6%) | 11 (5.6%) |

The calibration-only rule selects 22.50, but the independent evaluation false
rate is 1.4%, exceeding the nominal 1% calibration target. This illustrates
the uncertainty of tail calibration with only 1,000 inputs. Also report one
additional 0.25 step of margin, 22.75: it retains 61 consistent acquisitions
and reduces observed evaluation false declarations to 4/1,000. This is an
additional conservative operating point, not an independently selected and
validated production threshold. All threshold curves are preserved so the
choice and its tradeoff are reviewable; neither these finite counts nor their
differences establish universal false-alarm guarantees.

At the conservative point, capture increases about 2.5x relative to the
standalone implementation (24 to 61), with a lower *observed* noise false
rate (0.7% to 0.4%). First-frame delivery increases by four trials (7 to 11),
a smaller gain. The selected signal subset, short tracking horizon, and small
frame count limit conclusions about continuous receiver data availability.
All emitted frames at the reported operating points match their clean
references, with no unmatched outputs.

![C/N0 versus CSK-aware capture and first-frame delivery](image/update_l6_csk_acq_cn0.png)

This figure compares the 4 ms receiver with the additional-margin CSK point
(22.75), not the automatic 22.50 calibration choice. Pointwise 95% Wilson
intervals and all previous restrictions on reuse/selection of source data
still apply. Examples of reference-consistent capture by nominal signal C/N0:

| Signal C/N0 bin | Trials | 4 ms standalone | CSK-aware 20 ms, threshold 22.75 |
|----------------|-------:|----------------:|--------------------------------:|
| 34.0-34.5 dB-Hz | 28 | 1 (3.6%) | 5 (17.9%) |
| 34.5-35.0 dB-Hz | 20 | 1 (5.0%) | 10 (50.0%) |
| 35.5-36.0 dB-Hz | 17 | 6 (35.3%) | 12 (70.6%) |
| 36.0-36.5 dB-Hz | 15 | 7 (46.7%) | 13 (86.7%) |

The gain is visible near the previous acquisition limit. It does not amount
to reliable acquisition and navigation delivery at 34 dB-Hz: the first-frame
check still succeeds in none of the 34.0-35.0 dB-Hz trials within 3 s.
No precise 50%/90% sensitivity shift is assigned from these sparse bins.

![CSK-aware threshold choices versus C/N0](image/update_l6_csk_acq_sweep_cn0.png)

CSV/JSON counts, selected and additional-margin operating points, and the
symbol audit are saved under `image/update_l6_csk_acq`. The adopted receiver
uses the 20 ms / 22.75 operating point automatically; the former opt-in file
was removed. The measurements use the full Doppler search and this capture's
noise model; assisted searches and different front ends have not been
separately calibrated here.

Checks passed: MSYS2 UCRT64 library/application builds, GCC C99 syntax/warning
checks, `test_sdr_ch`, `test_sdr_rcv`, and Python bytecode compilation. New
public-API tests cover L6D/E with changing shifts, code-phase wrap, five-block
completion, and disabling CSK-aware mode during partial accumulation. The
final mode-reset safety change was rechecked on 16 signal/noise inputs:
all 1,680 trial-by-threshold output rows match the full sweep exactly.
Full-sweep executables/hashes are preserved alongside `after_final.exe` and
`final_regression.json`. The rebuilt shared library remains in `lib/build`;
the installed `lib/win32/libsdr.so` could not be replaced while it was in use.
