#include "usbpad.h"
#include <ogc/usb.h>
#include <ogc/lwp_watchdog.h>
#include <sys/stat.h>
#include <stdio.h>
#include <string.h>
#include <malloc.h>
#include <unistd.h>

#define VID_SONY       0x054C
#define PID_DUALSENSE  0x0CE6
#define PID_DS_EDGE    0x0DF2
#define VID_NINTENDO   0x057E
#define PID_SWITCH_PRO 0x2009
#define PID_SW2_PRO    0x2069
#define VID_MICROSOFT  0x045E

typedef enum {
    UTYPE_NONE = 0,
    UTYPE_DUALSENSE,
    UTYPE_SWITCH_PRO,
    UTYPE_SWITCH2_PRO,
    UTYPE_XBOX_ONE,
    UTYPE_GENERIC_HID
} UsbPadType;

static bool        s_inited    = false;
static s32         s_fd        = -1;
static s32         s_sw2_vfd   = -1;
static UsbPadType  s_type      = UTYPE_NONE;
static u16         s_vid       = 0;
static u16         s_pid       = 0;
static u8          s_ep_in     = 0;
static u8          s_ep_out    = 0;
static u16         s_pkt_len   = 64;
static u8         *s_in_buf    = NULL;
static u8         *s_out_buf   = NULL;
static volatile bool s_reading = false;
static volatile bool s_has_pkt = false;
static volatile s32  s_last_res = 0;
static u32         s_scan_cd   = 0;
static u32         s_pkt_count = 0;
static u8          s_last_raw[64];
static UsbPadState s_state;

static s32 usb_read_cb(s32 result, void *usrdata) {
    (void)usrdata;
    s_last_res = result;
    s_reading  = false;
    if (result > 0) s_has_pkt = true;
    return 0;
}

static void close_pad(void) {
    s_reading = false;
    s_has_pkt = false;
    if (s_fd >= 0) {
        USB_CloseDevice(&s_fd);
        s_fd = -1;
    }
    if (s_sw2_vfd >= 0) {
        USB_CloseDevice(&s_sw2_vfd);
        s_sw2_vfd = -1;
    }
    s_type = UTYPE_NONE;
    s_vid = 0; s_pid = 0;
    s_pkt_count = 0;
    memset(s_last_raw, 0, sizeof(s_last_raw));
    memset(&s_state, 0, sizeof(s_state));
}

static void find_endpoints(s32 fd, u8 target_class, u8 *ep_in, u8 *ep_out, u16 *max_in,
                           u8 *out_class, u8 *out_sub, u8 *out_proto) {
    *ep_in = 0; *ep_out = 0; *max_in = 64;
    if (out_class) *out_class = 0;
    if (out_sub)   *out_sub   = 0;
    if (out_proto) *out_proto = 0;

    usb_devdesc udd;
    memset(&udd, 0, sizeof(udd));
    if (USB_GetDescriptors(fd, &udd) < 0) return;

    for (u8 c = 0; c < udd.bNumConfigurations; c++) {
        usb_configurationdesc *cfg = &udd.configurations[c];
        for (u8 i = 0; i < cfg->bNumInterfaces; i++) {
            usb_interfacedesc *ifc = &cfg->interfaces[i];
            if (target_class != 0 && ifc->bInterfaceClass != target_class) continue;
            if (out_class) *out_class = ifc->bInterfaceClass;
            if (out_sub)   *out_sub   = ifc->bInterfaceSubClass;
            if (out_proto) *out_proto = ifc->bInterfaceProtocol;
            for (u8 e = 0; e < ifc->bNumEndpoints; e++) {
                usb_endpointdesc *ep = &ifc->endpoints[e];
                if (ep->bEndpointAddress & USB_ENDPOINT_IN) {
                    if (!*ep_in) {
                        *ep_in  = ep->bEndpointAddress;
                        *max_in = ep->wMaxPacketSize ? ep->wMaxPacketSize : 64;
                    }
                } else {
                    if (!*ep_out) *ep_out = ep->bEndpointAddress;
                }
            }
            if (*ep_in || *ep_out) break;
        }
        if (*ep_in || *ep_out) break;
    }
    USB_FreeDescriptors(&udd);
}

