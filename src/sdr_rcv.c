//
//  Pocket SDR C Library - GNSS SDR Receiver Functions
//
//  Author:
//  T.TAKASU
//
//  History:
//  2024-02-08  1.0  separated from pocket_trk.c
//  2024-03-25  1.1  modify API sdr_rcv_new(), sdr_rcv_start()
//  2024-04-04  1.2  modify API sdr_rcv_new(), sdr_rcv_start()
//  2024-04-28  1.3  support Pocket SDR FE 4CH and PVT
//  2024-05-28  1.4  modify API sdr_rcv_new(), sdr_rcv_start()
//  2024-06-21  1.5  add API sdr_rcv_open_dev(), sdr_rcv_open_file()
//                   sdr_rcv_close()
//  2024-06-28  1.6  modify API sdr_rcv_open_file()
//  2024-08-26  1.7  support tag-file output for raw IF data log
//  2024-12-30  1.8  support Pocket SDR FE 8CH
//                   modify API sdr_rcv_open_dev(), sdr_rcv_open_file()
//  2025-01-17  1.9  delete RINEX output by -OUTRNX option
//  2025-11-16  1.10 support alternative RF frontends
//  2026-07-19  1.11 add low-C/N0 acquisition and tracking options
//  2026-07-24  1.12 support up to 8 output streams with selectable types
//                   modify API sdr_rcv_start(), sdr_rcv_open_dev(),
//                   sdr_rcv_open_sdev(), sdr_rcv_open_file(),
//                   sdr_rcv_str_stat()
//                   add API sdr_rcv_write_str()
//  2026-08-08  1.13 report an output stream open error as stream status error
//  2026-09-03  1.14 support multiple RF CHs of SoapySDR devices as CH planar
//                   IF data
//                   modify API sdr_rcv_new(), sdr_rcv_open_sdev()
//  2026-09-28  1.15 log raw data buffer overflow of Pocket SDR FE
//                   raise receiver thread priority over receiver CH threads
//  2026-09-28  1.16 use the receiver time instead of the CPU time for fast
//                   acquisition (full search until the receiver sync mode is
//                   coarse or fine)
//  2026-10-24  1.17 add a fast signal search slot dedicated to re-acquisition
//                   and same-satellite assisted acquisition (2 concurrent
//                   signal search channels)
//                   bound the signal search scan time by pre-collected assist
//                   anchors and a per-cycle test cap
//                   fix the re-acquisition aid never applied (ch->lock cleared
//                   at signal lost before the re_acq() test)
//  2026-11-04  1.18 zero-fill the IF data lost by a device buffer overflow to
//                   keep the receiver time consistent with the device sample
//                   count (the PVT recovers after the overflow)
//  2026-11-24  1.19 add the receiver extension points (sdr_ext.c)
//                   read the device sensors on a sampler thread, not on the
//                   receiver thread which has to keep draining the device
//                   log the SoapySDR device buffer overflows in-band
//
#include "pocket_sdr.h"
#ifdef __linux__
#include <sys/prctl.h>
#endif

// constants and macros ---------------------------------------------------------
#define MAX_BUFF   8000         // max number of IF data buffer (* SDR_CYC)
#define LOG_CYC    1000         // receiver channel log cycle (* SDR_CYC)
#define TH_CYC     50           // receiver channel thread cycle (ms)
#define SCALE_CYC  1000         // scale update cycle (* SDR_CYC)
#define SENS_CYC   10000        // sensor log cycle (* SDR_CYC)
#define TO_REACQ   SDR_TO_REACQ // re-acquisition timeout (s)
#define FAST_DOP   500.0        // fast acquisition Doppler half-width (Hz)
#define MIN_LOCK   SDR_MIN_LOCK // min lock time for re-acquisition (s)
#define NUM_COL    106          // number of channel status columns
#define MAX_ACQ    4.0          // max code length for direct acquisition (ms)
#define MAX_BUFF_USE 90         // max buffer usage rate (%)
#define ACQ_CPU_CYC 250         // CPU sampling interval (ms)
#if defined(__linux__) && defined(__aarch64__)
#define ACQ_CPU_DEFAULT 85      // system CPU target for live acquisition (%)
#else
#define ACQ_CPU_DEFAULT 0
#endif
#define SRCH_SCAN_MAX 32        // max IDLE CHs tested by fast search slot (/cyc)
#define MAX_BAR    12           // C/N0 bar width
#define SAMPLES_STATS 100       // samples for stats
#define RCV_PRI    40           // real-time priority of receiver thread (Linux)
#define AGC_LEVEL  2.3          // target std-dev for auto gain control
#define LPF_AUTO_BW 0.9         // auto LPF bandwidth ratio (* fs/2) for IQ=1
#define LOG_LEVEL  3            // default log level
#define TRACE_FILE "./pocket_sdr.trace" // debug trace file
#define TRACE_LEVEL 3           // default debug trace level

#define SQR(x)     ((x) * (x))
#define MIN(x, y)  ((x) < (y) ? (x) : (y))
#define CLIP(x, min, max) ((x) < (min) ? (min) : ((x) > (max) ? (max) : (x)))

// global variables ------------------------------------------------------------
double sdr_max_acq = MAX_ACQ;
int sdr_fast_acq = 0;           // fast acquisition mode (0:off, 1:on)

// real-to-complex state -------------------------------------------------------
static inline int rtoc_of(const sdr_rcv_t *rcv, int i)
{
    return rcv->rfch[(i < rcv->nrfch) ? i : 0].IQ == 1;
}

// number of array channels ----------------------------------------------------
static inline int rcv_narch(const sdr_rcv_t *rcv)
{
    return rcv ? rcv->narch : 0;
}

// append string ---------------------------------------------------------------
static int ap_str(char *buff, int size, const char *fmt, ...)
{
    if (size <= 0) return 0;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buff, (size_t)size, fmt, ap);
    va_end(ap);
    if (n >= 0) return n >= size ? size - 1 : n;
    buff[0] = '\0';
    return 0;
}

// get IF data buffer pointer --------------------------------------------------
static int64_t get_buff_ix(sdr_rcv_t *rcv)
{
    sdr_mutex_lock(&rcv->mtx);
    int64_t ix = rcv->ix;
    sdr_mutex_unlock(&rcv->mtx);
    return ix;
}

// set IF data buffer pointer --------------------------------------------------
static void set_buff_ix(sdr_rcv_t *rcv, int64_t ix)
{
    sdr_mutex_lock(&rcv->mtx);
    rcv->ix = ix;
    sdr_mutex_unlock(&rcv->mtx);
}

// number of RF channels -------------------------------------------------------
static int num_rfch(int fmt)
{
    switch (fmt) {
        case SDR_FMT_RAW8  : return 2;
        case SDR_FMT_RAW16 : return 4;
        case SDR_FMT_RAW16I:
        case SDR_FMT_RAW32 : return 8;
    }
    return 1;
}

// bytes in a sample -----------------------------------------------------------
static int sample_byte(int fmt)
{
    switch (fmt) {
        case SDR_FMT_INT8X2:
        case SDR_FMT_RAW16 :
        case SDR_FMT_RAW16I:
        case SDR_FMT_CS8   : return 2;
        case SDR_FMT_CS16:
        case SDR_FMT_RAW32 : return 4;
    }
    return 1;
}

// number of RF CH planes in raw IF data ---------------------------------------
//   A format of a single RF CH carries the RF CHs as planes of a cycle, while
//   a multi-CH format carries them interleaved in a sample.
static int num_plane(const sdr_rcv_t *rcv)
{
    return num_rfch(rcv->fmt) == 1 ? rcv->nrfch : 1;
}

// raw IF data size of a cycle (bytes) -----------------------------------------
static int raw_size(const sdr_rcv_t *rcv)
{
    return sample_byte(rcv->fmt) * rcv->N * num_plane(rcv);
}

// C/N0 bar --------------------------------------------------------------------
static void cn0_bar(float cn0, char *buff, int max_bar)
{
    int n = CLIP((int)(max_bar / 20.0 * (cn0 - 30.0)) + 1, 1, max_bar);
    for (int i = 0; i < n; i++) {
        buff[i] = '|';
    }
    buff[n] = '\0';
}

// SDR receiver channel sync status --------------------------------------------
static void sync_stat(sdr_ch_t *ch, char *buff, int size)
{
    snprintf(buff, size, "%s%s%s%s", (ch->trk->sec_sync > 0) ? "S" : "-",
        (ch->nav->ssync > 0) ? "B" : "-", (ch->nav->fsync > 0) ? "F" : "-",
        (ch->nav->rev) ? "R" : "-");
}

// get number of tracking channels ---------------------------------------------
static int get_nch_trk(sdr_rcv_t *rcv, char *sys)
{
    static const char *syss = "GREJCIS";
    int nch = 0, mask = 0;
    for (int i = 0; i < rcv->nch; i++) {
        if (rcv->th[i]->ch->state != SDR_STATE_LOCK) continue;
        nch++;
        mask |= (1 << (int)(strchr(syss, rcv->th[i]->ch->sat[0]) - syss));
    }
    for (int i = 0, j = 0; i < 7; i++) {
        if (mask & (1 << i)) sys[j++] = syss[i];
    }
    return nch;
}

// print SDR receiver status header --------------------------------------------
static int print_head(sdr_rcv_t *rcv, char *buff, int size)
{
    char solstr[128] = "", sys[16] = "";
    int n = 0, nch_bb = 0, nch_trk = 0, ch_srch[SDR_NSRCH] = {0};
    double buff_use = 0.0;

    if (rcv) {
        nch_bb = rcv->nch;
        nch_trk = get_nch_trk(rcv, sys);
        for (int i = 0; i < SDR_NSRCH; i++) {
            ch_srch[i] = rcv->ich[i] + 1;
        }
        buff_use = rcv->stats.buff_use;
        sdr_pvt_solstr(rcv->pvt, solstr, sizeof(solstr));
    }
    n += ap_str(buff + n, size - n, " %-*s BUFF:%3.0f%% SRCH:%4d,%4d "
        "LOCK:%4d/%4d\n", NUM_COL - 41, solstr, buff_use,
        ch_srch[SDR_SRCH_FAST], ch_srch[SDR_SRCH_NORM], nch_trk, nch_bb);
    n += ap_str(buff + n, size - n, "%4s %2s %4s %5s %3s %8s %4s %-12s %11s "
        "%7s %11s %4s %5s %4s %4s %3s\n", "CH", "RF", "SAT", "SIG", "PRN",
        "LOCK(s)", "C/N0", "(dB-Hz)", "COFF(ms)", "DOP(Hz)", "ADR(cyc)", "SYNC",
        "#NAV", "#ERR", "#LOL", "FEC");
    return n;
}

// print SDR receiver channel status -------------------------------------------
static int print_ch_stat(sdr_ch_t *ch, int opt, char *buff, int size)
{
    char bar[MAX_BAR+1], stat[16];
    int n = 0;
    cn0_bar((float)ch->cn0, bar, MAX_BAR);
    sync_stat(ch, stat, sizeof(stat));
    n += ap_str(buff + n, size - n, "%4d %2d %4s %5s %3d %8.2f %4.1f %-13s"
        "%11.7f %7.1f %11.1f %s %5d %4d %4d %3d", ch->no, ch->rf_ch + 1,
        *ch->sat ? ch->sat : "???", ch->sig, ch->prn, ch->lock * ch->T, ch->cn0,
        bar, ch->coff * 1e3, ch->fd, ch->adr, stat, ch->nav->count[0],
        ch->nav->count[1], ch->lost, ch->nav->nerr);
    if (opt) {
        n += ap_str(buff + n, size - n, " %8.3f %8.3f %5.2f %1d %5d %1d %1d %4d "
            "%6.0f %1d", ch->trk->err_phas, ch->trk->err_code * CLIGHT,
            ch->pli, ch->sig_srch, ch->nav->seq, ch->nav->type, ch->nav->stat,
            ch->week, ch->tow * 1e-3, ch->tow_v);
    }
    n += ap_str(buff + n, size - n, "\n");
    return n;
}

// satellite selection ---------------------------------------------------------
static int sat_select(const char *sat, const char *sys)
{
    if (!strcmp(sys, "ALL")) return 1; 
    if (sat[0] == 'G' && !strcmp(sys, "GPS"    )) return 1;
    if (sat[0] == 'R' && !strcmp(sys, "GLONASS")) return 1;
    if (sat[0] == 'E' && !strcmp(sys, "Galileo")) return 1;
    if (sat[0] == 'J' && !strcmp(sys, "QZSS"   )) return 1;
    if (sat[0] == 'C' && !strcmp(sys, "BeiDou" )) return 1;
    if (sat[0] == 'I' && !strcmp(sys, "NavIC"  )) return 1;
    if ((sat[0] == '1' || sat[0] == 'S') && !strcmp(sys, "SBAS")) return 1;
    return 0;
}

//------------------------------------------------------------------------------
//  Get SDR receiver channel status as string.
//
//  args:
//      rcv       (I)  SDR receiver
//      sys       (I)  system (0: all)
//      chno      (I)  channel number (0: locked, -1: all including IDLE)
//      minlock   (I)  min lock time (s)
//      rfch      (I)  RF CH (0:all)
//      opt       (I)  option flag (0:short, 1:long)
//      buff      (IO) string buffer
//      size      (I)  size of string buffer
//
//  returns:
//      size of output string
//
int sdr_rcv_ch_stat(sdr_rcv_t *rcv, const char *sys, int chno, double min_lock,
    int rfch, int opt, char *buff, int size)
{
    int n = 0;
    
    n += print_head(rcv, buff + n, size - n);
    for (int i = 0; rcv && i < rcv->nch; i++) {
        sdr_ch_t *ch = rcv->th[i]->ch;
        if ((chno >= 1 && ch->no != chno) || !sat_select(ch->sat, sys)) continue;
        if (chno == -1 || (ch->state == SDR_STATE_LOCK &&
            ch->lock * ch->T >= min_lock && (!rfch || rfch == ch->rf_ch + 1))) {
            n += print_ch_stat(ch, opt, buff + n, size - n);
        }
    }
    return n;
}

