/* SPDX-License-Identifier: GPL-3.0-or-later
 * Aircraft Check without X-Plane (a380x_check.h): every row in every state, X-Plane's Log.txt in pieces of any size, and the
 * filter of the report with a made-up account, made-up codes and made-up paths. */
#include <math.h>
#include "a380x_check.h"

static int errors, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++errors; fprintf(stderr, "line %d: %s\n", __LINE__, #c); } } while (0)

/* ---- The rows ---- */
static ChkRow row[CHKR_COUNT];
static ChkLog log_;
static ChkFacts good(void)
{
    ChkFacts f;
    memset(&f, 0, sizeof f);
    f.version = "0.2.0-beta.20261231"; f.xplane = 12441;
    for (int k = 0; k < CHKP_COUNT; ++k) { f.part[k].state = CHK_ON; snprintf(f.part[k].version, sizeof f.part[k].version, "%s", f.version); }
    f.helper = f.part[0];
    f.autopilot = CHK_AP_RUNS; f.displays = CHK_DU_RUN; f.systems = CHK_SYS_RUN;
    f.nav = CHK_NAV_THERE; snprintf(f.airac, sizeof f.airac, "2612");
    f.until[0] = 2026; f.until[1] = 12; f.until[2] = 24; f.today[0] = 2026; f.today[1] = 12; f.today[2] = 23;
    f.detents = f.lever_used = 1; f.levers = 2;
    f.law_ready = f.law_on = f.law_followed = 1;
    f.callouts = f.callouts_all = 30; f.pack = f.sound_on = 1; f.clips = f.clips_all = 335;
    f.textures = 1; f.texture_mb = 1250; f.fps = 42.4; f.others = 23; f.ended = CHK_END_NORMAL; f.ended_after = 95.4; f.ended_in = "terrain picture";
    return f;
}
/* The state of one row and a piece of its text; every other row is as good() has it, and every text can be shown as it is. */
static int is(const ChkFacts *f, int k, ChkState state, const char *piece)
{
    const ChkFacts well = good();
    ChkRow other[CHKR_COUNT];
    chk_rows(row, f, &log_, 1); chk_rows(other, &well, &log_, 1);
    for (int i = 0; i < CHKR_COUNT; ++i) {
        const size_t n = strlen(row[i].text);
        if (n < 10 || n > sizeof row[i].text - 2 || row[i].text[n - 1] != '.') { fprintf(stderr, "%s: no whole sentence: %s\n", chk_row_names[i], row[i].text); return 0; }
        for (const char *s = row[i].text; *s; ++s) if (*s < ' ' || *s > '~' || *s == '!') { fprintf(stderr, "a sign that does not belong there: %s\n", row[i].text); return 0; }
        if (i != k && row[i].state != other[i].state) {
            if ((k == CHKR_PARTS && i == CHKR_AUTOPILOT) || (k == CHKR_AUTOPILOT && i == CHKR_PARTS)) continue;      /* one plugin, two rows */
            if (k == CHKR_TEXTURES || k == CHKR_MEMORY) continue;
            fprintf(stderr, "%s has changed too\n", chk_row_names[i]); return 0;
        }
    }
    if (row[k].state == state && strstr(row[k].text, piece)) return 1;
    fprintf(stderr, "%s: %s, %s\n", chk_row_names[k], chk_state_names[row[k].state], row[k].text);
    return 0;
}
#define WITH(change) (f = good(), change, &f)

static void rows(void)
{
    ChkFacts f = good();
    memset(&log_, 0, sizeof log_);
    log_.card_mb = 12124; log_.scale = log_.worst = 1;
    chk_rows(row, &f, &log_, 1);
    for (int i = 0; i < CHKR_COUNT; ++i) { CHECK(row[i].state == CHK_OK); CHECK(strlen(chk_row_names[i]) < 20); }
    CHECK(is(&f, CHKR_PARTS, CHK_OK, "Version 0.2.0-beta.20261231."));

    /* one version for everything */
    CHECK(is(WITH(strcpy(f.part[CHKP_DOORS].version, "0.1.0-alpha.20261220")), CHKR_PARTS, CHK_LOOK, "From another version: doors. Close X-Plane and press Repair"));
    CHECK(chk_mixed(&f) == 1);
    CHECK(is(WITH(f.part[CHKP_TRIM].version[0] = 0), CHKR_PARTS, CHK_LOOK, "another version: trim panel."));       /* it does not say it yet: older */
    CHECK(is(WITH(f.helper.version[0] = 0), CHKR_PARTS, CHK_LOOK, "another version: display helper."));
    CHECK(is(WITH((f.helper.version[0] = 0, f.helper.state = CHK_ABSENT)), CHKR_PARTS, CHK_OK, "belong together") && !chk_mixed(&f));   /* the row Displays says that */
    CHECK(is(WITH(strcpy(f.part[CHKP_OIT].version, "unknown")), CHKR_PARTS, CHK_OK, "belong together") && !chk_mixed(&f));              /* built without the file VERSION */
    CHECK(is(WITH(f.version = "unknown"), CHKR_PARTS, CHK_UNKNOWN, "does not say its version") && !chk_mixed(&f));
    CHECK(is(WITH((f.part[CHKP_AFS].state = CHK_ABSENT, f.part[CHKP_AFS].version[0] = 0)), CHKR_PARTS, CHK_LOOK, "Not loaded: autopilot.") && !chk_mixed(&f));
    CHECK(is(WITH((f.part[CHKP_AFS].version[0] = 0, f.part[CHKP_GROUND].state = CHK_ABSENT)), CHKR_PARTS, CHK_LOOK, "From another version: autopilot. Not loaded: ground equipment."));
    CHECK(is(WITH(f.part[CHKP_GROUND].state = CHK_OFF), CHKR_PARTS, CHK_LOOK, "Switched off: ground equipment."));
    CHECK(is(WITH(f.xplane = 12095), CHKR_PARTS, CHK_LOOK, "X-Plane 12.0 is too old"));
    CHECK(is(WITH(f.xplane = 12100), CHKR_PARTS, CHK_OK, "") && is(WITH(f.xplane = 0), CHKR_PARTS, CHK_OK, ""));
    f = good();
    for (int k = 1; k < CHKP_COUNT; ++k) f.part[k].version[0] = 0;
    f.helper.version[0] = 0;
    CHECK(is(&f, CHKR_PARTS, CHK_LOOK, "autopilot, ground equipment, trim panel, doors, OIT, control surfaces, display helper. " CHK_REPAIR) && chk_mixed(&f) == 7);

    CHECK(is(WITH(f.part[CHKP_AFS].state = CHK_OFF), CHKR_AUTOPILOT, CHK_LOOK, "switched off, so a simpler autopilot flies"));
    CHECK(is(WITH(f.part[CHKP_AFS].state = CHK_ABSENT), CHKR_AUTOPILOT, CHK_LOOK, "not loaded, so a simpler autopilot flies"));
    CHECK(is(WITH(f.autopilot = CHK_AP_REFUSED), CHKR_AUTOPILOT, CHK_LOOK, "another version"));
    CHECK(is(WITH(f.autopilot = CHK_AP_WAITING), CHKR_AUTOPILOT, CHK_UNKNOWN, "not answered"));

    CHECK(is(WITH(f.restarts = 2), CHKR_DISPLAYS, CHK_OK, "restarted"));
    CHECK(is(WITH(f.displays = CHK_DU_CHOSEN), CHKR_DISPLAYS, CHK_OK, "simple PFD"));
    CHECK(is(WITH(f.displays = CHK_DU_AGAIN), CHKR_DISPLAYS, CHK_UNKNOWN, "again"));
    CHECK(is(WITH(f.displays = CHK_DU_STARTING), CHKR_DISPLAYS, CHK_UNKNOWN, "still starting"));                          /* its program runs, no picture yet */
    CHECK(is(WITH(f.displays = CHK_DU_STOPS), CHKR_DISPLAYS, CHK_LOOK, "stops again and again"));
    CHECK(is(WITH(f.displays = CHK_DU_UNKNOWN), CHKR_DISPLAYS, CHK_UNKNOWN, "no display helper"));
    CHECK(is(WITH(f.displays = CHK_DU_SIMPLE), CHKR_DISPLAYS, CHK_LOOK, "Log.txt says why"));
    CHECK(is(WITH((f.displays = CHK_DU_SIMPLE, f.advice = "The reason, 100% of it.")), CHKR_DISPLAYS, CHK_LOOK, "100% of it"));

    CHECK(is(WITH(f.systems = CHK_SYS_REST), CHKR_SYSTEMS, CHK_OK, "are chosen"));
    CHECK(is(WITH(f.systems = CHK_SYS_NOT_HERE), CHKR_SYSTEMS, CHK_OK, "not part of this copy"));
    CHECK(is(WITH(f.systems = CHK_SYS_STARTING), CHKR_SYSTEMS, CHK_UNKNOWN, "starting"));
    CHECK(is(WITH(f.systems = CHK_SYS_SILENT), CHKR_SYSTEMS, CHK_LOOK, "not started"));
    CHECK(is(WITH((f.systems = CHK_SYS_STOPPED, f.modules = 3, f.modules_most = 4)), CHKR_SYSTEMS, CHK_LOOK, "3 of 4 run"));
    CHECK(is(WITH(f.systems = CHK_SYS_OFF), CHKR_SYSTEMS, CHK_LOOK, "switched off") && is(WITH(f.systems = CHK_SYS_NOT_LOADED), CHKR_SYSTEMS, CHK_LOOK, "could not be loaded"));

    CHECK(is(WITH(f.nav = CHK_NAV_NONE), CHKR_NAV, CHK_LOOK, "None was found") && is(WITH(f.nav = CHK_NAV_UNKNOWN), CHKR_NAV, CHK_UNKNOWN, "Not loaded yet"));
    CHECK(is(WITH((void)0), CHKR_NAV, CHK_OK, "AIRAC 2612 from X-Plane, valid until 24 Dec 2026."));
    CHECK(is(WITH(f.today[2] = 24), CHKR_NAV, CHK_OK, "It ended on 24 Dec 2026"));                                   /* the day the next cycle begins; still no fault */
    CHECK(is(WITH((f.today[0] = 2027, f.today[1] = 1, f.today[2] = 2, f.nav_custom = 1)), CHKR_NAV, CHK_OK, "from Custom Data. It ended"));
    CHECK(is(WITH(f.nav_partly = 1), CHKR_NAV, CHK_UNKNOWN, "Only a part"));
    CHECK(is(WITH(f.airac[0] = 0), CHKR_NAV, CHK_OK, "do not name a cycle") && is(WITH(f.until[1] = 0), CHKR_NAV, CHK_OK, "do not name a cycle"));

    CHECK(is(WITH(f.detents = 0), CHKR_LEVERS, CHK_LOOK, "fcu-calibration.ini"));
    CHECK(is(WITH((f.lever_unreadable = 1, f.lever_used = 0)), CHKR_LEVERS, CHK_LOOK, "cannot be read") && is(WITH(f.lever_trouble = 1), CHKR_LEVERS, CHK_LOOK, "missing"));
    CHECK(is(WITH((f.lever_used = 0, f.lever_trouble = 2)), CHKR_LEVERS, CHK_LOOK, "Engines 3 and 4 have no lever."));
    CHECK(is(WITH((f.lever_used = 0, f.lever_off = 1)), CHKR_LEVERS, CHK_OK, "switched off"));                              /* saved, and the pilot does not want it now */
    CHECK(is(WITH(f.lever_used = 0), CHKR_LEVERS, CHK_UNKNOWN, "Not calibrated") && is(WITH(f.lever_used = f.levers = 0), CHKR_LEVERS, CHK_OK, "keys and mouse"));

    CHECK(is(WITH(f.held = CHK_HOLD), CHKR_CONTROLS, CHK_LOOK, "no fly-by-wire") && is(WITH(f.held = CHK_HOLD - 1), CHKR_CONTROLS, CHK_UNKNOWN, "just"));
    CHECK(is(WITH(f.held = f.thrust_held = 1), CHKR_CONTROLS, CHK_OK, "moves them"));                                      /* one second: the change from one of ours to the other */
    CHECK(is(WITH(f.thrust_held = CHK_HOLD), CHKR_CONTROLS, CHK_LOOK, "throttles") && is(WITH(f.thrust_held = 2), CHKR_CONTROLS, CHK_UNKNOWN, "just"));
    CHECK(is(WITH(f.steer_held = 60), CHKR_CONTROLS, CHK_OK, "nose wheel"));
    CHECK(is(WITH(f.law_on = 0), CHKR_CONTROLS, CHK_LOOK, "a380x/xp12/fbw/toggle") && is(WITH(f.law_followed = 0), CHKR_CONTROLS, CHK_LOOK, "direct law"));
    CHECK(is(WITH(f.law_ready = 0), CHKR_CONTROLS, CHK_LOOK, "not started") && is(WITH((f.replay = 1, f.held = 60)), CHKR_CONTROLS, CHK_UNKNOWN, "replay"));

    CHECK(is(WITH(f.callouts = 28), CHKR_SOUNDS, CHK_LOOK, "2 of 30") && is(WITH(f.clips = 300), CHKR_SOUNDS, CHK_LOOK, "35 of 335"));
    CHECK(is(WITH(f.pack = f.clips = f.clips_all = 0), CHKR_SOUNDS, CHK_OK, "X-Plane's sounds") && is(WITH(f.sound_on = 0), CHKR_SOUNDS, CHK_OK, "switched off"));
    CHECK(is(WITH(f.callouts = f.callouts_all = 0), CHKR_SOUNDS, CHK_UNKNOWN, "Not loaded yet"));

    CHECK(is(WITH(f.textures = 2), CHKR_TEXTURES, CHK_OK, "2K") && is(WITH(f.textures = 0), CHKR_TEXTURES, CHK_UNKNOWN, "cannot be recognised"));
    CHECK(is(WITH(f.fps = 0), CHKR_FRAMES, CHK_UNKNOWN, "measured") && is(WITH(f.fps = 19.4), CHKR_FRAMES, CHK_LOOK, "19 frames") && is(WITH(f.fps = 19.5), CHKR_FRAMES, CHK_OK, "20 frames"));
    CHECK(is(WITH(f.resting = "HeadShake"), CHKR_ADDONS, CHK_OK, "23 other plugins run. HeadShake moves your head"));
    CHECK(is(WITH(f.others = 1), CHKR_ADDONS, CHK_OK, "1 other plugin runs. It is not known") && is(WITH(f.others = 0), CHKR_ADDONS, CHK_OK, "No other plugin runs."));
    CHECK(is(WITH(strcpy(f.scripts, "A380X_XP12_Avionics.lua, A380X_XP12_Autopilot.lua, A380X_XP12_EFB.lua")), CHKR_ADDONS, CHK_LOOK, "A380X_XP12_EFB.lua."));

    /* the session before this one; not known: the row is left out */
    CHECK(is(WITH(f.ended = CHK_END_OURS), CHKR_LAST, CHK_LOOK, "unexpectedly after 95 minutes, while this part of the aircraft was at work: terrain picture. Press"));
    CHECK(is(WITH(f.ended = CHK_END_ELSEWHERE), CHKR_LAST, CHK_UNKNOWN, "after 95 minutes. None of the watched parts") && is(WITH((f.ended = CHK_END_ELSEWHERE, f.ended_after = 1.9)), CHKR_LAST, CHK_UNKNOWN, "in its first two minutes"));
    chk_rows(row, WITH(f.ended = CHK_END_UNKNOWN), &log_, 1); CHECK(row[CHKR_LAST].state == CHK_UNKNOWN && !row[CHKR_LAST].text[0]);

    /* video memory */
    f = good();
    CHECK(is(&f, CHKR_MEMORY, CHK_OK, "fit into your graphics card (12 GB)."));
    log_.scale = 16; CHECK(is(&f, CHKR_MEMORY, CHK_OK, "fit"));
    log_.scale = 0.5; CHECK(is(&f, CHKR_MEMORY, CHK_OK, "fit"));                                                      /* one step: nobody sees it */
    log_.heavy = 1; CHECK(is(&f, CHKR_MEMORY, CHK_LOOK, "(12 GB). Choose 2K"));
    f.textures = 2; CHECK(is(&f, CHKR_MEMORY, CHK_LOOK, "Lower X-Plane's texture quality, or close")); f.textures = 1;
    log_.heavy = 0; log_.scale = log_.worst = 0.0625; CHECK(is(&f, CHKR_MEMORY, CHK_LOOK, "blurs"));
    log_.scale = 1; CHECK(is(&f, CHKR_MEMORY, CHK_OK, "For a while"));
    log_.scale = log_.worst = 0; CHECK(is(&f, CHKR_MEMORY, CHK_OK, "fit"));                                           /* X-Plane never had to say anything */
    log_.card_mb = 0; CHECK(is(&f, CHKR_MEMORY, CHK_UNKNOWN, "does not tell it"));
    chk_rows(row, &f, &log_, 0); CHECK(row[CHKR_MEMORY].state == CHK_UNKNOWN && strstr(row[CHKR_MEMORY].text, "Being read"));
    chk_rows(row, &f, &log_, -1); CHECK(row[CHKR_MEMORY].state == CHK_UNKNOWN && strstr(row[CHKR_MEMORY].text, "cannot be read"));

    /* nothing is known: nothing is said to be wrong but what is known to be missing */
    memset(&f, 0, sizeof f); memset(&log_, 0, sizeof log_);
    f.version = "unknown";
    for (int k = 0; k < CHKP_COUNT; ++k) f.part[k].state = CHK_ON;
    f.law_ready = f.law_on = f.law_followed = f.detents = f.sound_on = 1;
    chk_rows(row, &f, &log_, 0);
    for (int i = 0; i < CHKR_COUNT; ++i) CHECK(row[i].state != CHK_LOOK);
}

/* ---- Log.txt ---- */
static const char mac_log[] =
    "Log.txt for X-Plane 12.4.4-r2-e8642cec (build 124419 Apple Silicon, Metal 0123456789abcdef0123456789abcdef01234567)\n"
    "Compiled on Nov  9 2026 16:27:38\nmacOS: Version 26.4.1 (Build 25E253)\n"
    "CPU type: Apple M1 Pro - Speed: 0.0-0.4 GHz - Cores: 10 Bus speed (mhz): 0 RAM (MB): 16384\n"
    "X-System folder:'/Users/fred.flug/X-Plane 12/', case sensitive=0\n"
    "0:00:00.000 I/GFX/MTL: \nSelected device:\nMetal Device        : Apple M1 Pro\nDevice memory       : 12713115648\n"
    "A380X version: 0.2.0-beta.20261231 (A380XGround)\n"
    "0:01:40.399 I/TEX: Target scale moved to 1.000000. Texture usage is 25.35 mb out of 7.23 gb available. Memory headroom is 7.39 gb\n"
    "0:04:02.761 E/PLG: A380X Ground Equipment created an instance for Aircraft/A380X/objects/a.obj\n"
    "0:04:03.000 I/ACF: A380X loaded\nFlyWithLua Info: not ours\n";
static const char windows_log[] =
    "Log.txt for X-Plane 12.4.4-r2-e8642cec (build 124419 Intel 64-bit, Vulkan 0123456789abcdef0123456789abcdef01234567)\r\n"
    "Windows 10.0 (build 26300/2)\r\nCPU type: AMD Ryzen 5 5500 - Speed: 3.6-4.0 GHz - Cores: 12\r\nPhysical Memory (total for computer): 34224861184\r\n"
    "Vulkan Device       : Radeon RX 5500 XT (17ed000000)\r\nVulkan Driver       : 2.0.353\r\nDevice memory       : 7741161472\r\n"
    "0:15:35.075 I/TEX: Target scale moved to 0.062500. Texture usage is 153.74 mb out of 700.40 mb available. Memory headroom is 564.62 mb\r\n"
    "0:16:42.402 I/TEX: Target scale moved to 0.500000. Texture usage is 2.01 gb out of 1.76 gb available. Memory headroom is -211.04 mb\r\n"
    "0:16:59.317 W/MEM: Entered heavy memory pressure state\r\n";

static void feed(ChkLog *l, const char *text, size_t piece)
{
    size_t n = strlen(text);
    memset(l, 0, sizeof *l);
    for (size_t at = 0; at < n; at += piece) chk_log_feed(l, text + at, n - at < piece ? n - at : piece);
}
static void logs(void)
{
    static ChkLog one, many;
    char line[900];
    feed(&one, mac_log, sizeof mac_log);
    CHECK(!strcmp(one.xplane, "12.4.4-r2-e8642cec (build 124419 Apple Silicon, Metal)") && !strcmp(one.system, "macOS: Version 26.4.1 (Build 25E253)"));
    CHECK(!strcmp(one.cpu, "Apple M1 Pro - Speed: 0.0-0.4 GHz - Cores: 10") && !strcmp(one.card, "Apple M1 Pro") && one.ram_mb == 16384. && fabs(one.card_mb - 12124.2) < 0.1);
    CHECK(one.scale == 1. && !one.heavy && one.nfirst == 1 && one.nlast == 0 && one.nmem == 1 && one.nsim == 1 && strstr(one.sim[0].text, "created an instance"));
    for (size_t piece = 1; piece < 200; ++piece) {
        feed(&many, mac_log, piece);
        CHECK(!strcmp(many.xplane, one.xplane) && many.lines == one.lines && many.nfirst == 1 && many.nsim == 1 && many.card_mb == one.card_mb && !strcmp(many.first[0].text, one.first[0].text));
    }
    feed(&one, windows_log, 7);
    CHECK(!strcmp(one.card, "Radeon RX 5500 XT") && !strcmp(one.driver, "2.0.353") && !strcmp(one.system, "Windows 10.0 (build 26300/2)"));
    CHECK(fabs(one.ram_mb / 1024. - 31.9) < 0.1 && fabs(one.card_mb / 1024. - 7.2) < 0.1);
    CHECK(one.scale == 0.5 && one.worst == 0.0625 && one.heavy == 1 && one.nmem == 3);
    chk_log_feed(&one, "0:17:12.000 I/MEM: Entered regular memory pressure state\n", 57);
    CHECK(!one.heavy);
    chk_log_feed(&one, "A380X half a line", 17); CHECK(one.nfirst == 0);
    chk_log_feed(&one, ", now whole\n", 12); CHECK(one.nfirst == 1 && !strcmp(one.first[0].text, "A380X half a line, now whole"));

    /* a very long line is cut, and the next one is whole again */
    memset(line, 'x', sizeof line); memcpy(line, "A380X ", 6); line[sizeof line - 1] = '\n';
    chk_log_feed(&one, line, sizeof line); chk_log_feed(&one, "A380X next\n", 11);
    CHECK(one.nfirst == 3 && !strcmp(one.first[1].text, "A380X ...") && !strcmp(one.first[2].text, "A380X next"));
    for (size_t k = 13; k < sizeof line - 1; k += 7) line[k] = ' ';
    chk_log_feed(&one, line, sizeof line); CHECK(one.nfirst == 4 && strlen(one.first[3].text) > CHK_LINE - 12 && strstr(one.first[3].text, " xxxxxx ..."));

    /* the same complaint 300 times: its first and its last one; two of a kind stay both */
    memset(&one, 0, sizeof one);
    for (int i = 0; i < 300; ++i) { snprintf(line, sizeof line, "A380X AFS: spoilers after %d.%d s\n", i, i % 10); chk_log_feed(&one, line, strlen(line)); }
    chk_log_feed(&one, "A380X AFS: AP1 engaged\nA380X AFS: AP2 engaged\n", 46);
    CHECK(one.nfirst == 4 && strstr(one.first[0].text, "after 0.0") && strstr(one.first[1].text, "after 299.9") && one.first[1].skipped == 298 && strstr(one.first[2].text, "AP1") && strstr(one.first[3].text, "AP2"));

    /* 1000 different lines: the first 80 and the last 200 */
    memset(&one, 0, sizeof one);
    for (int i = 0; i < 1000; ++i) {
        snprintf(line, sizeof line, "A380X line %c%c%c\n", 'a' + i / 100, 'a' + i / 10 % 10, 'a' + i % 10);
        chk_log_feed(&one, line, strlen(line));
    }
    CHECK(one.nfirst == CHK_FIRST && one.nlast == 1000 - CHK_FIRST && !strcmp(one.first[0].text, "A380X line aaa") && !strcmp(one.first[79].text, "A380X line ahj"));
    CHECK(!strcmp(one.last[(one.nlast - 1) % CHK_LAST].text, "A380X line jjj") && !strcmp(one.last[one.nlast % CHK_LAST].text, "A380X line iaa"));
    CHECK(chk_number(" 0.0625. Texture") == 0.0625 && chk_number("12") == 12. && chk_number("") == 0. && chk_number("x") == 0.);
}

/* ---- The filter ---- */
static ChkPrivate hidden;
static int holds(const char *text, const char *piece);
/* A line that does not fit is cut, and half a secret is one that the filter does not know: wherever it stands, nothing of it stays. */
static void cut(void)
{
    static const struct { const char *text, *half; } secret[] = {{"Kode-7.x", "Kode"}, {"KFZ88Q", "KFZ8"}, {"some.one@example.org", "some.one"}, {"1234567890123", "12345"},
        {"12345678-90ab-cdef-1234-567890abcdef", "12345678"}, {"/Users/otto/x/y", "/Users/o"}, {"https://example.org/4711", "example"}, {"192.168.100.112", "192.168"}, {"fred.flug", "fre"}};
    static ChkLog l;
    memset(&hidden, 0, sizeof hidden);
    chk_hide(&hidden, "Kode-7.x", "[code]"); chk_hide(&hidden, "KFZ88Q", "[flight number]"); chk_hide_name(&hidden, "fred.flug", "[name]");
    for (size_t k = 0; k < sizeof secret / sizeof *secret; ++k) for (int at = CHK_LINE - 45; at < CHK_LINE + 5; ++at) {
        char line[900] = "A380X ", clean[1200];
        for (size_t n = 6; n < (size_t)at; ++n) line[n] = n % 7 == 6 ? ' ' : 'w';
        line[at - 1] = "=: \"'"[at % 5]; line[at] = 0;
        strcat(line, secret[k].text); strcat(line, " and more\n");
        memset(&l, 0, sizeof l); chk_log_feed(&l, line, strlen(line));
        chk_clean(&hidden, l.first[0].text, clean, sizeof clean);
        ++checks;
        if (holds(clean, secret[k].half)) { ++errors; fprintf(stderr, "%s, cut at %d: ...%s\n", secret[k].text, at, clean + strlen(clean) - 40); break; }
    }
}
static int cleans(const char *in, const char *out)
{
    char clean[1200];
    chk_clean(&hidden, in, clean, sizeof clean);
    if (!strcmp(clean, out)) return 1;
    fprintf(stderr, "%s\n  became   %s\n  and not  %s\n", in, clean, out);
    return 0;
}
static int holds(const char *text, const char *piece)     /* capitals and small letters alike */
{
    for (; *text; ++text) if (chk_alike(text, piece)) return 1;
    return 0;
}
static void filter(void)
{
    static const char *const secret[] = {"fred", "flug", "Kode-7.x", "4711812", "KFZ88Q", "WOLKE7"};
    static const char *const between[] = {" ", ": ", "'", "\"", "(", ")", ", ", "=", ";", "\t", " / ", "[", "]", "<", ">", "|", "- "};
    unsigned seed = 2026;
    memset(&hidden, 0, sizeof hidden);
    snprintf(hidden.root, sizeof hidden.root, "/Users/fred.flug/Library/Application Support/X-Plane 12/");
    chk_hide_home(&hidden, hidden.root);
    chk_hide(&hidden, "Kode-7.x", "[code]"); chk_hide(&hidden, "4711812", "[code]"); chk_hide(&hidden, "KFZ88Q", "[flight number]");
    chk_hide_name(&hidden, "DESKTOP-WOLKE7", "[computer]");
    chk_hide_name(&hidden, "fred.flug", "[name]"); chk_hide_name(&hidden, "Pilot", "[name]"); chk_hide_name(&hidden, NULL, "[name]"); chk_hide(&hidden, "", "[code]"); chk_hide(&hidden, "ab", "[code]");
    CHECK(hidden.words == 8);                                                                                           /* fred.flug, fred, flug once; three codes; the computer twice */

    /* our own lines stay as they are */
    CHECK(cleans("A380X AFS: Autobrake DISARM: engaged 0, brake 0.00, decel -0.0 m/s2, GS 0 kt (pedals 0.00/0.00)", "A380X AFS: Autobrake DISARM: engaged 0, brake 0.00, decel -0.0 m/s2, GS 0 kt (pedals 0.00/0.00)"));
    CHECK(cleans("A380X: A380XAFS flies (AP/FD/A-THR, FCU, FMA); a380x/xp12/fbw/toggle, 12.4.4-r2 0.2.0-beta.20261231", "A380X: A380XAFS flies (AP/FD/A-THR, FCU, FMA); a380x/xp12/fbw/toggle, 12.4.4-r2 0.2.0-beta.20261231"));
    CHECK(cleans("cl_detent_ratio=0.5555555555555556", "cl_detent_ratio=0.5555555555555556"));
    CHECK(cleans("systems-794a4d75902d21fd.cwasm, 0x007f, flight Fredericton, pilot", "systems-794a4d75902d21fd.cwasm, 0x007f, flight Fredericton, pilot"));

    /* X-Plane's folder, in both ways to write it; every other place on a disk */
    CHECK(cleans("A380X WASM: loaded /Users/fred.flug/Library/Application Support/X-Plane 12/Aircraft/A380X/cache/a.cwasm", "A380X WASM: loaded [X-Plane]/Aircraft/A380X/cache/a.cwasm"));
    CHECK(cleans("cannot open /Users/fred.flug/My Documents/a b/c.txt: no such file", "cannot open [path]: no such file"));
    CHECK(cleans("'/Users/fred.flug/Fred's things/c.txt' is missing", "'[path]' is missing"));
    CHECK(cleans("in \"/Volumes/Flug 1/x\" and ~/Desktop/a", "in \"[path]\" and [path]"));
    CHECK(cleans("file:///Users/fred.flug/a%20b/index.html", "[path]") && cleans("(/home/fred/a)", "([path]"));
    CHECK(cleans("/Users/fred.flug", "[path]") && cleans("at C:/X/fred", "at [path]") && cleans("\\\\server\\fred\\a", "[path]"));
    snprintf(hidden.root, sizeof hidden.root, "C:\\Users\\Fred Flug\\X-Plane 12\\");
    CHECK(cleans("open c:/users/fred flug/x-plane 12/Output/a.txt", "open [X-Plane]/Output/a.txt") && cleans("C:\\Users\\Fred Flug\\X-Plane 12\\Log.txt", "[X-Plane]/Log.txt"));
    CHECK(cleans("D:\\Spiele\\Fred\\a.xpl: error 5", "[path]: error 5") && cleans("{\"dir\":\"C:\\\\Users\\\\Fred Flug\\\\a\"}", "{\"dir\":\"[path]\"}"));

    CHECK(cleans("user Fred, FRED.FLUG and flug", "user [name], [name] and [name]") && cleans("on desktop-wolke7", "on [computer]"));
    CHECK(cleans("logon=Kode-7.x&from=KFZ88Q", "logon=[code]&from=[flight number]") && cleans("id 4711812, 47118123, x4711812", "id [code], 47118123, x4711812"));
    CHECK(cleans("write to some.one+x@example.org.", "write to [mail]") && cleans("a @ b, @here", "a @ b, @here"));
    CHECK(cleans("serial 1234567890123 of 123456789", "serial [number] of 123456789") && cleans("id 12345678-90ab-cdef-1234-567890abcdef.", "id [number]."));
    CHECK(cleans("from 192.168.0.12:8080", "from [address]:8080") && cleans("version 10.0.26300.2", "version 10.0.26300.2"));
    CHECK(cleans("ask https://example.org/user?id=4711812 now", "ask [link] now"));
    CHECK(cleans("a\tb\001c", "a b c") && cleans("", ""));

    /* what the flyPad saves; a flight number that is one */
    {
        static const struct { const char *in, *out; } saved[] = {{"%22blue%22", "blue"}, {"true", "true"}, {"%22a%20b%25%zz%2", "\"a b%%zz%2"}, {"%22", "\""}, {"", ""}, {"INSTANT", "INSTANT"}, {"%22%22", ""}};
        char text[12];
        for (size_t k = 0; k < sizeof saved / sizeof *saved; ++k) { chk_decode(saved[k].in, text, sizeof text); CHECK(!strcmp(text, saved[k].out)); }
        chk_decode("%22a long word that does not fit%22", text, sizeof text); CHECK(strlen(text) == 11);
    }
    memset(&hidden, 0, sizeof hidden);
    chk_hide_callsign(&hidden, "UAE2"); chk_hide_callsign(&hidden, "A380"); chk_hide_callsign(&hidden, "TEST"); chk_hide_callsign(&hidden, "12"); chk_hide_callsign(&hidden, "");
    CHECK(hidden.words == 1 && cleans("the A380 as UAE2, UAE21", "the A380 as [flight number], UAE21"));

    /* signs beyond ASCII are no letters: macOS puts \xe2\x80\x9cnames\xe2\x80\x9d like this into its messages. A name with something behind it is still one. */
    memset(&hidden, 0, sizeof hidden);
    snprintf(hidden.root, sizeof hidden.root, "/Users/fred.flug/X-Plane 12/");
    chk_hide_home(&hidden, hidden.root); chk_hide(&hidden, "Kode-7.x", "[code]");
    CHECK(cleans("The folder \xe2\x80\x9c" "fred\xe2\x80\x9d doesn\xe2\x80\x99t exist", "The folder \xe2\x80\x9c[name]\xe2\x80\x9d doesn\xe2\x80\x99t exist"));
    CHECK(cleans("The file \xe2\x80\x9c/Users/otto/a.html\xe2\x80\x9d is missing", "The file \xe2\x80\x9c[path]"));
    CHECK(cleans("\xe2\x80\x9e" "Fred\xe2\x80\x9c, \xc2\xab\xc2\xa0" "flug\xc2\xa0\xc2\xbb, Kode-7.x\xe2\x80\xa6", "\xe2\x80\x9e[name]\xe2\x80\x9c, \xc2\xab\xc2\xa0[name]\xc2\xa0\xc2\xbb, [code]\xe2\x80\xa6"));
    CHECK(cleans("/Users/fred.flug/X-Plane 12/Aircraft/Fred\xe2\x80\x99s A380X/a.obj", "[X-Plane]/Aircraft/[name]\xe2\x80\x99s A380X/a.obj"));
    CHECK(cleans("Aircraft/Freds A380X, A380X_fred, fred_A380X, liveries/Flug_Air", "Aircraft/[name] A380X, A380X_[name], [name]_A380X, liveries/[name]_Air"));
    CHECK(cleans("Fredericton, freda, alfred, Kode-7.xs, fl\xc3\xbcg", "Fredericton, freda, alfred, Kode-7.xs, fl\xc3\xbcg"));            /* other words */
    CHECK(cleans("on //server/fred/a", "on [path]") && cleans("a // b, KDFW//18R", "a // b, KDFW//18R"));
    CHECK(cleans("half a sign \xe2\x80", "half a sign \xe2\x80") && cleans("\xc2", "\xc2"));

    /* an account with a blank and a letter that is not in ASCII */
    memset(&hidden, 0, sizeof hidden);
    chk_hide_home(&hidden, "D:/Users/J\xc3\xbcrgen Flug/X-Plane 12/");
    CHECK(hidden.words == 3 && cleans("by J\xc3\xbcrgen Flug, j\xc3\xbcrgen", "by [name], [name]"));
    memset(&hidden, 0, sizeof hidden);
    chk_hide_home(&hidden, "/Applications/X-Plane 12/"); CHECK(hidden.words == 0);
    chk_hide_home(&hidden, "/home/user/X-Plane 12/"); CHECK(hidden.words == 0);

    /* long names in three ways to write them, and every code: nothing is left out for want of room */
    for (int i = 0; i < 6; ++i) { char code[20]; snprintf(code, sizeof code, "Kode-%d-%d", i, i * 7); chk_hide(&hidden, code, "[code]"); }
    chk_hide_home(&hidden, "C:/Users/Anna-Maria.Luisa von Hohenburg-Falkenstein/X-Plane 12/");
    chk_hide_name(&hidden, "ANNA-MARIA.LUISA VON HOHENBURG-FALKENSTEIN", "[name]"); chk_hide_name(&hidden, "anna-maria.luisa von hohenburg-falkenstein", "[name]");
    chk_hide_name(&hidden, "FLUGSIMULATOR-WOLKE7", "[computer]");
    CHECK(hidden.words == 6 + 7 + 3 && cleans("Kode-5-35: Luisa von Falkenstein on WOLKE7", "[code]: [name] [name] [name] on [computer]"));

    /* whatever stands around them, none of the secrets gets through; the buffer is never left */
    memset(&hidden, 0, sizeof hidden);
    snprintf(hidden.root, sizeof hidden.root, "/Users/fred.flug/X-Plane 12/");
    chk_hide_home(&hidden, hidden.root);
    for (int i = 2; i < 6; ++i) chk_hide(&hidden, secret[i], "[code]");
    for (int round = 0; round < 20000; ++round) {
        char in[700] = "", small[80], clean[900];
        for (int part = 0; part < 6; ++part) {
            size_t n = strlen(in);
            seed = seed * 1103515245u + 12345u;
            snprintf(in + n, sizeof in - n, "%s%s", seed >> 16 & 1 ? secret[(seed >> 17) % 6] : seed >> 20 & 1 ? "/Users/fred.flug/a b" : "/Users/fred.flug/X-Plane 12/fred/x", between[(seed >> 22) % 17]);
        }
        chk_clean(&hidden, in, clean, sizeof clean);
        for (int i = 0; i < 6; ++i) if (holds(clean, secret[i])) { fprintf(stderr, "%s\n  became %s\n", in, clean); CHECK(!"a secret in the report"); round = 20000; break; }
        memset(small, 'z', sizeof small);
        chk_clean(&hidden, in, small, 40);
        if (strlen(small) >= 40 || small[40] != 'z') { CHECK(!"beyond the buffer"); break; }
    }
    ++checks;
}

int main(void)
{
    rows();
    logs();
    cut();
    filter();
    if (errors) return 1;
    printf("%d checks passed\n", checks);
    return 0;
}
