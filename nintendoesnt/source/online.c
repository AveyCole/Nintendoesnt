#include "online.h"
#include "net_http.h"

#include <ogc/lwp.h>
#include <ogc/mutex.h>
#include <sys/stat.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef enum {
    OREQ_NONE = 0,
    OREQ_REFRESH,
    OREQ_CREATE,
    OREQ_JOIN
} OnlineReqType;

static mutex_t s_mtx = LWP_MUTEX_NULL;
static lwp_t   s_thr = LWP_THREAD_NULL;
static u8      s_stack[48 * 1024] __attribute__((aligned(32)));
static volatile bool s_stop = false;

static OnlineStatus  s_st;
static OnlineReqType s_req_type = OREQ_NONE;
static char          s_req_host[64];
static u16           s_req_lport = 44778;
static u16           s_req_rport = 44777;
static char          s_req_nick[16];
static char          s_req_code[8];
static char          s_req_gid[8];
static char          s_req_gname[48];
/* Request sequencing so the launcher can wait for the lobby's slot reply */
static volatile u32   s_req_seq  = 0;
static volatile u32   s_done_seq = 0;

static void url_encode_simple(const char *in, char *out, int out_sz) {
    int o = 0;
    for (int i = 0; in[i] && o < out_sz - 4; i++) {
        unsigned char c = (unsigned char)in[i];
        if (isalnum(c) || c == '-' || c == '_' || c == '.') {
            out[o++] = (char)c;
        } else if (c == ' ') {
            out[o++] = '%'; out[o++] = '2'; out[o++] = '0';
        }
    }
    out[o] = '\0';
}

static void parse_rooms_response(const char *body, OnlineStatus *dst) {
    dst->room_count = 0;
    const char *p = body;
    while (*p && dst->room_count < MAX_ONLINE_ROOMS) {
        const char *nl = strchr(p, '\n');
        int len = nl ? (int)(nl - p) : (int)strlen(p);
        char line[160];
        if (len >= (int)sizeof(line)) len = (int)sizeof(line) - 1;
        memcpy(line, p, (size_t)len);
        line[len] = '\0';
        while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == ' ')) line[--len] = '\0';

        if (strncmp(line, "ROOM|", 5) == 0) {
            /* Format: ROOM|CODE|GAMEID|GAMENAME|HOST|PLAYERS|MAX */
            OnlineRoom r;
            memset(&r, 0, sizeof(r));
            char *tok = line + 5;
            char *f[6] = {0};
            for (int k = 0; k < 6 && tok; k++) {
                f[k] = tok;
                char *bar = strchr(tok, '|');
                if (bar) { *bar = '\0'; tok = bar + 1; }
                else tok = NULL;
            }
            if (f[0] && f[1] && f[2] && f[3]) {
                snprintf(r.code, sizeof(r.code), "%.4s", f[0]);
                snprintf(r.game_id, sizeof(r.game_id), "%.6s", f[1]);
                snprintf(r.game_name, sizeof(r.game_name), "%.39s", f[2]);
                snprintf(r.host_nick, sizeof(r.host_nick), "%.19s", f[3]);
                r.players     = f[4] ? atoi(f[4]) : 1;
                r.max_players = f[5] ? atoi(f[5]) : 4;
                dst->rooms[dst->room_count++] = r;
            }
        }
        if (!nl) break;
        p = nl + 1;
    }
}

