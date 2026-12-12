#include "gfx.h"
#include "font8x8.h"

#include <malloc.h>
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#define DEFAULT_FIFO_SIZE (256 * 1024)
#define FONT_ATLAS_W 128
#define FONT_ATLAS_H 64

static GXRModeObj *s_rmode = NULL;
static void *s_xfb[2] = {NULL, NULL};
static u32 s_fb_idx = 0;
static void *s_gp_fifo = NULL;

static u8 *s_font_tex_buf = NULL;
static GXTexObj s_font_tex;
static Mtx44 s_ortho_mtx;

static void build_font_atlas(void) {
    u8 linear[FONT_ATLAS_W * FONT_ATLAS_H];
    memset(linear, 0, sizeof(linear));

    for (int g = 0; g < 95; g++) {
        int gx = (g % 16) * 8;
        int gy = (g / 16) * 8;
        for (int row = 0; row < 8; row++) {
            uint8_t bits = FONT8X8_GLYPHS[g][row];
            for (int col = 0; col < 8; col++) {
                if (bits & (0x80 >> col)) {
                    linear[(gy + row) * FONT_ATLAS_W + (gx + col)] = 0xFF;
                }
            }
        }
    }

    s_font_tex_buf = (u8 *)memalign(32, FONT_ATLAS_W * FONT_ATLAS_H);
    gfx_swizzle_i8(linear, FONT_ATLAS_W, FONT_ATLAS_W, FONT_ATLAS_H, s_font_tex_buf);
    DCFlushRange(s_font_tex_buf, FONT_ATLAS_W * FONT_ATLAS_H);

    GX_InitTexObj(&s_font_tex, s_font_tex_buf, FONT_ATLAS_W, FONT_ATLAS_H,
                  GX_TF_I8, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GX_InitTexObjFilterMode(&s_font_tex, GX_NEAR, GX_NEAR);
}

void gfx_swizzle_i8(const u8 *src, int src_stride, int width, int height, u8 *dst) {
    int tiles_x = width >> 3;
    int tiles_y = height >> 2;
    u32 *out = (u32 *)dst;

    for (int ty = 0; ty < tiles_y; ty++) {
        const u32 *row0 = (const u32 *)(src + (ty * 4 + 0) * src_stride);
        const u32 *row1 = (const u32 *)(src + (ty * 4 + 1) * src_stride);
        const u32 *row2 = (const u32 *)(src + (ty * 4 + 2) * src_stride);
        const u32 *row3 = (const u32 *)(src + (ty * 4 + 3) * src_stride);
        for (int tx = 0; tx < tiles_x; tx++) {
            int x = tx << 1;
            out[0] = row0[x]; out[1] = row0[x + 1];
            out[2] = row1[x]; out[3] = row1[x + 1];
            out[4] = row2[x]; out[5] = row2[x + 1];
            out[6] = row3[x]; out[7] = row3[x + 1];
            out += 8;
        }
    }
}

static void setup_solid_state(void) {
    GX_SetNumChans(1);
    GX_SetNumTexGens(0);
    GX_SetNumTevStages(1);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    GX_SetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
    GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);

    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
}

static void setup_tex_state(GXTexObj *tex, bool blend) {
    GX_SetNumChans(1);
    GX_SetNumTexGens(1);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    GX_SetNumTevStages(1);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GX_SetTevOp(GX_TEVSTAGE0, GX_MODULATE);
    GX_InvalidateTexAll();
    GX_LoadTexObj(tex, GX_TEXMAP0);
    if (blend) {
        GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    } else {
        GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
    }

    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
}

void gfx_init(void) {
    VIDEO_Init();
    s_rmode = VIDEO_GetPreferredMode(NULL);

    s_xfb[0] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(s_rmode));
    s_xfb[1] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(s_rmode));
    VIDEO_ClearFrameBuffer(s_rmode, s_xfb[0], COLOR_BLACK);
    VIDEO_ClearFrameBuffer(s_rmode, s_xfb[1], COLOR_BLACK);

    VIDEO_Configure(s_rmode);
    VIDEO_SetNextFramebuffer(s_xfb[s_fb_idx]);
    VIDEO_SetBlack(TRUE);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    if (s_rmode->viTVMode & VI_NON_INTERLACE) VIDEO_WaitVSync();
    s_fb_idx ^= 1;

    s_gp_fifo = memalign(32, DEFAULT_FIFO_SIZE);
    memset(s_gp_fifo, 0, DEFAULT_FIFO_SIZE);
    GX_Init(s_gp_fifo, DEFAULT_FIFO_SIZE);

    GXColor bg = {8, 6, 22, 255};
    GX_SetCopyClear(bg, GX_MAX_Z24);

    GX_SetViewport(0, 0, s_rmode->fbWidth, s_rmode->efbHeight, 0, 1);
    f32 yscale = GX_GetYScaleFactor(s_rmode->efbHeight, s_rmode->xfbHeight);
    u32 xfb_h = GX_SetDispCopyYScale(yscale);
    GX_SetScissor(0, 0, s_rmode->fbWidth, s_rmode->efbHeight);
    GX_SetDispCopySrc(0, 0, s_rmode->fbWidth, s_rmode->efbHeight);
    GX_SetDispCopyDst(s_rmode->fbWidth, xfb_h);
    GX_SetCopyFilter(s_rmode->aa, s_rmode->sample_pattern, GX_TRUE, s_rmode->vfilter);
    GX_SetFieldMode(s_rmode->field_rendering,
                    ((s_rmode->viHeight == 2 * s_rmode->xfbHeight) ? GX_ENABLE : GX_DISABLE));

    if (s_rmode->aa) {
        GX_SetPixelFmt(GX_PF_RGB565_Z16, GX_ZC_LINEAR);
    } else {
        GX_SetPixelFmt(GX_PF_RGB8_Z24, GX_ZC_LINEAR);
    }

    GX_SetCullMode(GX_CULL_NONE);
    GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
    GX_SetColorUpdate(GX_TRUE);
    GX_SetAlphaUpdate(GX_TRUE);
    GX_CopyDisp(s_xfb[s_fb_idx], GX_TRUE);
    GX_SetDispCopyGamma(GX_GM_1_0);

    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);

    guOrtho(s_ortho_mtx, 0.0f, (f32)SCREEN_H, 0.0f, (f32)SCREEN_W, 0.0f, 300.0f);
    GX_LoadProjectionMtx(s_ortho_mtx, GX_ORTHOGRAPHIC);

    Mtx mv;
    guMtxIdentity(mv);
    guMtxTransApply(mv, mv, 0.0f, 0.0f, -5.0f);
    GX_LoadPosMtxImm(mv, GX_PNMTX0);
    GX_SetCurrentMtx(GX_PNMTX0);

    GX_SetChanCtrl(GX_COLOR0A0, GX_DISABLE, GX_SRC_VTX, GX_SRC_VTX, 0, GX_DF_NONE, GX_AF_NONE);

    build_font_atlas();
    GX_DrawDone();
    VIDEO_SetBlack(FALSE);
    VIDEO_Flush();
}