static void init_switch_pro(s32 fd, u8 ep_in, u8 ep_out) {
    static const u8 hs[2]  = { 0x80, 0x02 };
    static const u8 nt[2]  = { 0x80, 0x04 };
    static const u8 fm[12] = { 0x01, 0x00, 0x00, 0x01, 0x40, 0x40, 0x00, 0x01, 0x40, 0x40, 0x03, 0x30 };
    static const u8 ld[12] = { 0x01, 0x01, 0x00, 0x01, 0x40, 0x40, 0x00, 0x01, 0x40, 0x40, 0x30, 0x01 };
    u8 ep = ep_out ? ep_out : 0x01;
    u8 in = ep_in  ? ep_in  : 0x81;

    memcpy(s_out_buf, hs, 2);  USB_WriteIntrMsg(fd, ep, 2, s_out_buf);  USB_ReadIntrMsg(fd, in, 64, s_in_buf); usleep(15000);
    memcpy(s_out_buf, nt, 2);  USB_WriteIntrMsg(fd, ep, 2, s_out_buf);  USB_ReadIntrMsg(fd, in, 64, s_in_buf); usleep(15000);
    memcpy(s_out_buf, fm, 12); USB_WriteIntrMsg(fd, ep, 12, s_out_buf); USB_ReadIntrMsg(fd, in, 64, s_in_buf); usleep(15000);
    memcpy(s_out_buf, ld, 12); USB_WriteIntrMsg(fd, ep, 12, s_out_buf); USB_ReadIntrMsg(fd, in, 64, s_in_buf); usleep(10000);
}

static void init_switch2_bulk(usb_device_entry *ven_list, u8 ven_cnt) {
    static const u8 sw2_fmt[12] = {
        0x03, 0x91, 0x00, 0x0a, 0x00, 0x04, 0x00, 0x00, 0x09, 0x00, 0x00, 0x00
    };
    static const u8 sw2_start[16] = {
        0x03, 0x91, 0x00, 0x0d, 0x00, 0x08, 0x00, 0x00,
        0x01, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff
    };
    static const u8 sw2_led1[16] = {
        0x09, 0x91, 0x00, 0x07, 0x00, 0x08, 0x00, 0x00,
        0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    };
    for (u8 i = 0; i < ven_cnt; i++) {
        if (ven_list[i].vid == VID_NINTENDO && ven_list[i].pid == PID_SW2_PRO) {
            s32 vfd = -1;
            if (USB_OpenDevice(ven_list[i].device_id, ven_list[i].vid, ven_list[i].pid, &vfd) >= 0) {
                u8 vin = 0, vout = 0; u16 vmax = 64;
                find_endpoints(vfd, 0xFF, &vin, &vout, &vmax, NULL, NULL, NULL);
                if (vout) {
                    memcpy(s_out_buf, sw2_fmt, 12);
                    USB_WriteBlkMsg(vfd, vout, 12, s_out_buf);
                    if (vin) USB_ReadBlkMsg(vfd, vin, 64, s_in_buf);
                    usleep(15000);
                    memcpy(s_out_buf, sw2_start, 16);
                    USB_WriteBlkMsg(vfd, vout, 16, s_out_buf);
                    if (vin) USB_ReadBlkMsg(vfd, vin, 64, s_in_buf);
                    usleep(15000);
                    memcpy(s_out_buf, sw2_led1, 16);
                    USB_WriteBlkMsg(vfd, vout, 16, s_out_buf);
                    if (vin) USB_ReadBlkMsg(vfd, vin, 64, s_in_buf);
                    usleep(10000);
                }
                s_sw2_vfd = vfd;
                break;
            }
        }
    }
}