// get receiver stream status --------------------------------------------------
void sdr_rcv_str_stat(sdr_rcv_t *rcv, int *stat)
{
    char msg[1024];
    for (int i = 0; i < SDR_MAX_STR; i++) {
        // -1: error, 0: close, 1: wait, 2: connect, 3: active
        // a stream type without a stream means the stream open failed
        stat[i] = !rcv ? 0 : rcv->strs[i] ? strstat(rcv->strs[i], msg) :
            rcv->str_type[i] != SDR_STR_NONE ? -1 : 0;
    }
}

//------------------------------------------------------------------------------
//  Write data to all output streams of a specified type.
//
//  args:
//      rcv       (I)  SDR receiver
//      type      (I)  output stream type (SDR_STR_???)
//      data      (I)  data to be written
//      size      (I)  data size (bytes)
//
//  returns:
//      data size written to the first stream of the type (bytes)
//
int sdr_rcv_write_str(sdr_rcv_t *rcv, int type, uint8_t *data, int size)
{
    int bytes = -1;
    
    for (int i = 0; i < SDR_MAX_STR; i++) {
        if (!rcv->strs[i] || rcv->str_type[i] != type) continue;
        int n = sdr_str_write(rcv->strs[i], data, size);
        if (bytes < 0) bytes = n;
    }
    return bytes < 0 ? 0 : bytes;
}

// get receiver status as string -----------------------------------------------
int sdr_rcv_rcv_stat(sdr_rcv_t *rcv, char *buff, int size)
{
    static const char *src_str[] = {
        "---", "IF_Data", "PocketSDR_FE", "Stream", "SOAPY_FE"
    };
    static const char *fmt_str[] = {
        "---", "INT8", "INT8X2", "RAW8", "RAW16", "RAW16I", "RAW32", "CS8",
        "CS16"
    };
    static const char *IQ_str[] = {"--", "I", "IQ"};
    int n = 0;
    
    if (rcv && rcv->state) {
        char sys[16] = "", src[64] = "";
        int nch_trk = get_nch_trk(rcv, sys);
        if (rcv->dev == SDR_DEV_SOAPY) {
            snprintf(src, sizeof(src), "%s(%s)", src_str[rcv->dev],
                ((sdr_sdev_t *)rcv->dp)->driver);
        } else {
            snprintf(src, sizeof(src), "%s", src_str[rcv->dev]);
        }
        n += ap_str(buff + n, size - n, "%.3f %s %s/%d/%d ",
            get_buff_ix(rcv) * SDR_CYC, src, fmt_str[rcv->fmt], rcv->nrfch,
            rcv_narch(rcv));
        for (int i = 0; i < 8; i++) {
            double fo = i < num_rfch(rcv->fmt) ? rcv->rfch[i].fo * 1e-6 : 0.0;
            n += ap_str(buff + n, size - n, "%.2f%s", fo, i == 3 || i == 7 ? " " : ",");
        }
        for (int i = 0; i < 8; i++) {
            int IQ = i < num_rfch(rcv->fmt) ? rcv->rfch[i].IQ : 0;
            n += ap_str(buff + n, size - n, "%s%s", IQ_str[IQ],
                i == 7 ? " " : ",");
        }
        n += ap_str(buff + n, size - n, "%.3f %d/%d %.1f %.1f ", rcv->fs * 1e-6,
            nch_trk, rcv->nch, rcv->stats.rate * 1e-6, rcv->stats.buff_use);
        n += ap_str(buff + n, size - n, "%.3f %d/%d/%d %.1f", rcv->pvt->latency,
            rcv->pvt->count[0], rcv->pvt->count[1], rcv->pvt->count[2],
            rcv->stats.sum);
    } else {
        n += ap_str(buff + n, size - n, "%.3f --- ---/-/- ", 0.0);
        for (int i = 0; i < 8; i++) {
            n += ap_str(buff + n, size - n, "%.2f%s", 0.0,
                i == 3 || i == 7 ? " " : ",");
        }
        for (int i = 0; i < 8; i++) {
            n += ap_str(buff + n, size - n, "--%s", i == 7 ? " " : ",");
        }
        n += ap_str(buff + n, size - n, "%.3f %d/%d %.1f %.1f ", 0.0, 0, 0, 0.0, 0.0);
        n += ap_str(buff + n, size - n, "%.3f %d/%d/%d %.1f", 0.0, 0, 0, 0, 0.0);
    }
    return n;
}

// get satellite status as string ----------------------------------------------
int sdr_rcv_sat_stat(sdr_rcv_t *rcv, const char *sat, char *buff, int size)
{
    int n = 0, satno = satid2no(sat);
    
    buff[0] = '\0';
    if (rcv && satno && sat[1] != '+') {
        sdr_mutex_lock(&rcv->pvt->mtx);
        
        ssat_t *ssat = rcv->pvt->ssat + satno - 1;
        sol_t *sol = rcv->pvt->sol;
        int prn, sys = satsys(satno, &prn), eph = 0, svh = 0, fcn = 0;
        
        if (sys == SYS_GLO) {
            geph_t *geph = rcv->pvt->nav->geph + prn - 1;
            eph = timediff(sol->time, geph->toe) <= 1800.0;
            svh = geph->svh;
            fcn = geph->frq;
        } else if (sys == SYS_SBS) {
            seph_t *seph = rcv->pvt->nav->seph + prn - MINPRNSBS;
            eph = timediff(sol->time, seph->t0) <= 360.0;
            svh = seph->svh;
        } else if (sys == SYS_GPS) {
            // Use PVT selection since LNAV and CNAV health bits differ.
            double rs[6], dts[2], var;
            eph = satpos(sol->time, sol->time, satno, EPHOPT_BRDC,
                rcv->pvt->nav, rs, dts, &var, &svh);
            if (!eph) svh = 0;
        } else {
            eph_t *eph1 = rcv->pvt->nav->eph + satno - 1;
            eph_t *eph2 = rcv->pvt->nav->eph + MAXSAT + satno - 1;
            eph = timediff(sol->time, eph1->toe) <= 7200.0 ||
                  timediff(sol->time, eph2->toe) <= 7200.0;
            svh = eph1->svh | eph2->svh;
            if (sys == SYS_QZS) svh &= 0xFE; // mask L6 health
        }
        // sat az el pvt obs eph svh fcn
        n += ap_str(buff + n, size - n, "%s %.1f %.1f %d %d %d %d %d\n", sat,
            ssat->azel[0] * R2D, ssat->azel[1] * R2D, sol->stat && ssat->vs,
            ssat->snr[0] > 0.0, eph, svh, fcn);
        
        sdr_mutex_unlock(&rcv->pvt->mtx);
    }
    return n;
}

// select channel for correlator status ----------------------------------------
void sdr_rcv_sel_ch(sdr_rcv_t *rcv, int ch, double width)
{
    if (!rcv || !rcv->state) return;
    for (int i = 0; i < rcv->nch; i++) {
        sdr_ch_set_corr(rcv->th[i]->ch, i + 1 == ch ? SDR_N_CORRX : 0, width);
    }
}

// get correlator status -------------------------------------------------------
int sdr_rcv_corr_stat(sdr_rcv_t *rcv, int ch, double *stat, double *pos,
    sdr_cpx_t *C, double *P, double *I)
{
    if (!rcv || !rcv->state || ch < 1 || ch > rcv->nch) return 0;
    return sdr_ch_corr_stat(rcv->th[ch-1]->ch, stat, pos, C, P, I);
}

// get correlator history ------------------------------------------------------
int sdr_rcv_corr_hist(sdr_rcv_t *rcv, int ch, double tspan, double *stat,
    sdr_cpx_t *P)
{
    if (!rcv || !rcv->state || ch < 1 || ch > rcv->nch) return 0;
    return sdr_ch_corr_hist(rcv->th[ch-1]->ch, tspan, stat, P);
}

// get RF channel status -------------------------------------------------------
int sdr_rcv_rfch_stat(sdr_rcv_t *rcv, int ch, double *stat)
{
    if (!rcv || !rcv->state || ch < 1 || ch > rcv->nrfch + rcv_narch(rcv)) return 0;
    // array CH (ch-1 >= nrfch) inherits fo from rfch[0]; bits = 4 (combine_array out)
    int idx = (ch - 1 < rcv->nrfch) ? ch - 1 : 0;
    int bits = (ch - 1 < rcv->nrfch) ? rcv->rfch[ch-1].bits : 4;
    stat[0] = rcv->dev;
    stat[1] = rcv->fmt;
    stat[2] = rcv->fs;
    stat[3] = rcv->rfch[idx].fo +
        (rtoc_of(rcv, ch-1) ? rcv->fs * 0.25 : 0.0); // rtoc: shift center by +fs/4
    stat[4] = rcv->buff[ch-1]->IQ;
    stat[5] = bits;
    stat[6] = rcv->stats.std;
    stat[7] = rtoc_of(rcv, ch-1); // real-to-complex (fs/4 mix) flag
    return 1;
}

//------------------------------------------------------------------------------
//  Read a sensor of a RF channel of the SDR device.
//
//  args:
//      rcv       (I)  SDR receiver
//      ch        (I)  RF channel number (1 ~ nrfch)
//      name      (I)  sensor name as defined by the device ("temp", "rssi",
//                     "lo_locked", "ref_locked", ...)
//      value     (O)  sensor value (a boolean sensor as 1 or 0)
//
//  returns:
//      status (1: OK, 0: no such sensor or the device has no sensors)
//
int sdr_rcv_rfch_sensor(sdr_rcv_t *rcv, int ch, const char *name, double *value)
{
    if (!rcv || ch < 1 || ch > rcv->nrfch || !name || !value) return 0;
    if (rcv->dev == SDR_DEV_SOAPY && rcv->dp) {
        return sdr_sdev_sensor((sdr_sdev_t *)rcv->dp, ch - 1, name, value);
    }
    return 0; // Pocket SDR FE, file and stream inputs have no sensors
}

// get RF channel PSD ----------------------------------------------------------
int sdr_rcv_rfch_psd(sdr_rcv_t *rcv, int ch, double tave, int N, float *psd)
{
    if (!rcv || !rcv->state || ch < 1 || ch > rcv->nrfch + rcv_narch(rcv)) return 0;
    int n = (int)(rcv->fs * tave);
    int64_t ix = get_buff_ix(rcv);
    if (N < 0 || n < N || ix * rcv->N < n) return 0;
    sdr_cpx_t *buff = sdr_cpx_malloc(n);
    for (int i = 0; i < n; i++) {
        int j = (int)((ix * rcv->N - n + i) % rcv->buff[ch-1]->N);
        sdr_cpx8_t data = rcv->buff[ch-1]->data[j];
        buff[i][0] = (float)SDR_CPX8_I(data);
        buff[i][1] = (float)SDR_CPX8_Q(data);
    }
    sdr_psd_cpx(buff, n, N, rcv->fs, rcv->buff[ch-1]->IQ, psd);
    sdr_cpx_free(buff);
    return rcv->buff[ch-1]->IQ == 1 ? N / 2 : N; // PSD size
}

// get RF channel histogram ----------------------------------------------------
int sdr_rcv_rfch_hist(sdr_rcv_t *rcv, int ch, double tave, int *val,
    double *hist1, double *hist2)
{
    if (!rcv || !rcv->state || ch < 1 || ch > rcv->nrfch + rcv_narch(rcv)) return 0;
    int n = (int)(rcv->fs * tave), cnt[2][256] = {{0}}, sum[2] = {0}, nval = 0;
    int64_t ix = get_buff_ix(rcv);
    if (ix * rcv->N < n) return 0;
    for (int i = 0; i < n; i++) {
        int j = (int)((ix * rcv->N - n + i) % rcv->buff[ch-1]->N);
        sdr_cpx8_t data = rcv->buff[ch-1]->data[j];
        cnt[0][SDR_CPX8_I(data)+128]++;
        cnt[1][SDR_CPX8_Q(data)+128]++;
    }
    for (int i = 0; i < 256; i++) {
        sum[0] += cnt[0][i];
        sum[1] += cnt[1][i];
    }
    for (int i = 0; i < 256; i++) {
        if (cnt[0][i] == 0 && cnt[1][i] == 0) continue;
        hist1[nval] = sum[0] > 0 ? (double)cnt[0][i] / sum[0] : 0.0;
        if (rcv->buff[ch-1]->IQ == 2) {
            hist2[nval] = sum[1] > 0 ? (double)cnt[1][i] / sum[1] : 0.0;
        }
        val[nval++] = i - 128;
    }
    return nval;
}

// get PVT solution ------------------------------------------------------------
int sdr_rcv_pvt_sol(sdr_rcv_t *rcv, char *buff, int size)
{
    if (!rcv || !rcv->state) return 0;
    sdr_pvt_solstr(rcv->pvt, buff, size);
    return 1;
}

//------------------------------------------------------------------------------
//  Output log $TIME (time information).
//
//  format:
//      $TIME,time,year,mon,day,hour,min,sec,tsys
//          time  receiver time (s)
//          year  year (2000-2099)
//          mon   month (1-12)
//          day   day (1-31)
//          hour  hour (0-23)
//          min   minute (0-59)
//          sec   second (0.000-59.999)
//          tsys  time system ("GPST" or "UTC")
//
static void out_log_time(double time)
{
    double t[6] = {0};
    time2epoch(utc2gpst(timeget()), t);
    sdr_log(3, "$TIME,%.3f,%.0f,%.0f,%.0f,%.0f,%.0f,%.3f,GPST", time, t[0],
       t[1], t[2], t[3], t[4], t[5]);
}

