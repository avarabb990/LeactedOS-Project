/* audio.h - Intel AC97 sound card (qemu ... -audiodev dsound,id=snd0 -device AC97,audiodev=snd0), software mixer,
 * tones, a note sequencer and WAV playback. Included by kernel.c after the PCI helpers. */
#define AU_RATE 48000                  /* the AC97 codec runs at 48 kHz */
#define AU_NBUF 32                     /* DMA buffers in the ring */
#define AU_FRAMES 1024                 /* stereo frames per buffer (about 21 ms) */
#define AU_AHEAD 5                     /* buffers kept queued ahead of the card (about 100 ms of latency) */
#define AU_START 3                     /* buffers queued when the card is started */
#define AU_VOICES 4                    /* 0: note sequencer / beeps, 1: WAV, 2..3: free */
#define AU_WAV_MAX (4 * 1024 * 1024)

struct au_bde { u32 addr; u16 len; u16 flags; };                 /* buffer descriptor: address, samples (not frames), flags */
static struct { struct au_bde bdl[AU_NBUF]; i16 buf[AU_NBUF][AU_FRAMES * 2]; } au_dma __attribute__((aligned(4096)));
static u16 au_nam, au_nabm;            /* I/O bases: mixer (BAR0) and bus master (BAR1) */
static int au_ok, au_run, au_wr, au_idle, au_peak;
static int au_vol = 70, au_mute, au_chime = 1;                   /* settings: 0..100, mute, startup sound */
static char au_card[40];

struct au_note { u16 freq, ms; u8 vol; };                        /* freq 0 = rest */
struct au_voice {
    int on, kind;                      /* kind 0 tone, 1 WAV */
    u32 ph, st; int vol, wave, rem, age;                         /* tone: phase, step, 0 sine 1 square 2 triangle, frames left, frames played */
    const u8 *d; u32 n, pos, rs; int ch, bits;                   /* WAV: data, frames, position (16.16), step (16.16 per output frame) */
};
static struct au_voice au_v[AU_VOICES];
static struct au_note au_seq[64]; static int au_seq_n, au_seq_i;
static u8 au_wav[AU_WAV_MAX];
static char au_name[48];

static u32 au_dma_addr(const void *p) {
#ifdef HOST
    return (u32)((const u8 *)p - (const u8 *)&au_dma);              /* the fake card in the host tests resolves this against au_dma */
#else
    return (u32)(unsigned long)p;                                    /* the kernel is identity mapped */
#endif
}
static int au_sine(u32 ph) {                                         /* -256..256, interpolated from the 60 point table */
    u32 a = (ph >> 16) * 60; int i = (int)(a >> 16), fr = (int)(a & 0xFFFF);
    int s0 = sin60[i], s1 = sin60[i >= 59 ? 0 : i + 1];
    return s0 + (((s1 - s0) * fr) >> 16);
}
static u32 au_step(u32 hz) { return hz * 89478u + hz * 485u / 1000u; }   /* hz * 2^32 / 48000 without 64 bit division */