static void scan_for_pad(void) {
    usb_device_entry list[16];
    u8 cnt = 0;

    /* 1) Check HID class devices: DualSense, Switch Pro, Switch 2 Pro, or ANY generic USB HID gamepad */
    if (USB_GetDeviceList(list, 16, USB_CLASS_HID, &cnt) >= 0) {
        for (u8 i = 0; i < cnt; i++) {
            u16 vid = list[i].vid, pid = list[i].pid;
            if (vid == 0) continue;

            s32 fd = -1;
            if (USB_OpenDevice(list[i].device_id, vid, pid, &fd) < 0) continue;
            u8 ep_in = 0, ep_out = 0, cls = 0, sub = 0, proto = 0; u16 max_in = 64;
            find_endpoints(fd, USB_CLASS_HID, &ep_in, &ep_out, &max_in, &cls, &sub, &proto);
            /* Skip USB keyboards (proto=1) and mice (proto=2) */
            if (!ep_in || proto == USB_PROTOCOL_KEYBOARD || proto == USB_PROTOCOL_MOUSE) {
                USB_CloseDevice(&fd);
                continue;
            }

            UsbPadType t = UTYPE_GENERIC_HID;
            if (vid == VID_SONY && (pid == PID_DUALSENSE || pid == PID_DS_EDGE))
                t = UTYPE_DUALSENSE;
            else if (vid == VID_NINTENDO && pid == PID_SWITCH_PRO)
                t = UTYPE_SWITCH_PRO;
            else if (vid == VID_NINTENDO && pid == PID_SW2_PRO)
                t = UTYPE_SWITCH2_PRO;

            if (t == UTYPE_SWITCH_PRO) {
                init_switch_pro(fd, ep_in, ep_out);
            } else if (t == UTYPE_SWITCH2_PRO) {
                usb_device_entry vlist[16]; u8 vcnt = 0;
                if (USB_GetDeviceList(vlist, 16, 0, &vcnt) >= 0)
                    init_switch2_bulk(vlist, vcnt);
            }

            s_fd      = fd;
            s_type    = t;
            s_vid     = vid;
            s_pid     = pid;
            s_ep_in   = ep_in;
            s_ep_out  = ep_out;
            s_pkt_len = (max_in > 64) ? 64 : max_in;
            s_pkt_count = 0;
            s_state.connected = true;
            return;
        }
    }

    /* 2) Check Vendor class devices (/dev/usb/ven -> interface_class = 0): Xbox One / Series X|S */
    cnt = 0;
    if (USB_GetDeviceList(list, 16, 0, &cnt) >= 0) {
        for (u8 i = 0; i < cnt; i++) {
            if (list[i].vid != VID_MICROSOFT) continue;
            s32 fd = -1;
            if (USB_OpenDevice(list[i].device_id, list[i].vid, list[i].pid, &fd) < 0) continue;
            u8 ep_in = 0, ep_out = 0, cls = 0, sub = 0, proto = 0; u16 max_in = 64;
            find_endpoints(fd, 0xFF, &ep_in, &ep_out, &max_in, &cls, &sub, &proto);
            if (cls == 0xFF && sub == 0x47 && proto == 0xD0 && ep_in && ep_out) {
                static const u8 gip_on[5] = { 0x05, 0x20, 0x00, 0x01, 0x00 };
                memcpy(s_out_buf, gip_on, 5);
                USB_WriteIntrMsg(fd, ep_out, 5, s_out_buf);
                usleep(15000);
                s_fd      = fd;
                s_type    = UTYPE_XBOX_ONE;
                s_vid     = list[i].vid;
                s_pid     = list[i].pid;
                s_ep_in   = ep_in;
                s_ep_out  = ep_out;
                s_pkt_len = (max_in > 64) ? 64 : max_in;
                s_pkt_count = 0;
                s_state.connected = true;
                return;
            }
            USB_CloseDevice(&fd);
        }
    }
}

