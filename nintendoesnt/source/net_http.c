#include "net_http.h"
#include "bearssl.h"

#include <network.h>
#include <poll.h>
#include <fcntl.h>
#include <errno.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/mutex.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <unistd.h>

static bool s_net_ready = false;
static char s_local_ip[32] = "0.0.0.0";

// Simple thread-safe DNS cache (16 entries)
typedef struct {
    char host[96];
    u32  ip_be;
    bool valid;
} DnsEntry;

static DnsEntry s_dns_cache[16];
static int s_dns_next = 0;
static mutex_t s_dns_mtx = LWP_MUTEX_NULL;

bool net_ensure_initialized(char *ip_out, int ip_out_size, char *err_out, int err_out_size) {
    if (s_dns_mtx == LWP_MUTEX_NULL) {
        LWP_MutexInit(&s_dns_mtx, false);
    }
    if (s_net_ready) {
        if (ip_out) snprintf(ip_out, ip_out_size, "%s", s_local_ip);
        return true;
    }

    char ip[16] = {0}, gw[16] = {0}, mask[16] = {0};
    s32 ret = if_config(ip, mask, gw, true, 5);
    if (ret < 0) {
        ret = net_init();
        if (ret < 0) {
            if (err_out) snprintf(err_out, err_out_size, "Wi-Fi init failed (%d)", (int)ret);
            return false;
        }
        u32 host_ip = net_gethostip();
        struct in_addr addr;
        addr.s_addr = host_ip;
        snprintf(s_local_ip, sizeof(s_local_ip), "%u.%u.%u.%u",
                 (unsigned)ip4_addr1(&addr), (unsigned)ip4_addr2(&addr),
                 (unsigned)ip4_addr3(&addr), (unsigned)ip4_addr4(&addr));
    } else {
        snprintf(s_local_ip, sizeof(s_local_ip), "%s", ip);
    }

    s_net_ready = true;
    if (ip_out) snprintf(ip_out, ip_out_size, "%s", s_local_ip);
    return true;
}

bool net_resolve_host(const char *host, u32 *out_ip_be) {
    if (!host || !host[0] || !out_ip_be) return false;

    // Fast path: dotted IPv4 literal
    unsigned a = 0, b = 0, c = 0, d = 0;
    char extra = 0;
    if (sscanf(host, "%u.%u.%u.%u%c", &a, &b, &c, &d, &extra) == 4 &&
        a <= 255 && b <= 255 && c <= 255 && d <= 255) {
        *out_ip_be = htonl((a << 24) | (b << 16) | (c << 8) | d);
        return true;
    }

    if (s_dns_mtx != LWP_MUTEX_NULL) LWP_MutexLock(s_dns_mtx);
    for (int i = 0; i < 16; i++) {
        if (s_dns_cache[i].valid && strcasecmp(s_dns_cache[i].host, host) == 0) {
            *out_ip_be = s_dns_cache[i].ip_be;
            if (s_dns_mtx != LWP_MUTEX_NULL) LWP_MutexUnlock(s_dns_mtx);
            return true;
        }
    }
    if (s_dns_mtx != LWP_MUTEX_NULL) LWP_MutexUnlock(s_dns_mtx);

    struct hostent *he = net_gethostbyname(host);
    if (!he || !he->h_addr_list || !he->h_addr_list[0]) return false;

    u32 ip_be = 0;
    memcpy(&ip_be, he->h_addr_list[0], 4);
    *out_ip_be = ip_be;

    if (s_dns_mtx != LWP_MUTEX_NULL) LWP_MutexLock(s_dns_mtx);
    snprintf(s_dns_cache[s_dns_next].host, sizeof(s_dns_cache[0].host), "%s", host);
    s_dns_cache[s_dns_next].ip_be = ip_be;
    s_dns_cache[s_dns_next].valid = true;
    s_dns_next = (s_dns_next + 1) % 16;
    if (s_dns_mtx != LWP_MUTEX_NULL) LWP_MutexUnlock(s_dns_mtx);
    return true;
}

