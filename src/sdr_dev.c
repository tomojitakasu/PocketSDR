// 
//  Pocket SDR C Library - Pocket SDR FE Device Functions.
//
//  Author:
//  T.TAKASU
//
//  History:
//  2021-10-20  0.1  new
//  2022-01-04  0.2  support CyUSB on Windows
//  2022-01-13  1.0  rise process/thread priority for Windows
//  2022-05-23  1.1  change coding style
//  2022-07-08  1.2  fix a bug
//  2022-08-08  1.3  support Spider SDR
//  2023-12-25  1.3  modify taskname for AvSetMmThreadCharacteristicsA()
//  2024-04-04  1.4  refactored
//  2024-04-13  1.5  support Pocket SDR FE 4CH
//  2024-05-28  1.6  delete API sdr_dev_info()
//  2024-06-29  1.7  add API sdr_dev_get_info(), sdr_dev_set_gain(),
//                   sdr_dev_get_gain()
//  2024-12-30  1.8  add API sdr_dev_get_filt(), sdr_dev_set_filt()
//  2026-07-04  1.9  fix display corruption by async scheduling error message
//  2026-08-07  1.10 recover a FE left streaming by a killed session
//  2026-09-28  1.11 enlarge raw data buffer beyond USB transfers in flight
//                   detect raw data buffer overflow
//  2026-11-04  1.12 skip the unread data on a buffer overflow in a multiple of
//                   the read size and count the skipped bytes
//
#include "pocket_sdr.h"
#ifdef WIN32
#include <CyAPI.h>
#include <avrt.h>
#endif

// constants and macros --------------------------------------------------------
#define NUM_BUFF      128     // number of USB buffers in raw data buffer
#define BUFF_SIZE     (SDR_SIZE_UBUFF * NUM_BUFF)
#define TO_TRANSFER   3000    // USB transfer timeout (ms)
#define TIMER_RES     1       // timer resolution for Windows (ms)
#define DEV_STOP_MS   50      // settle time after bulk transfer stop (ms)
#define DEV_RESET_MS  1500    // wait for re-enumeration after USB reset (ms)

// bulk transfer status of FE 4CH/8CH in the device status ---------------------
#define BULK_ACT(data) (((data)[3] >> 4) & 1)

// read MAX2771 status ---------------------------------------------------------
static int read_MAX2771_stat(sdr_dev_t *dev, int ch, double fx, double *fs,
    double *fo, int *IQ, int *bits)
{
    static const double ratio[8] = {2.0, 0.25, 0.5, 1.0, 4.0};
    uint8_t data[4];
    uint32_t reg[11], ENIQ, BITS, INT_PLL, NDIV, RDIV, FDIV, REFDIV, FCLKIN;
    uint32_t ADCCLK, REFCLK_L, REFCLK_M, ADCCLK_L, ADCCLK_M, PREFRACDIV;
    
    for (int i = 0; i < 11; i++) {
        if (!sdr_usb_req(dev->usb, 0, SDR_VR_REG_READ, (ch << 8) + i, data,
            4)) {
            return 0;
        }
        for (int j = 0; j < 4; j++) { // swap bytes
            *((uint8_t *)(reg + i) + j) = data[3 - j];
        }
    }
    ENIQ     = (reg[ 1] >> 27) & 0x1;
    BITS     = (reg[ 1] >>  6) & 0x7;
    INT_PLL  = (reg[ 3] >>  3) & 0x1;
    NDIV     = (reg[ 4] >> 13) & 0x7FFF;
    RDIV     = (reg[ 4] >>  3) & 0x3FF;
    FDIV     = (reg[ 5] >>  8) & 0xFFFFF;
    REFDIV   = (reg[ 3] >> 29) & 0x7;
    FCLKIN   = (reg[ 7] >>  3) & 0x1;
    ADCCLK   = (reg[ 7] >>  2) & 0x1;
    REFCLK_L = (reg[ 7] >> 16) & 0xFFF;
    REFCLK_M = (reg[ 7] >>  4) & 0xFFF;
    ADCCLK_L = (reg[10] >> 16) & 0xFFF;
    ADCCLK_M = (reg[10] >>  4) & 0xFFF;
    PREFRACDIV = (reg[0xA] >>  3) & 0x1;
    if (ch == 0) {
        *fs = !PREFRACDIV ? fx : fx * REFCLK_L / (4096.0 - REFCLK_M + REFCLK_L);
        *fs *= ADCCLK  ? 1.0 : ratio[REFDIV];
        *fs *= !FCLKIN ? 1.0 : ADCCLK_L / (4096.0 - ADCCLK_M + ADCCLK_L);
    }
    *fo = fx / RDIV * (INT_PLL ? NDIV : NDIV + FDIV / 1048576.0);
    *IQ = (BITS == 4 || ENIQ == 0) ? 1 : 2;
    *bits = BITS == 2 ? 2 : (BITS == 4 ? 3 : 1);
    return 1;
}