static void parse_packet(void) {
    u8 *p = s_in_buf;
    memcpy(s_last_raw, p, (s_pkt_len <= 64) ? s_pkt_len : 64);
    s_pkt_count++;

    u32 h = 0;
    s8 lx = 0, ly = 0, rx = 0, ry = 0;

    if (s_type == UTYPE_DUALSENSE) {
        if (p[0] != 0x01) return;
        u8 b8 = p[8], b9 = p[9];
        u8 hat = b8 & 0x0F;
        if (hat == 0 || hat == 1 || hat == 7) h |= USBPAD_UP;
        if (hat == 3 || hat == 4 || hat == 5) h |= USBPAD_DOWN;
        if (hat == 5 || hat == 6 || hat == 7) h |= USBPAD_LEFT;
        if (hat == 1 || hat == 2 || hat == 3) h |= USBPAD_RIGHT;
        if (b8 & 0x20) h |= USBPAD_A;     /* Cross -> A */
        if (b8 & 0x40) h |= USBPAD_B;     /* Circle -> B */
        if (b8 & 0x10) h |= USBPAD_X;     /* Square -> [1] */
        if (b8 & 0x80) h |= USBPAD_Y;     /* Triangle -> [2] */
        if (b9 & 0x01) h |= USBPAD_L;     /* L1 -> [-] */
        if (b9 & 0x02) h |= USBPAD_R;     /* R1 -> [+] */
        if (b9 & 0x20) h |= USBPAD_START; /* Options -> HOME */
        lx = (s8)((int)p[1] - 128);
        ly = (s8)(127 - (int)p[2]);
        rx = (s8)((int)p[3] - 128);
        ry = (s8)(127 - (int)p[4]);
    } else if (s_type == UTYPE_SWITCH_PRO) {
        if (p[0] != 0x30 && p[0] != 0x21 && p[0] != 0x31) return;
        u8 br = p[3], bs = p[4], bl = p[5];
        if (br & 0x08) h |= USBPAD_A;
        if (br & 0x04) h |= USBPAD_B;
        if (br & 0x02) h |= USBPAD_X;
        if (br & 0x01) h |= USBPAD_Y;
        if (bl & 0x40) h |= USBPAD_L;
        if (br & 0x40) h |= USBPAD_R;
        if (bs & 0x12) h |= USBPAD_START;
        if (bl & 0x02) h |= USBPAD_UP;
        if (bl & 0x01) h |= USBPAD_DOWN;
        if (bl & 0x08) h |= USBPAD_LEFT;
        if (bl & 0x04) h |= USBPAD_RIGHT;
        int slx = (int)(p[6] | ((p[7] & 0x0F) << 8));
        int sly = (int)((p[7] >> 4) | (p[8] << 4));
        int srx = (int)(p[9] | ((p[10] & 0x0F) << 8));
        int sry = (int)((p[10] >> 4) | (p[11] << 4));
        lx = (s8)((slx >> 4) - 128);
        ly = (s8)((sly >> 4) - 128);
        rx = (s8)((srx >> 4) - 128);
        ry = (s8)((sry >> 4) - 128);
    } else if (s_type == UTYPE_SWITCH2_PRO) {
        int slx = 2048, sly = 2048, srx = 2048, sry = 2048;
        if (p[0] == 0x09) {
            u8 d3 = p[3], d4 = p[4], d5 = p[5];
            if (d3 & 0x02) h |= USBPAD_A;
            if (d3 & 0x01) h |= USBPAD_B;
            if (d3 & 0x08) h |= USBPAD_X;
            if (d3 & 0x04) h |= USBPAD_Y;
            if (d4 & 0x10) h |= USBPAD_L;
            if (d3 & 0x10) h |= USBPAD_R;
            if ((d3 & 0x40) || (d5 & 0x01)) h |= USBPAD_START;
            if (d4 & 0x08) h |= USBPAD_UP;
            if (d4 & 0x01) h |= USBPAD_DOWN;
            if (d4 & 0x04) h |= USBPAD_LEFT;
            if (d4 & 0x02) h |= USBPAD_RIGHT;
            slx = (int)(p[6] | ((p[7] & 0x0F) << 8));
            sly = (int)((p[7] >> 4) | (p[8] << 4));
            srx = (int)(p[9] | ((p[10] & 0x0F) << 8));
            sry = (int)((p[10] >> 4) | (p[11] << 4));
        } else if (p[0] == 0x05) {
            u8 d5 = p[5], d6 = p[6], d7 = p[7];
            if (d5 & 0x08) h |= USBPAD_A;
            if (d5 & 0x04) h |= USBPAD_B;
            if (d5 & 0x02) h |= USBPAD_X;
            if (d5 & 0x01) h |= USBPAD_Y;
            if (d7 & 0x40) h |= USBPAD_L;
            if (d5 & 0x40) h |= USBPAD_R;
            if (d6 & 0x12) h |= USBPAD_START;
            if (d7 & 0x02) h |= USBPAD_UP;
            if (d7 & 0x01) h |= USBPAD_DOWN;
            if (d7 & 0x08) h |= USBPAD_LEFT;
            if (d7 & 0x04) h |= USBPAD_RIGHT;
            slx = (int)(p[11] | ((p[12] & 0x0F) << 8));
            sly = (int)((p[12] >> 4) | (p[13] << 4));
            srx = (int)(p[14] | ((p[15] & 0x0F) << 8));
            sry = (int)((p[15] >> 4) | (p[16] << 4));
        } else {
            return;
        }
        lx = (s8)((slx >> 4) - 128);
        ly = (s8)((sly >> 4) - 128);
        rx = (s8)((srx >> 4) - 128);
        ry = (s8)((sry >> 4) - 128);
    } else if (s_type == UTYPE_XBOX_ONE) {
        if (p[0] == 0x02 && s_ep_out) {
            static const u8 gip_on[5] = { 0x05, 0x20, 0x00, 0x01, 0x00 };
            memcpy(s_out_buf, gip_on, 5);
            USB_WriteIntrMsg(s_fd, s_ep_out, 5, s_out_buf);
            return;
        }
        if (p[0] != 0x20) return;
        u8 d4 = p[4], d5 = p[5];
        if (d4 & 0x10) h |= USBPAD_A;
        if (d4 & 0x20) h |= USBPAD_B;
        if (d4 & 0x40) h |= USBPAD_X;
        if (d4 & 0x80) h |= USBPAD_Y;
        if (d5 & 0x10) h |= USBPAD_L;
        if (d5 & 0x20) h |= USBPAD_R;
        if (d4 & 0x04) h |= USBPAD_START;
        if (d5 & 0x01) h |= USBPAD_UP;
        if (d5 & 0x02) h |= USBPAD_DOWN;
        if (d5 & 0x04) h |= USBPAD_LEFT;
        if (d5 & 0x08) h |= USBPAD_RIGHT;
        s16 slx = (s16)(p[10] | (p[11] << 8));
        s16 sly = (s16)(p[12] | (p[13] << 8));
        s16 srx = (s16)(p[14] | (p[15] << 8));
        s16 sry = (s16)(p[16] | (p[17] << 8));
        lx = (s8)(slx >> 8);
        ly = (s8)(sly >> 8);
        rx = (s8)(srx >> 8);
        ry = (s8)(sry >> 8);
    } else {
        /* Generic USB HID gamepad: raw bytes captured for on-device remapper */
        return;
    }

    s_state.connected = true;
    s_state.held = h;
    s_state.lx = lx; s_state.ly = ly;
    s_state.rx = rx; s_state.ry = ry;
}