int net_tcp_connect_ip(u32 ip_be, u16 port, int timeout_ms) {
    s32 sock = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (sock < 0) return -1;

    s32 flags = net_fcntl(sock, F_GETFL, 0);
    bool nonblock = false;
    if (flags >= 0 && net_fcntl(sock, F_SETFL, flags | O_NONBLOCK) >= 0) {
        nonblock = true;
    }

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    sa.sin_addr.s_addr = ip_be;

    int max_ms = (timeout_ms > 0) ? timeout_ms : 4000;
    int waited = 0;
    bool connected = false;

    while (waited <= max_ms) {
        s32 ret = net_connect(sock, (struct sockaddr *)&sa, sizeof(sa));
        if (ret == 0 || ret == -EISCONN) {
            connected = true;
            break;
        }
        if (!nonblock) break;
        if (ret == -EINPROGRESS || ret == -EALREADY || ret == -EAGAIN || ret == -115 || ret == -119) {
            usleep(50000);
            waited += 50;
            continue;
        }
        break;
    }

    if (!connected) {
        net_close(sock);
        return -1;
    }

    if (nonblock) {
        net_fcntl(sock, F_SETFL, flags & ~O_NONBLOCK);
    }
    return (int)sock;
}

// ---------------------------------------------------------------------------
// BearSSL minimal X.509 leaf-key extractor (clock-independent for 2006 Wii)
// ---------------------------------------------------------------------------
typedef struct {
    const br_x509_class *vtable;
    br_x509_decoder_context dec;
    bool got_leaf;
    bool in_leaf;
} X509NoVerify;

static void xnv_start_chain(const br_x509_class **ctx, const char *server_name) {
    (void)server_name;
    X509NoVerify *xc = (X509NoVerify *)ctx;
    xc->got_leaf = false;
    xc->in_leaf = false;
}

static void xnv_start_cert(const br_x509_class **ctx, uint32_t length) {
    (void)length;
    X509NoVerify *xc = (X509NoVerify *)ctx;
    if (!xc->got_leaf) {
        br_x509_decoder_init(&xc->dec, NULL, NULL);
        xc->in_leaf = true;
    }
}

static void xnv_append(const br_x509_class **ctx, const unsigned char *buf, size_t len) {
    X509NoVerify *xc = (X509NoVerify *)ctx;
    if (xc->in_leaf) {
        br_x509_decoder_push(&xc->dec, buf, len);
    }
}

static void xnv_end_cert(const br_x509_class **ctx) {
    X509NoVerify *xc = (X509NoVerify *)ctx;
    if (xc->in_leaf) {
        xc->in_leaf = false;
        xc->got_leaf = true;
    }
}

static unsigned xnv_end_chain(const br_x509_class **ctx) {
    X509NoVerify *xc = (X509NoVerify *)ctx;
    if (!xc->got_leaf) return BR_ERR_X509_EMPTY_CHAIN;
    int err = br_x509_decoder_last_error(&xc->dec);
    return (err == 0) ? 0 : (unsigned)err;
}

static const br_x509_pkey *xnv_get_pkey(const br_x509_class *const *ctx, unsigned *usages) {
    const X509NoVerify *xc = (const X509NoVerify *)ctx;
    if (usages) *usages = BR_KEYTYPE_KEYX | BR_KEYTYPE_SIGN;
    return br_x509_decoder_get_pkey((br_x509_decoder_context *)&xc->dec);
}

static const br_x509_class XNV_VTABLE = {
    sizeof(X509NoVerify),
    xnv_start_chain,
    xnv_start_cert,
    xnv_append,
    xnv_end_cert,
    xnv_end_chain,
    xnv_get_pkey
};

// BearSSL low-level socket callbacks
typedef struct {
    int sock;
    int timeout_ms;
} SockCtx;

static int sock_read_cb(void *ctx, unsigned char *buf, size_t len) {
    SockCtx *sc = (SockCtx *)ctx;
    if (len > 4096) len = 4096;
    struct pollsd pfd;
    pfd.socket = sc->sock;
    pfd.events = POLLIN;
    pfd.revents = 0;
    s32 pr = net_poll(&pfd, 1, sc->timeout_ms > 0 ? sc->timeout_ms : 6000);
    if (pr <= 0) return -1;
    s32 r = net_recv(sc->sock, buf, (s32)len, 0);
    if (r <= 0) return -1;
    return (int)r;
}

static int sock_write_cb(void *ctx, const unsigned char *buf, size_t len) {
    SockCtx *sc = (SockCtx *)ctx;
    if (len > 4096) len = 4096;
    s32 w = net_send(sc->sock, buf, (s32)len, 0);
    if (w <= 0) return -1;
    return (int)w;
}

