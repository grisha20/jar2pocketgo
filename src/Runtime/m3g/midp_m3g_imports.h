#ifndef MIDP_M3G_IMPORTS_H
#define MIDP_M3G_IMPORTS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Blending modes for 3D triangles */
enum {
    MIDP_3D_BLEND_REPLACE  = 0,
    MIDP_3D_BLEND_ALPHA    = 1,
    MIDP_3D_BLEND_MODULATE = 2,
    MIDP_3D_BLEND_ADD      = 3,
    MIDP_3D_BLEND_HALF     = 4,
    MIDP_3D_BLEND_SUB      = 5
};

/* Culling modes */
enum {
    MIDP_3D_CULL_BACK  = 0,
    MIDP_3D_CULL_FRONT = 1,
    MIDP_3D_CULL_NONE  = 2
};

void midp_3d_bind_target(int32_t img_handle, int32_t clear_color_flag, int32_t clear_depth_flag, uint32_t bg_argb);
void midp_3d_draw_background(int32_t img_handle, uint32_t bg_argb,
                             int32_t mode_x, int32_t mode_y,
                             int32_t crop_x, int32_t crop_y, int32_t crop_w, int32_t crop_h);
void midp_3d_set_viewport(int32_t x, int32_t y, int32_t w, int32_t h);
void midp_3d_set_camera(void *proj_q16, void *view_q16);
void midp_3d_set_light(uint32_t ambient_rgb, uint32_t dir_rgb,
                       int32_t dx_q16, int32_t dy_q16, int32_t dz_q16, int32_t enable_lighting);

void midp_3d_draw_triangles(
    void *model_q16,
    void *pos_xyz_q16, int32_t vertex_count,
    void *uv_q16,
    void *colors_argb,
    void *norms_q14,
    void *indices_u16, int32_t index_count,
    int32_t tex_img_handle,
    int32_t blend_mode,
    int32_t cull_mode,
    int32_t z_test,
    int32_t z_write);

#ifdef __cplusplus
}
#endif

#endif /* MIDP_M3G_IMPORTS_H */
