//
//  Pocket SDR C Library - GNSS SDR PVT Functions
//
//  Author:
//  T.TAKASU
//
//  References:
//  [1] RINEX: The Receiver Independent Exchange Format version 3.05,
//      December 1, 2020
//
//  History:
//  2024-04-28  1.0  new
//  2024-12-30  1.1  add and update log contents
//  2026-07-17  1.2  widen pseudorange lower bound for GEO/IGSO epoch seeding
//                   add nav data consistency tests
//  2026-07-24  1.3  output NMEA and RTCM3 to multiple streams
//  2026-09-28  1.4  add receiver sync mode (unknown, coarse, fine)
//  2026-10-25  1.5  accept observation data of the channels with the TOW
//                   carried over a re-acquisition
//                   inherit the last fix position regardless of the CPU time
//  2026-11-05  1.6  resync the epoch time on a persistent common offset of the
//                   pseudoranges (e.g. IF data lost upstream of the host ring
//                   or a signal simulator restart)
//  2026-11-09  1.7  exclude the channels out of lock from the epoch seeding
//  2026-11-24  1.8  add receiver option -PVT_RFCH=<ch> to use the L1
//                   observation data of a single RF CH for PVT
//  2026-12-16  1.9  fix separated observation data entries of a satellite
//                   fix half-cycle carrier phase bias of BDS GEO B3I
//                   fix LLI not set at the first observation after re-lock
//                   apply epoch adjustments to carrier phase (issue #109)
//  2026-12-16  1.10 add system options t_lock_pvt and err_cn0 to exclude the
//                   satellites just after lock from PVT and to weight the
//                   pseudoranges by C/N0 (default: off)
//
#include "pocket_sdr.h"

// constants and macros --------------------------------------------------------
#define SDR_EPOCH      1.0      // epoch time interval (s)
#define LAG_EPOCH      0.5      // max PVT epoch lag (s)
#define EL_MASK        15.0     // elavation mask (deg)
#define MAX_NOBS       256      // max number of obs data in a epoch
#define STD_ERR        0.015    // std-dev of carrier phase noise (m)
#define FILE_NAV       ".pocket_navdata.csv" // navigation data file
#define MAXDTGLO       (86400.0*7.0) // max age of GLONASS almanac (s)
#define MIN_SAT_RESYNC 5        // min satellites with a common offset to resync
#define TOL_OFF_RESYNC 0.05     // tolerance of a common offset (s)
#define CNT_OFF_RESYNC 5        // consecutive epochs required to resync

#define ROUND(x)   (int)floor((x) + 0.5)
#define SQRT(x)    ((x) > 0.0 ? sqrt(x) : 0.0)
#define EQ(x, y)   (fabs((double)((x) - (y))) < 1e-12)

// global variable -------------------------------------------------------------
double sdr_epoch     = SDR_EPOCH;
double sdr_lag_epoch = LAG_EPOCH;
double sdr_el_mask   = EL_MASK;
double sdr_t_lock_pvt = 5.0;    // min tracking time of signals for PVT (s)
double sdr_err_cn0   = 0.0;     // pseudorange error at 44 dB-Hz for PVT (m)
static const int systems[] = {
    SYS_GPS, SYS_GLO, SYS_GAL, SYS_QZS, SYS_CMP, SYS_IRN, SYS_SBS, 0
};

// satellite ID to system ------------------------------------------------------
static int sat2sys(const char *sat)
{
    static const char *str = "GREJCIS";
    const char *p = strchr(str, sat[0]);
    return p ? systems[(int)(p - str)] : 0;
}

// system to system index ------------------------------------------------------
static int sys2idx(int sys)
{
    for (int i = 0; systems[i]; i++) {
        if (systems[i] == sys) return i;
    }
    return -1;
}

// satellite to system index ---------------------------------------------------
static int sys_idx(int sat)
{
    return sys2idx(satsys(sat, NULL));
}

// signal ID to signal code -----------------------------------------------------
static uint8_t sig2code(const char *sig)
{
    static const char *sigs[] = {
        "L1CA" , "L1S"  , "L1CB" , "L1CP" , "L1CD" , "L2CM" , "L2CL" ,
        "L5I"  , "L5Q"  , "L5SI" , "L5SQ" , "L5SIV", "L5SQV", "L6D"  ,
        "L6E"  , "G1CA" , "G2CA" , "G1OCD", "G1OCP", "G2OCP", "G3OCD",
        "G3OCP", "E1B"  , "E1C"  , "E5AI" , "E5AQ" , "E5ABQ", "E5BI" ,
        "E5BQ" , "E6B"  , "E6C"  , "B1I"  , "B1CD" , "B1CP" , "B2I"  ,
        "B2AD" , "B2AP" , "B2BI" , "B3I"  , "I1SD" , "I1SP" , "I5S"  ,
        "ISS"  , NULL
    };
    static const uint8_t codes[] = {
        CODE_L1C, CODE_L1Z, CODE_L1E, CODE_L1L, CODE_L1S, CODE_L2S, CODE_L2L,
        CODE_L5I, CODE_L5Q, CODE_L5D, CODE_L5P, CODE_L5D, CODE_L5P, CODE_L6S,
        CODE_L6E, CODE_L1C, CODE_L2C, CODE_L4A, CODE_L4B, CODE_L6B, CODE_L3I,
        CODE_L3Q, CODE_L1B, CODE_L1C, CODE_L5I, CODE_L5Q, CODE_L8Q, CODE_L7I,
        CODE_L7Q, CODE_L6B, CODE_L6C, CODE_L2I, CODE_L1D, CODE_L1P, CODE_L7I,
        CODE_L5D, CODE_L5P, CODE_L7D, CODE_L6I, CODE_L1D, CODE_L1P, CODE_L5A,
        CODE_L9A
    };
    for (int i = 0; sigs[i]; i++) {
        if (!strcmp(sig, sigs[i])) return codes[i];
    }
    return 0;
}

//------------------------------------------------------------------------------
//  Output log $CH (receiver channel information).
//
//  format:
//      $CH,time,ch,rfch,sat,sig,prn,lock,cn0,coff,dop,adr,ssync,bsync,fsync,
//          rev,srev,err_phas,err_code,tow_v,tow,week,type,nnav,nerr,nlol,nfec
//          time  receiver time (s)
//          ch    receiver channel number
//          rfch  RF channel number
//          sat   satellite ID
//          sig   signal ID
//          prn   PRN number
//          lock  lock time (s)
//          cn0   C/N0 (dB-Hz)
//          coff  code offset (ms)
//          dop   Doppler frequency (Hz)
//          adr   accumlated Doppler range (cyc)
//          ssync secondary code sync flag (0:async, 1:sync)
//          bsync symbol/bit sync flag (0:async, 1:sync)
//          fsync frame sync flag (0:async, 1:sync)
//          rev   primary code polarity (0:normal, 1:reversed)
//          srev  secondary code polarity (0:normal, 1:reversed)
//          err_phas phase error (cyc)
//          err_code code error (10^-6 s)
//          tow_v  tow valid flag (0:invalid, 1:valid, 2:ambiguity unresolved)
//          tow   time of week (ms)
//          week  week number (week)
//          type  navigation subframe or message type
//          nnav  navigation subframe/message count
//          nerr  error subframe/message count
//          nlol  loss-of-lock count
//          nfec  number of error corrected (bits)
//
static void out_log_ch(sdr_ch_t *ch)
{
    sdr_log(3, "$CH,%.3f,%d,%d,%s,%s,%d,%.3f,%.1f,%.9f,%.3f,%.3f,%d,%d,%d,%d,"
        "%d,%.3f,%.3f,%d,%d,%d,%d,%d,%d,%d,%d", ch->time, ch->no, ch->rf_ch + 1,
        ch->sat, ch->sig, ch->prn, ch->lock * ch->T, ch->cn0, ch->coff * 1e3,
        ch->fd, ch->adr, ch->trk->sec_sync != 0, ch->nav->ssync != 0,
        ch->nav->fsync != 0, ch->nav->rev, ch->trk->sec_pol == -1,
        ch->trk->err_phas, ch->trk->err_code * 1e6, ch->tow_v, ch->tow,
        ch->week, ch->nav->type, ch->nav->count[0], ch->nav->count[1], ch->lost,
        ch->nav->nerr);
}

//------------------------------------------------------------------------------
//  Output log $OBS (observation data).
//
//  format:
//      $OBS,time,year,month,day,hour,min,sec,sat,code,cn0,pr,cp,dop,lli,fcn,ch
//          time  receiver time (s)
//          year,month,day  obs data day (GPST)
//          hour,min,sec  obs data time (GPST)
//          sat   satellite ID
//          code  RINEX obs code
//          cn0   C/N0 (dB-Hz)
//          pr    pseudorange (m)
//          cp    carrier phase (cyc)
//          dop   Doppler frequency (Hz)
//          lli   loss of lock indicator
//          fcn   frequency channel number for GLONASS FDMA signals
//          ch    RF ch number for L1 data
//
static void out_log_obs(double time, const obs_t *obs, const nav_t *nav)
{
    for (int i = 0; i < obs->n; i++) {
        const obsd_t *data = obs->data + i;
        double ep[6];
        char sat[16];
        time2epoch(data->time, ep);
        satno2id(data->sat, sat);
        if (sat[0] == '1') sat[0] = 'S';
        int fcn = 0, prn;
        if (satsys(data->sat, &prn) == SYS_GLO) {
            fcn = nav->geph[prn-1].frq;
        }
        for (int j = 0; j < NFREQ + NEXOBS; j++) {
            if (!data->code[j] || data->P[j] == 0.0) continue;
            sdr_log(3, "$OBS,%.3f,%.0f,%.0f,%.0f,%.0f,%.0f,%.3f,%s,%s,%.1f,"
                "%.3f,%.3f,%.3f,%d,%d,%d", time, ep[0], ep[1], ep[2], ep[3],
                ep[4], ep[5], sat, code2obs(data->code[j]),
                data->SNR[j] * SNR_UNIT, data->P[j], data->L[j], data->D[j],
                data->LLI[j], fcn, data->rcv);
        }
    }
}