static void au_tone_on(struct au_voice *v, u32 hz, int ms, int vol, int wave) {
    memset(v, 0, sizeof *v);
    v->on = 1; v->kind = 0; v->st = au_step(hz); v->vol = hz ? vol : 0; v->wave = wave;
    v->rem = ms * (AU_RATE / 1000); if (v->rem < 1) v->rem = 1;
}
static void au_seq_next(void) {
    if (au_seq_i < au_seq_n) { struct au_note *n = &au_seq[au_seq_i++]; au_tone_on(&au_v[0], n->freq, n->ms, n->vol, 0); }
    else au_seq_n = au_seq_i = 0;
}
static void au_play_notes(const struct au_note *n, int cnt) {
    if (cnt > 64) cnt = 64;
    memcpy(au_seq, n, (size_t)cnt * sizeof *n); au_seq_n = cnt; au_seq_i = 0;
    au_v[0].on = 0; au_seq_next();
}
static void snd_beep(u32 hz, int ms, int vol) { struct au_note n = { (u16)hz, (u16)ms, (u8)vol }; au_play_notes(&n, 1); }
static void snd_stop(void) { for (int i = 0; i < AU_VOICES; i++) au_v[i].on = 0; au_seq_n = au_seq_i = 0; au_name[0] = 0; }
static int snd_busy(void) { for (int i = 0; i < AU_VOICES; i++) if (au_v[i].on) return 1; return au_seq_n != 0; }
/* a note string like "C4:200 E4:200 G4:400 R:100" (R = rest) */
static int snd_note_hz(const char *s, const char **end) {
    static const int semi[7] = { 9, 11, 0, 2, 4, 5, 7 };             /* A B C D E F G in semitones above C */
    if (*s == 'R' || *s == 'r') { *end = s + 1; return 0; }
    if (*s < 'A' || *s > 'G') return -1;
    int n = semi[*s - 'A']; s++;
    if (*s == '#') { n++; s++; } else if (*s == 'b') { n--; s++; }
    int oct = 4; if (*s >= '0' && *s <= '9') oct = *s++ - '0';
    int k = (oct - 4) * 12 + n - 0;                                  /* semitones from C4 (261.63 Hz) */
    static const int c4[12] = { 262, 277, 294, 311, 330, 349, 370, 392, 415, 440, 466, 494 };
    int idx = ((k % 12) + 12) % 12, o = (k - idx) / 12;
    int hz = c4[idx]; for (; o > 0; o--) hz *= 2; for (; o < 0; o++) hz /= 2;
    *end = s; return hz;
}
static int snd_play_string(const char *s, int vol) {
    struct au_note nt[64]; int cnt = 0;
    while (*s && cnt < 64) {
        while (*s == ' ') s++;
        if (!*s) break;
        const char *e; int hz = snd_note_hz(s, &e); if (hz < 0) return -1;
        int ms = 250; s = e;
        if (*s == ':') { s++; ms = 0; while (*s >= '0' && *s <= '9') ms = ms * 10 + (*s++ - '0'); if (ms < 20 || ms > 5000) return -1; }
        nt[cnt].freq = (u16)hz; nt[cnt].ms = (u16)ms; nt[cnt].vol = (u8)vol; cnt++;
        if (*s && *s != ' ') return -1;
    }
    if (!cnt) return -1;
    au_play_notes(nt, cnt); return cnt;
}
static void snd_chime(void) {                                        /* startup sound: a rising major chord */
    static const struct au_note c[] = { { 523, 130, 55 }, { 659, 130, 55 }, { 784, 130, 55 }, { 1047, 420, 55 } };
    if (au_chime && au_ok && !snd_busy()) au_play_notes(c, 4);
}
static void snd_error(void) { static const struct au_note c[] = { { 330, 110, 60 }, { 0, 40, 0 }, { 247, 220, 60 } }; if (au_ok) au_play_notes(c, 3); }
static const char snd_demo_notes[] = "E4:180 E4:180 F4:180 G4:180 G4:180 F4:180 E4:180 D4:180 C4:180 C4:180 D4:180 E4:180 E4:270 D4:90 D4:360 "
                                     "E4:180 E4:180 F4:180 G4:180 G4:180 F4:180 E4:180 D4:180 C4:180 C4:180 D4:180 E4:180 D4:270 C4:90 C4:360";

