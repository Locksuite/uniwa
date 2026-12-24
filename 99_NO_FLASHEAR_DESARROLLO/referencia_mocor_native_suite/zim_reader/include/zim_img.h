#ifndef ZIM_IMG_H
#define ZIM_IMG_H

#include "kiwix_types.h"

/* Decode a JPEG image from memory into a newly allocated RGB565 buffer,
 * automatically downscaling by 1x/2x/4x/8x to fit within max_w x max_h.
 * Caller must free *out_pixels with free(). */
kx_bool zim_img_decode_jpeg(const kx_u8 *data, size_t len,
                            int max_w, int max_h,
                            kx_u16 **out_pixels, int *out_w, int *out_h);

#endif /* ZIM_IMG_H */
