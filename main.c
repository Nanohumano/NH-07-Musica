/*
 * Musica — NANOHUMANO LABS app for ESP32_P4_Launcher (M5Stack Tab5, 1280x720).
 *
 *  microSD: every .mp3 under /sd/music (sub-folders too), ID3 title/artist, seek, shuffle.
 *  Radio:   the stations in /sd/music/radios.txt ("Name | URL", MP3 or AAC streams, written
 *           with a starter list on the first run), with the song title from the ICY metadata.
 *
 * Decoding is the launcher's (CODC: esp_audio_codec MP3/AAC); output through AUDI.
 */
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "nh.h"

PAPP_MANIFEST(.id = "nanohumano.musica", .name = "Musica", .version = PAPP_APP_VERSION, .main_stack = 16384);

#define W UI_W
#define H UI_H
#define MUSIC_DIR "/sd/music"
#define RADIOS_TXT "/sd/music/radios.txt"
#define MAX_FILES 2000
#define MAX_ST 48

enum { SRC_SD = 0, SRC_RADIO = 1 };
enum { ST_IDLE, ST_CONNECT, ST_PLAY, ST_ERROR };

/* ── Library ────────────────────────────────────────────────────────────── */

static char **s_files;
static int s_nfiles;
typedef struct { char name[48]; char url[240]; } station_t;
static station_t s_st[MAX_ST];
static int s_nst;

static const char *const DEFAULT_RADIOS =
    "# Emisoras para la app Musica (NANOHUMANO LABS)\n"
    "# Una por linea:  Nombre | URL   (streams MP3 o AAC, http o https)\n"
    "Cadena SER | https://playerservices.streamtheworld.com/api/livestream-redirect/CADENASER.mp3\n"
    "LOS40 | https://playerservices.streamtheworld.com/api/livestream-redirect/LOS40.mp3\n"
    "LOS40 Classic | https://playerservices.streamtheworld.com/api/livestream-redirect/LOS40_CLASSIC.mp3\n"
    "LOS40 Dance | https://playerservices.streamtheworld.com/api/livestream-redirect/LOS40_DANCE.mp3\n"
    "LOS40 Urban | https://playerservices.streamtheworld.com/api/livestream-redirect/LOS40_URBAN.mp3\n"
    "Cadena Dial | https://playerservices.streamtheworld.com/api/livestream-redirect/CADENADIAL.mp3\n"
    "Radiole | https://playerservices.streamtheworld.com/api/livestream-redirect/RADIOLE.mp3\n"
    "M80 Radio | https://playerservices.streamtheworld.com/api/livestream-redirect/M80RADIO.mp3\n"
    "Kiss FM | https://kissfm.kissfmradio.cires21.com/kissfm.mp3\n"
    "Radio Paradise | http://stream.radioparadise.com/mp3-128\n";

static int cmp_path(const void *a, const void *b) { return strcasecmp(*(char *const *)a, *(char *const *)b); }

static bool is_mp3(const char *n)
{
    size_t l = strlen(n);
    return l > 4 && strcasecmp(n + l - 4, ".mp3") == 0 && n[0] != '.';
}

static void scan_dir(const papp_if_fs_t *fs, const char *dir, int depth)
{
    papp_dir_t *d = fs->opendir(dir);
    if (!d) return;
    papp_dirent_t e;
    char **subs = NULL;
    int nsubs = 0;
    while (fs->readdir(d, &e) == 1 && s_nfiles < MAX_FILES) {
        size_t l = strlen(dir) + strlen(e.name) + 2;
        char *p = malloc(l);
        snprintf(p, l, "%s/%s", dir, e.name);
        if (e.is_dir && depth < 3 && e.name[0] != '.') {
            subs = realloc(subs, sizeof(char *) * (nsubs + 1));
            subs[nsubs++] = p;                  /* after closedir: few directories open at once */
        } else if (!e.is_dir && is_mp3(e.name)) {
            s_files[s_nfiles++] = p;
        } else free(p);
    }
    fs->closedir(d);
    for (int i = 0; i < nsubs; i++) {
        scan_dir(fs, subs[i], depth + 1);
        free(subs[i]);
    }
    free(subs);
}

static char *read_text(const papp_if_fs_t *fs, const char *path)
{
    long n = fs->size(path);
    if (n <= 0 || n > 64 * 1024) return NULL;
    papp_file_t *f = fs->open(path, "rb");
    if (!f) return NULL;
    char *b = malloc(n + 1);
    size_t r = fs->read(f, b, n);
    fs->close(f);
    b[r] = 0;
    return b;
}

