/*
 * main.c - Tok3DS, a TikTok client for the New 3DS and New 2DS XL.
 *
 * Top screen   : the cover and the caption of the chosen video, or the video.
 * Bottom screen: the lists, the buttons and the progress.
 *
 * Controls
 *   Up / Down          move the choice
 *   ZL / ZR            move a page
 *   A                  play the chosen video
 *   Y                  keep the video on the SD card (Saved)
 *   B                  back
 *   START              quit from the home screen
 *   Touch              every button; one tap on a row plays it
 */
#include <3ds.h>
#include <citro2d.h>

#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "app.h"
#include "audio.h"
#include "image.h"
#include "job.h"
#include "net.h"
#include "play.h"
#include "tt.h"
#include "update.h"

#define TOP_W 400
#define TOP_H 240
#define BOT_W 320
#define BOT_H 240

#define ROW_H 56
#define ROWS 3
#define ROW_Y 30
#define FOOT_Y 202

#define C_BG    C2D_Color32(8, 8, 12, 255)
#define C_CARD  C2D_Color32(18, 18, 25, 255)
#define C_CARD2 C2D_Color32(28, 28, 39, 255)
#define C_TEXT  C2D_Color32(242, 242, 245, 255)
#define C_DIM   C2D_Color32(148, 148, 162, 255)
#define C_CYAN  C2D_Color32(37, 244, 238, 255)
#define C_PINK  C2D_Color32(254, 44, 85, 255)
#define C_BAR   C2D_Color32(42, 42, 55, 255)

enum {
	SC_HOME = 0,
	SC_LIST,
	SC_SAVED,
	SC_LOADING,
	SC_SETTINGS,
	SC_ACCOUNT,
	SC_MESSAGE
};

enum {
	TASK_NONE = 0,
	TASK_JSON,
	TASK_VIDEO,
	TASK_SAVE,
	TASK_COVER,
	TASK_UPDATE_CHECK,
	TASK_UPDATE_DL
};

enum {
	AFTER_NEXT = 0,
	AFTER_REPEAT,
	AFTER_BACK
};

static C3D_RenderTarget *gTop;
static C3D_RenderTarget *gBot;
static C2D_TextBuf gText;

static TtFeed gFeed;
static TtVideo gSaved[TT_MAX_VIDEOS];
static int gSavedN;
static TtVideo gPlaying;
static char gPlayingPath[300];

static int gScreen = SC_HOME;
static int gPrevScreen = SC_HOME;
static int gListKind = TT_LIST_FEED;
static char gListTitle[96] = "FOR YOU";
static char gListArg[160];
static int gSel;
static int gOff;
static int gSavedSel;
static int gSavedOff;

static Art gArt[4];     /* 0-2 rows, 3 preview */
static char gArtId[4][48];
static char gCoverFail[12][48];
static int gCoverFailN;

static int gTask = TASK_NONE;
static int gTaskPurpose;   /* 0 play, 1 save */
static char gJobCache[256];
static char gVideoPath[300];
static char gTaskErr[256];
static char gCoverJobId[48];

static char gStatus[140];
static u64 gStatusUntil;

/* Auto updater state. The check runs once at start and again from the
 * UPDATE button in Settings. */
static int gUpdChecked;
static int gUpdAvail;
static int gQuitAfterMsg;
static char gUpdVer[32];
static char gUpdUrl[TT_URL_MAX];

static void draw_frame(void);

/* The free service allows about 1 request a second and has a daily
 * counter for each network address. Its answers carry the counter when
 * it sends one. */
static u64 gBusyUntil;
static u64 gRetryAt;
static int gRetryWanted;
static int gRetryTries;
static long gLimitLeft = -1;
static long gLimitReset;
static u64 gLimitAt;
static unsigned gLimitSeq;

static char gMsgTitle[64];
static char gMsgText[512];

static char gApi[160] = TT_API_DEFAULT;
static char gKey[160];
static int gRegion;
static int gAfter = AFTER_NEXT;
static int gQuit;

static const char *kRegions[] = {
	"US", "GB", "CA", "AU", "DE", "FR", "BR", "IN", "JP", "KR", "MX", "ES", "IT"
};
#define REGION_COUNT ((int)(sizeof(kRegions) / sizeof(kRegions[0])))

/* What the player does when a video ends. */
static const char *kAfterKey[] = { "next", "repeat", "back" };
static const char *kAfter[] = { "NEXT", "REPEAT", "BACK" };
static const char *kAfterWhy[] = {
	"Next video in the list.",
	"This video again.",
	"Back to the list."
};
#define AFTER_COUNT ((int)(sizeof(kAfter) / sizeof(kAfter[0])))

static void status(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(gStatus, sizeof(gStatus), fmt, ap);
	va_end(ap);
	gStatusUntil = osGetTime() + 5000;
}

static int status_on(void)
{
	return gStatus[0] && osGetTime() < gStatusUntil;
}

static int file_ok(const char *path)
{
	struct stat st;

	return path && stat(path, &st) == 0 && st.st_size > 1024;
}

static void dirs_make(void)
{
	mkdir("sdmc:/3ds", 0777);
	mkdir(TT_DIR, 0777);
	mkdir(TT_CACHE_DIR, 0777);
	mkdir(TT_SAVED_DIR, 0777);
}

static void cfg_load(void)
{
	FILE *f = fopen(TT_CFG_PATH, "r");
	char line[220];
	int i;

	if (!f)
		return;
	while (fgets(line, sizeof(line), f)) {
		char *e = line + strlen(line);

		while (e > line && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' '))
			*--e = 0;
		if (strncmp(line, "api=", 4) == 0 && line[4]) {
			snprintf(gApi, sizeof(gApi), "%.159s", line + 4);
		} else if (strncmp(line, "key=", 4) == 0) {
			snprintf(gKey, sizeof(gKey), "%.159s", line + 4);
		} else if (strncmp(line, "region=", 7) == 0) {
			for (i = 0; i < REGION_COUNT; i++) {
				if (strcmp(line + 7, kRegions[i]) == 0) {
					gRegion = i;
					break;
				}
			}
		} else if (strncmp(line, "after=", 6) == 0) {
			for (i = 0; i < AFTER_COUNT; i++) {
				if (strcmp(line + 6, kAfterKey[i]) == 0) {
					gAfter = i;
					break;
				}
			}
		}
	}
	fclose(f);
}

static int cfg_save(void)
{
	FILE *f = fopen(TT_CFG_PATH, "w");

	if (!f)
		return -1;
	fprintf(f, "# Tok3DS settings\n");
	fprintf(f, "api=%s\n", gApi);
	fprintf(f, "key=%s\n", gKey);
	fprintf(f, "region=%s\n", kRegions[gRegion]);
	fprintf(f, "after=%s\n", kAfterKey[gAfter]);
	if (fclose(f) != 0)
		return -1;
	return 0;
}

static const char *list_name(void)
{
	if (gScreen == SC_SAVED)
		return "SAVED";
	if (gListKind == TT_LIST_SEARCH)
		return "SEARCH";
	if (gListKind == TT_LIST_USER)
		return "CREATOR";
	return "FOR YOU";
}

static TtVideo *item_at(int i)
{
	if (gScreen == SC_SAVED)
		return (i >= 0 && i < gSavedN) ? &gSaved[i] : NULL;
	return (i >= 0 && i < gFeed.n) ? &gFeed.v[i] : NULL;
}

static int list_count(void)
{
	return gScreen == SC_SAVED ? gSavedN : gFeed.n;
}

static int list_sel(void)
{
	return gScreen == SC_SAVED ? gSavedSel : gSel;
}

static int list_off(void)
{
	return gScreen == SC_SAVED ? gSavedOff : gOff;
}

static void cover_path(const TtVideo *v, char *out, size_t cap)
{
	char id[48];

	tt_file_id(v, id, sizeof(id));
	snprintf(out, cap, TT_CACHE_DIR "/c%s.jpg", id);
}

static void video_path(const TtVideo *v, char *out, size_t cap)
{
	char id[48];

	tt_file_id(v, id, sizeof(id));
	snprintf(out, cap, TT_CACHE_DIR "/v%s.mp4", id);
}

static void saved_path(const TtVideo *v, char *out, size_t cap)
{
	char id[48];

	tt_file_id(v, id, sizeof(id));
	snprintf(out, cap, TT_SAVED_DIR "/%s.mp4", id);
}

static void arts_clear(void)
{
	int i;

	for (i = 0; i < 4; i++) {
		art_clear(&gArt[i]);
		gArtId[i][0] = 0;
	}
	gCoverFailN = 0;
}

static int cover_failed(const char *id)
{
	int i;

	for (i = 0; i < gCoverFailN; i++) {
		if (strcmp(gCoverFail[i], id) == 0)
			return 1;
	}
	return 0;
}

static void cover_fail(const char *id)
{
	if (gCoverFailN < 12 && !cover_failed(id)) {
		snprintf(gCoverFail[gCoverFailN], 48, "%.47s", id);
		gCoverFailN++;
	}
}

