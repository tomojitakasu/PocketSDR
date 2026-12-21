#
#  Pocket SDR Python Library - GNSS SDR Receiver Option Functions
#
#  Author:
#  T.TAKASU
#
#  History:
#  2024-06-10  1.0  new
#  2024-12-30  1.1  update input options, output options, system options
#  2026-07-19  1.2  add low-C/N0 acquisition and tracking options
#  2026-07-24  1.3  support up to 8 output streams with selectable types
#
import os, webbrowser, subprocess
from tkinter import *
from tkinter import ttk
from tkinter import filedialog
import sdr_plot as plt
import sdr_rtk

# constants --------------------------------------------------------------------
MAX_RFCH = 8           # max number of RF channels
MAX_STR  = 8           # max number of output streams
STR_TYPES = ('NMEA', 'RTCM3', 'LOG', 'IF Data') # output stream types
STR_FILE_TYPES = {     # file dialog types by output stream type
    'NMEA'   : [('NMEA File', '*.nmea'), ('All', '*.*')],
    'RTCM3'  : [('RTCM3 File', '*.rtcm3'), ('All', '*.*')],
    'LOG'    : [('Log File', '*.log'), ('All', '*.*')],
    'IF Data': [('Raw IF Log', '*.bin'), ('All', '*.*')]}
BG_COLOR = '#F8F8F8'   # background color
DLG_MARGIN = (20, 15)  # dialog margin
BAND_LINK = 'file://' + os.path.dirname(__file__) + '/../doc/signal_bands.pdf'
SIG_LINK = 'file://' + os.path.dirname(__file__) + '/../doc/signal_IDs.pdf'
FONT = ('Tahoma', 9, 'normal')
F_LO = ('1176.450', '1191.795', '1202.025', '1207.140', '1227.600', '1246.000',
    '1248.060', '1268.520', '1278.750', '1561.098', '1575.420', '1602.000',
    '1600.995', '2492.028')
RO_WIDGETS = (         # widget classes disabled in a reference only dialog
    'TEntry', 'TCombobox', 'TCheckbutton', 'TRadiobutton', 'TButton')

# general object class ---------------------------------------------------------
class Obj: pass

# set background color ---------------------------------------------------------
def set_bgcolor(color):
    global BG_COLOR
    BG_COLOR = color

# set font ---------------------------------------------------------------------
def set_font(font):
    global FONT
    FONT = font

# generate modal dialog --------------------------------------------------------
def modal_dlg_new(root, width, height, title='', nocancel=0):
    dlg = Obj()
    dlg.ok = 0
    dlg.win = Toplevel(bg=BG_COLOR)
    x = root.winfo_x() + (root.winfo_width()  - width ) / 2
    y = root.winfo_y() + (root.winfo_height() - height) / 2
    dlg.win.geometry('%dx%d+%d+%d' % (width, height, x, y)) # place root center
    dlg.win.resizable(width=False, height=False)
    dlg.win.title(title)
    dlg.panel = Frame(dlg.win, bg=BG_COLOR)
    dlg.panel.pack(fill=BOTH, expand=1, padx=DLG_MARGIN[0], pady=DLG_MARGIN[1])
    dlg.btns = Frame(dlg.panel, bg=BG_COLOR)
    dlg.btns.pack(side=BOTTOM, fill=X)
    dlg.btn_cancel = None
    if not nocancel:
        btn2 = ttk.Button(dlg.btns, width=12, padding=(2, 2), text='Cancel')
        btn2.bind('<Button-1>', lambda e: on_modal_dlg_cancel(e, dlg))
        btn2.pack(side=RIGHT, padx=1)
        dlg.btn_cancel = btn2
    btn1 = ttk.Button(dlg.btns, width=12, padding=(2, 2), text='OK')
    btn1.bind('<Button-1>', lambda e: on_modal_dlg_ok(e, dlg))
    btn1.pack(side=TOP if nocancel else RIGHT, padx=1)
    dlg.win.update()
    dlg.win.focus_set()
    dlg.win.grab_set()
    return dlg

# set modal dialog to reference only -------------------------------------------
#   The buttons are bound to <Button-1> which fires even when they are disabled,
#   so their callbacks check the state as well.
def modal_dlg_readonly(dlg, title=''):
    for c in dlg.panel.winfo_children():
        config_widget_disable(c)
    if dlg.btn_cancel != None: # the dialog is left by Cancel or the close box
        dlg.btn_cancel.configure(state=NORMAL)
    dlg.win.title(title + ' (Reference Only)')

# disable input widgets in a widget tree ---------------------------------------
def config_widget_disable(w):
    if w.winfo_class() in RO_WIDGETS or getattr(w, 'ro_dis', 0):
        w.configure(state=DISABLED)
    for c in w.winfo_children():
        config_widget_disable(c)

# modal dialog OK callback -----------------------------------------------------
def on_modal_dlg_ok(e, dlg):
    if e.widget.instate(('disabled',)): return
    dlg.ok = 1
    dlg.win.destroy()

# modal dialog cancel callback -------------------------------------------------
def on_modal_dlg_cancel(e, dlg):
    dlg.win.destroy()

# generate custom button -------------------------------------------------------
def custom_btn_new(parent, label='', font=FONT):
    p = Obj()
    p.panel = Frame(parent, bg='#AAAAAA')
    p.btn = ttk.Label(p.panel, text=label, anchor=CENTER, background='white')
    p.btn.ro_dis = 1 # disabled as a button in a reference only dialog
    p.btn.pack(expand=1, fill=BOTH, padx=1, pady=1)
    p.btn.bind('<Enter>', lambda e: not e.widget.instate(('disabled',)) and
        e.widget.configure(background = '#DDDDDD'))
    p.btn.bind('<Leave>', lambda e: e.widget.configure(background = 'white'))
    return p

# generate linked label --------------------------------------------------------
def link_label_new(parent, text='', link='', font=FONT):
    label = ttk.Label(parent, text=text, foreground='blue', font=font)
    label.bind('<Enter>', lambda e: e.widget.configure(foreground = 'red'))
    label.bind('<Leave>', lambda e: e.widget.configure(foreground = 'blue'))
    label.bind('<Button-1>', lambda e: webbrowser.open(link))
    return label

# generate labels panel --------------------------------------------------------
def labels_panel(parent, labels, xs):
    panel = Frame(parent, height=20, bg=BG_COLOR)
    for i in range(len(labels)):
        ttk.Label(panel, text=labels[i]).place(x=xs[i])
    return panel

# generate option selection panel ----------------------------------------------
def sel_panel_new(parent, label, sels=[], var=None, width=9):
    panel = Frame(parent, bg=BG_COLOR)
    ttk.Label(panel, text=label).pack(side=LEFT, fill=X)
    ttk.Combobox(panel, width=width, values=sels, textvariable=var,
        justify=CENTER, font=FONT).pack(side=RIGHT)
    panel.pack(fill=X, padx=(10, 4), pady=(3, 1))
    return panel

