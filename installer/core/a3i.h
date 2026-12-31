/* SPDX-License-Identifier: GPL-3.0-or-later
 * A380X installer engine (Mac and Windows). Downloads output/A380X-XP12 of the GitHub repository
 * Sava227/A380X (branch main, pinned to its current commit) into <X-Plane 12>/Aircraft/A380X-XP12:
 *   - large files (objects/, textures/, liveries/, plugins/) from the packs of the GitHub releases that installer/packs.txt of
 *     the same commit names (tools/make_release_packs.py). GitHub does not limit their traffic;
 *   - large files that are in no pack, or whose pack cannot be had, from Git LFS: 10 GB a month for all players together. The
 *     pointer comes from raw.githubusercontent.com, the content from media.githubusercontent.com;
 *     both kinds are checked against the pointer's sha256 and size;
 *   - other files from raw.githubusercontent.com, checked against the git blob sha1 of the tree.
 * Files already installed with the right hash are skipped, so running it again updates the aircraft.
 * Files a previous run installed that are no longer on GitHub are removed; nothing else is touched.
 * Settings the user has edited (user_files in a3i_core.c) stay, except with Reinstall.
 * An aircraft that is newer than GitHub's (unpacked by hand) is only replaced when the user agrees: the version inside its
 * plugins (native/a380x_version.h) is compared with the file VERSION of the same commit.
 * With 2K textures every file that output/A380X-XP12-2K has too comes from there (docs/TEXTURES.md).
 * Everything is UTF-8. The platform layer (a3i_platform.h) provides HTTP, files and locking.
 */
#ifndef A3I_H
#define A3I_H
#include <stddef.h>

#define A3I_VERSION "2.3"                           /* also read by build.sh */
#define A3I_STAGE " beta"                           /* shown behind the version; "" when it is none. Also read by build.sh */
#define A3I_OWNER "Sava227"
#define A3I_REPO "A380X"
#define A3I_BRANCH "main"
#define A3I_REPO_DIR "output/A380X-XP12"
#define A3I_REPO_DIR_2K "output/A380X-XP12-2K"      /* same paths, smaller textures */
#define A3I_PACKS "installer/packs.txt"             /* in the repository: which release pack holds which file */
#define A3I_AIRCRAFT_DIR "A380X-XP12"
#define A3I_MARKER "A380X-installer.txt"
#define A3I_USER_AGENT "A380X-Installer/" A3I_VERSION
#define A3I_SIZE_FULL "about 3 GB"                  /* what a first install downloads */
#define A3I_SIZE_2K "about 2.5 GB"
#define A3I_PATH_MAX 2048
/* Sounds that may not be on GitHub (docs/A330_SOUND_FILL.md) */
#define A3I_SOUNDS_DIR "A380X sounds"          /* in the X-Plane 12 folder: files.txt and the files it lists */
#define A3I_EXTRA_DIR "sounds/extra"           /* in the aircraft */
#define A3I_SOUND_LIST "A380X-XP12.snd"
#define A3I_SOUND_LIST_NO_CABIN "A380X-XP12_NoCabin.snd"    /* for the aircraft file without a cabin: the same list */
#define A3I_SOUND_SCRIPT "A380X_fbw_sounds.lua"
#define A3I_FBW_SOUNDS "plugins/A380XAvionics/sounds/fbw/events.txt"      /* in the aircraft that has FlyByWire's sound pack */

typedef enum {
    A3I_IDLE, A3I_LISTING, A3I_CHECKING, A3I_DOWNLOADING, A3I_DONE, A3I_FAILED, A3I_CANCELLED,
    A3I_OLDER            /* GitHub's version is older than the aircraft here: nothing was changed. Ask, then run again with allow_older */
} A3iPhase;

#define A3I_LOG_LINES 64
#define A3I_MAX_LIVERIES 64
#define A3I_MAX_EXCLUDED 64

/* Written by the worker under the platform lock; the UI copies it with a3i_progress_copy. */
typedef struct {
    int phase;
    int files_total, files_checked, files_needed, files_done, files_skipped;
    long long bytes_total, bytes_done;   /* of the files being downloaded */
    char commit[48];
    char current[256];                   /* file being checked / downloaded */
    char message[600];                   /* status or error text */
    char log[A3I_LOG_LINES][200];        /* activity log ring: line n is log[n % A3I_LOG_LINES] */
    int log_count;
    volatile int cancel;                 /* set by the UI */
} A3iProgress;

typedef enum {
    A3I_MODE_UPDATE,     /* install, or update: only files that changed on GitHub or are missing */
    A3I_MODE_REPAIR,     /* check every file's checksum, download the broken / missing ones */
    A3I_MODE_REINSTALL,  /* download every file again, edited settings too */
    A3I_MODE_UNINSTALL   /* remove every file this installer installed (the user's own files stay) */
} A3iMode;

typedef enum {
    A3I_TARGET_NEW,      /* no Aircraft/A380X-XP12 yet */
    A3I_TARGET_OURS,     /* installed by this installer: update */
    A3I_TARGET_FOREIGN,  /* a folder of that name not made by this installer: ask before writing into it */
    A3I_TARGET_LINK,     /* a symbolic link / junction: refused */
    A3I_TARGET_BAD_XP    /* not an X-Plane 12 folder */
} A3iTargetState;