/* The index has empty fields, so strtok is no good: it skips them. */
static int split_tabs(char *s, char **out, int max)
{
	int n = 0;
	char *p = s;

	while (n < max) {
		out[n++] = p;
		p = strchr(p, '\t');
		if (!p)
			break;
		*p++ = 0;
	}
	if (n > 0) {
		char *e = out[n - 1] + strlen(out[n - 1]);

		while (e > out[n - 1] && (e[-1] == '\n' || e[-1] == '\r'))
			*--e = 0;
	}
	return n;
}

static void saved_load(void)
{
	FILE *f = fopen(TT_SAVED_IDX, "r");
	char line[1800];

	gSavedN = 0;
	if (!f)
		return;
	while (fgets(line, sizeof(line), f) && gSavedN < TT_MAX_VIDEOS) {
		char *field[7];
		int nf = split_tabs(line, field, 7);
		TtVideo *v = &gSaved[gSavedN];

		/* the first six fields came before the cover was kept */
		if (nf < 6)
			continue;
		memset(v, 0, sizeof(*v));
		snprintf(v->id, sizeof(v->id), "%.31s", field[0]);
		snprintf(v->user, sizeof(v->user), "%.47s", field[1]);
		snprintf(v->title, sizeof(v->title), "%.419s", field[2]);
		v->duration = atoi(field[3]);
		v->plays = atol(field[4]);
		v->likes = atol(field[5]);
		if (nf >= 7)
			snprintf(v->cover, sizeof(v->cover), "%.1099s", field[6]);
		if (v->id[0])
			gSavedN++;
	}
	fclose(f);
}

static void write_field(FILE *f, const char *s)
{
	while (s && *s) {
		int c = (unsigned char)*s++;

		fputc((c == '\t' || c == '\n' || c == '\r') ? ' ' : c, f);
	}
}

static int saved_write(void)
{
	FILE *f = fopen(TT_SAVED_IDX, "w");
	int i;

	if (!f)
		return -1;
	for (i = 0; i < gSavedN; i++) {
		fprintf(f, "%.31s\t", gSaved[i].id);
		write_field(f, gSaved[i].user);
		fputc('\t', f);
		write_field(f, gSaved[i].title);
		fprintf(f, "\t%d\t%ld\t%ld\t", gSaved[i].duration,
			gSaved[i].plays, gSaved[i].likes);
		write_field(f, gSaved[i].cover);
		fputc('\n', f);
	}
	if (fclose(f) != 0)
		return -1;
	return 0;
}

static int saved_has(const char *id)
{
	int i;

	for (i = 0; i < gSavedN; i++) {
		if (strcmp(gSaved[i].id, id) == 0)
			return 1;
	}
	return 0;
}

static int copy_file(const char *src, const char *dst)
{
	static char buf[64 * 1024];
	FILE *in = fopen(src, "rb");
	FILE *out;
	size_t n;
	int ok = 1;

	if (!in)
		return 0;
	out = fopen(dst, "wb");
	if (!out) {
		fclose(in);
		return 0;
	}
	while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
		if (fwrite(buf, 1, n, out) != n) {
			ok = 0;
			break;
		}
	}
	fclose(in);
	if (fclose(out) != 0)
		ok = 0;
	if (!ok)
		remove(dst);
	return ok;
}

static void message(const char *title, const char *text)
{
	snprintf(gMsgTitle, sizeof(gMsgTitle), "%s", title ? title : "");
	snprintf(gMsgText, sizeof(gMsgText), "%s", text ? text : "");
	/* A loading screen put the screen to return to in gPrevScreen before
	 * it started the job. Keep it, so B goes back to that list. */
	if (gScreen != SC_MESSAGE && gScreen != SC_LOADING)
		gPrevScreen = gScreen;
	gScreen = SC_MESSAGE;
}

/* ---- the job worker ---- */

static void task_cancel(void)
{
	int i;

	if (gTask == TASK_NONE)
		return;
	job_cancel();
	for (i = 0; i < 500 && job_state() == JOB_RUN; i++)
		svcSleepThread(2000000LL);
	job_release();
	gTask = TASK_NONE;
}

static unsigned str_hash(const char *s)
{
	unsigned h = 2166136261u;

	while (*s) {
		h ^= (unsigned char)*s++;
		h *= 16777619u;
	}
	return h;
}

/* Each search and each creator gets its own offline copy: a failed new
 * search must not show the videos of the last one. */
/* Which failures mean "the service wants a pause": the Cloudflare
 * challenge and the two refusal codes. */
static int was_busy(void)
{
	long st = net_http_status();

	return st == 429 ||
	       (gTaskErr[0] && strstr(gTaskErr, "busy") != NULL);
}

/* The server's Retry-After when it sends one; otherwise one minute, the
 * time the challenge took to clear in a test. */
static long busy_wait(void)
{
	long w = net_retry_after();

	if (w < 5)
		w = 60;
	if (w > 600)
		w = 600;
	return w;
}

static void note_limits(void)
{
	long r = net_limit_remaining();
	long rst = net_limit_reset();
	unsigned seq = net_limit_seq();

	/* A challenge page has no counter. Do not restart the clock on it. */
	if (seq != gLimitSeq && r >= 0 && rst >= 0) {
		gLimitLeft = r;
		gLimitReset = rst;
		gLimitAt = osGetTime();
		gLimitSeq = seq;
	}
}

/* X-Limit-Request-Reset is seconds from the answer. Count it down so the
 * screen and the daily check stay right when the app runs for hours. */
static long limit_reset_left(void)
{
	long elapsed = (long)((osGetTime() - gLimitAt) / 1000);
	long left = gLimitReset - elapsed;

	return left > 0 ? left : 0;
}

static void fmt_wait(long secs, char *out, size_t cap)
{
	if (secs < 0)
		secs = 0;
	if (secs >= 48 * 3600)
		snprintf(out, cap, "%ld d %ld h", secs / 86400,
			 (secs % 86400) / 3600);
	else if (secs >= 3600)
		snprintf(out, cap, "%ld h %ld min", secs / 3600,
			 (secs % 3600) / 60);
	else if (secs >= 60)
		snprintf(out, cap, "%ld min", (secs + 59) / 60);
	else
		snprintf(out, cap, "%ld s", secs);
}

/* The time of the list, in its own small file: the FAT clock is often
 * wrong, so the app's own clock is the one to trust. */
static int cache_age_fresh(long maxSecs)
{
	char p[300];
	FILE *f;
	unsigned long secs;
	unsigned long now;

	snprintf(p, sizeof(p), "%s.ts", gJobCache);
	f = fopen(p, "r");
	if (!f)
		return 0;
	if (fscanf(f, "%lu", &secs) != 1) {
		fclose(f);
		return 0;
	}
	fclose(f);
	now = (unsigned long)(osGetTime() / 1000);
	return now >= secs && now - secs < (unsigned long)maxSecs;
}

static void cache_stamp(void)
{
	char p[300];
	FILE *f;

	snprintf(p, sizeof(p), "%s.ts", gJobCache);
	f = fopen(p, "w");
	if (!f)
		return;
	fprintf(f, "%lu\n", (unsigned long)(osGetTime() / 1000));
	fclose(f);
}

static void json_cache_path(char *out, size_t cap)
{
	if (gListKind == TT_LIST_SEARCH)
		snprintf(out, cap, TT_CACHE_DIR "/list_s_%08x.txt", str_hash(gListArg));
	else if (gListKind == TT_LIST_USER)
		snprintf(out, cap, TT_CACHE_DIR "/list_u_%08x.txt", str_hash(gListArg));
	else
		snprintf(out, cap, TT_CACHE_DIR "/list_feed.txt");
}

static void start_json(void)
{
	char url[TT_URL_MAX + 96];

	if (osGetTime() < gBusyUntil) {
		gRetryAt = gBusyUntil;
		gRetryWanted = 1;
		message("Wait", "The service asked for a pause. The app will try "
			"again by itself.\n\nB goes back.");
		return;
	}
	if (gLimitLeft == 0 && limit_reset_left() > 0) {
		char text[420];
		char wait[40];

		fmt_wait(limit_reset_left(), wait, sizeof(wait));
		snprintf(text, sizeof(text), "The data service has no requests "
			 "left for this account until %s.\n\nThe Saved videos "
			 "and the cached list still work.", wait);
		message("No requests", text);
		return;
	}
	task_cancel();
	gRetryWanted = 0;
	if (gScreen == SC_LIST || gScreen == SC_SAVED)
		gPrevScreen = SC_LIST;
	else
		gPrevScreen = SC_HOME;
	tt_build_url(url, sizeof(url), gApi, gListKind, gListArg, 20, "");
	json_cache_path(gJobCache, sizeof(gJobCache));
	gTask = TASK_JSON;
	gTaskErr[0] = 0;
	gScreen = SC_LOADING;
	if (job_json(url) != 0) {
		gTask = TASK_NONE;
		message("Busy", "The worker is still stopping the last request. "
			"Wait a moment and try again.");
	}
}