static void load_library(void)
{
    const papp_if_fs_t *fs = papp_fs();
    s_files = malloc(sizeof(char *) * MAX_FILES);
    if (!fs) return;
    fs->mkdir(MUSIC_DIR);
    scan_dir(fs, MUSIC_DIR, 0);
    qsort(s_files, s_nfiles, sizeof(char *), cmp_path);

    char *txt = read_text(fs, RADIOS_TXT);
    if (!txt) {                                  /* first run: write the starter list */
        papp_file_t *f = fs->open(RADIOS_TXT, "wb");
        if (f) { fs->write(f, DEFAULT_RADIOS, strlen(DEFAULT_RADIOS)); fs->close(f); }
        txt = strdup(DEFAULT_RADIOS);
    }
    for (char *line = txt, *next; line && *line && s_nst < MAX_ST; line = next) {
        next = strchr(line, '\n');
        if (next) *next++ = 0;
        char *bar = strchr(line, '|');
        if (line[0] == '#' || !bar) continue;
        *bar = 0;
        char *name = line, *url = bar + 1;
        while (*name == ' ') name++;
        while (*url == ' ') url++;
        for (char *e = name + strlen(name); e > name && isspace((unsigned char)e[-1]); ) *--e = 0;
        for (char *e = url + strlen(url); e > url && isspace((unsigned char)e[-1]); ) *--e = 0;
        if (!*url) continue;
        nh_ascii(s_st[s_nst].name, sizeof(s_st[0].name), name);
        snprintf(s_st[s_nst].url, sizeof(s_st[0].url), "%s", url);
        s_nst++;
    }
    free(txt);
}

static void display_name(char *out, size_t n, const char *path)
{
    const char *b = strrchr(path, '/');
    b = b ? b + 1 : path;
    char tmp[256];
    snprintf(tmp, sizeof(tmp), "%s", b);
    size_t l = strlen(tmp);
    if (l > 4) tmp[l - 4] = 0;                  /* ".mp3" */
    for (char *p = tmp; *p; p++) if (*p == '_') *p = ' ';
    nh_ascii(out, n, tmp);
}

/* ── Player (its own thread) ────────────────────────────────────────────── */

static papp_mutex_t *s_mx;
static volatile int s_req_src = -1, s_req_idx;
static volatile uint32_t s_gen;                 /* +1 = abort what is playing */
static volatile int s_play_src = -1, s_play_idx = -1, s_state = ST_IDLE;
static volatile bool s_paused, s_shuffle, s_quit;
static volatile int s_vol = 70, s_level;
static volatile long s_seek_permille = -1;
static volatile int s_elapsed_s = -1, s_total_s = -1, s_kbps;
static volatile int s_progress = 0;            /* 0..1000 */
static char s_title[160], s_sub[160], s_err[120];

static void set_info(const char *title, const char *sub)
{
    papp_mutex_lock(s_mx);
    if (title) nh_ascii(s_title, sizeof(s_title), title);
    if (sub) nh_ascii(s_sub, sizeof(s_sub), sub);
    papp_mutex_unlock(s_mx);
}

static void set_error(const char *fmt, int v)
{
    papp_mutex_lock(s_mx);
    snprintf(s_err, sizeof(s_err), fmt, v);
    papp_mutex_unlock(s_mx);
    s_state = ST_ERROR;
}

static void request(int src, int idx)
{
    papp_mutex_lock(s_mx);
    s_req_src = src;
    s_req_idx = idx;
    s_gen++;
    papp_mutex_unlock(s_mx);
}

static void stop_playing(void)
{
    s_gen++;
    s_req_src = -1;
}

typedef struct {
    uint32_t gen;
    const papp_if_codc_t *codc;
    papp_dec_t *dec;
    papp_audio_stream_t *a;
    int rate, ch, vol;
    int16_t *pcm;
    int64_t frames_out;
} play_t;

static bool aborted(const play_t *p) { return papp_exit_requested() || s_quit || s_gen != p->gen; }

/* Everything the decoder has ready -> the audio stream (blocks while the ring is full) */
static void drain(play_t *p)
{
    papp_dec_audio_t info;
    int n;
    while (!aborted(p) && (n = p->codc->receive_audio(p->dec, p->pcm, PAPP_DEC_AUDIO_MAX, &info)) > 0) {
        if (!p->a || (int)info.rate != p->rate || info.channels != p->ch) {
            if (p->a) papp_audio_close(p->a);
            papp_audio_cfg_t cfg = { .rate = info.rate, .channels = info.channels, .format = PAPP_AUDIO_S16,
                                     .latency_ms = 250 };
            p->a = papp_audio_open(&cfg);
            p->rate = info.rate;
            p->ch = info.channels;
            p->vol = -1;
            if (!p->a) return;
        }
        if (p->vol != s_vol) { papp_audio_set_gain(p->a, s_vol); p->vol = s_vol; }
        int peak = 0;
        for (int i = 0; i < n * p->ch; i += 7) {
            int v = p->pcm[i] < 0 ? -p->pcm[i] : p->pcm[i];
            if (v > peak) peak = v;
        }
        s_level = peak * 100 / 32768;
        size_t done = 0;
        while (done < (size_t)n && !aborted(p)) {
            while (s_paused && !aborted(p) && s_play_src == SRC_SD) {
                papp_audio_pause(p->a, true);
                papp_delay_ms(30);
            }
            papp_audio_pause(p->a, false);
            done += papp_audio_write(p->a, p->pcm + done * p->ch, n - done, 200);
            if (p->vol != s_vol) { papp_audio_set_gain(p->a, s_vol); p->vol = s_vol; }
        }
        p->frames_out += n;
    }
}