//------------------------------------------------------------------------------
//  Output log $POS (position solution).
//
//  format:
//      $POS,time,year,month,day,hour,min,sec,lat,lon,hgt,Q,ns,stdn,stde,stdu,
//        dtr
//          time  receiver time (s)
//          year,month,day  solution day (GPST)
//          hour,min,sec  solution time (GPST)
//          lat   solution latitude (deg, +:north, -:south)
//          lon   solution longitude (deg, +:east, -:west)
//          hgt   solution ellipsoidal height (m)
//          Q     quality flag (=5: single)
//          ns    number of valid satellites
//          stdn  solution standard deviation north (m)
//          stde  solution standard deviation east (m)
//          stdu  solution standard deviation up (m)
//          dtr   receiver clock bias (s)
//
static void out_log_pos(double time, const sol_t *sol, int nsat)
{
    double ep[6], pos[3], P[9], Q[9];
    time2epoch(timeadd(sol->time, sol->dtr[0]), ep);
    ecef2pos(sol->rr, pos);
    P[0] = sol->qr[0];
    P[4] = sol->qr[1];
    P[8] = sol->qr[2];
    P[1] = P[3] = sol->qr[3];
    P[5] = P[7] = sol->qr[4];
    P[2] = P[6] = sol->qr[5];
    covenu(pos, P, Q);
    sdr_log(3, "$POS,%.3f,%.0f,%.0f,%.0f,%.0f,%.0f,%.3f,%.9f,%.9f,%.3f,%d,%d,"
        "%.3f,%.3f,%.3f,%.9f", time, ep[0], ep[1], ep[2], ep[3], ep[4], ep[5],
        pos[0] * R2D, pos[1] * R2D, pos[2], 5, sol->ns, SQRT(Q[4]), SQRT(Q[0]),
        SQRT(Q[8]), sol->dtr[0]);
}

//------------------------------------------------------------------------------
//  Output log $ATT (attitude solution).
//
//  format:
//      $ATT,time,year,month,day,hour,min,sec,roll,pitch,yaw,nobs,bias1,bias2,
//          bias3,bias4,bias5,bias6,bias7,bias8
//          time  receiver time (s)
//          year,month,day  solution day (GPST)
//          hour,min,sec  solution time (GPST)
//          roll  roll angle (deg)
//          pitch pitch angle (deg)
//          yaw   yaw angle (deg)
//          nobs  number of obs data
//          bias1 hardware bias RFCH 1 (ns)
//          bias2 hardware bias RFCH 2 (ns)
//          ...
//          bias8 hardware bias RFCH 8 (ns)
//
#if 0
static void out_log_att(double time, const sdr_att_t *att)
{
    double ep[6];
    time2epoch(att->time, ep);
    sdr_log(3, "$ATT,%.3f,%.0f,%.0f,%.0f,%.0f,%.0f,%.3f,%.3f,%.3f,%.3f,%d,%.3f,"
        "%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f", time, ep[0], ep[1], ep[2], ep[3],
        ep[4], ep[5], att->roll * R2D, att->pitch * R2D, att->yaw * R2D,
        att->pitch * R2D, att->nobs, att->bias[0] * CLIGHT / 1e9,
        att->bias[1] * CLIGHT / 1e9, att->bias[2] * CLIGHT / 1e9,
        att->bias[3] * CLIGHT / 1e9, att->bias[4] * CLIGHT / 1e9,
        att->bias[5] * CLIGHT / 1e9, att->bias[6] * CLIGHT / 1e9,
        att->bias[7] * CLIGHT / 1e9);
}
#endif

//------------------------------------------------------------------------------
//  Output log $SAT (satellite information).
//
//  format:
//      $SAT,time,year,month,day,hour,min,sec,sat,pvt,obs,cn0,az,el,res
//          time  receiver time (s)
//          year,month,day  solution day (GPST)
//          hour,min,sec  solution time (GPST)
//          sat   satellite ID
//          pvt   PVT status (0: not used, 1: used)
//          obs   L1 obs data status (0: not available, 1: available)
//          cn0   L1 signal C/N0 (dB-Hz)
//          az    azimuth angle (deg)
//          el    elavation angle (deg)
//          res   L1 pseudorange residual (m)
//
static void out_log_sat(double time, int sat, const sol_t *sol,
    const ssat_t *ssat)
{
    double ep[6];
    char str[16];
    time2epoch(timeadd(sol->time, sol->dtr[0]), ep);
    satno2id(sat, str);
    if (str[0] == '1') str[0] = 'S';
    sdr_log(3, "$SAT,%.3f,%.0f,%.0f,%.0f,%.0f,%.0f,%.3f,%s,%d,%d,%.1f,%.1f,"
        "%.1f,%.3f", time, ep[0], ep[1], ep[2], ep[3], ep[4], ep[5], str,
        ssat->vs, ssat->snr[0] > 0, ssat->snr[0] * SNR_UNIT,
        ssat->azel[0] * R2D, ssat->azel[1] * R2D, ssat->resp[0]);
}

//------------------------------------------------------------------------------
//  Output log $EPH (decoded ephemeris).
//
//  format:
//      $EPH,time,sat,sig,IODE,IODC,SVA,SVH,Toe,Toc,Ttr,A,e,i0,OMEGA0,omega,M0,
//        delta-n,OMEGAdot,Idot,Crc,Crs,Cuc,Cus,Cic,Cis,Toes,Fit,Af0,Af1,Af2,
//        TGD,code,flag (GPS,Galileo,QZSS,BeiDou,NavIC)
//      ...,type,Adot,ndot,Top,WNop,sattype,SISMAI,integ,SVA-NED0,
//        SVA-NED1,SVA-NED2,TGD1,...,TGD5,ISC0,...,ISC5 (appended for
//        CNAV, CNV1, CNV2 and CNV3)
//      $EPH,time,sat,sig,tb,fcn,SVH,SVA,age,Toe,Tof,pos-x,pos-y,pos-z,vel-x,
//        vel-y,vel-z,acc-x,acc-y,acc-z,tau-n,gamma-n,delta-tau-n (GLONASS)
//      
//          time  receiver time (s)
//          sat   satellite ID
//          sig   signal ID
//          ...   ephemeris parameters
//
static void out_log_eph(double time, const char *sat, const char *sig,
    const void *p)
{
    char buff[2048];
    
    if (sat[0] != 'R') {
        const eph_t *eph = (const eph_t *)p;
        int n = snprintf(buff, sizeof(buff),
            "%d,%d,%d,%d,%d,%d,%d,%.14E,%.14E,%.14E,%.14E,%.14E,%.14E,%.14E,"
            "%.14E,%.14E,%.14E,%.14E,%.14E,%.14E,%.14E,%.14E,%.14E,%.14E,"
            "%.14E,%.14E,%.14E,%.14E,%d,%d", eph->iode,
            eph->iodc, eph->sva, eph->svh, (int)eph->toe.time, (int)eph->toc.time,
            (int)eph->ttr.time, eph->A, eph->e, eph->i0, eph->OMG0, eph->omg,
            eph->M0, eph->deln, eph->OMGd, eph->idot, eph->crc, eph->crs,
            eph->cuc, eph->cus, eph->cic, eph->cis, eph->toes, eph->fit,
            eph->f0, eph->f1, eph->f2, eph->tgd[0], eph->code, eph->flag);
        
        if (eph->type != NAVT_LNAV) { // CNAV, CNV1, CNV2 or CNV3
            snprintf(buff + n, sizeof(buff) - n, ",%d,%.14E,%.14E,"
                "%.14E,%d,%d,%d,%d,%d,%d,%d,%.14E,%.14E,%.14E,%.14E,"
                "%.14E,%.14E,%.14E,%.14E,%.14E,%.14E,%.14E", eph->type,
                eph->Adot, eph->ndot, eph->top, eph->wnop, eph->sattype,
                eph->sismai, eph->integ, eph->sva_ned[0], eph->sva_ned[1],
                eph->sva_ned[2], eph->tgd[1], eph->tgd[2], eph->tgd[3],
                eph->tgd[4], eph->tgd[5], eph->isc[0], eph->isc[1],
                eph->isc[2], eph->isc[3], eph->isc[4], eph->isc[5]);
        }
    } else {
        const geph_t *geph = (const geph_t *)p;
        snprintf(buff, sizeof(buff), "%d,%d,%d,%d,%d,%d,%d,%.14E,%.14E,%.14E,"
            "%.14E,%.14E,%.14E,%.14E,%.14E,%.14E,%.14E,%.14E,%.14E", geph->iode,
            geph->frq, geph->svh, geph->sva, geph->age, (int)geph->toe.time,
            (int)geph->tof.time, geph->pos[0], geph->pos[1], geph->pos[2],
            geph->vel[0], geph->vel[1], geph->vel[2], geph->acc[0], geph->acc[1],
            geph->acc[2], geph->taun, geph->gamn,geph->dtaun);
    }
    sdr_log(3, "$EPH,%.3f,%s,%s,%s", time, sat, sig, buff);
}