static void *online_worker(void *arg) {
    (void)arg;
    while (!s_stop) {
        OnlineReqType rtype = OREQ_NONE;
        char host[64], nick[16], code[8], gid[8], gname[48];
        u16 lport = 44778, rport = 44777;
        u32 seq = 0;

        LWP_MutexLock(s_mtx);
        if (s_req_type != OREQ_NONE) {
            rtype = s_req_type;
            s_req_type = OREQ_NONE;
            seq = s_req_seq;
            snprintf(host, sizeof(host), "%s", s_req_host);
            lport = s_req_lport;
            rport = s_req_rport;
            snprintf(nick, sizeof(nick), "%s", s_req_nick);
            snprintf(code, sizeof(code), "%s", s_req_code);
            snprintf(gid, sizeof(gid), "%s", s_req_gid);
            snprintf(gname, sizeof(gname), "%s", s_req_gname);
            s_st.busy = true;
        }
        LWP_MutexUnlock(s_mtx);

        if (rtype == OREQ_NONE) {
            usleep(40000);
            continue;
        }

        char ip_buf[24] = "", err_buf[64] = "";
        if (!net_ensure_initialized(ip_buf, sizeof(ip_buf), err_buf, sizeof(err_buf))) {
            LWP_MutexLock(s_mtx);
            s_st.wifi_ready = false;
            s_st.busy = false;
            snprintf(s_st.status_msg, sizeof(s_st.status_msg), "Wi-Fi offline: %.64s", err_buf);
            s_done_seq = seq;
            LWP_MutexUnlock(s_mtx);
            continue;
        }

        LWP_MutexLock(s_mtx);
        s_st.wifi_ready = true;
        snprintf(s_st.local_ip, sizeof(s_st.local_ip), "%s", ip_buf);
        LWP_MutexUnlock(s_mtx);

        /* Build URL (supports http://host:port or bare host/IP) */
        char base[128];
        if (strncmp(host, "http://", 7) == 0 || strncmp(host, "https://", 8) == 0) {
            snprintf(base, sizeof(base), "%s", host);
            size_t bl = strlen(base);
            while (bl > 0 && base[bl - 1] == '/') base[--bl] = '\0';
        } else {
            snprintf(base, sizeof(base), "http://%s:%u", host, (unsigned)lport);
        }

        char url[320];
        if (rtype == OREQ_REFRESH) {
            snprintf(url, sizeof(url), "%s/api/rooms", base);
        } else if (rtype == OREQ_CREATE) {
            char enc_name[96], enc_nick[48];
            url_encode_simple(gname, enc_name, sizeof(enc_name));
            url_encode_simple(nick, enc_nick, sizeof(enc_nick));
            snprintf(url, sizeof(url), "%s/api/create?code=%.4s&game=%.6s&name=%s&host=%s",
                     base, code, gid, enc_name, enc_nick);
        } else {
            char enc_nick[48];
            url_encode_simple(nick, enc_nick, sizeof(enc_nick));
            snprintf(url, sizeof(url), "%s/api/join?code=%.4s&nick=%s", base, code, enc_nick);
        }

        u8 *body = NULL;
        int blen = 0;
        int http_code = net_http_get(url, &body, &blen, NULL, 16384, 5000);

        LWP_MutexLock(s_mtx);
        if (http_code == 200 && body && blen > 0) {
            char *txt = (char *)malloc((size_t)blen + 1);
            if (txt) {
                memcpy(txt, body, (size_t)blen);
                txt[blen] = '\0';
                if (rtype == OREQ_REFRESH) {
                    parse_rooms_response(txt, &s_st);
                    snprintf(s_st.status_msg, sizeof(s_st.status_msg),
                             "Connected (%s) - %d active room%s",
                             host, s_st.room_count, (s_st.room_count == 1) ? "" : "s");
                } else {
                    /* Expected: OK|CODE|SLOT|RELAY_PORT */
                    if (strncmp(txt, "OK|", 3) == 0) {
                        char rcode[8] = "KART";
                        int rslot = (rtype == OREQ_CREATE) ? 1 : 2;
                        unsigned rp = rport;
                        sscanf(txt + 3, "%4[^|]|%d|%u", rcode, &rslot, &rp);
                        s_st.has_joined = true;
                        snprintf(s_st.active_room, sizeof(s_st.active_room), "%.4s", rcode);
                        s_st.assigned_slot = (rslot >= 1 && rslot <= 8) ? rslot : 1;
                        s_st.resolved_relay_port = (rp > 0 && rp <= 65535) ? (u16)rp : rport;
                        snprintf(s_st.status_msg, sizeof(s_st.status_msg),
                                 "Room %.4s ready! Virtual LAN IP 10.13.37.%d",
                                 s_st.active_room, s_st.assigned_slot);
                    } else {
                        snprintf(s_st.status_msg, sizeof(s_st.status_msg),
                                 "Server reply: %.64s", txt);
                    }
                }
                free(txt);
            }
        } else {
            snprintf(s_st.status_msg, sizeof(s_st.status_msg),
                     "Lobby unreachable (%d) - Direct Relay & Local LAN ready!", http_code);
        }
        if (body) free(body);
        s_st.busy = false;
        s_done_seq = seq;
        LWP_MutexUnlock(s_mtx);
    }
    return NULL;
}