typedef enum { A3I_TEXTURES_KEEP, A3I_TEXTURES_FULL, A3I_TEXTURES_2K } A3iTextures;   /* KEEP: as installed (new: full) */

typedef struct {
    int mode;                 /* A3iMode */
    int textures;             /* A3iTextures */
    int allow_older;          /* the user agreed: a newer aircraft may be replaced by GitHub's older one */
    int set_exclusions;       /* 1: excluded[] replaces the liveries excluded by the last run */
    int excluded_count;
    char excluded[A3I_MAX_EXCLUDED][256];   /* livery folder names not to install (removed if installed) */
    int max_files;            /* testing: 0 = all */
    long long max_bytes;      /* testing: skip files above this size (0 = no limit) */
    const char *only;         /* testing: only paths starting with this */
} A3iOptions;

/* A livery: a folder of liveries/ on GitHub and / or in the installed aircraft. */
typedef struct {
    char name[256];
    int on_github, files;      /* files on GitHub */
    int installed;             /* its folder exists in the aircraft */
    int excluded;              /* the user chose not to install it */
    long long size;            /* installed size on disk, or the GitHub size when known (else -1) */
    char preview[A3I_PATH_MAX];/* local preview image, or "" */
} A3iLivery;

/* What a3i_check found: installed and latest version, liveries. */
typedef struct {
    int state;                 /* A3iTargetState */
    int online;                /* GitHub answered */
    char latest[41], installed[41], installed_date[32];
    char latest_version[40], installed_version[40];     /* "0.2.0-beta.20261231"; "" when not known (before December 2026) */
    int newer;                 /* the aircraft here is newer than GitHub's */
    int textures;              /* installed: A3I_TEXTURES_FULL or A3I_TEXTURES_2K */
    int installed_complete;    /* the last run finished (not a test / cancelled run) */
    long long installed_bytes; /* size of the installed A380X files */
    long long latest_bytes;    /* size of the latest version (-1 when not known yet) */
    int livery_count;
    A3iLivery liveries[A3I_MAX_LIVERIES];
    char message[400];         /* why it is offline, etc. */
} A3iInfo;

/* Is dir an X-Plane folder (Aircraft and Resources inside)? */
int a3i_is_xplane_dir(const char *dir);
/* State of <xplane>/Aircraft/A380X-XP12; commit receives the installed commit when OURS. */
A3iTargetState a3i_target_state(const char *xplane_dir, char *commit, size_t commit_size);
void a3i_target_path(const char *xplane_dir, char *out, size_t size);
/* Runs install / update / repair / reinstall / uninstall (options->mode; NULL = update with the liveries chosen
 * last time); returns A3I_DONE, A3I_FAILED, A3I_CANCELLED or A3I_OLDER. */
int a3i_install(const char *xplane_dir, A3iProgress *p, const A3iOptions *options);
/* Installed and latest version and the liveries (network: git refs, the GitHub file list once per version and
 * computer, cached). Works offline with what is installed. */
void a3i_check(const char *xplane_dir, A3iInfo *info);
/* Copies a livery folder into the aircraft's liveries folder; 0 = done (err otherwise). */
int a3i_import_livery(const char *xplane_dir, const char *folder, char *err, size_t err_size);
/* After an install: adds the FBW sound pack from <xplane>/A380X sounds, and the sounds of X-Plane's own A330-300
 * unless own_bank (the A380X has its own FMOD bank). Both are optional. p may be NULL. */
void a3i_add_local_sounds(const char *xplane_dir, int own_bank, A3iProgress *p);
/* After an install: adds the ready cockpit views to X-Plane's settings of the aircraft, under the numbers that are still
 * free (a3i_views.c). Returns how many were added, -1 when a file could not be written. */
int a3i_add_views(const char *aircraft);
void a3i_progress_copy(A3iProgress *to, const A3iProgress *from);
/* Human readable size ("1.6 GB"). */
void a3i_format_bytes(long long bytes, char *out, size_t size);

/* Candidate X-Plane 12 folders: parsers shared by the platform detectors. Each returns the number of
 * paths added to list (at most max entries of A3I_PATH_MAX). */
int a3i_parse_install_txt(const char *text, char list[][A3I_PATH_MAX], int count, int max);
int a3i_parse_steam_libraries(const char *vdf, char list[][A3I_PATH_MAX], int count, int max);
/* Adds dir (trailing separators removed) when it is an X-Plane folder not yet listed. */
int a3i_add_candidate(const char *dir, char list[][A3I_PATH_MAX], int count, int max);

/* Hashes (a3i_sha.c) */
typedef struct { unsigned int h[5]; unsigned long long n; unsigned char b[64]; size_t used; } A3iSha1;
typedef struct { unsigned int h[8]; unsigned long long n; unsigned char b[64]; size_t used; } A3iSha256;
void a3i_sha1_init(A3iSha1 *);
void a3i_sha1_update(A3iSha1 *, const void *, size_t);
void a3i_sha1_hex(A3iSha1 *, char out[41]);
void a3i_sha256_init(A3iSha256 *);
void a3i_sha256_update(A3iSha256 *, const void *, size_t);
void a3i_sha256_hex(A3iSha256 *, char out[65]);

#endif