//------------------------------------------------------------------------------
//  Output log $ALM (decoded almanac).
//
//  format:
//      $ALM,time,sat,sig,svh,week,A,e,i0,OMG0,omg,M0,OMGd,toas,f0,f1
//      (GPS,Galileo,QZSS,BeiDou)
//          time   receiver time (s)
//          sat    satellite ID
//          sig    signal ID
//          svh    SV health (0=ok)
//          week   almanac week
//          A      semi-major axis (m)
//          e      eccentricity
//          i0     inclination (rad)
//          OMG0   RAAN (rad)
//          omg    arg of perigee (rad)
//          M0     mean motion (rad)
//          OMGd   RAAN rate (rad/s)
//          toas   toa (s)
//          f0,f1  clock bias/drift
//     $ALM,time,sat,sig,svh,taun,lambda,di,eps,omg,tlambda,dT,dTd,frq
//     (GLONASS)
//          time   receiver time (s)
//          sat    satellite ID
//          sig    signal ID
//          svh    SV health (0=ok)
//          taun   clock correction (s)
//          lambda ascending node longitude (rad)
//          di     inclination correction (rad)
//          eps    eccentricity
//          omg    arg of perigee (rad)
//          tlambda ascending node time (s)
//          dT,dTd period correction (s/orbit,s/orbit^2)
//          frq    frequency channel number
//
static void out_log_alm(double time, const char *sig, const alm_t *alm)
{
    char id[8];

    if (alm->sat <= 0) return;
    satno2id(alm->sat, id);
    if (id[0] == 'R') { // GLONASS (modified Keplerian almanac)
        sdr_log(3, "$ALM,%.3f,%s,%s,%d,%.10E,%.10E,%.10E,%.10E,%.10E,%.10E,"
            "%.10E,%.10E,%d", time, id, sig, alm->svh, alm->glo.taun,
            alm->glo.lambda, alm->glo.di, alm->glo.eps, alm->glo.omg,
            alm->glo.tlambda, alm->glo.dT, alm->glo.dTd, alm->glo.frq);
    } else {
        sdr_log(3, "$ALM,%.3f,%s,%s,%d,%d,%.10E,%.10E,%.10E,%.10E,%.10E,%.10E,"
            "%.10E,%.10E,%.10E,%.10E", time, id, sig, alm->svh, alm->week,
            alm->A, alm->e, alm->i0, alm->OMG0, alm->omg, alm->M0, alm->OMGd,
            alm->toas, alm->f0, alm->f1);
    }
}

// output all valid almanac of a satellite system ------------------------------
static void out_log_alm_sys(double time, const char *sig, const nav_t *nav,
    int sys)
{
    int sat, prn;

    for (sat = 1; sat <= MAXSAT; sat++) {
        if (satsys(sat, &prn) != sys) continue;
        if (nav->alm[sat-1].sat == sat) out_log_alm(time, sig, nav->alm + sat - 1);
    }
}

// test output stream of a type enabled -----------------------------------------
static int str_ena(const sdr_rcv_t *rcv, int type)
{
    for (int i = 0; i < SDR_MAX_STR; i++) {
        if (rcv->strs[i] && rcv->str_type[i] == type) return 1;
    }
    return 0;
}

// output NMEA RMC, GGA, GSA and GSV -------------------------------------------
static void out_nmea(const sol_t *sol, const ssat_t *ssat, sdr_rcv_t *rcv)
{
    uint8_t buff[4096];
    int n = 0;
    if (!str_ena(rcv, SDR_STR_NMEA)) return;
    n += outnmea_rmc(buff + n, sol);
    n += outnmea_gga(buff + n, sol);
    n += outnmea_gsa(buff + n, sol, ssat);
    n += outnmea_gsv(buff + n, sol, ssat);
    sdr_rcv_write_str(rcv, SDR_STR_NMEA, buff, n);
}

// count number of signals -----------------------------------------------------
//   rcv_no: RF CH filter (0: all)
static int num_sigs(int idx, const obs_t *obs, int rcv_no)
{
    int nsig = 0, mask[MAXCODE] = {0};
    
    for (int i = 0; i < obs->n; i++) {
        obsd_t *data = obs->data + i;
        if (sys_idx(data->sat) != idx) continue;
        if (rcv_no > 0 && data->rcv != rcv_no) continue;
        for (int j = 0; j < NFREQ + NEXOBS; j++) {
            if (!data->code[j] || mask[data->code[j]-1]) continue;
            mask[data->code[j]-1] = 1;
            nsig++;
        }
    }
    return nsig;
}

// output RTCM3 MSM messages for a single RF CH (rcv_no = 0: all CHs merged) ---
static void out_rtcm3_msm(rtcm_t *rtcm, const obs_t *obs, sdr_rcv_t *rcv,
    int rcv_no)
{
    // RTCM3 MSM message types
    static const int msgs[] = {1077, 1087, 1097, 1117, 1127, 1137, 1107, 0};
    int nsig[7] = {0}, idx_tail = -1;
    
    for (int i = 0; msgs[i]; i++) {
        if ((nsig[i] = num_sigs(i, obs, rcv_no))) idx_tail = i;
    }
    if (idx_tail < 0) return;
    
    rtcm->staid = rcv_no; // 0:all,1-:rcv_no
    
    for (int i = 0; msgs[i]; i++) {
        if (!nsig[i]) continue;
        rtcm->obs.n = 0;
        for (int j = 0; j < obs->n; j++) {
            obsd_t *data = obs->data + j;
            if (sys_idx(data->sat) != i) continue;
            if (rcv_no > 0 && data->rcv != rcv_no) continue;
            
            // separate messages if nsat x nsig > 64
            if ((rtcm->obs.n + 1) * nsig[i] > 64) {
                if (gen_rtcm3(rtcm, msgs[i], 0, 1)) {
                    sdr_rcv_write_str(rcv, SDR_STR_RTCM3, rtcm->buff,
                        rtcm->nbyte);
                }
                rtcm->obs.n = 0;
            }
            rtcm->obs.data[rtcm->obs.n++] = *data;
        }
        if (rtcm->obs.n > 0 && gen_rtcm3(rtcm, msgs[i], 0, i < idx_tail)) {
            sdr_rcv_write_str(rcv, SDR_STR_RTCM3, rtcm->buff, rtcm->nbyte);
        }
    }
}

// output RTCM3 observation data -----------------------------------------------
static void out_rtcm3_obs(rtcm_t *rtcm, const obs_t *obs, sdr_rcv_t *rcv)
{
    if (!str_ena(rcv, SDR_STR_RTCM3) || obs->n <= 0) return;
    
    rtcm->time = obs->data[0].time;
    
    if (strstr(rcv->opt, "-ARRAY")) { // set staid by RF CH number
        int nch = rcv->nrfch + rcv->narch;
        for (int rcv_no = 1; rcv_no <= nch; rcv_no++) {
            out_rtcm3_msm(rtcm, obs, rcv, rcv_no);
        }
    } else {
        out_rtcm3_msm(rtcm, obs, rcv, 0);
    }
}

// output RTCM3 navigation data ------------------------------------------------
static void out_rtcm3_nav(rtcm_t *rtcm, int sat, int type, const nav_t *nav,
    sdr_rcv_t *rcv)
{
    // RTCM3 navigation message types
    static const int msgs[] = {1019, 1020, 1046, 1044, 1042, 1041, 0, 0};
    int prn, sys = satsys(sat, &prn), idx = sys_idx(sat);
    
    if (!str_ena(rcv, SDR_STR_RTCM3) || idx < 0 || !msgs[idx]) return;
    if (sys == SYS_GLO) {
        rtcm->nav.geph[prn-1] = nav->geph[prn-1];
    } else {
        rtcm->nav.eph[MAXSAT*type+sat-1] = nav->eph[MAXSAT*type+sat-1];
    }
    rtcm->ephsat = sat;
    int msg = (sys == SYS_GAL && type == 1) ? 1045 : msgs[idx];
    if (gen_rtcm3(rtcm, msg, 0, 0)) {
        sdr_rcv_write_str(rcv, SDR_STR_RTCM3, rtcm->buff, rtcm->nbyte);
    }
}

// set observation data index --------------------------------------------------
static void set_obs_idx(sdr_rcv_t *rcv)
{
    int codes[7][NFREQ+NEXOBS] = {{0}};
    
    for (int i = 0; i < rcv->nch; i++) {
        sdr_ch_t *ch = rcv->th[i]->ch;
        int sys = sat2sys(ch->sat), code = sig2code(ch->sig);
        int j = sys2idx(sys), k = code2idx(sys, code);
        if (j < 0 || k < 0 || codes[j][k] == code) continue;
        if (codes[j][k] == 0) {
            codes[j][k] = code;
            continue;
        }
        for (k = NFREQ; k < NFREQ + NEXOBS; k++) {
            if (codes[j][k] == code) break;
            if (codes[j][k] == 0) {
                codes[j][k] = code;
                break;
            }
        }
    }
    for (int i = 0; i < rcv->nch; i++) {
        sdr_ch_t *ch = rcv->th[i]->ch;
        int sys = sat2sys(ch->sat), code = sig2code(ch->sig);
        int j = sys2idx(sys);
        if (j < 0) continue;
        for (int k = 0; k < NFREQ + NEXOBS; k++) {
            if (codes[j][k] != code) continue;
            ch->obs_idx = k;
            break;
        }
        if (sys == SYS_QZS && !strcmp(ch->sig, "L1CB")) {
            ch->obs_idx = 0; // L1C/A and L1C/B exclusive
        }
    }
}