static int list_from_json(char *buf, size_t len, char *err, size_t cap)
{
	if (tt_parse(buf, len, &gFeed, err, cap) != 0)
		return -1;
	gSel = 0;
	gOff = 0;
	arts_clear();
	gScreen = SC_LIST;
	return 0;
}

static int list_from_cache(char *err, size_t cap)
{
	FILE *f = fopen(gJobCache, "rb");
	long sz;
	char *buf;

	if (!f)
		return -1;
	fseek(f, 0, SEEK_END);
	sz = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (sz <= 0 || sz > (long)TT_JSON_MAX) {
		fclose(f);
		return -1;
	}
	buf = (char *)malloc((size_t)sz + 1);
	if (!buf) {
		fclose(f);
		return -1;
	}
	if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
		free(buf);
		fclose(f);
		return -1;
	}
	fclose(f);
	buf[sz] = 0;
	if (tt_parse(buf, (size_t)sz, &gFeed, err, cap) != 0) {
		free(buf);
		return -1;
	}
	free(buf);
	gSel = 0;
	gOff = 0;
	arts_clear();
	gScreen = SC_LIST;
	return 0;
}

static void play_index(int i);
static void play_saved(void);
static void save_index(void);

/* A For You copy under five minutes old opens without a request: the
 * list is the same, and the free service keeps a request for later. */
static void load_default_list(void)
{
	gListKind = TT_LIST_FEED;
	snprintf(gListTitle, sizeof(gListTitle), "FOR YOU");
	gListArg[0] = 0;
	json_cache_path(gJobCache, sizeof(gJobCache));
	if (cache_age_fresh(300)) {
		char err[256];

		err[0] = 0;
		if (list_from_cache(err, sizeof(err)) == 0) {
			status("Cached list. REFRESH gets new videos.");
			return;
		}
	}
	start_json();
}

static void job_finished(void)
{
	int st = job_state();

	if (gTask == TASK_COVER) {
		if (st == JOB_RUN)
			return;
		if (st == JOB_FAIL)
			cover_fail(gCoverJobId);
		job_release();
		gTask = TASK_NONE;
		return;
	}
	if (gTask == TASK_UPDATE_CHECK) {
		if (st == JOB_RUN)
			return;
		if (st == JOB_OK &&
		    update_parse_release(job_buffer(), job_length(),
					 gUpdVer, sizeof(gUpdVer),
					 gUpdUrl, sizeof(gUpdUrl))) {
			gUpdChecked = 1;
			if (update_is_newer(gUpdVer, TT_VERSION)) {
				gUpdAvail = 1;
				status("Update %s is ready. Open SETTINGS.", gUpdVer);
			} else {
				gUpdAvail = 0;
				if (gScreen == SC_SETTINGS)
					status("Tok3DS %s is up to date.", TT_VERSION);
			}
		}
		job_release();
		gTask = TASK_NONE;
		return;
	}
	if (gTask == TASK_UPDATE_DL) {
		char err[256];
		char text[512];

		if (st == JOB_RUN)
			return;
		err[0] = 0;
		snprintf(gTaskErr, sizeof(gTaskErr), "%s", job_error());
		if (st == JOB_CANCEL) {
			status("Update cancelled.");
			job_release();
			gTask = TASK_NONE;
			return;
		}
		if (st != JOB_OK) {
			snprintf(text, sizeof(text),
				 "%s\n\nCheck the Wi-Fi and try again.",
				 gTaskErr[0] ? gTaskErr
					       : "The update did not download.");
			job_release();
			gTask = TASK_NONE;
			message("Update failed", text);
			return;
		}
		job_release();
		gScreen = SC_LOADING;
		status("Installing update %s. Do not turn off the console.",
		       gUpdVer);
		draw_frame();
		if (update_install_cia(TT_UPDATE_PATH, err, sizeof(err)) == 0) {
			gUpdAvail = 0;
			gTask = TASK_NONE;
			message("Update installed",
				"Tok3DS will close now.\n\nOpen Tok3DS again for the new version.");
			gQuitAfterMsg = 1;
		} else {
			gTask = TASK_NONE;
			snprintf(text, sizeof(text),
				 "%s\n\nThe file sdmc:/3ds/tok3ds/update.cia is on the SD card. Install it with FBI.",
				 err[0] ? err : "The install failed.");
			message("Update failed", text);
		}
		return;
	}
	if (gTask == TASK_NONE || st == JOB_RUN)
		return;

	snprintf(gTaskErr, sizeof(gTaskErr), "%s", job_error());

	if (st == JOB_CANCEL) {
		job_release();
		gTask = TASK_NONE;
		return;
	}

	if (gTask == TASK_JSON) {
		char err[256];
		int busy;

		err[0] = 0;
		note_limits();
		busy = (st == JOB_FAIL && was_busy());
		if (busy) {
			long wait = busy_wait();

			gBusyUntil = osGetTime() + (u64)wait * 1000;
			gRetryAt = gBusyUntil;
		}
		if (st == JOB_OK) {
			int n = job_length();
			char tmp[280];
			int wrote = 0;

			/* Parse first, and keep the old copy until this answer
			 * proves good: a busy answer must not erase the list. */
			snprintf(tmp, sizeof(tmp), "%s.tmp", gJobCache);
			{
				FILE *f = fopen(tmp, "wb");

				if (f) {
					wrote = fwrite(job_buffer(), 1, (size_t)n, f) == (size_t)n;
					if (fclose(f) != 0)
						wrote = 0;
				}
			}
			if (list_from_json(job_buffer(), (size_t)n, err, sizeof(err)) == 0) {
				gBusyUntil = 0;
				gRetryTries = 0;
				gRetryWanted = 0;
				if (wrote) {
					remove(gJobCache);
					if (rename(tmp, gJobCache) == 0)
						cache_stamp();
					else
						remove(tmp);
				}
				job_release();
				gTask = TASK_NONE;
				return;
			}
			remove(tmp);
		}
		job_release();
		if (list_from_cache(err, sizeof(err)) == 0) {
			if (busy)
				status("Service busy. This is the cached list.");
			else
				status("Offline copy. %s",
				       gTaskErr[0] ? gTaskErr : "The list did not load.");
			gRetryWanted = 0;
			gRetryTries = 0;
			gTask = TASK_NONE;
			return;
		}
		if (busy && gRetryTries < 2) {
			gRetryTries++;
			gRetryWanted = 1;
			message("Service busy", "The free data service is full. The "
				"app will try again by itself.\n\nB goes back.");
		} else {
			char text[512];

			snprintf(text, sizeof(text), "%s\n\nCheck the Wi-Fi and the "
				 "data service, then try again.\nThe service is "
				 "free and rate limited: give it a minute.",
				 gTaskErr[0] ? gTaskErr : "The list did not load.");
			gRetryWanted = 0;
			message("No videos", text);
		}
		gTask = TASK_NONE;
		return;
	}

	if (st == JOB_FAIL) {
		char text[512];

		snprintf(text, sizeof(text), "%s\n\nB returns to the list.",
			 gTaskErr[0] ? gTaskErr : "The file did not download.");
		message("Download failed", text);
		gTask = TASK_NONE;
		return;
	}

	/* the video arrived */
	job_release();
	gTask = TASK_NONE;
	if (gTaskPurpose == 1) {
		TtVideo *v = &gPlaying;
		char dst[300];

		saved_path(v, dst, sizeof(dst));
		if (saved_has(v->id)) {
			status("Already downloaded.");
		} else if (gSavedN >= TT_MAX_VIDEOS) {
			status("Saved is full. Remove a video first.");
		} else if (copy_file(gVideoPath, dst)) {
			gSaved[gSavedN++] = *v;
			if (saved_write() != 0) {
				gSavedN--;
				remove(dst);
				message("Save failed", "The SD card did not take the list.");
				return;
			}
			status("Downloaded to Saved.");
		} else {
			message("Save failed", "The SD card did not take the copy.");
			return;
		}
		gScreen = SC_LIST;
		return;
	}
	/* The player returns to the list, not to the loading screen. */
	gScreen = (gPrevScreen == SC_SAVED) ? SC_SAVED : SC_LIST;
	play_index(gSel);
}