static bool feed(play_t *p, const void *data, size_t len)
{
    int r = p->codc->send(p->dec, data, len, 0);
    while (r == PAPP_E_LIMIT && !aborted(p)) {
        drain(p);
        r = p->codc->send(p->dec, data, len, 0);
    }
    drain(p);
    return !aborted(p);
}

/* ID3v2: "TIT2" / "TPE1" text frames */
static void id3_text(const uint8_t *d, int len, char *out, size_t n)
{
    if (len < 2) return;
    int enc = d[0];
    char tmp[200];
    size_t o = 0;
    if (enc == 1 || enc == 2) {
        bool le = enc == 1;
        int i = 1;
        if (len >= 3 && d[1] == 0xFF && d[2] == 0xFE) { le = true; i = 3; }
        else if (len >= 3 && d[1] == 0xFE && d[2] == 0xFF) { le = false; i = 3; }
        for (; i + 1 < len && o + 1 < sizeof(tmp); i += 2) {
            unsigned cu = le ? d[i] | d[i + 1] << 8 : d[i] << 8 | d[i + 1];
            if (!cu) break;
            tmp[o++] = cu < 0x100 ? (char)cu : '?';
        }
    } else {
        for (int i = 1; i < len && d[i] && o + 1 < sizeof(tmp); i++) tmp[o++] = (char)d[i];
    }
    tmp[o] = 0;
    nh_ascii(out, n, tmp);
}

static long id3_skip(const papp_if_fs_t *fs, papp_file_t *f, char *title, char *artist)
{
    uint8_t h[10];
    if (fs->read(f, h, 10) != 10 || memcmp(h, "ID3", 3) != 0) return 0;
    long size = (h[6] & 127) << 21 | (h[7] & 127) << 14 | (h[8] & 127) << 7 | (h[9] & 127);
    long total = size + 10 + ((h[5] & 0x10) ? 10 : 0);
    int ver = h[3];
    long keep = size < 64 * 1024 ? size : 64 * 1024;
    uint8_t *t = malloc(keep);
    if (t && fs->read(f, t, keep) == (size_t)keep) {
        int hl = ver >= 3 ? 10 : 6;
        for (long i = 0; i + hl < keep;) {
            if (!t[i]) break;
            long fl;
            if (ver == 4) fl = (t[i + 4] & 127) << 21 | (t[i + 5] & 127) << 14 | (t[i + 6] & 127) << 7 | (t[i + 7] & 127);
            else if (ver == 3) fl = (long)t[i + 4] << 24 | t[i + 5] << 16 | t[i + 6] << 8 | t[i + 7];
            else fl = t[i + 3] << 16 | t[i + 4] << 8 | t[i + 5];
            if (fl <= 0 || i + hl + fl > keep) break;
            const uint8_t *d = t + i + hl;
            if (!memcmp(t + i, ver >= 3 ? "TIT2" : "TT2", ver >= 3 ? 4 : 3)) id3_text(d, fl, title, 120);
            if (!memcmp(t + i, ver >= 3 ? "TPE1" : "TP1", ver >= 3 ? 4 : 3)) id3_text(d, fl, artist, 120);
            i += hl + fl;
        }
    }
    free(t);
    return total;
}

/* Bitrate (kbit/s) of the first MPEG audio frame in buf, 0 if none */
static int mp3_kbps(const uint8_t *b, int n)
{
    static const short v1[16] = { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0 };
    static const short v2[16] = { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0 };
    for (int i = 0; i + 4 < n; i++) {
        if (b[i] != 0xFF || (b[i + 1] & 0xE0) != 0xE0) continue;
        int ver = (b[i + 1] >> 3) & 3, layer = (b[i + 1] >> 1) & 3, br = b[i + 2] >> 4;
        if (ver == 1 || layer != 1 || br == 0 || br == 15) continue;
        return ver == 3 ? v1[br] : v2[br];
    }
    return 0;
}