// read MAX2769B status --------------------------------------------------------
static int read_MAX2769B_stat(sdr_dev_t *dev, int ch, double fx, double *fs,
    double *fo, int *IQ, int *bits)
{
    static const double ratio[8] = {2.0, 0.25, 0.5, 1.0};
    uint8_t data[4];
    uint32_t reg[8], ENIQ, BITS, INT_PLL, NDIV, RDIV, FDIV, REFDIV, L_CNT;
    uint32_t M_CNT, FCLKIN, ADCCLK;
    
    for (int i = 0; i < 8; i++) {
        if (!sdr_usb_req(dev->usb, 0, SDR_VR_REG_READ, (ch << 8) + i, data,
            4)) {
            return 0;
        }
        for (int j = 0; j < 4; j++) { // swap bytes
            *((uint8_t *)(reg + i) + j) = data[3 - j];
        }
    }
    ENIQ    = (reg[1] >> 27) & 0x1;
    BITS    = (reg[1] >>  6) & 0x7;
    INT_PLL = (reg[3] >>  3) & 0x1;
    NDIV    = (reg[4] >> 13) & 0x7FFF;
    RDIV    = (reg[4] >>  3) & 0x3FF;
    FDIV    = (reg[5] >>  8) & 0xFFFFF;
    REFDIV  = (reg[3] >> 21) & 0x3;
    L_CNT   = (reg[7] >> 16) & 0xFFF;
    M_CNT   = (reg[7] >>  4) & 0xFFF;
    FCLKIN  = (reg[7] >>  3) & 0x1;
    ADCCLK  = (reg[7] >>  2) & 0x1;
    if (ch == 0) {
        *fs = fx * (ADCCLK ? 1.0 : ratio[REFDIV]);
        *fs *= !FCLKIN ? 1.0 : L_CNT / (4096.0 - M_CNT + L_CNT);
    }
    *fo = fx / RDIV * (INT_PLL ? NDIV : NDIV + FDIV / 1048576.0);
    *IQ = (BITS == 4 || ENIQ == 0) ? 1 : 2;
    *bits = BITS == 2 ? 2 : (BITS == 4 ? 3 : 1);
    return 1;
}

#ifdef WIN32

// rise process/thread priority ------------------------------------------------
static void rise_pri(void)
{
    if (!SetPriorityClass(GetCurrentProcess(), REALTIME_PRIORITY_CLASS)) {
        fprintf(stderr, "SetPriorityClass error (%d)\n", (int)GetLastError());
    }
    if (!SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL)) {
        fprintf(stderr, "SetThreadPriority error (%d)\n", (int)GetLastError());
    }
    DWORD task = 0;
    HANDLE h = AvSetMmThreadCharacteristicsA("DisplayPostProcessing", &task);
    
    if (h == 0) {
        fprintf(stderr, "AvSetMmThreadCharacteristicsA error (%d)\n",
            (int)GetLastError());
    } else if (!AvSetMmThreadPriority(h, AVRT_PRIORITY_CRITICAL)) {
        fprintf(stderr, "AvSetMmThreadPriority error (%d)\n",
            (int)GetLastError());
    }
}

