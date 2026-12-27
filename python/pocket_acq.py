#!/usr/bin/env python3
#
#  Pocket SDR Python AP - GNSS Signal Acquisition
#
#  Author:
#  T.TAKASU
#
#  History:
#  2021-12-01  1.0  new
#  2021-12-05  1.1  add signals: G1CA, G2CA, B1I, B2I, B1CD, B1CP, B2AD, B2AP,
#                   B2BI, B3I
#  2021-12-15  1.2  add option: -d, -nz, -np
#  2022-01-20  1.3  add signals: I5S
#                   add option: -l, -s
#  2022-02-17  1.4  add option: -h
#  2024-12-19  1.5  add option: -IQ
#
import sys, time
import numpy as np
import matplotlib as mpl
import matplotlib.pyplot as plt
import sdr_func, sdr_code

mpl.rcParams['toolbar'] = 'None';
mpl.rcParams['font.size'] = 9

# constants --------------------------------------------------------------------
T_AQC = 0.010        # non-coherent integration time for acquisition (s)
THRES_CN0 = 38.0     # threshold to lock (dB-Hz)
T_QP_COH = 2e-3      # E5AQP coherent fold length (s) = 31 * 330/5.115e6
NP_QP    = 660       # E5AQP folded grid size (2 bins per QP chip)
ESC_COL = '\033[34m' # ANSI escape color = blue
ESC_RES = '\033[0m'  # ANSI escape reset

# show usage -------------------------------------------------------------------
def show_usage():
    print('Usage: pocket_acq.py [-sig sig] [-prn prn[,...]] [-tint tint]')
    print('       [-toff toff] [-f freq] [-fi freq] [-IQ] [-fmt fmt] [-d freq]')
    print('       [-nz] [-np] [-s] [-p] [-l] [-3d] file')

# show signal type IDs ---------------------------------------------------------
def show_sigid():
    print('Signal type IDs (sig):')
    print('       L1CA   GPS, QZSS, SBAS L1C/A')
    print('       L1CB   QZSS L1C/B')
    print('       L1CD   GPS, QZSS L1C-D')
    print('       L1CP   GPS, QZSS L1C-P')
    print('       L1S    QZSS L1S')
    print('       L2CM   GPS, QZSS L2C-M')
    print('       L5I    GPS, QZSS, SBAS L5-I')
    print('       L5Q    GPS, QZSS, SBAS L5-Q')
    print('       L5SI   QZSS L5S-I (normal mode)')
    print('       L5SQ   QZSS L5S-Q (normal mode)')
    print('       L5SIV  QZSS L5S-I (verification mode)')
    print('       L5SQV  QZSS L5S-Q (verification mode)')
    print('       L6D    QZSS L6D')
    print('       L6E    QZSS L6E')
    print('       G1CA   GLONASS L1C/A')
    print('       G2CA   GLONASS L2C/A')
    print('       G3OCD  GLONASS L3OCd')
    print('       G3OCP  GLONASS L3OCp')
    print('       E1B    Galileo E1-B')
    print('       E1C    Galileo E1-C')
    print('       E5AI   Galileo E5a-I')
    print('       E5AQ   Galileo E5a-Q')
    print('       E5AQP  Galileo E5a-QP (quasi-pilot, 330 chip / 64.5 us)')
    print('       E5BI   Galileo E5b-I')
    print('       E5BQ   Galileo E5b-Q')
    print('       E6B    Galileo E6-B')
    print('       E6C    Galileo E6-C')
    print('       B1I    BDS B1I')
    print('       B1CD   BDS B1C-D')
    print('       B1CP   BDS B1C-P')
    print('       B2I    BDS B2I')
    print('       B2AD   BDS B2a-D')
    print('       B2AP   BDS B2a-P')
    print('       B2BI   BDS B2b-I')
    print('       B3I    BDS B3I')
    print('       I1SD   NavIC L1-SPS-D')
    print('       I1SP   NavIC L1-SPS-P')
    print('       I5S    NavIC L5-SPS')
    print('       ISS    NavIC S-SPS')

