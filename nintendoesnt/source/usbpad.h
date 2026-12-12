#pragma once
#include <gccore.h>
#include <stdbool.h>
#include <stddef.h>

typedef struct {
    bool connected;
    u32  held;     /* bitmask of USBPAD_* */
    s8   lx, ly;   /* -128..127 (up = positive, matching GC PAD_StickY) */
    s8   rx, ry;
} UsbPadState;

typedef struct {
    bool connected;
    u16  vid;
    u16  pid;
    bool is_ven;
    char name[28];
    u16  pkt_len;
    u8   raw[64];
    u32  pkt_count;
} UsbRawInfo;

typedef struct {
    bool set;
    u8   off;
    u8   mask;
} UsbBtnMap;

typedef struct {
    u16       vid;
    u16       pid;
    char      name[28];
    bool      dpad_hat;     /* true = 4-bit hat value (DPAD=1), false = bitmask (DPAD=0) */
    u8        dpad_shift;   /* 0 for low nibble (0x0F), 4 for high nibble (0xF0) */
    UsbBtnMap a, b, x, y, z, l, r, s;
    UsbBtnMap up, down, left, right;
    bool      has_stick_x, has_stick_y;
    u8        stick_x, stick_y;
    bool      has_cstick_x, has_cstick_y;
    u8        cstick_x, cstick_y;
    bool      has_l_analog, has_r_analog;
    u8        l_analog, r_analog;
} UsbMapConfig;

#define USBPAD_A      (1u << 0)
#define USBPAD_B      (1u << 1)
#define USBPAD_X      (1u << 2)  /* maps to [1] / GC X */
#define USBPAD_Y      (1u << 3)  /* maps to [2] / GC Y */
#define USBPAD_L      (1u << 4)  /* maps to [-] / GC L */
#define USBPAD_R      (1u << 5)  /* maps to [+] / GC R */
#define USBPAD_START  (1u << 6)  /* maps to HOME / GC Start */
#define USBPAD_UP     (1u << 7)
#define USBPAD_DOWN   (1u << 8)
#define USBPAD_LEFT   (1u << 9)
#define USBPAD_RIGHT  (1u << 10)

void usbpad_init(void);
void usbpad_poll(UsbPadState *out);
void usbpad_get_raw(UsbRawInfo *out);
void usbpad_shutdown(void);
const char *usbpad_name(void);

bool usbpad_has_ini(u16 vid, u16 pid, bool is_usb);
bool usbpad_save_ini(const UsbMapConfig *cfg, bool sd_mounted, bool usb_mounted, char *out_path, size_t out_sz);
bool usbpad_delete_ini(u16 vid, u16 pid, bool sd_mounted, bool usb_mounted);