// save nav data + almanac + last fix to file -----------------------------------
static void save_navdata(const char *file, const nav_t *nav,
    const sdr_pvt_t *pvt)
{
    FILE *fp;
    char id[8];
    int sat, prn;

    savenav(file, nav); // eph/geph/IONUTC (overwrites with "w")

    if (!(fp = fopen(file, "a"))) return; // append ALM and POS

    // almanac (all systems)
    for (sat = 1; sat <= MAXSAT; sat++) {
        if (nav->alm[sat-1].sat != sat) continue;
        satno2id(sat, id);
        if (id[0] == 'R') { // GLONASS
            fprintf(fp, "ALM,%s,%d,%.14E,%.14E,%.14E,%.14E,%.14E,%.14E,"
                "%.14E,%.14E,%d\n", id, nav->alm[sat-1].svh,
                nav->alm[sat-1].glo.taun, nav->alm[sat-1].glo.lambda,
                nav->alm[sat-1].glo.di,   nav->alm[sat-1].glo.eps,
                nav->alm[sat-1].glo.omg,  nav->alm[sat-1].glo.tlambda,
                nav->alm[sat-1].glo.dT,   nav->alm[sat-1].glo.dTd,
                nav->alm[sat-1].glo.frq);
        } else {
            if (satsys(sat, &prn) == SYS_SBS) continue;
            fprintf(fp, "ALM,%s,%d,%d,%.14E,%.14E,%.14E,%.14E,%.14E,%.14E,"
                "%.14E,%.14E,%.14E,%.14E\n", id, nav->alm[sat-1].svh,
                nav->alm[sat-1].week, nav->alm[sat-1].A,
                nav->alm[sat-1].e,    nav->alm[sat-1].i0,
                nav->alm[sat-1].OMG0, nav->alm[sat-1].omg,
                nav->alm[sat-1].M0,   nav->alm[sat-1].OMGd,
                nav->alm[sat-1].toas, nav->alm[sat-1].f0,
                nav->alm[sat-1].f1);
        }
    }
    // last fix position
    if (pvt->last_valid) {
        fprintf(fp, "POS,%ld,%.9f,%.4f,%.4f,%.4f,%.14E,%.14E\n",
            (long)pvt->last_time.time, pvt->last_time.sec,
            pvt->last_rr[0], pvt->last_rr[1], pvt->last_rr[2],
            pvt->last_dtr, pvt->last_dtrd);
    }
    fclose(fp);
}

// resolve almanac week from current CPU time ----------------------------------
static int resolve_alm_week(double toas)
{
    int week;
    double tow = time2gpst(utc2gpst(timeget()), &week);

    if      (toas < tow - 302400.0) week++;
    else if (toas > tow + 302400.0) week--;
    return week;
}

// test almanac week consistency with current CPU time -------------------------
static int valid_alm_week(int week)
{
    int w;
    (void)time2gpst(utc2gpst(timeget()), &w);
    return week > 0 && abs(week - w) <= 128;
}

// normalize GLONASS frequency channel number ---------------------------------
static int norm_glo_fcn(int fcn)
{
    return fcn > 15 ? fcn - 32 : fcn;
}

// load nav data + almanac + last fix from file ---------------------------------
static void load_navdata(const char *file, nav_t *nav, sdr_pvt_t *pvt)
{
    FILE *fp;
    char buff[4096], id[16];
    int sat, svh, week, frq;
    
    readnav(file, nav); // eph/geph/IONUTC
    
    if (!(fp = fopen(file, "r"))) return;
    
    while (fgets(buff, sizeof(buff), fp)) {
        if (!strncmp(buff, "ALM,", 4)) {
            if (sscanf(buff + 4, "%15[^,]", id) < 1) continue;
            if (!(sat = satid2no(id))) continue;
            if (sat < 1 || sat > MAXSAT) continue;
            nav->alm[sat-1].sat = sat;
            if (id[0] == 'R') { // GLONASS
                sscanf(buff + 4, "%*[^,],%d,%lf,%lf,%lf,%lf,%lf,%lf,%lf,%lf,%d",
                    &svh,
                    &nav->alm[sat-1].glo.taun,   &nav->alm[sat-1].glo.lambda,
                    &nav->alm[sat-1].glo.di,      &nav->alm[sat-1].glo.eps,
                    &nav->alm[sat-1].glo.omg,     &nav->alm[sat-1].glo.tlambda,
                    &nav->alm[sat-1].glo.dT,      &nav->alm[sat-1].glo.dTd,
                    &frq);
                nav->alm[sat-1].svh     = svh;
                nav->alm[sat-1].glo.frq = norm_glo_fcn(frq);
            } else {
                sscanf(buff + 4, "%*[^,],%d,%d,%lf,%lf,%lf,%lf,%lf,%lf,%lf,%lf,%lf,%lf",
                    &svh, &week,
                    &nav->alm[sat-1].A,    &nav->alm[sat-1].e,
                    &nav->alm[sat-1].i0,   &nav->alm[sat-1].OMG0,
                    &nav->alm[sat-1].omg,  &nav->alm[sat-1].M0,
                    &nav->alm[sat-1].OMGd, &nav->alm[sat-1].toas,
                    &nav->alm[sat-1].f0,   &nav->alm[sat-1].f1);
                nav->alm[sat-1].svh  = svh;
                nav->alm[sat-1].week = valid_alm_week(week) ? week :
                    resolve_alm_week(nav->alm[sat-1].toas);
                nav->alm[sat-1].toa = gpst2time(nav->alm[sat-1].week,
                    nav->alm[sat-1].toas);
            }
        } else if (!strncmp(buff, "POS,", 4)) {
            long t;
            double sec, rr[3], dtr, dtrd;
            gtime_t time;
            // inherit the last fix regardless of the CPU time: the signal time
            // of a GNSS simulator or a replayed IF data is not the CPU time
            if (sscanf(buff + 4, "%ld,%lf,%lf,%lf,%lf,%lf,%lf", &t, &sec,
                rr, rr+1, rr+2, &dtr, &dtrd) == 7) {
                time.time = t;
                time.sec  = sec;
                pvt->last_time  = time;
                pvt->last_rr[0] = rr[0];
                pvt->last_rr[1] = rr[1];
                pvt->last_rr[2] = rr[2];
                pvt->last_dtr   = dtr;
                pvt->last_dtrd  = dtrd;
                pvt->last_valid = 1;
            }
        }
    }
    fclose(fp);
}

//------------------------------------------------------------------------------
//  Generate a new SDR PVT.
//
//  args:
//      rcv      (I)  SDR receiver
//
//  returns:
//      SDR PVT (NULL: error)
//
sdr_pvt_t *sdr_pvt_new(sdr_rcv_t *rcv)
{
    sdr_pvt_t *pvt = (sdr_pvt_t *)sdr_malloc(sizeof(sdr_pvt_t));
    pvt->obs = (obs_t *)sdr_malloc(sizeof(obs_t));
    pvt->obs->data = (obsd_t *)sdr_malloc(sizeof(obsd_t) * MAX_NOBS);
    pvt->obs->nmax = MAX_NOBS;
    pvt->nav = (nav_t *)sdr_malloc(sizeof(nav_t));
    pvt->nav->eph = (eph_t *)sdr_malloc(sizeof(eph_t) * MAXSAT * NSETEPH);
    pvt->nav->n = pvt->nav->nmax = MAXSAT * NSETEPH;
    pvt->nav->geph = (geph_t *)sdr_malloc(sizeof(geph_t) * MAXPRNGLO);
    pvt->nav->ng = pvt->nav->ngmax = MAXPRNGLO;
    pvt->nav->seph = (seph_t *)sdr_malloc(sizeof(seph_t) * NSATSBS * 2);
    pvt->nav->ns = pvt->nav->nsmax = NSATSBS * 2;
    pvt->nav->alm = (alm_t *)sdr_malloc(sizeof(alm_t) * MAXSAT);
    pvt->nav->na = pvt->nav->namax = MAXSAT;
    pvt->sol = (sol_t *)sdr_malloc(sizeof(sol_t));
    pvt->ssat = (ssat_t *)sdr_malloc(sizeof(ssat_t) * MAXSAT);
    pvt->toff = (double *)sdr_malloc(sizeof(double) * MAX_NOBS);
    pvt->tsat = (int *)sdr_malloc(sizeof(int) * MAX_NOBS);
    pvt->tlock = (double *)sdr_malloc(sizeof(double) * MAXSAT * SDR_MAX_BUFF);
    pvt->rtcm = (rtcm_t *)sdr_malloc(sizeof(rtcm_t));
    init_rtcm(pvt->rtcm);
    set_obs_idx(rcv);
    pvt->rcv = rcv;
    sdr_mutex_init(&pvt->mtx);
    load_navdata(FILE_NAV, pvt->nav, pvt); // load nav + almanac + last fix
    return pvt;
}

