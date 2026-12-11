/*
 * audio.h - play the AAC sound track of one video.
 *
 * audio_open() starts the AAC decoder. OpenDSP itself starts at the first
 * video and stays up for the app run, so a new video loads no firmware.
 * The call returns 1 when sound is ready, 0 when the file has no AAC track,
 * and -1 when the decoder did not start. A video still plays without sound.
 */
#ifndef TOK3DS_AUDIO_H
#define TOK3DS_AUDIO_H

#include <stdint.h>

#include "mp4.h"

/* The first decode of a video, for the New 3DS sound test. */
typedef struct {
	uint32_t backend;        /* OpenDSP backend, 0 with no decoder */
	uint32_t firstResultSet; /* 1 when a first result is set */
	uint32_t firstResult;    /* Result code of the first decode */
	uint32_t rate;          /* sample rate of the first decode */
	uint32_t channels;      /* channels of the first decode */
	uint32_t errorCount;    /* decode results that failed */
} AudioDiag;

int audio_open(Mp4 *m);

/* Copy the diagnostic record of the current video. */
void audio_get_diag(AudioDiag *d);

void audio_start(void);
void audio_pump(void);
int audio_playing(void);
void audio_pause(int on);
void audio_seek(uint32_t ms);
void audio_close(void);

/* Stop OpenDSP and free its wave buffers; call this at the app exit. */
void audio_shutdown(void);

#endif