// get bulk transfer endpoint --------------------------------------------------
static CCyBulkEndPoint *get_bulk_ep(sdr_usb_t *usb, int ep)
{
    CCyUSBDevice *h = (CCyUSBDevice *)usb->h;
    
    for (int i = 0; i < h->EndPointCount(); i++) {
        if (h->EndPoints[i]->Attributes == 2 &&
            h->EndPoints[i]->Address == ep) {
            return (CCyBulkEndPoint *)h->EndPoints[i];
        }
    }
    return NULL;
}

// USB event handler thread ----------------------------------------------------
//   Only SDR_MAX_UBUFF transfers are in flight. A completed transfer is
//   resubmitted to the buffer SDR_MAX_UBUFF blocks ahead in the raw data
//   buffer, so the reader may lag behind by up to NUM_BUFF - 1 buffers.
static void *event_handler(void *arg)
{
    sdr_dev_t *dev = (sdr_dev_t *)arg;
    CCyBulkEndPoint *ep;
    uint8_t *ctx[SDR_MAX_UBUFF] = {0}, *buff[SDR_MAX_UBUFF];
    OVERLAPPED ov[SDR_MAX_UBUFF] = {{0,0,0,0,0}};
    long len = SDR_SIZE_UBUFF;
    
    // rise process/thread priority
    rise_pri();
    
#ifdef WIN32 // raise timer resolution
    if (timeBeginPeriod(TIMER_RES)) {
        fprintf(stderr, "sdev: timeBeginPeriod (%d)\n", (int)GetLastError());
    }
#endif
    if (!(ep = get_bulk_ep(dev->usb, SDR_DEV_EP))) {
        fprintf(stderr, "bulk endpoint get error ep=0x%02X\n", SDR_DEV_EP);
        return 0;
    }
    ep->SetXferSize(SDR_SIZE_UBUFF);
    int64_t n = dev->wp / len; // next block to submit
    for (int i = 0; i < SDR_MAX_UBUFF; i++) {
        ov[i].hEvent = CreateEvent(NULL, false, false, NULL);
        buff[i] = dev->buff + len * (int)(n++ % NUM_BUFF);
        ctx[i] = ep->BeginDataXfer(buff[i], len, &ov[i]);
    }
    for (int i = 0; dev->state; ) {
        if (!ep->WaitForXfer(&ov[i], 100)) {
            continue;
        }
        if (!ep->FinishDataXfer(buff[i], len, &ov[i], ctx[i])) {
            fprintf(stderr, "bulk transfer error\n");
            break;
        }
        buff[i] = dev->buff + len * (int)(n++ % NUM_BUFF);
        ctx[i] = ep->BeginDataXfer(buff[i], len, &ov[i]);
        sdr_mutex_lock(&dev->mtx);
        dev->wp += len;
        sdr_mutex_unlock(&dev->mtx);
        i = (i + 1) % SDR_MAX_UBUFF;
    }
    for (int i = 0; i < SDR_MAX_UBUFF; i++) {
        ep->FinishDataXfer(buff[i], len, &ov[i], ctx[i]);
        CloseHandle(ov[i].hEvent);
    }
    return 0;
}

#else // WIN32

// USB bulk transfer callback --------------------------------------------------
//   The transfers complete in order. A completed transfer is resubmitted to the
//   buffer SDR_MAX_UBUFF blocks ahead in the raw data buffer.
static void transfer_cb(struct libusb_transfer *transfer)
{
    sdr_dev_t *dev = (sdr_dev_t *)transfer->user_data;
    
    if (transfer->status != LIBUSB_TRANSFER_COMPLETED) {
        fprintf(stderr, "libusb bulk transfer error (%d)\n", transfer->status);
        return;
    }
    sdr_mutex_lock(&dev->mtx);
    dev->wp += SDR_SIZE_UBUFF;
    int64_t n = dev->wp / SDR_SIZE_UBUFF - 1 + SDR_MAX_UBUFF; // next block
    sdr_mutex_unlock(&dev->mtx);
    
    transfer->buffer = dev->buff + SDR_SIZE_UBUFF * (int)(n % NUM_BUFF);
    libusb_submit_transfer(transfer);
}