static void ensure_online_thread(void) {
    if (s_mtx == LWP_MUTEX_NULL) LWP_MutexInit(&s_mtx, false);
    if (s_thr == LWP_THREAD_NULL) {
        s_stop = false;
        LWP_CreateThread(&s_thr, online_worker, NULL, s_stack, sizeof(s_stack), 38);
    }
}

void online_init(void) {
    memset(&s_st, 0, sizeof(s_st));
    snprintf(s_st.status_msg, sizeof(s_st.status_msg), "Press [A] Refresh to connect to Lobby Server");
    if (s_mtx == LWP_MUTEX_NULL) LWP_MutexInit(&s_mtx, false);
}

void online_shutdown(void) {
    s_stop = true;
    if (s_thr != LWP_THREAD_NULL) {
        /* Only wait for thread join if not blocked inside a network socket timeout */
        bool busy_now = false;
        if (s_mtx != LWP_MUTEX_NULL) {
            LWP_MutexLock(s_mtx);
            busy_now = s_st.busy;
            LWP_MutexUnlock(s_mtx);
        }
        if (!busy_now) {
            LWP_JoinThread(s_thr, NULL);
        }
        s_thr = LWP_THREAD_NULL;
    }
    if (s_mtx != LWP_MUTEX_NULL) {
        LWP_MutexDestroy(s_mtx);
        s_mtx = LWP_MUTEX_NULL;
    }
}

void online_get_status(OnlineStatus *out) {
    if (!out) return;
    LWP_MutexLock(s_mtx);
    *out = s_st;
    LWP_MutexUnlock(s_mtx);
}

void online_req_refresh(const AppPrefs *prefs) {
    ensure_online_thread();
    LWP_MutexLock(s_mtx);
    snprintf(s_req_host, sizeof(s_req_host), "%s", prefs->relay_host);
    s_req_lport = prefs->lobby_port;
    s_req_rport = prefs->relay_port;
    snprintf(s_req_nick, sizeof(s_req_nick), "%s", prefs->nickname);
    s_req_type = OREQ_REFRESH;
    s_req_seq++;
    snprintf(s_st.status_msg, sizeof(s_st.status_msg), "Contacting Lobby %s...", prefs->relay_host);
    LWP_MutexUnlock(s_mtx);
}

void online_req_create(const AppPrefs *prefs, const GameEntry *game, const char *room_code) {
    ensure_online_thread();
    LWP_MutexLock(s_mtx);
    snprintf(s_req_host, sizeof(s_req_host), "%s", prefs->relay_host);
    s_req_lport = prefs->lobby_port;
    s_req_rport = prefs->relay_port;
    snprintf(s_req_nick, sizeof(s_req_nick), "%s", prefs->nickname);
    snprintf(s_req_code, sizeof(s_req_code), "%.4s", room_code);
    snprintf(s_req_gid, sizeof(s_req_gid), "%.6s", game ? game->id : "GM4E01");
    snprintf(s_req_gname, sizeof(s_req_gname), "%.47s", game ? game->name : "BBA Game");
    s_st.has_joined = false;
    s_req_type = OREQ_CREATE;
    s_req_seq++;
    snprintf(s_st.status_msg, sizeof(s_st.status_msg), "Creating room %.4s...", room_code);
    LWP_MutexUnlock(s_mtx);
}

void online_req_join(const AppPrefs *prefs, const char *room_code) {
    ensure_online_thread();
    LWP_MutexLock(s_mtx);
    snprintf(s_req_host, sizeof(s_req_host), "%s", prefs->relay_host);
    s_req_lport = prefs->lobby_port;
    s_req_rport = prefs->relay_port;
    snprintf(s_req_nick, sizeof(s_req_nick), "%s", prefs->nickname);
    snprintf(s_req_code, sizeof(s_req_code), "%.4s", room_code);
    s_st.has_joined = false;
    s_req_type = OREQ_JOIN;
    s_req_seq++;
    snprintf(s_st.status_msg, sizeof(s_st.status_msg), "Joining room %.4s...", room_code);
    LWP_MutexUnlock(s_mtx);
}

static bool parse_ipv4_be(const char *s, u32 *out_be) {
    unsigned a, b, c, d;
    if (sscanf(s, "%u.%u.%u.%u", &a, &b, &c, &d) == 4 &&
        a < 256 && b < 256 && c < 256 && d < 256) {
        *out_be = (a << 24) | (b << 16) | (c << 8) | d;
        return true;
    }
    return false;
}