// new SDR receiver CH thread --------------------------------------------------
static sdr_ch_th_t *ch_th_new(const char *sig, int prn, double fi, double fs,
    sdr_rcv_t *rcv)
{
    sdr_ch_th_t *th = (sdr_ch_th_t *)sdr_malloc(sizeof(sdr_ch_th_t));
    
    if (!(th->ch = sdr_ch_new(sig, prn, fs, fi))) {
        sdr_free(th);
        return NULL;
    }
    th->rcv = rcv;
    return th;
}

// free SDR receiver CH --------------------------------------------------------
static void ch_th_free(sdr_ch_th_t *th)
{
    if (!th) return;
    sdr_ch_free(th->ch);
    sdr_free(th);
}

// SDR receiver CH thread ------------------------------------------------------
static void *ch_thread(void *arg)
{
    sdr_ch_th_t *th = (sdr_ch_th_t *)arg;
    sdr_ch_t *ch = th->ch;
    int n = ch->N / th->rcv->N;
    
    while (th->state) {
        int64_t ix = get_buff_ix(th->rcv);
        for ( ; th->ix + 2 * n <= ix && th->state; th->ix += n) {
            
            // update SDR receiver CH
            sdr_ch_update(ch, th->ix * SDR_CYC, th->rcv->buff[ch->rf_ch],
                th->rcv->N * (int)(th->ix % MAX_BUFF));
            
            // update navigation data
            if (ch->nav->stat) {
                sdr_pvt_udnav(th->rcv->pvt, ch);
                ch->nav->stat = 0;
            }
            // update observation data
            sdr_pvt_udobs(th->rcv->pvt, th->ix, ch);
        }
        sdr_sleep_msec(TH_CYC);
    }
    return NULL;
}

// start SDR receiver CH ---------------------------------------------------------
static int ch_th_start(sdr_ch_th_t *th)
{
    if (th->state) return 0;
    th->state = 1;
    return sdr_thread_create(&th->thread, ch_thread, th);
}

// stop SDR receiver CH --------------------------------------------------------
static void ch_th_stop(sdr_ch_th_t *th)
{
    th->state = 0;
}

// set LPF (option: -LPF=<rfch>:<MHz>[,<rfch>:<MHz> ...]) ----------------------
static void set_lpf(sdr_rcv_t *rcv, const char *opt)
{
    // auto LPF for real-sampling CH
    double bw = LPF_AUTO_BW * 0.5 * rcv->fs;
    for (int i = 0; i < rcv->nrfch; i++) {
        if (rcv->rfch[i].IQ == 1 && !rcv->rfch[i].lpf) {
            rcv->rfch[i].lpf = sdr_lpf_new(bw * 0.5, rcv->fs);
        }
    }
    const char *p;
    int ch, n = 0;
    if (!(p = strstr(opt, "-LPF="))) return;
    for (p += 5; ; p++) {
        double bw;
        if (sscanf(p, "%d:%lf%n", &ch, &bw, &n) < 2) break;
        if (ch >= 1 && ch <= rcv->nrfch && bw > 0.0) {
            rcv->rfch[ch-1].lpf = sdr_lpf_new(bw * 0.5e6, rcv->fs);
        }
        p += n;
        if (*p != ',') break;
    }
}

// assign RF CH by option (option: -RFCH <sig>:<rfchs>) ------------------------
static int assign_rfch(int nrfch, const char *sig, const char *opt, int *ch)
{
    const char *p;
    char str[64];
    if (!(p = strstr(opt, "-RFCH")) || !(p = strstr(p + 5, sig)) ||
        !sscanf(p + strlen(sig), ":%63[^ ]", str)) {
        return 0;
    }
    int chs[SDR_MAX_NPRN], n = sdr_parse_nums(str, chs), nch = 0;
    for (int i = 0; i < n && nch < SDR_MAX_BUFF; i++) {
        if (chs[i] >= 1 && chs[i] <= nrfch) ch[nch++] = chs[i] - 1;
    }
    return nch;
}

// set RF CH and IF frequency --------------------------------------------------
static int set_rfch(int fmt, double fs, const sdr_rfch_t *rfch, int nrfch_rf,
    int nrfch_total, const char *sig, const char *opt, int *ch, double *fi)
{
    double freq = sdr_sig_freq(sig);
    int n, nch = 1;
    
    if ((n = assign_rfch(nrfch_total, sig, opt, ch)) > 0) {
        nch = n;
    } else if (fmt == SDR_FMT_RAW8) { // FE 2CH
        ch[0] = freq > 1.4e9 ? 0 : 1;
    } else if (nrfch_rf >= 2) { // multi-CH: nearest LO frequency
        for (int i = 1; i < nrfch_rf; i++) {
            if (fabs(freq - rfch[i].fo) < fabs(freq - rfch[ch[0]].fo)) ch[0] = i;
        }
    }
    for (int i = 0; i < nch; i++) {
        int idx = ch[i] < nrfch_rf ? ch[i] : 0; // array CH -> rfch[0]
        int iq = ch[i] < nrfch_rf ? rfch[idx].IQ : 2;
        fi[i] = rfch[idx].fo > 0.0 ? freq - rfch[idx].fo :
            (iq == 1 ? fs * 0.5 : 0.0);
    }
    return nch;
}

// set signal search CH --------------------------------------------------------
static void set_srch_ch(sdr_rcv_t *rcv, int nrfch_total, const char *opt)
{
    int rfch[SDR_MAX_BUFF] = {0}, nch;
    
    if (!(nch = assign_rfch(nrfch_total, "SRCH", opt, rfch))) {
        return;
    }
    for (int i = 0; i < rcv->nch; i++) {
        int j;
        for (j = 0; j < nch; j++) {
            if (rcv->th[i]->ch->rf_ch == rfch[j]) break;
        }
        rcv->th[i]->ch->sig_srch = (j >= nch) ? 0 : 1;
    }
}

//------------------------------------------------------------------------------
//  Generate a new SDR receiver.
//
//  args:
//      sigs      (I)  signal types as a string array {sig1, sig2, ..., sign}
//      prns      (I)  PRN numbers as int array {prn1, prn2, ..., prnn}
//      n         (I)  number of sigs and prns
//      fmt       (I)  IF data format (SDR_FMT_???)
//      nrfch     (I)  number of RF channels (<= 0: as defined by fmt)
//      fs        (I)  sampling rate (sps)
//      fo        (I)  LO frequency for each RFCH (Hz)
//      IQ        (I)  sampling type for each RFCH (1:I, 2:IQ)
//      bits      (I)  number of bits for each RFCH
//      opt       (I)  receiver options
//                     -ARCH=<nch>: number of array channels
//
//  returns:
//      SDR receiver (NULL: error)
//
//  notes:
//      A format of a single RF CH (CS8 or CS16) with nrfch >= 2 means the IF
//      data of the RF CHs are channel-planar in a processing cycle.
//
sdr_rcv_t *sdr_rcv_new(const char **sigs, const int *prns, int n, int fmt,
    int nrfch, double fs, const double *fo, const int *IQ, const int *bits,
    const char *opt)
{
    sdr_rcv_t *rcv = (sdr_rcv_t *)sdr_malloc(sizeof(sdr_rcv_t));
    extern double sdr_e5ab_off, sdr_bump_k;
    const char *p;
    int nbuff, narch = 0;

    if ((p = strstr(opt, "-ARCH="))) sscanf(p, "-ARCH=%d", &narch);
    if ((p = strstr(opt, "-E5AB_OFF="))) {
        double off_ns = 0.0;
        sscanf(p, "-E5AB_OFF=%lf", &off_ns);
        sdr_e5ab_off = off_ns * 1e-9;
    }
    if ((p = strstr(opt, "-BUMP_K="))) {
        sscanf(p, "-BUMP_K=%lf", &sdr_bump_k);
    }
    rcv->fast_acq = (sdr_fast_acq || strstr(opt, "-FAST_SRCH")) ? 1 : 0;
    rcv->fmt = fmt;
    rcv->fs = fs;
    rcv->nrfch = nrfch > 0 ? MIN(nrfch, SDR_MAX_RFCH) : num_rfch(fmt);
    narch = MIN(narch, SDR_MAX_ARCH);
    rcv->narch = 0;
    nbuff = rcv->nrfch + narch;
    for (int i = 0; i < rcv->nrfch; i++) {
        rcv->rfch[i].fo = fo[i];
        rcv->rfch[i].IQ = IQ[i];
        rcv->rfch[i].bits = (fmt == SDR_FMT_INT8 || fmt == SDR_FMT_INT8X2 ||
            fmt == SDR_FMT_CS8) ? 8 : (fmt == SDR_FMT_CS16 ? 16 : bits[i]);
    }
    rcv->N = (int)(SDR_CYC * fs + 0.5);
    
    for (int i = 0; i < n && rcv->nch < SDR_MAX_NCH; i++) {
        int ch[SDR_MAX_BUFF] = {0};
        double fi[SDR_MAX_BUFF] = {0};
        int nch = set_rfch(fmt, fs, rcv->rfch, rcv->nrfch, nbuff, sigs[i], opt,
            ch, fi);
        for (int j = 0; j < nch; j++) {
            if (rtoc_of(rcv, ch[j])) fi[j] -= fs * 0.25; // fs/4 shift
        }
        for (int j = 0; j < nch && rcv->nch < SDR_MAX_NCH; j++) {
            sdr_ch_th_t *th = ch_th_new(sigs[i], prns[i], fi[j], fs, rcv);
            if (th) {
                th->ch->no = rcv->nch + 1;
                th->ch->rf_ch = ch[j];
                th->ch->sig_srch = 1;
                rcv->th[rcv->nch++] = th;
            } else {
                fprintf(stderr, "signal / prn error: %s / %d\n", sigs[i],
                    prns[i]);
            }
        }
    }
    set_lpf(rcv, opt);
    set_srch_ch(rcv, nbuff, opt);
    
    for (int i = 0; i < nbuff; i++) {
        rcv->buff[i] = sdr_buff_new(rcv->N * MAX_BUFF, 2); // IQ
    }
    for (int i = 0; i < SDR_NSRCH; i++) {
        rcv->ich[i] = -1;
    }
    snprintf(rcv->opt, sizeof(rcv->opt), "%s", opt);
    sdr_mutex_init(&rcv->mtx);

    rcv->narch = narch;
    if (rcv->nrfch >= 2) {
        rcv->array = sdr_array_new(rcv->nrfch, 0);
        for (int m = 0; m < narch; m++) {
            rcv->arch[m].scale = 1.0 / rcv->nrfch;
            sdr_arch_set_beam(rcv->arch + m, rcv, 0.0, PI / 2,
                rcv->arch[m].scale);
        }
    }
    sdr_ext_rcv_new(rcv, opt); // notify the receiver extension
    return rcv;
}

//------------------------------------------------------------------------------
//  Free a SDR receiver.
//
//  args:
//      rcv       (I)  SDR receiver generated by sdr_rcv_new()
//
//  returns:
//      none
//
void sdr_rcv_free(sdr_rcv_t *rcv)
{
    if (!rcv) return;
    
    for (int i = 0; i < rcv->nch; i++) {
        ch_th_free(rcv->th[i]);
    }
    for (int i = 0; i < rcv->nrfch + rcv_narch(rcv); i++) {
        sdr_buff_free(rcv->buff[i]);
    }
    for (int i = 0; i < SDR_MAX_RFCH; i++) {
        sdr_lpf_free(rcv->rfch[i].lpf);
        sdr_free(rcv->rfch[i].LUT);
        sdr_free(rcv->rfch[i].LUT_Q);
    }
    for (int m = 0; m < SDR_MAX_ARCH; m++) {
        sdr_arch_free(rcv->arch + m);
    }
    rcv->narch = 0;
    if (rcv->array) sdr_array_free(rcv->array);
    sdr_ext_rcv_free(rcv); // notify the receiver extension
    sdr_free(rcv);
}

// read IF data ----------------------------------------------------------------
//   nskip returns the cycles of IF data skipped by device buffer overflows.
static int read_data(sdr_rcv_t *rcv, uint8_t *raw, int N, int *nskip)
{
    *nskip = 0;
    if (rcv->dev == SDR_DEV_FILE) { // file input
        if (fread(raw, N, 1, (FILE *)rcv->dp) < 1) {
            return 0; // end of file
        }
    } else if (rcv->dev == SDR_DEV_USB) { // Pocket SDR FE
        sdr_dev_t *dev = (sdr_dev_t *)rcv->dp;
        int64_t nbyte = dev->nskip;
        while (!sdr_dev_read(dev, raw, N)) {
            if (!rcv->state) return 0;
            sdr_sleep_msec(1);
        }
        if (dev->nskip > nbyte) {
            *nskip = (int)((dev->nskip - nbyte) / N);
            sdr_log(3, "$LOG,%.3f,%s,%d,DEVICE BUFFER OVERFLOW (%.3fs IF DATA "
                "ZERO-FILLED)", rcv->ix * SDR_CYC, "", 0, *nskip * SDR_CYC);
        }
    } else if (rcv->dev == SDR_DEV_SOAPY) { // SoapySDR device
        sdr_sdev_t *sdev = (sdr_sdev_t *)rcv->dp;
        int novr = sdev->novr, nuhd = sdev->nuhd;
        uint8_t *buff[SDR_MAX_RFCH];
        int n, np = num_plane(rcv), psize = N / np;
        for (int i = 0; i < np; i++) {
            buff[i] = raw + (size_t)i * psize;
        }
        while ((n = sdr_sdev_read(sdev, buff, psize)) == 0) {
            if (!rcv->state) return 0;
            sdr_sleep_msec(1);
        }
        if (sdev->novr > novr || sdev->nuhd > nuhd) {
            sdr_log(3, "$LOG,%.3f,%s,%d,SDEV BUFFER OVERFLOW (ring=%d uhd=%d "
                "IF DATA DISCARDED)", rcv->ix * SDR_CYC, "", 0,
                sdev->novr - novr, sdev->nuhd - nuhd);
        }
        if (n < 0) return 0;
    } else { // SDR_DEV_STR
        for (int n = 0; n < N; ) {
            n += strread((stream_t *)rcv->dp, raw + n, N - n);
            if (!rcv->state) return 0;
            sdr_sleep_msec(1);
        }
    }
    return N;
}