// USB event handler thread ----------------------------------------------------
static void *event_handler(void *arg)
{
    sdr_dev_t *dev = (sdr_dev_t *)arg;
    struct sched_param param = {99};
    struct timeval to = {0, 100000};
    
    dev->rp = dev->wp = 0;
    
    // set thread scheduling real-time (log only - async stderr breaks display)
    if (pthread_setschedparam(dev->thread, SCHED_RR, &param)) {
        sdr_log(3, "$LOG,%.3f,%s,%d,set thread scheduling error", 0.0, "", 0);
    }
    while (dev->state) {
        if (libusb_handle_events_timeout(dev->usb->ctx, &to)) continue;
    }
    return NULL;
}

#endif // WIN32

// recover a SDR device left streaming by a previous session -------------------
//   A session killed without sdr_dev_stop() leaves the bulk transfer running.
//   The FE 4CH/8CH reports it in the same status bit that sdr_dev_get_info()
//   reads as the device type, so the FE is then taken for a Spider SDR, and its
//   DMA channel stays wedged, which VR_STOP alone does not clear. Only a USB
//   reset recovers it (the vendor request VR_RESET does not work). The bit is
//   the device type of a Spider SDR, which VR_STOP leaves untouched.
static sdr_usb_t *recover_dev(sdr_usb_t *usb, int bus, int port,
    const uint16_t *vid, const uint16_t *pid)
{
    uint8_t data[6];

    if (!sdr_usb_req(usb, 0, SDR_VR_STAT, 0, data, 6) || !BULK_ACT(data)) {
        return usb;
    }
    sdr_usb_req(usb, 0, SDR_VR_STOP, 0, NULL, 0);
    sdr_sleep_msec(DEV_STOP_MS);

    if (!sdr_usb_req(usb, 0, SDR_VR_STAT, 0, data, 6) || BULK_ACT(data)) {
        return usb; // not a bulk transfer status - leave the device alone
    }
    fprintf(stderr, "SDR device left streaming by the previous session - "
        "resetting.\n");
    sdr_usb_reset(usb);
    sdr_usb_close(usb);
    sdr_sleep_msec(DEV_RESET_MS);

    if (!(usb = sdr_usb_open(bus, port, vid, pid, 2))) {
        fprintf(stderr, "SDR device reset error.\n");
    }
    return usb;
}

//------------------------------------------------------------------------------
//  Open a SDR device.
//
//  args:
//      bus         (I)   USB bus number of SDR device  (-1:any)
//      port        (I)   USB port number of SDR device (-1:any)
//
//  return
//      SDR device pointer (NULL: error)
//
sdr_dev_t *sdr_dev_open(int bus, int port)
{
    sdr_dev_t *dev = (sdr_dev_t *)sdr_malloc(sizeof(sdr_dev_t));
    uint16_t vid[] = {SDR_DEV_VID, SDR_DEV_VID};
    uint16_t pid[] = {SDR_DEV_PID1, SDR_DEV_PID2};
    
    if (!(dev->usb = sdr_usb_open(bus, port, vid, pid, 2))) {
        fprintf(stderr, "No device found. BUS=%d PORT=%d VID=%04X PID=%04X,%04X\n",
            bus, port, SDR_DEV_VID, SDR_DEV_PID1, SDR_DEV_PID2);
        sdr_free(dev);
        return NULL;
    }
    if (!(dev->usb = recover_dev(dev->usb, bus, port, vid, pid))) {
        sdr_free(dev);
        return NULL;
    }
    dev->buff = (uint8_t *)sdr_malloc(BUFF_SIZE);
    sdr_mutex_init(&dev->mtx);
    return dev;
}

