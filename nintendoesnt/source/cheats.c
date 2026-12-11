#include "cheats.h"
#include "net_http.h"

#include <ogc/lwp.h>
#include <ogc/mutex.h>
#include <sys/stat.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHEAT_SEL_DIR "sd:/apps/nintendoesnt/cheats"

static mutex_t s_mtx = LWP_MUTEX_NULL;
static lwp_t   s_thr = LWP_THREAD_NULL;
static u8      s_stack[48 * 1024] __attribute__((aligned(32)));
static CheatDlStatus s_dl;
static char    s_dl_id[8] = "";
static bool    s_dl_usb = false;

static bool is_hex8(const char *s) {
    for (int i = 0; i < 8; i++) {
        if (!isxdigit((unsigned char)s[i])) return false;
    }
    return true;
}

static u32 parse_hex8(const char *s) {
    u32 v = 0;
    for (int i = 0; i < 8; i++) {
        char c = s[i];
        u32 d = 0;
        if (c >= '0' && c <= '9')      d = (u32)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (u32)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (u32)(c - 'A' + 10);
        v = (v << 4) | d;
    }
    return v;
}

/* Parse strict Gecko code line: "XXXXXXXX YYYYYYYY" (ignores trailing whitespace/comments) */
static bool parse_gecko_line(const char *line, u32 *w0, u32 *w1) {
    while (*line == ' ' || *line == '\t') line++;
    if (strlen(line) < 17) return false;
    if (!is_hex8(line)) return false;
    if (line[8] != ' ' && line[8] != '\t') return false;
    const char *p = line + 9;
    while (*p == ' ' || *p == '\t') p++;
    if (strlen(p) < 8 || !is_hex8(p)) return false;
    if (p[8] != '\0' && p[8] != ' ' && p[8] != '\t' && p[8] != '\r' && p[8] != '\n') return false;
    *w0 = parse_hex8(line);
    *w1 = parse_hex8(p);
    return true;
}

static void trim_line(char *s) {
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\r' || s[n - 1] == '\n' || s[n - 1] == ' ' || s[n - 1] == '\t')) {
        s[--n] = '\0';
    }
}

static void restore_selections(const char *id6, CheatList *list) {
    char path[96];
    snprintf(path, sizeof(path), "%s/%.6s.sel", CHEAT_SEL_DIR, id6);
    FILE *f = fopen(path, "r");
    if (!f) return;

    char line[80];
    while (fgets(line, sizeof(line), f)) {
        trim_line(line);
        if (!line[0]) continue;
        for (int i = 0; i < list->count; i++) {
            if (strcmp(list->items[i].name, line) == 0) {
                list->items[i].enabled = true;
                break;
            }
        }
    }
    fclose(f);
}

static void save_selections(const char *id6, const CheatList *list) {
    mkdir("sd:/apps", 0777);
    mkdir("sd:/apps/nintendoesnt", 0777);
    mkdir(CHEAT_SEL_DIR, 0777);

    char path[96];
    snprintf(path, sizeof(path), "%s/%.6s.sel", CHEAT_SEL_DIR, id6);
    FILE *f = fopen(path, "w");
    if (!f) return;
    for (int i = 0; i < list->count; i++) {
        if (list->items[i].enabled) {
            fprintf(f, "%s\n", list->items[i].name);
        }
    }
    fclose(f);
}