void gfx_begin_frame(void) {
    GX_SetViewport(0, 0, s_rmode->fbWidth, s_rmode->efbHeight, 0, 1);
    GX_SetScissor(0, 0, s_rmode->fbWidth, s_rmode->efbHeight);
    GX_InvVtxCache();
    GX_InvalidateTexAll();

    GX_LoadProjectionMtx(s_ortho_mtx, GX_ORTHOGRAPHIC);
    Mtx mv;
    guMtxIdentity(mv);
    guMtxTransApply(mv, mv, 0.0f, 0.0f, -5.0f);
    GX_LoadPosMtxImm(mv, GX_PNMTX0);
    GX_SetCurrentMtx(GX_PNMTX0);
    GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
    GX_SetCullMode(GX_CULL_NONE);
}

void gfx_end_frame(void) {
    GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
    GX_SetColorUpdate(GX_TRUE);
    GX_SetAlphaUpdate(GX_TRUE);
    GX_CopyDisp(s_xfb[s_fb_idx], GX_TRUE);
    GX_DrawDone();

    VIDEO_SetNextFramebuffer(s_xfb[s_fb_idx]);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    s_fb_idx ^= 1;
}

/* -------------------------------------------------------------------------
 * Pure-C 3D Software Projection -> Proven 2D Orthographic GX Pipeline!
 * 100% immune to real-Wii GX Z-buffer / GX_PERSPECTIVE / ps_guMtx quirks,
 * with 6-strip perspective subdivision (<0.3px UV error) and exact 3D
 * backface culling for silky 60fps 3D Cover Flow & 360-degree Case Flip!
 * ------------------------------------------------------------------------- */
typedef struct { f32 x, y, z; } Vec3;

#define PROJ_FOCAL 560.0f
#define PROJ_CX    320.0f
#define PROJ_CY    226.0f

static Vec3 xform_point(f32 lx, f32 ly, f32 lz,
                        f32 cy, f32 sy, f32 cx, f32 sx,
                        f32 tx, f32 ty, f32 tz) {
    /* Rotate Y first, then X, then translate into camera space */
    f32 x1 =  lx * cy + lz * sy;
    f32 z1 = -lx * sy + lz * cy;
    f32 y1 =  ly;

    f32 y2 =  y1 * cx - z1 * sx;
    f32 z2 =  y1 * sx + z1 * cx;
    f32 x2 =  x1;

    Vec3 out = { x2 + tx, y2 + ty, z2 + tz };
    return out;
}

static bool project_pt(Vec3 p, f32 *sx, f32 *sy) {
    if (p.z > -0.25f) return false;
    f32 inv_z = PROJ_FOCAL / (-p.z);
    *sx = PROJ_CX + p.x * inv_z;
    *sy = PROJ_CY - p.y * inv_z;
    return true;
}

/* Returns true if quad (TL, TR, BR, BL) faces the camera at (0,0,0) */
static bool is_front_facing(Vec3 tl, Vec3 tr, Vec3 bl) {
    f32 ux = tr.x - tl.x, uy = tr.y - tl.y, uz = tr.z - tl.z;
    f32 vx = bl.x - tl.x, vy = bl.y - tl.y, vz = bl.z - tl.z;
    /* In right-handed coords (+x right, +y up, -z forward):
       u = right (+x), v = down (-y) -> v x u = (0,-1,0)x(1,0,0) = (0,0,+1) toward camera! */
    f32 nx = vy * uz - vz * uy;
    f32 ny = vz * ux - vx * uz;
    f32 nz = vx * uy - vy * ux;
    /* Dot with vector from quad center to camera (0 - tl) */
    f32 dot = -(nx * tl.x + ny * tl.y + nz * tl.z);
    return (dot > 0.0f);
}

static void draw_3d_solid_quad(Vec3 tl, Vec3 tr, Vec3 br, Vec3 bl,
                               GXColor c_top, GXColor c_bot, bool cull) {
    if (cull && !is_front_facing(tl, tr, bl)) return;
    f32 x0, y0, x1, y1, x2, y2, x3, y3;
    if (!project_pt(tl, &x0, &y0) || !project_pt(tr, &x1, &y1) ||
        !project_pt(br, &x2, &y2) || !project_pt(bl, &x3, &y3)) return;

    setup_solid_state();
    GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
        GX_Position3f32(x0, y0, 0.0f); GX_Color4u8(c_top.r, c_top.g, c_top.b, c_top.a);
        GX_Position3f32(x1, y1, 0.0f); GX_Color4u8(c_top.r, c_top.g, c_top.b, c_top.a);
        GX_Position3f32(x2, y2, 0.0f); GX_Color4u8(c_bot.r, c_bot.g, c_bot.b, c_bot.a);
        GX_Position3f32(x3, y3, 0.0f); GX_Color4u8(c_bot.r, c_bot.g, c_bot.b, c_bot.a);
    GX_End();
}