// Parse URL into scheme, host, port, path
static bool parse_url(const char *url, bool *is_https, char *host, int host_sz, u16 *port, char *path, int path_sz) {
    if (!url) return false;
    const char *p = url;
    if (strncasecmp(p, "https://", 8) == 0) {
        *is_https = true;
        *port = 443;
        p += 8;
    } else if (strncasecmp(p, "http://", 7) == 0) {
        *is_https = false;
        *port = 80;
        p += 7;
    } else {
        return false;
    }

    const char *slash = strchr(p, '/');
    const char *host_end = slash ? slash : (p + strlen(p));
    const char *colon = NULL;
    for (const char *c = p; c < host_end; c++) {
        if (*c == ':') { colon = c; break; }
    }

    int hlen = (int)((colon ? colon : host_end) - p);
    if (hlen <= 0 || hlen >= host_sz) return false;
    memcpy(host, p, (size_t)hlen);
    host[hlen] = '\0';

    if (colon) {
        int pv = atoi(colon + 1);
        if (pv > 0 && pv <= 65535) *port = (u16)pv;
    }

    if (slash) {
        snprintf(path, path_sz, "%s", slash);
    } else {
        snprintf(path, path_sz, "/");
    }
    return true;
}

// Parse RFC 7231 HTTP Date header: "Thu, 10 Dec 2026 04:25:12 GMT" -> UTC unix epoch
static int64_t parse_http_date(const char *hdr) {
    const char *p = hdr;
    while (*p) {
        if (strncasecmp(p, "\r\nDate:", 7) == 0) {
            p += 7;
            while (*p == ' ') p++;
            // Skip day-of-week "Thu, "
            const char *comma = strchr(p, ',');
            if (!comma || comma - p > 10) return 0;
            p = comma + 1;
            while (*p == ' ') p++;

            int day = 0, year = 0, hh = 0, mm = 0, ss = 0;
            char mon_s[8] = {0};
            if (sscanf(p, "%d %3s %d %d:%d:%d", &day, mon_s, &year, &hh, &mm, &ss) == 6) {
                static const char *MONS[12] = {"Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec"};
                int mon = -1;
                for (int i = 0; i < 12; i++) {
                    if (strcasecmp(mon_s, MONS[i]) == 0) { mon = i + 1; break; }
                }
                if (mon < 1 || year < 1970) return 0;
                // Civil days from epoch (Howard Hinnant algorithm, exact & compact)
                int y = year - (mon <= 2 ? 1 : 0);
                int era = (y >= 0 ? y : y - 399) / 400;
                int yoe = y - era * 400;
                int doy = (153 * (mon + (mon > 2 ? -3 : 9)) + 2) / 5 + day - 1;
                int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
                int64_t days = (int64_t)era * 146097 + doe - 719468;
                return days * 86400LL + hh * 3600LL + mm * 60LL + ss;
            }
            return 0;
        }
        p++;
    }
    return 0;
}

static bool extract_header_val(const char *hdr, const char *key, char *out, int out_sz) {
    size_t klen = strlen(key);
    const char *p = hdr;
    while (*p) {
        if (p[0] == '\r' && p[1] == '\n' && strncasecmp(p + 2, key, klen) == 0 && p[2 + klen] == ':') {
            const char *v = p + 3 + klen;
            while (*v == ' ' || *v == '\t') v++;
            const char *e = strstr(v, "\r\n");
            size_t len = e ? (size_t)(e - v) : strlen(v);
            if ((int)len >= out_sz) len = (size_t)(out_sz - 1);
            memcpy(out, v, len);
            out[len] = '\0';
            return true;
        }
        p++;
    }
    return false;
}

