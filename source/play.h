/*
 * play.h - play one TikTok video on the top screen.
 *
 * The hardware H.264 decoder (MVD) does the picture. OpenDSP supplies an
 * AAC decoder, so a video with an AAC track also has sound.
 */
#ifndef TOK3DS_PLAY_H
#define TOK3DS_PLAY_H

#include <citro2d.h>

#include "app.h"
#include "image.h"

enum {
	PLAY_END = 0,     /* the video reached its end */
	PLAY_STOP = 1,    /* the user went back */
	PLAY_NEXT = 2,    /* the user asked for the next video */
	PLAY_PREV = 3,    /* the user asked for the previous one */
	PLAY_NOPLAY = -1, /* the file has no video track */
	PLAY_NOMVD = -2,  /* not a New 3DS, or the decoder did not start */
	PLAY_NOREAD = -3, /* the file could not be read */
	PLAY_TOOBIG = -4  /* a side is over 1024 pixels */
};

/* Play the file. cover may be NULL. Returns one of the codes above. */
int play_video(const char *path, const TtVideo *v, const Art *cover,
	       C3D_RenderTarget *top, C3D_RenderTarget *bot);

/* 1 when the console has the video decoder. */
int play_available(void);

#endif