//------------------------------------------------------------------------------
//  Close SDR device.
//
//  args:
//      dev         (I)   SDR device
//
//  return
//      none
//
void sdr_dev_close(sdr_dev_t *dev)
{
    sdr_usb_close(dev->usb);
    sdr_free(dev->buff);
    sdr_free(dev);
}

//------------------------------------------------------------------------------
//  Start the SDR device.
//
//  args:
//      dev         (I)   USB device pointer
//
//  return
//      status (1: OK, 0: error)
//
int sdr_dev_start(sdr_dev_t *dev)
{
    if (dev->state) return 0;
    
#ifndef WIN32
    for (int i = 0; i < SDR_MAX_UBUFF; i++) {
        int ret;
        libusb_fill_bulk_transfer(dev->usb->transfer[i], dev->usb->h, SDR_DEV_EP,
            dev->buff + SDR_SIZE_UBUFF * i, SDR_SIZE_UBUFF, transfer_cb, dev,
            TO_TRANSFER);
        if ((ret = libusb_submit_transfer(dev->usb->transfer[i]))) {
            fprintf(stderr, "libusb_submit_transfer(%d) error (%d)\n", i, ret);
            for ( ; i >= 0; i--) libusb_cancel_transfer(dev->usb->transfer[i]);
            return 0;
        }
    }
#endif
    sdr_usb_req(dev->usb, 0, SDR_VR_START, 0, NULL, 0);
    
    dev->state = 1;
    if (!sdr_thread_create(&dev->thread, event_handler, dev)) {
        dev->state = 0;
        sdr_usb_req(dev->usb, 0, SDR_VR_STOP, 0, NULL, 0);
#ifndef WIN32
        for (int i = 0; i < SDR_MAX_UBUFF; i++) {
            libusb_cancel_transfer(dev->usb->transfer[i]);
        }
#endif
        return 0;
    }
    return 1;
}

//------------------------------------------------------------------------------
//  Stop the SDR device.
//
//  args:
//      dev         (I)   USB device pointer
//
//  return
//      status (1: OK, 0: error)
//
int sdr_dev_stop(sdr_dev_t *dev)
{
    if (!dev->state) return 0;
    
    sdr_usb_req(dev->usb, 0, SDR_VR_STOP, 0, NULL, 0);
    
    dev->state = 0;
    sdr_thread_join(dev->thread);
#ifndef WIN32
    for (int i = 0; i < SDR_MAX_UBUFF; i++) {
        libusb_cancel_transfer(dev->usb->transfer[i]);
    }
#endif
    return 1;
}

//------------------------------------------------------------------------------
//  Read of IF data (non-block). Immediately returned with return value 0 if
//  insufficient data received.
//
//  args:
//      dev         (I)   USB device pointer
//      buff        (O)   IF data buffer
//      size        (I)   IF data size to be read (bytes)
//
//  return
//      data size read (0: insufficent data) (bytes)
//
//  notes:
//      If the reader lags behind so far that the unread data may have been
//      overwritten by the USB transfers, the unread data are skipped in a
//      multiple of size, dev->nskip is increased by the skipped bytes and
//      dev->novr is incremented. The reader can keep its sample count
//      consistent with the device by padding the skipped bytes.
//
int sdr_dev_read(sdr_dev_t *dev, uint8_t *buff, int size)
{
    sdr_mutex_lock(&dev->mtx);
    int64_t wp = dev->wp;
    sdr_mutex_unlock(&dev->mtx);
    
    if (wp - dev->rp > BUFF_SIZE - SDR_SIZE_UBUFF) { // raw data buffer overflow
        int64_t n = (wp - dev->rp) / size * size;
        dev->rp += n;
        dev->nskip += n;
        dev->novr++;
        return 0;
    }
    if (wp < dev->rp + size) {
        return 0;
    }
    int rp = (int)(dev->rp % BUFF_SIZE);
    
    if (rp + size <= BUFF_SIZE) {
        memcpy(buff, dev->buff + rp, size);
    } else {
        memcpy(buff, dev->buff + rp, BUFF_SIZE - rp);
        memcpy(buff + BUFF_SIZE - rp, dev->buff, size - BUFF_SIZE + rp);
    }
    dev->rp += size;
    return size;
}

