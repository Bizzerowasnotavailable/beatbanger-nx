/* Song playback and hit sounds for the Switch front end.
 *
 * The engine stays platform free: this file owns SDL audio, the OGG decode and
 * the play position the chart clock runs on. */
#ifndef BB_AUDIO_H
#define BB_AUDIO_H

#define BB_VOICE_CLIPS 128

enum {
    AUDIO_VOL_MASTER = 0,
    AUDIO_VOL_MUSIC,
    AUDIO_VOL_SFX,
    AUDIO_VOL_VOICE,
    AUDIO_VOL_COUNT,
};

/* Base-pack one-shots loaded from data/base/base_level/audio. */
enum {
    BB_SFX_MOVE = 0,
    BB_SFX_CONFIRM,
    BB_SFX_GAME_OVER,
    BB_SFX_LEVEL_START,
    BB_SFX_SHUTTER,
    BB_SFX_CLIMAX,
    BB_SFX_COUNT,
};

int audio_init(void);
int audio_sfx_load(int id, const char *ogg_path);
void audio_sfx_play(int id);
/* Level voice banks: load returns a slot, play starts it once. */
int audio_voice_load(const char *ogg_path);
void audio_voice_play(int slot);
void audio_voice_unload_all(void);
void audio_set_volume(int channel, int percent);
int audio_volume(int channel);
int audio_load(const char *ogg_path);
/* Background song decode: start it, poll it each frame, cancel it on exit. */
int audio_load_async(const char *ogg_path);
int audio_load_poll(void);
void audio_load_cancel(void);
int audio_menu_load(const char *ogg_path);
void audio_play(void);
void audio_menu_play(void);
void audio_stop(void);
void audio_pause(void);
void audio_resume(void);
void audio_unload(void);
void audio_hit(void);

double audio_position(void);
/* Lowpass the song while a miss is showing, so a dropped note is heard. */
void audio_set_muffled(int on);

/* Cutscene audio, mixed through the same device as the song. Begin clears the
 * queue and silences the song track; append takes interleaved S16 stereo PCM
 * at audio_rate(); end stops and clears it. */
int audio_extra_begin(void);
void audio_extra_append(const void *pcm, int bytes);
void audio_extra_end(void);
double audio_length(void);
double audio_menu_length(void);

/* One cutscene panel: every clip is decoded and mixed into a dedicated track
 * that plays once and never touches the menu or song slot. */
int audio_scene_load(const char *const *paths, int count);
void audio_scene_play(void);
void audio_scene_stop(void);
double audio_scene_length(void);
int audio_rate(void);
int audio_channels(void);
const char *audio_error(void);

#endif