//------------------------------------------------------------------------------
//  Free a SDR PVT.
//
//  args:
//      pvt      (I)  SDR PVT generated by sdr_pvt_new()
//
//  returns:
//      none
//
void sdr_pvt_free(sdr_pvt_t *pvt)
{
    if (!pvt) return;
    save_navdata(FILE_NAV, pvt->nav, pvt); // save nav + almanac + last fix
    sdr_free(pvt->obs->data);
    sdr_free(pvt->obs);
    sdr_free(pvt->nav->eph);
    sdr_free(pvt->nav->geph);
    sdr_free(pvt->nav->seph);
    sdr_free(pvt->nav->alm);
    sdr_free(pvt->nav);
    sdr_free(pvt->sol);
    sdr_free(pvt->ssat);
    sdr_free(pvt->toff);
    sdr_free(pvt->tsat);
    sdr_free(pvt->tlock);
    free_rtcm(pvt->rtcm);
    sdr_free(pvt->rtcm);
    sdr_free(pvt);
}

// set receiver sync mode ------------------------------------------------------
static void set_sync(sdr_pvt_t *pvt, int sync, double time, const char *sig,
    int prn)
{
    static const char *str[] = {"UNKNOWN", "COARSE", "FINE"};
    
    if (pvt->sync == sync) return;
    pvt->sync = sync;
    sdr_log(3, "$LOG,%.3f,%s,%d,RECEIVER SYNC %s", time, sig, prn, str[sync]);
}

// initialize epoch time and cycle ---------------------------------------------
static void init_epoch(sdr_pvt_t *pvt, int64_t ix, sdr_ch_t *ch)
{
    // a channel out of lock holds a frozen stale TOW and a TOW carried over
    // a re-acquisition follows the receiver sample clock: neither can seed
    // the epoch after a resync caused by a time slip
    if (ch->state != SDR_STATE_LOCK || !ch->week || ch->tow_pred) return;

    // a wrong week is baked into pvt->time and never revised, so seed the epoch
    // only from a week corroborated by another channel or by a repeated decode
    if (ch->nav->week_n < 2 && (pvt->week_c != ch->week || pvt->ch_c == ch->no)) {
        pvt->week_c = ch->week;
        pvt->ch_c = ch->no;
        return;
    }
    double tow = floor(ch->tow * 1e-3 / sdr_epoch) * sdr_epoch + sdr_epoch;
    pvt->time = gpst2time(ch->week, tow);
    pvt->ix = ix + ROUND((tow - ch->tow * 1e-3 - 0.07) / SDR_CYC);
    pvt->ix = (pvt->ix / 20) * 20; // round by 20 ms
    set_sync(pvt, SDR_SYNC_COARSE, ch->time, ch->sig, ch->prn);
}

// generate pseudorange --------------------------------------------------------
static double gen_prng(sdr_pvt_t *pvt, const sdr_ch_t *ch)
{
    int week;
    double tau = 0.0, tow = time2gpst(pvt->time, &week);

    if (ch->week > 0) {
        // wrap the TOW difference instead of using ch->week: the epoch and the
        // channel TOW straddle the end of week for a moment at the rollover
        tau = tow - ch->tow * 1e-3;
        if (tau > 302400.0) tau -= 86400.0 * 7;
        else if (tau < -302400.0) tau += 86400.0 * 7;
        tau += ch->coff;
    } else if (ch->tow_v == 2) { // resolve 100 ms ambiguity (0.05 <= tau < 0.15)
        tau = tow - ch->tow * 1e-3 + ch->coff + ch->nav->coff;
        tau -= floor(tau / 0.1) * 0.1;
        if (tau < 0.05) tau += 0.1;
    } else {
        return 0.0;
    }
    // reject invalid pseudorange (the lower bound allows the common epoch
    // offset when a GEO/IGSO satellite seeds init_epoch with the 0.07 s MEO
    // nominal - a receiver clock bias absorbed by the PVT solution)
    if (tau < -0.02 || tau > 0.167) {
        // save the offset to detect a common time offset of the epoch,
        // excluding a TOW carried over a re-acquisition which follows the
        // slipped receiver sample clock
        int sat;
        if (ch->week > 0 && !ch->tow_pred && pvt->ntoff < MAX_NOBS &&
            (sat = satid2no(ch->sat))) {
            pvt->toff[pvt->ntoff] = tau;
            pvt->tsat[pvt->ntoff++] = sat;
        }
        sdr_log(3, "$LOG,%.3f,%s,%s,%d,PSEUDORANGE OUT OF RANGE (%.6f)",
            ch->time, ch->sat, ch->sig, ch->prn, tau);
        return 0.0;
    }
    // for debug
    trace(3, "%s %-5s %3d %4d %10.3f %10.3f %12.9f %12.9f\n", ch->sat, ch->sig,
        ch->prn, ch->week, tow, ch->tow * 1e-3, ch->coff, tau);
    
    return CLIGHT * (tau + 0.5 * ch->T * ch->fd / ch->fc);
}

// generate carrier-phase ------------------------------------------------------
static double gen_cphas(const sdr_pvt_t *pvt, const sdr_ch_t *ch)
{
    // apply epoch adjustments as to pseudorange (20 ms = integer cycles)
    double L = -ch->adr - floor(0.02 * ch->fc + 0.5) * (pvt->n_adj - ch->n_adj);
    
    L += (ch->nav->rev ? 0.5 : 0.0) + (ch->trk->sec_pol == 1 ? 0.5 : 0.0);
    
    // phase alignment ([1] Table A23)
    if (!strcmp(ch->sig, "L1CD") || !strcmp(ch->sig, "L1CP")) {
        L += 0.25; // + 1/4 cyc
    } else if (!strcmp(ch->sig, "L5Q") || !strcmp(ch->sig, "L5SQ") ||
        !strcmp(ch->sig, "L5SQV")) {
        L -= 0.25; // - 1/4 cyc
    } else if (!strcmp(ch->sig, "G3OCP") || !strcmp(ch->sig, "E5AQ") ||
        !strcmp(ch->sig, "E5ABQ") || !strcmp(ch->sig, "E5BQ") ||
        !strcmp(ch->sig, "B1CP") ||
        !strcmp(ch->sig, "B2AP")) {
        L += 0.25; // + 1/4 cyc
    } else if (!strcmp(ch->sig, "L2CM")) {
        L += (ch->sat[0] == 'J') ? 0.0 : -0.25; // 0 cyc (QZSS), -1/4 cyc (GPS)
    } else if ((!strcmp(ch->sig, "B1I") || !strcmp(ch->sig, "B2I") ||
        !strcmp(ch->sig, "B3I")) && (ch->prn <= 5 || ch->prn >= 59)) {
        L += 0.5;
    }
    return L;
}

// update observation data -----------------------------------------------------
static void update_obs(sdr_pvt_t *pvt, sdr_ch_t *ch)
{
    gtime_t time = pvt->time;
    obs_t *obs = pvt->obs;
    uint8_t code = sig2code(ch->sig);
    double P = gen_prng(pvt, ch);
    int i, idx = ch->obs_idx, sat;

    if (strstr(ch->sat, "R-") || strstr(ch->sat, "R+")) return;
    if (P <= 0.0 || idx < 0 || !(sat = satid2no(ch->sat))) return;
    
    for (i = 0; i < obs->n; i++) {
        if (sat == obs->data[i].sat && (idx != 0 || !obs->data[i].rcv ||
            obs->data[i].rcv == ch->rf_ch + 1)) break;
    }
    if (i >= obs->n) {
        if (i >= obs->nmax) return;
        memset(obs->data + i, 0, sizeof(obsd_t));
        obs->data[i].time = time;
        obs->data[i].sat = sat;
        obs->n++;
    }
    if (idx == 0) {
        obs->data[i].rcv = ch->rf_ch + 1;
        pvt->tlock[(sat-1)*SDR_MAX_BUFF+ch->rf_ch] = ch->lock * ch->T;
    }
    if (ch->slip) ch->n_adj = pvt->n_adj;
    obs->data[i].code[idx] = code;
    obs->data[i].P[idx] = P;
    obs->data[i].L[idx] = gen_cphas(pvt, ch);
    obs->data[i].D[idx] = (float)ch->fd;
    double snr = ch->cn0 / SNR_UNIT + 0.5;
    obs->data[i].SNR[idx] = (uint16_t)fmin(UINT16_MAX, fmax(0.0, snr));
    if (ch->slip || ch->lock * ch->T <= 2.0 || fabs(ch->trk->err_phas) > 0.25) {
        obs->data[i].LLI[idx] |= 1; // PLL unlock
    }
    ch->slip = 0;
    if (ch->nav->fsync <= 0 && ch->trk->sec_sync <= 0) {
        obs->data[i].LLI[idx] |= 2; // half-cyc-amb unknown
    }
}