// Decode HTTP Transfer-Encoding: chunked in-place
static int decode_chunked_inplace(u8 *buf, int len) {
    int r = 0, w = 0;
    while (r < len) {
        // Skip leading CRLF
        while (r < len && (buf[r] == '\r' || buf[r] == '\n')) r++;
        if (r >= len) break;
        // Parse hex size
        unsigned chunk_sz = 0;
        int hex_start = r;
        while (r < len && buf[r] != '\r' && buf[r] != '\n' && buf[r] != ';') {
            char c = (char)buf[r++];
            unsigned v = 0;
            if (c >= '0' && c <= '9') v = (unsigned)(c - '0');
            else if (c >= 'a' && c <= 'f') v = (unsigned)(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v = (unsigned)(c - 'A' + 10);
            else break;
            chunk_sz = (chunk_sz << 4) | v;
        }
        if (r == hex_start) break;
        while (r < len && buf[r] != '\n') r++;
        if (r < len) r++; // skip '\n'
        if (chunk_sz == 0) break;
        if (r + (int)chunk_sz > len) chunk_sz = (unsigned)(len - r);
        memmove(buf + w, buf + r, chunk_sz);
        w += (int)chunk_sz;
        r += (int)chunk_sz;
    }
    return w;
}

typedef struct {
    br_ssl_client_context sc;
    br_x509_minimal_context xdummy;
    X509NoVerify xc;
    br_sslio_context ioc;
    unsigned char iobuf[BR_SSL_BUFSIZE_BIDI];
    SockCtx sctx;
} TlsBundle;

int net_http_get(const char *url, u8 **out_body, int *out_len,
                 int64_t *out_server_unix, int max_bytes, int timeout_ms) {
    if (!url || !out_body || !out_len) return -1;
    *out_body = NULL;
    *out_len = 0;
    if (max_bytes <= 0) max_bytes = 512 * 1024;
    if (timeout_ms <= 0) timeout_ms = 8000;

    char cur_url[1024];
    snprintf(cur_url, sizeof(cur_url), "%s", url);

    for (int redir = 0; redir < 4; redir++) {
        bool is_https = false;
        char host[128], path[768];
        u16 port = 80;
        if (!parse_url(cur_url, &is_https, host, sizeof(host), &port, path, sizeof(path))) {
            return -2;
        }

        u32 ip_be = 0;
        if (!net_resolve_host(host, &ip_be)) {
            return -3;
        }

        int sock = net_tcp_connect_ip(ip_be, port, 4500);
        if (sock < 0) return -4;

        char req[1088];
        int req_len = snprintf(
            req, sizeof(req),
            "GET %s HTTP/1.1\r\n"
            "Host: %s\r\n"
            "User-Agent: WiiCRT/1.0 (Nintendo Wii Homebrew)\r\n"
            "Accept: */*\r\n"
            "Accept-Encoding: identity\r\n"
            "Connection: close\r\n\r\n",
            path, host
        );

        TlsBundle *tls = NULL;
        if (is_https) {
            tls = (TlsBundle *)calloc(1, sizeof(TlsBundle));
            if (!tls) { net_close(sock); return -5; }
            br_ssl_client_init_full(&tls->sc, &tls->xdummy, NULL, 0);
            tls->xc.vtable = &XNV_VTABLE;
            br_ssl_engine_set_x509(&tls->sc.eng, &tls->xc.vtable);
            br_ssl_engine_set_buffer(&tls->sc.eng, tls->iobuf, sizeof(tls->iobuf), 1);

            // Inject hardware-tick entropy for TLS handshake
            u64 entropy[4];
            entropy[0] = gettime();
            entropy[1] = (u64)(uintptr_t)tls ^ (entropy[0] << 13);
            entropy[2] = gettime() * 2654435761ULL;
            entropy[3] = (u64)ip_be ^ ((u64)sock << 32);
            br_ssl_engine_inject_entropy(&tls->sc.eng, entropy, sizeof(entropy));

            br_ssl_client_reset(&tls->sc, host, 0);
            tls->sctx.sock = sock;
            tls->sctx.timeout_ms = timeout_ms;
            br_sslio_init(&tls->ioc, &tls->sc.eng, sock_read_cb, &tls->sctx, sock_write_cb, &tls->sctx);

            if (br_sslio_write_all(&tls->ioc, req, (size_t)req_len) < 0 ||
                br_sslio_flush(&tls->ioc) < 0) {
                free(tls);
                net_close(sock);
                return -6;
            }
        } else {
            if (net_send(sock, req, req_len, 0) < 0) {
                net_close(sock);
                return -6;
            }
        }

        // Read full HTTP response (grow buffer dynamically up to max_bytes + 4KB header)
        int cap = 32768;
        if (cap > max_bytes + 4096) cap = max_bytes + 4096;
        u8 *buf = (u8 *)malloc((size_t)cap + 1);
        if (!buf) {
            free(tls);
            net_close(sock);
            return -5;
        }

        int total = 0;
        int limit = max_bytes + 4096;
        while (total < limit) {
            if (total + 4096 > cap && cap < limit) {
                int new_cap = cap * 2;
                if (new_cap > limit) new_cap = limit;
                u8 *nb = (u8 *)realloc(buf, (size_t)new_cap + 1);
                if (!nb) break;
                buf = nb;
                cap = new_cap;
            }
            int space = cap - total;
            if (space <= 0) break;
            if (space > 4096) space = 4096;

            int r = 0;
            if (is_https) {
                r = br_sslio_read(&tls->ioc, buf + total, (size_t)space);
            } else {
                struct pollsd pfd;
                pfd.socket = sock;
                pfd.events = POLLIN;
                pfd.revents = 0;
                s32 pr = net_poll(&pfd, 1, timeout_ms);
                if (pr <= 0) r = -1;
                else r = (int)net_recv(sock, buf + total, space, 0);
            }
            if (r <= 0) break;
            total += r;
        }

        free(tls);
        net_close(sock);

        if (total <= 12) {
            free(buf);
            return -7;
        }
        buf[total] = '\0';

        // Find end of HTTP headers
        int hdr_end = -1;
        for (int i = 0; i + 3 < total; i++) {
            if (buf[i] == '\r' && buf[i + 1] == '\n' && buf[i + 2] == '\r' && buf[i + 3] == '\n') {
                hdr_end = i + 4;
                break;
            }
        }
        if (hdr_end < 0) {
            free(buf);
            return -8;
        }

        buf[hdr_end - 2] = '\0'; // NUL-terminate header block cleanly
        const char *hdr = (const char *)buf;
        int status = 0;
        const char *sp = strchr(hdr, ' ');
        if (sp) status = atoi(sp + 1);

        if (out_server_unix && *out_server_unix == 0) {
            int64_t dt = parse_http_date(hdr);
            if (dt > 0) *out_server_unix = dt;
        }

        // Handle 301/302/303/307/308 redirects
        if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
            char loc[768];
            if (extract_header_val(hdr, "Location", loc, sizeof(loc))) {
                if (loc[0] == '/') {
                    snprintf(cur_url, sizeof(cur_url), "%s://%s%.760s",
                             is_https ? "https" : "http", host, loc);
                } else {
                    snprintf(cur_url, sizeof(cur_url), "%s", loc);
                }
                free(buf);
                continue;
            }
        }

        char te[64] = {0};
        bool is_chunked = extract_header_val(hdr, "Transfer-Encoding", te, sizeof(te)) &&
                          (strstr(te, "chunked") != NULL || strstr(te, "CHUNKED") != NULL);

        int body_len = total - hdr_end;
        memmove(buf, buf + hdr_end, (size_t)body_len);
        if (is_chunked) {
            body_len = decode_chunked_inplace(buf, body_len);
        }
        buf[body_len] = '\0';

        *out_body = buf;
        *out_len = body_len;
        return status;
    }

    return -9;
}

