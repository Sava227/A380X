/* SPDX-License-Identifier: GPL-3.0-or-later */
/* with: a380x_fws.c a380x_fws_signals.c a380x_fws_ecl.c a380x_fws_lines.c a380x_aurals.c */
/* The voices and chimes of an aircraft whose own recordings are silent (the public one) or not there at all: the chimes come from
 * a380x_chime.h, the voices from X-Plane's own alert folder, the rest is spoken, never over another callout. With recordings, or
 * with FlyByWire's pack in the aircraft, nothing of that happens. The pretended X-Plane and the flights are those of
 * test_part_alerts_flight.c.
 * Run: test_part_aural_stand_ins <empty folder> */
#define main alerts_flight_main
#define ALERTS_SPEAKING
#include "test_part_alerts_flight.c"
#undef main

static double speech_until;   /* A.t when the computer's voice is through */
static int over;              /* a callout began while another one was still to be heard */
static void speaking(void)
{
    const char *words = spoken[(speeches - 1) % 64];
    int i = ARRAY_LEN(aural_words);
    while (--i >= 0 && strcmp(aural_words[i].words, words)) {}
    CHECK(i >= 0, "unknown words: %s", words);
    if (A.t < speech_until - 0.11 || aur.channel[AUR_VOICE_SLOT]) ++over;      /* 0.11: the clocks of flight and callouts differ by a frame */
    speech_until = A.t + aural_words[i].seconds;
}
static int said(const char *words) { int n = 0; for (int i = 0; i < speeches && i < 64; ++i) n += !strcmp(spoken[i], words); return n; }

static void silent_wav(const char *file)
{
    char path[1300];
    static unsigned char w[8044];
    FILE *f;
    write_wav("plugin/sounds/cockpit", file, 0.5, 16);
    snprintf(path, sizeof(path), "%s/plugin/sounds/cockpit/%s", work, file);
    f = fopen(path, "rb+"); if (!f) abort();
    fseek(f, 44, SEEK_SET); fwrite(w, 1, 8000, f); fclose(f);
}

/* A chime is as loud as it may be, begins and ends without a knock and has its tone. */
static void chimes_made(void)
{
    static const struct { const char *name; int kind; double seconds, hz, quietest, loudest; } c[] = {
        {"master warning", CHIME_CRC, 2.25, 1000, -20, -9}, {"C chord", CHIME_CCHORD, 1.5, 512, -9, -3}, {"triple click", CHIME_TRIPLE_CLICK, 0.6, 1600, -28, -12},
        {"seat belts", CHIME_SEATBELT, 2.0, 494, -36, -24}, {"cavalry charge", CHIME_CAVALRY, 0.4, 1660, -16, -12}};
    for (int i = 0; i < ARRAY_LEN(c); ++i) {
        unsigned bytes = 0;
        int rate = 0, top = 0;
        short *d = chime_make(c[i].kind, &bytes, &rate);
        double sum = 0, re = 0, im = 0, db;
        int n = (int)bytes / 2;
        about = c[i].name;
        CHECK(d && fabs((double)n / rate - c[i].seconds) < 1e-3);
        for (int k = 0; k < n; ++k) {
            double v = d[k] / 32768.0;
            top = abs(d[k]) > top ? abs(d[k]) : top; sum += v * v;
            re += v * cos(6.283185307 * c[i].hz * k / rate); im += v * sin(6.283185307 * c[i].hz * k / rate);
        }
        db = 10 * log10(sum / n);
        CHECK(top < 32700, "clips: %d", top); CHECK(db > c[i].quietest && db < c[i].loudest, "%.1f dB", db);
        CHECK(abs(d[n - 1]) < 330, "knocks at its end: %d", d[n - 1]);
        CHECK((re * re + im * im) / n / n > 0.02 * sum / n, "not its tone");
        free(d);
    }
}

static void whole_approach(const char *name, int autoland, double from)
{
    trouble(name, 1); speeches = over = 0; speech_until = 0; V.autoland = autoland; V.ils = 1;
    in_the_air(from / tan(3 / 57.2958) * FT - 300, from, 170, 2, 1); hold(2, 0, 170);
    fmsa_fms.out.dh_valid = 1; fmsa_fms.out.dh_ft = 200; approach(0); hold(4, 0, 100); fmsa_fms.out.dh_valid = 0;
    CHECK(!over, "%d callouts over another one", over);
}