bool cheats_load(const GameEntry *g, CheatList *list) {
    if (!g || !list) return false;
    memset(list, 0, sizeof(*list));
    snprintf(list->game_id, sizeof(list->game_id), "%.6s", g->id);
    list->has_gct = g->has_cheat;

    const char *cands[2] = {
        g->is_usb ? "usb:/txtcodes" : "sd:/txtcodes",
        g->is_usb ? "sd:/txtcodes"  : "usb:/txtcodes"
    };
    FILE *f = NULL;
    for (int i = 0; i < 2; i++) {
        char p[96];
        snprintf(p, sizeof(p), "%s/%.6s.txt", cands[i], g->id);
        f = fopen(p, "r");
        if (f) break;
    }
    if (!f) return false;

    list->has_txt = true;

    char line[256];
    char pending_name[60] = "";
    int  line_no = 0;
    int  cur_idx = -1;

    while (fgets(line, sizeof(line), f)) {
        trim_line(line);
        line_no++;

        /* Skip standard Gecko header lines (line 1 = GameID, line 2 = Game Title) */
        if (line_no == 1 && strncasecmp(line, g->id, 4) == 0) continue;
        if (line_no == 2 && !parse_gecko_line(line, &(u32){0}, &(u32){0})) continue;

        if (line[0] == '\0') {
            cur_idx = -1;
            continue;
        }
        if (line[0] == '*') continue; /* Note/comment line */

        u32 w0 = 0, w1 = 0;
        if (parse_gecko_line(line, &w0, &w1)) {
            if (cur_idx < 0) {
                if (list->count >= MAX_CHEAT_ENTRIES) continue;
                cur_idx = list->count++;
                CheatItem *it = &list->items[cur_idx];
                snprintf(it->name, sizeof(it->name), "%s",
                         pending_name[0] ? pending_name : "Unnamed Cheat");
                it->word_off = list->total_words;
                it->word_cnt = 0;
                it->enabled  = false;
                pending_name[0] = '\0';
            }
            if (list->total_words + 2 <= MAX_CHEAT_WORDS) {
                list->words[list->total_words++] = w0;
                list->words[list->total_words++] = w1;
                list->items[cur_idx].word_cnt += 2;
            }
        } else {
            /* Non-code text line -> candidate title for the next cheat block */
            cur_idx = -1;
            snprintf(pending_name, sizeof(pending_name), "%.59s", line);
        }
    }
    fclose(f);

    restore_selections(g->id, list);
    return (list->count > 0);
}

static void write_be32(FILE *f, u32 v) {
    u8 b[4] = { (u8)(v >> 24), (u8)(v >> 16), (u8)(v >> 8), (u8)v };
    fwrite(b, 1, 4, f);
}

bool cheats_compile_gct(const GameEntry *g, const CheatList *list, char *msg_out, int msg_sz) {
    if (!g || !list) return false;

    int enabled_cnt = 0;
    int total_lines = 0;
    for (int i = 0; i < list->count; i++) {
        if (list->items[i].enabled && list->items[i].word_cnt > 0) {
            enabled_cnt++;
            total_lines += list->items[i].word_cnt / 2;
        }
    }

    save_selections(g->id, list);

    const char *root = g->is_usb ? "usb:" : "sd:";
    char dirp[32], gct_path[96];
    snprintf(dirp, sizeof(dirp), "%s/codes", root);
    snprintf(gct_path, sizeof(gct_path), "%s/%.6s.gct", dirp, g->id);

    if (enabled_cnt == 0) {
        remove(gct_path);
        if (msg_out) snprintf(msg_out, (size_t)msg_sz, "0 cheats selected - cleared %.6s.gct", g->id);
        return true;
    }

    mkdir(dirp, 0777);
    FILE *f = fopen(gct_path, "wb");
    if (!f) {
        if (msg_out) snprintf(msg_out, (size_t)msg_sz, "Failed writing %s", gct_path);
        return false;
    }

    /* Official Gecko .gct header (00D0C0DE 00D0C0DE) */
    write_be32(f, 0x00D0C0DEu);
    write_be32(f, 0x00D0C0DEu);
    for (int i = 0; i < list->count; i++) {
        const CheatItem *it = &list->items[i];
        if (!it->enabled || it->word_cnt <= 0) continue;
        for (int k = 0; k < it->word_cnt; k++) {
            write_be32(f, list->words[it->word_off + k]);
        }
    }
    /* Official Gecko .gct terminator (F0000000 00000000) */
    write_be32(f, 0xF0000000u);
    write_be32(f, 0x00000000u);
    fclose(f);

    if (msg_out) {
        snprintf(msg_out, (size_t)msg_sz, "Built %.6s.gct (%d cheats, %d lines)!",
                 g->id, enabled_cnt, total_lines);
    }
    return true;
}