# generate option input panel --------------------------------------------------
def inp_panel_new(parent, label, var=None, width=10, pwidth=300, justify=RIGHT):
    panel = Frame(parent, width=pwidth, bg=BG_COLOR)
    panel.pack()
    ttk.Label(panel, text=label).pack(side=LEFT, fill=X, padx=2)
    ttk.Entry(panel, width=width, justify=justify, textvariable=var,
        font=FONT).pack(side=RIGHT, padx=2)
    panel.pack(fill=X, padx=(8, 4), pady=2)
    return panel

# generate option path panel ---------------------------------------------------
def path_panel_new(parent, label, out=0, var_path=None, var_ena=None, types=[],
    var_extra=None, text_extra=''):
    panel = Frame(parent, bg=BG_COLOR)
    row = Frame(panel, bg=BG_COLOR)
    row.pack(fill=X, pady=2)
    if var_ena != None:
        ttk.Checkbutton(row, text=label, variable=var_ena).pack(side=LEFT)
    else:
        ttk.Label(row, text=label).pack(side=LEFT)
    if var_extra != None:
        ttk.Checkbutton(row, text=text_extra, variable=var_extra).pack(
            side=RIGHT, padx=(0, 4))
    panel1 = Frame(panel, bg=BG_COLOR)
    panel1.pack(fill=X, pady=(0, 2))
    p = custom_btn_new(panel1, ' ... ')
    p.panel.pack(side=RIGHT, padx=2, pady=1)
    inp = ttk.Entry(panel1, textvariable=var_path, font=FONT)
    inp.pack(side=LEFT, expand=1, fill=X)
    p.btn.bind('<Button-1>', lambda e: on_path_btn_push(e, panel, var_path, out,
        types))
    panel.pack(fill=X, padx=(10, 2), pady=2)
    return panel

# option path button push callback ---------------------------------------------
def on_path_btn_push(e, p, var, out=0, types=()):
    if e.widget.instate(('disabled',)): return
    if out:
        path = filedialog.asksaveasfilename(parent=p, title='Output File Path',
            filetypes=types)
    else:
        path = filedialog.askopenfilename(parent=p, title='Input File Path',
            filetypes=types, initialfile=var.get())
    if path != '':
        var.set(path)

# set state of all widgets in panel --------------------------------------------
def config_panel_state(p, state):
    for c in p.winfo_children():
        if c.winfo_class() == 'Frame':
            config_panel_state(c, state)
        else:
            c.configure(state=state)

# generate input option variables ---------------------------------------------
def inp_opt_new(opt_p=None):
    fo_def = ['1568.000', '1227.600', '1176.450', '1278.750', '1602.000',
        '1246.000', '1207.140', '1268.520']
    opt = Obj()
    opt.inps = ('RF Frontend', 'IF Data')
    opt.types = ('Pocket SDR FE', 'USRP (uhd)', 'LimeSDR (lime)',
        'LimeSDR (limesuiteng)', 'BladeRF (bladerf)', 'RTL-SDR (rtlsdr)',
        'Pluto-SDR (plutosdr)', 'Airspy (airspy)')
    opt.fmts = ('INT8', 'INT8X2', 'RAW8', 'RAW16', 'RAW16I', 'RAW32', 'CS8',
        'CS16')
    opt.IQs = ('IQ', 'I')
    opt.bitss = ('2', '3')
    opt.inp = IntVar()
    opt.type = StringVar()
    opt.dev = StringVar()
    opt.conf_ena = IntVar()
    opt.conf_path = StringVar()
    opt.fmt = StringVar()
    opt.fo = [StringVar() for i in range(MAX_RFCH)]
    opt.IQ = [StringVar() for i in range(MAX_RFCH)]
    opt.bits = [StringVar() for i in range(MAX_RFCH)]
    opt.lpf_bw = [StringVar() for i in range(MAX_RFCH)]
    opt.fs = StringVar()
    opt.str_path = StringVar()
    opt.toff = StringVar()
    opt.tscale = StringVar()
    opt.dev_opt = StringVar()
    if opt_p != None:
        opt.inp.set(opt_p.inp.get())
        opt.type.set(opt_p.type.get())
        opt.dev.set(opt_p.dev.get())
        opt.conf_ena.set(opt_p.conf_ena.get())
        opt.conf_path.set(opt_p.conf_path.get())
        opt.fmt.set(opt_p.fmt.get())
        opt.fs.set(opt_p.fs.get())
        for i in range(len(opt.fo)):
            opt.fo[i].set(opt_p.fo[i].get())
            opt.IQ[i].set(opt_p.IQ[i].get())
            opt.bits[i].set(opt_p.bits[i].get())
            opt.lpf_bw[i].set(opt_p.lpf_bw[i].get())
        opt.str_path.set(opt_p.str_path.get())
        opt.toff.set(opt_p.toff.get())
        opt.tscale.set(opt_p.tscale.get())
        opt.dev_opt.set(opt_p.dev_opt.get())
    else:
        opt.type.set(opt.types[0])
        opt.fmt.set(opt.fmts[0])
        opt.fs.set('24.000')
        for i in range(len(opt.fo)):
            opt.fo[i].set(fo_def[i])
            opt.IQ[i].set(opt.IQs[0])
            opt.bits[i].set(opt.bitss[0])
            opt.lpf_bw[i].set('0.0')
        opt.toff.set('0.0')
        opt.tscale.set('1.0')
    return opt

# generate output option variables ---------------------------------------------
def out_opt_new(opt_p=None):
    opt = Obj()
    opt.log = ('TIME', 'POS', 'ATT', 'OBS', 'NAV', 'SAT', 'CH', 'EPH', 'ALM',
        'LOG', 'SENS', 'AJ', 'AJW')
    opt.path_ena = [IntVar() for i in range(MAX_STR)]
    opt.str_type = [StringVar() for i in range(MAX_STR)]
    opt.path = [StringVar() for i in range(MAX_STR)]
    opt.log_sel = [IntVar() for s in opt.log]
    opt.array_sep = IntVar()
    if opt_p != None:
        for i in range(MAX_STR):
            opt.path_ena[i].set(opt_p.path_ena[i].get())
            opt.str_type[i].set(opt_p.str_type[i].get())
            opt.path[i].set(opt_p.path[i].get())
        for i in range(len(opt.log_sel)):
            opt.log_sel[i].set(opt_p.log_sel[i].get())
        opt.array_sep.set(opt_p.array_sep.get())
    else:
        for i in range(MAX_STR):
            # defaults keep the former fixed assignment for streams 1-4
            opt.str_type[i].set(STR_TYPES[i] if i < len(STR_TYPES) else
                STR_TYPES[0])
        for i in range(len(opt.log_sel)):
            opt.log_sel[i].set(0 if i in (2, 6, 7, 8) else 1)
    return opt

