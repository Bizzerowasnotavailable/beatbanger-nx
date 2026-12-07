/* Song playback and hit sounds for the Switch front end.
 *
 * The engine stays platform free: this file owns SDL audio, the OGG decode and
 * the play position the chart clock runs on. */
#ifndef BB_AUDIO_H
#define BB_AUDIO_H

int audio_init(void);
int audio_load(const char *ogg_path);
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
double audio_length(void);
double audio_menu_length(void);
int audio_rate(void);
int audio_channels(void);
const char *audio_error(void);

#endif