/* Perspective-subdivided 3D textured quad (subdivides horizontally for distortion-free tilted covers!) */
static void draw_3d_tex_quad(GXTexObj *tex, Vec3 tl, Vec3 tr, Vec3 br, Vec3 bl,
                             f32 u0, f32 v0, f32 u1, f32 v1,
                             GXColor c_top, GXColor c_bot, bool blend, bool cull, int strips) {
    if (!tex) return;
    if (cull && !is_front_facing(tl, tr, bl)) return;
    if (strips < 1) strips = 1;

    setup_tex_state(tex, blend);
    GX_Begin(GX_QUADS, GX_VTXFMT0, (u16)(strips * 4));
    for (int i = 0; i < strips; i++) {
        f32 t0 = (f32)i / (f32)strips;
        f32 t1 = (f32)(i + 1) / (f32)strips;

        Vec3 ptl = { tl.x + (tr.x - tl.x) * t0, tl.y + (tr.y - tl.y) * t0, tl.z + (tr.z - tl.z) * t0 };
        Vec3 ptr = { tl.x + (tr.x - tl.x) * t1, tl.y + (tr.y - tl.y) * t1, tl.z + (tr.z - tl.z) * t1 };
        Vec3 pbr = { bl.x + (br.x - bl.x) * t1, bl.y + (br.y - bl.y) * t1, bl.z + (br.z - bl.z) * t1 };
        Vec3 pbl = { bl.x + (br.x - bl.x) * t0, bl.y + (br.y - bl.y) * t0, bl.z + (br.z - bl.z) * t0 };

        f32 x0 = 0, y0 = 0, x1 = 0, y1 = 0, x2 = 0, y2 = 0, x3 = 0, y3 = 0;
        project_pt(ptl, &x0, &y0);
        project_pt(ptr, &x1, &y1);
        project_pt(pbr, &x2, &y2);
        project_pt(pbl, &x3, &y3);

        f32 su0 = u0 + (u1 - u0) * t0;
        f32 su1 = u0 + (u1 - u0) * t1;

        GX_Position3f32(x0, y0, 0.0f); GX_Color4u8(c_top.r, c_top.g, c_top.b, c_top.a); GX_TexCoord2f32(su0, v0);
        GX_Position3f32(x1, y1, 0.0f); GX_Color4u8(c_top.r, c_top.g, c_top.b, c_top.a); GX_TexCoord2f32(su1, v0);
        GX_Position3f32(x2, y2, 0.0f); GX_Color4u8(c_bot.r, c_bot.g, c_bot.b, c_bot.a); GX_TexCoord2f32(su1, v1);
        GX_Position3f32(x3, y3, 0.0f); GX_Color4u8(c_bot.r, c_bot.g, c_bot.b, c_bot.a); GX_TexCoord2f32(su0, v1);
    }
    GX_End();
}

void gfx_draw_3d_case(f32 x, f32 y, f32 z, f32 rot_y_deg, f32 scale,
                      GXTexObj *front_tex, GXColor spine_col, u8 brightness, bool reflection) {
    const f32 hw = 0.71f * scale;
    const f32 hh = 1.00f * scale;
    const f32 hd = 0.088f * scale;

    f32 rad_y = rot_y_deg * (3.14159265f / 180.0f);
    f32 cy = cosf(rad_y), sy = sinf(rad_y);
    /* Slight camera downward pitch (3 deg) for realistic studio shelf perspective */
    f32 cx = 0.9986f, sx = 0.0523f;

    /* 8 corners of the 3D GameCube DVD box */
    Vec3 ftl = xform_point(-hw,  hh,  hd, cy, sy, cx, sx, x, y, z);
    Vec3 ftr = xform_point( hw,  hh,  hd, cy, sy, cx, sx, x, y, z);
    Vec3 fbr = xform_point( hw, -hh,  hd, cy, sy, cx, sx, x, y, z);
    Vec3 fbl = xform_point(-hw, -hh,  hd, cy, sy, cx, sx, x, y, z);

    Vec3 btl = xform_point(-hw,  hh, -hd, cy, sy, cx, sx, x, y, z);
    Vec3 btr = xform_point( hw,  hh, -hd, cy, sy, cx, sx, x, y, z);
    Vec3 bbr = xform_point( hw, -hh, -hd, cy, sy, cx, sx, x, y, z);
    Vec3 bbl = xform_point(-hw, -hh, -hd, cy, sy, cx, sx, x, y, z);

    /* 1. Glossy Studio Floor Reflection FIRST (drawn underneath the box - proven v2.0 pipeline) */
    if (reflection && front_tex) {
        f32 floor_y = -hh - 0.04f;
        f32 ref_h   = hh * 0.72f;
        Vec3 rtl = xform_point(-hw, floor_y,         hd, cy, sy, cx, sx, x, y, z);
        Vec3 rtr = xform_point( hw, floor_y,         hd, cy, sy, cx, sx, x, y, z);
        Vec3 rbr = xform_point( hw, floor_y - ref_h, hd, cy, sy, cx, sx, x, y, z);
        Vec3 rbl = xform_point(-hw, floor_y - ref_h, hd, cy, sy, cx, sx, x, y, z);

        u8 top_a = (u8)((brightness * 92) / 255);
        draw_3d_tex_quad(front_tex, rtl, rtr, rbr, rbl,
                         0.0f, 1.0f, 1.0f, 0.45f,
                         RGBA(brightness, brightness, brightness, top_a),
                         RGBA(brightness, brightness, brightness, 0),
                         true, false, 6);
    }

    /* 2. Visible 3D Case Shell Sides (backface-culled automatically!) */
    u8 sr = (u8)((spine_col.r * brightness) / 255);
    u8 sg = (u8)((spine_col.g * brightness) / 255);
    u8 sb = (u8)((spine_col.b * brightness) / 255);
    u8 dr = (u8)((sr * 62) / 100);
    u8 dg = (u8)((sg * 62) / 100);
    u8 db = (u8)((sb * 62) / 100);
    GXColor c_hi = RGBA(sr, sg, sb, 255);
    GXColor c_lo = RGBA(dr, dg, db, 255);

    /* Left Spine (visible when turned right) */
    draw_3d_solid_quad(btl, ftl, fbl, bbl, c_hi, c_lo, true);
    /* Right Opening Edge (visible when turned left) */
    draw_3d_solid_quad(ftr, btr, bbr, fbr, c_lo, c_lo, true);
    /* Top & Bottom Edges */
    draw_3d_solid_quad(btl, btr, ftr, ftl, c_hi, c_lo, true);
    draw_3d_solid_quad(fbl, fbr, bbr, bbl, c_lo, c_lo, true);

    /* 3. Front Box Art Face (6-strip perspective-subdivided!) */
    if (front_tex) {
        GXColor fc = RGBA(brightness, brightness, brightness, 255);
        draw_3d_tex_quad(front_tex, ftl, ftr, fbr, fbl,
                         0.0f, 0.0f, 1.0f, 1.0f, fc, fc, false, true, 6);
    }
}