static void play_file(play_t *p, int idx)
{
    const papp_if_fs_t *fs = papp_fs();
    const char *path = s_files[idx];
    long size = fs->size(path);
    papp_file_t *f = fs->open(path, "rb");
    if (!f) { set_error("No se puede abrir el archivo (%d)", idx); return; }
    char title[128] = "", artist[128] = "";
    long start = id3_skip(fs, f, title, artist);
    fs->seek(f, start, 0);
    if (!title[0]) display_name(title, sizeof(title), path);
    if (!artist[0]) {                            /* the folder name */
        char tmp[256];
        snprintf(tmp, sizeof(tmp), "%s", path);
        char *sl = strrchr(tmp, '/');
        if (sl) { *sl = 0; sl = strrchr(tmp, '/'); }
        strcpy(artist, sl && strcmp(sl + 1, "music") ? sl + 1 : "microSD");
    }
    set_info(title, artist);

    static uint8_t buf[8192];
    size_t n = fs->read(f, buf, sizeof(buf));
    int kbps = mp3_kbps(buf, (int)n);
    s_kbps = kbps;
    long body = size - start;
    s_total_s = kbps ? (int)(body * 8 / (kbps * 1000L)) : -1;
    s_state = ST_PLAY;
    long pos = start;
    while (n > 0 && !aborted(p)) {
        pos += n;
        if (!feed(p, buf, n)) break;
        if (s_seek_permille >= 0) {
            long to = start + body / 1000 * s_seek_permille;
            s_seek_permille = -1;
            fs->seek(f, to, 0);
            p->codc->flush(p->dec);
            if (p->a) papp_audio_clear(p->a);
            pos = to;
        }
        s_progress = body > 0 ? (int)((pos - start) * 1000 / body) : 0;
        s_elapsed_s = kbps ? (int)((pos - start) * 8 / (kbps * 1000L)) : -1;
        n = fs->read(f, buf, sizeof(buf));
    }
    fs->close(f);
    if (!aborted(p)) {                          /* the end: what the decoder holds, then the ring */
        p->codc->send(p->dec, NULL, 0, 0);
        drain(p);
        while (p->a && !aborted(p)) {
            papp_audio_stats_t st;
            papp_audio_stats(p->a, &st);
            if (!st.queued_frames) break;
            papp_delay_ms(20);
        }
        /* next song (unless the user asked for something else meanwhile) */
        papp_mutex_lock(s_mx);
        if (s_gen == p->gen && s_req_src < 0 && s_nfiles) {
            s_req_src = SRC_SD;
            s_req_idx = s_shuffle ? (int)(((unsigned)papp_time_us() * 2654435761u) % s_nfiles) : (idx + 1) % s_nfiles;
        }
        papp_mutex_unlock(s_mx);
    }
}

static bool read_exact(const papp_if_net_t *net, papp_http_t *h, void *dst, int len, const play_t *p)
{
    int got = 0;
    while (got < len && !aborted(p)) {
        int r = net->http_read(h, (char *)dst + got, len - got);
        if (r <= 0) return false;
        got += r;
    }
    return got == len;
}

static void play_radio(play_t *p, int idx)
{
    const papp_if_net_t *net = papp_net();
    station_t *st = &s_st[idx];
    set_info(st->name, "Conectando...");
    s_state = ST_CONNECT;
    s_total_s = -1;
    s_progress = 0;
    if (!net || net->up(15000) != PAPP_E_OK) { set_error("Sin WiFi%.0d", 0); return; }
    papp_net_event_t e;
    while (net->poll_event(&e)) {}

    papp_http_req_t req = { .url = st->url, .headers = "Icy-MetaData: 1\r\nUser-Agent: NanohumanoTab5/1.0\r\n",
                            .timeout_ms = 10000 };
    int status = 0;
    papp_http_t *h = net->http_open(&req, &status);
    if (!h || status != 200) {
        if (h) net->http_close(h);
        set_error("La emisora no responde (%d)", status);
        return;
    }
    char hv[96];
    int metaint = net->http_header(h, "icy-metaint", hv, sizeof(hv)) > 0 ? atoi(hv) : 0;
    s_kbps = net->http_header(h, "icy-br", hv, sizeof(hv)) > 0 ? atoi(hv) : 0;
    bool aac = net->http_header(h, "content-type", hv, sizeof(hv)) > 0 && strstr(hv, "aac");
    if (aac) {                                   /* the stream is AAC: another decoder */
        p->codc->close(p->dec);
        p->dec = NULL;
        papp_dec_cfg_t cfg = { .codec = PAPP_CODEC_AAC, .cores = 1, .prio = PAPP_PRIO_HIGH };
        if (p->codc->open(&cfg, &p->dec) != PAPP_E_OK) {
            net->http_close(h);
            set_error("Sin decodificador AAC%.0d", 0);
            return;
        }
    }
    set_info(NULL, "En directo");
    s_state = ST_PLAY;

    static uint8_t buf[4096];
    static char meta[4096 + 1];
    int until = metaint;
    while (!aborted(p) && !s_paused) {
        int want = sizeof(buf);
        if (metaint && until < want) want = until;
        int r = want ? net->http_read(h, buf, want) : 0;
        if (want && r <= 0) { set_error("Se corto la emisora (%d)", r); break; }
        if (r > 0 && !feed(p, buf, r)) break;
        if (metaint) {
            until -= r;
            if (until == 0) {
                uint8_t l;
                if (!read_exact(net, h, &l, 1, p)) break;
                int ml = l * 16;
                if (ml && !read_exact(net, h, meta, ml, p)) break;
                meta[ml] = 0;
                char *t = strstr(meta, "StreamTitle='");
                if (t) {
                    t += 13;
                    char *end = strstr(t, "';");
                    if (end) *end = 0;
                    if (*t) set_info(NULL, t);
                }
                until = metaint;
            }
        }
    }
    net->http_close(h);
    if (s_paused) s_state = ST_IDLE;
}