// generate raw to sdr_cpx8_t LUT ----------------------------------------------
static sdr_cpx8_t *gen_LUTC(int fmt, int rfch, int IQ, int bits)
{
    static const int8_t valI_2b[] = {1, 3, -1, -3}, valQ_2b[] = {-1, -3, 1, 3};
    static const int8_t valI_3b[] = {1, 3, 5, 7, -1, -3, -5, -7};
    
    sdr_cpx8_t *LUTC = (sdr_cpx8_t *)sdr_malloc(sizeof(sdr_cpx8_t) * 256);
    
    for (int i = 0; i < 256; i++) {
        int8_t I, Q = 0;
        if (fmt == SDR_FMT_RAW16I) { // I-2bit-sampling
            I = valI_2b[(i>>((rfch % 4) * 2)) & 0x3];
        } else if (IQ == 1 && bits == 2) { // I-2bit-sampling
            I = valI_2b[(i>>(rfch % 2 ? 4 : 0)) & 0x3];
        } else if (IQ == 1 && bits == 3) { // I-3bit-sampling
            int val = (i>>(rfch % 2 ? 4 : 0)) & 0xF;
            I = valI_3b[((val << 1) & 6) + ((val >> 3) & 1)];
        } else { // IQ-sampling
            I = valI_2b[(i>>(rfch % 2 ? 4 : 0)) & 0x3];
            Q = valQ_2b[(i>>(rfch % 2 ? 6 : 2)) & 0x3];
        }
        LUTC[i] = SDR_CPX8(I, Q);
    }
    return LUTC;
}

// generate raw to int8_t LUT --------------------------------------------------
static int8_t *gen_LUT8(int fmt, double off, double scale)
{
    int N = fmt == SDR_FMT_CS16 ? 65536 : 256, val;
    int8_t *LUT8 = (int8_t *)sdr_malloc(sizeof(int8_t) * N);
    
    if (scale <= 0.0) scale = 1.0;
    for (int i = -N / 2; i < N / 2; i++) {
        val = (int)floor((i - off) / scale + 0.5);
        int j = fmt == SDR_FMT_CS16 ? (uint16_t)i : (uint8_t)i;
        LUT8[j] = (int8_t)CLIP(val, -7, 7);
    }
    return LUT8;
}

// generate raw to sdr_cpx8_t LUT with fs/4 real-to-complex mixing -------------
static sdr_cpx8_t *gen_LUTC_rtoc(int rfch)
{
    static const int8_t valI_3b[] = {1, 3, 5, 7, -1, -3, -5, -7};
    sdr_cpx8_t *LUT = (sdr_cpx8_t *)sdr_malloc(sizeof(sdr_cpx8_t) * 256 * 4);

    for (int i = 0; i < 256; i++) {
        int val = (i >> (rfch % 2 ? 4 : 0)) & 0xF;
        int8_t I = valI_3b[((val << 1) & 6) + ((val >> 3) & 1)];
        LUT[0*256+i] = SDR_CPX8( I,  0); // phase 0
        LUT[1*256+i] = SDR_CPX8( 0, -I); // phase 1
        LUT[2*256+i] = SDR_CPX8(-I,  0); // phase 2
        LUT[3*256+i] = SDR_CPX8( 0,  I); // phase 3
    }
    return LUT;
}

// write CH --------------------------------------------------------------------
#define WR_CH(k, byte, ph) do { \
    rcv->buff[(k)]->data[i] = rtoc_of(rcv, (k)) ? \
        LUTC[(k)][((ph)<<8) | (byte)] : LUTC[(k)][(byte)]; \
} while (0)

// write IF data buffer --------------------------------------------------------
static void write_buff(sdr_rcv_t *rcv, const uint8_t *raw, int64_t ix)
{
    int base = rcv->N * (int)(ix % MAX_BUFF), i = base;
    int8_t *LUT8 = (int8_t *)rcv->rfch[0].LUT;
    sdr_cpx8_t *LUTC[8];
    for (int j = 0; j < 8; j++) LUTC[j] = (sdr_cpx8_t *)rcv->rfch[j].LUT;
    int ph0 = (int)((ix * rcv->N) & 3);
    int nch_lpf = 1;
    
    if (rcv->fmt == SDR_FMT_INT8) { // int8
        if (rtoc_of(rcv, 0)) {
            for (int j = 0; j < rcv->N; i++, j++) {
                int ph = (ph0 + j) & 3;
                int8_t I = LUT8[raw[j]];
                rcv->buff[0]->data[i] =
                    ph == 0 ? SDR_CPX8( I,  0) :
                    ph == 1 ? SDR_CPX8( 0, -I) :
                    ph == 2 ? SDR_CPX8(-I,  0) : SDR_CPX8( 0,  I);
            }
        } else {
            for (int j = 0; j < rcv->N; i++, j++) {
                rcv->buff[0]->data[i] = SDR_CPX8(LUT8[raw[j]], 0);
            }
        }
    } else if (rcv->fmt == SDR_FMT_INT8X2) { // int8 x 2 complex (Q-inverted)
        for (int j = 0; j < rcv->N * 2; i++, j += 2) {
            rcv->buff[0]->data[i] = SDR_CPX8(LUT8[raw[j]], -LUT8[raw[j+1]]);
        }
    } else if (rcv->fmt == SDR_FMT_CS8) { // int8 x 2 complex (CH planar)
        for (int k = 0; k < rcv->nrfch; k++) {
            const uint8_t *rk = raw + (size_t)k * rcv->N * 2;
            const int8_t *LUTI = (const int8_t *)rcv->rfch[k].LUT;
            const int8_t *LUTQ = (const int8_t *)rcv->rfch[k].LUT_Q;
            sdr_cpx8_t *data = rcv->buff[k]->data + base;
            for (int j = 0; j < rcv->N; j++) {
                data[j] = SDR_CPX8(LUTI[rk[j*2]], LUTQ[rk[j*2+1]]);
            }
        }
        nch_lpf = rcv->nrfch;
    } else if (rcv->fmt == SDR_FMT_CS16) { // int16 x 2 complex (CH planar)
        for (int k = 0; k < rcv->nrfch; k++) {
            const uint8_t *rk = raw + (size_t)k * rcv->N * 4;
            const int8_t *LUTI = (const int8_t *)rcv->rfch[k].LUT;
            const int8_t *LUTQ = (const int8_t *)rcv->rfch[k].LUT_Q;
            sdr_cpx8_t *data = rcv->buff[k]->data + base;
            for (int j = 0; j < rcv->N; j++) {
                data[j] = SDR_CPX8(LUTI[*(const uint16_t *)(rk + j*4)],
                    LUTQ[*(const uint16_t *)(rk + j*4 + 2)]);
            }
        }
        nch_lpf = rcv->nrfch;
    } else if (rcv->fmt == SDR_FMT_RAW8) { // Pocket SDR FE 2CH raw
        for (int j = 0; j < rcv->N; i++, j++) {
            int ph = (ph0 + j) & 3;
            WR_CH(0, raw[j], ph);
            WR_CH(1, raw[j], ph);
        }
        nch_lpf = 2;
    } else if (rcv->fmt == SDR_FMT_RAW16) { // Pocket SDR FE 4CH raw
        for (int j = 0, k = 0; j < rcv->N * 2; i++, j += 2, k++) {
            int ph = (ph0 + k) & 3;
            WR_CH(0, raw[j  ], ph);
            WR_CH(1, raw[j  ], ph);
            WR_CH(2, raw[j+1], ph);
            WR_CH(3, raw[j+1], ph);
        }
        nch_lpf = 4;
    } else if (rcv->fmt == SDR_FMT_RAW16I) { // Spider SDR FE 8CH raw
        for (int j = 0; j < rcv->N * 2; i++, j += 2) {
            rcv->buff[0]->data[i] = LUTC[0][raw[j  ]];
            rcv->buff[1]->data[i] = LUTC[1][raw[j  ]];
            rcv->buff[2]->data[i] = LUTC[2][raw[j  ]];
            rcv->buff[3]->data[i] = LUTC[3][raw[j  ]];
            rcv->buff[4]->data[i] = LUTC[4][raw[j+1]];
            rcv->buff[5]->data[i] = LUTC[5][raw[j+1]];
            rcv->buff[6]->data[i] = LUTC[6][raw[j+1]];
            rcv->buff[7]->data[i] = LUTC[7][raw[j+1]];
        }
    } else if (rcv->fmt == SDR_FMT_RAW32) { // Pocket SDR FE 8CH raw
        for (int j = 0, k = 0; j < rcv->N * 4; i++, j += 4, k++) {
            int ph = (ph0 + k) & 3;
            WR_CH(0, raw[j  ], ph);
            WR_CH(1, raw[j  ], ph);
            WR_CH(2, raw[j+1], ph);
            WR_CH(3, raw[j+1], ph);
            WR_CH(4, raw[j+2], ph);
            WR_CH(5, raw[j+2], ph);
            WR_CH(6, raw[j+3], ph);
            WR_CH(7, raw[j+3], ph);
        }
        nch_lpf = 8;
    }
    // apply LPF in batch (in-place) for channels that have it enabled
    for (int k = 0; k < nch_lpf; k++) {
        if (rcv->rfch[k].lpf) {
            sdr_lpf_apply(rcv->rfch[k].lpf, rcv->buff[k]->data + base, rcv->N);
        }
    }
    // combine RF CH IF data into array CH IF data (multi-CH inputs)
    if (rcv->nrfch >= 2) {
        sdr_ext_buff_upd(rcv, raw, base); // notify the receiver extension
        sdr_mutex_lock(&rcv->mtx);
        for (int m = 0; m < rcv->narch; m++) {
            if (sdr_ext_arch_ovrd(rcv, m)) continue; // rewritten below
            sdr_arch_combine(rcv->arch + m, rcv, base);
        }
        sdr_mutex_unlock(&rcv->mtx);
        sdr_ext_buff_comb(rcv, raw, base); // rewrite array CH IF data
    }
    set_buff_ix(rcv, ix); // update IF data buffer write pointer
}
#undef WR_CH

// zero-fill IF data buffer for a cycle lost by a device buffer overflow --------
//   The cycle is consumed so that the IF buffer position and the receiver time
//   keep the sample count of the device across the overflow.
static void write_gap_buff(sdr_rcv_t *rcv, int64_t ix)
{
    int base = rcv->N * (int)(ix % MAX_BUFF);
    
    for (int i = 0; i < rcv->nrfch; i++) {
        memset(rcv->buff[i]->data + base, 0, sizeof(sdr_cpx8_t) * rcv->N);
    }
    // combine RF CH IF data into array CH IF data (multi-CH inputs)
    if (rcv->nrfch >= 2) {
        sdr_mutex_lock(&rcv->mtx);
        for (int m = 0; m < rcv->narch; m++) {
            if (sdr_ext_arch_ovrd(rcv, m)) { // zero-fill the extension output
                memset(rcv->buff[rcv->nrfch+m]->data + base, 0,
                    sizeof(sdr_cpx8_t) * rcv->N);
                continue;
            }
            sdr_arch_combine(rcv->arch + m, rcv, base);
        }
        sdr_mutex_unlock(&rcv->mtx);
    }
    set_buff_ix(rcv, ix); // update IF data buffer write pointer
}

// re-acquisition --------------------------------------------------------------
static int re_acq(sdr_rcv_t *rcv, sdr_ch_t *ch)
{
    if (ch->lost_lock * ch->T < MIN_LOCK) return 0;
    if (get_buff_ix(rcv) * SDR_CYC < ch->time + TO_REACQ) {
        ch->acq->fd_ext = (float)ch->fd;
        ch->acq->fd_ext_valid = 1;
        return 1;
    }
    ch->acq->fd_ext = 0.0; // re-acquisition timeout
    ch->acq->fd_ext_valid = 0;
    return 0;
}

// collect assist anchor channels (stably locked) -------------------------------
static int get_assist_anchors(sdr_rcv_t *rcv, int *anchor)
{
    int n = 0;
    for (int i = 0; i < rcv->nch; i++) {
        sdr_ch_t *ch = rcv->th[i]->ch;
        if (ch->state == SDR_STATE_LOCK && ch->lock * ch->T >= MIN_LOCK) {
            anchor[n++] = i;
        }
    }
    return n;
}

// assisted acquisition --------------------------------------------------------
static int assist_acq(sdr_rcv_t *rcv, sdr_ch_t *ch, const int *anchor,
    int n_anchor)
{
    for (int i = 0; i < n_anchor; i++) {
        sdr_ch_t *ch_i = rcv->th[anchor[i]]->ch;
        if (strcmp(ch->sat, ch_i->sat)) continue;
        ch->acq->fd_ext = (float)(ch_i->fd * ch->fc / ch_i->fc);
        ch->acq->fd_ext_valid = 1;
        return 1;
    }
    return 0;
}

// normalize GLONASS frequency channel number ---------------------------------
static int norm_glo_fcn(int fcn)
{
    return fcn > 15 ? fcn - 32 : fcn;
}

// predict Doppler from a GLONASS satellite orbit ------------------------------
static int pred_glo_dop(const sdr_ch_t *ch, int sat, const geph_t *geph,
    const alm_t *alm, gtime_t t, const double *rr, double dtrd, double *azel,
    double *fd)
{
    double rs[6]={0}, rs1[3]={0}, dts[2]={0}, dts1[2]={0}, var=0.0;
    double pos[3], e[3], range0, range1, range_rate, sat_dtrd;
    gtime_t t1 = timeadd(t, 0.5);
    int have_pos = 0;

    if (geph->sat == sat && fabs(timediff(t, geph->toe)) < 3600.0) {
        geph2pos(t,  geph, rs,  dts,  &var);
        geph2pos(t1, geph, rs1, dts1, &var);
        have_pos = 1;
    } else if (alm->sat == sat) {
        galm2pos(t,  alm, rs,  dts);
        galm2pos(t1, alm, rs1, dts1);
        have_pos = 1;
    }
    if (!have_pos) return 0;

    ecef2pos(rr, pos);
    range0 = geodist(rs, rr, e);
    satazel(pos, e, azel);
    if (azel[1] < 0.0) return 0; // fallback to normal search

    range1     = geodist(rs1, rr, e);
    range_rate = (range1 - range0) / 0.5;
    sat_dtrd   = (dts1[0] - dts[0]) / 0.5;
    *fd = -ch->fc / CLIGHT * (range_rate + CLIGHT * (dtrd - sat_dtrd));
    return 1;
}