//------------------------------------------------------------------------------
//  Update observation data.
//
//  args:
//      pvt      (IO) SDR PVT
//      ix       (I)  received IF data cycle (cyc)
//      ch       (IO) SDR receiver channel
//
//  returns:
//      none
//
void sdr_pvt_udobs(sdr_pvt_t *pvt, int64_t ix, sdr_ch_t *ch)
{
    sdr_mutex_lock(&pvt->mtx);
    
    if (pvt->ix <= 0) { // initialize epoch time and cycle
        init_epoch(pvt, ix, ch);
    }
    if (pvt->ix > 0 && ix == pvt->ix) { // update observation data
        if (ch->state == SDR_STATE_LOCK && ch->tow >= 0 && ch->tow_v > 0 &&
            (ch->nav->fsync > 0 || ch->trk->sec_sync > 0 || ch->tow_pred)) {
            update_obs(pvt, ch);
        }
        pvt->nch++;
    }
    // Output $CH log at sdr_epoch intervals.
    int64_t log_step = (int64_t)(sdr_epoch / SDR_CYC + 0.5);
    int log_now = (pvt->ix > 0) ?
        (ix == pvt->ix) : (log_step > 0 && ix % log_step == 0);
    
    if (log_now && ch->state == SDR_STATE_LOCK && ch->lock > 0) {
        out_log_ch(ch);
    }
    sdr_mutex_unlock(&pvt->mtx);
}

// test nav data consistency for GLONASS ---------------------------------------
static int test_nav_glo(const sdr_ch_t *ch)
{
    int t[3];
    for (int i = 0; i < 3; i++) {
        t[i] = ch->nav->lock_sf[i+1] - ch->nav->lock_sf[i];
    }
    return t[0] == 2000 && t[1] == 2000 && t[2] == 2000;
}

// test match of ephemeris parameters ------------------------------------------
static int match_eph(const eph_t *e1, const eph_t *e2)
{
    return EQ(e1->iode, e2->iode) && EQ(e1->iodc, e2->iodc) &&
        EQ(e1->A, e2->A) && EQ(e1->e, e2->e) && EQ(e1->i0, e2->i0) &&
        EQ(e1->OMG0, e2->OMG0) && EQ(e1->omg, e2->omg) && EQ(e1->M0, e2->M0) &&
        EQ(e1->deln, e2->deln) && EQ(e1->OMGd, e2->OMGd) &&
        EQ(e1->idot, e2->idot) && EQ(e1->crc, e2->crc) &&
        EQ(e1->crs, e2->crs) && EQ(e1->cuc, e2->cuc) && EQ(e1->cus, e2->cus) &&
        EQ(e1->cic, e2->cic) && EQ(e1->cis, e2->cis) && EQ(e1->f0, e2->f0) &&
        EQ(e1->f1, e2->f1) && EQ(e1->f2, e2->f2) &&
        EQ(e1->tgd[0], e2->tgd[0]) && EQ(e1->toes, e2->toes);
}

// test nav data consistency for BeiDou D1/D2 ----------------------------------
static int test_match_eph(eph_t *eph1, const eph_t *eph2)
{
    if (match_eph(eph1 + MAXSAT, eph2)) { // match previous ephemeris
        *(eph1 + MAXSAT) = *eph2;
        *eph1 = *eph2;
        return 1;   
    } else { // not match previous ephemeris
        *(eph1 + MAXSAT) = *eph2;
        return 0;   
    }
}

// rebase ephemeris week onto signal-derived channel week ----------------------
static void rebase_eph_week(const sdr_ch_t *ch, eph_t *eph)
{
    int dw = ch->week - eph->week;

    if (ch->week <= 0) return;
    // era shift in 1024-week units keeps the half-week crossover adjustment
    dw = (dw >= 0 ? dw + 512 : dw - 512) / 1024 * 1024;
    if (dw == 0) return;
    eph->week += dw;
    eph->toe = timeadd(eph->toe, 604800.0 * dw);
    eph->toc = timeadd(eph->toc, 604800.0 * dw);
    eph->ttr = timeadd(eph->ttr, 604800.0 * dw);
}

//------------------------------------------------------------------------------
//  Update navigation data.
//
//  args:
//      pvt      (IO) SDR PVT
//      ch       (IO) SDR receiver channel
//
//  returns:
//      none
//
void sdr_pvt_udnav(sdr_pvt_t *pvt, sdr_ch_t *ch)
{
    uint8_t *data = ch->nav->data;
    int prn, sat = satid2no(ch->sat), sys = satsys(sat, &prn);
    
    if (sys == SYS_NONE) return;
    
    sdr_mutex_lock(&pvt->mtx);
    
    if (!strcmp(ch->sig, "L1CA") && sys == SYS_SBS) { // SBAS
        if (ch->nav->type == 9) { // geo navigation message
            int week, tow = (int)time2gpst(pvt->time, &week);
            sbsmsg_t msg = {week, tow, (uint8_t)ch->prn, 1};
            memcpy(msg.msg, data, 29);
            if (sbsupdatecorr(&msg, pvt->nav) == 9) {
                pvt->count[2]++;
            }
        }
    } else if (!strcmp(ch->sig, "L1CA") || !strcmp(ch->sig, "L1CB")) { // GPS/QZS LNAV
        if (ch->nav->type == 3 &&
            decode_frame(data, pvt->nav->eph + sat - 1, NULL, NULL, NULL)) {
            pvt->nav->eph[sat-1].sat = sat;
            rebase_eph_week(ch, pvt->nav->eph + sat - 1);
            out_log_eph(ch->time, ch->sat, ch->sig, pvt->nav->eph + sat - 1);
            out_rtcm3_nav(pvt->rtcm, sat, 0, pvt->nav, pvt->rcv);
            pvt->count[2]++;
        }
        if (sys == SYS_GPS && ch->nav->type == 4) {
            decode_frame(data, NULL, NULL, pvt->nav->ion_gps, NULL);
        }
        if ((ch->nav->type == 4 || ch->nav->type == 5) && // almanac (SF4/SF5)
            decode_frame(data, NULL, pvt->nav->alm, NULL, NULL)) {
            out_log_alm_sys(ch->time, ch->sig, pvt->nav,
                sys == SYS_QZS ? SYS_QZS : SYS_GPS);
        }
    } else if (!strcmp(ch->sig, "L2CM") || !strcmp(ch->sig, "L5I")) { // CNAV
        eph_t *eph = pvt->nav->eph + MAXSAT * NAVT_CNAV + sat - 1;
        if (ch->nav->type == 30) { // clock, iono and group delay
            decode_cnav(data, sat, NULL, sys == SYS_QZS ?
                pvt->nav->ion_qzs : pvt->nav->ion_gps, NULL);
            if (decode_cnav(data, sat, eph, NULL, NULL)) {
                out_log_eph(ch->time, ch->sat, ch->sig, eph);
                pvt->count[2]++;
            }
        } else if (ch->nav->type == 33) { // UTC parameters
            decode_cnav(data, sat, NULL, NULL, sys == SYS_QZS ?
                pvt->nav->utc_qzs : pvt->nav->utc_gps);
        }
    } else if (!strcmp(ch->sig, "G1CA") || !strcmp(ch->sig, "G2CA")) { // GLO NAV
        pvt->nav->geph[prn-1].tof = pvt->time;
        if (ch->nav->type == 4 && test_nav_glo(ch) &&
            decode_glostr(data, pvt->nav->geph + prn - 1, NULL, NULL)) {
            pvt->nav->geph[prn-1].sat = sat;
            pvt->nav->geph[prn-1].frq = ch->prn; // FCN
            out_log_eph(ch->time, ch->sat, ch->sig, pvt->nav->geph + prn - 1);
            out_rtcm3_nav(pvt->rtcm, sat, 0, pvt->nav, pvt->rcv);
            pvt->count[2]++;
        }
        if (ch->nav->type == 15 && // almanac (strings 6-15 complete)
            decode_glostr(data, NULL, pvt->nav->alm, NULL)) {
            out_log_alm_sys(ch->time, ch->sig, pvt->nav, SYS_GLO);
        }
    } else if (!strcmp(ch->sig, "E1B") || !strcmp(ch->sig, "E5BI")) { // GAL I/NAV
        if (ch->nav->type == 4 &&
            decode_gal_inav(data, pvt->nav->eph + sat - 1, NULL, NULL, NULL)) {
            pvt->nav->eph[sat-1].sat = sat;
            out_log_eph(ch->time, ch->sat, ch->sig, pvt->nav->eph + sat - 1);
            out_rtcm3_nav(pvt->rtcm, sat, 0, pvt->nav, pvt->rcv);
            pvt->count[2]++;
        }
        if (ch->nav->type == 10 && // almanac (word types 7-10 complete)
            decode_gal_inav(data, NULL, pvt->nav->alm, NULL, NULL)) {
            out_log_alm_sys(ch->time, ch->sig, pvt->nav, SYS_GAL);
        }
    } else if (!strcmp(ch->sig, "E5AI")) { // GAL F/NAV
        if (ch->nav->type == 4 &&
            decode_gal_fnav(data, pvt->nav->eph + MAXSAT + sat - 1, NULL,
                NULL, NULL)) {
            pvt->nav->eph[MAXSAT+sat-1].sat = sat;
            out_log_eph(ch->time, ch->sat, ch->sig, pvt->nav->eph + MAXSAT +
                sat - 1);
            out_rtcm3_nav(pvt->rtcm, sat, 1, pvt->nav, pvt->rcv);
            pvt->count[2]++;
        }
        if (ch->nav->type == 6 && // almanac (page types 5-6 complete)
            decode_gal_fnav(data, NULL, pvt->nav->alm, NULL, NULL)) {
            out_log_alm_sys(ch->time, ch->sig, pvt->nav, SYS_GAL);
        }
    } else if (!strcmp(ch->sig, "B1I") || !strcmp(ch->sig, "B2I") ||
             !strcmp(ch->sig, "B3I")) {
        eph_t eph = {0};
        if (ch->prn >= 6 && ch->prn <= 58) { // BDS D1 NAV
            if (ch->nav->type == 3 && decode_bds_d1(data, &eph, NULL, NULL, NULL)) {
                if (test_match_eph(pvt->nav->eph + sat - 1, &eph)) {
                    pvt->nav->eph[sat-1].sat = sat;
                    out_log_eph(ch->time, ch->sat, ch->sig, pvt->nav->eph + sat - 1);
                    out_rtcm3_nav(pvt->rtcm, sat, 0, pvt->nav, pvt->rcv);
                    pvt->count[2]++;
                } else {
                    out_log_eph(ch->time, ch->sat, ch->sig, &eph);
                    sdr_log(3, "$LOG,%.3f,%s,%s,EPHEMERIS UNMATCH", ch->time,
                        ch->sat, ch->sig);
                }
            }
            if ((ch->nav->type == 4 || ch->nav->type == 5) && // almanac (SF4/SF5)
                decode_bds_d1(data, NULL, pvt->nav->alm, NULL, NULL)) {
                out_log_alm_sys(ch->time, ch->sig, pvt->nav, SYS_CMP);
            }
        } else { // BDS D2 NAV
            if (ch->nav->type == 10 && decode_bds_d2(data, &eph, NULL, NULL)) {
                if (test_match_eph(pvt->nav->eph + sat - 1, &eph)) {
                    pvt->nav->eph[sat-1].sat = sat;
                    out_log_eph(ch->time, ch->sat, ch->sig, pvt->nav->eph + sat - 1);
                    out_rtcm3_nav(pvt->rtcm, sat, 0, pvt->nav, pvt->rcv);
                    pvt->count[2]++;
                } else {
                    out_log_eph(ch->time, ch->sat, ch->sig, &eph);
                    sdr_log(3, "$LOG,%.3f,%s,%s,EPHEMERIS UNMATCH", ch->time,
                        ch->sat, ch->sig);
                }
            }
            if (ch->nav->type >= 100 && // almanac (SF5 page)
                decode_bds_d2(data, NULL, pvt->nav->alm, NULL)) {
                out_log_alm_sys(ch->time, ch->sig, pvt->nav, SYS_CMP);
            }
        }
    } else if (!strcmp(ch->sig, "B1CD")) { // BDS B-CNAV1
        eph_t *eph = pvt->nav->eph + MAXSAT * NAVT_CNV1 + sat - 1;
        if (ch->nav->type == 1) { // subframe 3 page type 1
            decode_bds_cnv1(data, sat, NULL, pvt->nav->ion_bdgim,
                pvt->nav->utc_cmp);
            if (decode_bds_cnv1(data, sat, eph, NULL, NULL)) {
                out_log_eph(ch->time, ch->sat, ch->sig, eph);
                pvt->count[2]++;
            }
        }
    } else if (!strcmp(ch->sig, "B2AD")) { // BDS B-CNAV2
        eph_t *eph = pvt->nav->eph + MAXSAT * NAVT_CNV2 + sat - 1;
        if (ch->nav->type == 30) { // clock, iono and group delay
            decode_bds_cnv2(data, sat, NULL, pvt->nav->ion_bdgim, NULL);
            if (decode_bds_cnv2(data, sat, eph, NULL, NULL)) {
                out_log_eph(ch->time, ch->sat, ch->sig, eph);
                pvt->count[2]++;
            }
        } else if (ch->nav->type == 34) { // clock and UTC parameters
            decode_bds_cnv2(data, sat, NULL, NULL, pvt->nav->utc_cmp);
        }
    } else if (!strcmp(ch->sig, "I5S") || !strcmp(ch->sig, "ISS")) { // NavIC NAV
        if (ch->nav->type == 2 &&
            decode_irn_nav(data, pvt->nav->eph + sat - 1, NULL, NULL)) {
            pvt->nav->eph[sat-1].sat = sat;
            out_log_eph(ch->time, ch->sat, ch->sig, pvt->nav->eph + sat - 1);
            out_rtcm3_nav(pvt->rtcm, sat, 0, pvt->nav, pvt->rcv);
            pvt->count[2]++;
        }
    }
    sdr_mutex_unlock(&pvt->mtx);
}