static int player_thread(void *arg)
{
    (void)arg;
    const papp_if_codc_t *codc = papp_codc();
    int16_t *pcm = malloc(PAPP_DEC_AUDIO_MAX * 2 * sizeof(int16_t));
    while (!papp_exit_requested() && !s_quit) {
        papp_mutex_lock(s_mx);
        int src = s_req_src, idx = s_req_idx;
        uint32_t gen = s_gen;
        s_req_src = -1;
        papp_mutex_unlock(s_mx);
        if (src < 0) { papp_delay_ms(20); continue; }

        s_play_src = src;
        s_play_idx = idx;
        s_paused = false;
        s_err[0] = 0;
        s_elapsed_s = -1;
        s_progress = 0;
        s_level = 0;
        play_t p = { .gen = gen, .codc = codc, .pcm = pcm, .vol = -1 };
        papp_dec_cfg_t cfg = { .codec = PAPP_CODEC_MP3, .cores = 1, .prio = PAPP_PRIO_HIGH };
        if (!codc || codc->open(&cfg, &p.dec) != PAPP_E_OK) {
            set_error("Este launcher no decodifica MP3%.0d", 0);
            continue;
        }
        if (src == SRC_SD) play_file(&p, idx);
        else play_radio(&p, idx);
        if (p.dec) codc->close(p.dec);
        if (p.a) papp_audio_close(p.a);
        s_level = 0;
        if (s_state != ST_ERROR && s_gen == gen && s_req_src < 0 && !s_paused) s_state = ST_IDLE;
    }
    free(pcm);
    return 0;
}

/* ── UI ─────────────────────────────────────────────────────────────────── */

enum {
    ID_ROW = 1,                                  /* 1..20 = list rows */
    ID_TAB_SD = 40, ID_TAB_RADIO, ID_UP, ID_DOWN, ID_PREV, ID_PLAY, ID_NEXT, ID_VOLM, ID_VOLP, ID_SHUF, ID_SEEK,
    ID_STOP,
};
#define LIST_X 24
#define LIST_Y 168
#define LIST_W 740
#define LIST_H 532
#define ROW_H 58
#define ROWS ((LIST_H - 16) / ROW_H)

static int s_tab = SRC_SD, s_top[2];
static bool s_dirty = true;

static int count(int tab) { return tab == SRC_SD ? s_nfiles : s_nst; }

static void act(int id, int x)
{
    s_dirty = true;
    if (id == NH_ID_CLOSE) { s_quit = true; return; }
    if (id >= ID_ROW && id < ID_ROW + ROWS) {
        int i = s_top[s_tab] + id - ID_ROW;
        if (i < count(s_tab)) request(s_tab, i);
        return;
    }
    int n = count(s_tab);
    switch (id) {
    case ID_TAB_SD: s_tab = SRC_SD; break;
    case ID_TAB_RADIO: s_tab = SRC_RADIO; break;
    case ID_UP: s_top[s_tab] -= ROWS - 1; if (s_top[s_tab] < 0) s_top[s_tab] = 0; break;
    case ID_DOWN:
        if (s_top[s_tab] + ROWS < n) s_top[s_tab] += ROWS - 1;
        break;
    case ID_PLAY:
        if (s_play_src < 0) { if (count(s_tab)) request(s_tab, 0); }
        else if (s_play_src == SRC_RADIO) {
            if (s_state == ST_PLAY || s_state == ST_CONNECT) stop_playing(), s_state = ST_IDLE;
            else request(SRC_RADIO, s_play_idx);
        } else if (s_state == ST_IDLE || s_state == ST_ERROR) request(SRC_SD, s_play_idx);
        else s_paused = !s_paused;
        break;
    case ID_PREV:
    case ID_NEXT: {
        int src = s_play_src >= 0 ? s_play_src : s_tab, cnt = count(src);
        if (!cnt) break;
        int i = s_play_idx < 0 ? 0 : s_play_idx;
        if (id == ID_NEXT && src == SRC_SD && s_shuffle) i = (int)(((unsigned)papp_time_us() * 2654435761u) % cnt);
        else i = (i + (id == ID_NEXT ? 1 : cnt - 1)) % cnt;
        request(src, i);
        break;
    }
    case ID_VOLM: s_vol = s_vol >= 5 ? s_vol - 5 : 0; break;
    case ID_VOLP: s_vol = s_vol <= 95 ? s_vol + 5 : 100; break;
    case ID_SHUF: s_shuffle = !s_shuffle; break;
    case ID_SEEK:
        if (s_play_src == SRC_SD && s_state == ST_PLAY) {
            int v = (x - 812) * 1000 / 416;
            s_seek_permille = v < 0 ? 0 : v > 999 ? 999 : v;
        }
        break;
    case ID_STOP: stop_playing(); s_state = ST_IDLE; break;
    }
}