static u32 au_rd32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static u32 au_rd16(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8; }
/* play a WAV file (PCM, 8 or 16 bit, mono or stereo, 8..96 kHz) from a buffer that stays valid while it plays. NULL or an error text. */
static const char *snd_play_wav(const u8 *b, u32 len, const char *name) {
    if (len < 44 || memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4)) return "Not a WAV file.";
    u32 pos = 12, rate = 0, ch = 0, bits = 0, fmt = 0; const u8 *data = 0; u32 dlen = 0;
    while (pos + 8 <= len) {
        u32 sz = au_rd32(b + pos + 4);
        if (!memcmp(b + pos, "fmt ", 4) && sz >= 16 && pos + 8 + 16 <= len) { fmt = au_rd16(b + pos + 8); ch = au_rd16(b + pos + 10); rate = au_rd32(b + pos + 12); bits = au_rd16(b + pos + 22); }
        else if (!memcmp(b + pos, "data", 4)) { data = b + pos + 8; dlen = sz; if (pos + 8 + dlen > len) dlen = len - pos - 8; break; }
        pos += 8 + sz + (sz & 1);
    }
    if (!fmt) return "WAV has no fmt chunk.";
    if (!data) return "WAV has no data.";
    if (fmt != 1) return "Only uncompressed PCM WAV is supported.";
    if (ch < 1 || ch > 2 || (bits != 8 && bits != 16)) return "Use 8 or 16 bit, mono or stereo.";
    if (rate < 8000 || rate > 96000) return "Sample rate must be 8000 to 96000 Hz.";
    u32 fr = dlen / (ch * bits / 8);
    if (!fr) return "WAV is empty.";
    struct au_voice *v = &au_v[1]; memset(v, 0, sizeof *v);
    v->kind = 1; v->d = data; v->n = fr; v->ch = (int)ch; v->bits = (int)bits; v->vol = 100; v->rs = rate * 512u / 375u;                    /* rate / 48000 as 16.16 */ v->on = 1;
    kstrcpy(au_name, name ? name : "audio", sizeof au_name);
    return 0;
}
static int au_sample(const struct au_voice *v, u32 i, int c) {       /* one sample of frame i, channel c, as 16 bit */
    u32 k = i * (u32)v->ch + (u32)(c < v->ch ? c : 0);
    if (v->bits == 8) return ((int)v->d[k] - 128) * 256;
    return (i16)au_rd16(v->d + k * 2);
}
static void au_mix(i16 *out, int frames) {
    int peak = 0;
    for (int f = 0; f < frames; f++) {
        int l = 0, r = 0;
        for (int vi = 0; vi < AU_VOICES; vi++) {
            struct au_voice *v = &au_v[vi];
            if (!v->on) continue;
            if (v->kind == 0) {
                int s;
                if (v->wave == 1) s = (v->ph & 0x80000000u) ? -256 : 256;
                else if (v->wave == 2) { int t = (int)(v->ph >> 22) - 512; s = (t < 0 ? -t : t) - 256; s *= 2; if (s > 256) s = 256; }
                else s = au_sine(v->ph);
                int amp = v->vol * 90;                                         /* up to ~9000 of 32767 per voice at vol 100 */
                int env = 256;                                                 /* short fade in and out against clicks */
                if (v->age < 240) env = v->age * 256 / 240;
                if (v->rem < 480) { int e2 = v->rem * 256 / 480; if (e2 < env) env = e2; }
                s = s * amp / 256 * env / 256;
                l += s; r += s;
                v->ph += v->st; v->age++;
                if (--v->rem <= 0) { v->on = 0; if (vi == 0) au_seq_next(); }
            } else {
                u32 i = v->pos >> 16, fr = v->pos & 0xFFFF;
                if (i + 1 >= v->n) { if (i < v->n) { l += au_sample(v, i, 0); r += au_sample(v, i, 1); } v->on = 0; continue; }
                int a0 = au_sample(v, i, 0), a1 = au_sample(v, i + 1, 0), b0 = au_sample(v, i, 1), b1 = au_sample(v, i + 1, 1);
                l += (a0 + (int)(((long long)(a1 - a0) * (long long)fr) >> 16)) * v->vol / 100;
                r += (b0 + (int)(((long long)(b1 - b0) * (long long)fr) >> 16)) * v->vol / 100;
                v->pos += v->rs;
            }
        }
        l = au_mute ? 0 : l * au_vol / 100; r = au_mute ? 0 : r * au_vol / 100;
        l = l > 32767 ? 32767 : l < -32768 ? -32768 : l;
        r = r > 32767 ? 32767 : r < -32768 ? -32768 : r;
        out[f * 2] = (i16)l; out[f * 2 + 1] = (i16)r;
        int m = (l < 0 ? -l : l) > (r < 0 ? -r : r) ? (l < 0 ? -l : l) : (r < 0 ? -r : r);
        if (m > peak) peak = m;
    }
    au_peak = peak;
}