int net_http_open_stream(const char *url, int timeout_ms) {
    char cur_url[512];
    snprintf(cur_url, sizeof(cur_url), "%s", url);

    for (int redir = 0; redir < 4; redir++) {
        bool is_https = false;
        char host[128], path[384];
        u16 port = 80;
        if (!parse_url(cur_url, &is_https, host, sizeof(host), &port, path, sizeof(path)) || is_https) {
            return -1;
        }

        u32 ip_be = 0;
        if (!net_resolve_host(host, &ip_be)) return -2;

        int sock = net_tcp_connect_ip(ip_be, port, timeout_ms > 0 ? timeout_ms : 4500);
        if (sock < 0) return -3;

        char req[512];
        int req_len = snprintf(
            req, sizeof(req),
            "GET %s HTTP/1.0\r\n"
            "Host: %s\r\n"
            "User-Agent: WiiStar4000/1.0\r\n"
            "Icy-MetaData: 0\r\n"
            "Connection: close\r\n\r\n",
            path, host
        );
        if (net_send(sock, req, req_len, 0) < 0) {
            net_close(sock);
            return -4;
        }

        char hdr[1024];
        int hlen = 0;
        bool done = false;
        while (hlen < (int)sizeof(hdr) - 1) {
            struct pollsd pfd;
            pfd.socket = sock;
            pfd.events = POLLIN;
            pfd.revents = 0;
            if (net_poll(&pfd, 1, 4000) <= 0) break;
            s32 r = net_recv(sock, hdr + hlen, 1, 0);
            if (r <= 0) break;
            hlen++;
            if (hlen >= 4 && hdr[hlen - 4] == '\r' && hdr[hlen - 3] == '\n' &&
                hdr[hlen - 2] == '\r' && hdr[hlen - 1] == '\n') {
                done = true;
                break;
            }
        }
        hdr[hlen] = '\0';
        if (!done) {
            net_close(sock);
            return -5;
        }

        int status = 0;
        const char *sp = strchr(hdr, ' ');
        if (sp) status = atoi(sp + 1);

        if (status == 301 || status == 302 || status == 303 || status == 307) {
            char loc[448];
            if (extract_header_val(hdr, "Location", loc, sizeof(loc))) {
                snprintf(cur_url, sizeof(cur_url), "%s", loc);
                net_close(sock);
                continue;
            }
        }

        if (status != 200) {
            net_close(sock);
            return -6;
        }
        return sock;
    }
    return -7;
}