// fast acquisition: predict Doppler; return 1=aided, 0=skip/no data,
// -1=satellite below elevation mask (skip without searching) -----------------
static int fast_acq(sdr_rcv_t *rcv, sdr_ch_t *ch)
{
    sdr_pvt_t *pvt = rcv->pvt;
    eph_t eph = {0};
    geph_t geph = {0};
    alm_t alm = {0};
    geph_t gephs[MAXPRNGLO] = {{0}};
    alm_t alms[MAXPRNGLO] = {{0}};
    int sats[MAXPRNGLO] = {0};
    double rs[6]={0}, dts[2]={0}, pos[3], e[3], azel[2];
    double rr[3], dtrd;
    double range0, range1, range_rate, sat_dtrd, fd;
    gtime_t t;
    int sat, sys, prn = 0, n_glo = 0;

    if (!strcmp(ch->sig, "G1CA") || !strcmp(ch->sig, "G2CA")) {
        sat = 0;
        sys = SYS_GLO;
    } else {
        sat = satid2no(ch->sat);
        if (sat <= 0) return 0;
        sys = satsys(sat, &prn);
    }
    int64_t ix = get_buff_ix(rcv);
    
    // Snapshot aiding data under PVT lock. Position, clock rate and nav data
    // must be from one consistent receiver state. The current time is the
    // receiver time, not the CPU time: full search until the receiver sync
    // mode is coarse or fine.
    sdr_mutex_lock(&pvt->mtx);
    if (pvt->sync < SDR_SYNC_COARSE || !pvt->last_valid) {
        sdr_mutex_unlock(&pvt->mtx);
        return 0;
    }
    t = timeadd(pvt->time, (ix - pvt->ix) * SDR_CYC);
    rr[0] = pvt->last_rr[0];
    rr[1] = pvt->last_rr[1];
    rr[2] = pvt->last_rr[2];
    dtrd  = pvt->last_dtrd;
    if (sys == SYS_GLO && sat == 0) { // GLONASS FDMA: ch->prn is FCN
        for (int i = 1; i <= MAXPRNGLO && n_glo < MAXPRNGLO; i++) {
            int sat_i = satno(SYS_GLO, i);
            if (!sat_i) continue;
            geph_t geph_i = pvt->nav->geph[i-1];
            alm_t alm_i = pvt->nav->alm[sat_i-1];
            if (geph_i.sat == sat_i && geph_i.frq == ch->prn) {
                sats[n_glo] = sat_i;
                gephs[n_glo] = geph_i;
                alms[n_glo] = alm_i;
                n_glo++;
            } else if (alm_i.sat == sat_i &&
                       norm_glo_fcn(alm_i.glo.frq) == ch->prn) {
                sats[n_glo] = sat_i;
                alms[n_glo] = alm_i;
                n_glo++;
            }
        }
    } else if (sys == SYS_GLO) {
        if (prn >= 1 && prn <= MAXPRNGLO) geph = pvt->nav->geph[prn-1];
        alm = pvt->nav->alm[sat-1];
    } else {
        eph = pvt->nav->eph[sat-1];
        alm = pvt->nav->alm[sat-1];
    }
    sdr_mutex_unlock(&pvt->mtx);
    
    if (sys == SYS_GLO && sat == 0) {
        double best_el = -PI, best_fd = 0.0, best_azel[2] = {0};
        
        for (int i = 0; i < n_glo; i++) {
            int stat = pred_glo_dop(ch, sats[i], gephs + i, alms + i, t, rr,
                dtrd, best_azel, &fd);
            if (!stat) continue;
            if (stat > 0 && best_azel[1] > best_el) {
                best_el = best_azel[1];
                best_fd = fd;
            }
        }
        if (best_el < -PI / 2.0) return 0; // fallback to normal search
        ch->acq->fd_ext = (float)best_fd;
        ch->acq->fd_ext_valid = 1;
        return 1;
    }
    // compute satellite position at t and t+0.5s for range-rate
    {
        double rs1[3]={0}, dts1[2]={0}, var=0.0;
        gtime_t t1 = timeadd(t, 0.5);
        int have_pos = 0;
        if (sys == SYS_GLO) {
            // prefer broadcast eph if fresh, else almanac
            if (geph.sat == sat && fabs(timediff(t, geph.toe)) < 3600.0) {
                geph2pos(t, &geph, rs, dts, &var);
                geph2pos(t1, &geph, rs1, dts1, &var);
                have_pos = 1;
            } else if (alm.sat == sat) {
                galm2pos(t, &alm, rs, dts);
                galm2pos(t1, &alm, rs1, dts1);
                have_pos = 1;
            }
        } else {
            // GPS/QZS/GAL/BDS: prefer eph, then almanac
            if (eph.sat == sat && eph.A > 0.0 &&
                fabs(timediff(t, eph.toe)) < 7200.0) {
                eph2pos(t, &eph, rs, dts, &var);
                eph2pos(t1, &eph, rs1, dts1, &var);
                have_pos = 1;
            } else if (alm.sat == sat && alm.A > 0.0) {
                alm2pos(t, &alm, rs, dts);
                alm2pos(t1, &alm, rs1, dts1);
                have_pos = 1;
            }
        }
        if (!have_pos) return 0;
        // elevation check
        ecef2pos(rr, pos);
        range0 = geodist(rs,  rr, e);
        satazel(pos, e, azel);
        if (azel[1] < 0.0) {
            return sys == SYS_GLO ? 0 : -1; // GLONASS: fallback to normal search
        }
        // Doppler from range rate and clock rates (finite difference)
        range1 = geodist(rs1, rr, e);
        range_rate = (range1 - range0) / 0.5;
        sat_dtrd = (dts1[0] - dts[0]) / 0.5;
        fd = -ch->fc / CLIGHT * (range_rate + CLIGHT * (dtrd - sat_dtrd));
    }
    // set wide search window centred on predicted Doppler
    ch->acq->fd_ext = (float)fd;
    ch->acq->fd_ext_valid = 1;
    return 1;
}

// update IF data rate ---------------------------------------------------------
static uint32_t update_data_rate(sdr_rcv_t *rcv, uint32_t tick, int sum_size)
{
    uint32_t tick_a = sdr_get_tick();
    if (tick_a == tick) return tick;
    rcv->stats.rate = (double)sum_size / ((tick_a - tick) * 1e-3);
    return tick_a;
}

// update IF data stats --------------------------------------------------------
static void update_data_stats(sdr_rcv_t *rcv, const uint8_t *raw)
{
    int N = MIN(SAMPLES_STATS, rcv->N), cs16 = rcv->fmt == SDR_FMT_CS16;
    
    if (rcv->fmt == SDR_FMT_INT8 || rcv->fmt == SDR_FMT_INT8X2) {
        for (int i = 0; i < N; i++) {
            rcv->stats.sum_sq[0][0] += (int8_t)raw[i];
            rcv->stats.sum_sq[0][1] += SQR((int8_t)raw[i]);
        }
    } else if (cs16 || rcv->fmt == SDR_FMT_CS8) {
        int ns = cs16 ? 4 : 2;
        for (int k = 0; k < rcv->nrfch; k++) {
            const uint8_t *rk = raw + (size_t)k * ns * rcv->N;
            for (int i = 0; i < N; i++) {
                double I = cs16 ? *(const int16_t *)(rk + i * 4) :
                    (int8_t)rk[i*2];
                double Q = cs16 ? *(const int16_t *)(rk + i * 4 + 2) :
                    (int8_t)rk[i*2+1];
                rcv->stats.sum_iq[k][0] += I;
                rcv->stats.sum_iq[k][1] += Q;
                rcv->stats.sumsq_iq[k][0] += SQR(I);
                rcv->stats.sumsq_iq[k][1] += SQR(Q);
            }
        }
    } else {
        return;
    }
    rcv->stats.cnt += N;
}

// update scale ----------------------------------------------------------------
static void update_scale(sdr_rcv_t *rcv)
{
    double scale = 0.0;
    const char *p;
    int iq = rcv->fmt == SDR_FMT_CS8 || rcv->fmt == SDR_FMT_CS16;
    
    if ((rcv->fmt != SDR_FMT_INT8 && rcv->fmt != SDR_FMT_INT8X2 && !iq) ||
        rcv->stats.cnt <= 0) {
        return;
    }
    if ((p = strstr(rcv->opt, "-SCALE"))) {
        sscanf(p, "-SCALE=%lf", &scale);
    }
    for (int k = 0; k < (iq ? rcv->nrfch : 1); k++) {
        double ave, std;
        
        if (iq) {
            double ave_i = rcv->stats.sum_iq[k][0] / rcv->stats.cnt;
            double ave_q = rcv->stats.sum_iq[k][1] / rcv->stats.cnt;
            double std_i = sqrt(rcv->stats.sumsq_iq[k][0] / rcv->stats.cnt -
                SQR(ave_i));
            double std_q = sqrt(rcv->stats.sumsq_iq[k][1] / rcv->stats.cnt -
                SQR(ave_q));
            ave = 0.5 * (ave_i + ave_q);
            std = sqrt(0.5 * (SQR(std_i) + SQR(std_q)));
            if (scale <= 0.0) { // auto gain control
                sdr_free(rcv->rfch[k].LUT);
                sdr_free(rcv->rfch[k].LUT_Q);
                rcv->rfch[k].LUT =
                    (void *)gen_LUT8(rcv->fmt, ave_i, std_i / AGC_LEVEL);
                rcv->rfch[k].LUT_Q =
                    (void *)gen_LUT8(rcv->fmt, ave_q, std_q / AGC_LEVEL);
            }
        } else {
            ave = rcv->stats.sum_sq[k][0] / rcv->stats.cnt;
            std = sqrt(rcv->stats.sum_sq[k][1] / rcv->stats.cnt - SQR(ave));
            if (scale <= 0.0) { // auto gain control
                sdr_free(rcv->rfch[k].LUT);
                rcv->rfch[k].LUT =
                    (void *)gen_LUT8(rcv->fmt, ave, std / AGC_LEVEL);
            }
        }
        if (k == 0) rcv->stats.std = std;
    }
    memset(rcv->stats.sum_sq, 0, sizeof(rcv->stats.sum_sq));
    memset(rcv->stats.sum_iq, 0, sizeof(rcv->stats.sum_iq));
    memset(rcv->stats.sumsq_iq, 0, sizeof(rcv->stats.sumsq_iq));
    rcv->stats.cnt = 0;
}

// update IF data buffer usage rate --------------------------------------------
static void update_buff_use(sdr_rcv_t *rcv)
{
    rcv->stats.buff_use = 0.0;
    int64_t ix = get_buff_ix(rcv);
    for (int i = 0; i < rcv->nch; i++) {
        double use = (ix - rcv->th[i]->ix) * 100.0 / MAX_BUFF;
        if (use > rcv->stats.buff_use) rcv->stats.buff_use = use;
    }
}

// signal search slot busy ? ----------------------------------------------------
static int srch_slot_busy(sdr_rcv_t *rcv, int slot)
{
    if (rcv->ich[slot] < 0) return 0;
    sdr_ch_t *ch = rcv->th[rcv->ich[slot]]->ch;
    return ch->state == SDR_STATE_SRCH && ch->srch_slot == slot;
}

// start signal search ----------------------------------------------------------
static void start_srch(sdr_ch_t *ch, int slot)
{
    ch->srch_slot = slot;
    ch->state = SDR_STATE_SRCH;
}

// update fast signal search slot (re-acquisition and assisted acquisition) -----
//   The scan runs in the receiver thread every cycle while the slot is free, so
//   the IDLE channels tested per call are capped to bound the scan time.
static int update_srch_fast(sdr_rcv_t *rcv, const int *anchor, int n_anchor)
{
    int n_test = 0;

    if (srch_slot_busy(rcv, SDR_SRCH_FAST)) {
        return 0;
    }
    for (int i = 0; i < rcv->nch && n_test < SRCH_SCAN_MAX; i++) {
        // search next IDLE channel eligible for aided acquisition
        rcv->ich[SDR_SRCH_FAST] = (rcv->ich[SDR_SRCH_FAST] + 1) % rcv->nch;
        sdr_ch_t *ch = rcv->th[rcv->ich[SDR_SRCH_FAST]]->ch;
        if (ch->state != SDR_STATE_IDLE) continue;

        n_test++;
        if (re_acq(rcv, ch) || assist_acq(rcv, ch, anchor, n_anchor)) {
            start_srch(ch, SDR_SRCH_FAST);
            return 1;
        }
    }
    return 0;
}

// update normal signal search slot ----------------------------------------------
static void update_srch_norm(sdr_rcv_t *rcv, const int *anchor, int n_anchor)
{
    if (srch_slot_busy(rcv, SDR_SRCH_NORM)) {
        return;
    }
    for (int i = 0; i < rcv->nch; i++) {
        // search next IDLE channel
        rcv->ich[SDR_SRCH_NORM] = (rcv->ich[SDR_SRCH_NORM] + 1) % rcv->nch;
        sdr_ch_t *ch = rcv->th[rcv->ich[SDR_SRCH_NORM]]->ch;
        if (ch->state != SDR_STATE_IDLE) continue;

        // fast acquisition: skip invisible satellites, aid visible ones
        if (rcv->fast_acq) {
            int w = fast_acq(rcv, ch);
            if (w < 0) continue; // below elevation mask: skip this channel
            if (w > 0) {
                // set wide Doppler search window
                int nw = (int)(2.0 * FAST_DOP * ch->T + 1);
                if (nw < 3) nw = 3;
                ch->acq->fd_ext_n = nw;
                start_srch(ch, SDR_SRCH_NORM);
                break;
            }
        }
        // re-acquisition, assisted-acquisition or short code cycle
        if (re_acq(rcv, ch) || assist_acq(rcv, ch, anchor, n_anchor) ||
            (ch->T <= sdr_max_acq * 1e-3 && ch->sig_srch)) {
            start_srch(ch, SDR_SRCH_NORM);
            break;
        }
    }
}