static void tab_pill(int x, const char *label, bool on, int id)
{
    ui_rrect(x, 102, 190, 52, 10, ui_pressed_color(id, on ? C_MINT : C_RAISED));
    ui_text_c(ui_med, x + 95, 128, label, on ? C_INK : C_TEXT);
    ui_hit(x, 96, 190, 64, id, UI_TAP);
}

static void draw_list(void)
{
    nh_card(LIST_X, LIST_Y, LIST_W, LIST_H);
    int n = count(s_tab);
    if (!n) {
        int cx = LIST_X + LIST_W / 2;
        if (s_tab == SRC_SD) {
            ui_text_c(ui_med, cx, LIST_Y + 220, "No hay MP3 en la microSD", C_TEXT);
            ui_text_c(ui_small, cx, LIST_Y + 262, "Copialos a la carpeta /music (con subcarpetas si quieres)", C_DIM);
        } else {
            ui_text_c(ui_med, cx, LIST_Y + 220, "Sin emisoras", C_TEXT);
            ui_text_c(ui_small, cx, LIST_Y + 262, "Edita /music/radios.txt:  Nombre | URL", C_DIM);
        }
        return;
    }
    int top = s_top[s_tab];
    for (int r = 0; r < ROWS && top + r < n; r++) {
        int i = top + r, y = LIST_Y + 8 + r * ROW_H;
        bool playing = s_play_src == s_tab && s_play_idx == i;
        if (playing) ui_rrect(LIST_X + 8, y + 3, LIST_W - 80, ROW_H - 6, 10, C_RAISED);
        char name[160], num[16];
        if (s_tab == SRC_SD) display_name(name, sizeof(name), s_files[i]);
        else snprintf(name, sizeof(name), "%s", s_st[i].name);
        snprintf(num, sizeof(num), "%d", i + 1);
        ui_text_r(ui_small, LIST_X + 66, y + ROW_H / 2, num, playing ? C_MINT : C_FAINT);
        ui_text_n(ui_med, LIST_X + 84, ui_line_top(ui_med, y + ROW_H / 2), name, 200, playing ? C_MINT : C_TEXT,
                  LIST_X + LIST_W - 84);
        if (r < ROWS - 1 && i + 1 < n) ui_fill(LIST_X + 24, y + ROW_H, LIST_W - 104, 1, C_GRID);
        ui_hit(LIST_X, y, LIST_W - 72, ROW_H, ID_ROW + r, UI_TAP);
    }
    /* page buttons */
    int bx = LIST_X + LIST_W - 64;
    bool can_up = top > 0, can_down = top + ROWS < n;
    ui_rrect(bx, LIST_Y + 12, 52, 120, 10, ui_pressed_color(ID_UP, can_up ? C_RAISED : C_PANEL));
    nh_tri(bx + 26, LIST_Y + 50, bx + 12, LIST_Y + 86, bx + 40, LIST_Y + 86, can_up ? C_MINT : C_FAINT);
    ui_hit(bx - 8, LIST_Y, 68, 150, ID_UP, UI_TAP);
    ui_rrect(bx, LIST_Y + LIST_H - 132, 52, 120, 10, ui_pressed_color(ID_DOWN, can_down ? C_RAISED : C_PANEL));
    nh_tri(bx + 12, LIST_Y + LIST_H - 86, bx + 40, LIST_Y + LIST_H - 86, bx + 26, LIST_Y + LIST_H - 50,
           can_down ? C_MINT : C_FAINT);
    ui_hit(bx - 8, LIST_Y + LIST_H - 150, 68, 150, ID_DOWN, UI_TAP);
    char pg[32];
    snprintf(pg, sizeof(pg), "%d-%d", top + 1, top + ROWS < n ? top + ROWS : n);
    ui_text_c(ui_small, bx + 26, LIST_Y + LIST_H / 2 - 12, pg, C_FAINT);
    snprintf(pg, sizeof(pg), "de %d", n);
    ui_text_c(ui_small, bx + 26, LIST_Y + LIST_H / 2 + 14, pg, C_FAINT);
}

