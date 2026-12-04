//
//  Pocket SDR C Library - SDR Receiver Extension Functions
//
//  Author:
//  T.TAKASU
//
//  History:
//  2026-11-24  1.0  new
//
//  Notes:
//  A receiver extension adds functions to the SDR receiver without any
//  extension specific code in the Pocket SDR library. An extension provides
//  a sdr_ext_t with the callbacks it implements and registers it by
//  sdr_ext_register(). The library calls the callbacks at the extension
//  points of the receiver and never interprets rcv->ext, which is the state
//  owned by the extension. An extension is normally registered by a
//  constructor of the extension object linked to the library or the AP.
//  At most one extension can be registered.
//
#include "pocket_sdr.h"

// registered extension --------------------------------------------------------
static const sdr_ext_t *ext_reg = NULL;

// register receiver extension -------------------------------------------------
void sdr_ext_register(const sdr_ext_t *ext)
{
    ext_reg = ext;
}

// get registered receiver extension (NULL: none) ------------------------------
const sdr_ext_t *sdr_ext_get(void)
{
    return ext_reg;
}

// notify receiver generated ---------------------------------------------------
void sdr_ext_rcv_new(sdr_rcv_t *rcv, const char *opt)
{
    if (ext_reg && ext_reg->rcv_new) ext_reg->rcv_new(rcv, opt);
}

// notify receiver freed -------------------------------------------------------
void sdr_ext_rcv_free(sdr_rcv_t *rcv)
{
    if (ext_reg && ext_reg->rcv_free) ext_reg->rcv_free(rcv);
}

// notify receiver started -----------------------------------------------------
void sdr_ext_rcv_start(sdr_rcv_t *rcv)
{
    if (ext_reg && ext_reg->rcv_start) ext_reg->rcv_start(rcv);
}

// notify receiver stopped -----------------------------------------------------
void sdr_ext_rcv_stop(sdr_rcv_t *rcv)
{
    if (ext_reg && ext_reg->rcv_stop) ext_reg->rcv_stop(rcv);
}

// notify raw IF data of a cycle read ------------------------------------------
void sdr_ext_buff_upd(sdr_rcv_t *rcv, const uint8_t *raw, int base)
{
    if (ext_reg && ext_reg->buff_upd) ext_reg->buff_upd(rcv, raw, base);
}

// rewrite array CH IF data of a cycle -----------------------------------------
void sdr_ext_buff_comb(sdr_rcv_t *rcv, const uint8_t *raw, int base)
{
    if (ext_reg && ext_reg->buff_comb) ext_reg->buff_comb(rcv, raw, base);
}

// test the extension holds the weights of array CH ----------------------------
int sdr_ext_arch_hold(const sdr_rcv_t *rcv, int m)
{
    return ext_reg && ext_reg->arch_hold ? ext_reg->arch_hold(rcv, m) : 0;
}

// test the extension rewrites the IF data of array CH -------------------------
int sdr_ext_arch_ovrd(const sdr_rcv_t *rcv, int m)
{
    return ext_reg && ext_reg->arch_ovrd ? ext_reg->arch_ovrd(rcv, m) : 0;
}

// output extension log of a log window ----------------------------------------
void sdr_ext_out_log(sdr_rcv_t *rcv, double time)
{
    if (ext_reg && ext_reg->out_log) ext_reg->out_log(rcv, time);
}

// test signal search enabled --------------------------------------------------
int sdr_ext_srch_ena(const sdr_rcv_t *rcv)
{
    return ext_reg && ext_reg->srch_ena ? ext_reg->srch_ena(rcv) : 1;
}
