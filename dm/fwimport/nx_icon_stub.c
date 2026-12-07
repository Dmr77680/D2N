// D2N reads no game icons with the importer: nximport_icon's JPEG step (Peanuts' nx_icon.c, with stb_image) is left out, so the library needs no image code
#include "nx_internal.h"

int nx_jpeg_to_png(const uint8_t *jpg, size_t n, const char *out_png) {
    (void)jpg; (void)n; (void)out_png;
    nx_err("icons are not read in D2N");
    return -1;
}