/* ---- the card ---- */
#define NAM_RESET 0x00
#define NAM_MASTER 0x02
#define NAM_PCM 0x18
#define NABM_PO 0x10                   /* PCM out box: +0 BDBAR, +4 CIV, +5 LVI, +6 SR, +8 PICB, +0xA PIV, +0xB CR */
#define NABM_GLOB_CNT 0x2C
#define NABM_GLOB_STA 0x30
static int audio_init(void) {
    au_ok = 0; au_card[0] = 0;
    for (int bus = 0; bus < 4; bus++)
        for (int dev = 0; dev < 32; dev++) {
            u32 id = pci_read(bus, dev, 0, 0);
            if ((id & 0xFFFF) != 0x8086 || (pci_read(bus, dev, 0, 8) >> 16) != 0x0401) continue;   /* Intel, multimedia audio */
            u32 b0 = pci_read(bus, dev, 0, 0x10), b1 = pci_read(bus, dev, 0, 0x14);
            if (!(b0 & 1) || !(b1 & 1)) continue;
            au_nam = (u16)(b0 & ~3u); au_nabm = (u16)(b1 & ~3u);
            pci_write(bus, dev, 0, 4, pci_read(bus, dev, 0, 4) | 5);                              /* I/O space + bus master */
            outl(au_nabm + NABM_GLOB_CNT, 0x02);                                                   /* cold reset released */
            for (int i = 0; i < 100000 && !(inl(au_nabm + NABM_GLOB_STA) & 0x100); i++) { }        /* primary codec ready */
            outw(au_nam + NAM_RESET, 0);
            outw(au_nam + NAM_MASTER, 0x0000);                                                     /* hardware volume at 0 dB: ours is in software */
            outw(au_nam + NAM_PCM, 0x0808);
            ksnprintf(au_card, sizeof au_card, "Intel AC97 (I/O %x, %x)", au_nam, au_nabm);
            au_ok = 1; return 1;
        }
    return 0;
}
static void au_halt(void) { outb(au_nabm + NABM_PO + 0xB, 0); au_run = 0; }
static void au_fill(int k) {
    au_mix(au_dma.buf[k], AU_FRAMES);
    au_dma.bdl[k].addr = au_dma_addr(au_dma.buf[k]); au_dma.bdl[k].len = AU_FRAMES * 2; au_dma.bdl[k].flags = 0;
}
static void au_start(void) {
    outb(au_nabm + NABM_PO + 0xB, 0x02);                                                           /* reset the PCM out registers */
    for (int i = 0; i < 100000 && (inb(au_nabm + NABM_PO + 0xB) & 2); i++) { }
    outl(au_nabm + NABM_PO, au_dma_addr(au_dma.bdl));
    for (au_wr = 0; au_wr < AU_START; au_wr++) au_fill(au_wr);
    outb(au_nabm + NABM_PO + 5, (u8)(au_wr - 1));
    outb(au_nabm + NABM_PO + 0xB, 0x01);                                                           /* run */
    au_run = 1; au_idle = 0;
}
/* called every frame: keeps the ring of DMA buffers filled while something plays */
static void audio_pump(void) {
    if (!au_ok) return;
    int active = snd_busy();
    if (!au_run) { if (active) au_start(); else au_peak = 0; return; }
    if (inw(au_nabm + NABM_PO + 6) & 1) { au_start(); return; }                                    /* the card ran dry: restart the stream */
    au_idle = active ? 0 : au_idle + 1;
    if (au_idle > 60) { au_halt(); au_peak = 0; return; }                                          /* silent for a while: stop the card */
    int civ = inb(au_nabm + NABM_PO + 4), ahead = (au_wr - civ) & (AU_NBUF - 1);
    while (ahead < AU_AHEAD) { au_fill(au_wr); au_wr = (au_wr + 1) & (AU_NBUF - 1); ahead++; }
    outb(au_nabm + NABM_PO + 5, (u8)((au_wr - 1) & (AU_NBUF - 1)));
}