static void cover_tick(void)
{
	static u64 lastTry;
	int slot;
	TtVideo *v;
	char path[300];
	char id[48];
	u64 now = osGetTime();

	if (gTask != TASK_NONE)
		return;
	if (gScreen != SC_LIST && gScreen != SC_SAVED)
		return;
	if (now - lastTry < 40)
		return;
	lastTry = now;

	/* the preview first, then the rows */
	for (slot = 3; slot >= 0; slot--) {
		const char *key;
		int preview = (slot == 3);

		v = item_at(preview ? list_sel() : list_off() + slot);
		if (!v)
			continue;
		tt_file_id(v, id, sizeof(id));
		key = v->id[0] ? v->id : id;
		if (gArt[slot].up && strcmp(gArtId[slot], key) == 0)
			continue;
		if (strcmp(gArtId[slot], key) != 0) {
			art_clear(&gArt[slot]);
			snprintf(gArtId[slot], sizeof(gArtId[slot]), "%s", key);
		}
		cover_path(v, path, sizeof(path));
		if (file_ok(path)) {
			Img img;
			int rc;

			if (preview)
				rc = image_load_fit(path, 135, 240, &img);
			else
				rc = image_load_cover(path, 46, 46, &img);
			if (rc == 0) {
				art_set(&gArt[slot], &img);
				image_free(&img);
			} else {
				cover_fail(key);
			}
			return;
		}
		if (!cover_failed(key)) {
			snprintf(gCoverJobId, sizeof(gCoverJobId), "%s", key);
			gTask = TASK_COVER;
			if (job_file(v->cover, path, 4 * 1024 * 1024) != 0) {
				gTask = TASK_NONE;
				cover_fail(key);
			}
			return;
		}
	}
}

static void start_video(int purpose)
{
	TtVideo *v = item_at(list_sel());
	char path[300];

	if (!v)
		return;
	if (!v->play[0]) {
		status("This post is a picture, not a video.");
		return;
	}
	if (purpose == 0 && !play_available()) {
		message("New 3DS needed",
			"The video decoder is a part of the New 3DS and the "
			"New 2DS XL. This console can show the lists, but it "
			"cannot play the videos.");
		return;
	}
	task_cancel();
	gPlaying = *v;
	gTaskPurpose = purpose;
	video_path(v, path, sizeof(path));
	snprintf(gVideoPath, sizeof(gVideoPath), "%s", path);
	gTask = purpose ? TASK_SAVE : TASK_VIDEO;
	gPrevScreen = gScreen;
	gTaskErr[0] = 0;
	gScreen = SC_LOADING;
	if (job_file(v->play, path, (size_t)64 * 1024 * 1024) != 0) {
		gTask = TASK_NONE;
		message("Busy", "The worker is still stopping the last request. "
			"Wait a moment and try again.");
	}
}

static void play_now(void)
{
	int r;
	Art *cover = NULL;

	if (gArt[3].up && strcmp(gArtId[3], gPlaying.id) == 0)
		cover = &gArt[3];

	/* REPEAT plays the file again from the start. A loop keeps the
	 * stack small when the video is short. */
	for (;;) {
		r = play_video(gPlayingPath, &gPlaying, cover, gTop, gBot);

		if (r == PLAY_TOOBIG) {
			message("Too large",
				"This video is wider or taller than 1024 pixels. The "
				"3DS decoder cannot take it. Try another video.");
			return;
		}
		if (r == PLAY_NOMVD) {
			message("No decoder",
				"The hardware video decoder did not start. Start the "
				"app one more time. If it still fails, this console "
				"cannot play the video.");
			return;
		}
		if (r == PLAY_NOPLAY) {
			message("No picture", "This file holds no video track.");
			return;
		}
		if (r == PLAY_NOREAD) {
			message("File problem",
				"The app could not read the video file.");
			return;
		}
		if (r == PLAY_STOP)
			return;

		if (r == PLAY_PREV) {
			if (gScreen == SC_SAVED) {
				if (gSavedSel > 0) {
					gSavedSel--;
					play_saved();
				}
			} else if (gSel > 0) {
				gSel--;
				play_index(gSel);
			}
			return;
		}
		if (r == PLAY_NEXT ||
		    (r == PLAY_END && gAfter == AFTER_NEXT)) {
			if (gScreen == SC_SAVED) {
				if (gSavedSel + 1 < gSavedN) {
					gSavedSel++;
					play_saved();
				}
			} else if (gSel + 1 < gFeed.n) {
				gSel++;
				play_index(gSel);
			}
			return;
		}
		if (r == PLAY_END && gAfter == AFTER_REPEAT)
			continue;
		return;
	}
}

static void play_index(int i)
{
	TtVideo *v = item_at(i);
	char path[300];

	if (!v)
		return;
	gPlaying = *v;
	video_path(v, path, sizeof(path));
	if (file_ok(path)) {
		task_cancel();
		snprintf(gPlayingPath, sizeof(gPlayingPath), "%s", path);
		play_now();
		return;
	}
	start_video(0);
}

static void play_saved(void)
{
	TtVideo *v = item_at(gSavedSel);
	char path[300];

	if (!v)
		return;
	saved_path(v, path, sizeof(path));
	if (!file_ok(path)) {
		message("Missing file", "The saved video is not on the SD card.");
		return;
	}
	task_cancel();
	gPlaying = *v;
	snprintf(gPlayingPath, sizeof(gPlayingPath), "%s", path);
	play_now();
}

static void save_index(void)
{
	TtVideo *v = item_at(list_sel());
	char src[300];
	char dst[300];

	if (!v)
		return;
	if (saved_has(v->id)) {
		status("Already downloaded.");
		return;
	}
	if (gSavedN >= TT_MAX_VIDEOS) {
		status("Saved is full. Remove a video first.");
		return;
	}
	gPlaying = *v;
	video_path(v, src, sizeof(src));
	if (file_ok(src)) {
		saved_path(v, dst, sizeof(dst));
		if (copy_file(src, dst)) {
			gSaved[gSavedN++] = *v;
			if (saved_write() != 0) {
				gSavedN--;
				remove(dst);
				status("The SD card did not take the list.");
				return;
			}
			status("Downloaded to Saved.");
		} else {
			status("The SD card did not take the copy.");
		}
		return;
	}
	start_video(1);
}

/* The player calls this when Y or DOWNLOAD is pressed. The file is in the
 * cache, so this is a copy on the SD card, not a new download. */
int app_save_current(void)
{
	char dst[300];

	if (!gPlaying.id[0] || !gPlayingPath[0])
		return -2;
	if (saved_has(gPlaying.id))
		return 1;
	if (gSavedN >= TT_MAX_VIDEOS)
		return -1;
	saved_path(&gPlaying, dst, sizeof(dst));
	if (!copy_file(gPlayingPath, dst))
		return -2;
	gSaved[gSavedN++] = gPlaying;
	if (saved_write() != 0) {
		gSavedN--;
		remove(dst);
		return -3;
	}
	return 0;
}

static void remove_saved(void)
{
	TtVideo *v = item_at(gSavedSel);
	char path[300];
	int i;

	if (!v)
		return;
	saved_path(v, path, sizeof(path));
	remove(path);
	for (i = gSavedSel; i + 1 < gSavedN; i++)
		gSaved[i] = gSaved[i + 1];
	if (gSavedN > 0)
		gSavedN--;
	if (gSavedSel >= gSavedN && gSavedSel > 0)
		gSavedSel--;
	if (saved_write() != 0)
		status("Removed, but the list did not update.");
	else
		status("Removed from Saved.");
	arts_clear();
}

static void clear_cache(int videos)
{
	DIR *d = opendir(TT_CACHE_DIR);
	struct dirent *e;

	if (!d)
		return;
	while ((e = readdir(d)) != NULL) {
		const char *n = e->d_name;
		size_t len = strlen(n);
		int isVid = (n[0] == 'v' && len > 4 && strcmp(n + len - 4, ".mp4") == 0);
		int isPic = (n[0] == 'c' && len > 4 && strcmp(n + len - 4, ".jpg") == 0);

		if ((videos && isVid) || (!videos && isPic)) {
			char p[300];

			snprintf(p, sizeof(p), "%s/%s", TT_CACHE_DIR, n);
			remove(p);
		}
	}
	closedir(d);
	arts_clear();
}

/* The lists on the SD card, and their time stamps. */
static void clear_lists(void)
{
	DIR *d = opendir(TT_CACHE_DIR);
	struct dirent *e;

	if (!d)
		return;
	while ((e = readdir(d)) != NULL) {
		const char *n = e->d_name;
		size_t len = strlen(n);
		int list_file = 0;

		if (strncmp(n, "list_", 5) == 0 && len > 6) {
			list_file = strcmp(n + len - 4, ".txt") == 0 ||
				    strcmp(n + len - 4, ".tmp") == 0 ||
				    strcmp(n + len - 3, ".ts") == 0;
		}
		if (list_file) {
			char p[300];

			snprintf(p, sizeof(p), "%s/%s", TT_CACHE_DIR, n);
			remove(p);
		}
	}
	closedir(d);
}

static void move_sel(int delta)
{
	int n = list_count();
	int *sel = (gScreen == SC_SAVED) ? &gSavedSel : &gSel;
	int *off = (gScreen == SC_SAVED) ? &gSavedOff : &gOff;

	if (n <= 0)
		return;
	*sel += delta;
	if (*sel < 0)
		*sel = 0;
	if (*sel >= n)
		*sel = n - 1;
	if (*sel < *off)
		*off = *sel;
	if (*sel >= *off + ROWS)
		*off = *sel - ROWS + 1;
	if (*off < 0)
		*off = 0;
}

/* ---- drawing helpers ---- */