// Parse the optional CPU target once at receiver startup.
int sdr_acq_cpu_target(const char *opt, int fallback)
{
    const char *key = "-ACQ_CPU=", *p = strstr(opt, key);
    if (!p) return fallback;
    p += strlen(key);
    if (*p < '0' || *p > '9') return fallback;
    char *end;
    long n = strtol(p, &end, 10);
    if (*end && *end != ' ') return fallback;
    return n == 0 || (n >= 10 && n <= 100) ? (int)n : fallback;
}

// Adjust one level per sample, keeping a five percentage point dead band.
double sdr_acq_cpu_update(sdr_acq_ctrl_t *ctrl, uint64_t total,
    uint64_t idle)
{
    uint64_t dt = total - ctrl->total, di = idle - ctrl->idle;
    int valid = ctrl->total && total > ctrl->total && di <= dt;
    ctrl->total = total;
    ctrl->idle = idle;
    if (!valid) {
        ctrl->level = 0;
        return -1.0;
    }
    double load = 100.0 * (dt - di) / dt;
    if (load > ctrl->target && ctrl->level < 4) ctrl->level++;
    if (load <= ctrl->target - 5 && ctrl->level > 0) ctrl->level--;
    return load;
}

// Limit new searches without blocking the IF thread.
int sdr_acq_ready(sdr_acq_ctrl_t *ctrl, uint32_t tick, int busy)
{
    static const uint32_t gap[] = {0, 10, 50, 200, 500};
    if (!ctrl->level) return busy < 2;
    if (busy) ctrl->last = tick;
    if (tick - ctrl->last < gap[ctrl->level]) return 0;
    ctrl->last = tick;
    return 1;
}

#ifdef __linux__
// Sample aggregate CPU counters, excluding guest time already counted in user time.
static void poll_acq_cpu(sdr_acq_ctrl_t *ctrl, uint32_t tick, double time)
{
    if (tick - ctrl->poll < ACQ_CPU_CYC) return;
    ctrl->poll = tick;
    unsigned long long u, n, s, idle, wait, irq, soft, steal;
    FILE *fp = fopen("/proc/stat", "r");
    int count = fp ? fscanf(fp, "cpu %llu %llu %llu %llu %llu %llu %llu %llu",
        &u, &n, &s, &idle, &wait, &irq, &soft, &steal) : 0;
    if (fp) fclose(fp);
    int level = ctrl->level;
    if (count != 8) {
        sdr_acq_cpu_update(ctrl, 0, 0);
        return;
    }
    double load = sdr_acq_cpu_update(ctrl, u + n + s + idle + wait + irq + soft +
        steal, idle + wait);
    if (load >= 0.0 && level != ctrl->level) {
        sdr_log(4, "$LOG,%.3f,,0,ACQ CPU %.1f%% LEVEL %d", time, load, ctrl->level);
    }
}
#endif

// Update signal search channels, alternating slots under sustained load.
static void update_srch_ch(sdr_rcv_t *rcv, sdr_acq_ctrl_t *ctrl, uint32_t tick)
{
    int anchor[SDR_MAX_NCH], n_anchor;

    if (rcv->stats.buff_use > MAX_BUFF_USE) { // IF data buffer full ?
        return;
    }
    int busy = srch_slot_busy(rcv, SDR_SRCH_FAST) +
               srch_slot_busy(rcv, SDR_SRCH_NORM);
    if (!sdr_acq_ready(ctrl, tick, busy)) return;
    n_anchor = get_assist_anchors(rcv, anchor);
    if (!ctrl->level) {
        update_srch_fast(rcv, anchor, n_anchor);
    } else if (!ctrl->norm_first && update_srch_fast(rcv, anchor, n_anchor)) {
        ctrl->norm_first = 1;
        return;
    }
    ctrl->norm_first = 0;
    update_srch_norm(rcv, anchor, n_anchor);
}

// device sensor sampler -------------------------------------------------------
//   A sensor read of a SoapySDR device is a control transaction over USB which
//   can block for a long time if the device control path wedges. It must not
//   run on the receiver thread, which has to keep draining the device buffer,
//   so a sampler thread does the reads and caches the values and
//   out_log_sens() only emits the cache.
#define SENS_MAX   8            // max sensor names cached
#define SENS_SAMP  1000         // sensor sampling interval (ms)

static sdr_mutex_t sens_mtx;                    // guards the cached values
static sdr_thread_t sens_th;                    // sampler thread
static int sens_run = 0;                        // sampler thread running
static int sens_nname = 0;                      // number of sensor names
static char sens_names[SENS_MAX][32];           // sensor names (-SENS=)
static double sens_val[SDR_MAX_RFCH][SENS_MAX]; // cached sensor values
static int sens_vld[SDR_MAX_RFCH][SENS_MAX];    // cached value valid flags

// parse receiver option -SENS=<name>[,...] (default "temp") -------------------
static int sens_parse(const sdr_rcv_t *rcv)
{
    const char *p = strstr(rcv->opt, "-SENS=");
    char names[256], *q, *r;
    int n = 0;

    snprintf(names, sizeof(names), "%.255s", p ? p + 6 : "temp");
    if ((q = strchr(names, ' '))) *q = '\0';

    for (q = names; *q && n < SENS_MAX; q = r) {
        if ((r = strchr(q, ','))) *r++ = '\0'; else r = q + strlen(q);
        snprintf(sens_names[n], sizeof(sens_names[n]), "%.31s", q);
        n++;
    }
    return n;
}

// sampler thread to read the device sensors -----------------------------------
static void *sens_thread(void *arg)
{
    sdr_rcv_t *rcv = (sdr_rcv_t *)arg;

    while (sens_run && rcv->state) {
        for (int i = 1; i <= rcv->nrfch && sens_run && rcv->state; i++) {
            for (int j = 0; j < sens_nname; j++) {
                double v = 0.0;
                int ok = sdr_rcv_rfch_sensor(rcv, i, sens_names[j], &v);
                sdr_mutex_lock(&sens_mtx);
                sens_vld[i-1][j] = ok;
                if (ok) sens_val[i-1][j] = v;
                sdr_mutex_unlock(&sens_mtx);
            }
        }
        for (int k = 0; k < SENS_SAMP / 100 && sens_run && rcv->state; k++) {
            sdr_sleep_msec(100);
        }
    }
    return NULL;
}

// start sensor sampler thread (SoapySDR devices only) -------------------------
static void sens_start(sdr_rcv_t *rcv)
{
    if (sens_run || rcv->dev != SDR_DEV_SOAPY) return;
    if ((sens_nname = sens_parse(rcv)) <= 0) return;

    for (int i = 0; i < SDR_MAX_RFCH; i++) {
        for (int j = 0; j < SENS_MAX; j++) sens_vld[i][j] = 0;
    }
    sdr_mutex_init(&sens_mtx);
    sens_run = 1;
    if (!sdr_thread_create(&sens_th, sens_thread, rcv)) sens_run = 0;
}

// stop sensor sampler (not joined: a wedged read must not hang the shutdown) --
static void sens_stop(void)
{
    if (!sens_run) return;
    sens_run = 0;
    sdr_sleep_msec(200); // let the sampler finish its current read and exit
}

// output sensor log (from the sampler cache, never a blocking read here) ------
static void out_log_sens(sdr_rcv_t *rcv, double time)
{
    if (!sens_run) return;

    for (int j = 0; j < sens_nname; j++) {
        for (int i = 1; i <= rcv->nrfch; i++) {
            double v;
            int ok;
            sdr_mutex_lock(&sens_mtx);
            ok = sens_vld[i-1][j];
            v = sens_val[i-1][j];
            sdr_mutex_unlock(&sens_mtx);
            if (ok) {
                sdr_log(3, "$SENS,%.3f,%d,%s,%.6g", time, i, sens_names[j], v);
            }
        }
    }
}

// raise receiver thread priority over receiver CH threads ---------------------
//   The receiver thread must keep up with the device buffer, while the CH
//   threads may lag behind within the IF data buffer (log only - async stderr
//   breaks display).
static void raise_rcv_pri(void)
{
#ifdef WIN32
    if (!SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST)) {
        sdr_log(3, "$LOG,%.3f,%s,%d,set receiver thread priority error", 0.0,
            "", 0);
    }
#else
    struct sched_param param = {0};
    param.sched_priority = RCV_PRI;
    if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &param)) {
        sdr_log(3, "$LOG,%.3f,%s,%d,set receiver thread scheduling error", 0.0,
            "", 0);
    }
#endif
}

// SDR receiver thread ---------------------------------------------------------
static void *rcv_thread(void *arg)
{
    sdr_rcv_t *rcv = (sdr_rcv_t *)arg;
    sdr_acq_ctrl_t ctrl = {0};
    int nraw = raw_size(rcv), size, sum_size = 0, nskip;
    uint32_t tick = sdr_get_tick(), tick_r = tick;
    uint8_t *raw = (uint8_t *)sdr_malloc(nraw);
    uint8_t *zero = (uint8_t *)sdr_malloc(nraw);
#ifdef __linux__
    prctl(PR_SET_NAME, "sdr_rcv"); // thread name for top -H
    if (rcv->dev != SDR_DEV_FILE && rcv->nch) {
        ctrl.target = sdr_acq_cpu_target(rcv->opt, ACQ_CPU_DEFAULT);
        ctrl.poll = tick - ACQ_CPU_CYC;
    }
#endif
    if (rcv->dev == SDR_DEV_USB || rcv->dev == SDR_DEV_SOAPY) {
        raise_rcv_pri();
    }
    
    if ((rcv->dev == SDR_DEV_USB && !sdr_dev_start((sdr_dev_t *)rcv->dp)) ||
        (rcv->dev == SDR_DEV_SOAPY && !sdr_sdev_start((sdr_sdev_t *)rcv->dp))) {
        fprintf(stderr, "SDR device start error\n");
        rcv->state = 0;
    }
    rcv->stats.sum = 0.0;
    if (rcv->state) sens_start(rcv); // sensor reads off the receiver thread

    for (int64_t ix = 0; rcv->state; ix++) {
        if (ix % LOG_CYC == 0) {
            update_buff_use(rcv);
            tick_r = update_data_rate(rcv, tick_r, sum_size);
            sum_size = 0;
            out_log_time(ix * SDR_CYC);
            sdr_ext_out_log(rcv, ix * SDR_CYC); // extension log
        }
        // read raw IF data
        if (!(size = read_data(rcv, raw, nraw, &nskip))) {
            sdr_sleep_msec(500);
            rcv->state = 0;
            continue;
        }
        sum_size += size;
        
        // zero-fill the IF data lost by a device buffer overflow, advancing
        // the cycle so that the receiver time keeps the device sample count
        for ( ; nskip > 0 && rcv->state; nskip--, ix++) {
            write_gap_buff(rcv, ix);
            rcv->stats.sum += sdr_rcv_write_str(rcv, SDR_STR_IFDATA, zero,
                nraw) * 1e-6;
            sdr_pvt_udsol(rcv->pvt, ix);
        }
        // write IF data buffer
        write_buff(rcv, raw, ix);
        
        // write IF data log streams
        rcv->stats.sum += sdr_rcv_write_str(rcv, SDR_STR_IFDATA, raw, size) *
            1e-6;
        
        // update signal search channel (gated by the receiver extension)
        uint32_t now = ctrl.target ? sdr_get_tick() : 0;
#ifdef __linux__
        if (ctrl.target) poll_acq_cpu(&ctrl, now, ix * SDR_CYC);
#endif
        if (sdr_ext_srch_ena(rcv)) update_srch_ch(rcv, &ctrl, now);

        // update PVT solution
        sdr_pvt_udsol(rcv->pvt, ix);
        
        // update IF data stats and scale
        update_data_stats(rcv, raw);
        if (ix % SCALE_CYC == 0 && ix > 0) {
            update_scale(rcv);
        }
        // output sensor log
        if (ix % SENS_CYC == 0 && ix > 0) {
            out_log_sens(rcv, ix * SDR_CYC);
        }
        // sleep if reading file
        if (rcv->dev == SDR_DEV_FILE) {
            sdr_sleep_msec((int)(ix - (sdr_get_tick() - tick) * rcv->tscale));
        }
    }
    sens_stop(); // stop the sensor sampler before stopping the device
    sdr_ext_rcv_stop(rcv); // notify the receiver extension
    if (rcv->dev == SDR_DEV_USB) {
        sdr_dev_stop((sdr_dev_t *)rcv->dp);
    } else if (rcv->dev == SDR_DEV_SOAPY) {
        sdr_sdev_stop((sdr_sdev_t *)rcv->dp);
    }
    sdr_free(raw);
    sdr_free(zero);
    return NULL;
}

static void write_raw_tag_file(sdr_rcv_t *rcv);