//------------------------------------------------------------------------------
//  Get device info of SDR device.
//
//  args:
//      dev         (I)   SDR device
//      fmt         (O)   IF data format (SDR_FMT_???)
//      fs          (O)   sampling frequency (Hz)
//      fo          (O)   LO frequency of each RF channel (Hz)
//      IO          (O)   sampling type of each RF channel (1:I, 2:IQ)
//      bits        (O)   number of sample bits
//
//  return
//      number of RF channels (0: error)
//
int sdr_dev_get_info(sdr_dev_t *dev, int *fmt, double *fs, double *fo, int *IQ,
    int *bits)
{
    double fss;
    uint8_t data[6];
    int nch = 0;
    
    // read device info and status
    if (!sdr_usb_req(dev->usb, 0, SDR_VR_STAT, 0, data, 6)) {
        return 0;
    }
    int type = (data[3] >> 4) & 1; // 0: Pocket SDR, 1: Spider SDR
    double fx = (((uint16_t)data[1] << 8) + data[2]) * 1e3; // TCXO freq (Hz)
    
    if (type == 1) { // Spider SDR
        *fmt = SDR_FMT_RAW16I;
        nch = data[3] & 0xF;
        for (int i = 0; i < nch; i++) {
            if (!read_MAX2769B_stat(dev, i, fx, &fss, fo + i, IQ + i, bits + i)) {
                return 0;
            }
            if (i == 0) *fs = fss;
        }
    } else { // Pocket SDR FE
        int ver = data[0] >> 4; // 1-2: FE 2CH, 3: FE 4CH, 4: FE 8CH
        *fmt = (ver <= 2) ? SDR_FMT_RAW8 : ((ver <= 3) ? SDR_FMT_RAW16 : SDR_FMT_RAW32);
        nch = (ver <= 2) ? 2 : ((ver <= 3) ? 4 : 8);
        for (int i = 0; i < nch; i++) {
            if (!read_MAX2771_stat(dev, i, fx, &fss, fo + i, IQ + i, bits + i)) {
                return 0;
            }
            if (i == 0) *fs = fss;
        }
    }
    return nch;
}

// test device -----------------------------------------------------------------
static int test_dev(sdr_dev_t *dev, int ch)
{
    uint8_t data[6];
    
    if (!dev->state || !sdr_usb_req(dev->usb, 0, SDR_VR_STAT, 0, data, 6)) {
        return 0;
    }
    int ver = data[0] >> 4, nch = (ver <= 2) ? 2 : ((ver <= 3) ? 4 : 8);
    return ch >= 0 && ch < nch;
}

// set LNA gain of SDR device --------------------------------------------------
int sdr_dev_set_gain(sdr_dev_t *dev, int ch, int gain)
{
    uint8_t reg1[4], reg2[4];
    
    if (!test_dev(dev, ch)) return 0;
    
    // read MAX2771 registers
    if (!sdr_usb_req(dev->usb, 0, SDR_VR_REG_READ, (ch << 8) + 1, reg1, 4) ||
        !sdr_usb_req(dev->usb, 0, SDR_VR_REG_READ, (ch << 8) + 2, reg2, 4)) {
        return 0;
    }
    if (gain > 0) { // manual gain
        reg1[2] = (reg1[2] & ~0x18) + (2 << 3); // AGCMODE = 2
        reg2[0] = (reg2[0] & ~0x0F) + (((gain - 1) >> 2) & 0x0F); // GAININ[5:2]
        reg2[1] = (reg2[1] & ~0xC0) + (((gain - 1) << 6) & 0xC0); // GAININ[1:0]
    } else { // AGC
        reg1[2] = (reg1[2] & ~0x18); // AGCMODE = 0
    }
    // write MAX2771 registers
    return sdr_usb_req(dev->usb, 1, SDR_VR_REG_WRITE, (ch << 8) + 1, reg1, 4) &&
           sdr_usb_req(dev->usb, 1, SDR_VR_REG_WRITE, (ch << 8) + 2, reg2, 4);
}