static void text(const char *s, float x, float y, float scale, u32 color)
{
	C2D_Text t;

	if (!s || !*s)
		return;
	C2D_TextParse(&t, gText, s);
	C2D_TextOptimize(&t);
	C2D_DrawText(&t, C2D_WithColor, x, y, 0.6f, scale, scale, color);
}

static void text_w(const char *s, float x, float y, float scale, float maxW,
		   u32 color)
{
	C2D_Text t;
	float w, h;

	if (!s || !*s)
		return;
	C2D_TextParse(&t, gText, s);
	C2D_TextOptimize(&t);
	C2D_TextGetDimensions(&t, scale, scale, &w, &h);
	if (w > maxW)
		scale *= maxW / w;
	C2D_DrawText(&t, C2D_WithColor, x, y, 0.6f, scale, scale, color);
}

static void text_mid(const char *s, float y, float scale, u32 color)
{
	C2D_Text t;
	float w, h;

	if (!s || !*s)
		return;
	C2D_TextParse(&t, gText, s);
	C2D_TextOptimize(&t);
	C2D_TextGetDimensions(&t, scale, scale, &w, &h);
	C2D_DrawText(&t, C2D_WithColor, (TOP_W - w) / 2.0f, y, 0.6f,
		     scale, scale, color);
}

static void box(float x, float y, float w, float h, u32 color)
{
	C2D_DrawRectSolid(x, y, 0.1f, w, h, color);
}

static void button(float x, float y, float w, float h, const char *label,
		   u32 accent, int strong)
{
	C2D_Text t;
	float tw, th;
	float sc = 0.44f;

	box(x, y, w, h, strong ? C_CARD2 : C_CARD);
	box(x, y, w, strong ? 3 : 2, accent);
	C2D_TextParse(&t, gText, label);
	C2D_TextOptimize(&t);
	C2D_TextGetDimensions(&t, sc, sc, &tw, &th);
	if (tw > w - 8) {
		sc *= (w - 8) / tw;
		C2D_TextParse(&t, gText, label);
		C2D_TextOptimize(&t);
		C2D_TextGetDimensions(&t, sc, sc, &tw, &th);
	}
	C2D_DrawText(&t, C2D_WithColor, x + (w - tw) / 2.0f,
		     y + (h - th) / 2.0f + 1.0f, 0.6f, sc, sc, C_TEXT);
}

static int tap(int px, int py, float x, float y, float w, float h,
	       int touched)
{
	return touched && px >= x && px < x + w && py >= y && py < y + h;
}

static size_t utf8_before(const char *s, size_t n)
{
	while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80)
		n--;
	return n;
}

static void cut_title(const char *src, char *a, size_t acap, char *b,
		      size_t bcap)
{
	size_t len = strlen(src);
	size_t cut;

	a[0] = 0;
	b[0] = 0;
	if (len == 0)
		return;
	cut = 42;
	if (cut > len)
		cut = len;
	while (cut > 0 && cut < len && src[cut] != ' ')
		cut--;
	if (cut == 0)
		cut = 42;
	cut = utf8_before(src, cut);
	if (cut >= acap)
		cut = acap - 1;
	memcpy(a, src, cut);
	a[cut] = 0;
	while (cut > 0 && a[cut - 1] == ' ')
		a[--cut] = 0;
	if (src[cut] && len > cut) {
		const char *rest = src + cut;
		size_t bl;

		while (*rest == ' ')
			rest++;
		bl = strlen(rest);
		if (bl >= bcap)
			bl = utf8_before(rest, bcap - 1);
		memcpy(b, rest, bl);
		b[bl] = 0;
	}
}

static int art_ready(int slot, const TtVideo *v)
{
	return gArt[slot].up && v && strcmp(gArtId[slot], v->id) == 0;
}

static void draw_placeholder(int slot, const TtVideo *v, float x, float y,
			     float w, float h)
{
	(void)slot;
	box(x, y, w, h, C_CARD2);
	if (v && v->user[0]) {
		char s[2] = { v->user[0], 0 };

		text(s, x + w / 2.0f - 3.0f, y + h / 2.0f - 8.0f, 0.8f, C_DIM);
	}
}

/* ---- top screen ---- */

static void home_top(void)
{
	box(0, 0, TOP_W, TOP_H, C_BG);
	box(22, 44, 7, 96, C_CYAN);
	box(34, 44, 7, 60, C_PINK);
	text("Tok3DS", 52, 40, 1.5f, C_TEXT);
	text("TikTok, on the Nintendo 3DS", 54, 94, 0.48f, C_DIM);
	box(54, 120, 130, 3, C_CYAN);
	box(188, 120, 100, 3, C_PINK);
	text("New 3DS / New 2DS XL", 54, 138, 0.42f, C_CYAN);
	text("Video: H.264 by the hardware decoder.", 54, 156, 0.4f, C_DIM);
	text("Sound: on. AAC audio plays in the player.", 54, 172, 0.4f, C_DIM);
	text("Data: ", 54, 208, 0.34f, C_DIM);
	text_w(gApi, 86, 208, 0.34f, 300, C_DIM);
}

/* A long caption costs many text measures. Do this once per video,
 * not at every frame. */
static char sCapCache[9][96];
static char sCapId[64];
static int sCapN;

static void cache_caption(const TtVideo *v)
{
	int n = 0;

	if (v && sCapId[0] && strcmp(sCapId, v->id) == 0)
		return;
	sCapN = 0;
	sCapId[0] = 0;
	if (!v)
		return;
	memset(sCapCache, 0, sizeof(sCapCache));
	{
		const char *p = v->title;

		while (p && *p && n < 9) {
			char cand[120];
			const char *word = p;
			size_t wl;
			C2D_Text t;
			float tw, th;

			while (*word == ' ')
				word++;
			if (!*word)
				break;
			wl = strcspn(word, " ");
			if (wl > 80)
				wl = 80;
			snprintf(cand, sizeof(cand), "%s%s%.*s",
				 sCapCache[n][0] ? sCapCache[n] : "",
				 sCapCache[n][0] ? " " : "",
				 (int)wl, word);
			C2D_TextParse(&t, gText, cand);
			C2D_TextOptimize(&t);
			C2D_TextGetDimensions(&t, 0.42f, 0.42f, &tw, &th);
			if (tw > 238.0f && sCapCache[n][0]) {
				n++;
				if (n >= 9)
					break;
				continue;
			}
			snprintf(sCapCache[n], sizeof(sCapCache[n]), "%.95s", cand);
			p = word + wl;
			while (*p == ' ')
				p++;
		}
		if (n < 9 && sCapCache[n][0])
			n++;
	}
	sCapN = n;
	snprintf(sCapId, sizeof(sCapId), "%s", v->id);
}

static void list_top(void)
{
	TtVideo *v = item_at(list_sel());
	char line[200];
	char count[24];
	char count2[24];
	int i;

	box(0, 0, TOP_W, TOP_H, C_BG);
	box(0, 0, TOP_W, 3, C_CYAN);
	box(0, 3, TOP_W, 2, C_PINK);
	if (!v) {
		text_mid("TOK3DS", 92, 1.4f, C_TEXT);
		text_mid("A TikTok client for the New 3DS", 134, 0.5f, C_DIM);
		return;
	}
	if (art_ready(3, v)) {
		C2D_Image img = art_image(&gArt[3]);

		C2D_DrawImageAt(img, 6, (TOP_H - gArt[3].h) / 2.0f, 0.5f, NULL,
				1.0f, 1.0f);
	} else {
		draw_placeholder(3, v, 6, 0, 135, 240);
	}
	box(146, 0, TOP_W - 146, TOP_H, C_CARD);
	box(146, 0, 2, TOP_H, C_PINK);

	snprintf(line, sizeof(line), "@%s", v->user[0] ? v->user : "tok3ds");
	text_w(line, 154, 6, 0.5f, 234, C_CYAN);
	text_w(v->name, 154, 22, 0.4f, 234, C_DIM);

	cache_caption(v);
	for (i = 0; i < sCapN; i++)
		text_w(sCapCache[i], 154, 40.0f + i * 13.0f, 0.42f, 238,
		       C_TEXT);

	tt_format_count(v->plays, count, sizeof(count));
	tt_format_count(v->likes, count2, sizeof(count2));
	snprintf(line, sizeof(line), "%s plays   %s likes", count, count2);
	text_w(line, 154, 170, 0.42f, 238, C_DIM);
	tt_format_count(v->comments, count, sizeof(count));
	snprintf(line, sizeof(line), "%s comments", count);
	text_w(line, 154, 184, 0.42f, 238, C_DIM);
	if (v->music[0]) {
		snprintf(line, sizeof(line), "music: %s", v->music);
		text_w(line, 154, 199, 0.36f, 238, C_DIM);
	}
	if (gScreen == SC_SAVED)
		text("A  PLAY    B  BACK", 154, 218, 0.42f, C_PINK);
	else
		text("A  PLAY    Y  DOWNLOAD", 154, 218, 0.42f, C_PINK);
}

