#include "pocket_sdr.h"
static int final_policy = 0;

// Evaluate one cold-start acquisition and subsequent navigation decoding.
static int evaluate(const char *file, const char *sig, int prn, int id)
{
    FILE *fp = fopen(file, "rb");
    if (!fp) return 0;
    fseek(fp, 0, SEEK_END);
    long size = ftell(fp);
    rewind(fp);
    sdr_buff_t *buff = sdr_buff_new((int)size, 2);
    if (fread(buff->data, 1, size, fp) != (size_t)size) {
        fclose(fp);
        sdr_buff_free(buff);
        return 0;
    }
    fclose(fp);
    sdr_ch_t *ch = sdr_ch_new(sig, prn, 16e6, sdr_sig_freq(sig) - 1273e6);
    if (!ch) {
        sdr_buff_free(buff);
        return 0;
    }
    ch->state = SDR_STATE_SRCH;
    double found = -1.0, nav_time = -1.0, fd = 0.0, cn0 = 0.0, coff = 0.0;
    for (int ix = 0; ix + 2 * ch->N <= size; ix += ch->N) {
        sdr_ch_update(ch, ix / ch->fs, buff, ix);
        if (ch->state == SDR_STATE_IDLE) break;
        if (found < 0.0 && ch->state == SDR_STATE_LOCK) {
            found = ix / ch->fs + ch->T;
            fd = ch->fd;
            cn0 = final_policy ? ch->acq->stat : ch->cn0;
            coff = ch->coff;
        }
        if (ch->nav->stat) {
            nav_time = ix / ch->fs;
            break;
        }
    }
    printf("%d,%s,%d,%.3f,%.6f,%.12f,%.6f,%.3f,", id, sig, prn, found, fd, coff, cn0, nav_time);
    if (nav_time >= 0.0) {
        for (int i = 0; i < 250; i++) printf("%02X", ch->nav->data[i]);
    }
    printf("\n");
    fflush(stdout);
    sdr_buff_free(buff);
    sdr_ch_free(ch);
    return 1;
}

// Replay a manifest of identical packed-I/Q trials against a linked library.
int main(int argc, char **argv)
{
    if (argc != 2 && !(argc == 3 && !strcmp(argv[2], "final"))) return 1;
    final_policy = argc == 3;
    FILE *fp = fopen(argv[1], "r");
    if (!fp) return 1;
    sdr_func_init("");
    sdr_log_level(1);
    char line[2048], file[1024], sig[16];
    int id, prn;
    printf("id,sig,prn,found_s,fd,coff,acq_cn0,nav_s,frame\n");
    while (fgets(line, sizeof(line), fp)) {
        if (sscanf(line, "%d,%1023[^,],%15[^,],%d", &id, file, sig, &prn) != 4) continue;
        if (!evaluate(file, sig, prn, id)) {
            fclose(fp);
            return 1;
        }
    }
    fclose(fp);
    return 0;
}