// correct solution time -------------------------------------------------------
static void corr_sol_time(sol_t *sol)
{
    if (fabs(sol->dtr[0]) >= 1e-9) return;
    
    // use GLOT, GALT, BDT or IRT as solution time in case of GPS absence
    for (int i = 1; i < 5; i++) {
        if (fabs(sol->dtr[i]) < 1e-9) continue;
        sol->dtr[0] = sol->dtr[i];
        sol->time = timeadd(sol->time, -sol->dtr[0]);
        return;
    }
}

// update satellite az/el angles -----------------------------------------------
static void update_azel(const nav_t *nav, const sol_t *sol, ssat_t *ssat)
{
    for (int i = 0; i < MAXSAT; i++) {
        double rs[6], dts[2], var, pos[3], e[3];
        int svh;
        
        if (satpos(sol->time, sol->time, i + 1, EPHOPT_BRDC, nav, rs, dts,
            &var, &svh) && geodist(rs, sol->rr, e) > 0.0) {
            ecef2pos(sol->rr, pos);
            satazel(pos, e, ssat[i].azel);
        }
    }
}

// update PVT solution ---------------------------------------------------------
static void update_sol(sdr_pvt_t *pvt)
{
    prcopt_t opt = prcopt_default;
    opt.navsys |= SYS_GLO | SYS_GAL | SYS_QZS | SYS_CMP | SYS_IRN;
    opt.err[1] = opt.err[2] = STD_ERR;
    opt.err[5] = sdr_err_cn0;
    opt.ionoopt = IONOOPT_BRDC;
    opt.tropopt = TROPOPT_SAAS;
    opt.elmin = sdr_el_mask * D2R;
#if 1 // RAIM-FDE on
    opt.posopt[4] = 1;
#endif
    double time = pvt->ix * SDR_CYC;
    obsd_t obs[MAXSAT];
    int mask[MAXSAT] = {0}, nobs = 0;
    char msg[128] = "";
    const char *p = pvt->rcv ? strstr(pvt->rcv->opt, "-PVT_RFCH=") : NULL;
    int rfch = p ? atoi(p + 10) : 0; // option -PVT_RFCH=<ch> (0: all RF CHs)

    // delete duplicated L1 obs data and the ones just after lock
    for (int i = 0; i < pvt->obs->n && nobs < MAXSAT; i++) {
        int sat = pvt->obs->data[i].sat, rcv = pvt->obs->data[i].rcv;
        if (pvt->obs->data[i].P[0] == 0.0 || mask[sat-1]) continue;
        if (rfch > 0 && rcv != rfch) continue;
        if (pvt->tlock[(sat-1)*SDR_MAX_BUFF+rcv-1] < sdr_t_lock_pvt) continue;
        obs[nobs++] = pvt->obs->data[i];
        mask[sat-1] = 1;
    }
    // point positioning with L1 pseudorange
    if (pntpos(obs, nobs, pvt->nav, &opt, pvt->sol, NULL, pvt->ssat, msg)) {
        
        // update satellite az/el angles (incl. unhealthy satellites)
        update_azel(pvt->nav, pvt->sol, pvt->ssat);
        
        // correct solution time
        corr_sol_time(pvt->sol);
        
        // save last fix for fast acquisition
        pvt->last_time  = pvt->sol->time;
        pvt->last_rr[0] = pvt->sol->rr[0];
        pvt->last_rr[1] = pvt->sol->rr[1];
        pvt->last_rr[2] = pvt->sol->rr[2];
        pvt->last_dtr   = pvt->sol->dtr[0];
        pvt->last_dtrd  = pvt->sol->dtr[5];   // clock drift rate (s/s)
        pvt->last_valid = 1;
        set_sync(pvt, SDR_SYNC_FINE, time, "", 0);
        
        // output log $POS and NMEA RMC, GGA, GSA and GSV
        out_log_pos(time, pvt->sol, pvt->obs->n);
        out_nmea(pvt->sol, pvt->ssat, pvt->rcv);
        pvt->count[0]++;
        
        // output log $SAT
        for (int i = 0; i < MAXSAT; i++) {
            if (pvt->ssat[i].snr[0] == 0) continue;
            out_log_sat(time, i + 1, pvt->sol, pvt->ssat + i);
        }
    } else {
        // update satellite az/el angles
        update_azel(pvt->nav, pvt->sol, pvt->ssat);
        pvt->sol->ns = 0;
        sdr_log(3, "$LOG,%.3f,PNTPOS ERROR,%s", time, msg);
    }
    pvt->nsat = pvt->obs->n;
    
    // for debug
    double pos[3];
    ecef2pos(pvt->sol->rr, pos);
    trace(3, "%s %12.8f %13.8f %8.2f %d %2d/%2d DTR=%.1f %.1f %.1f %.1f (%s)\n",
        time_str(pvt->sol->time, 9), pos[0] * R2D, pos[1] * R2D, pos[2],
        pvt->sol->stat, pvt->sol->ns, pvt->nsat, pvt->sol->dtr[0] * 1e9,
        pvt->sol->dtr[1] * 1e9, pvt->sol->dtr[2] * 1e9, pvt->sol->dtr[3] * 1e9,
        msg);
    for (int i = 0; i < MAXSAT; i++) {
        ssat_t *ssat = pvt->ssat + i;
        if (ssat->azel[1] <= 0.0) continue;
        char sat[16];
        satno2id(i+1, sat);
        trace(3, "%s %d %4.1f %5.1f %4.1f %12.3f\n", sat, ssat->vs,
            ssat->snr[0] * SNR_UNIT, ssat->azel[0] * R2D, ssat->azel[1] * R2D,
            ssat->resp[0]);
    }
}