void usbpad_init(void) {
    if (s_inited) return;
    USB_Initialize();
    s_in_buf  = (u8 *)memalign(32, 64);
    s_out_buf = (u8 *)memalign(32, 64);
    memset(&s_state, 0, sizeof(s_state));
    memset(s_last_raw, 0, sizeof(s_last_raw));
    s_inited  = (s_in_buf != NULL && s_out_buf != NULL);
    s_scan_cd = 0;
}

void usbpad_poll(UsbPadState *out) {
    if (!out) return;
    if (!s_inited) { memset(out, 0, sizeof(*out)); return; }

    if (s_fd < 0) {
        if (s_scan_cd == 0) {
            scan_for_pad();
            s_scan_cd = 90;
        } else {
            s_scan_cd--;
        }
    }

    if (s_fd >= 0) {
        if (s_has_pkt) {
            s_has_pkt = false;
            parse_packet();
        }
        if (!s_reading) {
            if (s_last_res < 0) {
                s_last_res = 0;
                close_pad();
                s_scan_cd = 90;
            } else {
                s_reading = true;
                if (USB_ReadIntrMsgAsync(s_fd, s_ep_in, s_pkt_len, s_in_buf, usb_read_cb, NULL) < 0) {
                    s_reading = false;
                    close_pad();
                    s_scan_cd = 90;
                }
            }
        }
    }

    *out = s_state;
}

