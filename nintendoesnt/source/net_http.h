#ifndef WIICRT_NET_HTTP_H
#define WIICRT_NET_HTTP_H

#include <gccore.h>
#include <stdbool.h>
#include <stdint.h>

// Ensure Wii Wi-Fi / LAN stack is initialized
bool net_ensure_initialized(char *ip_out, int ip_out_size, char *err_out, int err_out_size);

// Resolve hostname to network-byte-order IPv4 (with small in-memory cache)
bool net_resolve_host(const char *host, u32 *out_ip_be);

// Wii IOS-safe non-blocking TCP connect
int  net_tcp_connect_ip(u32 ip_be, u16 port, int timeout_ms);

// Full HTTP or HTTPS (BearSSL TLS 1.2) GET request into newly malloc'd buffer.
// Caller must free(*out_body). Returns HTTP status code (e.g. 200) or <0 on error.
int  net_http_get(const char *url, u8 **out_body, int *out_len,
                  int64_t *out_server_unix, int max_bytes, int timeout_ms);

// Open a plain-HTTP persistent stream (for SomaFM MP3 radio or live MJPEG)
// Returns connected socket >= 0 after skipping HTTP headers (follows redirects), or <0 on error.
int  net_http_open_stream(const char *url, int timeout_ms);

#endif