static void loading_top(void)
{
	char line[220];
	int dots = (int)((osGetTime() / 300) % 4);
	unsigned long long done = job_done_bytes();
	unsigned long long total = job_total_bytes();
	float frac = total ? (float)done / (float)total : 0.0f;

	box(0, 0, TOP_W, TOP_H, C_BG);
	box(0, 0, TOP_W, 3, C_CYAN);
	box(0, 3, TOP_W, 2, C_PINK);
	text_mid(gListTitle, 58, 0.8f, C_TEXT);
	snprintf(line, sizeof(line), "%.*s", dots, "...");
	text_mid(line, 94, 0.9f, C_PINK);
	text_mid(gTask == TASK_JSON ? "Asking the data service" :
		 (gTask == TASK_SAVE ? "Downloading to Saved" :
		  (gTask == TASK_UPDATE_DL ? "Downloading the update" :
		   "Downloading the video")), 118, 0.45f, C_DIM);
	if (gTask == TASK_VIDEO || gTask == TASK_SAVE ||
	    gTask == TASK_UPDATE_DL) {
		box(40, 150, 320, 8, C_BAR);
		if (frac < 0.0f)
			frac = 0.0f;
		if (frac > 1.0f)
			frac = 1.0f;
		box(40, 150, 320 * frac, 8, C_PINK);
		if (total > 0)
			snprintf(line, sizeof(line), "%lu KB / %lu KB",
				 (unsigned long)(done / 1024),
				 (unsigned long)(total / 1024));
		else
			snprintf(line, sizeof(line), "%lu KB",
				 (unsigned long)(done / 1024));
		text_mid(line, 166, 0.42f, C_DIM);
	}
	text_mid("B cancels", 204, 0.42f, C_DIM);
}

static void settings_top(void)
{
	char line[200];

	box(0, 0, TOP_W, TOP_H, C_BG);
	box(0, 0, TOP_W, 3, C_CYAN);
	text("SETTINGS", 18, 12, 0.9f, C_TEXT);
	text("Tok3DS " TT_VERSION, 18, 44, 0.42f, C_DIM);
	text("Region sets the language of the trend list.", 18, 64, 0.4f, C_DIM);
	snprintf(line, sizeof(line), "AFTER A VIDEO:  %s", kAfter[gAfter]);
	text_w(line, 18, 84, 0.5f, 364, C_CYAN);
	text(kAfterWhy[gAfter], 18, 102, 0.4f, C_DIM);
	text("Video: H.264 by the hardware decoder.", 18, 124, 0.4f, C_DIM);
	text("Sound: on. AAC audio plays in the player.", 18, 140,
	     0.4f, C_DIM);
	text("The lists come from the free service below.", 18, 156, 0.4f, C_DIM);
	text_w(gApi, 18, 174, 0.36f, 364, C_CYAN);
	if (gLimitLeft >= 0) {
		char wait[40];

		fmt_wait(limit_reset_left(), wait, sizeof(wait));
		snprintf(line, sizeof(line),
			 "Requests left: %ld (reset in %s)",
			 gLimitLeft, wait);
		text_w(line, 18, 190, 0.34f, 364, C_DIM);
	} else {
		text("Requests left: not known yet.", 18, 190,
		     0.34f, C_DIM);
	}
	if (gKey[0])
		text("Account: key saved.", 18, 206, 0.36f, C_CYAN);
	else
		text("Account: no key.", 18, 206, 0.36f, C_DIM);
	if (status_on())
		text_w(gStatus, 18, 222, 0.34f, 364, C_CYAN);
	else
		text("B returns to the home screen.", 18, 222, 0.36f, C_DIM);
}

static void account_top(void)
{
	box(0, 0, TOP_W, TOP_H, C_BG);
	box(0, 0, TOP_W, 3, C_CYAN);
	text("SERVICE KEY", 18, 22, 0.9f, C_TEXT);
	text(gKey[0] ? "Status: key saved." : "Status: no key, free service.",
	     18, 64, 0.55f, gKey[0] ? C_CYAN : C_DIM);
	text("A paid plan adds requests. BASIC may not", 18, 96, 0.4f, C_DIM);
	text("include the lists: check tikwmapi.com.", 18, 112, 0.4f, C_DIM);
	text("The key stays in config.txt on the SD card.", 18, 132, 0.4f, C_DIM);
	text("It goes only to api.tikwmapi.com.", 18, 148, 0.4f, C_DIM);
	text("This is not a TikTok login.", 18, 178, 0.5f, C_PINK);
	text("Never type your TikTok password here.", 18, 198, 0.4f, C_DIM);
}

static void message_top(void)
{
	char line[88];
	char copy[512];
	char *p;
	float y = 76.0f;

	box(0, 0, TOP_W, TOP_H, C_BG);
	box(0, 0, TOP_W, 3, C_PINK);
	text(gMsgTitle[0] ? gMsgTitle : "Tok3DS", 18, 26, 0.82f, C_TEXT);
	snprintf(copy, sizeof(copy), "%s", gMsgText);
	p = copy;
	while (*p && y < 220) {
		char *nl = strchr(p, '\n');
		size_t len = nl ? (size_t)(nl - p) : strlen(p);

		if (len >= sizeof(line))
			len = sizeof(line) - 1;
		memcpy(line, p, len);
		line[len] = 0;
		text_w(line, 18, y, 0.44f, 364, C_DIM);
		y += 15.0f;
		if (!nl)
			break;
		p = nl + 1;
	}
}

/* ---- bottom screen ---- */

static void home_bot(void)
{
	box(0, 0, BOT_W, BOT_H, C_BG);
	button(10, 10, 145, 86, "FOR YOU", C_CYAN, 1);
	button(165, 10, 145, 86, "SEARCH", C_PINK, 1);
	button(10, 104, 145, 86, "CREATOR", C_PINK, 1);
	button(165, 104, 145, 86, "SAVED", C_CYAN, 1);
	button(10, 198, 220, 34, "SETTINGS", C_BAR, 0);
	button(238, 198, 74, 34, "QUIT", C_BAR, 0);
	text("The trend list", 18, 70, 0.34f, C_DIM);
	text("Words", 173, 70, 0.34f, C_DIM);
	text("@name", 18, 164, 0.34f, C_DIM);
	text("On this SD card", 173, 164, 0.34f, C_DIM);
	if (status_on())
		text_w(gStatus, 10, 186, 0.34f, 300, C_CYAN);
}

static void draw_row(int slot, int i, int selected)
{
	TtVideo *v = item_at(i);
	float y = ROW_Y + slot * ROW_H;
	char line[180];
	char count[24];
	char a[64], b[80];

	if (!v)
		return;
	if (selected) {
		box(0, y - 3, BOT_W, ROW_H - 2, C_CARD2);
		box(0, y - 3, 3, ROW_H - 2, C_PINK);
	}
	if (art_ready(slot, v)) {
		C2D_Image img = art_image(&gArt[slot]);

		C2D_DrawImageAt(img, 8, y + 3, 0.5f, NULL, 1.0f, 1.0f);
	} else {
		draw_placeholder(slot, v, 8, y + 3, 46, 46);
	}
	tt_format_count(v->likes, count, sizeof(count));
	snprintf(line, sizeof(line), "@%s  %s likes", v->user, count);
	text_w(line, 62, y + 2, 0.4f, 218, selected ? C_CYAN : C_DIM);
	cut_title(v->title[0] ? v->title : v->name, a, sizeof(a), b, sizeof(b));
	text_w(a, 62, y + 17, 0.42f, 224, C_TEXT);
	if (b[0])
		text_w(b, 62, y + 32, 0.42f, 224, C_DIM);
	if (v->duration > 0) {
		snprintf(line, sizeof(line), "%d:%02d", v->duration / 60,
			 v->duration % 60);
		text(line, 290, y + 2, 0.36f, C_DIM);
	}
}

static void list_bot(void)
{
	char head[120];
	int i;

	box(0, 0, BOT_W, BOT_H, C_BG);
	box(0, 0, BOT_W, 26, C_CARD);
	snprintf(head, sizeof(head), "%s  %d", list_name(), list_count());
	text(head, 6, 5, 0.46f, C_PINK);
	if (status_on())
		text_w(gStatus, 132, 6, 0.34f, 182, C_CYAN);
	else if (gScreen == SC_SAVED)
		text("OFFLINE", 262, 6, 0.36f, C_CYAN);
	else
		text(kRegions[gRegion], 288, 6, 0.4f, C_DIM);

	for (i = 0; i < ROWS; i++)
		draw_row(i, list_off() + i, (list_off() + i) == list_sel());

	if (gScreen == SC_SAVED) {
		button(6, FOOT_Y, 74, 32, "BACK", C_BAR, 0);
		button(84, FOOT_Y, 74, 32, "PLAY", C_CYAN, 1);
		button(162, FOOT_Y, 74, 32, "REMOVE", C_PINK, 1);
		button(240, FOOT_Y, 74, 32, "HOME", C_BAR, 0);
	} else {
		button(6, FOOT_Y, 74, 32, "BACK", C_BAR, 0);
		button(84, FOOT_Y, 74, 32, "PLAY", C_CYAN, 1);
		button(162, FOOT_Y, 74, 32, "DOWNLOAD", C_PINK, 1);
		button(240, FOOT_Y, 74, 32, "REFRESH", C_BAR, 0);
	}
}

