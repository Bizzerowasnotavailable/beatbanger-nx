/* Climax video playback for the ending phase.
 *
 * Decodes .ogv (Ogg Theora) clips with FFmpeg, which devkitPro's portlibs
 * already ships: libavformat for the container, libavcodec for the Theora
 * decoder, libswscale for YUV->RGBA conversion. One clip plays at a time,
 * synced to the chart clock (song_time) so the animation lines up with the
 * end of the song instead of running on wall time.
 */
#ifndef BB_VIDEO_H
#define BB_VIDEO_H

#include <SDL2/SDL.h>

/* Open `path` (.ogv) and prepare the decoder. `renderer` is used to create
 * the streaming texture. Returns 0 on success, -1 on failure. */
int video_open(const char *path, SDL_Renderer *renderer);

/* Advance playback to time `t` (seconds from the clip start) and upload the
 * matching frame to the texture. Decodes sequentially: each call advances
 * the decode pointer as needed, so no seeking is required while the clip
 * plays forward. Returns 0 when a frame is ready, -1 when the clip has
 * ended. */
int video_set_time(double t);

/* Draw the current frame, scaled to cover the screen. */
void video_draw(SDL_Renderer *renderer, int width, int height);

/* Total clip duration in seconds, or 0 when unknown. */
double video_duration(void);

/* Whether a clip is currently open. */
int video_is_open(void);

/* Human-readable reason for the last failed video_open, or NULL when none.
 * Reset on each video_open call. */
const char *video_last_error(void);

/* Release the decoder, frames, scaler and texture. */
void video_close(void);

#endif /* BB_VIDEO_H */
