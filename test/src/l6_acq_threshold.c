// Historical configurable-policy evaluator; use the preserved experimental builds.
#include "pocket_sdr.h"
extern double sdr_thres_cn0_l;
static double csk_time = 0.0;

// Set the threshold of the detector under evaluation.
static void set_threshold(double value)
{
    sdr_thres_cn0_l = value;
    if (csk_time > 0.0) sdr_rcv_setopt("thres_csk", value);
}

typedef struct {
    int ix;
    double cn0, fd, coff, nav_time;
    uint8_t frame[250];
} candidate_t;

// Create an unaided channel with the capture's intermediate frequency.
static sdr_ch_t *new_channel(const char *sig, int prn)
{
    sdr_ch_t *ch = sdr_ch_new(sig, prn, 16e6, sdr_sig_freq(sig) - 1273e6);
    if (ch) ch->state = SDR_STATE_SRCH;
    return ch;
}

// Replay one selected candidate and observe its first navigation output.
static void track_candidate(candidate_t *candidate, const char *sig, int prn,
    const sdr_buff_t *buff)
{
    sdr_ch_t *ch = new_channel(sig, prn);
    if (!ch) return;
    for (int ix = 0; ix <= candidate->ix; ix += ch->N) {
        set_threshold(ix == candidate->ix ? 0.0 : 1e6);
        ch->state = SDR_STATE_SRCH;
        sdr_ch_update(ch, ix / ch->fs, buff, ix);
    }
    for (int ix = candidate->ix + ch->N; ix + 2 * ch->N <= buff->N; ix += ch->N) {
        sdr_ch_update(ch, ix / ch->fs, buff, ix);
        if (ch->state != SDR_STATE_LOCK) break;
        if (ch->nav->stat) {
            candidate->nav_time = ix / ch->fs;
            memcpy(candidate->frame, ch->nav->data, 250);
            break;
        }
    }
    sdr_ch_free(ch);
}

// Cache acquisition candidates so all thresholds use the same observations.
static int evaluate(const char *file, const char *sig, int prn, int id)
{
    FILE *fp = fopen(file, "rb");
    if (!fp) return 0;
    fseek(fp, 0, SEEK_END);
    long size = ftell(fp);
    rewind(fp);
    sdr_buff_t *buff = sdr_buff_new((int)size, 2);
    int read_ok = fread(buff->data, 1, size, fp) == (size_t)size;
    fclose(fp);
    if (!read_ok) {
        sdr_buff_free(buff);
        return 0;
    }
    sdr_ch_t *ch = new_channel(sig, prn);
    if (!ch) {
        sdr_buff_free(buff);
        return 0;
    }
    candidate_t candidates[5] = {{0}};
    int count = 0;
    set_threshold(0.0);
    for (int k = 0; k < 5; k++) {
        ch->state = SDR_STATE_SRCH;
        sdr_ch_update(ch, k * ch->T, buff, k * ch->N);
        if (ch->state != SDR_STATE_LOCK) continue;
        candidates[count].ix = k * ch->N;
        candidates[count].cn0 = csk_time > 0.0 ? ch->acq->stat : ch->cn0;
        candidates[count].fd = ch->fd;
        candidates[count].coff = ch->coff;
        candidates[count].nav_time = -1.0;
        count++;
    }
    sdr_ch_free(ch);
    int chosen[105], used[5] = {0};
    int nt = csk_time > 0.0 ? 105 : 57;
    double tmin = csk_time > 0.0 ? 14.0 : 26.0;
    for (int k = 0; k < nt; k++) {
        double threshold = tmin + k * 0.25;
        chosen[k] = -1;
        for (int i = 0; i < count; i++) {
            if (candidates[i].cn0 < threshold) continue;
            chosen[k] = i;
            used[i] = 1;
            break;
        }
    }
    if (size > 16000000) {
        for (int i = 0; i < count; i++) {
            if (used[i]) track_candidate(candidates + i, sig, prn, buff);
        }
    }
    for (int k = 0; k < nt; k++) {
        int i = chosen[k];
        candidate_t *c = i >= 0 ? candidates + i : NULL;
        printf("%d,%.2f,%.3f,%.6f,%.12f,%.6f,%.3f,", id, tmin + k * 0.25,
            c ? c->ix / 16e6 + .004 : -1.0, c ? c->fd : 0.0,
            c ? c->coff : 0.0, c ? c->cn0 : 0.0, c ? c->nav_time : -1.0);
        if (c && c->nav_time >= 0.0) {
            for (int j = 0; j < 250; j++) printf("%02X", c->frame[j]);
        }
        printf("\n");
    }
    fflush(stdout);
    sdr_buff_free(buff);
    return 1;
}

// Evaluate a manifest using only public receiver interfaces.
int main(int argc, char **argv)
{
    if (argc != 2 && argc != 3) return 1;
    FILE *fp = fopen(argv[1], "r");
    if (!fp) return 1;
    sdr_func_init("");
    sdr_log_level(1);
    if (argc == 3) {
        csk_time = atof(argv[2]);
        sdr_rcv_setopt("t_acq_csk", csk_time);
    }
    char line[2048], file[1024], sig[16];
    int id, prn;
    printf("id,threshold,found_s,fd,coff,acq_cn0,nav_s,frame\n");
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