// get LNA gain of SDR device --------------------------------------------------
int sdr_dev_get_gain(sdr_dev_t *dev, int ch)
{
    uint8_t reg1[4], reg2[4];
    
    if (!test_dev(dev, ch)) return -1;
    
    // read MAX2771 registers
    if (!sdr_usb_req(dev->usb, 0, SDR_VR_REG_READ, (ch << 8) + 1, reg1, 4) ||
        !sdr_usb_req(dev->usb, 0, SDR_VR_REG_READ, (ch << 8) + 2, reg2, 4)) {
        return -1;
    }
    if (((reg1[2] >> 3) & 0x03) == 2) { // manual gain
        return ((reg2[0] & 0x0F) << 2) + (reg2[1] >> 6) + 1;
    } else { // AGC
        return 0;
    }
}

// set IF filter of SDR device -------------------------------------------------
int sdr_dev_set_filt(sdr_dev_t *dev, int ch, double bw, double freq, int order)
{
    static const double freqs[] = {2.5, 8.7, 4.2, 23.4, 36.0, 0, 0, 16.4, -1};
    static const double fstep[] = {0.195, 0.66, 0.355};
    uint8_t reg[4], FBW, FCEN = 0, FCENX = 0, F3OR5 = (uint8_t)order;
    
    if (!test_dev(dev, ch)) return 0;
    
    for (FBW = 0; freqs[FBW] >= 0.0; FBW++) {
        if (fabs(freqs[FBW] - bw) < 0.1) break;
    }
    if (freqs[FBW] < 0.0) return 0;
    
    // read MAX2771 registers
    if (!sdr_usb_req(dev->usb, 0, SDR_VR_REG_READ, (ch << 8) + 0, reg, 4)) {
        return 0;
    }
    if (FBW < 3 && freq > 0.0) {
        FCENX = 1; // bandpass
        FCEN = (uint8_t)(128.0 - freq / fstep[FBW] * 2.0 + 0.5) & 0x7F;
    }
    reg[2] = (reg[2] & ~0x1F) + (FCEN >> 2);
    reg[3] = (reg[3] & ~0x38) + (FBW << 3);
    reg[3] = (reg[3] & ~0x04) + (F3OR5 << 2);
    reg[3] = (reg[3] & ~0xC0) + (FCEN << 6);
    reg[3] = (reg[3] & ~0x02) + (FCENX << 1);
    
    // write MAX2771 registers
    return sdr_usb_req(dev->usb, 1, SDR_VR_REG_WRITE, (ch << 8) + 0, reg, 4);
}

// get IF filter of SDR device -------------------------------------------------
int sdr_dev_get_filt(sdr_dev_t *dev, int ch, double *bw, double *freq,
    int *order)
{
    static const double freqs[] = {2.5, 8.7, 4.2, 23.4, 36.0, 0, 0, 16.4};
    static const double fstep[] = {0.195, 0.66, 0.355};
    uint8_t reg[4];
    
    if (!test_dev(dev, ch)) return 0;
    
    // read MAX2771 registers
    if (!sdr_usb_req(dev->usb, 0, SDR_VR_REG_READ, (ch << 8) + 0, reg, 4)) {
        return 0;
    }
    int FCEN = ((reg[2] & 0x1F) << 2) + (reg[3] >> 6), FBW = (reg[3] >> 3) & 7;
    int F3OR5 = (reg[3] >> 2) & 1, FCENX = (reg[3] >> 1) & 1;
    *bw = freqs[FBW];
    *freq = FCENX == 0 || FBW >= 3 ? 0.0 : (128 - FCEN) / 2.0 * fstep[FBW];
    *order = F3OR5; // 0:5th-order,1:3rd-order
    return 1;
}
