#ifndef CAMERA_LIBCAMERA_H
#define CAMERA_LIBCAMERA_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct camera_libcamera camera_libcamera_t;

typedef enum {
    CAMERA_PIXEL_RGB888 = 0,
    CAMERA_PIXEL_BGR888 = 1
} camera_pixel_format_t;

typedef struct {
    const uint8_t * data;
    size_t data_size;
    uint32_t width;
    uint32_t height;
    uint32_t bytes_per_line;
    camera_pixel_format_t pixel_format;
    uint64_t sequence;
} camera_frame_t;

camera_libcamera_t * camera_libcamera_create(void);
void camera_libcamera_destroy(camera_libcamera_t * camera);

int camera_libcamera_open(camera_libcamera_t * camera,
                          const char * preferred_camera_id);
int camera_libcamera_open_next(camera_libcamera_t * camera);
void camera_libcamera_close(camera_libcamera_t * camera);

/* Returns 1 for a new frame, 0 when no newer frame is ready, and -1 on error. */
int camera_libcamera_read(camera_libcamera_t * camera, camera_frame_t * frame);
int camera_libcamera_trigger_focus(camera_libcamera_t * camera);
int camera_libcamera_set_focus_position(camera_libcamera_t * camera, float position);
int camera_libcamera_has_manual_focus(const camera_libcamera_t * camera);
float camera_libcamera_focus_min(const camera_libcamera_t * camera);
float camera_libcamera_focus_max(const camera_libcamera_t * camera);

void camera_frame_render_xrgb8888(const camera_frame_t * frame,
                                  uint32_t * destination,
                                  uint32_t destination_width,
                                  uint32_t destination_height);
int camera_frame_save_bmp(const camera_frame_t * frame,
                          char * saved_path, size_t saved_path_size);

const char * camera_libcamera_id(const camera_libcamera_t * camera);
const char * camera_libcamera_model(const camera_libcamera_t * camera);
const char * camera_libcamera_error(const camera_libcamera_t * camera);
uint32_t camera_libcamera_width(const camera_libcamera_t * camera);
uint32_t camera_libcamera_height(const camera_libcamera_t * camera);
int camera_libcamera_index(const camera_libcamera_t * camera);
int camera_libcamera_has_autofocus(const camera_libcamera_t * camera);

#ifdef __cplusplus
}
#endif

#endif /* CAMERA_LIBCAMERA_H */