# search signals ---------------------------------------------------------------
def search_sig(sig, prn, data, fs, fi, max_dop, zero_pad):
    # generate code
    code = sdr_code.gen_code(sig, prn)
    
    if len(code) == 0:
        return [], [0.0], [0.0], (0, 0), 0.0, 0.0
    
    # shift IF frequency for GLONASS FDMA
    fi = sdr_func.shift_freq(sig, prn, fi)
    
    # generate code FFT
    T = sdr_code.code_cyc(sig)
    N = int(fs * T + 0.5)
    code_fft = sdr_code.gen_code_fft(code, T, 0.0, fs, N, N if zero_pad else 0)
    
    # doppler search bins
    fds = sdr_func.dop_bins(T, 0.0, max_dop)
    
    # parallel code search and non-coherent integration
    P = np.zeros((len(fds), N), dtype='float32')
    for i in range(0, len(data) - len(code_fft) + 1, N):
        P += sdr_func.search_code(code_fft, T, data, i, fs, fi, fds)
    
    # max correlation power and C/N0
    P_max, ix, cn0 = sdr_func.corr_max(P, T)
    
    coffs = np.arange(N, dtype='float32') / fs
    dop = sdr_func.fine_dop(P.T[ix[1]], fds, ix[0])
    
    return P / P_max, fds, coffs, ix, cn0, dop

