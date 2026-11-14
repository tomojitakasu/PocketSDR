# L6 CSK Decode Sensitivity Update

Date: 2026-11-14

----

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
frame decode rate moves from 35.6 to 34.0 dB-Hz (-1.5 dB) and for 90 %
from 37.2 to 34.7 dB-Hz (-2.5 dB). The remaining wall is the RS(246,214) correction
capacity itself (2t + e <= 32 at a raw symbol error rate near 10 %), which
single-satellite processing cannot pass.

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
from 35.6 to 34.0 dB-Hz (-1.5 dB), and for 90 % from 37.2 to 34.7 dB-Hz
(-2.5 dB). The new chain also has a much steeper transition (47 % to 99 %
within 1.5 dB), so near-threshold operation is either good or gone instead
of degrading over several dB.

## Remaining Work

- Port the frame-sync and soft-decode changes to `python/sdr_nav.py`
  (the Python receiver still uses the old all-match preamble gate and
  errors-only RS).
- Going materially below 34 dB-Hz requires combining correlation profiles
  across satellites that broadcast the same stream (L6D within one CLAS
  facility group). The RS parity bytes differ per satellite (the PRN field
  is inside the codeword), so only the common data-part symbols can be
  combined; expected gain is about 2.5 dB for two satellites.