static void fmt_time(char *b, size_t n, int s)
{
    if (s < 0) snprintf(b, n, "--:--");
    else snprintf(b, n, "%d:%02d", s / 60, s % 60);
}

static void round_btn(float cx, float cy, float r, int id, bool primary)
{
    ui_disc(cx, cy, r, ui_pressed_color(id, primary ? C_MINT : C_RAISED), 255);
    ui_hit((int)(cx - r - 6), (int)(cy - r - 6), (int)(2 * r + 12), (int)(2 * r + 12), id, UI_TAP);
}

static void draw_player(void)
{
    const int x = 784, y = 102, w = 472, h = 598;
    nh_card(x, y, w, h);
    int src = s_play_src, st = s_state;
    bool radio = src == SRC_RADIO;
    const char *eyebrow = src < 0 ? "LISTO" : st == ST_ERROR ? "ERROR" : st == ST_CONNECT ? "CONECTANDO"
                          : radio ? "EN DIRECTO" : s_paused ? "EN PAUSA" : "REPRODUCIENDO";
    nh_text_spaced(ui_small, x + 28, y + 30, eyebrow, st == ST_ERROR ? C_ORANGE : C_MINT, 3);
    if (radio && st == ST_PLAY) ui_disc(x + w - 36, y + 30, 8, ((papp_time_us() / 500000) & 1) ? C_RED : C_ORANGE, 255);

    /* the "screen": brand grid with level bars */
    int sx = x + 28, sy = y + 56, sw = w - 56, sh = 170;
    ui_rrect(sx, sy, sw, sh, 12, UI_RGB(0x0B0F14));
    for (int gx = sx + 12; gx < sx + sw - 4; gx += 25) ui_fill(gx, sy + 4, 1, sh - 8, UI_RGB(0x12232C));
    for (int gy = sy + 12; gy < sy + sh - 4; gy += 25) ui_fill(sx + 4, gy, sw - 8, 1, UI_RGB(0x12232C));
    int nb = 24, bw = (sw - 40) / nb;
    float lvl = s_level / 100.0f;
    float t = (float)(papp_time_us() / 1000) / 1000.0f;
    bool live = st == ST_PLAY && !s_paused;
    for (int i = 0; i < nb; i++) {
        float v = live ? lvl * (0.45f + 0.55f * fabsf(sinf(t * (3.1f + i * 0.37f) + i * 1.7f))) : 0.04f;
        int bh = (int)(v * (sh - 40)) + 4;
        ui_rrect(sx + 20 + i * bw, sy + sh - 18 - bh, bw - 5, bh, 3, i % 6 == 5 ? C_ORANGE : C_MINT);
    }

    char title[160], sub[160], err[120];
    papp_mutex_lock(s_mx);
    snprintf(title, sizeof(title), "%s", src < 0 ? "Elige una cancion o emisora" : s_title);
    snprintf(sub, sizeof(sub), "%s", src < 0 ? "" : s_sub);
    snprintf(err, sizeof(err), "%s", s_err);
    papp_mutex_unlock(s_mx);
    ui_text_wrap(ui_med, x + 28, y + 244, w - 56, title, C_TEXT, 2);
    ui_text_wrap(ui_small, x + 28, y + 318, w - 56, st == ST_ERROR ? err : sub, st == ST_ERROR ? C_ORANGE : C_DIM, 2);

    /* progress / live */
    int py = y + 384;
    if (src == SRC_SD) {
        ui_rrect(x + 28, py, 416, 8, 4, C_BORDER);
        int px = 416 * s_progress / 1000;
        if (px > 0) ui_rrect(x + 28, py, px + 4, 8, 4, C_MINT);
        ui_disc(x + 28 + px, py + 4, 10, C_TEXT, 255);
        ui_hit(x + 20, py - 24, 432, 56, ID_SEEK, UI_TAP);
        char a[16], b[16];
        fmt_time(a, sizeof(a), s_elapsed_s);
        fmt_time(b, sizeof(b), s_total_s);
        ui_text_l(ui_small, x + 28, py + 34, a, C_FAINT);
        ui_text_r(ui_small, x + 444, py + 34, b, C_FAINT);
    } else if (radio) {
        char b[48];
        if (s_kbps) snprintf(b, sizeof(b), "Radio por internet  -  %d kbps", s_kbps);
        else snprintf(b, sizeof(b), "Radio por internet");
        ui_text_l(ui_small, x + 28, py + 10, b, C_FAINT);
    }

    /* transport */
    float cy = y + 482, cx = x + w / 2.0f;
    round_btn(cx - 130, cy, 36, ID_PREV, false);
    nh_tri(cx - 122, cy - 14, cx - 122, cy + 14, cx - 142, cy, C_TEXT);
    ui_fill((int)cx - 148, (int)cy - 14, 5, 28, C_TEXT);
    round_btn(cx + 130, cy, 36, ID_NEXT, false);
    nh_tri(cx + 122, cy - 14, cx + 122, cy + 14, cx + 142, cy, C_TEXT);
    ui_fill((int)cx + 143, (int)cy - 14, 5, 28, C_TEXT);
    round_btn(cx, cy, 50, ID_PLAY, true);
    bool showing_pause = st == ST_PLAY && !s_paused;
    if (showing_pause && !radio) {
        ui_rrect((int)cx - 15, (int)cy - 18, 10, 36, 3, C_INK);
        ui_rrect((int)cx + 5, (int)cy - 18, 10, 36, 3, C_INK);
    } else if ((showing_pause || st == ST_CONNECT) && radio) {
        ui_rrect((int)cx - 16, (int)cy - 16, 32, 32, 4, C_INK);       /* stop */
    } else {
        nh_tri(cx - 12, cy - 20, cx - 12, cy + 20, cx + 22, cy, C_INK);
    }

    /* volume + shuffle */
    int vy = y + 562;
    round_btn(x + 52, vy, 22, ID_VOLM, false);
    ui_fill(x + 43, vy - 2, 18, 4, C_TEXT);
    round_btn(x + 290, vy, 22, ID_VOLP, false);
    ui_fill(x + 281, vy - 2, 18, 4, C_TEXT);
    ui_fill(x + 288, vy - 9, 4, 18, C_TEXT);
    ui_rrect(x + 86, vy - 4, 170, 8, 4, C_BORDER);
    ui_rrect(x + 86, vy - 4, 170 * s_vol / 100 + 4, 8, 4, C_MINT);
    char v[8];
    snprintf(v, sizeof(v), "%d", s_vol);
    ui_text_c(ui_small, x + 171, vy - 22, v, C_FAINT);
    if (!radio && !(src < 0 && s_tab == SRC_RADIO)) {
        ui_rrect(x + 330, vy - 22, 114, 44, 10, ui_pressed_color(ID_SHUF, s_shuffle ? C_MINT : C_RAISED));
        ui_text_c(ui_small, x + 387, vy, "Aleatorio", s_shuffle ? C_INK : C_DIM);
        ui_hit(x + 324, vy - 30, 126, 60, ID_SHUF, UI_TAP);
    }
}