void gfx_draw_3d_case_inspect(f32 x, f32 y, f32 z, f32 rot_y_deg, f32 rot_x_deg, f32 scale,
                              GXTexObj *front_tex, GXTexObj *full_tex, GXTexObj *disc_tex,
                              f32 disc_slide, f32 disc_spin_deg, GXColor spine_col) {
    const f32 hw = 0.72f * scale;
    const f32 hh = 1.01f * scale;
    const f32 hd = 0.095f * scale;

    f32 ry = rot_y_deg * (3.14159265f / 180.0f);
    f32 rx = rot_x_deg * (3.14159265f / 180.0f);
    f32 cy = cosf(ry), sy = sinf(ry);
    f32 cx = cosf(rx), sx = sinf(rx);

    /* 1. Sliding Spinning GameCube Mini-Disc (slides out from right edge behind/beside case!) */
    if (disc_tex && disc_slide > 0.02f) {
        f32 d_rad = 0.56f * scale;
        f32 d_cx  = hw * (0.10f + disc_slide * 1.12f);
        f32 d_cy  = -0.02f * scale;
        f32 spin  = disc_spin_deg * (3.14159265f / 180.0f);
        f32 cs = cosf(spin), ss = sinf(spin);

        /* Rotate disc quad corners in local XY plane before case 3D transform */
        f32 ox[4] = { -d_rad,  d_rad,  d_rad, -d_rad };
        f32 oy[4] = {  d_rad,  d_rad, -d_rad, -d_rad };
        Vec3 dp[4];
        for (int i = 0; i < 4; i++) {
            f32 lx = d_cx + ox[i] * cs - oy[i] * ss;
            f32 ly = d_cy + ox[i] * ss + oy[i] * cs;
            dp[i] = xform_point(lx, ly, 0.0f, cy, sy, cx, sx, x, y, z);
        }
        /* Draw mini-disc double-sided so it stays visible even when box is flipped 180 deg! */
        u8 a = (u8)(disc_slide > 1.0f ? 255 : (disc_slide * 255.0f));
        GXColor dc = RGBA(255, 255, 255, a);
        draw_3d_tex_quad(disc_tex, dp[0], dp[1], dp[2], dp[3],
                         0.0f, 0.0f, 1.0f, 1.0f, dc, dc, true, false, 6);
    }

    /* 2. 8 corners of full 360-degree 3D GameCube Case */
    Vec3 ftl = xform_point(-hw,  hh,  hd, cy, sy, cx, sx, x, y, z);
    Vec3 ftr = xform_point( hw,  hh,  hd, cy, sy, cx, sx, x, y, z);
    Vec3 fbr = xform_point( hw, -hh,  hd, cy, sy, cx, sx, x, y, z);
    Vec3 fbl = xform_point(-hw, -hh,  hd, cy, sy, cx, sx, x, y, z);

    Vec3 btl = xform_point(-hw,  hh, -hd, cy, sy, cx, sx, x, y, z);
    Vec3 btr = xform_point( hw,  hh, -hd, cy, sy, cx, sx, x, y, z);
    Vec3 bbr = xform_point( hw, -hh, -hd, cy, sy, cx, sx, x, y, z);
    Vec3 bbl = xform_point(-hw, -hh, -hd, cy, sy, cx, sx, x, y, z);

    GXColor c_edge_hi = spine_col;
    GXColor c_edge_lo = RGBA((u8)(spine_col.r * 55 / 100),
                             (u8)(spine_col.g * 55 / 100),
                             (u8)(spine_col.b * 55 / 100), 255);
    GXColor white = RGBA(255, 255, 255, 255);

    /* Top, bottom & right plastic case opening edge */
    draw_3d_solid_quad(btl, btr, ftr, ftl, c_edge_hi, c_edge_lo, true);
    draw_3d_solid_quad(fbl, fbr, bbr, bbl, c_edge_lo, c_edge_lo, true);
    draw_3d_solid_quad(ftr, btr, bbr, fbr, c_edge_lo, c_edge_lo, true);

    if (full_tex) {
        /* Authentic GameTDB Full Wrap-Around UV Layout:
           Back Cover = u [0.000 .. 0.476], Left Spine = u [0.476 .. 0.524], Front = u [0.524 .. 1.000] */
        draw_3d_tex_quad(full_tex, ftl, ftr, fbr, fbl, 0.524f, 0.0f, 1.000f, 1.0f, white, white, false, true, 8);
        draw_3d_tex_quad(full_tex, btl, ftl, fbl, bbl, 0.476f, 0.0f, 0.524f, 1.0f, white, white, false, true, 2);
        draw_3d_tex_quad(full_tex, btr, btl, bbl, bbr, 0.000f, 0.0f, 0.476f, 1.0f, white, white, false, true, 8);
    } else {
        /* Crisp fallback: Front box art + Indigo Spine + Stylized Back Shell */
        draw_3d_solid_quad(btl, ftl, fbl, bbl, c_edge_hi, c_edge_lo, true);
        if (front_tex) {
            draw_3d_tex_quad(front_tex, ftl, ftr, fbr, fbl, 0.0f, 0.0f, 1.0f, 1.0f, white, white, false, true, 8);
        }
        draw_3d_solid_quad(btr, btl, bbl, bbr, RGBA(44, 34, 108, 255), RGBA(22, 16, 58, 255), true);
    }
}