void usbpad_get_raw(UsbRawInfo *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->connected = (s_fd >= 0);
    if (!out->connected) return;
    out->vid       = s_vid;
    out->pid       = s_pid;
    out->is_ven    = (s_type == UTYPE_XBOX_ONE);
    out->pkt_len   = s_pkt_len;
    out->pkt_count = s_pkt_count;
    memcpy(out->raw, s_last_raw, sizeof(out->raw));
    const char *nm = usbpad_name();
    snprintf(out->name, sizeof(out->name), "%s", nm ? nm : "USB HID PAD");
}

void usbpad_shutdown(void) {
    close_pad();
    if (s_in_buf)  { free(s_in_buf);  s_in_buf  = NULL; }
    if (s_out_buf) { free(s_out_buf); s_out_buf = NULL; }
    s_inited = false;
}

const char *usbpad_name(void) {
    switch (s_type) {
        case UTYPE_DUALSENSE:   return "DUALSENSE";
        case UTYPE_SWITCH_PRO:  return "SWITCH PRO";
        case UTYPE_SWITCH2_PRO: return "SWITCH 2 PRO";
        case UTYPE_XBOX_ONE:    return "XBOX ONE";
        case UTYPE_GENERIC_HID: return "USB HID";
        default:                return NULL;
    }
}

bool usbpad_has_ini(u16 vid, u16 pid, bool is_usb) {
    char p[96];
    snprintf(p, sizeof(p), "%s:/controllers/%04X_%04X.ini", is_usb ? "usb" : "sd", vid, pid);
    struct stat st;
    return (stat(p, &st) == 0 && st.st_size > 0);
}