static void draw(papp_surface_t *s)
{
    nh_begin(s);
    char sub[64];
    snprintf(sub, sizeof(sub), "%d canciones  -  %d emisoras", s_nfiles, s_nst);
    nh_header("Musica", sub, NULL);
    tab_pill(LIST_X, "microSD", s_tab == SRC_SD, ID_TAB_SD);
    tab_pill(LIST_X + 206, "Radio", s_tab == SRC_RADIO, ID_TAB_RADIO);
    draw_list();
    draw_player();
    ui_end(s);
    s_dirty = false;
}

int main(int argc, char **argv)
{
    papp_surface_t *s = ui_open();
    if (!s) return 1;
    s_mx = papp_mutex_create(false);
    nh_begin(s);
    nh_header("Musica", "leyendo la microSD...", NULL);
    ui_end(s);
    load_library();
    if (!s_nfiles) s_tab = SRC_RADIO;

    papp_thread_cfg_t tc = { .name = "player", .stack_size = 24 * 1024, .prio = PAPP_PRIO_HIGH, .core = 1 };
    papp_thread_t *th = papp_thread_create(player_thread, NULL, &tc);
    /* "radio N" / "sd N": start playing at once (tests, autostart) */
    if (argc >= 3 && (!strcmp(argv[1], "radio") || !strcmp(argv[1], "sd"))) {
        int src = argv[1][0] == 'r' ? SRC_RADIO : SRC_SD, i = atoi(argv[2]);
        if (i >= 0 && i < count(src)) { s_tab = src; request(src, i); }
    }

    int64_t last = 0;
    while (!papp_exit_requested() && !s_quit) {
        ui_touch(s, act);
        int64_t now = papp_time_us();
        bool animate = s_state == ST_PLAY || s_state == ST_CONNECT;
        if (s_dirty || now - last > (animate ? 80000 : 1000000)) {
            draw(s);
            last = now;
        } else {
            papp_delay_ms(15);
        }
    }
    s_quit = true;
    s_gen++;
    if (th) papp_thread_join(th, 3000, NULL);
    return 0;
}
