/* Minimal declaration for the vendored stb_vorbis.c (public domain, v1.25).
 * Only the file-decoding helper is used. */
#ifndef BB_STB_VORBIS_H
#define BB_STB_VORBIS_H

#ifdef __cplusplus
extern "C" {
#endif

extern int stb_vorbis_decode_filename(const char *filename, int *channels, int *sample_rate, short **output);

#ifdef __cplusplus
}
#endif

#endif