static void write_relay_file(const char *path, const NDNT_RELAY_CFG *cfg) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fwrite(cfg, 1, sizeof(*cfg), f);
    fclose(f);
}

bool online_write_relay_cfg(const char *relay_host, u16 relay_port,
                            const char *room_code, int slot, const char *game_id,
                            bool usb_mounted, char *err_out, int err_sz) {
    /* Strip http(s):// and optional :port if user pasted a URL */
    char clean_host[64];
    const char *h = relay_host;
    if (strncmp(h, "http://", 7) == 0) h += 7;
    else if (strncmp(h, "https://", 8) == 0) h += 8;
    snprintf(clean_host, sizeof(clean_host), "%s", h);
    char *slash = strchr(clean_host, '/');
    if (slash) *slash = '\0';
    char *colon = strchr(clean_host, ':');
    if (colon) *colon = '\0';

    u32 ip_be = 0;
    if (!parse_ipv4_be(clean_host, &ip_be)) {
        char ip_tmp[24] = "", e_tmp[64] = "";
        if (!net_ensure_initialized(ip_tmp, sizeof(ip_tmp), e_tmp, sizeof(e_tmp)) ||
            !net_resolve_host(clean_host, &ip_be)) {
            if (err_out && err_sz > 0) {
                snprintf(err_out, (size_t)err_sz, "Cannot resolve relay host: %.32s", clean_host);
            }
            return false;
        }
    }

    NDNT_RELAY_CFG cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.magic      = NDNT_RELAY_MAGIC;
    cfg.enabled    = 1;
    cfg.relay_ip   = ip_be;
    cfg.relay_port = (relay_port > 0) ? relay_port : 44777;
    cfg.flags      = 1; /* auto-HELLO on bind */
    if (slot < 1) slot = 1;
    if (slot > 8) slot = 8;
    cfg.virtual_ip = 0x0A0D2500u | (u32)slot; /* 10.13.37.<slot> */

    for (int i = 0; i < 4; i++) {
        char ch = (room_code && room_code[i]) ? (char)toupper((unsigned char)room_code[i]) : 'A';
        cfg.room[i] = ch;
    }
    if (game_id && strlen(game_id) >= 4) {
        memcpy(&cfg.game_id, game_id, 4);
    }

    mkdir("sd:/apps", 0777);
    mkdir("sd:/apps/nintendoesnt", 0777);
    write_relay_file("sd:/apps/nintendoesnt/relay.bin", &cfg);
    if (usb_mounted) {
        mkdir("usb:/apps", 0777);
        mkdir("usb:/apps/nintendoesnt", 0777);
        write_relay_file("usb:/apps/nintendoesnt/relay.bin", &cfg);
    }
    return true;
}

void online_clear_relay_cfg(bool usb_mounted) {
    remove("sd:/apps/nintendoesnt/relay.bin");
    if (usb_mounted) {
        remove("usb:/apps/nintendoesnt/relay.bin");
    }
}

/* =========================================================================
 * Built-in Official FIX94 BBA Helper Cheats (from BBA_Readme.md)
 * Generates valid Gecko .gct file directly to /codes/<ID6>.gct!
 * ========================================================================= */
bool online_has_builtin_cheat(const char *id6) {
    if (!id6) return false;
    return (strncmp(id6, "GTE", 3) == 0 ||
            strncmp(id6, "GPO", 3) == 0 ||
            strncmp(id6, "GPS", 3) == 0);
}

static void write_be32(FILE *f, u32 v) {
    u8 b[4] = { (u8)(v >> 24), (u8)(v >> 16), (u8)(v >> 8), (u8)v };
    fwrite(b, 1, 4, f);
}