# generate signal option variables ---------------------------------------------
def sig_opt_new(opt_p=None):
    satno_def = ('1-32', '-7-6/1-27', '1-36', '1-9', '1-63', '1-14', '120-158')
    opt = Obj()
    opt.sys = ('GPS', 'GLONASS', 'Galileo', 'QZSS', 'BeiDou', 'NavIC', 'SBAS')
    opt.sig = (
        ('L1CA', 'L1CD', 'L1CP', 'L2CM', 'L5I', 'L5Q'),
        ('G1CA', 'G1OCD', 'G1OCP', 'G2CA', 'G2OCP', 'G3OCD', 'G3OCP'),
        ('E1B', 'E1C', 'E5AI', 'E5AQ', 'E5ABQ', 'E5BI', 'E5BQ', 'E6B', 'E6C'),
        ('L1CA', 'L1CB', 'L1CD', 'L1CP', 'L1S', 'L2CM', 'L5I', 'L5Q', 'L5SI',
         'L5SIV', 'L5SQ', 'L5SQV', 'L6D', 'L6E'),
        ('B1I', 'B1CD', 'B1CP', 'B2AD', 'B2AP', 'B2I', 'B2BI', 'B3I'),
        ('I1SD', 'I1SP', 'I5S', 'ISS'), ('L1CA', 'L5I', 'L5Q'))
    opt.sys_sel = [IntVar() for s in opt.sys]
    opt.satno = [StringVar() for s in opt.sys]
    opt.sig_sel = [[IntVar() for s in opt.sig[i]] for i in range(len(opt.sig))]
    opt.sig_satno = StringVar()
    opt.sig_rfch = StringVar()
    if opt_p != None:
        for i in range(len(opt.sys_sel)):
            opt.sys_sel[i].set(opt_p.sys_sel[i].get())
            opt.satno[i].set(opt_p.satno[i].get())
            for j in range(len(opt.sig_sel[i])):
                opt.sig_sel[i][j].set(opt_p.sig_sel[i][j].get())
        opt.sig_satno.set(opt_p.sig_satno.get())
        opt.sig_rfch.set(opt_p.sig_rfch.get())
    else:
        for i in range(len(opt.satno)):
            opt.satno[i].set(satno_def[i])
    return opt

# generate system option variables ---------------------------------------------
def sys_opt_new(opt_p=None):
    opt = Obj()
    opt.epoch = StringVar()
    opt.lag_epoch = StringVar()
    opt.el_mask = StringVar()
    opt.t_lock_pvt = StringVar()
    opt.err_cn0 = StringVar()
    opt.pvt_rfch = StringVar()
    opt.acq_mode = StringVar()
    opt.sp_corr = StringVar()
    opt.sp_corr_mboc = StringVar()
    opt.t_acq = StringVar()
    opt.t_acq_ext = StringVar()
    opt.t_coh = StringVar()
    opt.t_dll = StringVar()
    opt.b_dll = StringVar()
    opt.b_pll = StringVar()
    opt.b_fll_w = StringVar()
    opt.b_fll_n = StringVar()
    opt.max_dop = StringVar()
    opt.thres_cn0_l = StringVar()
    opt.thres_cn0_ext = StringVar()
    opt.thres_cn0_u = StringVar()
    opt.thres_pli = StringVar()
    opt.lost_th = StringVar()
    opt.bump_jump = StringVar()
    opt.max_acq = StringVar()
    opt.fftw_wisdom_path = StringVar()
    opt.rcv_options = StringVar()
    if opt_p != None:
        opt.epoch.set(opt_p.epoch.get())
        opt.lag_epoch.set(opt_p.lag_epoch.get())
        opt.el_mask.set(opt_p.el_mask.get())
        opt.t_lock_pvt.set(opt_p.t_lock_pvt.get())
        opt.err_cn0.set(opt_p.err_cn0.get())
        opt.pvt_rfch.set(opt_p.pvt_rfch.get())
        opt.acq_mode.set(opt_p.acq_mode.get())
        opt.sp_corr.set(opt_p.sp_corr.get())
        opt.sp_corr_mboc.set(opt_p.sp_corr_mboc.get())
        opt.t_acq.set(opt_p.t_acq.get())
        opt.t_acq_ext.set(opt_p.t_acq_ext.get())
        opt.t_coh.set(opt_p.t_coh.get())
        opt.t_dll.set(opt_p.t_dll.get())
        opt.b_dll.set(opt_p.b_dll.get())
        opt.b_pll.set(opt_p.b_pll.get())
        opt.b_fll_w.set(opt_p.b_fll_w.get())
        opt.b_fll_n.set(opt_p.b_fll_n.get())
        opt.max_dop.set(opt_p.max_dop.get())
        opt.thres_cn0_l.set(opt_p.thres_cn0_l.get())
        opt.thres_cn0_ext.set(opt_p.thres_cn0_ext.get())
        opt.thres_cn0_u.set(opt_p.thres_cn0_u.get())
        opt.thres_pli.set(opt_p.thres_pli.get())
        opt.lost_th.set(opt_p.lost_th.get())
        opt.bump_jump.set(opt_p.bump_jump.get())
        opt.max_acq.set(opt_p.max_acq.get())
        opt.fftw_wisdom_path.set(opt_p.fftw_wisdom_path.get())
        opt.rcv_options.set(opt_p.rcv_options.get())
    else:
        opt.epoch.set('1.0')
        opt.lag_epoch.set('0.8')
        opt.el_mask.set('15')
        opt.t_lock_pvt.set('5')
        opt.err_cn0.set('0')
        opt.pvt_rfch.set('ALL')
        opt.acq_mode.set('Full')
        opt.sp_corr.set('0.25')
        opt.sp_corr_mboc.set('0')
        opt.t_acq.set('0.02')
        opt.t_acq_ext.set('0.1')
        opt.t_coh.set('0.02')
        opt.t_dll.set('0.02')
        opt.b_dll.set('0.5')
        opt.b_pll.set('10.0')
        opt.b_fll_w.set('10.0')
        opt.b_fll_n.set('5.0')
        opt.max_dop.set('5000')
        opt.thres_cn0_l.set('34.0')
        opt.thres_cn0_ext.set('30.0')
        opt.thres_cn0_u.set('25.0')
        opt.thres_pli.set('0.25')
        opt.lost_th.set('4')
        opt.bump_jump.set('OFF')
        opt.max_acq.set('4.0')
    return opt

# set system options to default values -----------------------------------------
def sys_opt_set_default(opt):
    opt_def = sys_opt_new()
    
    for key, val in vars(opt_def).items():
        getattr(opt, key).set(val.get())

# generate array option variables ----------------------------------------------
def array_opt_new(opt_p=None):
    opt = Obj()
    opt.no_array = StringVar()
    opt.aj_ch = StringVar()
    opt.aj_ref = StringVar()
    opt.ena_ele = [IntVar() for i in range(MAX_RFCH)]
    opt.posx = [StringVar() for i in range(MAX_RFCH)]
    opt.posy = [StringVar() for i in range(MAX_RFCH)]
    opt.posz = [StringVar() for i in range(MAX_RFCH)]
    if opt_p != None:
        opt.no_array.set(opt_p.no_array.get())
        opt.aj_ch.set(opt_p.aj_ch.get())
        opt.aj_ref.set(opt_p.aj_ref.get())
        for i in range(MAX_RFCH):
            opt.ena_ele[i].set(opt_p.ena_ele[i].get())
            opt.posx[i].set(opt_p.posx[i].get())
            opt.posy[i].set(opt_p.posy[i].get())
            opt.posz[i].set(opt_p.posz[i].get())
    else:
        opt.no_array.set('0')
        opt.aj_ch.set('NONE')
        opt.aj_ref.set('1')
        for i in range(MAX_RFCH):
            opt.ena_ele[i].set(0)
            opt.posx[i].set('0.0000')
            opt.posy[i].set('0.0000')
            opt.posz[i].set('0.0000')
    return opt

