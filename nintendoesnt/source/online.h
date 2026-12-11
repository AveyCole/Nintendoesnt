#ifndef NCF_ONLINE_H
#define NCF_ONLINE_H

#include "games.h"
#include "profiles.h"
#include <gccore.h>
#include <stdbool.h>
#include <stdint.h>

/* Shared 32-byte binary config read by Nintendoesn't ARM kernel (kernel/sock.c) */
#define NDNT_RELAY_MAGIC 0x4E44524Cu /* "NDRL" */

typedef struct __attribute__((packed)) {
    u32  magic;       /* NDNT_RELAY_MAGIC */
    u32  enabled;     /* 1 = active UDP LAN tunnel, 0 = stock local BBA */
    u32  relay_ip;    /* Relay server IPv4 in network byte order (big-endian) */
    u16  relay_port;  /* Relay server UDP port (default 44777) */
    u16  flags;       /* Bit 0: send HELLO keepalive on bind */
    u32  virtual_ip;  /* Assigned Virtual LAN IP: 10.13.37.<slot> (slot 1..8) */
    char room[4];     /* 4-char uppercase Room Code (e.g. "KART") */
    u32  game_id;     /* 4-char GameCube ID */
    u32  reserved;
} NDNT_RELAY_CFG;

#define MAX_ONLINE_ROOMS 16

typedef struct {
    char code[8];
    char game_id[8];
    char game_name[40];
    char host_nick[20];
    int  players;
    int  max_players;
} OnlineRoom;

typedef struct {
    bool wifi_ready;
    bool busy;
    char local_ip[24];
    char status_msg[96];
    int  room_count;
    OnlineRoom rooms[MAX_ONLINE_ROOMS];
    /* Last created/joined room result */
    bool has_joined;
    char active_room[8];
    int  assigned_slot; /* 1..8 -> 10.13.37.<slot> */
    u32  resolved_relay_ip;
    u16  resolved_relay_port;
} OnlineStatus;

void online_init(void);
void online_shutdown(void);
void online_get_status(OnlineStatus *out);

/* Trigger non-blocking background actions (never stalls Wii 60fps UI!) */
void online_req_refresh(const AppPrefs *prefs);
void online_req_create(const AppPrefs *prefs, const GameEntry *game, const char *room_code);
void online_req_join(const AppPrefs *prefs, const char *room_code);

/* Sequence number of the most recent request (read right after online_req_*). */
u32  online_last_request_seq(void);
/* Block up to timeout_ms for request `seq` to finish. True if the lobby
 * accepted the create/join; *slot_out then holds the server-assigned slot. */
bool online_wait_join(u32 seq, int timeout_ms, int *slot_out);

/* Write or clear /apps/nintendoesnt/relay.bin for ARM kernel BBA UDP tunneling */
bool online_write_relay_cfg(const char *relay_host, u16 relay_port,
                            const char *room_code, int slot, const char *game_id,
                            bool usb_mounted, char *err_out, int err_sz);
void online_clear_relay_cfg(bool usb_mounted);

/* Auto-generate FIX94's official BBA helper .gct cheats (1080 Avalanche / PSO US-QWERTY) */
bool online_has_builtin_cheat(const char *id6);
bool online_install_bba_cheat(const GameEntry *g, char *msg_out, int msg_sz);

#endif
