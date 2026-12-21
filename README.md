
# **Pocket SDR - An Open-Source GNSS SDR,<br> ver. 0.23**

<div style="text-align: right;">
<strong>2026-12-21</strong>
</div>

---

## **Overview**

**Pocket SDR** is an open-source Global Navigation Satellite System (GNSS) receiver based
on software-defined radio (SDR) technology. It consists of RF frontend devices named
**Pocket SDR FE**, utilities for these devices, and GNSS SDR applications (APs) written
in Python, C, and C++. It supports almost all signals for **GPS**, **GLONASS**, **Galileo**,
**QZSS**, **BeiDou**, **NavIC**, and **SBAS**.

The Pocket SDR FE device includes 2, 4, or 8 RF frontend channels, supporting the
GNSS L1 band (1525 - 1610 MHz) or L2/L5/L6 bands (1160 - 1290 MHz). For these signal bands, refer to [**GNSS Signal Bands**](https://github.com/tomojitakasu/PocketSDR/blob/master/doc/signal_bands.pdf). Each RF channel
of the Pocket SDR FE device provides IF (intermediate-frequency) bandwidth of up to 36 MHz. The ADC sampling rate can be configured up to 32 Msps (FE 2CH) or 48 Msps (FE 4CH and FE 8CH).

Pocket SDR also includes utility programs to configure the Pocket SDR FE devices,
capture, and dump digitized IF data.
Additionally, Pocket SDR provides GNSS SDR APs to display the PSD (power spectrum density) of captured IF data, search for GNSS signals, track these signals, decode navigation data, and generate PVT (position, velocity, and time) solutions.
These utilities and APs are compatible with **Windows**, **Linux**, **Raspberry Pi OS**, **macOS**, and other environments.

The supported GNSS signals by Pocket SDR are as follows. For details on these signals and Pocket SDR signal IDs, refer to
[**GNSS Signals**](https://github.com/tomojitakasu/PocketSDR/blob/master/doc/signal_IDs.pdf).

* **GPS**: L1C/A, L1C-D, L1C-P, L2C-M, L5-I, L5-Q
* **GLONASS**: L1C/A (L1OF), L2C/A (L2OF), L1OCd, L1OCp, L2OCp, L3OCd, L3OCp
* **Galileo**: E1-B, E1-C, E5a-I, E5a-Q, E5b-I, E5b-Q, E5AltBOC (E5abQ), E6-B, E6-C
* **QZSS**: L1C/A, L1C/B, L1C-D, L1C-P, L1S, L2C-M, L5-I, L5-Q, L5S-I, L5S-Q, L6D, L6E
* **BeiDou**: B1I, B1C-D, B1C-P, B2a-D, B2a-P, B2I, B2b-I, B3I
* **NavIC**: L1-SPS-D, L1-SPS-P, L5-SPS, S-SPS (`ISS`, external IF data only)
* **SBAS**: L1C/A, L5-I, L5-Q

These utilities and APs are written in Python, C, and C++ in a compact and modular way,
making them easy to modify for adding custom algorithms.

In addition to the Pocket SDR FE devices, Pocket SDR supports third-party
SDR hardware (**USRP**, **LimeSDR**, **bladeRF**, **PlutoSDR**, **RTL-SDR**, and so on) via
[**SoapySDR**](https://github.com/pothosware/SoapySDR/wiki).
See [**SoapySDR Device Notes**](https://github.com/tomojitakasu/PocketSDR/blob/master/doc/notes_soapy_dev.md) for verified devices,
installation notes, and device-specific caveats.

<p align="center">
  <img src="image/pocket_sdr_image.jpg">
  <b>Pocket SDR FE 2CH (v.2.0 and v.2.3), FE 4CH</b>
</p>

<p align="center">
  <img src="image/pocket_sdr_fe_8ch.jpg">
  <b>Pocket SDR FE 8CH (2-RF-inputs and 8-RF-inputs)</b>
</p>

<p align="center">
  <img src="image/pocket_sdr_rcv.jpg">
  <b>GUI-based Real-Time GNSS SDR Receiver AP</b>
</p>

--------------------------------------------------------------------------------
<div class="pagebreak"></div>

## **Documents**

- Pocket SDR C Library API Reference
(https://github.com/tomojitakasu/PocketSDR/tree/master/doc/api_ref.pdf)

- Pocket SDR Command Reference
(https://github.com/tomojitakasu/PocketSDR/tree/master/doc/command_ref.pdf)

- Pocket SDR GNSS SDR Algorithm Description
(https://github.com/tomojitakasu/PocketSDR/tree/master/doc/algo_desc.pdf)

- Pocket SDR GNSS SDR アルゴリズム解説
(https://github.com/tomojitakasu/PocketSDR/tree/master/doc/algo_desc_jp.pdf)

- T.Takasu, An Open Source GNSS SDR: Development and Application, IPNTJ Next GNSS
Technology WG, February 21, 2022
(https://gpspp.sakura.ne.jp/paper2005/IPNTJ_NEXTWG_202202.pdf)

- T.Takasu, Development of QZSS L6 Receiver without Pilot Signal by using SDR,
IPNTJ Annual Conference, June 10, 2022
(https://gpspp.sakura.ne.jp/paper2005/IPNTJ_20220610.pdf)

- T.Takasu, Pocket SDR: Design, Implementation and Applications, A seminar for
GNSS Software Defined Receivers, Nov 19, 2024
(https://gpspp.sakura.ne.jp/paper2005/pocketsdr_seminar_202411_revA.pdf)

--------------------------------------------------------------------------------
<div class="pagebreak"></div>

## **Directory Structure and Contents**
```
PocketSDR
├── bin         # Pocket SDR APs binary programs
├── app         # Pocket SDR APs source programs
│   ├── pocket_conf  # Pocket SDR FE device configurator
│   ├── pocket_dump  # Dump digital IF data of Pocket SDR FE device
│   ├── pocket_scan  # Scan and list USB devices
│   ├── pocket_acq   # GNSS signal acquisition
│   ├── pocket_trk   # GNSS signal tracking, PVT generation and fftw_wisdom
│   ├── pocket_web   # GNSS receiver server with Web UI
│   ├── pocket_snap  # Snapshot Positioning
│   ├── pocket_calib # Antenna array attitude / per-CH bias calibration
│   ├── convbin      # RINEX converter supporting Pocket SDR
│   └── str2str      # Stream converter (RTKLIB-derived)
├── src         # Pocket SDR library source programs
├── html        # Web UI files served by pocket_web (JS + CSS, no build step)
├── python      # Pocket SDR Python scripts (incl. pocket_sdr.py GUI)
├── lib         # Libraries for APs and Python scripts
│   ├── win32        # Built libraries for Windows (UCRT64)
│   ├── macos        # Installation directory for macOS libraries
│   ├── linux        # Installation directory for Linux and Raspberry Pi OS libraries
│   ├── build        # Makefiles to build libraries (UCRT64 / Linux / macOS)
│   ├── cyusb        # Cypress EZ-USB API (CyAPI.a) and includes
│   ├── RTKLIB       # RTKLIB source programs based on 2.4.3 b34
│   ├── LibreSDR     # Patched FPGA image for LibreSDR
│   ├── pocketfft    # PocketFFT (header-only FFT, used internally)
│   └── SoapySDR     # SoapySDR headers + import lib for SDR device support
├── conf        # Configuration files for Pocket SDR FE
├── FE_2CH      # Pocket SDR FE 2CH H/W and F/W
├── FE_4CH      # Pocket SDR FE 4CH H/W and F/W
├── FE_8CH      # Pocket SDR FE 8CH H/W and F/W (3-bit RF samples)
├── driver      # Driver installation instruction for Pocket SDR FE
├── doc         # Documents (incl. api_ref.md, command_ref.md)
├── image       # Image files for documents
├── sample      # Sample digital IF data captured by Pocket SDR FE
└── test        # Test codes, scripts and data
    ├── python       # Python scripts for tests
    ├── script       # Shell scripts for tests
    ├── src          # source programs for tests
    └── utest        # makefile for unit tests

```
--------------------------------------------------------------------------------
<div class="pagebreak"></div>

## **Getting the source**

Clone the repository for the full tree, including hardware designs, sample
IF data and prebuilt Windows programs.

```sh
git clone https://github.com/tomojitakasu/PocketSDR
cd PocketSDR
```

If you have the source archive generated by `genpkg.sh`, extract it with
`tar -xzf PocketSDR_0.23.tar.gz` and enter `PocketSDR`. The archive excludes
the FE design directories, `.bin` files and Windows executables.

Run the following commands from the **PocketSDR root directory** unless
specified otherwise. Build the libraries and applications together to get
all v0.23 changes. The prebuilt Windows files may lag behind the source.

## **Installation for Windows**

* Install the Pocket SDR FE USB driver as described in
  [driver/readme.txt](driver/readme.txt).
* Add the full path of the `bin` directory to your Windows `Path`.
* The prebuilt `pocket_trk.exe`, `pocket_dump.exe`, `pocket_web.exe` and
  `lib/win32/libsdr.so` require `SoapySDR.dll` even when using Pocket SDR FE
  or replaying a file. Install [radioconda](https://github.com/ryanvolz/radioconda)
  and add its `Library\bin` directory to `Path`. The Python GUI also checks
  `%USERPROFILE%\radioconda\Library\bin`. To run without SoapySDR, rebuild
  with `USE_SOAPY=0` as described below.
* For third-party devices, see [SoapySDR Device Notes](doc/notes_soapy_dev.md#windows)
  for driver setup and device-specific packages.
* For the Python applications, install [Python](https://www.python.org/)
  with Tcl/Tk and enable "Add python.exe to PATH". Then run

```sh
python -m pip install numpy scipy matplotlib
```

--------------------------------------------------------------------------------

## **To rebuild binary programs for Windows**

Use the **UCRT64** shell in [MSYS2](https://www.msys2.org/). It uses
the same C runtime (`ucrtbase.dll`) as radioconda's SoapySDR DLLs.
Install the build tools with

```sh
pacman -S git make mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-binutils
```

If you also run the Python applications in UCRT64, install the Python
packages for that environment.

```sh
pacman -S mingw-w64-ucrt-x86_64-python mingw-w64-ucrt-x86_64-python-numpy
pacman -S mingw-w64-ucrt-x86_64-python-scipy mingw-w64-ucrt-x86_64-python-matplotlib
```

* The Windows Makefiles use the headers in `lib/SoapySDR/include` and the
  import library in `lib/SoapySDR/lib`. Only the runtime needs the DLL.
  The Makefiles do not use `SOAPY_ROOT`.
* Build and install the libraries first, then all applications. Run the
  clean steps when upgrading or changing build options.

```sh
make -C lib/build clean
make -C lib/build all install
make -C app clean
make -C app all install
```

* To omit SoapySDR, use the following commands instead. This also rebuilds
  `pocket_trk`, `pocket_dump` and `pocket_web` without the DLL dependency.
  Pocket SDR FE and IF file input remain available.

```sh
make -C lib/build clean
make -C lib/build USE_SOAPY=0 all install
make -C app clean
make -C app USE_SOAPY=0 all install
```

* Run the library unit tests with `make -C test/utest test`.

--------------------------------------------------------------------------------
<div class="pagebreak"></div>

## **Installation for Linux or Raspberry Pi OS**

> **Note**: Pocket SDR has been verified on Ubuntu / Debian-based Linux
> distributions and on **Raspberry Pi OS (Bookworm) on Raspberry Pi 5**
> (aarch64). The Pi 5 has been confirmed to handle Pocket SDR FE and the
> apt-installed SoapySDR devices for typical L1 / L2 single-channel use;
> see the **Notes for Raspberry Pi 5** subsection below for hardware
> caveats (USB power, USB 3.0 routing, CPU limits).

* Install the build tools and libusb. The second command installs the
  packages used by the Python applications.

```sh
sudo apt install git gcc g++ make libusb-1.0-0-dev
sudo apt install python3 python3-numpy python3-scipy python3-matplotlib python3-tk
```

* The default build enables SoapySDR. Install its development files and
  device modules, then build the libraries and applications.

```sh
sudo apt install libsoapysdr-dev soapysdr-tools soapysdr-module-all
make -C lib/build all install
make -C app all install
```

  For Pocket SDR FE or file input only, you can skip the SoapySDR packages
  and use `make -C lib/build USE_SOAPY=0 all install` followed by
  `make -C app USE_SOAPY=0 all install`. When changing build options, run
  `make -C lib/build clean` and `make -C app clean` first.
  See [SoapySDR Device Notes](doc/notes_soapy_dev.md#linux--raspberry-pi-os)
  for per-device packages, udev access and UHD images.

* Add the full path of `bin` to your shell's `PATH`. For the current session,
  run `export PATH="$PWD/bin:$PATH"` from the repository root.

* (Recommended) Install the udev rule so the Pocket SDR FE device is
  accessible to a normal user account (no `sudo` required). The repository
  ships a ready-to-use rule at [`driver/99-pocket-sdr.rules`](https://github.com/tomojitakasu/PocketSDR/blob/master/driver/99-pocket-sdr.rules) that grants the
  `plugdev` group read/write access to Pocket SDR FE 2CH (Cypress
  EZ-USB FX2LP, VID `04B4` / PID `1004`) and FE 4CH / 8CH (Cypress
  EZ-USB FX3, VID `04B4` / PID `00F1`).

```sh
sudo cp driver/99-pocket-sdr.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules && sudo udevadm trigger
sudo usermod -aG plugdev "$USER"
```

  Log out and back in (or reboot) so the new group membership takes effect,
  then unplug and re-plug the device. After that, `pocket_scan`,
  `pocket_conf`, `pocket_dump`, `pocket_trk`, and `pocket_sdr.py` all run
  without `sudo`.

  Verify the device is accessible from your account.

```sh
lsusb -d 04b4:
pocket_scan
```

  If your distribution uses a different group than `plugdev` (e.g.
  `dialout` on some systems, or systemd-logind's `uaccess` is sufficient
  on its own), adjust `GROUP=` in the rule file or rely on the
  `TAG+="uaccess"` line which grants access to the currently logged-in
  seat user on systemd-based systems.

* If your account lacks access to the USB device, install the rule above
  or use the full path to run a command such as `sudo ./bin/pocket_scan`.
  Processing saved IF files does not require USB access.

### **Notes for Raspberry Pi 5**

Raspberry Pi 5 (Cortex-A76 4-core @ 2.4 GHz, aarch64) runs the same
build path as desktop Linux above. The Makefiles auto-detect aarch64
and enable NEON SIMD optimizations (`-DNEON`). A few Pi-specific
constraints to be aware of:

* **USB power budget**: Pi 5 advertises 5V / 5A on the official PSU but
  the USB ports share a ~1.6 A budget. USRP B210 (~2 A peak), Pocket
  SDR FE 8CH, and BladeRF 2.0 typically need either a USB Y-cable
  (separate +5V feed) or a **self-powered (externally-fed) USB hub**.
  Symptoms of insufficient power are intermittent USB resets, FPGA
  bitstream upload failures (USRP), and dropped samples.

* **USB 3.0 routing**: Pi 5 has 2× USB 3.0 + 2× USB 2.0 ports. Always
  connect high-rate SDRs (LimeSDR, USRP B210, Pocket SDR FE 8CH) to a
  USB 3.0 port. Check the connection speed with `lsusb -t`.
  The relevant device should show `5000M` (USB 3.0). A speed of `480M` means the
  device fell back to USB 2.0, which is bandwidth-limited and will drop
  samples at high rates.

* **CPU / sample rate limits**: Pi 5 holds up well thanks to NEON SIMD
  acceleration. Measured load (`pocket_trk` realtime, single-band L1
  tracking, all-in-view PRNs):

  | Device | Sample rate × tracked channels | CPU load (of 400% = 4 cores) |
  |---|---|---|
  | LimeSDR USB | 32 Msps × 7 ch | ~280% |
  | USRP B210 | 32 Msps × 8 ch | ~290% |
  | PlutoSDR | 6 Msps × 10 ch | ~121% |
  | RTL-SDR | 2.4 Msps × 16 ch | ~102% |

  32 Msps with many tracked channels is workable but leaves limited
  headroom for additional bands or PVT processing. **8 Msps** is a
  comfortable sweet spot for general L1 use on Pi 5. Heavier configs
  (LimeSDR 60 Msps × 2-band, Pocket SDR FE 8CH × multi-band) will
  saturate the Pi 5 CPU and are intended for desktop use.

* **Acquisition under load**. On 64-bit Raspberry Pi OS, live receivers
  reduce acquisition work when total system CPU usage exceeds 85% across
  all cores. Tracking continues at the input rate. To change the target,
  use `pocket_trk -rcvopt "-ACQ_CPU=80"` or enter `-ACQ_CPU=80` in Receiver
  Options in the GUI or Web UI. Use `-ACQ_CPU=0` to disable this control.
  File replay is unaffected. See [Search Scheduling](doc/algo_desc.md#32-search-scheduling).

* **PocketFFT vs FFTW3**: PocketFFT (default) works on aarch64 with
  NEON. If FFT becomes a bottleneck for your workload, FFTW3 is
  marginally faster on large transforms. Install it with
  `sudo apt install libfftw3-dev` and switch the build per the
  [Using FFTW3 instead of PocketFFT](#using-fftw3-instead-of-pocketfft-optional)
  section below.

* **Storage**: For long IF data captures (`pocket_dump -t <long>`,
  `pocket_trk -raw`), use a USB 3.0 SSD or NVMe HAT. The microSD card
  on stock Pi 5 cannot sustain >50 MB/s writes for extended periods
  and will drop samples.

--------------------------------------------------------------------------------
<div class="pagebreak"></div>

## **Installation for macOS**

> **Note**: Verified on Apple Silicon (arm64). Pocket SDR FE 2/4/8CH (USB)
> has been confirmed working. For SoapySDR devices on macOS, see
> [SoapySDR Device Notes](https://github.com/tomojitakasu/PocketSDR/blob/master/doc/notes_soapy_dev.md#macos).

* On Apple Silicon, install libusb with [Homebrew](https://brew.sh).
  The Makefiles select `clang` and `clang++` for `Darwin arm64` and search
  `/opt/homebrew/include` and `/opt/homebrew/lib`.

```sh
brew install libusb
```

* For Pocket SDR FE and file input without SoapySDR, build with

```sh
make -C lib/build USE_SOAPY=0 all install
make -C app USE_SOAPY=0 all install
```

* For SoapySDR devices, install [radioconda](https://github.com/ryanvolz/radioconda)
  as described in [SoapySDR Device Notes](doc/notes_soapy_dev.md#macos).
  With the default installation in `~/radioconda`, make its headers and
  libraries available to the compiler and build with SoapySDR enabled.

```sh
export CPATH="$HOME/radioconda/include${CPATH:+:$CPATH}"
export LIBRARY_PATH="$HOME/radioconda/lib${LIBRARY_PATH:+:$LIBRARY_PATH}"
make -C lib/build clean
make -C lib/build all install
make -C app clean
make -C app all install
```

  Run the [driver shortcuts](doc/notes_soapy_dev.md#runtime-driver-shortcuts)
  from `app/pocket_trk`, for example `(cd app/pocket_trk && sh pocket_trk.sh lime)`.

* Add the full path of `bin` to your shell's `PATH`. Pocket SDR FE 2CH / 4CH /
  8CH devices use libusb directly on macOS. To test a 2CH device, run

```sh
export PATH="$PWD/bin:$PATH"
pocket_scan
pocket_conf conf/pocket_L1L6_12MHz.conf
pocket_dump -t 10 ch1.bin ch2.bin
```

--------------------------------------------------------------------------------
<div class="pagebreak"></div>

## **Using FFTW3 instead of PocketFFT (optional)**

[PocketFFT](https://gitlab.mpcdf.mpg.de/mtr/pocketfft) (BSD-3-Clause) is
the default FFT backend. [FFTW3](https://www.fftw.org/) supports plans
tuned to the host CPU. Install the single-precision library for your platform.

```sh
pacman -S mingw-w64-ucrt-x86_64-fftw    # MSYS2 UCRT64
sudo apt install libfftw3-dev           # Ubuntu / Debian / Raspberry Pi OS
brew install fftw                       # macOS
```

Rebuild the libraries and all applications with the same FFT backend.
If you disabled SoapySDR, add `USE_SOAPY=0` to both `all install` commands.

```sh
make -C lib/build clean
make -C lib/build USE_FFTW=1 all install
make -C app clean
make -C app USE_FFTW=1 all install
```

Optionally, run `fftw_wisdom` on the receiver machine. This example prepares
complex transforms for GPS L1 C/A acquisition at 24 Msps with the default
`acq_decim=3` (12,000 points) and both complex and real transforms for
QZSS L6 symbol detection (10,800 points). Each run replaces the output
file, so include all required lengths in one command.

```sh
./bin/fftw_wisdom -n 12000,10800 -r 10800 fftw_wisdom.txt
```

* For `pocket_trk`, add `fftw_wisdom = fftw_wisdom.txt` to the options file
  passed with `-opt`. By default, `pocket_trk` imports no wisdom.
* For `pocket_acq` and `pocket_snap`, use `-w fftw_wisdom.txt`. Their default
  path is `../python/fftw_wisdom.txt`.

Relative paths are resolved from the working directory. See the
[command reference](doc/command_ref.md#sec-fftw_wisdom) for details.

Note: FFTW3 is GPL-licensed, so a binary linked against it inherits GPL terms. Keep this in mind when redistributing.

--------------------------------------------------------------------------------
<div class="pagebreak"></div>

## **Using AVX-512 instructions (optional)**

The default x86-64 library uses AVX2 and FMA. On CPUs supporting AVX-512F,
BW, VL and VNNI, `USE_AVX512=1` selects AVX-512 implementations of the
carrier mixer, correlators, low-pass filter and complex multiplication.
Rebuild the applications because they link the library statically.
Keep any `USE_FFTW` and `USE_SOAPY` settings from your original build.

```sh
make -C lib/build clean
make -C lib/build USE_AVX512=1 all install
make -C app clean
make -C app all install
```

To test this configuration, run `make -C test/utest clean` followed by
`make -C test/utest USE_AVX512=1 test`. Add `USE_FFTW=1` if using FFTW.

--------------------------------------------------------------------------------
<div class="pagebreak"></div>

## **GNSS SDR Utilities and APs**

The native programs are installed in `bin`.

- **pocket_scan** lists USB devices.
- **pocket_conf** reads and writes Pocket SDR FE settings.
- **pocket_dump** captures IF data from Pocket SDR FE or SoapySDR devices.
- **pocket_acq** searches for GNSS signals in recorded IF data.
- **pocket_trk** acquires and tracks signals, decodes navigation data and
  generates PVT solutions from live or recorded IF data.
- **pocket_snap** computes a position from a short IF recording.
- **pocket_web** runs the receiver with a browser-based user interface.
- **pocket_calib** estimates antenna array attitude and per-channel biases.
- **fftw_wisdom** generates FFTW plans on the target machine (FFTW builds).
- **convbin** converts receiver logs and RTCM data to RINEX.
- **str2str** forwards and converts data streams.

The Python applications are in `python`.

- **pocket_psd.py** plots the power spectrum and sample histograms.
- **pocket_acq.py** searches for signals and plots acquisition results.
- **pocket_trk.py** tracks signals and decodes navigation data from IF files.
- **pocket_snap.py** computes snapshot positions.
- **pocket_sdr.py** provides a graphical interface to the real-time receiver.
- **pocket_plot.py** plots receiver logs.
- **pocket_array.py** simulates antenna arrays and plots gain patterns.

For more details about these utilities and APs, please refer to [**Pocket SDR Command References**](https://github.com/tomojitakasu/PocketSDR/blob/master/doc/command_ref.pdf).

--------------------------------------------------------------------------------

## **GUI-based Real-Time GNSS SDR Receiver AP**

Run **pocket_sdr.py** with Python 3 and Tk. Use `python` in place of
`python3` on Windows. On Linux, configure USB access as described above
before starting the receiver.

```sh
python3 python/pocket_sdr.py
```

For more information about this application, please refer to [**pocket_sdr.py help**](https://github.com/tomojitakasu/PocketSDR/blob/master/doc/pocket_sdr_help.pdf).

--------------------------------------------------------------------------------

## **Web UI-based Real-Time GNSS SDR Receiver AP**

**pocket_web** runs the receiver without a desktop GUI, including on a
headless Raspberry Pi. To listen on the local loopback interface, run

```sh
./bin/pocket_web -web 8080
```

Open `http://localhost:8080/` in a browser. Set the input source, output
streams and signals in the Input, Output and Signal Options pages, then
press Start. The server saves its settings in `pocket_web.ini` in the
working directory when you stop the receiver or exit the application.
Use `-start` to start the receiver with the saved settings at launch.

To connect from another computer, tablet or phone on a trusted LAN, bind
the server to all interfaces.

```sh
./bin/pocket_web -web 0.0.0.0:8080
```

**The Web UI has no authentication or encryption.** The helper script
`run_sdr.sh` also listens on all interfaces. Run it from the repository
root with Bash.

```sh
bash run_sdr.sh          # start the server
bash run_sdr.sh -start   # alternatively, start the server and receiver
bash run_sdr.sh -stop    # stop the server
```

Always stop the AP this way or with Ctrl-C. If the process is killed, the RF
frontend is left streaming and needs a USB reset to recover (pocket_web
recovers it at the next start, but the running capture is lost).

For more information about this AP, please refer to [**Pocket SDR Command
References**](https://github.com/tomojitakasu/PocketSDR/blob/master/doc/command_ref.pdf).

--------------------------------------------------------------------------------

## **Execution Examples of Utilities and APs**

To try acquisition without hardware, use the 12 Msps recording in a Git
checkout. This command prints the GPS L1 C/A search results without plots.

```sh
python3 python/pocket_acq.py sample/L1_20211125_004000_12MHz_I.bin -f 12 -fi 3 -sig L1CA -prn 1-32 -np
```

The following example configures a Pocket SDR FE 2CH and records five
seconds of data at 12 Msps. Run the commands from the repository root
with USB access and `bin` on your `PATH`.

```sh
pocket_conf
pocket_conf conf/pocket_L1L6_12MHz.conf
pocket_dump -t 5 ch1.bin ch2.bin
```

**CH1** contains real L1 samples at a 3 MHz IF. Pass `-fi 3` to the
acquisition and tracking scripts so they read one byte per sample.
The spectrum plotter defaults to real samples. On Windows, replace
`python3` with `python`.

```sh
python3 python/pocket_psd.py ch1.bin -f 12 -h
python3 python/pocket_acq.py ch1.bin -f 12 -fi 3 -sig L1CA -prn 1-32,193-199
python3 python/pocket_acq.py ch1.bin -f 12 -fi 3 -sig L1CA -prn 4
python3 python/pocket_acq.py ch1.bin -f 12 -fi 3 -sig L1CA -prn 8 -3d
python3 python/pocket_trk.py ch1.bin -f 12 -fi 3 -sig L1CA -prn 1-32
python3 python/pocket_trk.py ch1.bin -f 12 -fi 3 -sig E1B -prn 18 -p
```

**CH2** contains interleaved I/Q samples at zero IF. The acquisition and
tracking scripts use this format by default.

```sh
python3 python/pocket_acq.py ch2.bin -f 12 -sig L6D -prn 194 -p
python3 python/pocket_trk.py ch2.bin -f 12 -sig E6B -prn 4 -log trk.log -p -ts 0.2
```

<img src="image/image001.jpg" width=49%>
<img src="image/image002.jpg" width=49%>
<img src="image/image003.jpg" width=49%>
<img src="image/image004.jpg" width=49%>
<img src="image/image005.jpg" width=49%>
<img src="image/image006.jpg" width=49%>
<img src="image/image007.jpg" width=49%>

--------------------------------------------------------------------------------
<div class="pagebreak"></div>

## **Export Control Notice**

Pocket SDR is released for **research and educational use**. Public
availability of the source code, hardware design data, and firmware in this
repository does not exempt users from compliance with applicable export
control regulations, including the Japan Foreign Exchange and Foreign Trade
Act (外為法), the US Export Administration Regulations (EAR), the EU
dual-use regulation (EU 2021/821), and the Wassenaar Arrangement (Category 7
– Navigation and Avionics). The 8-channel hardware (FE_8CH) combined with
the antenna array calibration and digital beam-forming features added in
v0.15 may be regarded as dual-use technology under some jurisdictions;
users should perform their own classification (該非判定) before cross-border
transfer.

Use of this software or hardware design data by, or transfer to, individuals
or entities subject to applicable economic sanctions (e.g., US OFAC SDN
List, EU consolidated sanctions list, Japan METI End-User List), or for
military, weapons of mass destruction (WMD), or delivery system development
purposes, is prohibited.

--------------------------------------------------------------------------------
<div class="pagebreak"></div>

## **References**

[1] *NMEA 0183: Standard for Interfacing Marine Electronic Devices*, National Marine Electronics Association and International Marine Electronics Association, 2013.

[2] *RTCM 10403.4 with Amendment 1: Differential GNSS (Global Navigation Satellite Systems) Service - Version 3*, Radio Technical Commission for Maritime Services, November 1, 2024

--------------------------------------------------------------------------------
<div class="pagebreak"></div>

## **History**

- **2021-10-20 (v0.1)**: Initial draft version.
- **2021-10-25 (v0.2)**: Added rebuild firmware and write firmware image to Pocket SDR.
- **2021-12-01 (v0.3)**: Added and modified Python scripts.
- **2021-12-25 (v0.4)**: Added and modified Python scripts.
- **2022-01-05 (v0.5)**: Fixed several issues.
- **2022-01-13 (v0.6)**: Added and modified Python scripts.
- **2022-02-15 (v0.7)**: Improved performance and added more Python scripts.
- **2022-07-08 (v0.8)**: Added C-version of pocket_acq.py and pocket_trk.py.
- **2024-01-03 (v0.9)**: Added C-version of pocket_snap.py. pocket_trk now supports multi-signal and multi-threading.
- **2024-01-12 (v0.10)**: Added support for NavIC L1-SPS-D, L1-SPS-P, GLONASS L1OCd, L1OCp, and L2OCp.
- **2024-01-25 (v0.11)**: Added support for decoding GLONASS L1OCd NAV data and NB-LDPC error correction for BDS B1C, B2a, and B2b.
- **2024-05-28 (v0.12)**: Performance optimizations. Added support for PVT generation, RTCM3, and NMEA outputs.
- **2024-07-04 (v0.13)**: Added GUI-based GNSS SDR receiver AP. Added support for macOS and Raspberry Pi OS.
- **2025-03-21 (v0.14)**: Added Pocket SDR FE 8CH. Fixed various issues.
- **2026-05-12 (v0.15)**: Added antenna array calibration (per-epoch EKF on
  single-difference carrier-phase residuals) and digital beam-forming. Added
  LUT-based array combine (~2x throughput at narch=8). Added GUI Array tab
  with calibration / beam control and gain pattern overlay. Added Galileo
  E5ABQ signal support. Added SoapySDR / LimeSDR support on Windows
  (UCRT64 + radioconda). Refactored array calibration / beam-forming API.
- **2026-06-01 (v0.16)**: Added fast acquisition using saved ephemeris /
  almanac data, latest FIX position, and receiver clock drift rate. Added
  `.pocket_navdata.csv` persistence for almanacs and last FIX state with
  timestamp validation. Added SoapySDR input support to `pocket_dump`, CS8 /
  CS16 support to `pocket_acq`, and helper scripts for SoapySDR capture /
  tracking. Added `USE_SOAPY` and `USE_FFTW` make options. Fixed FE 2CH
  I-sampling real-to-complex conversion and updated command/API references.
- **2026-06-15 (v0.17)**: Improved signal-loss decision with a carrier lock
  detector (PLI) and pessimistic counter in addition to C/N0 (`thres_pli`,
  `lost_th` options). Replaced external Viterbi / Reed-Solomon / LDPC decoders
  with internal implementations. Improved the symbol-sync algorithm. Improved
  the `pocket_sdr.py` UI (options Load / Save, etc.).
- **2026-07-06 (v0.18)**: Reworked the QZSS L6 CSK decoder: chip-domain FFT
  symbol detection with sampling-rate-independent cost, E/P/L correlations by
  the standard correlator with the CSK-shifted code (improves L6 pseudorange
  quality), and a narrowed peak search after frame sync. L6 tracking is 3-8x
  faster; 8 L6 channels at 24 Msps fit on a Raspberry Pi 5 (see
  doc/update_csk_decoder.md). Fused carrier wipeoff into the standard and FFT
  correlators and unified the int8 code banks. Optimized NEON paths for
  Raspberry Pi 5 (SDOT). Added option `-w` for FFTW wisdom import.
- **2026-07-24 (v0.19)**: Added int8 code support to the correlators for
  multi-level sub-carrier replicas: CBOC for Galileo E1B / E1C and AltBOC for
  E5. Improved E5 AltBOC tracking with pre-combined complex replicas on a
  restored complex correlator path. Added extended coherent tracking for
  pilot signals and low-C/N0 acquisition / tracking options (`t_acq_ext`,
  `t_coh`, `thres_cn0_ext`). Removed the C/N0 estimation bias at low C/N0.
  Widened the pseudorange lower bound for GEO / IGSO epoch seeding.
  Generalized the output streams: up to 8 streams with selectable types
  (NMEA, RTCM3, receiver log, IF data log), e.g. NMEA to a file and a TCP
  server simultaneously (`-nmea` / `-rtcm` / `-log` / `-raw` repeatable in
  pocket_trk; new Output Options UI in pocket_sdr.py).
- **2026-08-08 (v0.20)**: Added a Web UI. The new AP **pocket_web** embeds an
  HTTP + WebSocket server (src/sdr_web.c) and serves a static front end (html/,
  plain JS, no dependency or build step), so a browser drives the whole
  receiver, even on a headless Raspberry Pi, with the settings kept across
  sessions (see doc/design_web_ui.md). Recovered a Pocket SDR FE left streaming
  by a killed session. pocket_trk keeps its command line.
- **2026-10-21 (v0.21)**: Added multi-device and multi-channel SoapySDR input:
  devices sharing a common 10 MHz and 1PPS are opened as one multi-channel
  frontend (up to 8 RF channels) with the streams started at a common time,
  including `-RFCH` assignment and `-arch` array combining. Added SoapySDR
  options `-EXT_CLOCK` and `-gpio`, dropped-sample zero-fill, sensor logging
  (`-sens`), and multi-channel SoapySDR capture by pocket_dump for replay.
  Enlarged the Pocket SDR FE raw data buffer to 128 MB with overflow logging
  and a raised receiver thread priority, fixing the loss of all signals at
  once at high data rates. Fast acquisition now predicts the satellites at
  the receiver time instead of the host PC clock, so it also works for a GNSS
  simulator and replayed IF data. Added AVX512 kernels for the carrier mixer,
  correlators, LPF and complex multiply (`USE_AVX512=1`). Added a dark theme
  to pocket_sdr.py. Fixed the satellite week not updated on the TOW rollover,
  sat_id() for BeiDou B1C / B2a / B2I, the start-time dependent fractional
  carrier phase bias between channels that broke the integer double-difference
  ambiguities (GitHub issue #97), and potential buffer overflows in the
  pocket_web JSON replies (GitHub issue #98).
- **2026-11-03 (v0.22)**: Redesigned the NB-LDPC decoder internals for the
  BeiDou B1C / B2a / B2b navigation data: extrinsic EMS with truncated
  messages and a compensation offset, a layered update schedule, a cached
  Tanner graph, and a full-alphabet sum-product retry on EMS failure. The
  error-correction performance is improved by 1.6-1.9 dB and the decoding is
  7-17x faster, on par with GNSS-SDR (see doc/update_nb_ldpc_decoder.md).
  Added fast / normal signal search slots and carried over the TOW across a
  re-acquisition for a fast re-fix after a signal interruption. Shared the
  DFT of the IF data among the Doppler bins in sdr_search_code() to speed up
  the signal search (GitHub PR #99). Added NEON carrier mixing of 64 phases
  by table lookup to the tracking correlator (GitHub PR #101). Fixed the
  16 KB block misorder of the FE 4CH / 8CH IF data after a USB reset (GitHub
  PR #100), the azimuth / elevation angles not updated for unhealthy
  satellites while the PVT solution is available, and the satellite health
  evaluation on the Satellites pages of the GUI and the Web UI by masking
  the QZSS L1C/A and L1C/B health flags.
- **2026-12-21 (v0.23)**: Added GPS / QZSS CNAV and BeiDou B-CNAV1 / B-CNAV2
  ephemeris decoding and RINEX 4.02 support. Improved QZSS L6D / L6E
  acquisition and weak-signal decoding with CSK-aware integration, coherent
  symbol detection and Reed-Solomon retries using symbol reliability (see
  doc/update_l6_decode_sens.md). Fused carrier mixing and code correlation
  on x86 (AVX2) and ARM (NEON SDOT), speeding up the tracking correlator by
  1.5-1.9x at 16 Msps. Added narrowband acquisition decimation (`acq_decim`)
  and real FFTs for coherent L6 detection (see doc/update_trk_acq.md).
  Added receiver extension callbacks and the `-pvtch` and `-rcvopt` options
  to pocket_trk. Shortened the pseudorange transient after lock. Reduced
  PVT spikes after signal reacquisition by correcting for code Doppler
  during acquisition and excluding signals from PVT for the first 5 seconds
  of tracking by default. Added minimum lock time (`t_lock_pvt`) and C/N0
  weighting of pseudoranges (`err_cn0`) to System Options in pocket_web
  and pocket_sdr.py. Fixed receiver timing after IF data loss, carrier phase
  discontinuities at epoch adjustments (GitHub issue #109), and missing
  observations and false loss-of-lock flags in RTCM3 MSM.
  Fixed the Galileo E5aQ primary code, the GPS / QZSS L5 XB code period
  (GitHub PR #104) and Python log routing and stream counters (GitHub PRs
  #102 and #103). Added CAD files for a Pocket SDR FE 4CH / Raspberry Pi 5 case.

--------------------------------------------------------------------------------