//------------------------------------------------------------------------------
//  Start a SDR receiver.
//
//  args:
//      rcv       (I)  SDR receiver
//      dev       (I)  SDR device type (SDR_DEV_???)
//      dp        (I)  SDR device pointer
//      types     (I)  output stream types (SDR_STR_???, SDR_STR_NONE: no
//                     output) (types[SDR_MAX_STR])
//      paths     (I)  output stream paths ("": no output) (paths[SDR_MAX_STR])
//
//  returns:
//      Status (1:OK, 0:error)
//
//  notes:
//      Multiple streams of the same type are allowed. IF data log streams are
//      enabled only for SDR device or SoapySDR device inputs.
//
int sdr_rcv_start(sdr_rcv_t *rcv, int dev, void *dp, const int *types,
    const char **paths)
{
    char *p;
    double scale = 1.0;
    int level = TRACE_LEVEL, log_level = LOG_LEVEL, IQ[8] = {0}, bits[8] = {0};
    
    if (!rcv || rcv->state) return 0;
    
    gtime_t start_time = utc2gpst(timeget()); // GPST
    
    if ((p = strstr(rcv->opt, "-SCALE"))) {
        sscanf(p, "-SCALE=%lf", &scale);
    }
    if ((p = strstr(rcv->opt, "-TRACE"))) {
        sscanf(p, "-TRACE=%d", &level);
        traceopen(TRACE_FILE);
        tracelevel(level);
    }
    if ((p = strstr(rcv->opt, "-LOG_LEVEL"))) {
        sscanf(p, "-LOG_LEVEL=%d", &log_level);
    }
    sdr_log_level(log_level);
    // open output streams
    for (int i = 0; types && paths && i < SDR_MAX_STR; i++) {
        if (types[i] == SDR_STR_NONE || !paths[i] || !*paths[i]) continue;
        if (types[i] == SDR_STR_IFDATA && dev != SDR_DEV_USB &&
            dev != SDR_DEV_SOAPY) {
            continue;
        }
        rcv->str_type[i] = types[i]; // kept on error to report the status
        if (!(rcv->strs[i] = sdr_str_open(paths[i]))) {
            fprintf(stderr, "stream open error: %s\n", paths[i]);
            continue;
        }
        if (types[i] == SDR_STR_LOG) sdr_log_add_str(rcv->strs[i]);
    }
    char tstr[32];
    time2str(start_time, tstr, 1);
    sdr_log(3, "$LOG,%.3f,%s,%d,START %s VER=%s DEV=%d FMT=%d FS=%.3f NCH=%d",
        0.0, "", 0, tstr, SDR_LIB_VER, dev, rcv->fmt, rcv->fs * 1e-6, rcv->nch);
    
    for (int i = 0; i < rcv->nrfch; i++) {
        IQ[i] = rcv->rfch[i].IQ;
        bits[i] = rcv->rfch[i].bits;
    }
    // initialize raw to IF data LUT
    if (rcv->fmt == SDR_FMT_INT8 || rcv->fmt == SDR_FMT_INT8X2 ||
        rcv->fmt == SDR_FMT_CS8  || rcv->fmt == SDR_FMT_CS16) {
        int iq = rcv->fmt == SDR_FMT_CS8 || rcv->fmt == SDR_FMT_CS16;
        for (int i = 0; i < (iq ? rcv->nrfch : 1); i++) {
            rcv->rfch[i].LUT = (void *)gen_LUT8(rcv->fmt, 0.0, scale);
            if (iq) {
                rcv->rfch[i].LUT_Q = (void *)gen_LUT8(rcv->fmt, 0.0, scale);
            }
        }
    } else {
        for (int i = 0; i < rcv->nrfch; i++) {
            rcv->rfch[i].LUT = rtoc_of(rcv, i) ? (void *)gen_LUTC_rtoc(i) :
                (void *)gen_LUTC(rcv->fmt, i, IQ[i], bits[i]);
        }
    }
    for (int i = 0; i < rcv->nch; i++) {
        ch_th_start(rcv->th[i]);
    }
    rcv->dev = dev;
    rcv->dp = dp;
    rcv->pvt = sdr_pvt_new(rcv);
    rcv->start_time = start_time;
    write_raw_tag_file(rcv);
    sdr_ext_rcv_start(rcv); // notify the receiver extension
    rcv->state = 1;
    if (!sdr_thread_create(&rcv->thread, rcv_thread, rcv)) {
        rcv->state = 0;
        for (int i = 0; i < rcv->nch; i++) ch_th_stop(rcv->th[i]);
        for (int i = 0; i < rcv->nch; i++) sdr_thread_join(rcv->th[i]->thread);
        return 0;
    }
    return 1;
}

// get file path ---------------------------------------------------------------
static int get_file_path(stream_t *str, char *file, int size)
{
    char buff[4096] = "", *p = buff, *q; // strstatx() leaves it as is if closed
    
    strstatx(str, buff);
    if (!(p = strstr(p, "openpath= ")) || !(q = strstr(p + 10, "\n"))) {
        return 0;
    }
    *q = '\0';
    return snprintf(file, size, "%s", p + 10) > 0;
}

// write tag files for raw IF data ----------------------------------------------
static void write_raw_tag_file(sdr_rcv_t *rcv)
{
    double fo[SDR_MAX_RFCH];
    int IQ[SDR_MAX_RFCH], bits[SDR_MAX_RFCH];
    char file[1024];
    
    if (rcv->dev != SDR_DEV_USB && rcv->dev != SDR_DEV_SOAPY) return;
    
    for (int i = 0; i < SDR_MAX_RFCH; i++) {
        fo[i] = rcv->rfch[i].fo;
        IQ[i] = rcv->rfch[i].IQ;
        bits[i] = rcv->rfch[i].bits;
    }
    for (int i = 0; i < SDR_MAX_STR; i++) {
        if (!rcv->strs[i] || rcv->str_type[i] != SDR_STR_IFDATA ||
            rcv->strs[i]->type != STR_FILE ||
            !get_file_path(rcv->strs[i], file, sizeof(file))) {
            continue;
        }
        sdr_tag_write(file, SDR_DEV_NAME, rcv->start_time, rcv->fmt,
            rcv->nrfch, rcv->fs, fo, IQ, bits);
    }
}

//------------------------------------------------------------------------------
//  Stop a SDR receiver.
//
//  args:
//      rcv       (I)  SDR receiver
//
//  returns:
//      none
//
void sdr_rcv_stop(sdr_rcv_t *rcv)
{
    gtime_t stop_time = utc2gpst(timeget()); // GPST
    
    for (int i = 0; i < rcv->nch; i++) {
        ch_th_stop(rcv->th[i]);
    }
    for (int i = 0; i < rcv->nch; i++) {
        sdr_thread_join(rcv->th[i]->thread);
    }
    rcv->state = 0;
    sdr_thread_join(rcv->thread);
    
    for (int i = 0; i < SDR_MAX_RFCH; i++) {
        sdr_free(rcv->rfch[i].LUT);
        sdr_free(rcv->rfch[i].LUT_Q);
        rcv->rfch[i].LUT = rcv->rfch[i].LUT_Q = NULL;
    }
    sdr_pvt_free(rcv->pvt);
    char tstr[32];
    time2str(stop_time, tstr, 1);
    sdr_log(3, "$LOG,%.3f,%s,%d,STOP %s", get_buff_ix(rcv) * SDR_CYC, "", 0,
        tstr);
    // close output streams
    for (int i = 0; i < SDR_MAX_STR; i++) {
        if (rcv->str_type[i] == SDR_STR_LOG) sdr_log_rm_str(rcv->strs[i]);
        sdr_str_close(rcv->strs[i]);
        rcv->strs[i] = NULL;
        rcv->str_type[i] = SDR_STR_NONE;
    }
    if (strstr(rcv->opt, "-TRACE")) {
        traceclose();
    }
}

// get and set LNA gain of RF frontend -----------------------------------------
int sdr_rcv_get_gain(sdr_rcv_t *rcv, int ch)
{
    if (!rcv || !rcv->state || rcv->dev != SDR_DEV_USB) return -1;
    return sdr_dev_get_gain((sdr_dev_t *)rcv->dp, ch);
}

int sdr_rcv_set_gain(sdr_rcv_t *rcv, int ch, int gain)
{
    if (!rcv || !rcv->state || rcv->dev != SDR_DEV_USB) return 0;
    return sdr_dev_set_gain((sdr_dev_t *)rcv->dp, ch, gain);
}

// get and set IF filter of RF frontend ----------------------------------------
int sdr_rcv_get_filt(sdr_rcv_t *rcv, int ch, double *bw, double *freq,
    int *order)
{
    if (!rcv || !rcv->state || rcv->dev != SDR_DEV_USB) return 0;
    return sdr_dev_get_filt((sdr_dev_t *)rcv->dp, ch, bw, freq, order);
}

int sdr_rcv_set_filt(sdr_rcv_t *rcv, int ch, double bw, double freq, int order)
{
    if (!rcv || !rcv->state || rcv->dev != SDR_DEV_USB) return 0;
    return sdr_dev_set_filt((sdr_dev_t *)rcv->dp, ch, bw, freq, order);
}

// convert absolute array CH index to relative index ----------------------------
static int ach_to_m(const sdr_rcv_t *rcv, int ach)
{
    int m = ach - rcv->nrfch;
    return (m >= 0 && m < rcv->narch) ? m : -1;
}

// refresh all array CH beam weights with current array state. caller-locked. -
static void refresh_arch_beams(sdr_rcv_t *rcv)
{
    for (int m = 0; m < rcv->narch; m++) {
        sdr_arch_t *arch = rcv->arch + m;
        if (arch->scale <= 0.0) continue;
        sdr_arch_set_beam(arch, rcv, arch->az, arch->el, arch->scale);
    }
}

// set receiver array element positions and enable flags ------------------------
int sdr_rcv_array_ant_pos(sdr_rcv_t *rcv, const double *ant_pos,
    const int *ant_ena)
{
    sdr_array_t *array = rcv ? rcv->array : NULL;
    if (!array) return 0;
    
    sdr_mutex_lock(&rcv->mtx);
    int ret = sdr_array_ant_pos(array, ant_pos, ant_ena);
    if (ret) refresh_arch_beams(rcv);
    sdr_mutex_unlock(&rcv->mtx);
    return ret;
}

// configure receiver array calibration ----------------------------------------
int sdr_rcv_array_run(sdr_rcv_t *rcv, int run)
{
    sdr_array_t *array = rcv ? rcv->array : NULL;
    if (!array) return 0;

    sdr_mutex_lock(&rcv->mtx);
    int ret = sdr_array_run(array, run);
    if (ret) refresh_arch_beams(rcv);
    sdr_mutex_unlock(&rcv->mtx);
    return ret;
}

// set receiver array calibration mode -----------------------------------------
int sdr_rcv_array_set_mode(sdr_rcv_t *rcv, int mode)
{
    sdr_array_t *array = rcv ? rcv->array : NULL;
    if (!array) return 0;

    sdr_mutex_lock(&rcv->mtx);
    int ret = sdr_array_set_mode(array, mode);
    sdr_mutex_unlock(&rcv->mtx);
    return ret;
}

// get receiver array calibration state ----------------------------------------
int sdr_rcv_array_stat(sdr_rcv_t *rcv, double *rpy, double *bias, double *rms,
    int *nep)
{
    sdr_array_t *array = rcv ? rcv->array : NULL;
    if (!array) return 0;
    
    sdr_mutex_lock(&rcv->mtx);
    int ret = sdr_array_stat(array, rpy, bias, rms, nep);
    sdr_mutex_unlock(&rcv->mtx);
    return ret;
}

// save / load receiver array calibration --------------------------------------
int sdr_rcv_array_save(sdr_rcv_t *rcv, const char *file)
{
    sdr_array_t *array = rcv ? rcv->array : NULL;
    if (!array) return 0;
    
    sdr_mutex_lock(&rcv->mtx);
    int ret = sdr_array_save(array, file);
    sdr_mutex_unlock(&rcv->mtx);
    return ret;
}

int sdr_rcv_array_load(sdr_rcv_t *rcv, const char *file)
{
    sdr_array_t *array = rcv ? rcv->array : NULL;
    if (!array) return 0;
    
    sdr_mutex_lock(&rcv->mtx);
    int ret = sdr_array_load(array, file);
    if (ret) refresh_arch_beams(rcv);
    sdr_mutex_unlock(&rcv->mtx);
    return ret;
}

// set receiver array CH beam ---------------------------------------------------
int sdr_rcv_array_set_beam(sdr_rcv_t *rcv, int ach, double az, double el)
{
    sdr_array_t *array = rcv ? rcv->array : NULL;
    if (!array) return 0;
    int m = ach_to_m(rcv, ach);
    if (m < 0) return 0;
    double scale = rcv->arch[m].scale > 0.0 ? rcv->arch[m].scale :
        1.0 / rcv->nrfch;
    
    sdr_mutex_lock(&rcv->mtx);
    sdr_arch_set_beam(rcv->arch + m, rcv, az, el, scale);
    sdr_mutex_unlock(&rcv->mtx);
    return 1;
}

// get receiver array CH beam ---------------------------------------------------
int sdr_rcv_array_get_beam(sdr_rcv_t *rcv, int ach, double *az, double *el)
{
    sdr_array_t *array = rcv ? rcv->array : NULL;
    if (!array) return 0;
    int m = ach_to_m(rcv, ach);
    if (m < 0) return 0;
    
    sdr_mutex_lock(&rcv->mtx);
    sdr_arch_get_beam(rcv->arch + m, az, el);
    sdr_mutex_unlock(&rcv->mtx);
    return 1;
}

// run one receiver array calibration epoch -------------------------------------
void sdr_rcv_array_calib(sdr_rcv_t *rcv, const obsd_t *obs, int nobs,
    const nav_t *nav, const double *rr)
{
    if (!rcv || !rcv->array) return;
    
    sdr_mutex_lock(&rcv->mtx);
    sdr_array_calib(rcv->array, obs, nobs, nav, rr);
    sdr_mutex_unlock(&rcv->mtx);
}