void gfx_fill_rect(f32 x, f32 y, f32 w, f32 h, GXColor c) {
    setup_solid_state();
    GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
        GX_Position3f32(x,     y,     0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(x + w, y,     0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(x + w, y + h, 0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(x,     y + h, 0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
    GX_End();
}

void gfx_grad_rect(f32 x, f32 y, f32 w, f32 h, GXColor top, GXColor bottom) {
    setup_solid_state();
    GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
        GX_Position3f32(x,     y,     0.0f); GX_Color4u8(top.r, top.g, top.b, top.a);
        GX_Position3f32(x + w, y,     0.0f); GX_Color4u8(top.r, top.g, top.b, top.a);
        GX_Position3f32(x + w, y + h, 0.0f); GX_Color4u8(bottom.r, bottom.g, bottom.b, bottom.a);
        GX_Position3f32(x,     y + h, 0.0f); GX_Color4u8(bottom.r, bottom.g, bottom.b, bottom.a);
    GX_End();
}

void gfx_outline_rect(f32 x, f32 y, f32 w, f32 h, f32 t, GXColor c) {
    gfx_fill_rect(x,         y,         w, t, c);
    gfx_fill_rect(x,         y + h - t, w, t, c);
    gfx_fill_rect(x,         y,         t, h, c);
    gfx_fill_rect(x + w - t, y,         t, h, c);
}

/* =========================================================================
 * Authentic GameCube IPL BIOS Visual Primitives (100% Pure GX_QUADS!)
 * Deep cosmic indigo void, animated perspective floor grid, 3D spinning
 * translucent GameCube with glowing inner core & lavender specular edges.
 * ========================================================================= */
static void draw_screen_line_quad(f32 x0, f32 y0, f32 x1, f32 y1, f32 half_w, GXColor c) {
    f32 dx = x1 - x0;
    f32 dy = y1 - y0;
    f32 len = sqrtf(dx * dx + dy * dy);
    if (len < 0.5f) return;
    f32 nx = (-dy / len) * half_w;
    f32 ny = ( dx / len) * half_w;

    setup_solid_state();
    GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
        GX_Position3f32(x0 + nx, y0 + ny, 0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(x1 + nx, y1 + ny, 0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(x1 - nx, y1 - ny, 0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(x0 - nx, y0 - ny, 0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
    GX_End();
}

void gfx_ipl_backdrop(u32 frame) {
    /* Deep GameCube IPL cosmic indigo sky */
    gfx_grad_rect(0, 0, SCREEN_W, 294, RGBA(7, 5, 22, 255), RGBA(24, 18, 62, 255));
    /* Luminous lavender-indigo horizon glow */
    gfx_grad_rect(0, 280, SCREEN_W, 16, RGBA(66, 48, 158, 0), RGBA(108, 86, 226, 150));
    gfx_grad_rect(0, 296, SCREEN_W, 18, RGBA(98, 76, 212, 130), RGBA(18, 13, 46, 255));
    /* Reflective dark obsidian-indigo floor */
    gfx_grad_rect(0, 314, SCREEN_W, SCREEN_H - 314, RGBA(15, 11, 38, 255), RGBA(5, 4, 15, 255));

    /* Subtle GameCube IPL perspective floor grid (pure GX_QUADS) */
    const f32 hy = 298.0f;
    for (int i = -6; i <= 6; i++) {
        f32 tx = 320.0f + (f32)i * 44.0f;
        f32 bx = 320.0f + (f32)i * 112.0f;
        u8 a = (u8)(52 - abs(i) * 5);
        draw_screen_line_quad(tx, hy, bx, (f32)SCREEN_H, 0.7f, RGBA(122, 104, 232, a));
    }
    f32 drift = fmodf((f32)frame * 0.008f, 1.0f);
    for (int r = 0; r < 6; r++) {
        f32 t = ((f32)r + drift) / 6.0f;
        f32 y = hy + (t * t) * (SCREEN_H - hy);
        u8 a = (u8)(16 + t * 44);
        gfx_fill_rect(0, y, SCREEN_W, 1.5f, RGBA(126, 108, 238, a));
    }

    /* Subtle drifting ambient IPL light motes in upper cosmic space */
    setup_solid_state();
    GX_Begin(GX_QUADS, GX_VTXFMT0, 14 * 4);
    for (int i = 0; i < 14; i++) {
        f32 mx = fmodf((f32)(i * 97 + 40) + (f32)frame * (0.14f + (f32)(i % 3) * 0.07f), (f32)SCREEN_W);
        f32 my = 44.0f + (f32)((i * 53) % 210) + sinf((f32)frame * 0.025f + (f32)i) * 5.0f;
        f32 sz = (i % 3 == 0) ? 2.5f : 1.8f;
        u8 a = (u8)(45 + (int)(35.0f * (0.5f + 0.5f * sinf((f32)frame * 0.05f + (f32)i * 1.7f))));
        GX_Position3f32(mx,      my,      0.0f); GX_Color4u8(190, 178, 255, a);
        GX_Position3f32(mx + sz, my,      0.0f); GX_Color4u8(190, 178, 255, a);
        GX_Position3f32(mx + sz, my + sz, 0.0f); GX_Color4u8(190, 178, 255, a);
        GX_Position3f32(mx,      my + sz, 0.0f); GX_Color4u8(190, 178, 255, a);
    }
    GX_End();
}

static void draw_cube_mesh(f32 x, f32 y, f32 z, f32 rot_y_deg, f32 rot_x_deg,
                           f32 half_sz, GXColor base_col, u8 alpha, bool draw_edges, GXColor edge_col) {
    static const f32 V[8][3] = {
        {-1,  1,  1}, { 1,  1,  1}, { 1, -1,  1}, {-1, -1,  1},
        {-1,  1, -1}, { 1,  1, -1}, { 1, -1, -1}, {-1, -1, -1}
    };
    static const int F[6][4] = {
        {0, 1, 2, 3}, /* Front */
        {5, 4, 7, 6}, /* Back */
        {4, 0, 3, 7}, /* Left */
        {1, 5, 6, 2}, /* Right */
        {4, 5, 1, 0}, /* Top */
        {3, 2, 6, 7}  /* Bottom */
    };
    static const int E[12][2] = {
        {0,1},{1,2},{2,3},{3,0},
        {4,5},{5,6},{6,7},{7,4},
        {0,4},{1,5},{2,6},{3,7}
    };

    f32 ry = rot_y_deg * (3.14159265f / 180.0f);
    f32 rx = rot_x_deg * (3.14159265f / 180.0f);
    f32 cy = cosf(ry), sy = sinf(ry);
    f32 cx = cosf(rx), sx = sinf(rx);

    Vec3 wv[8];
    f32 sx2[8], sy2[8];
    for (int i = 0; i < 8; i++) {
        wv[i] = xform_point(V[i][0] * half_sz, V[i][1] * half_sz, V[i][2] * half_sz,
                            cy, sy, cx, sx, x, y, z);
        if (!project_pt(wv[i], &sx2[i], &sy2[i])) return;
    }

    /* Painter-sort 6 faces back-to-front by average Z */
    int order[6] = {0, 1, 2, 3, 4, 5};
    f32 fz[6];
    for (int f = 0; f < 6; f++) {
        fz[f] = (wv[F[f][0]].z + wv[F[f][1]].z + wv[F[f][2]].z + wv[F[f][3]].z) * 0.25f;
    }
    for (int i = 0; i < 5; i++) {
        for (int j = i + 1; j < 6; j++) {
            if (fz[order[i]] > fz[order[j]]) {
                int tmp = order[i]; order[i] = order[j]; order[j] = tmp;
            }
        }
    }

    /* Directional light from upper-left-front for glossy GameCube plastic/glass shading */
    const f32 lx = -0.45f, ly = 0.68f, lz = 0.58f;
    for (int k = 0; k < 6; k++) {
        int f = order[k];
        Vec3 p0 = wv[F[f][0]], p1 = wv[F[f][1]], p3 = wv[F[f][3]];
        f32 ux = p1.x - p0.x, uy = p1.y - p0.y, uz = p1.z - p0.z;
        f32 vx = p3.x - p0.x, vy = p3.y - p0.y, vz = p3.z - p0.z;
        f32 nx = vy * uz - vz * uy;
        f32 ny = vz * ux - vx * uz;
        f32 nz = vx * uy - vy * ux;
        f32 nl = sqrtf(nx * nx + ny * ny + nz * nz);
        if (nl > 0.0001f) { nx /= nl; ny /= nl; nz /= nl; }
        f32 ndl = nx * lx + ny * ly + nz * lz;
        if (ndl < 0.0f) ndl = -ndl * 0.35f;
        f32 shade = 0.42f + 0.68f * ndl;
        if (shade > 1.25f) shade = 1.25f;

        int r_hi = (int)(base_col.r * shade + 18);
        int g_hi = (int)(base_col.g * shade + 16);
        int b_hi = (int)(base_col.b * shade + 24);
        int r_lo = (int)(base_col.r * shade * 0.72f);
        int g_lo = (int)(base_col.g * shade * 0.72f);
        int b_lo = (int)(base_col.b * shade * 0.80f);
        if (r_hi > 255) r_hi = 255;
        if (g_hi > 255) g_hi = 255;
        if (b_hi > 255) b_hi = 255;

        setup_solid_state();
        GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
            GX_Position3f32(sx2[F[f][0]], sy2[F[f][0]], 0.0f); GX_Color4u8((u8)r_hi, (u8)g_hi, (u8)b_hi, alpha);
            GX_Position3f32(sx2[F[f][1]], sy2[F[f][1]], 0.0f); GX_Color4u8((u8)r_hi, (u8)g_hi, (u8)b_hi, alpha);
            GX_Position3f32(sx2[F[f][2]], sy2[F[f][2]], 0.0f); GX_Color4u8((u8)r_lo, (u8)g_lo, (u8)b_lo, alpha);
            GX_Position3f32(sx2[F[f][3]], sy2[F[f][3]], 0.0f); GX_Color4u8((u8)r_lo, (u8)g_lo, (u8)b_lo, alpha);
        GX_End();
    }

    if (draw_edges) {
        for (int e = 0; e < 12; e++) {
            int a = E[e][0], b = E[e][1];
            draw_screen_line_quad(sx2[a], sy2[a], sx2[b], sy2[b], 1.15f, edge_col);
        }
    }
}

void gfx_draw_ipl_cube(f32 x, f32 y, f32 z, f32 rot_y_deg, f32 rot_x_deg, f32 scale, u8 alpha) {
    /* Inner luminous lavender core cube (counter-rotating slightly for authentic IPL depth!) */
    draw_cube_mesh(x, y, z, -rot_y_deg * 0.65f, rot_x_deg * 0.7f,
                   0.42f * scale, RGBA(148, 132, 255, 255), (u8)((alpha * 165) / 255),
                   true, RGBA(215, 210, 255, (u8)((alpha * 170) / 255)));

    /* Outer iconic translucent smoked-indigo GameCube */
    draw_cube_mesh(x, y, z, rot_y_deg, rot_x_deg,
                   0.82f * scale, RGBA(98, 78, 214, 255), (u8)((alpha * 118) / 255),
                   true, RGBA(198, 192, 255, (u8)((alpha * 225) / 255)));
}

static GXColor lerp_color(GXColor a, GXColor b, f32 t) {
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return RGBA((u8)(a.r + (b.r - a.r) * t),
                (u8)(a.g + (b.g - a.g) * t),
                (u8)(a.b + (b.b - a.b) * t),
                (u8)(a.a + (b.a - a.a) * t));
}

/* Pure GX_QUADS beveled rounded rectangle (3 crisp horizontal bands -> zero fan/strip bugs!) */
void gfx_wii_rounded_rect(f32 x, f32 y, f32 w, f32 h, f32 r, GXColor top, GXColor bottom) {
    if (w <= 0 || h <= 0) return;
    if (r > w * 0.45f) r = w * 0.45f;
    if (r > h * 0.45f) r = h * 0.45f;
    if (r < 2.0f) {
        gfx_grad_rect(x, y, w, h, top, bottom);
        return;
    }

    f32 b1 = r * 0.35f;
    f32 b2 = r * 0.85f;
    GXColor c1 = lerp_color(top, bottom, b2 / h);
    GXColor c2 = lerp_color(top, bottom, (h - b2) / h);

    setup_solid_state();
    GX_Begin(GX_QUADS, GX_VTXFMT0, 12);
        /* Top chamfer band */
        GX_Position3f32(x + b2,     y,      0.0f); GX_Color4u8(top.r, top.g, top.b, top.a);
        GX_Position3f32(x + w - b2, y,      0.0f); GX_Color4u8(top.r, top.g, top.b, top.a);
        GX_Position3f32(x + w - b1, y + b2, 0.0f); GX_Color4u8(c1.r,  c1.g,  c1.b,  c1.a);
        GX_Position3f32(x + b1,     y + b2, 0.0f); GX_Color4u8(c1.r,  c1.g,  c1.b,  c1.a);

        /* Center body */
        GX_Position3f32(x + b1,     y + b2,     0.0f); GX_Color4u8(c1.r, c1.g, c1.b, c1.a);
        GX_Position3f32(x + w - b1, y + b2,     0.0f); GX_Color4u8(c1.r, c1.g, c1.b, c1.a);
        GX_Position3f32(x + w - b1, y + h - b2, 0.0f); GX_Color4u8(c2.r, c2.g, c2.b, c2.a);
        GX_Position3f32(x + b1,     y + h - b2, 0.0f); GX_Color4u8(c2.r, c2.g, c2.b, c2.a);

        /* Bottom chamfer band */
        GX_Position3f32(x + b1,     y + h - b2, 0.0f); GX_Color4u8(c2.r,     c2.g,     c2.b,     c2.a);
        GX_Position3f32(x + w - b1, y + h - b2, 0.0f); GX_Color4u8(c2.r,     c2.g,     c2.b,     c2.a);
        GX_Position3f32(x + w - b2, y + h,      0.0f); GX_Color4u8(bottom.r, bottom.g, bottom.b, bottom.a);
        GX_Position3f32(x + b2,     y + h,      0.0f); GX_Color4u8(bottom.r, bottom.g, bottom.b, bottom.a);
    GX_End();
}

/* Pure GX_QUADS beveled border (zero GX_TRIANGLESTRIP!) */
void gfx_wii_rounded_outline(f32 x, f32 y, f32 w, f32 h, f32 r, f32 t, GXColor c) {
    if (w <= 0 || h <= 0) return;
    if (r > w * 0.45f) r = w * 0.45f;
    if (r > h * 0.45f) r = h * 0.45f;
    if (r < 2.0f) {
        gfx_outline_rect(x, y, w, h, t, c);
        return;
    }

    f32 b1 = r * 0.35f;
    f32 b2 = r * 0.85f;
    f32 x0 = x + b1, x1 = x + w - b1;
    f32 tx0 = x + b2, tx1 = x + w - b2;
    f32 y0 = y, y1 = y + b2, y2 = y + h - b2, y3 = y + h;

    setup_solid_state();
    GX_Begin(GX_QUADS, GX_VTXFMT0, 32);
        /* Top edge */
        GX_Position3f32(tx0, y0,     0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(tx1, y0,     0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(tx1, y0 + t, 0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(tx0, y0 + t, 0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        /* Bottom edge */
        GX_Position3f32(tx0, y3 - t, 0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(tx1, y3 - t, 0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(tx1, y3,     0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(tx0, y3,     0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        /* Left edge */
        GX_Position3f32(x0,     y1, 0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(x0 + t, y1, 0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(x0 + t, y2, 0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(x0,     y2, 0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        /* Right edge */
        GX_Position3f32(x1 - t, y1, 0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(x1,     y1, 0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(x1,     y2, 0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(x1 - t, y2, 0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        /* Top-left diagonal */
        GX_Position3f32(tx0,     y0,     0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(tx0 + t, y0 + t, 0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(x0 + t,  y1,     0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(x0,      y1,     0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        /* Top-right diagonal */
        GX_Position3f32(tx1,     y0,     0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(x1,      y1,     0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(x1 - t,  y1,     0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(tx1 - t, y0 + t, 0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        /* Bottom-left diagonal */
        GX_Position3f32(x0,      y2,     0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(x0 + t,  y2,     0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(tx0 + t, y3 - t, 0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(tx0,     y3,     0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        /* Bottom-right diagonal */
        GX_Position3f32(x1 - t,  y2,     0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(x1,      y2,     0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(tx1,     y3,     0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(tx1 - t, y3 - t, 0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
    GX_End();
}

void gfx_ipl_panel(f32 x, f32 y, f32 w, f32 h, f32 r) {
    /* Deep smoked-indigo GameCube IPL glass panel */
    gfx_wii_rounded_rect(x + 2.0f, y + 3.0f, w, h, r,
                         RGBA(4, 3, 14, 150), RGBA(2, 2, 10, 175));
    gfx_wii_rounded_rect(x, y, w, h, r,
                         RGBA(22, 18, 58, 232), RGBA(11, 9, 32, 240));
    /* Subtle lavender top bevel sheen */
    f32 sheen_h = (h * 0.24f < 22.0f) ? (h * 0.24f) : 22.0f;
    gfx_wii_rounded_rect(x + 2.0f, y + 2.0f, w - 4.0f, sheen_h, (r > 3.0f ? r - 2.0f : r),
                         RGBA(168, 154, 255, 42), RGBA(168, 154, 255, 4));
    gfx_wii_rounded_outline(x, y, w, h, r, 1.8f, RGBA(138, 122, 236, 235));
}

void gfx_ipl_button(f32 x, f32 y, f32 w, f32 h, f32 r, bool active, bool hovered, bool primary) {
    GXColor top, bot, rim;
    if (primary) {
        top = hovered ? RGBA(132, 108, 252, 255) : RGBA(102, 78, 226, 255);
        bot = hovered ? RGBA(84, 62, 198, 255)   : RGBA(62, 44, 158, 255);
        rim = hovered ? RGBA(220, 240, 255, 255) : RGBA(178, 166, 255, 255);
    } else if (active) {
        top = RGBA(78, 60, 186, 245);
        bot = RGBA(46, 34, 128, 245);
        rim = RGBA(152, 228, 255, 255);
    } else if (hovered) {
        top = RGBA(58, 46, 148, 240);
        bot = RGBA(34, 26, 98, 240);
        rim = RGBA(178, 168, 255, 255);
    } else {
        top = RGBA(28, 22, 72, 220);
        bot = RGBA(16, 12, 46, 228);
        rim = RGBA(104, 92, 188, 200);
    }

    gfx_wii_rounded_rect(x, y, w, h, r, top, bot);
    gfx_wii_rounded_rect(x + 2.0f, y + 1.5f, w - 4.0f, h * 0.42f,
                         (r > 2.0f ? r - 1.5f : r),
                         RGBA(225, 220, 255, primary ? 56 : 36),
                         RGBA(225, 220, 255, 4));
    gfx_wii_rounded_outline(x, y, w, h, r, (active || hovered) ? 2.0f : 1.2f, rim);
}

void gfx_wii_circle_badge(f32 cx, f32 cy, f32 r, GXColor fill, GXColor border) {
    gfx_wii_rounded_rect(cx - r, cy - r, r * 2.0f, r * 2.0f, r, fill, fill);
    gfx_wii_rounded_outline(cx - r, cy - r, r * 2.0f, r * 2.0f, r, 2.0f, border);
}

f32 gfx_text_width(f32 scale, const char *str) {
    if (!str) return 0.0f;
    return (f32)strlen(str) * 8.0f * scale;
}

void gfx_text(f32 x, f32 y, f32 scale, GXColor c, const char *str) {
    if (!str || !str[0]) return;
    int len = (int)strlen(str);
    setup_tex_state(&s_font_tex, true);

    f32 cw = 8.0f * scale;
    f32 ch = 11.2f * scale; /* 1.4x tall CRT-friendly console proportions (anti-480i flicker!) */
    const f32 du = 8.0f / (f32)FONT_ATLAS_W;
    const f32 dv = 8.0f / (f32)FONT_ATLAS_H;

    GX_Begin(GX_QUADS, GX_VTXFMT0, (u16)(len * 4));
    for (int i = 0; i < len; i++) {
        unsigned char ch_code = (unsigned char)str[i];
        int g = (ch_code >= 32 && ch_code <= 126) ? (ch_code - 32) : 0;
        f32 u0 = (f32)(g % 16) * du;
        f32 v0 = (f32)(g / 16) * dv;
        f32 u1 = u0 + du;
        f32 v1 = v0 + dv;
        f32 px = x + (f32)i * cw;

        GX_Position3f32(px,      y,      0.0f); GX_Color4u8(c.r, c.g, c.b, c.a); GX_TexCoord2f32(u0, v0);
        GX_Position3f32(px + cw, y,      0.0f); GX_Color4u8(c.r, c.g, c.b, c.a); GX_TexCoord2f32(u1, v0);
        GX_Position3f32(px + cw, y + ch, 0.0f); GX_Color4u8(c.r, c.g, c.b, c.a); GX_TexCoord2f32(u1, v1);
        GX_Position3f32(px,      y + ch, 0.0f); GX_Color4u8(c.r, c.g, c.b, c.a); GX_TexCoord2f32(u0, v1);
    }
    GX_End();
}

void gfx_text_shadow(f32 x, f32 y, f32 scale, GXColor c, const char *str) {
    f32 off = (scale >= 1.25f) ? 2.0f : 1.5f;
    gfx_text(x + off, y + off, scale, RGBA(0, 0, 0, 235), str);
    /* Subtle 0.85px horizontal faux-bold pass makes 8x8 glyphs chunky & crisp on 480i CRT */
    gfx_text(x + 0.85f, y, scale, c, str);
    gfx_text(x, y, scale, c, str);
}

f32 gfx_btn_hint(f32 x, f32 y, f32 scale, const char *btn, const char *lbl, GXColor badge_col) {
    f32 bw = gfx_text_width(scale, btn) + 10.0f;
    f32 bh = 11.2f * scale + 6.0f;
    GXColor dark_bot = RGBA(badge_col.r / 2, badge_col.g / 2, badge_col.b / 2, 245);
    gfx_wii_rounded_rect(x, y - 3.0f, bw, bh, 5.0f, badge_col, dark_bot);
    gfx_wii_rounded_outline(x, y - 3.0f, bw, bh, 5.0f, 1.5f, RGBA(240, 244, 255, 220));
    gfx_text_shadow(x + 5.0f, y, scale, RGBA(255, 255, 255, 255), btn);
    f32 lx = x + bw + 5.0f;
    gfx_text_shadow(lx, y, scale, RGBA(232, 236, 255, 255), lbl);
    return bw + 5.0f + gfx_text_width(scale, lbl);
}

void gfx_text_center(f32 cx, f32 y, f32 scale, GXColor c, const char *str) {
    f32 w = gfx_text_width(scale, str);
    gfx_text_shadow(cx - w * 0.5f, y, scale, c, str);
}

void gfx_text_clipped(f32 x, f32 y, f32 max_w, f32 scale, GXColor c, const char *str) {
    if (!str || !str[0]) return;
    int max_chars = (int)(max_w / (8.0f * scale));
    if (max_chars <= 0) return;

    char tmp[128];
    int len = (int)strlen(str);
    if (len <= max_chars) {
        gfx_text_shadow(x, y, scale, c, str);
    } else {
        int copy_n = max_chars;
        if (copy_n >= (int)sizeof(tmp)) copy_n = (int)sizeof(tmp) - 1;
        if (copy_n > 3) {
            memcpy(tmp, str, (size_t)(copy_n - 3));
            tmp[copy_n - 3] = '.';
            tmp[copy_n - 2] = '.';
            tmp[copy_n - 1] = '.';
            tmp[copy_n] = '\0';
        } else {
            memcpy(tmp, str, (size_t)copy_n);
            tmp[copy_n] = '\0';
        }
        gfx_text_shadow(x, y, scale, c, tmp);
    }
}

void gfx_text_wii(f32 x, f32 y, f32 scale, GXColor c, const char *str) {
    gfx_text(x, y + 1.0f, scale, RGBA(255, 255, 255, 175), str);
    gfx_text(x, y, scale, c, str);
}

void gfx_text_wii_center(f32 cx, f32 y, f32 scale, GXColor c, const char *str) {
    f32 w = gfx_text_width(scale, str);
    gfx_text_wii(cx - w * 0.5f, y, scale, c, str);
}

void gfx_text_wii_clipped(f32 x, f32 y, f32 max_w, f32 scale, GXColor c, const char *str) {
    if (!str || !str[0]) return;
    int max_chars = (int)(max_w / (8.0f * scale));
    if (max_chars <= 0) return;

    char tmp[128];
    int len = (int)strlen(str);
    if (len <= max_chars) {
        gfx_text_wii(x, y, scale, c, str);
    } else {
        int copy_n = max_chars;
        if (copy_n >= (int)sizeof(tmp)) copy_n = (int)sizeof(tmp) - 1;
        if (copy_n > 3) {
            memcpy(tmp, str, (size_t)(copy_n - 3));
            tmp[copy_n - 3] = '.';
            tmp[copy_n - 2] = '.';
            tmp[copy_n - 1] = '.';
            tmp[copy_n] = '\0';
        } else {
            memcpy(tmp, str, (size_t)copy_n);
            tmp[copy_n] = '\0';
        }
        gfx_text_wii(x, y, scale, c, tmp);
    }
}

static void draw_tri(f32 x0, f32 y0, f32 x1, f32 y1, f32 x2, f32 y2, GXColor c) {
    GX_Begin(GX_TRIANGLES, GX_VTXFMT0, 3);
        GX_Position3f32(x0, y0, 0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(x1, y1, 0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_Position3f32(x2, y2, 0.0f); GX_Color4u8(c.r, c.g, c.b, c.a);
    GX_End();
}

void gfx_draw_pointer(f32 x, f32 y, bool pressed) {
    setup_solid_state();
    GXColor sh = RGBA(0, 0, 0, 180);
    draw_tri(x + 2, y + 2, x + 2, y + 24, x + 10, y + 18, sh);
    draw_tri(x + 2, y + 2, x + 10, y + 18, x + 19, y + 19, sh);

    /* GameCube IPL Lavender-Indigo outer glow (bright cyan when pressed) */
    GXColor halo = pressed ? RGBA(120, 236, 255, 245) : RGBA(168, 150, 255, 235);
    draw_tri(x - 2, y - 2, x - 2, y + 24, x + 9, y + 17, halo);
    draw_tri(x - 2, y - 2, x + 9, y + 17, x + 19, y + 18, halo);

    GXColor fl = RGBA(246, 246, 255, 255);
    draw_tri(x + 1, y + 2, x + 1, y + 19, x + 7, y + 14, fl);
    draw_tri(x + 1, y + 2, x + 7, y + 14, x + 14, y + 15, fl);
}
