/*
 * app.h - the shared types and limits of Tok3DS.
 *
 * This file has no 3DS dependency, so the JSON and API code can be built
 * on a PC for a test.
 */
#ifndef TOK3DS_APP_H
#define TOK3DS_APP_H

#include <stddef.h>

#define TT_VERSION "1.1.3"

/* Where the app keeps its files on the SD card. */
#define TT_DIR       "sdmc:/3ds/tok3ds"
#define TT_CFG_PATH  TT_DIR "/config.txt"
#define TT_CACHE_DIR TT_DIR "/cache"
#define TT_SAVED_DIR TT_DIR "/saved"
#define TT_SAVED_IDX TT_DIR "/saved/index.txt"
/* Audio diagnostic log: one line per video play. */
#define TT_AUDIO_LOG TT_DIR "/audio.log"
/* Auto updater: the newest GitHub release and the downloaded CIA. */
#define TT_UPDATE_API "https://api.github.com/repos/oliverdoesshid/Tok3DS/releases/latest"
#define TT_UPDATE_PATH TT_DIR "/update.cia"
#define TT_UPDATE_MAX (32u * 1024u * 1024u)
#define TT_CA_PATH   "sdmc:/config/ssl/cacert.pem"
#define TT_API_DEFAULT "https://tikwm.com/api"
/* The paid service of the same vendor. The feed paths match. */
#define TT_API_PAID    "https://api.tikwmapi.com"

/* One list holds this many videos. A feed answer has 20 to 30. */
#define TT_MAX_VIDEOS 48
/* A caption is cut here, which is about eight lines on the screen. */
#define TT_TITLE_MAX  420
#define TT_URL_MAX    1100
#define TT_USER_MAX   48
#define TT_NAME_MAX   64
#define TT_MUSIC_MAX  96

/* One video card, as the lists show it. */
typedef struct {
	char id[32];
	char user[TT_USER_MAX];      /* the @name, without the @ */
	char name[TT_NAME_MAX];      /* the display name */
	char title[TT_TITLE_MAX];    /* the caption, on one line */
	char cover[TT_URL_MAX];      /* the cover picture */
	char play[TT_URL_MAX];       /* the MP4; empty for a photo post */
	char music[TT_MUSIC_MAX];
	int duration;                /* seconds */
	long plays;
	long likes;
	long comments;
	long shares;
} TtVideo;

typedef struct {
	TtVideo v[TT_MAX_VIDEOS];
	int n;
	char cursor[48];
	int more;
} TtFeed;

/* The address the app asks for a list. */
enum {
	TT_LIST_FEED = 0,
	TT_LIST_SEARCH,
	TT_LIST_USER
};

/* The biggest API answer the app reads. A 30 item answer is about 80 KB. */
#define TT_JSON_MAX (768u * 1024u)

/* Copy the video that is playing to the Saved list on the SD card.
 * 0 is done, 1 is already there, -1 is full, -2 is a copy error and
 * -3 is an index write error. */
int app_save_current(void);

#endif