static void loading_bot(void)
{
	box(0, 0, BOT_W, BOT_H, C_BG);
	button(110, 100, 100, 40, "CANCEL", C_PINK, 1);
	text_w(gStatus[0] ? gStatus : gTaskErr, 10, 160, 0.36f, 300, C_DIM);
	text("The list, the covers and the video stay", 10, 190, 0.34f, C_DIM);
	text("on the SD card, so a second look is fast.", 10, 204, 0.34f, C_DIM);
}

static void settings_bot(void)
{
	char line[120];

	box(0, 0, BOT_W, BOT_H, C_BG);
	snprintf(line, sizeof(line), "REGION  %s", kRegions[gRegion]);
	button(10, 6, 300, 32, line, C_CYAN, 1);
	snprintf(line, sizeof(line), "AFTER VIDEO  %s", kAfter[gAfter]);
	button(10, 44, 300, 32, line, C_CYAN, 1);
	button(10, 82, 300, 32, "SERVICE KEY", C_CYAN, gKey[0] ? 1 : 0);
	button(10, 122, 96, 32, "COVERS", C_BAR, 0);
	button(112, 122, 96, 32, "VIDEOS", C_BAR, 0);
	button(214, 122, 96, 32, "LISTS", C_BAR, 0);
	if (gUpdAvail) {
		snprintf(line, sizeof(line), "UPDATE TO %s", gUpdVer);
		button(10, 160, 300, 32, line, C_PINK, 1);
	} else if (gTask == TASK_UPDATE_CHECK) {
		button(10, 160, 300, 32, "CHECKING FOR UPDATE...", C_BAR, 0);
	} else if (gTask == TASK_UPDATE_DL) {
		button(10, 160, 300, 32, "DOWNLOADING UPDATE...", C_BAR, 0);
	} else {
		button(10, 160, 300, 32, "CHECK FOR UPDATE", C_CYAN, 1);
	}
	button(10, 198, 300, 30, "BACK", C_PINK, 1);
}

static void account_bot(void)
{
	box(0, 0, BOT_W, BOT_H, C_BG);
	button(10, 16, 300, 44, gKey[0] ? "CHANGE KEY" : "ENTER KEY",
	       C_CYAN, 1);
	if (gKey[0])
		button(10, 70, 300, 44, "REMOVE KEY", C_PINK, 0);
	button(10, 128, 300, 40, "BACK", C_BAR, 0);
	if (status_on())
		text_w(gStatus, 12, 184, 0.36f, 296, C_CYAN);
	else
		text("The key is tested on the next list.", 12, 184, 0.34f,
		     C_DIM);
}

static void message_bot(void)
{
	char line[64];

	box(0, 0, BOT_W, BOT_H, C_BG);
	if (gRetryWanted) {
		C2D_Text t;
		float tw, th;
		u64 now = osGetTime();
		long left = 0;

		if (gRetryAt > now)
			left = (long)((gRetryAt - now + 999) / 1000);
		snprintf(line, sizeof(line), "Trying again in %ld s", left);
		C2D_TextParse(&t, gText, line);
		C2D_TextOptimize(&t);
		C2D_TextGetDimensions(&t, 0.42f, 0.42f, &tw, &th);
		C2D_DrawText(&t, C2D_WithColor, (BOT_W - tw) / 2.0f, 108, 0.6f,
			     0.42f, 0.42f, C_CYAN);
	}
	button(110, 150, 100, 40, "OK", C_CYAN, 1);
}

static void draw_frame(void)
{
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	C2D_TextBufClear(gText);
	C2D_TargetClear(gTop, C_BG);
	C2D_SceneBegin(gTop);
	switch (gScreen) {
	case SC_HOME:
		home_top();
		break;
	case SC_LIST:
	case SC_SAVED:
		list_top();
		break;
	case SC_LOADING:
		loading_top();
		break;
	case SC_SETTINGS:
		settings_top();
		break;
	case SC_ACCOUNT:
		account_top();
		break;
	case SC_MESSAGE:
		message_top();
		break;
	}
	C2D_TargetClear(gBot, C_BG);
	C2D_SceneBegin(gBot);
	switch (gScreen) {
	case SC_HOME:
		home_bot();
		break;
	case SC_LIST:
	case SC_SAVED:
		list_bot();
		break;
	case SC_LOADING:
		loading_bot();
		break;
	case SC_SETTINGS:
		settings_bot();
		break;
	case SC_ACCOUNT:
		account_bot();
		break;
	case SC_MESSAGE:
		message_bot();
		break;
	}
	C3D_FrameEnd(0);
}

/* ---- input ---- */

static int ask_text(const char *hint, char *out, size_t cap)
{
	SwkbdState sw;
	SwkbdButton b;

	swkbdInit(&sw, SWKBD_TYPE_NORMAL, 2, (int)cap - 1);
	swkbdSetHintText(&sw, hint);
	if (out[0])
		swkbdSetInitialText(&sw, out);
	b = swkbdInputText(&sw, out, cap);
	return b == SWKBD_BUTTON_CONFIRM && out[0];
}

static void start_search(void)
{
	char q[96] = "";

	if (!ask_text("Search TikTok", q, sizeof(q)))
		return;
	gListKind = TT_LIST_SEARCH;
	snprintf(gListArg, sizeof(gListArg), "%s", q);
	snprintf(gListTitle, sizeof(gListTitle), "SEARCH: %s", q);
	start_json();
}

static void start_user(void)
{
	char h[96] = "";

	if (!ask_text("Creator name, with or without @", h, sizeof(h)))
		return;
	gListKind = TT_LIST_USER;
	snprintf(gListArg, sizeof(gListArg), "%s", h);
	snprintf(gListTitle, sizeof(gListTitle), "@%s", h[0] == '@' ? h + 1 : h);
	start_json();
}

static void account_sign_in(void)
{
	char key[160] = "";
	char *start;
	size_t len;

	if (!ask_text("API key from tikwmapi.com", key, sizeof(key)))
		return;
	start = key;
	while (*start == ' ')
		start++;
	if (start != key)
		memmove(key, start, strlen(start) + 1);
	len = strlen(key);
	while (len > 0 && key[len - 1] == ' ')
		key[--len] = 0;
	if (len < 8) {
		status("That key is too short.");
		memset(key, 0, sizeof(key));
		return;
	}
	task_cancel();
	if (net_set_key(key) != 0) {
		status("The network is busy. Try again.");
		memset(key, 0, sizeof(key));
		return;
	}
	snprintf(gKey, sizeof(gKey), "%s", key);
	snprintf(gApi, sizeof(gApi), "%s", TT_API_PAID);
	gLimitLeft = -1;
	gLimitReset = 0;
	gLimitAt = 0;
	gLimitSeq = 0;
	gBusyUntil = 0;
	gRetryWanted = 0;
	gRetryTries = 0;
	memset(key, 0, sizeof(key));
	if (cfg_save() != 0)
		status("Key saved for this session. The SD card did not keep it.");
	else
		status("Key saved. REFRESH a list to test it.");
}

static void account_sign_out(void)
{
	task_cancel();
	if (net_set_key("") != 0) {
		status("The network is busy. Try again.");
		return;
	}
	gKey[0] = 0;
	if (strcmp(gApi, TT_API_PAID) == 0)
		snprintf(gApi, sizeof(gApi), "%s", TT_API_DEFAULT);
	gLimitLeft = -1;
	gLimitReset = 0;
	gLimitAt = 0;
	gLimitSeq = 0;
	gBusyUntil = 0;
	gRetryWanted = 0;
	gRetryTries = 0;
	if (cfg_save() != 0)
		status("Key removed for this session. The SD card still has it.");
	else
		status("Key removed. The free service is back.");
}

static void account_input(u32 down, int touched, int px, int py)
{
	if (down & KEY_B) {
		gScreen = SC_SETTINGS;
		return;
	}
	if (tap(px, py, 10, 16, 300, 44, touched)) {
		account_sign_in();
		return;
	}
	if (gKey[0] && tap(px, py, 10, 70, 300, 44, touched)) {
		account_sign_out();
		return;
	}
	if (tap(px, py, 10, 128, 300, 40, touched))
		gScreen = SC_SETTINGS;
}

static void home_input(u32 down, int touched, int px, int py)
{
	if (tap(px, py, 10, 10, 145, 86, touched)) {
		load_default_list();
		return;
	}
	if (tap(px, py, 165, 10, 145, 86, touched)) {
		start_search();
		return;
	}
	if (tap(px, py, 10, 104, 145, 86, touched)) {
		start_user();
		return;
	}
	if (tap(px, py, 165, 104, 145, 86, touched)) {
		saved_load();
		gSavedSel = 0;
		gSavedOff = 0;
		arts_clear();
		gScreen = SC_SAVED;
		return;
	}
	if (tap(px, py, 10, 198, 220, 34, touched)) {
		gScreen = SC_SETTINGS;
		return;
	}
	if (tap(px, py, 238, 198, 74, 34, touched)) {
		gQuit = 1;
		return;
	}
	if (down & KEY_A) {
		load_default_list();
		return;
	}
	if (down & KEY_X) {
		start_search();
		return;
	}
	if (down & (KEY_START | KEY_SELECT)) {
		gQuit = 1;
		return;
	}
}