bool online_install_bba_cheat(const GameEntry *g, char *msg_out, int msg_sz) {
    if (!g || !online_has_builtin_cheat(g->id)) {
        snprintf(msg_out, (size_t)msg_sz, "No built-in BBA cheat for %.6s", g ? g->id : "game");
        return false;
    }

    u32 words[12];
    int nwords = 0;
    const char *desc = "";

    if (strncmp(g->id, "GTEE", 4) == 0) {
        /* 1080 Avalanche Wait for Connection (NTSC-U) [FIX94] */
        words[nwords++] = 0x04104604u; words[nwords++] = 0x4800009Cu;
        words[nwords++] = 0x04104678u; words[nwords++] = 0x48000028u;
        desc = "1080 Wait-For-Conn (USA)";
    } else if (strncmp(g->id, "GTEP", 4) == 0) {
        words[nwords++] = 0x041051B0u; words[nwords++] = 0x4800009Cu;
        words[nwords++] = 0x04105224u; words[nwords++] = 0x48000028u;
        desc = "1080 Wait-For-Conn (PAL)";
    } else if (strncmp(g->id, "GTEJ", 4) == 0) {
        words[nwords++] = 0x041092F4u; words[nwords++] = 0x4800009Cu;
        words[nwords++] = 0x04109368u; words[nwords++] = 0x48000028u;
        desc = "1080 Wait-For-Conn (JPN)";
    } else if (strncmp(g->id, "GPOE", 4) == 0) {
        /* PSO Ep 1&2 US QWERTY (v1.00 / v1.01 / Plus conditional Gecko codes!) */
        words[nwords++] = 0x203EDC7Cu; words[nwords++] = 0x88630001u;
        words[nwords++] = 0x043EDC7Cu; words[nwords++] = 0x38600001u;
        words[nwords++] = 0xE2000001u; words[nwords++] = 0x80008000u;
        words[nwords++] = 0x203EDCD4u; words[nwords++] = 0x88630001u;
        words[nwords++] = 0x043EDCD4u; words[nwords++] = 0x38600001u;
        words[nwords++] = 0xE2000001u; words[nwords++] = 0x80008000u;
        desc = "PSO Ep1&2 US-QWERTY";
    } else if (strncmp(g->id, "GPSE", 4) == 0) {
        words[nwords++] = 0x2039FAD4u; words[nwords++] = 0x88630001u;
        words[nwords++] = 0x0439FAD4u; words[nwords++] = 0x38600001u;
        words[nwords++] = 0xE2000001u; words[nwords++] = 0x80008000u;
        desc = "PSO Ep3 US-QWERTY";
    } else if (strncmp(g->id, "GPOP", 4) == 0) {
        words[nwords++] = 0x203EFEC4u; words[nwords++] = 0x88630001u;
        words[nwords++] = 0x043EFEC4u; words[nwords++] = 0x38600001u;
        words[nwords++] = 0xE2000001u; words[nwords++] = 0x80008000u;
        desc = "PSO Ep1&2 PAL US-QWERTY";
    } else if (strncmp(g->id, "GPSP", 4) == 0) {
        words[nwords++] = 0x203A0978u; words[nwords++] = 0x88630001u;
        words[nwords++] = 0x043A0978u; words[nwords++] = 0x38600001u;
        words[nwords++] = 0xE2000001u; words[nwords++] = 0x80008000u;
        desc = "PSO Ep3 PAL US-QWERTY";
    } else {
        snprintf(msg_out, (size_t)msg_sz, "Region %.6s not in built-in table", g->id);
        return false;
    }

    const char *root = g->is_usb ? "usb:" : "sd:";
    char dirp[32], path[96];
    snprintf(dirp, sizeof(dirp), "%s/codes", root);
    mkdir(dirp, 0777);
    snprintf(path, sizeof(path), "%s/%.6s.gct", dirp, g->id);

    FILE *f = fopen(path, "wb");
    if (!f) {
        snprintf(msg_out, (size_t)msg_sz, "Failed writing %s", path);
        return false;
    }

    /* Official Gecko .gct header, code lines, and terminator */
    write_be32(f, 0x00D0C0DEu);
    write_be32(f, 0x00D0C0DEu);
    for (int i = 0; i < nwords; i++) write_be32(f, words[i]);
    write_be32(f, 0xF0000000u);
    write_be32(f, 0x00000000u);
    fclose(f);

    snprintf(msg_out, (size_t)msg_sz, "Installed %s -> /codes/%.6s.gct!", desc, g->id);
    return true;
}

u32 online_last_request_seq(void) {
    return s_req_seq;
}

bool online_wait_join(u32 seq, int timeout_ms, int *slot_out) {
    if (s_mtx == LWP_MUTEX_NULL) return false;
    for (int t = 0; t < timeout_ms; t += 20) {
        if ((s32)(s_done_seq - seq) >= 0) break;
        usleep(20000);
    }
    bool ok = false;
    LWP_MutexLock(s_mtx);
    if ((s32)(s_done_seq - seq) >= 0 && s_st.has_joined) {
        if (slot_out) *slot_out = s_st.assigned_slot;
        ok = true;
    }
    LWP_MutexUnlock(s_mtx);
    return ok;
}
