/* SPDX-License-Identifier: GPL-3.0-or-later
 * Test driver for the installer engine (macOS build).
 *   a3i_cli --selftest                         hashes and parsers
 *   a3i_cli --detect                           X-Plane 12 folders found on this computer
 *   a3i_cli --install <xplane> [--limit N] [--max-bytes B]   real download (limit for tests)
 */
#include "../core/a3i.h"
#include "../core/a3i_platform.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char list[16][2048];

static void check_hash(const char *text, size_t repeat, const char *sha1, const char *sha256)
{
    A3iSha1 a; A3iSha256 b; char h1[41], h2[65]; size_t i, n = strlen(text);
    a3i_sha1_init(&a); a3i_sha256_init(&b);
    for (i = 0; i < repeat; ++i) { a3i_sha1_update(&a, text, n); a3i_sha256_update(&b, text, n); }
    a3i_sha1_hex(&a, h1); a3i_sha256_hex(&b, h2);
    if (strcmp(h1, sha1) || strcmp(h2, sha256)) { fprintf(stderr, "hash mismatch for '%s' x%zu: %s %s\n", text, repeat, h1, h2); exit(1); }
}
static void make_xplane(const char *dir)
{
    char p[2048];
    mkdir(dir, 0755);
    snprintf(p, sizeof(p), "%s/Aircraft", dir); mkdir(p, 0755);
    snprintf(p, sizeof(p), "%s/Resources", dir); mkdir(p, 0755);
}
static int selftest(void)
{
    char tmp[256], a[512], b[512], text[2048], commit[48];
    int n;
    check_hash("abc", 1, "a9993e364706816aba3e25717850c26c9cd0d89d", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    check_hash("", 1, "da39a3ee5e6b4b0d3255bfef95601890afd80709", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    check_hash("a", 1000000, "34aa973cd4c4daa4f61eeb2bdbad27316534016f", "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    check_hash("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 1, "84983e441c3bd26ebaae4aa1f95129e5e54670f1",
               "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    snprintf(tmp, sizeof(tmp), "/tmp/a3i-selftest-%d", (int)getpid());
    snprintf(a, sizeof(a), "%s/X-Plane 12", tmp);
    snprintf(b, sizeof(b), "%s/Lib/steamapps/common/X-Plane 12", tmp);
    mkdir(tmp, 0755); make_xplane(a);
    assert(a3i_mkdirs(b) == 0); make_xplane(b);
    snprintf(text, sizeof(text), "%s/\n/nonexistent/X-Plane 12/\n%s\n", a, a);
    n = a3i_parse_install_txt(text, list, 0, 16);
    assert(n == 1 && !strcmp(list[0], a));
    snprintf(text, sizeof(text), "\"libraryfolders\"\n{\n\t\"0\"\n\t{\n\t\t\"path\"\t\t\"%s/Lib\"\n\t}\n\t\"1\" { \"path\" \"/nope\" }\n}\n", tmp);
    n = a3i_parse_steam_libraries(text, list, n, 16);
    assert(n == 2 && !strcmp(list[1], b));
    n = a3i_parse_steam_libraries("\"path\"\t\t\"C:\\\\Steam\"", list, n, 16);   /* escaped backslashes, absent */
    assert(n == 2);
    assert(a3i_target_state(a, commit, sizeof(commit)) == A3I_TARGET_NEW);
    assert(a3i_target_state(tmp, commit, sizeof(commit)) == A3I_TARGET_BAD_XP);
    snprintf(text, sizeof(text), "%s/Aircraft/A380X-XP12", a); mkdir(text, 0755);
    assert(a3i_target_state(a, commit, sizeof(commit)) == A3I_TARGET_FOREIGN);
    {
        FILE *f;
        snprintf(text, sizeof(text), "%s/Aircraft/A380X-XP12/%s", a, A3I_MARKER);
        f = fopen(text, "w"); fprintf(f, "A380X\ncommit 0123456789abcdef0123456789abcdef01234567\n"); fclose(f);
        assert(a3i_target_state(a, commit, sizeof(commit)) == A3I_TARGET_OURS && !strcmp(commit, "0123456789abcdef0123456789abcdef01234567"));
    }
    snprintf(text, sizeof(text), "%s/Aircraft/link", a); symlink("/tmp", text);
    snprintf(text, sizeof(text), "rm -rf '%s'", tmp); system(text);
    {
        char size[32];
        a3i_format_bytes(2534567890LL, size, sizeof(size)); assert(!strcmp(size, "2.53 GB"));
    }
    puts("installer selftest: SHA-1, SHA-256, install txt, Steam libraries, target states passed");
    return 0;
}

static A3iProgress progress;
static A3iOptions options;
static const char *install_dir;
static void *worker(void *arg)
{
    (void)arg;
    a3i_install(install_dir, &progress, &options);
    return NULL;
}
static void print_info(const char *dir)
{
    static A3iInfo info;
    int i;
    a3i_check(dir, &info);
    printf("state %d online %d latest %.7s installed %.7s (%s) complete %d installed_bytes %lld latest_bytes %lld\n",
           info.state, info.online, info.latest, info.installed, info.installed_date, info.installed_complete,
           info.installed_bytes, info.latest_bytes);
    if (info.message[0]) printf("message: %s\n", info.message);
    for (i = 0; i < info.livery_count; ++i) {
        A3iLivery *v = &info.liveries[i];
        printf("livery '%s' github %d files %d installed %d excluded %d size %lld preview %s\n", v->name, v->on_github,
               v->files, v->installed, v->excluded, v->size, v->preview[0] ? "yes" : "no");
    }
}
int main(int argc, char **argv)
{
    if (argc >= 2 && !strcmp(argv[1], "--selftest")) return selftest();
    if (argc >= 2 && !strcmp(argv[1], "--detect")) {
        int i, n = a3i_detect_xplane(list, 16);
        for (i = 0; i < n; ++i) printf("%s\n", list[i]);
        printf("X-Plane running: %d\n", a3i_xplane_running());
        return 0;
    }
    if (argc >= 3 && !strcmp(argv[1], "--check")) { print_info(argv[2]); return 0; }
    if (argc >= 4 && !strcmp(argv[1], "--import")) {
        char err[512];
        int r = a3i_import_livery(argv[2], argv[3], err, sizeof(err));
        printf("import %s\n", r == 0 ? "OK" : err);
        return r == 0 ? 0 : 1;
    }
    if (argc >= 3 && !strcmp(argv[1], "--install")) {
        pthread_t thread;
        A3iProgress seen;
        int i, shown = 0;
        install_dir = argv[2];
        for (i = 3; i < argc; ++i) {
            if (!strcmp(argv[i], "--limit") && i + 1 < argc) options.max_files = atoi(argv[++i]);
            else if (!strcmp(argv[i], "--max-bytes") && i + 1 < argc) options.max_bytes = atoll(argv[++i]);
            else if (!strcmp(argv[i], "--only") && i + 1 < argc) options.only = argv[++i];
            else if (!strcmp(argv[i], "--exclude") && i + 1 < argc) {
                options.set_exclusions = 1;
                snprintf(options.excluded[options.excluded_count++], 256, "%s", argv[++i]);
            } else if (!strcmp(argv[i], "--include-all")) options.set_exclusions = 1;
            else if (!strcmp(argv[i], "--mode") && i + 1 < argc) {
                const char *m = argv[++i];
                options.mode = !strcmp(m, "repair") ? A3I_MODE_REPAIR : !strcmp(m, "reinstall") ? A3I_MODE_REINSTALL :
                               !strcmp(m, "uninstall") ? A3I_MODE_UNINSTALL : A3I_MODE_UPDATE;
            }
        }
        pthread_create(&thread, NULL, worker, NULL);
        do {
            usleep(300000);
            a3i_progress_copy(&seen, &progress);
            for (; shown < seen.log_count; ++shown)
                if (seen.log_count - shown <= A3I_LOG_LINES) printf("  log: %s\n", seen.log[shown % A3I_LOG_LINES]);
        } while (seen.phase < A3I_DONE);
        pthread_join(thread, NULL);
        a3i_progress_copy(&seen, &progress);
        for (; shown < seen.log_count; ++shown)
            if (seen.log_count - shown <= A3I_LOG_LINES) printf("  log: %s\n", seen.log[shown % A3I_LOG_LINES]);
        printf("RESULT %d checked %d needed %d done %d: %s\n", seen.phase, seen.files_checked, seen.files_needed,
               seen.files_done, seen.message);
        return seen.phase == A3I_DONE ? 0 : 1;
    }
    fprintf(stderr, "usage: a3i_cli --selftest | --detect | --check <xplane> | --import <xplane> <livery folder> |\n"
                    "       --install <xplane> [--mode update|repair|reinstall|uninstall] [--exclude NAME]... [--include-all]\n"
                    "                 [--only prefix] [--limit N] [--max-bytes B]\n");
    return 2;
}