int main(int argc, char **argv)
{
    static const char *const alert[] = {"sink", "glideslope", "tcas", "1000ft", "500ft", "400ft", "300ft", "200ft", "100ft", "50ft", "40ft", "30ft", "20ft", "10ft",
                                        "mini", "pull", "stall"};
    int i;
    if (argc < 2) { puts("usage: test_part_aural_stand_ins <empty folder>"); return 2; }
    snprintf(work, sizeof(work), "%s", argv[1]);
    folder("plugin"); folder("plugin/sounds"); folder("plugin/sounds/cockpit"); folder("Resources"); folder("Resources/sounds"); folder("Resources/sounds/alert");
    refs.on_ground = &xp[X_ON_GROUND]; adirs_raw[AR_SPEED] = &xp[X_TIME];
    chimes_made();

    /* X-Plane's voices, and place holders of ours; then no file of ours at all: the same */
    for (i = 0; i < ARRAY_LEN(alert); ++i) { char file[40]; snprintf(file, sizeof(file), "%s.wav", alert[i]); write_wav("Resources/sounds/alert", file, 0.5, 8); }
    pack_there = 0;
    for (int empty = 0; empty < 2; ++empty) {
        for (i = 0; i < AUR_COUNT; ++i) if (aural_files[i].file) { char path[1300]; if (!empty) silent_wav(aural_files[i].file);
            else { snprintf(path, sizeof(path), "%s/plugin/sounds/cockpit/%s", work, aural_files[i].file); remove(path); } }
        aurals_start(); about = "the log";
        CHECK(aur.loaded == 23 && aur.stand_ins == 19 && strstr(logged, "23/34 samples") && strstr(logged, "19 of them are X-Plane's own"), "%s", logged);
        CHECK(fabs(aur.core.seconds[AUR_PULL_UP] - 0.8) < 1e-3 && fabs(aur.core.seconds[AUR_STALL] - 0.5) < 1e-3 && aur.core.spoken[AUR_RETARD] && !aur.core.spoken[AUR_RA_500]);
        whole_approach("everything by stand-ins", 0, 2700);
        CHECK(heard[AUR_RA_1000] == 1 && heard[AUR_RA_500] == 1 && heard[AUR_RA_400] == 1 && heard[AUR_RA_100] == 1 && heard[AUR_MINIMUM] == 1);
        CHECK(said("Two thousand five hundred") == 1 && said("Two thousand") == 1 && said("Hundred above") == 1 && !said("Minimum"));
        CHECK(said("Eighty") + said("Ninety") + said("Seventy") + said("Sixty") >= 2 && said("Retard") >= 1 && !said("Five hundred"));
        /* the chimes and the loops */
        trouble("warnings", 1); V.ecam = 1; in_the_air(60000, 5000, 250, 0, 0); hold(15, 0, 250); fwsa.in.eng_fire_detected[0] = 1; hold(3, 0, 250);
        CHECK(heard[AUR_CRC] == 1 && aurals_crc_covers());
        trouble("too low", 0); speeches = over = 0; speech_until = 0; in_the_air(9000, 1200, 165, 2, 0); down_to(505, -750, 155); until(GPWS_LOW_GEAR, 2, -750, 150); hold(1.5, -750, 150);
        CHECK(said("Too low, gear") == 1); A.gear = 1; until(GPWS_LOW_FLAPS, 40, -750, 150); hold(1.5, -750, 150); CHECK(said("Too low, flaps") == 1 && !over);
        trouble("terrain", 0); speeches = 0; in_the_air(60000, 5000, 250, 0, 0); hold(1, 0, 250); nd_data.taws_caution = 1; hold(3, 0, 250); CHECK(said("Terrain ahead") == 1);
        nd_data.taws_warning = 1; hold(3, 0, 250); CHECK(heard[AUR_PULL_UP] == 1 && said("Terrain ahead") == 1);
        trouble("outside", 0); speeches = 0; view[CS_VIEW_EXTERNAL] = 1; in_the_air(60000, 5000, 250, 0, 0); nd_data.taws_caution = 1; hold(9, 0, 250); CHECK(!speeches, "heard outside");
        nd_data.taws_caution = 0;
        /* the pack comes (or is only switched off): it has its own voices, and what was silent with it stays silent */
        for (i = 0; i < 2; ++i) {
            trouble("the pack is there", 0); pack_there = 1; pack_on = i; speeches = 0; in_the_air(60000, 5000, 250, 0, 0); hold(1, 0, 250); nd_data.taws_caution = 1; hold(9, 0, 250);
            nd_data.taws_caution = 0; CHECK(!speeches && aur.core.seconds[AUR_TERRAIN_AHEAD] == 0 && (aur.core.seconds[AUR_TOO_LOW_GEAR] > 0) == i);
        }
        pack_there = 0; aurals_stop();
    }

    /* X-Plane has no voices either: the computer's voice says every height */
    for (i = 0; i < ARRAY_LEN(alert); ++i) { char path[1300]; snprintf(path, sizeof(path), "%s/Resources/sounds/alert/%s.wav", work, alert[i]); remove(path); }
    aurals_start(); whole_approach("all spoken", 1, 1200);
    CHECK(said("One thousand") == 1 && said("Five hundred") == 1 && said("Minimum") == 1 && said("Fifty") + said("Forty") + said("Thirty") >= 1);
    aurals_stop();

    /* our own recordings: nothing is spoken, nothing stands in */
    for (i = 0; i < AUR_COUNT; ++i) if (aural_files[i].file) write_wav("plugin/sounds/cockpit", aural_files[i].file, 0.6, 16);
    for (i = 0; i < ARRAY_LEN(alert); ++i) { char file[40]; snprintf(file, sizeof(file), "%s.wav", alert[i]); write_wav("Resources/sounds/alert", file, 0.5, 8); }
    pack_there = 1; aurals_start(); about = "our own recordings";
    CHECK(aur.loaded == 34 && !aur.stand_ins && !strstr(logged, "of them are") && fabs(aur.core.seconds[AUR_RA_500] - 0.6) < 1e-3 && fabs(aur.core.seconds[AUR_CRC] - 0.6) < 1e-3, "%s", logged);
    whole_approach("our own recordings", 0, 2700); CHECK(!speeches);
    aurals_stop();
    puts("stand-ins for missing voices and chimes: chimes measured, X-Plane's voices, spoken callouts one at a time, unchanged with recordings and with the pack: passed");
    return 0;
}
