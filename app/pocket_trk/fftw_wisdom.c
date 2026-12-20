//
//  Pocket SDR C AP - Generate FFTW Wisdom
//
//  Author:
//  T.TAKASU
//
//  History:
//  2022-07-20  1.0  port fftw_wisdom.py to C.
//
#include "pocket_sdr.h"
#include <errno.h>
#include <limits.h>

// Print command usage.
static int usage(int status)
{
    fprintf(status ? stderr : stdout,
        "Usage: fftw_wisdom [-n size,...] [-r size,...] [file]\n"
        "  -n  complex FFT sizes (default 48000 if neither option is given)\n"
        "  -r  real FFT sizes (R2C and C2R)\n"
        "  file  output file (default fftw_wisdom.txt)\n");
    return status;
}

// Validate a size list before starting any expensive planning.
static int plan_sizes(const char *arg, int real, int generate)
{
    for (;;) {
        char *end;
        errno = 0;
        long n = strtol(arg, &end, 10);
        if (*arg < '0' || *arg > '9' || errno || n <= 0 || n > INT_MAX ||
            (*end && *end != ',')) return 0;
        if (generate) {
            printf("Planning %s FFT N=%ld ...\n", real ? "real" : "complex", n);
            fflush(stdout);
            if (!sdr_plan_wisdom((int)n, real)) return 0;
        }
        if (!*end) return 1;
        arg = end + 1;
    }
}

// Generate one wisdom file for all requested transforms.
int main(int argc, char **argv)
{
    const char *file = NULL;
    int sizes = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) return usage(0);
        if (!strcmp(argv[i], "-n") || !strcmp(argv[i], "-r")) {
            if (++i == argc || !plan_sizes(argv[i], 0, 0)) return usage(1);
            sizes++;
        }
        else if (*argv[i] == '-' || file) return usage(1);
        else file = argv[i];
    }
#if !defined(FFTW)
    fprintf(stderr, "Rebuild libsdr and fftw_wisdom with USE_FFTW=1.\n");
    return 1;
#endif
    if (!file) file = "./fftw_wisdom.txt";
    uint32_t tick = sdr_get_tick();
    int ok = sizes || plan_sizes("48000", 0, 1);
    for (int i = 1; i < argc && ok; i++) {
        if (*argv[i] != '-') continue;
        int real = !strcmp(argv[i], "-r");
        ok = plan_sizes(argv[++i], real, 1);
    }
    if (!ok || !sdr_save_wisdom(file)) {
        fprintf(stderr, "FFTW wisdom generation error: %s\n", file);
        return 1;
    }
    printf("FFTW wisdom generated as %s (%.3f s).\n", file,
        (sdr_get_tick() - tick) * 1e-3);
    return 0;
}