static bool write_ini_at(const char *root, const UsbMapConfig *cfg, char *out_path, size_t out_sz) {
    char dir[64];
    snprintf(dir, sizeof(dir), "%s:/controllers", root);
    mkdir(dir, 0777);

    char path[96];
    snprintf(path, sizeof(path), "%s:/controllers/%04X_%04X.ini", root, cfg->vid, cfg->pid);
    FILE *f = fopen(path, "wb");
    if (!f) return false;

    bool digital_lr = !(cfg->has_l_analog && cfg->has_r_analog);
    fprintf(f, "[%s]\n", cfg->name[0] ? cfg->name : "Custom USB Controller");
    fprintf(f, "VID=%04X\n", cfg->vid);
    fprintf(f, "PID=%04X\n", cfg->pid);
    fprintf(f, "Polltype=1\n");
    fprintf(f, "DPAD=%d\n", cfg->dpad_hat ? 1 : 0);
    fprintf(f, "DigitalLR=%d\n", digital_lr ? 1 : 0);
    fprintf(f, "Power=0,00\n");

    if (cfg->a.set) fprintf(f, "A=%X,%02X\n", cfg->a.off, cfg->a.mask);
    if (cfg->b.set) fprintf(f, "B=%X,%02X\n", cfg->b.off, cfg->b.mask);
    if (cfg->x.set) fprintf(f, "X=%X,%02X\n", cfg->x.off, cfg->x.mask);
    if (cfg->y.set) fprintf(f, "Y=%X,%02X\n", cfg->y.off, cfg->y.mask);
    if (cfg->z.set) fprintf(f, "Z=%X,%02X\n", cfg->z.off, cfg->z.mask);
    if (cfg->l.set) fprintf(f, "L=%X,%02X\n", cfg->l.off, cfg->l.mask);
    if (cfg->r.set) fprintf(f, "R=%X,%02X\n", cfg->r.off, cfg->r.mask);
    if (cfg->s.set) fprintf(f, "S=%X,%02X\n", cfg->s.off, cfg->s.mask);

    if (cfg->left.set)  fprintf(f, "Left=%X,%02X\n",  cfg->left.off,  cfg->left.mask);
    if (cfg->down.set)  fprintf(f, "Down=%X,%02X\n",  cfg->down.off,  cfg->down.mask);
    if (cfg->right.set) fprintf(f, "Right=%X,%02X\n", cfg->right.off, cfg->right.mask);
    if (cfg->up.set)    fprintf(f, "Up=%X,%02X\n",    cfg->up.off,    cfg->up.mask);

    if (cfg->dpad_hat && cfg->up.set && cfg->right.set && cfg->down.set && cfg->left.set) {
        u8 sh = cfg->dpad_shift;
        u8 off = cfg->up.off;
        u8 u = (cfg->up.mask >> sh) & 0x0F;
        u8 r = (cfg->right.mask >> sh) & 0x0F;
        u8 d = (cfg->down.mask >> sh) & 0x0F;
        u8 l = (cfg->left.mask >> sh) & 0x0F;
        /* Standard 8-way USB HID Hat (0=U,1=UR,2=R,3=DR,4=D,5=DL,6=L,7=UL) */
        if (u == 0 && r == 2 && d == 4 && l == 6) {
            fprintf(f, "RightUp=%X,%02X\n",   off, 1 << sh);
            fprintf(f, "DownRight=%X,%02X\n", off, 3 << sh);
            fprintf(f, "DownLeft=%X,%02X\n",  off, 5 << sh);
            fprintf(f, "UpLeft=%X,%02X\n",    off, 7 << sh);
        }
    }

    if (cfg->has_stick_x)  fprintf(f, "StickX=%X\n",  cfg->stick_x);
    if (cfg->has_stick_y)  fprintf(f, "StickY=%X\n",  cfg->stick_y);
    if (cfg->has_cstick_x) fprintf(f, "CStickX=%X\n", cfg->cstick_x);
    if (cfg->has_cstick_y) fprintf(f, "CStickY=%X\n", cfg->cstick_y);
    if (cfg->has_l_analog) fprintf(f, "LAnalog=%X\n", cfg->l_analog);
    if (cfg->has_r_analog) fprintf(f, "RAnalog=%X\n", cfg->r_analog);

    fclose(f);
    if (out_path && out_sz > 0) snprintf(out_path, out_sz, "%s", path);
    return true;
}

bool usbpad_save_ini(const UsbMapConfig *cfg, bool sd_mounted, bool usb_mounted, char *out_path, size_t out_sz) {
    bool ok = false;
    if (sd_mounted)  ok |= write_ini_at("sd",  cfg, out_path, out_sz);
    if (usb_mounted) ok |= write_ini_at("usb", cfg, (!ok ? out_path : NULL), out_sz);
    return ok;
}

bool usbpad_delete_ini(u16 vid, u16 pid, bool sd_mounted, bool usb_mounted) {
    char path[96];
    bool ok = false;
    if (sd_mounted) {
        snprintf(path, sizeof(path), "sd:/controllers/%04X_%04X.ini", vid, pid);
        if (remove(path) == 0) ok = true;
    }
    if (usb_mounted) {
        snprintf(path, sizeof(path), "usb:/controllers/%04X_%04X.ini", vid, pid);
        if (remove(path) == 0) ok = true;
    }
    return ok;
}