static void list_input(u32 down, int touched, int px, int py)
{
	int saved = gScreen == SC_SAVED;
	int i;

	if (down & KEY_B) {
		gScreen = SC_HOME;
		return;
	}
	if (down & KEY_DOWN)
		move_sel(1);
	if (down & KEY_UP)
		move_sel(-1);
	if (down & KEY_ZR)
		move_sel(ROWS);
	if (down & KEY_ZL)
		move_sel(-ROWS);
	if (down & KEY_A) {
		if (saved)
			play_saved();
		else
			play_index(gSel);
	}
	if ((down & KEY_Y) && !saved)
		save_index();

	for (i = 0; i < ROWS; i++) {
		int n = list_off() + i;

		if (!tap(px, py, 0, ROW_Y + i * ROW_H, BOT_W, ROW_H - 2, touched))
			continue;
		if (n >= list_count())
			return;
		/* One tap plays: choose the row and open it. The player
		 * downloads the file by itself when it is not on the card. */
		if (saved) {
			gSavedSel = n;
			play_saved();
		} else {
			gSel = n;
			play_index(gSel);
		}
		return;
	}
	if (tap(px, py, 6, FOOT_Y, 74, 32, touched)) {
		gScreen = SC_HOME;
		return;
	}
	if (tap(px, py, 84, FOOT_Y, 74, 32, touched)) {
		if (saved)
			play_saved();
		else
			play_index(gSel);
		return;
	}
	if (saved) {
		if (tap(px, py, 162, FOOT_Y, 74, 32, touched))
			remove_saved();
		else if (tap(px, py, 240, FOOT_Y, 74, 32, touched))
			gScreen = SC_HOME;
	} else {
		if (tap(px, py, 162, FOOT_Y, 74, 32, touched))
			save_index();
		else if (tap(px, py, 240, FOOT_Y, 74, 32, touched))
			start_json();
	}
}

static int update_check_start(void)
{
	if (gTask != TASK_NONE || job_json(TT_UPDATE_API) != 0)
		return -1;
	gTask = TASK_UPDATE_CHECK;
	gTaskErr[0] = 0;
	return 0;
}

static void update_button(void)
{
	if (gTask != TASK_NONE) {
		status("Please wait for the current download to finish.");
		return;
	}
	if (!gUpdChecked) {
		if (update_check_start() == 0)
			status("Checking for updates...");
		else
			status("The worker is busy. Try again in a moment.");
		return;
	}
	if (!gUpdAvail) {
		status("Tok3DS %s is up to date.", TT_VERSION);
		return;
	}
	snprintf(gListTitle, sizeof(gListTitle), "UPDATE %s", gUpdVer);
	gPrevScreen = SC_SETTINGS;
	gTaskErr[0] = 0;
	gScreen = SC_LOADING;
	gTask = TASK_UPDATE_DL;
	if (job_file(gUpdUrl, TT_UPDATE_PATH, TT_UPDATE_MAX) != 0) {
		gTask = TASK_NONE;
		message("Busy", "The worker is still stopping the last request. "
			"Wait a moment and try again.");
	}
}

static void settings_input(u32 down, int touched, int px, int py)
{
	if (down & KEY_B) {
		gScreen = SC_HOME;
		return;
	}
	if (tap(px, py, 10, 6, 300, 32, touched)) {
		gRegion = (gRegion + 1) % REGION_COUNT;
		if (cfg_save() != 0)
			status("Region: %s. The SD card did not keep it.",
			       kRegions[gRegion]);
		else
			status("Region: %s", kRegions[gRegion]);
		return;
	}
	if (tap(px, py, 10, 44, 300, 32, touched)) {
		gAfter = (gAfter + 1) % AFTER_COUNT;
		if (cfg_save() != 0)
			status("After a video: %s. The SD card did not keep it.",
			       kAfter[gAfter]);
		else
			status("After a video: %s. %s", kAfter[gAfter],
			       kAfterWhy[gAfter]);
		return;
	}
	if (tap(px, py, 10, 82, 300, 32, touched)) {
		gScreen = SC_ACCOUNT;
		return;
	}
	if (tap(px, py, 10, 122, 96, 32, touched)) {
		clear_cache(0);
		status("The cover cache is empty.");
		return;
	}
	if (tap(px, py, 112, 122, 96, 32, touched)) {
		clear_cache(1);
		status("The video cache is empty.");
		return;
	}
	if (tap(px, py, 214, 122, 96, 32, touched)) {
		clear_lists();
		status("The list cache is empty. REFRESH asks again.");
		return;
	}
	if (tap(px, py, 10, 160, 300, 32, touched)) {
		update_button();
		return;
	}
	if (tap(px, py, 10, 198, 300, 30, touched))
		gScreen = SC_HOME;
}

static void message_input(u32 down, int touched, int px, int py)
{
	if (gQuitAfterMsg && ((down & (KEY_A | KEY_B)) ||
	    tap(px, py, 110, 150, 100, 40, touched))) {
		gQuit = 1;
		return;
	}
	if ((down & (KEY_A | KEY_B)) ||
	    tap(px, py, 110, 150, 100, 40, touched)) {
		gRetryWanted = 0;
		gScreen = (gPrevScreen == SC_MESSAGE || gPrevScreen == SC_LOADING)
			  ? SC_HOME : gPrevScreen;
		if (gScreen == SC_LIST && gFeed.n == 0)
			gScreen = SC_HOME;
		if (gScreen == SC_SAVED && gSavedN == 0)
			gScreen = SC_HOME;
	}
}

static void loading_input(u32 down, int touched, int px, int py)
{
	if ((down & KEY_B) || tap(px, py, 110, 100, 100, 40, touched)) {
		gRetryWanted = 0;
		task_cancel();
		gScreen = (gPrevScreen == SC_LOADING) ? SC_HOME : gPrevScreen;
		if (gScreen == SC_LIST && gFeed.n == 0)
			gScreen = SC_HOME;
	}
}

int main(int argc, char **argv)
{
	char err[256];
	int netRc;
	int i;

	(void)argc;
	(void)argv;

	gfxInitDefault();
	C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
	C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
	C2D_Prepare();
	gTop = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
	gBot = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
	gText = C2D_TextBufNew(16384);
	if (!gTop || !gBot || !gText) {
		C2D_Fini();
		C3D_Fini();
		gfxExit();
		return 1;
	}
	osSetSpeedupEnable(true);
	aptSetSleepAllowed(true);

	dirs_make();
	cfg_load();
	saved_load();

	err[0] = 0;
	netRc = net_init(err, sizeof(err));
	(void)net_set_key(gKey);
	if (job_init() != 0)
		message("No background thread",
			"The app needs its worker thread for the network. "
			"Start it again.");
	if (netRc != 0) {
		char text[400];

		snprintf(text, sizeof(text), "%s\n\nConnect to Wi-Fi and start "
			 "the app again.", err[0] ? err : "The network did not start.");
		message("No network", text);
	} else if (err[0]) {
		status("%s", err);
	}
	/* Quiet update check: a failure here stays silent. */
	if (netRc == 0)
		(void)update_check_start();

	for (i = 0; i < 4; i++)
		gArtId[i][0] = 0;

	while (aptMainLoop() && !gQuit) {
		u32 down;
		touchPosition tp;
		int touched;

		hidScanInput();
		down = hidKeysDown();
		hidTouchRead(&tp);
		touched = (down & KEY_TOUCH) != 0;

		switch (gScreen) {
		case SC_HOME:
			home_input(down, touched, tp.px, tp.py);
			break;
		case SC_LIST:
		case SC_SAVED:
			list_input(down, touched, tp.px, tp.py);
			break;
		case SC_LOADING:
			loading_input(down, touched, tp.px, tp.py);
			break;
		case SC_SETTINGS:
			settings_input(down, touched, tp.px, tp.py);
			break;
		case SC_ACCOUNT:
			account_input(down, touched, tp.px, tp.py);
			break;
		case SC_MESSAGE:
			message_input(down, touched, tp.px, tp.py);
			break;
		}
		if (gRetryWanted && osGetTime() >= gRetryAt) {
			gRetryWanted = 0;
			if (gScreen == SC_MESSAGE)
				start_json();
		}
		job_finished();
		cover_tick();
		draw_frame();
	}

	task_cancel();
	job_exit();
	audio_shutdown();
	arts_clear();
	image_exit();
	net_exit();
	C2D_TextBufDelete(gText);
	C2D_Fini();
	C3D_Fini();
	gfxExit();
	return 0;
}