//------------------------------------------------------------------------------
//  Generate a new SDR receiver by Pocket SDR FE device and start receiver.
//
//  args:
//      sigs      (I)  signal types as a string array {sig1, sig2, ..., sign}
//      prns      (I)  PRN numbers as int array {prn1, prn2, ..., prnn}
//      n         (I)  number of sigs and prns
//      bus       (I)  USB bus number of SDR device (-1:any)
//      port      (I)  USB port number of SDR device (-1:any)
//      conf_file (I)  configuration file for SDR device ("": no config)
//      types     (I)  output stream types as same as sdr_rcv_start()
//      paths     (I)  output stream paths as same as sdr_rcv_start()
//      opt       (I)  receiver options (string separated by spaces)
//                     -RFCH <sig>:<ch>[{,|-}<ch>...]
//                        assign signal to specific RF CH(s)
//                     -LPF=<rfch>:<MHz>[,<rfch>:<MHz>...]
//                        enable digital LPF on RF CH(s) (two-sided BW in MHz)
//                     -ARCH=<nch>
//                        number of antenna array channels
//                     -ARRAY
//                        output RTCM3 obs per array element (station ID = CH)
//                     -SCALE=<scale>
//                        raw-to-IF LUT scale for INT8/CS8/CS16 formats
//                        (0: enable AGC, >0: fixed scale, default: 1.0)
//                     -TRACE<=level>
//                        enable debug trace level <level>
//                     -SENS=<name>[,<name>...]
//                        sensors logged as $SENS every 10 s (default: temp)
//
//  returns:
//      SDR receiver (NULL: error)
//
sdr_rcv_t *sdr_rcv_open_dev(const char **sigs, int *prns, int n, int bus,
    int port, const char *conf_file, const int *types, const char **paths,
    const char *opt)
{
    sdr_dev_t *dev;
    double fs, fo[SDR_MAX_RFCH] = {0};
    int fmt, nch, IQ[SDR_MAX_RFCH] = {0}, bits[SDR_MAX_RFCH] = {0};
    
    if (!(dev = sdr_dev_open(bus, port))) {
        return NULL;
    }
    if (*conf_file) {
        if (!sdr_conf_write(dev, conf_file, 0)) {
            sdr_dev_close(dev);
            return NULL;
        }
        sdr_sleep_msec(50);
    }
    if (!(nch = sdr_dev_get_info(dev, &fmt, &fs, fo, IQ, bits))) {
        sdr_dev_close(dev);
        return NULL;
    }
    sdr_rcv_t *rcv = sdr_rcv_new(sigs, prns, n, fmt, 0, fs, fo, IQ, bits, opt);
    if (!sdr_rcv_start(rcv, SDR_DEV_USB, (void *)dev, types, paths)) {
        sdr_dev_close(dev);
        sdr_rcv_free(rcv);
        return NULL;
    }
    return rcv;
}

//------------------------------------------------------------------------------
//  Generate a new SDR receiver by Soapy device and start receiver.
//
//  args:
//      sigs      (I)  signal types as a string array {sig1, sig2, ..., sign}
//      prns      (I)  PRN numbers as int array {prn1, prn2, ..., prnn}
//      n         (I)  number of sigs and prns
//      driver    (I)  SoapySDR driver or device specs (see sdr_sdev_open())
//      fmt       (I)  Sampling data format (CS8 or CS16)
//      rate      (I)  Sampling rate (sps)
//      fo        (I)  Carrier center frequency for each RF CH (Hz)
//                     (fo[i] <= 0: same as fo[0])
//      types     (I)  output stream types as same as sdr_rcv_start()
//      paths     (I)  output stream paths as same as sdr_rcv_start()
//      opt       (I)  receiver options (same as sdr_rcv_open_dev()) and
//                     device options (same as sdr_sdev_open())
//
//  returns:
//      SDR receiver (NULL: error)
//
sdr_rcv_t *sdr_rcv_open_sdev(const char **sigs, int *prns, int n,
    const char *driver, int fmt, double rate, const double *fo,
    const int *types, const char **paths, const char *opt)
{
    sdr_sdev_t *sdev;
    double fo_d[SDR_MAX_RFCH] = {0};
    int IQ[SDR_MAX_RFCH] = {0}, bits[SDR_MAX_RFCH] = {0};
    
    if (!(sdev = sdr_sdev_open(driver, fmt, rate, fo, opt))) {
        return NULL;
    }
    for (int i = 0; i < sdev->nch; i++) {
        fo_d[i] = (fo[i] > 0.0) ? fo[i] : fo[0];
        IQ[i] = 2;
        bits[i] = fmt == SDR_FMT_CS16 ? 16 : 8;
    }
    sdr_rcv_t *rcv = sdr_rcv_new(sigs, prns, n, fmt, sdev->nch, rate, fo_d, IQ,
        bits, opt);
    if (!sdr_rcv_start(rcv, SDR_DEV_SOAPY, (void *)sdev, types, paths)) {
        sdr_sdev_close(sdev);
        sdr_rcv_free(rcv);
        return NULL;
    }
    return rcv;
}

// open local file and start receiver ------------------------------------------
static sdr_rcv_t *rcv_open_file(const char **sigs, int *prns, int n, int fmt,
    double fs, const double *fo, const int *IQ, const int *bits, double toff,
    double tscale, const char *file, const int *types, const char **paths,
    const char *opt)
{
    FILE *fp;
    double fo_t[SDR_MAX_RFCH] = {0};
    int IQ_t[SDR_MAX_RFCH] = {0}, bits_t[SDR_MAX_RFCH];
    
    if (!(fp = fopen(file, "rb"))) {
        fprintf(stderr, "file open error: %s\n", file);
        return NULL;
    }
    // read tag file
    memcpy(fo_t, fo, sizeof(double) * SDR_MAX_RFCH);
    memcpy(IQ_t, IQ, sizeof(int) * SDR_MAX_RFCH);
    memcpy(bits_t, bits, sizeof(int) * SDR_MAX_RFCH);
    int nch = 0;
    if (sdr_tag_read(file, NULL, NULL, &fmt, &nch, &fs, fo_t, IQ_t, bits_t)
        < 0) {
        fclose(fp);
        return NULL;
    }
    if (nch <= 0) nch = num_rfch(fmt);
    int64_t off;
    if (num_rfch(fmt) == 1 && nch > 1) {
        // CH planar: seek in whole cycles to keep the RF CHs aligned
        int N = (int)(SDR_CYC * fs + 0.5);
        off = (int64_t)(toff / SDR_CYC + 0.5) * N * sample_byte(fmt) * nch;
    } else {
        off = (int64_t)(fs * toff + 0.5) * sample_byte(fmt);
    }
#if defined(WIN32)
    _fseeki64(fp, off, SEEK_SET);
#else
    fseeko(fp, (off_t)off, SEEK_SET);
#endif
    sdr_rcv_t *rcv = sdr_rcv_new(sigs, prns, n, fmt, nch, fs, fo_t, IQ_t,
        bits_t, opt);
    rcv->tscale = tscale;
    if (!sdr_rcv_start(rcv, SDR_DEV_FILE, (void *)fp, types, paths)) {
        fclose(fp);
        sdr_rcv_free(rcv);
        return NULL;
    }
    return rcv;
}

// open stream and start receiver ----------------------------------------------
static sdr_rcv_t *rcv_open_str(const char **sigs, int *prns, int n, int fmt,
    double fs, const double *fo, const int *IQ, const int *bits,
    const char *path, const int *types, const char **paths, const char *opt)
{
    stream_t *str = strnew();
    
    if (!stropen(str, STR_TCPCLI, STR_MODE_R, path)) {
        fprintf(stderr, "stream open error %s\n", path);
        strfree(str);
        return NULL;
    }
    sdr_rcv_t *rcv = sdr_rcv_new(sigs, prns, n, fmt, 0, fs, fo, IQ, bits, opt);
    if (!sdr_rcv_start(rcv, SDR_DEV_STR, (void *)str, types, paths)) {
        strclose(str);
        strfree(str);
        sdr_rcv_free(rcv);
        return NULL;
    }
    return rcv;
}

//------------------------------------------------------------------------------
//  Generate a new SDR receiver by IF data path and start receiver.
//
//  args:
//      sigs      (I)  signal types as a string array {sig1, sig2, ..., sign}
//      prns      (I)  PRN numbers as int array {prn1, prn2, ..., prnn}
//      n         (I)  number of sigs and prns
//      fmt       (I)  IF data format as same as sdr_rcv_new()
//      fs        (I)  sampling rate (sps)
//      fo        (I)  LO frequency for each RFCH (Hz)
//      IQ        (I)  sampling type for each RFCH (1:I, 2:IQ)
//      bits      (I)  number of sample bits
//      toff      (I)  time offset of IF data file (s)
//      tscale    (I)  time scale of replay IF data file
//      path      (I)  input IF data path (local file or addr:port)
//      types     (I)  output stream types as same as sdr_rcv_start()
//      paths     (I)  output stream paths as same as sdr_rcv_start()
//      opt       (I)  receiver options (same as sdr_rcv_open_dev())
//
//  returns:
//      SDR receiver (NULL: error)
//
//  notes:
//      If the tag file exists, fmt, fs, fo, IQ are obtained from the tag file.
//
sdr_rcv_t *sdr_rcv_open_file(const char **sigs, int *prns, int n, int fmt,
    double fs, const double *fo, const int *IQ, const int *bits, double toff,
    double tscale, const char *path, const int *types, const char **paths,
    const char *opt)
{
    const char *p;
    int port;
    
    if ((p = strrchr(path, ':')) && sscanf(p, ":%d", &port)) { // stream
        return rcv_open_str(sigs, prns, n, fmt, fs, fo, IQ, bits, path, types,
            paths, opt);
    } else { // local file
        return rcv_open_file(sigs, prns, n, fmt, fs, fo, IQ, bits, toff, tscale,
            path, types, paths, opt);
    }
}

//------------------------------------------------------------------------------
//  Stop and free SDR receiver opened by sdr_rcv_open_dev() or
//  sdr_rcv_open_file().
//
//  args:
//      rcv       (I)  SDR receiver
//
//  returns:
//      none
//
void sdr_rcv_close(sdr_rcv_t *rcv)
{
    if (!rcv) return;
    
    sdr_rcv_stop(rcv);
    
    if (rcv->dev == SDR_DEV_USB) {
        sdr_dev_close((sdr_dev_t *)rcv->dp);
    } else if (rcv->dev == SDR_DEV_SOAPY) {
        sdr_sdev_close((sdr_sdev_t *)rcv->dp);
    } else if (rcv->dev == SDR_DEV_FILE) {
        fclose((FILE *)rcv->dp);
    } else { // SDR_DEV_STR
        strclose((stream_t *)rcv->dp);
        strfree((stream_t *)rcv->dp);
    }
    sdr_rcv_free(rcv);
}

//------------------------------------------------------------------------------
//  Set SDR receiver options.
//
//  args:
//      opt       (I)  option string
//      value     (I)  value
//
//  returns:
//      none
//
void sdr_rcv_setopt(const char *opt, double value)
{
    extern double sdr_epoch, sdr_lag_epoch, sdr_el_mask, sdr_sp_corr, sdr_t_acq;
    extern double sdr_t_acq_ext, sdr_t_coh, sdr_thres_cn0_ext, sdr_sp_corr_mboc;
    extern double sdr_t_dll, sdr_b_dll, sdr_b_pll, sdr_b_fll_w, sdr_b_fll_n;
    extern double sdr_max_dop, sdr_thres_cn0_l, sdr_thres_cn0_u, sdr_thres_pli;
    extern double sdr_t_lock_pvt, sdr_err_cn0;
    extern int sdr_bump_jump, sdr_lost_th, sdr_acq_decim;
    if      (!strcmp(opt, "epoch"      )) sdr_epoch       = value;
    else if (!strcmp(opt, "lag_epoch"  )) sdr_lag_epoch   = value;
    else if (!strcmp(opt, "el_mask"    )) sdr_el_mask     = value;
    else if (!strcmp(opt, "t_lock_pvt" )) sdr_t_lock_pvt  = value;
    else if (!strcmp(opt, "err_cn0"    )) sdr_err_cn0     = value;
    else if (!strcmp(opt, "sp_corr"    )) sdr_sp_corr     = value;
    else if (!strcmp(opt, "sp_corr_mboc") && value >= 0.0 && value <= 1.0)
        sdr_sp_corr_mboc = value;
    else if (!strcmp(opt, "t_acq"      )) sdr_t_acq       = value;
    else if (!strcmp(opt, "acq_decim") &&
             value >= 0.0 && value <= 3.0 && value == (int)value)
        sdr_acq_decim = (int)value;
    else if (!strcmp(opt, "t_acq_ext"  ) && value > 0.0) sdr_t_acq_ext = value;
    else if (!strcmp(opt, "t_coh"      ) && value > 0.0) sdr_t_coh = value;
    else if (!strcmp(opt, "t_dll"      )) sdr_t_dll       = value;
    else if (!strcmp(opt, "b_dll"      )) sdr_b_dll       = value;
    else if (!strcmp(opt, "b_pll"      )) sdr_b_pll       = value;
    else if (!strcmp(opt, "b_fll_w"    )) sdr_b_fll_w     = value;
    else if (!strcmp(opt, "b_fll_n"    )) sdr_b_fll_n     = value;
    else if (!strcmp(opt, "max_dop"    )) sdr_max_dop     = value;
    else if (!strcmp(opt, "thres_cn0_l")) sdr_thres_cn0_l = value;
    else if (!strcmp(opt, "thres_cn0_u")) sdr_thres_cn0_u = value;
    else if (!strcmp(opt, "thres_cn0_ext") && value > 0.0)
        sdr_thres_cn0_ext = value;
    else if (!strcmp(opt, "thres_pli"  )) sdr_thres_pli   = value;
    else if (!strcmp(opt, "lost_th"    )) sdr_lost_th     = (int)value;
    else if (!strcmp(opt, "bump_jump"  )) sdr_bump_jump = (int)value;
    else if (!strcmp(opt, "max_acq"    )) sdr_max_acq     = value;
    else if (!strcmp(opt, "fast_acq"   )) sdr_fast_acq    = (int)value;
    else fprintf(stderr, "sdr_rcv_setopt error opt=%s\n", opt);
}