static void *cheat_dl_worker(void *arg) {
    (void)arg;
    char id6[8];
    bool is_usb = false;

    LWP_MutexLock(s_mtx);
    snprintf(id6, sizeof(id6), "%.6s", s_dl_id);
    is_usb = s_dl_usb;
    snprintf(s_dl.status_msg, sizeof(s_dl.status_msg), "Connecting to Wii Wi-Fi...");
    LWP_MutexUnlock(s_mtx);

    char ip[24] = "", err[64] = "";
    if (!net_ensure_initialized(ip, sizeof(ip), err, sizeof(err))) {
        LWP_MutexLock(s_mtx);
        snprintf(s_dl.status_msg, sizeof(s_dl.status_msg), "Wi-Fi failed: %.60s", err);
        s_dl.running = false;
        s_dl.done_ok = false;
        LWP_MutexUnlock(s_mtx);
        return NULL;
    }

    LWP_MutexLock(s_mtx);
    snprintf(s_dl.status_msg, sizeof(s_dl.status_msg), "Downloading %.6s cheats (codes.rc24.xyz)...", id6);
    LWP_MutexUnlock(s_mtx);

    char url[128];
    snprintf(url, sizeof(url), "https://codes.rc24.xyz/txt.php?txt=%.6s", id6);

    u8 *body = NULL;
    int blen = 0;
    int code = net_http_get(url, &body, &blen, NULL, 256 * 1024, 8000);

    bool ok = false;
    if (code == 200 && body && blen > 24 && strncasecmp((const char *)body, "<html", 5) != 0) {
        const char *root = is_usb ? "usb:" : "sd:";
        char dirp[32], outp[96];
        snprintf(dirp, sizeof(dirp), "%s/txtcodes", root);
        mkdir(dirp, 0777);
        snprintf(outp, sizeof(outp), "%s/%.6s.txt", dirp, id6);

        FILE *f = fopen(outp, "wb");
        if (f) {
            fwrite(body, 1, (size_t)blen, f);
            fclose(f);
            ok = true;
        }
    }
    if (body) free(body);

    LWP_MutexLock(s_mtx);
    if (ok) {
        snprintf(s_dl.status_msg, sizeof(s_dl.status_msg), "Downloaded %.6s.txt (%d bytes)!", id6, blen);
        s_dl.done_ok = true;
    } else if (code == 404) {
        snprintf(s_dl.status_msg, sizeof(s_dl.status_msg), "No cheats found in database for %.6s", id6);
        s_dl.done_ok = false;
    } else {
        snprintf(s_dl.status_msg, sizeof(s_dl.status_msg), "Download failed (HTTP %d)", code);
        s_dl.done_ok = false;
    }
    s_dl.running = false;
    LWP_MutexUnlock(s_mtx);
    return NULL;
}

void cheats_start_download(const GameEntry *g) {
    if (!g || g->fmt == FMT_DISC) return;
    if (s_mtx == LWP_MUTEX_NULL) LWP_MutexInit(&s_mtx, false);

    LWP_MutexLock(s_mtx);
    if (s_dl.running) { LWP_MutexUnlock(s_mtx); return; }
    memset(&s_dl, 0, sizeof(s_dl));
    s_dl.running = true;
    snprintf(s_dl_id, sizeof(s_dl_id), "%.6s", g->id);
    s_dl_usb = g->is_usb;
    snprintf(s_dl.status_msg, sizeof(s_dl.status_msg), "Starting cheat download...");
    LWP_MutexUnlock(s_mtx);

    if (s_thr != LWP_THREAD_NULL) {
        LWP_JoinThread(s_thr, NULL);
        s_thr = LWP_THREAD_NULL;
    }
    LWP_CreateThread(&s_thr, cheat_dl_worker, NULL, s_stack, sizeof(s_stack), 36);
}

void cheats_get_dl_status(CheatDlStatus *out) {
    if (!out) return;
    if (s_mtx == LWP_MUTEX_NULL) { memset(out, 0, sizeof(*out)); return; }
    LWP_MutexLock(s_mtx);
    *out = s_dl;
    LWP_MutexUnlock(s_mtx);
}

void cheats_shutdown(void) {
    if (s_thr != LWP_THREAD_NULL) {
        bool running = false;
        if (s_mtx != LWP_MUTEX_NULL) {
            LWP_MutexLock(s_mtx);
            running = s_dl.running;
            LWP_MutexUnlock(s_mtx);
        }
        if (!running) {
            LWP_JoinThread(s_thr, NULL);
        }
        s_thr = LWP_THREAD_NULL;
    }
}