// resolve msec ambiguity in pseudorange ---------------------------------------
static void res_obs_amb(obs_t *obs, int sys, uint8_t code, double sec)
{
    for (int i = 0; i < obs->n; i++) {
        obsd_t *data = obs->data + i;
        if (!(satsys(data->sat, NULL) & sys)) continue;
        
        for (int j = 0; j < NFREQ + NEXOBS; j++) {
            if (data->code[j] != code) continue;
            int k;
            for (k = 0; k < NFREQ + NEXOBS; k++) {
                if (!data->code[k] || data->code[k] == code ||
                    data->code[k] == CODE_L5Q || data->code[k] == CODE_L5P) {
                    continue;
                }
                double tau1 = data->P[j] / CLIGHT, tau2 = data->P[k] / CLIGHT;
                double tau3 = floor(tau2 / sec) * sec + fmod(tau1, sec);
                if      (tau3 < tau2 - sec / 2.0) tau3 += sec;
                else if (tau3 > tau2 + sec / 2.0) tau3 -= sec;
                data->P[j] = CLIGHT * tau3;
                break;
            }
            if (k >= NFREQ + NEXOBS) {
                data->P[j] = 0.0; // set invalid if unresolved
            }
        }
    }
}

// align integer-ms offset in pseudorange to reference signal ------------------
static void res_obs_consist(double time, obs_t *obs)
{
    double Lms = CLIGHT * 1e-3;

    for (int i = 0; i < obs->n; i++) {
        obsd_t *data = obs->data + i;
        int r;
        for (r = 0; r < NFREQ + NEXOBS; r++) { // reference = lowest valid index
            if (data->P[r] > 0.0) break;
        }
        if (r >= NFREQ + NEXOBS) continue;
        for (int j = 0; j < NFREQ + NEXOBS; j++) {
            if (j == r || data->P[j] <= 0.0) continue;
            double off = floor((data->P[j] - data->P[r]) / Lms + 0.5);
            if (off == 0.0) continue;
            char sat[16];
            satno2id(data->sat, sat);
            if (sat[0] == '1') sat[0] = 'S';
            sdr_log(4, "$LOG,%.3f,%s,%s,PSEUDORANGE ALIGNED (%+.0f ms)", time,
                sat, code2obs(data->code[j]), off);
            data->P[j] -= off * Lms;
        }
    }
}

// compare doubles for qsort ----------------------------------------------------
static int cmp_off(const void *a, const void *b)
{
    double d = *(const double *)a - *(const double *)b;
    return d < 0.0 ? -1 : (d > 0.0 ? 1 : 0);
}

// resync epoch time on a persistent common time offset of the pseudoranges ----
//   The receiver time slips by IF data lost upstream of the host ring (no gap
//   detectable by the host) or jumps by a signal simulator restart. Then the
//   pseudoranges of the channels with decoded TOWs deviate from the gate in
//   gen_prng() by a common offset and the PVT never recovers. Detect the
//   condition and invalidate the epoch to re-seed it by init_epoch().
static void resync_epoch(sdr_pvt_t *pvt)
{
    double off[MAX_NOBS];
    int n = pvt->ntoff;
    
    pvt->ntoff = 0;
    if (n < MIN_SAT_RESYNC) {
        pvt->count_off = 0;
        return;
    }
    memcpy(off, pvt->toff, sizeof(double) * n);
    qsort(off, n, sizeof(double), cmp_off);
    double med = n % 2 ? off[n/2] : (off[n/2-1] + off[n/2]) / 2.0;
    
    // count satellites consistent with the median offset
    uint8_t mask[MAXSAT] = {0};
    int nsat = 0;
    for (int i = 0; i < n; i++) {
        int sat = pvt->tsat[i];
        if (fabs(pvt->toff[i] - med) > TOL_OFF_RESYNC || mask[sat-1]) continue;
        mask[sat-1] = 1;
        nsat++;
    }
    if (nsat < MIN_SAT_RESYNC || nsat <= pvt->sol->ns) {
        pvt->count_off = 0;
        return;
    }
    if (++pvt->count_off < CNT_OFF_RESYNC) return;
    pvt->count_off = 0;
    
    double time = pvt->ix * SDR_CYC;
    pvt->ix = 0; // invalidate the epoch to re-seed it by init_epoch()
    set_sync(pvt, SDR_SYNC_UNKNOWN, time, "", 0);
    sdr_log(3, "$LOG,%.3f,PVT EPOCH RESYNC (OFF=%.3fs NSAT=%d)", time, med,
        nsat);
}

//------------------------------------------------------------------------------
//  Update PVT solution.
//
//  args:
//      pvt      (IO) SDR PVT
//      ix       (I)  received IF data cycle (cyc)
//
//  returns:
//      none
//
void sdr_pvt_udsol(sdr_pvt_t *pvt, int64_t ix)
{
    sdr_mutex_lock(&pvt->mtx);
    
    if (pvt->ix > 0 && (pvt->nch >= pvt->rcv->nch ||
        ix >= pvt->ix + (int)(sdr_lag_epoch / SDR_CYC))) {
        
        // resolve msec ambiguity in pseudorange (1 ms primary code period)
        res_obs_amb(pvt->obs, SYS_GPS | SYS_QZS, CODE_L5Q, 1e-3); // L5Q
        res_obs_amb(pvt->obs, SYS_QZS, CODE_L5P, 1e-3); // L5SQ, L5SQV
        res_obs_amb(pvt->obs, SYS_QZS, CODE_L1Z, 1e-3); // L1S
        res_obs_amb(pvt->obs, SYS_GLO, CODE_L3Q, 1e-3); // G3OCP
        res_obs_amb(pvt->obs, SYS_SBS, CODE_L5I, 1e-3); // L5I SBAS
        res_obs_amb(pvt->obs, SYS_SBS, CODE_L5Q, 1e-3); // L5Q SBAS

        // align integer-ms offset to reference signal
        res_obs_consist(pvt->ix * SDR_CYC, pvt->obs);

        // sort obs data
        sortobs(pvt->obs);
        
        // output log $OBS and RTCM3 observation data
        out_log_obs(pvt->ix * SDR_CYC, pvt->obs, pvt->nav);
        out_rtcm3_obs(pvt->rtcm, pvt->obs, pvt->rcv);
        if (pvt->obs->n > 0) pvt->count[1]++;
        
        // update PVT solution
        update_sol(pvt);
        
        sdr_rcv_array_calib(pvt->rcv, pvt->obs->data, pvt->obs->n,
            pvt->nav, pvt->sol->rr);
        
        // solution latency (s)
        pvt->latency = (ix - pvt->ix) * SDR_CYC;
        
        // set next epoch time and cycle
        pvt->time = timeadd(pvt->time, sdr_epoch);
        pvt->ix += (int)(sdr_epoch / SDR_CYC);
        pvt->nch = pvt->obs->n = 0; 
        
        // adjust epoch cycle within 20 ms
        if (pvt->sol->stat) {
            int n = ROUND(pvt->sol->dtr[0] / 0.02);
            double dtr = n * 0.02;
            if (n) {
                pvt->ix += n * 20;
                pvt->n_adj += n;
                sdr_log(3, "$LOG,%.3f,PVT EPOCH ADJUSTED (DT=%.3fs)",
                    pvt->ix * SDR_CYC, dtr);
            }
        }
        // resync epoch time on a persistent common offset of the pseudoranges
        resync_epoch(pvt);
    }
    sdr_mutex_unlock(&pvt->mtx);
}

//------------------------------------------------------------------------------
//  Get PVT solution string.
//
//  args:
//      pvt      (I)  SDR PVT
//      buff     (IO) PVT solution string buffer
//      size     (I)  size of string buffer
//
//  returns:
//      none
//
void sdr_pvt_solstr(sdr_pvt_t *pvt, char *buff, int size)
{
    char tstr[32] = "", nstr[16] = "";
    double pos[3] = {0};
    int stat = 0;
    
    sdr_mutex_lock(&pvt->mtx);
    
    if (norm(pvt->sol->rr, 3) > 1e-6) {
        time2str(pvt->sol->time, tstr, 1);
        ecef2pos(pvt->sol->rr, pos);
        stat = pvt->sol->stat;
    } else {
        time2str(pvt->time, tstr, 1);
    }
    sdr_mutex_unlock(&pvt->mtx);
    
    tstr[4] = tstr[7] = '-';
    snprintf(nstr, sizeof(nstr), "%d/%d", pvt->sol->ns, pvt->nsat);
    snprintf(buff, size, "%21s %12.8f %13.8f %9.3f %5s %s", tstr, pos[0] * R2D,
        pos[1] * R2D, pos[2], nstr, stat ? "FIX" : "---");
}