# save options -----------------------------------------------------------------
def save_opts(file, inp_opt, out_opt, sig_opt, sys_opt, array_opt):
    try:
        f = open(file, 'w')
        save_opt('inp_opt', inp_opt, f)
        save_opt('out_opt', out_opt, f)
        save_opt('sig_opt', sig_opt, f)
        save_opt('sys_opt', sys_opt, f)
        save_opt('array_opt', array_opt, f)
        f.close()
    except:
        print('options save error: %s' % (file))

# save option ------------------------------------------------------------------
def save_opt(opt_name, opt, f):
    f.write('[%s]\n' % (opt_name))
    for key, val in vars(opt).items():
        write_opt(f, key, val)

# write option -----------------------------------------------------------------
def write_opt(f, key, val):
    class_name = val.__class__.__name__
    if class_name == 'IntVar':
        f.write('%s=%d\n' % (key, val.get()))
    elif class_name == 'StringVar':
        f.write('%s=%s\n' % (key, val.get()))
    elif class_name == 'list':
        for i in range(len(val)):
            write_opt(f, key + '@%d' % (i), val[i])

# load options -----------------------------------------------------------------
def load_opts(file, inp_opt, out_opt, sig_opt, sys_opt, array_opt):
    try:
        f = open(file, 'r')
        txt = f.readlines()
        load_opt('inp_opt', inp_opt, txt)
        load_opt('out_opt', out_opt, txt)
        load_opt('sig_opt', sig_opt, txt)
        load_opt('sys_opt', sys_opt, txt)
        load_opt('array_opt', array_opt, txt)
        f.close()
    except:
        print('options load error: %s' % (file))

# load option ------------------------------------------------------------------
def load_opt(opt_name, opt, txt):
    flag = 0
    for s in txt:
        if s[0] == '[':
            flag = s[:-1] == '[' + opt_name + ']'
            continue
        if not flag:
            continue
        ss = s[:-1].split('=', 1)
        sss = ss[0].split('@')
        for key, val in vars(opt).items():
            if key == sss[0]:
                if len(sss) == 1:
                    read_opt(val, ss[1])
                elif len(sss) == 2:
                    read_opt(val[int(sss[1])], ss[1])
                elif len(sss) == 3:
                    read_opt(val[int(sss[1])][int(sss[2])], ss[1])

# read option ------------------------------------------------------------------
def read_opt(val, opt):
    class_name = val.__class__.__name__
    if class_name == 'IntVar':
        val.set(int(opt))
    elif class_name == 'StringVar':
        val.set(opt)

# show Input Options dialog ----------------------------------------------------
def inp_opt_dlg(root, opt, readonly=0):
    opt_new = inp_opt_new(opt)
    title = 'Input Options'
    dlg = modal_dlg_new(root, 510, 600, title)
    panel = Frame(dlg.panel, width=450, bg=BG_COLOR)
    panel.pack(fill=X, pady=4)
    ttk.Label(panel, text='Input Source').pack(side=LEFT, padx=4)
    btn1 = ttk.Radiobutton(panel, text=opt.inps[0], var=opt_new.inp, value=0)
    btn2 = ttk.Radiobutton(panel, text=opt.inps[1], var=opt_new.inp, value=1)
    btn2.pack(side=RIGHT, padx=(15, 75))
    btn1.pack(side=RIGHT, padx=15)
    p1 = rf_opt_panel_new(dlg.panel, opt_new)
    p2 = if_opt_panel_new(dlg.panel, opt_new)
    p3 = ch_opt_panel_new(dlg.panel, opt_new)
    p4 = Frame(dlg.panel, bg=BG_COLOR)
    p4.pack(fill=X)
    text = '* Automatically configured if <Path>.tag file exists.\n' + \
        '** -GAIN=gain_dB -BW=bandwidth_MHz\n'
    ttk.Label(p4, text=text, anchor=N).pack(fill=X)
    inp_opt_enable_update(opt_new.inp.get(), p1, p2, p3, p4)
    btn1.bind('<Button-1>', lambda e: on_inp_select(e, 0, p1, p2, p3, p4))
    btn2.bind('<Button-1>', lambda e: on_inp_select(e, 1, p1, p2, p3, p4))
    sel1 = p1.winfo_children()[1].winfo_children()[1]
    if readonly: modal_dlg_readonly(dlg, title)
    root.wait_window(dlg.win)
    return opt_new if dlg.ok else opt

# input source select callback -------------------------------------------------
def on_inp_select(e, sel, p1, p2, p3, p4):
    if e.widget.instate(('disabled',)): return
    inp_opt_enable_update(sel, p1, p2, p3, p4)

# update input options enable --------------------------------------------------
def inp_opt_enable_update(sel, p1, p2, p3, p4):
    config_panel_state(p1, DISABLED if sel else NORMAL)
    config_panel_state(p2, NORMAL if sel else DISABLED)
    if sel:
        fmt = p3.winfo_children()[0].winfo_children()[1].get()

# generate RF Frontend options panel -------------------------------------------
def rf_opt_panel_new(parent, opt):
    panel = Frame(parent, bg=BG_COLOR, relief=GROOVE, borderwidth=2)
    ttk.Label(panel, text=opt.inps[0], justify=LEFT).pack(fill=X, padx=2, pady=2)
    sel_panel_new(panel, 'Device Type', sels=opt.types, var=opt.type,
        width=19)
    panel1 = Frame(panel, bg=BG_COLOR)
    panel1.pack(fill=X)
    ttk.Label(panel1, text='Device Selection (Blank: Any)'). pack(side=LEFT,
        padx=(10, 4), pady=2)
    inp_panel_new(panel1, 'USB Bus/Port', opt.dev).pack(side=RIGHT, padx=(4, 2))
    path_panel_new(panel, 'Device Configuration File', var_path=opt.conf_path,
        var_ena=opt.conf_ena, types=[('Config File', '*.conf'), ('All', '*.*')])
    panel.pack(fill=X, pady=2)
    return panel

# generate IF Data options panel -----------------------------------------------
def if_opt_panel_new(parent, opt):
    panel = Frame(parent, width=300, height=300, bg=BG_COLOR, relief=GROOVE,
        borderwidth=2)
    ttk.Label(panel, text=opt.inps[1]).pack(fill=X, padx=2, pady=2)
    path_panel_new(panel, 'Path (file: local_path, addr:port: TCP client)',
        var_path=opt.str_path, types=[('Raw IF Data', '*.bin'), ('All', '*.*')])
    p1 = Frame(panel, bg=BG_COLOR)
    p1.pack(fill=X)
    inp_panel_new(p1, 'Time Offset (s)', opt.toff, width=10).pack(side=LEFT)
    inp_panel_new(p1, 'Time Scale', opt.tscale, width=10).pack(
        side=RIGHT, padx=(0, 28))
    panel.pack(fill=X, pady=2)
    return panel

