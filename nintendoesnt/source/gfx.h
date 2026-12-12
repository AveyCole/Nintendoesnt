#ifndef NCF_GFX_H
#define NCF_GFX_H

#include <gccore.h>
#include <stdbool.h>

#define SCREEN_W 640
#define SCREEN_H 480

// Generous 4:3 CRT title-safe margins (verified on real Magnavox 4:3 CRT)
#define SAFE_X 44
#define SAFE_Y 26
#define SAFE_W (SCREEN_W - SAFE_X * 2)
#define SAFE_H (SCREEN_H - SAFE_Y * 2)

#define RGBA(r, g, b, a) ((GXColor){ (u8)(r), (u8)(g), (u8)(b), (u8)(a) })

void gfx_init(void);
void gfx_begin_frame(void);
void gfx_end_frame(void);

// 2D CRT Overlay primitives
void gfx_fill_rect(f32 x, f32 y, f32 w, f32 h, GXColor c);
void gfx_grad_rect(f32 x, f32 y, f32 w, f32 h, GXColor top, GXColor bottom);
void gfx_outline_rect(f32 x, f32 y, f32 w, f32 h, f32 thickness, GXColor c);

// Authentic GameCube IPL BIOS UI primitives (dark indigo glass, spinning 3D cube, pure GX_QUADS)
void gfx_ipl_backdrop(u32 frame);
void gfx_draw_ipl_cube(f32 x, f32 y, f32 z, f32 rot_y_deg, f32 rot_x_deg, f32 scale, u8 alpha);
void gfx_wii_rounded_rect(f32 x, f32 y, f32 w, f32 h, f32 r, GXColor top, GXColor bottom);
void gfx_wii_rounded_outline(f32 x, f32 y, f32 w, f32 h, f32 r, f32 t, GXColor c);
void gfx_ipl_panel(f32 x, f32 y, f32 w, f32 h, f32 r);
void gfx_ipl_button(f32 x, f32 y, f32 w, f32 h, f32 r, bool active, bool hovered, bool primary);
void gfx_wii_circle_badge(f32 cx, f32 cy, f32 r, GXColor fill, GXColor border);

void gfx_text(f32 x, f32 y, f32 scale, GXColor c, const char *str);
void gfx_text_shadow(f32 x, f32 y, f32 scale, GXColor c, const char *str);
void gfx_text_center(f32 cx, f32 y, f32 scale, GXColor c, const char *str);
void gfx_text_clipped(f32 x, f32 y, f32 max_w, f32 scale, GXColor c, const char *str);
void gfx_text_wii(f32 x, f32 y, f32 scale, GXColor c, const char *str);
void gfx_text_wii_center(f32 cx, f32 y, f32 scale, GXColor c, const char *str);
void gfx_text_wii_clipped(f32 x, f32 y, f32 max_w, f32 scale, GXColor c, const char *str);
f32  gfx_text_width(f32 scale, const char *str);
f32  gfx_btn_hint(f32 x, f32 y, f32 scale, const char *btn, const char *lbl, GXColor badge_col);

// Crisp 60fps OG Wii Wiimote IR Pointer Cursor (white glove arrow + Wii cyan halo)
void gfx_draw_pointer(f32 x, f32 y, bool pressed);

// Guaranteed real-Wii 3D Cover Flow renderer (perspective-subdivided into proven ortho GX!)
void gfx_draw_3d_case(f32 x, f32 y, f32 z, f32 rot_y_deg, f32 scale,
                      GXTexObj *front_tex, GXColor spine_col, u8 brightness, bool reflection);

// Interactive 360-degree 3D Case Inspect (Full Back+Spine+Front wrap + sliding spinning Mini-Disc!)
void gfx_draw_3d_case_inspect(f32 x, f32 y, f32 z, f32 rot_y_deg, f32 rot_x_deg, f32 scale,
                              GXTexObj *front_tex, GXTexObj *full_tex, GXTexObj *disc_tex,
                              f32 disc_slide, f32 disc_spin_deg, GXColor spine_col);

void gfx_swizzle_i8(const u8 *src, int src_stride, int width, int height, u8 *dst);

#endif