# search E5AQP signal (folded PCPS) --------------------------------------------
def search_sig_qp(prn, data, fs, fi, max_dop, T_total):
    Tq = 330 / 5.115e6
    code = sdr_code.gen_code('E5AQP', prn)
    if len(code) == 0:
        return [], [0.0], [0.0], (0, 0), 0.0, 0.0

    # build folded code replica on Np grid and its conjugated FFT
    Np = NP_QP
    code_res = np.zeros(Np, dtype='float32')
    for i in range(Np):
        code_res[i] = code[int(i * 330 / Np)]
    code_fft = np.conj(np.fft.fft(code_res))

    # one coherent fold = T_QP_COH; non-coherent count derived from T_total
    Tcoh = T_QP_COH
    N    = int(round(fs * Tcoh))
    fds  = np.arange(-max_dop, max_dop + 0.5 / Tcoh, 0.5 / Tcoh)
    nblk = max(1, int(len(data) // N))
    if nblk * N > len(data):
        nblk -= 1

    # QP-period phase per raw sample (use absolute sample index; fs*Tq not integer)
    n     = np.arange(N)

    P = np.zeros((len(fds), Np), dtype='float32')
    for b in range(nblk):
        phase = ((b * N + n) / (fs * Tq)) % 1.0
        p     = phase * Np
        j     = p.astype(np.int64)
        a     = (p - j).astype('float32')
        j1    = (j + 1) % Np
        w0    = (np.float32(1.0) - a)
        w1    = a
        for i, fd in enumerate(fds):
            z = sdr_func.mix_carr(data, b * N, N, fs, fi + fd, 0.0)
            zr, zi = z.real, z.imag
            re = (np.bincount(j,  weights=w0 * zr, minlength=Np) +
                  np.bincount(j1, weights=w1 * zr, minlength=Np))
            im = (np.bincount(j,  weights=w0 * zi, minlength=Np) +
                  np.bincount(j1, weights=w1 * zi, minlength=Np))
            fold = (re + 1j * im).astype('complex64')
            C = np.fft.ifft(np.fft.fft(fold) * code_fft)
            P[i] += (C.real ** 2 + C.imag ** 2).astype('float32')

    P_max, ix, cn0 = sdr_func.corr_max(P, Tcoh)
    coffs = np.arange(Np, dtype='float32') * Tq / Np   # code offset (s), mod Tq
    dop   = sdr_func.fine_dop(P.T[ix[1]], fds, ix[0])
    return P / P_max, fds, coffs, ix, cn0, dop

# plot C/N0 --------------------------------------------------------------------
def plot_cn0(ax, cn0, prns, fc):
    thres = THRES_CN0
    x = np.arange(len(cn0))
    y = cn0
    ax.bar(x[y <  thres], y[y <  thres], color='gray', width=0.6)
    ax.bar(x[y >= thres], y[y >= thres], color=fc    , width=0.6)
    ax.grid(True, lw=0.4)
    ax.set_xlim([x[0] - 0.5, x[-1] + 0.5])
    plt.xticks(x, ['%d' % (prn) for prn in prns])
    ax.set_ylim([30, 50])
    ax.set_xlabel('PRN Number')
    ax.set_ylabel('C/N0 (dB-Hz)')

# plot correlation 3D ----------------------------------------------------------
def plot_corr_3d(ax, P, dops, coffs, ix, fc):
    x, y = np.meshgrid(coffs * 1e3, dops)
    z = P / np.mean(P) * 0.015
    #ax.plot_wireframe(x, y, z, rstride=1, cstride=0, color=fc, lw=0.3, alpha=0.8)
    ax.plot_surface(x, y, z, rstride=1, cstride=1, cmap='Greys', vmax=2, lw=0.1, edgecolor='k')
    #ax.plot_surface(x, y, z, rstride=1, cstride=1, cmap='Blues', vmax=2, lw=0.1, edgecolor='b')
    ax.set_xlim([x[0][0], x[0][-1]])
    ax.set_ylim([y[0][0], y[-1][0]])
    ax.set_zlim([0, 1])
    ax.set_xlabel('Code Offset (ms)')
    ax.set_ylabel('Doppler Frequency (Hz)')
    ax.set_zlabel('Correlation Power')
    ax.set_box_aspect((1, 1, 0.6))
    ax.xaxis.set_pane_color((1, 1, 1, 0))
    ax.yaxis.set_pane_color((1, 1, 1, 0))
    ax.xaxis._axinfo["grid"]['color'] =  (1, 1, 1, 0)
    ax.yaxis._axinfo["grid"]['color'] =  (1, 1, 1, 0)
    ax.zaxis._axinfo["grid"]['color'] =  (1, 1, 1, 0)
    ax.view_init(20, -50)

# plot correlation power -------------------------------------------------------
def plot_corr_pow(ax, P, f, fc):
    x = np.arange(len(P)) / f
    y = P
    ax.plot(x, y, '-', color='grey', lw=0.5)
    ax.plot(x, y, '.', color=fc, ms=3)
    ax.grid(True, lw=0.4)
    ax.set_xlim([x[0], x[-1]])
    ax.set_ylim([0, 1])
    ax.set_ylabel('Correlation Power')

# plot correlation peak ---------------------------------------------------------
def plot_corr_peak(ax, x, y, xl, fc):
    ax.plot(x, y, '-', color='gray', lw=0.5)
    ax.plot(x, y, '.', color=fc, ms=3)
    ax.grid(True, lw=0.4)
    ax.set_xlim(xl)
    ax.set_ylim([0, 1])
    ax.set_ylabel('Correlation Power')

# add text annotation in plot --------------------------------------------------
def add_text(ax, x, y, text, color='k'):
    ax.text(x, y, text, ha='right', va='top', color=color,
        transform=ax.transAxes)

#-------------------------------------------------------------------------------
#
#   Synopsis
# 
#     pocket_aqc.py [-sig sig] [-prn prn[,...]] [-tint tint] [-toff toff]
#         [-f freq] [-fi freq] [-IQ] [-d freq] [-nz] [-np] [-s] [-p] [-l] [-3d]
#         file
# 
#   Description
# 
#     Search GNSS signals in digital IF data and plot signal search results.
#     If single PRN number by -prn option, it plots correlation power and
#     correlation shape of the specified GNSS signal. If multiple PRN numbers
#     specified by -prn option, it plots C/N0 for each PRN.
# 
#   Options ([]: default)
#  
#     -sig sig
#         GNSS signal type ID (L1CA, L2CM, ...). See below for details. [L1CA]
# 
#     -prn prn[,...]
#         PRN numbers of the GNSS signal separated by ','. A PRN number can be a
#         PRN number range like 1-32 with start and end PRN numbers. For GLONASS
#         FDMA signals (G1CA, G2CA), the PRN number is treated as FCN (frequency
#         channel number). [1]
# 
#     -tint tint
#         Integration time in ms to search GNSS signals. [code cycle]
# 
#     -toff toff
#         Time offset from the start of digital IF data in ms. [0.0]
# 
#     -f freq
#         Sampling frequency of digital IF data in MHz. [12.0]
#
#     -fi freq
#         IF frequency of digital IF data in MHz. The IF frequency is equal 0,
#         the IF data is treated as IQ-sampling without -IQ option (zero-IF).
#         [0.0]
#
#     -IQ
#         IQ-sampling even if the IF frequency is not equal 0.
#
#     -fmt fmt
#         On-disk IF sample format. [INT8]
#           INT8   : signed byte, real-sampling (also IQ-sampling with -IQ /
#                    zero -fi).
#           INT8X2 : interleaved signed byte, IQ-sampling, Q stored with
#                    PocketSDR sign convention (file Q is negated). Forces IQ=2.
#           CS16   : interleaved signed int16, IQ-sampling, Q polarity opposite
#                    of INT8X2 (standard SoapySDR convention). Forces IQ=2.
#
#     -d freq
#         Max Doppler frequency to search the signal in Hz. [5000.0]
#
#     -nz
#         Disalbe zero-padding for circular colleration to search the signal.
#         [enabled]
#
#     -b step
#         Doppler search step (Hz) [auto]
#
#     -np
#         Disable plot even with single PRN number. [enabled]
#
#     -s
#         Short output mode. [long output]
#
#     -p
#         Plot correlation powers with correlation peak graph.
#
#     -l
#         Plot correlation powers along Doppler frequencies.
#
#     -3d
#         Plot correlation powers in a 3D-plot.
#
#     -h
#         Show usage and signal type IDs
#
#     file
#         File path of the input digital IF data. The format should be a series of
#         int8_t (signed byte) for real-sampling (I-sampling) or interleaved int8_t
#         for complex-sampling (IQ-sampling). PocketSDR and AP pocket_dump can be
#         used to capture such digital IF data.
#
#   GNSS signal type IDs
#
#
if __name__ == '__main__':
    window = 'PocketSDR - GNSS SIGNAL ACQUISITION'
    size = (9, 6)
    sig, prns = 'L1CA', [1]
    fs, fi, IQ, T, toff = 12e6, 0.0, 2, T_AQC, 0.0
    fmt = 'INT8'
    max_dop, step_dop = 5000.0, 0.5
    opt = [0, False, True, False, False]
    fc, bc = 'darkblue', 'w'
    rect0 = [0.08, 0.09, 0.84, 0.85]
    rect1 = [0.08, 0.53, 0.84, 0.41]
    rect2 = [0.08, 0.07, 0.84, 0.41]
    rect3 = [0, -0.05, 1, 1.25]
    file = ''
    label = 'PRN'
    
    i = 1
    while i < len(sys.argv):
        if sys.argv[i] == '-sig':
            i += 1
            sig = sys.argv[i]
        elif sys.argv[i] == '-prn':
            i += 1
            prns = sdr_func.parse_nums(sys.argv[i])
        elif sys.argv[i] == '-tint':
            i += 1
            T = float(sys.argv[i]) * 1e-3
        elif sys.argv[i] == '-toff':
            i += 1
            toff = float(sys.argv[i]) * 1e-3
        elif sys.argv[i] == '-f':
            i += 1
            fs = float(sys.argv[i]) * 1e6
        elif sys.argv[i] == '-fi':
            i += 1
            fi = float(sys.argv[i]) * 1e6
            IQ = 2 if fi == 0 else 1
        elif sys.argv[i] == '-IQ':
            IQ = 2;
        elif sys.argv[i] == '-fmt':
            i += 1
            fmt = sys.argv[i].upper()
            if fmt == 'CS16':
                IQ = 2
        elif sys.argv[i] == '-d':
            i += 1
            max_dop = float(sys.argv[i])
        elif sys.argv[i] == '-p':
            opt[0] = 1
        elif sys.argv[i] == '-l':
            opt[0] = 2
        elif sys.argv[i] == '-3d':
            opt[1] = True
        elif sys.argv[i] == '-nz':
            opt[2] = False
        elif sys.argv[i] == '-np':
            opt[3] = True
        elif sys.argv[i] == '-s':
            opt[4] = True
        elif sys.argv[i] == '-b':
            i += 1
            step_dop = float(sys.argv[i])
        elif sys.argv[i] == '-h':
            show_usage()
            show_sigid()
            exit()
        elif sys.argv[i][0] == '-':
            show_usage()
            exit()
        else:
            file = sys.argv[i];
        i += 1
    
    if file == '':
        print('Specify input file.')
        exit()
    
    Tcode = sdr_code.code_cyc(sig) # code cycle (s)
    if Tcode <= 0:
        print('Invalid signal %s.' % (sig))
        exit()

    # integration time (s)
    if sig == 'E5AQP':
        pass # E5AQP keeps T as non-coherent total; coherent fold fixed at T_QP_COH
    elif T < Tcode or sig[:2] == 'L6':
        T = Tcode

    # Doppler bin step
    sdr_func.DOP_STEP = step_dop

    if sig == 'G1CA' or sig == 'G2CA':
        label = 'FCN'

    # code offset display unit (E5AQP code cycle is 64.5 us -> show in us)
    if sig == 'E5AQP':
        coff_scale, coff_unit = 1e6, 'us'
    else:
        coff_scale, coff_unit = 1e3, 'ms'
    
    try:
        # read IF data
        data = sdr_func.read_data(file, fs, IQ, T + Tcode, toff, fmt=fmt)
        
        if not opt[3]:
            fig = plt.figure(window, figsize=size)
            ax0 = fig.add_axes(rect0)
            ax0.axis('off')
        t = time.time()
        
        if len(prns) > 1:
            cn0 = np.zeros(len(prns))
            for i in range(len(prns)):
                if sig == 'E5AQP':
                    P, dops, coffs, ix, cn0[i], dop = search_sig_qp(prns[i],
                        data, fs, fi, max_dop=max_dop, T_total=T)
                else:
                    P, dops, coffs, ix, cn0[i], dop = search_sig(sig, prns[i],
                        data, fs, fi, max_dop=max_dop, zero_pad=opt[2])

                if opt[4]: # short output mode
                    print('%d %.0f' % (prns[i], cn0[i]))
                else:
                    print('%sSIG= %-4s, %s= %3d, COFF= %8.5f %-2s, DOP= %5.0f Hz, C/N0= %4.1f dB-Hz%s' % \
                        (ESC_COL if cn0[i] >= THRES_CN0 else '',
                         sig, label, prns[i], coffs[ix[1]] * coff_scale, coff_unit,
                         dop, cn0[i],
                         ESC_RES if cn0[i] >= THRES_CN0 else ''))
            
            if not opt[3]:
                ax1 = fig.add_axes(rect0, facecolor=bc)
                plot_cn0(ax1, cn0, prns, fc)
                ax0.set_title('SIG = %s, FILE = %s' % (sig, file), fontsize=10)
        else:
            if sig == 'E5AQP':
                P, dops, coffs, ix, cn0, dop = search_sig_qp(prns[0], data, fs,
                    fi, max_dop=max_dop, T_total=T)
                axis_f    = NP_QP / (330 / 5.115e6) / 1e6 # bins per us
                chips_f   = NP_QP / 330                   # bins per E5AQP chip
            else:
                P, dops, coffs, ix, cn0, dop = search_sig(sig, prns[0], data,
                    fs, fi, max_dop=max_dop, zero_pad=opt[2])
                axis_f    = fs / 1e3                      # samples per ms
                chips_f   = fs * Tcode / sdr_code.code_len(sig)
            text = 'COFF=%.5f%s, DOP=%.0fHz, C/N0=%.1fdB-Hz' % \
                   (coffs[ix[1]] * coff_scale, coff_unit, dop, cn0)
            if opt[3]: # text
                if opt[4]: # short output mode
                    print('%d %.0f' % (prns[0], cn0))
                else:
                    print('%sSIG= %-4s, %s= %3d, COFF= %8.5f %-2s, DOP= %5.0f Hz, C/N0= %4.1f dB-Hz%s' % \
                        (ESC_COL if cn0 >= THRES_CN0 else '',
                         sig, label, prns[0], coffs[ix[1]] * coff_scale, coff_unit,
                         dop, cn0,
                         ESC_RES if cn0 >= THRES_CN0 else ''))
                exit()
            elif opt[1]: # plot 3D
                ax1 = fig.add_axes(rect3, projection='3d', facecolor='None')
                plot_corr_3d(ax1, P, dops, coffs, ix, fc)
                add_text(ax0, 0.98, 0.96, text, color=fc)
            elif opt[0]: # plot power + peak/doppler
                ax1 = fig.add_axes(rect1, facecolor=bc)
                plot_corr_pow(ax1, P[ix[0]], axis_f, fc)
                add_text(ax1, 1.04, -0.04, '(%s)' % (coff_unit))
                add_text(ax1, 0.98, 0.94, text, color=fc)
                ax2 = fig.add_axes(rect2, facecolor=bc)
                if opt[0] == 1:
                    coff = (np.arange(len(coffs)) - ix[1]) / chips_f
                    plot_corr_peak(ax2, coff, P[ix[0]], [-4.5, 4.5], fc)
                    ax2.vlines(0.0, 0.0, 1.0, color=fc, lw=0.4)
                    add_text(ax2, 0.98, 0.94, 'Code Offset')
                    add_text(ax2, 1.04, -0.04, '(chip)')
                else:
                    plot_corr_peak(ax2, dops, P.T[ix[1]], [dops[0], dops[-1]], fc)
                    ax2.vlines(dop, 0.0, 1.0, color=fc, lw=0.4)
                    add_text(ax2, 0.98, 0.94, 'Doppler Frequency')
                    add_text(ax2, 1.04, -0.04, '(Hz)')
            else: # plot power
                ax1 = fig.add_axes(rect0, facecolor=bc)
                plot_corr_pow(ax1, P[ix[0]], axis_f, fc)
                ax1.set_xlabel('Code Offset (%s)' % (coff_unit))
                add_text(ax1, 0.98, 0.97, text)
            
            ax0.set_title('SIG = %s, %s = %d, FILE = %s' % \
                (sig, label, prns[0], file), fontsize=10)
        
        if not opt[4]:
            print('TIME = %.3f s' % (time.time() - t))
        plt.show()
    
    except KeyboardInterrupt:
        exit()