# generate channel options panel -----------------------------------------------
def ch_opt_panel_new(parent, opt):
    panel = Frame(parent, height=300, bg=BG_COLOR, relief=GROOVE,
        borderwidth=2)
    panel.pack(fill=X, pady=2)
    p1 = sel_panel_new(panel, 'IF Data Format*', opt.fmts, opt.fmt)
    p1.pack(pady=(4, 2))
    p2 = p1.winfo_children()[1]
    inp_panel_new(panel, 'Sampling Rate (Msps)*', opt.fs)
    inp_panel_new(panel, 'Device Options**', opt.dev_opt, width=80,
        justify=LEFT)
    panel1 = Frame(panel, bg=BG_COLOR)
    panel1.pack(fill=X, pady=(4, 0))
    label = 'RF_CH  LO_MHz*  I/IQ*  Bits* LPF_MHz'
    ttk.Label(panel1, text=label).pack(side=LEFT, padx=(4, 0))
    ttk.Label(panel1, text=label).pack(side=RIGHT, padx=(0, 2))
    panel2 = Frame(panel, bg=BG_COLOR)
    panel2.pack(side=LEFT, pady=2)
    panel3 = Frame(panel, bg=BG_COLOR)
    panel3.pack(side=RIGHT, pady=2)
    n = MAX_RFCH // 2
    for ch in range(0, n):
        rfch_opt_panel_new(panel2, ch, opt)
    for ch in range(n, MAX_RFCH):
        rfch_opt_panel_new(panel3, ch, opt)
    return panel

# generate RF channel options panel --------------------------------------------
def rfch_opt_panel_new(parent, ch, opt):
    panel = Frame(parent, bg=BG_COLOR)
    ttk.Label(panel, text=' %d' % (ch + 1)).pack(side=LEFT, padx=(0, 2))
    ttk.Entry(panel, width=4, justify=RIGHT, textvariable=opt.lpf_bw[ch],
        font=FONT).pack(side=RIGHT, padx=1)
    ttk.Combobox(panel, width=2, justify=CENTER, values=opt.bitss,
        textvariable=opt.bits[ch], font=FONT).pack(side=RIGHT, padx=1)
    ttk.Combobox(panel, width=3, justify=CENTER, values=opt.IQs,
        textvariable=opt.IQ[ch], font=FONT).pack(side=RIGHT, padx=1)
    ttk.Combobox(panel, width=8, justify=RIGHT, values=F_LO, height=len(F_LO),
        textvariable=opt.fo[ch], font=FONT).pack(side=RIGHT, padx=1)
    panel.pack(fill=X, padx=(4, 2))
    return panel

# expand time keywords in a path with the current GPST -------------------------
def rep_path_time(path):
    if '%' not in path:
        return path
    ep = [int(e) for e in sdr_rtk.time2epoch(sdr_rtk.utc2gpst(sdr_rtk.timeget()))]
    reps = (('%Y', '%04d' % ep[0]), ('%y', '%02d' % (ep[0] % 100)),
        ('%m', '%02d' % ep[1]), ('%d', '%02d' % ep[2]), ('%h', '%02d' % ep[3]),
        ('%M', '%02d' % ep[4]), ('%S', '%02d' % ep[5]))
    for k, v in reps:
        path = path.replace(k, v)
    return path

# convert RTCM3 file to RINEX with convbin -------------------------------------
def rtcm3_to_rinex(status, file):
    convbin = os.path.join(os.path.dirname(__file__), '..', 'bin', 'convbin')
    if os.name == 'nt':
        convbin += '.exe'
    status.config(text='Converting: ' + file + ' ...')
    status.update_idletasks()
    try:
        subprocess.run([convbin, '-r', 'rtcm3', file], check=True)
        status.config(text='Generated: ' + os.path.splitext(file)[0] + '.obs/.nav')
    except Exception as e:
        status.config(text='Conversion failed: ' + file)

# callback on button To RINEX --------------------------------------------------
def on_to_rinex(e, path, status):
    if e.widget.instate(('disabled',)): return
    init_dir = os.path.dirname(rep_path_time(path.split('::')[0]))
    file = filedialog.askopenfilename(parent=e.widget.master,
        title='RTCM3 File to Convert to RINEX', initialdir=init_dir,
        filetypes=[('RTCM3 File', '*.rtcm3'), ('All', '*.*')])
    if file != '':
        rtcm3_to_rinex(status, file)

# generate output stream panel ---------------------------------------------------
def str_panel_new(parent, opt, i):
    panel = Frame(parent, bg=BG_COLOR)
    ttk.Checkbutton(panel, text='%d' % (i + 1), variable=opt.path_ena[i],
        command=lambda: on_str_ena_change(panel, opt, i)).pack(side=LEFT)
    panel.box = ttk.Combobox(panel, width=7, values=STR_TYPES,
        textvariable=opt.str_type[i], justify=CENTER, font=FONT)
    panel.box.pack(side=LEFT, padx=(2, 4))
    p = custom_btn_new(panel, ' ... ')
    p.panel.pack(side=RIGHT, padx=2, pady=1)
    panel.btn = p.btn
    panel.inp = ttk.Entry(panel, textvariable=opt.path[i], font=FONT)
    panel.inp.pack(side=LEFT, expand=1, fill=X)
    p.btn.bind('<Button-1>', lambda e: on_str_path_btn_push(e, panel, opt, i))
    panel.pack(fill=X, padx=(10, 2), pady=1)
    on_str_ena_change(panel, opt, i)
    return panel

# output stream enable change callback --------------------------------------------
def on_str_ena_change(p, opt, i):
    ena = opt.path_ena[i].get()
    p.box.configure(state='readonly' if ena else DISABLED)
    p.inp.configure(state=NORMAL if ena else DISABLED)
    p.btn.configure(state=NORMAL if ena else DISABLED)

# output stream path button push callback ----------------------------------------
def on_str_path_btn_push(e, p, opt, i):
    if e.widget.instate(('disabled',)): return
    if not opt.path_ena[i].get(): return
    types = STR_FILE_TYPES.get(opt.str_type[i].get(), [('All', '*.*')])
    path = filedialog.asksaveasfilename(parent=p, title='Output File Path',
        filetypes=types)
    if path != '':
        opt.path[i].set(path)

# get first enabled RTCM3 output stream path -------------------------------------
def rtcm3_path(opt):
    for i in range(MAX_STR):
        if opt.path_ena[i].get() and opt.str_type[i].get() == 'RTCM3':
            return opt.path[i].get()
    return ''

