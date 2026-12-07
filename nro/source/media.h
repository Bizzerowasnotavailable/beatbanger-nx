/* Small media container helpers that do not need a codec. */
#ifndef BB_MEDIA_H
#define BB_MEDIA_H

/* Length in seconds of an Ogg file (Vorbis audio and/or Theora video), read
 * from the page granule positions. Returns 0 when it cannot be measured. */
double media_ogg_duration(const char *path);

#endif /* BB_MEDIA_H */