# show Output Options dialog ---------------------------------------------------
def out_opt_dlg(root, opt, readonly=0):
    texts = ('Output Streams (File: local_path[::S=tint], TCP: [addr]:port)',
        'Output Receiver Log Types', 'Keywords Replacement in Path',
        '%Y=Year(yyyy) %y=year(yy) %m=month(mm) %d=day(dd) %h=hour(00-23)',
        '%M=minute(00-59) %S=second(00-59)')
    opt_new = out_opt_new(opt)
    title = 'Output Options'
    dlg = modal_dlg_new(root, 600, 500, title)
    panel1 = Frame(dlg.panel, bg=BG_COLOR, relief=GROOVE, borderwidth=2)
    panel1.pack(fill=X, pady=2)
    ttk.Label(panel1, text=texts[0], justify=LEFT).pack(fill=X, padx=10,
        pady=(4, 2))
    for i in range(MAX_STR):
        str_panel_new(panel1, opt_new, i)
    ttk.Checkbutton(panel1, text='RF CH Separation (RTCM3)',
        variable=opt_new.array_sep).pack(anchor=W, padx=10, pady=(2, 4))
    panel2 = Frame(dlg.panel, bg=BG_COLOR, relief=GROOVE, borderwidth=2)
    panel2.pack(fill=X, pady=2)
    ttk.Label(panel2, text=texts[1], justify=LEFT).pack(fill=X, padx=10, pady=2)
    n = len(opt_new.log_sel)
    cols = 10
    panel3 = Frame(panel2, bg=BG_COLOR)
    panel3.pack(anchor=W, padx=6, pady=4)
    for i, (label, var) in enumerate(zip(opt_new.log, opt_new.log_sel)):
        ttk.Checkbutton(panel3, text=label, variable=var
            ).grid(row=i // cols, column=i % cols, sticky=W, padx=4)
    panel4 = Frame(dlg.panel, bg=BG_COLOR, relief=GROOVE, borderwidth=2)
    panel4.pack(fill=X, pady=2)
    ttk.Label(panel4, text=texts[2], justify=LEFT).pack(fill=X, padx=10, pady=2)
    ttk.Label(panel4, text=texts[3], justify=LEFT).pack(fill=X, padx=26, pady=2)
    ttk.Label(panel4, text=texts[4], justify=LEFT).pack(fill=X, padx=26, pady=(2, 8))
    status = ttk.Label(dlg.panel, text='', foreground='blue', anchor=N)
    status.pack(fill=X, expand=1, pady=(4,12))
    btn_rnx = ttk.Button(dlg.btns, width=12, padding=(2, 2), text='To RINEX')
    btn_rnx.pack(side=LEFT, padx=1)
    btn_rnx.bind('<Button-1>', lambda e: on_to_rinex(e, rtcm3_path(opt_new), status))
    if readonly: modal_dlg_readonly(dlg, title)
    root.wait_window(dlg.win)
    return opt_new if dlg.ok else opt

# show Signal Options dialog ---------------------------------------------------
def sig_opt_dlg(root, opt, readonly=0):
    opt_new = sig_opt_new(opt)
    title = 'Signal Options'
    dlg = modal_dlg_new(root, 480, 620, title)
    panel1 = Frame(dlg.panel, width=450, bg=BG_COLOR, relief=GROOVE, borderwidth=2)
    sig_panels = []
    ttk.Button(dlg.btns, width=12, padding=(2, 2), text='Set All',
        command=lambda: sig_opt_set_all(sig_panels, opt_new, 1)).pack(side=LEFT,
        padx=1)
    ttk.Button(dlg.btns, width=12, padding=(2, 2), text='Unset All',
        command=lambda: sig_opt_set_all(sig_panels, opt_new, 0)).pack(side=LEFT,
        padx=1)
    panel1.pack(pady=2)
    labels_panel(panel1, ('System', 'Satellite No'), (20, 90)).pack(fill=X, pady=(4, 2))
    link_label_new(panel1, text='GNSS Signals', link=SIG_LINK, font=FONT).place(x=265, y=4)
    for i in range(len(opt_new.sys)):
        ttk.Separator(panel1, orient=HORIZONTAL).pack(fill=X, pady=(0, 2))
        panel = sig_opt_panel(panel1, opt_new, i)
        panel.pack(padx=(10, 4), pady=(4, 2))
        sig_panels.append(panel)
    panel2 = Frame(dlg.panel, width=450, bg=BG_COLOR, relief=GROOVE, borderwidth=2)
    panel2.pack(fill=X, pady=2)
    ttk.Label(panel2, text='Satellite No Assignments ([<sys>:]<sig>:<prn>[-<prn>][,...][ ...])').pack(
        fill=X, padx=10, pady=4)
    inp_panel_new(panel2, '', opt_new.sig_satno, width=500, justify=LEFT).pack(
        padx=(0, 4), pady=(2, 6))
    ttk.Label(panel2, text='RF CH Assignments (<sig>:<ch>[-<ch>][,...][ ...])').pack(
        fill=X, padx=10, pady=4)
    inp_panel_new(panel2, '', opt_new.sig_rfch, width=500, justify=LEFT).pack(
        padx=(0, 4), pady=(2, 6))
    if readonly: modal_dlg_readonly(dlg, title)
    root.wait_window(dlg.win)
    return opt_new if dlg.ok else opt

# generate Signal Option panel -------------------------------------------------
def sig_opt_panel(root, opt, i):
    var = opt.sys_sel[i]
    state = NORMAL if var.get() else DISABLED
    ns = len(opt.sig[i])
    h = height=24 + (ns - 1) // 4 * 20
    panel = Frame(root, width=445, height=h, bg=BG_COLOR)
    ttk.Checkbutton(panel, width=8, text=opt.sys[i], variable=var,
        command=lambda: on_sig_opt_change(panel, var)).place(x=0, y=0)
    ttk.Entry(panel, width=9, justify=CENTER, textvariable=opt.satno[i],
        state=state, font=FONT).place(x=80, y=0)
    for j in range(ns):
        x, y = 165 + (j % 4) * 64, (j // 4) * 20
        ttk.Checkbutton(panel, width=8, text=opt.sig[i][j], state=state,
            variable=opt.sig_sel[i][j]).place(x=x, y=y)
    return panel

# signal option change callback -------------------------------------------------
def on_sig_opt_change(p, var):
    for c in p.winfo_children()[1:]:
        c.configure(state=NORMAL if var.get() else DISABLED)

# set all signal options on/off ------------------------------------------------
def sig_opt_set_all(panels, opt, state):
    for var in opt.sys_sel:
        var.set(state)
    for sig_sel in opt.sig_sel:
        for var in sig_sel:
            var.set(state)
    for i, panel in enumerate(panels):
        on_sig_opt_change(panel, opt.sys_sel[i])

# show System Options dialog ---------------------------------------------------
def sys_opt_dlg(root, opt, readonly=0):
    labels = ('Epoch Interval for PVT (s)', 'Max Epoch Lag for PVT (s)',
        'Elevation Mask for PVT (\xb0)', 'Correlator Spacing (chip)',
        'Integration for Acquisition (s)', 'Integration for Assisted Acq (s)',
        'Integration for DLL (s)', 'Coherent Integration for Pilot (s)',
        'DLL Loop Filter BW (Hz)', 'PLL Loop Filter BW (Hz)',
        'FLL Loop Filter BW Wide (Hz)', 'FLL Loop Filter BW Narrow (Hz)',
        'Max Doppler Freq to Search (Hz)', 'C/N0 Thres for Lock (dB-Hz)',
        'C/N0 Thres for Assisted Acq (dB-Hz)', 'C/N0 Thres for Lost (dB-Hz)',
        'Bump Jump for BOC Modulation', 'Signal Acquisition Mode',
        'Max Code Len for Direct Acq (ms)', 'Carrier Lock Threshold (PLI)',
        'Lost Decision Count (windows)', 'RF CH for PVT')
    opt_new = sys_opt_new(opt)
    title = 'System Options'
    dlg = modal_dlg_new(root, 660, 581, title)
    ttk.Button(dlg.btns, width=12, padding=(2, 2), text='Set Default',
        command=lambda: sys_opt_set_default(opt_new)).pack(side=LEFT, padx=1)
    panel1 = Frame(dlg.panel, bg=BG_COLOR, relief=GROOVE, borderwidth=2)
    panel1.pack(fill=X, pady=2, ipady=1)
    sel_panel_new(panel1, labels[0], sels=('0.1', '0.2', '0.5', '1.0', '2.0',
        '5.0'), var=opt_new.epoch, width=7)
    sel_panel_new(panel1, labels[1], sels=('0.1', '0.2', '0.5', '1.0', '2.0'),
        var=opt_new.lag_epoch, width=7)
    sel_panel_new(panel1, labels[2], sels=('5', '10', '15', '20', '25', '30'),
        var=opt_new.el_mask, width=7)
    sel_panel_new(panel1, 'Minimum Lock Time for PVT (s, 0 = off)',
        sels=('0', '1', '2', '5', '10', '15', '30'), var=opt_new.t_lock_pvt, width=7)
    sel_panel_new(panel1, 'PVT Range Error at 44 dB-Hz (m, 0 = off)',
        sels=('0', '0.5', '1', '2', '3', '5'), var=opt_new.err_cn0, width=7)
    sel_panel_new(panel1, labels[21], sels=['ALL'] + ['%d' % (i + 1)
        for i in range(MAX_RFCH * 2)], var=opt_new.pvt_rfch, width=7)
    panel2 = Frame(dlg.panel, bg=BG_COLOR, relief=GROOVE, borderwidth=2)
    panel2.pack(fill=X, pady=2, ipady=1)
    panel2a = Frame(panel2, bg=BG_COLOR)
    panel2a.pack(side=LEFT, expand=1, fill=BOTH)
    panel2b = Frame(panel2, bg=BG_COLOR)
    panel2b.pack(side=LEFT, expand=1, fill=BOTH)
    sel_panel_new(panel2a, labels[3], sels=('0.05', '0.1', '0.15', '0.2', '0.25',
        '0.5', '0.75', '1.0'), var=opt_new.sp_corr, width=7)
    sel_panel_new(panel2a, 'MBOC Spacing (chip, 0 = inherit)',
        sels=('0', '0.05', '0.083333', '0.1', '0.125', '0.15', '0.2', '0.25'),
        var=opt_new.sp_corr_mboc, width=7)
    sel_panel_new(panel2a, labels[4], sels=('0.01', '0.02', '0.05', '0.1', '0.2'),
        var=opt_new.t_acq, width=7)
    sel_panel_new(panel2a, labels[5], sels=('0.01', '0.02', '0.05', '0.1', '0.2'),
        var=opt_new.t_acq_ext, width=7)
    sel_panel_new(panel2a, labels[6], sels=('0.005', '0.01', '0.02', '0.05',
        '0.1', '0.2'), var=opt_new.t_dll, width=7)
    sel_panel_new(panel2a, labels[7], sels=('0.005', '0.01', '0.02', '0.05',
        '0.1', '0.2'), var=opt_new.t_coh, width=7)
    sel_panel_new(panel2a, labels[8], sels=('0.1', '0.2', '0.3', '0.4', '0.5',
        '0.75', '1.0'), var=opt_new.b_dll, width=7)
    sel_panel_new(panel2a, labels[9], sels=('1.0', '2.5', '5.0', '7.5', '10.0',
        '15.0', '20.0'), var=opt_new.b_pll, width=7)
    sel_panel_new(panel2a, labels[10], sels=('1.0', '2.5', '5.0', '7.5', '10.0',
        '15.0', '20.0'), var=opt_new.b_fll_w, width=7)
    sel_panel_new(panel2a, labels[11], sels=('1.0', '2.5', '5.0', '7.5', '10.0',
        '15.0', '20.0'), var=opt_new.b_fll_n, width=7)
    sel_panel_new(panel2b, labels[12], sels=('3000', '5000', '7000', '10000',
        '15000', '20000'), var=opt_new.max_dop, width=7)
    sel_panel_new(panel2b, labels[13], sels=('30.0', '31.0', '32.0', '33.0',
        '34.0', '35.0', '36.0'), var=opt_new.thres_cn0_l, width=7)
    sel_panel_new(panel2b, labels[14], sels=('25.0', '26.0', '27.0', '28.0',
        '29.0', '30.0', '31.0', '32.0'), var=opt_new.thres_cn0_ext, width=7)
    sel_panel_new(panel2b, labels[15], sels=('18.0', '19.0', '20.0', '21.0', '22.0',
        '23.0', '24.0', '25.0', '27.0', '30.0'), var=opt_new.thres_cn0_u, width=7)
    sel_panel_new(panel2b, labels[19], sels=('0.1', '0.15', '0.2', '0.25',
        '0.3', '0.35', '0.4'), var=opt_new.thres_pli, width=7)
    sel_panel_new(panel2b, labels[20], sels=('1', '2', '3', '4', '5', '6'),
        var=opt_new.lost_th, width=7)
    sel_panel_new(panel2b, labels[16], sels=('OFF', 'ON'), var=opt_new.bump_jump,
        width=7)
    sel_panel_new(panel2b, labels[17], sels=('Full', 'Fast'),
        var=opt_new.acq_mode, width=7)
    sel_panel_new(panel2b, labels[18], sels=('1.0', '2.0', '5.0', '10.0', '20.0'),
        var=opt_new.max_acq, width=7)
    path_panel_new(dlg.panel, 'FFTW Wisdom Path', out=0,
        var_path=opt_new.fftw_wisdom_path)
    ttk.Label(dlg.panel, text='Receiver Options').pack(fill=X, padx=10, pady=4)
    inp_panel_new(dlg.panel, '', opt_new.rcv_options, width=100, justify=LEFT).pack(
        padx=(0, 4), pady=(2, 6))
    if readonly: modal_dlg_readonly(dlg, title)
    root.wait_window(dlg.win)
    return opt_new if dlg.ok else opt

# show Array Options dialog ----------------------------------------------------
def array_opt_dlg(root, opt, geom_load=None, geom_save=None, readonly=0,
    has_aj=False):
    opt_new = array_opt_new(opt)
    title = 'Array Options'
    dlg = modal_dlg_new(root, 420, 644 if has_aj else 590, title)
    sel_panel_new(dlg.panel, 'Number of Array CH',
        sels=['%d' % n for n in range(9)], var=opt_new.no_array, width=8)
    if has_aj:
        sel_panel_new(dlg.panel, 'Anti-Jamming (PI) Array CH',
            sels=['NONE'] + ['%d' % (MAX_RFCH + n + 1) for n in range(8)],
            var=opt_new.aj_ch, width=8)
        sel_panel_new(dlg.panel, 'PI Reference RF CH',
            sels=['%d' % (n + 1) for n in range(MAX_RFCH)], var=opt_new.aj_ref,
            width=8)
    w, h, r = 380, 220, 0.135
    plot = plt.plot_new(dlg.panel, w, h, margin=(0, 0, 0, 0),
        xlim=(-r * w / h, r * w / h), ylim=(-r, r))
    plot.c.pack(pady=2)
    btn_row = Frame(dlg.panel, bg=BG_COLOR)
    btn1 = ttk.Button(btn_row, width=9, padding=(2, 2), text='Update')
    btn1.pack(side=RIGHT)
    btn4 = ttk.Button(btn_row, width=9, padding=(2, 2), text='Clear')
    btn4.pack(side=RIGHT, padx=(0, 4))
    btn2 = ttk.Button(btn_row, width=9, padding=(2, 2), text='Load...')
    btn2.pack(side=LEFT, padx=(0, 4))
    btn3 = ttk.Button(btn_row, width=9, padding=(2, 2), text='Save...')
    btn3.pack(side=LEFT, padx=(0, 4))
    btn_row.pack(fill=X, pady=2)
    panel1 = Frame(dlg.panel, bg=BG_COLOR, relief=GROOVE, borderwidth=2)
    panel2 = Frame(panel1, bg=BG_COLOR)
    ttk.Label(panel2, text='RF CH').pack(side=LEFT, pady=2)
    ttk.Label(panel2, text='POSX            POSY             POSZ      '
        ).pack(side=RIGHT, pady=2)
    panel2.pack(fill=X, padx=(10, 4))
    for ch in range(MAX_RFCH):
        ant_ele_opt_panel_new(panel1, plot, ch, opt_new).pack(fill=X, pady=2)
    panel1.pack(fill=X, pady=2, ipady=1)
    btn1.bind('<Button-1>', lambda e: on_btn_update_push(e, plot, opt_new))
    btn2.bind('<Button-1>', lambda e: on_btn_geom_load_push(e, dlg, plot,
        opt_new, geom_load))
    btn3.bind('<Button-1>', lambda e: on_btn_geom_save_push(e, dlg, opt_new,
        geom_save))
    btn4.bind('<Button-1>', lambda e: on_btn_clear_push(e, plot, opt_new))
    plot.c.bind('<Configure>', lambda e: on_show_ant_ele_plot(e, plot, opt_new))
    if readonly: modal_dlg_readonly(dlg, title)
    root.wait_window(dlg.win)
    return opt_new if dlg.ok else opt

# button geometry load push callback -------------------------------------------
def on_btn_geom_load_push(e, dlg, plot, opt, geom_load):
    if e.widget.instate(('disabled',)) or geom_load is None: return
    file = filedialog.askopenfilename(parent=dlg.win,
        title='Load Array Geometry',
        filetypes=[('Geometry', '*.geom'), ('All', '*.*')])
    if not file: return
    pos = geom_load(file, MAX_RFCH)
    for i, (x, y, z) in enumerate(pos):
        opt.posx[i].set('%.4f' % x)
        opt.posy[i].set('%.4f' % y)
        opt.posz[i].set('%.4f' % z)
        opt.ena_ele[i].set(1)
    for i in range(len(pos), MAX_RFCH):
        opt.ena_ele[i].set(0)
    plot_ant_ele(plot, opt)

# button geometry save push callback -------------------------------------------
def on_btn_geom_save_push(e, dlg, opt, geom_save):
    if e.widget.instate(('disabled',)) or geom_save is None: return
    n = 0
    for i in range(MAX_RFCH):
        if opt.ena_ele[i].get(): n = i + 1
    if n == 0: return
    file = filedialog.asksaveasfilename(parent=dlg.win,
        title='Save Array Geometry', defaultextension='.geom',
        filetypes=[('Geometry', '*.geom'), ('All', '*.*')])
    if not file: return
    try:
        flat = []
        for i in range(n):
            flat += [float(opt.posx[i].get()), float(opt.posy[i].get()),
                float(opt.posz[i].get())]
    except ValueError:
        return
    geom_save(file, flat)

# generate antenna element options panel ---------------------------------------
def ant_ele_opt_panel_new(parent, plot, ch, opt):
    panel = Frame(parent, bg=BG_COLOR)
    btn = ttk.Checkbutton(panel, text='CH%d' % (ch + 1), variable=opt.ena_ele[ch],
        command=lambda: plot_ant_ele(plot, opt))
    btn.pack(side=LEFT)
    ttk.Label(panel, text='m').pack(side=RIGHT, padx=2)
    ttk.Entry(panel, width=10, justify=RIGHT, textvariable=opt.posz[ch],
        font=FONT).pack(side=RIGHT, padx=2)
    ttk.Entry(panel, width=10, justify=RIGHT, textvariable=opt.posy[ch],
        font=FONT).pack(side=RIGHT, padx=2)
    ttk.Entry(panel, width=10, justify=RIGHT, textvariable=opt.posx[ch],
        font=FONT).pack(side=RIGHT, padx=2)
    panel.pack(fill=X, padx=(10, 4))
    return panel

# antenna elements plot show callback ------------------------------------------
def on_show_ant_ele_plot(e, plot, opt):
    plot_ant_ele(plot, opt)

# button update push callback --------------------------------------------------
def on_btn_update_push(e, plot, opt):
    plot_ant_ele(plot, opt)

# button clear push callback ---------------------------------------------------
def on_btn_clear_push(e, plot, opt):
    if e.widget.instate(('disabled',)): return
    for ch in range(MAX_RFCH):
        opt.posx[ch].set('0.0000')
        opt.posy[ch].set('0.0000')
        opt.posz[ch].set('0.0000')
    plot_ant_ele(plot, opt)

# plot antenna elements --------------------------------------------------------
def plot_ant_ele(plot, opt):
   dx = 0.05 # grid interval
   plt.plot_clear(plot)
   fcolor = plt.FG_COLOR
   gcolor = plt.GR_COLOR
   for i in range(-6, 7):
       plt.plot_poly(plot, [i * dx, i * dx], plot.yl, gcolor)
       plt.plot_poly(plot, plot.xl, [i * dx, i * dx], gcolor)
   plt.plot_circle(plot, 0, 0, 0.13, color=gcolor)
   plt.plot_circle(plot, 0, 0, 0.0951, color=gcolor)
   for ch in range(MAX_RFCH):
      if opt.ena_ele[ch].get():
          x = float(opt.posx[ch].get())
          y = float(opt.posy[ch].get())
          plt.plot_circle(plot, x, y, 0.022, color=fcolor)
          plt.plot_text(plot, x, y, '%d' % (ch + 1), color=fcolor)
   plot_ant_mark(plot, 0, plot.yl[1] - 0.01, fcolor)

# plot antenna mark ------------------------------------------------------------
def plot_ant_mark(plot, x, y, color):
    dx, dy = (0, 0.005, -0.005, 0), (0.004, -0.004, -0.004, 0.004)
    plt.plot_poly(plot, [x + d for d in dx], [y + d for d in dy], color=color,
        fill=color)
