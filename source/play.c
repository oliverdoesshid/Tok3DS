/*
 * play.c - the video player. See play.h.
 *
 * The decoder gets one access unit at a time, in Annex B form, from the
 * linear memory. It writes the picture at the size of the stream. The CPU
 * copies the rows into a texture sized buffer, the GPU tiles it with one
 * display transfer, and the top screen draws the picture: small beside the
 * caption, or large in the big view.
 *
 * A CIA must meet four conditions for the decoder: the mvd:STD service,
 * the mvd module dependency, a kernel release of 2.44 or later, and the
 * 0x30 memory window for the input. See resources/cia.rsf.
 */
#include "play.h"

#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "app.h"
#include "audio.h"
#include "mp4.h"
#include "tt.h"

/* The audio log keeps only its last lines, so it stays small. */
#define AUDIO_LOG_MAX_BYTES 16384
#define AUDIO_LOG_KEEP      300

#define TOP_W 400
#define TOP_H 240
#define BOT_W 320
#define BOT_H 240

#define C_BG    C2D_Color32(7, 7, 11, 255)
#define C_PANEL C2D_Color32(16, 16, 23, 255)
#define C_TEXT  C2D_Color32(242, 242, 245, 255)
#define C_DIM   C2D_Color32(150, 150, 165, 255)
#define C_CYAN  C2D_Color32(37, 244, 238, 255)
#define C_PINK  C2D_Color32(254, 44, 85, 255)
#define C_BAR   C2D_Color32(40, 40, 52, 255)

static u8 *sRaw;
static u8 *sNal;
static void *sNalNew;      /* sNal in the 0x30 window that MVD reads */
static u32 sNalSize;
static u8 *sOut;
static u8 *sStage;
static u32 sOutSize;
static int sMvdUp;
static u32 sInW, sInH;
static u32 sPicW, sPicH;

static C3D_Tex sTex;
static int sTexUp;
static u32 sTexW, sTexH;
static C2D_TextBuf sBuf;

/* Text that stays the same for the whole video: parse it once, not at
 * every frame. Only the clock is made again, once a second. */
static C2D_TextBuf sStatic;
/* The clock changes only once a second, so make it only then. */
static C2D_TextBuf sTimeBuf;
static u32 sTimeSecs, sTimeTotal;
static int sTimeUp;
static C2D_Text tUser, tName, tStats1, tStats2, tMusic, tSound;
static C2D_Text tCap[9];
static int tCapN;
static C2D_Text tNow, tHelp1, tHelp2, tSound2;
static C2D_Text tPause, tResume, tStop, tNext, tDownload;
static C2D_Text tBig, tNormal;
static C2D_Text tBotPaused, tBotMusic, tBotUser, tBotTitle;
static C2D_Text tTopPaused;
static C2D_Text tTime;

#define VID_TRANSFER_FLAGS \
	(GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(1) | \
	 GX_TRANSFER_RAW_COPY(0) | \
	 GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGB565) | \
	 GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB565) | \
	 GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO))

static u64 now_ms(void)
{
	return osGetTime();
}

static void toggle_pause(int *paused, u64 *pausedAt, u64 *startMs)
{
	*paused = !*paused;
	if (*paused) {
		*pausedAt = now_ms();
		audio_pause(1);
	} else {
		if (*pausedAt) {
			*startMs += now_ms() - *pausedAt;
			*pausedAt = 0;
		}
		audio_pause(0);
	}
}

static void make_static(C2D_Text *t, const char *s)
{
	C2D_TextParse(t, sStatic, s ? s : "");
	C2D_TextOptimize(t);
}

static void draw_fit(C2D_Text *t, float x, float y, float scale, float maxW,
		     u32 color)
{
	float tw = 0.0f;
	float th = 0.0f;

	C2D_TextGetDimensions(t, scale, scale, &tw, &th);
	if (tw <= 0.0f)
		return;
	if (tw > maxW)
		scale *= maxW / tw;
	C2D_DrawText(t, C2D_WithColor, x, y, 0.6f, scale, scale, color);
}

/* The rare text that changes: a note. */
static void draw_now(const char *s, float x, float y, float scale, float maxW,
		     u32 color)
{
	C2D_Text t;
	float tw = 0.0f;
	float th = 0.0f;

	if (!s || !*s)
		return;
	C2D_TextParse(&t, sBuf, s);
	C2D_TextOptimize(&t);
	C2D_TextGetDimensions(&t, scale, scale, &tw, &th);
	if (tw > maxW)
		scale *= maxW / tw;
	C2D_DrawText(&t, C2D_WithColor, x, y, 0.6f, scale, scale, color);
}

static u32 mvd_level(const unsigned char *sps, u32 len)
{
	u32 idc;

	if (!sps || len < 4)
		return MVD_H264_LEVEL_3_1;
	idc = sps[3];
	switch (idc) {
	case 9:  return MVD_H264_LEVEL_1_0B;
	case 10: return MVD_H264_LEVEL_1_0;
	case 11: return MVD_H264_LEVEL_1_1;
	case 12: return MVD_H264_LEVEL_1_2;
	case 13: return MVD_H264_LEVEL_1_3;
	case 20: return MVD_H264_LEVEL_2_0;
	case 21: return MVD_H264_LEVEL_2_1;
	case 22: return MVD_H264_LEVEL_2_2;
	case 30: return MVD_H264_LEVEL_3_0;
	case 31: return MVD_H264_LEVEL_3_1;
	case 32: return MVD_H264_LEVEL_3_2;
	case 40: return MVD_H264_LEVEL_4_0;
	case 41: return MVD_H264_LEVEL_4_1;
	case 42: return MVD_H264_LEVEL_4_2;
	case 50: return MVD_H264_LEVEL_5_0;
	case 51: return MVD_H264_LEVEL_5_1;
	default: break;
	}
	return (idc >= 52) ? MVD_H264_LEVEL_5_2 : MVD_H264_LEVEL_4_0;
}

static u32 align16(u32 v)
{
	return (v + 15u) & ~15u;
}

static u32 next_pow2(u32 v)
{
	u32 p = 16;

	while (p < v && p < 2048)
		p <<= 1;
	return p;
}

static void mvd_stop(void)
{
	if (sMvdUp) {
		mvdstdExit();
		sMvdUp = 0;
	}
	if (sOut) {
		linearFree(sOut);
		sOut = NULL;
	}
	if (sStage) {
		linearFree(sStage);
		sStage = NULL;
	}
}

static void player_free(void)
{
	mvd_stop();
	if (sTexUp) {
		C3D_TexDelete(&sTex);
		sTexUp = 0;
	}
	if (sRaw) {
		free(sRaw);
		sRaw = NULL;
	}
	if (sNal) {
		linearFree(sNal);
		sNal = NULL;
		sNalNew = NULL;
	}
	if (sBuf) {
		C2D_TextBufDelete(sBuf);
		sBuf = NULL;
	}
	if (sStatic) {
		C2D_TextBufDelete(sStatic);
		sStatic = NULL;
	}
	if (sTimeBuf) {
		C2D_TextBufDelete(sTimeBuf);
		sTimeBuf = NULL;
	}
}

/* Start the decoder. The output is the stream size, aligned to 16: that is
 * what the decoder writes, and the GPU scales it for the screen. */
static int mvd_start(const Mp4 *m)
{
	MVDSTD_CalculateWorkBufSizeConfig calc;
	MVDSTD_Config cfg;
	Result rc = (Result)-1;
	u32 size = 0;
	int tries;
	int stride_copy;

	sInW = align16(m->width);
	sInH = align16(m->height);
	sPicW = m->width;
	sPicH = m->height;
	sTexW = next_pow2(sInW);
	sTexH = next_pow2(sInH);
	stride_copy = (sInW != sTexW);

	memset(&calc, 0, sizeof(calc));
	calc.level.enable = 1;
	calc.level.flag = MVD_CALC_WITH_LEVEL_FLAG_ENABLE_CALC |
			  MVD_CALC_WITH_LEVEL_FLAG_ENABLE_EXTRA_OP |
			  MVD_CALC_WITH_LEVEL_FLAG_UNK;
	calc.level.level = (u8)mvd_level(m->sps, m->spsLen);
	calc.width = sInW;
	calc.height = sInH;
	if (R_SUCCEEDED(mvdstdCalculateBufferSize(&calc, &size)) && size > 0)
		size += 0x2000;
	else
		size = MVD_DEFAULT_WORKBUF_SIZE;

	/* mvdstdInit makes the work buffer itself. "Busy" means a dead
	 * session still holds it: wait a moment and try again. */
	for (tries = 0; tries < 4; tries++) {
		rc = mvdstdInit(MVDMODE_VIDEOPROCESSING, MVD_INPUT_H264,
				MVD_OUTPUT_RGB565, size, NULL);
		if (R_SUCCEEDED(rc))
			break;
		if (((u32)rc & 0xFFFF0000u) != 0xD0400000u)
			break;
		svcSleepThread(150 * 1000 * 1000LL);
	}
	if (R_FAILED(rc))
		return -1;
	sMvdUp = 1;

	sOutSize = sInW * sInH * 2;
	sOut = (u8 *)linearMemAlign(sOutSize, 0x1000);
	/* A width that is already a power of two needs no staging copy. */
	if (stride_copy)
		sStage = (u8 *)linearMemAlign((size_t)sTexW * sTexH * 2, 0x1000);
	if (!sOut || (stride_copy && !sStage))
		return -1;
	memset(sOut, 0, sOutSize);
	if (sStage)
		memset(sStage, 0, (size_t)sTexW * sTexH * 2);

	mvdstdGenerateDefaultConfig(&cfg, sInW, sInH, sInW, sInH, NULL,
				    (u32 *)sOut, NULL);
	MVDSTD_SetConfig(&cfg);
	return 0;
}

/* The decoder writes a stride of sInW. The texture wants sTexW. */
static void upload_frame(void)
{
	u32 y;

	if (!sOut || !sTexUp)
		return;
	GSPGPU_InvalidateDataCache(sOut, sOutSize);
	if (sInW == sTexW) {
		/* one GPU transfer, no row copy */
		C3D_SyncDisplayTransfer((u32 *)sOut,
					GX_BUFFER_DIM(sTexW, sInH),
					(u32 *)sTex.data,
					GX_BUFFER_DIM(sTexW, sInH),
					VID_TRANSFER_FLAGS);
		return;
	}
	if (!sStage)
		return;
	for (y = 0; y < sInH; y++) {
		memcpy(sStage + (size_t)y * sTexW * 2,
		       sOut + (size_t)y * sInW * 2,
		       (size_t)sInW * 2);
	}
	GSPGPU_FlushDataCache(sStage, sTexW * sInH * 2);
	C3D_SyncDisplayTransfer((u32 *)sStage, GX_BUFFER_DIM(sTexW, sInH),
				(u32 *)sTex.data, GX_BUFFER_DIM(sTexW, sInH),
				VID_TRANSFER_FLAGS);
}

static int out_blank(void)
{
	u32 i;

	if (!sOut)
		return 1;
	for (i = 0; i < sOutSize; i++) {
		if (sOut[i] != 0)
			return 0;
	}
	return 1;
}

static void send_param(const unsigned char *data, u32 len)
{
	if (!data || len == 0 || !sNal || len + 3 > sNalSize)
		return;
	sNal[0] = 0;
	sNal[1] = 0;
	sNal[2] = 1;
	memcpy(sNal + 3, data, len);
	GSPGPU_FlushDataCache(sNal, len + 3);
	mvdstdProcessVideoFrame(sNalNew, len + 3, 0, NULL);
}

static void draw_video(const Art *cover)
{
	C2D_Image img;
	Tex3DS_SubTexture sub;
	float scale;
	float w, h;

	if (cover && cover->up) {
		C2D_ImageTint tint;
		C2D_Image back = art_image((Art *)cover);

		C2D_PlainImageTint(&tint, C2D_Color32(0, 0, 0, 255), 0.62f);
		C2D_DrawImageAt(back, 0, 0, 0.1f, &tint,
				(float)TOP_W / (float)cover->w,
				(float)TOP_H / (float)cover->h);
	} else {
		C2D_DrawRectSolid(0, 0, 0.1f, TOP_W, TOP_H, C_PANEL);
	}
	C2D_DrawRectSolid(0, 0, 0.2f, TOP_W, TOP_H, C2D_Color32(0, 0, 0, 170));
	C2D_DrawRectSolid(146, 0, 0.3f, TOP_W - 146, TOP_H,
			  C2D_Color32(10, 10, 15, 215));
	C2D_DrawRectSolid(146, 0, 0.4f, 2, TOP_H, C_PINK);

	if (!sTexUp || !sOut)
		return;

	sub.width = (u16)sPicW;
	sub.height = (u16)sPicH;
	sub.left = 0.0f;
	sub.right = (float)sPicW / (float)sTexW;
	sub.top = 1.0f;
	sub.bottom = 1.0f - (float)sPicH / (float)sTexH;
	img.tex = &sTex;
	img.subtex = &sub;

	w = (float)sPicW;
	h = (float)sPicH;
	scale = 140.0f / w;
	if (240.0f / h < scale)
		scale = 240.0f / h;
	C2D_DrawImageAt(img, 6.0f, (TOP_H - h * scale) / 2.0f, 0.5f,
			NULL, scale, scale);
}

/* Big view: the whole top screen for the picture. A portrait video is
 * turned 90 degrees, so the viewer turns the console sideways. */
static void draw_video_big(void)
{
	C2D_Image img;
	Tex3DS_SubTexture sub;
	float scale;
	float cw, ch;

	if (!sTexUp || !sOut)
		return;

	sub.width = (u16)sPicW;
	sub.height = (u16)sPicH;
	sub.left = 0.0f;
	sub.right = (float)sPicW / (float)sTexW;
	sub.top = 1.0f;
	sub.bottom = 1.0f - (float)sPicH / (float)sTexH;
	img.tex = &sTex;
	img.subtex = &sub;

	if (sPicH > sPicW) {
		/* the turned picture is sPicH wide and sPicW high */
		scale = (float)TOP_W / (float)sPicH;
		if ((float)TOP_H / (float)sPicW < scale)
			scale = (float)TOP_H / (float)sPicW;
		C2D_DrawImageAtRotated(img, TOP_W / 2.0f, TOP_H / 2.0f, 0.5f,
				       -1.5707963f, NULL, scale, scale);
	} else {
		scale = (float)TOP_W / (float)sPicW;
		if ((float)TOP_H / (float)sPicH < scale)
			scale = (float)TOP_H / (float)sPicH;
		cw = (float)sPicW * scale;
		ch = (float)sPicH * scale;
		C2D_DrawImageAt(img, (TOP_W - cw) / 2.0f,
				(TOP_H - ch) / 2.0f, 0.5f, NULL, scale, scale);
	}
}

/* Split the caption into lines that fit the panel. */
static int wrap_caption(const char *s, char lines[][96], int maxLines,
			float maxW, float scale)
{
	int n = 0;
	const char *p = s;

	while (p && *p && n < maxLines) {
		const char *end = p;
		char candidate[96];
		float w = 0.0f;
		float h = 0.0f;

		while (*end) {
			const char *word = end;
			size_t len;
			C2D_Text t;

			while (*word == ' ')
				word++;
			end = word;
			while (*end && *end != ' ')
				end++;
			len = (size_t)(end - p);
			if (len >= sizeof(candidate))
				len = sizeof(candidate) - 1;
			memcpy(candidate, p, len);
			candidate[len] = 0;
			C2D_TextParse(&t, sBuf, candidate);
			C2D_TextOptimize(&t);
			C2D_TextGetDimensions(&t, scale, scale, &w, &h);
			if (w > maxW && word > p) {
				end = word;
				break;
			}
			if (w > maxW || *end == 0)
				break;
		}
		if (end == p)
			break;
		{
			size_t len = (size_t)(end - p);

			if (len >= 96)
				len = 95;
			while (len > 0 && ((unsigned char)p[len] & 0xC0) == 0x80)
				len--;
			memcpy(lines[n], p, len);
			lines[n][len] = 0;
			while (len > 0 && lines[n][len - 1] == ' ')
				lines[n][--len] = 0;
			n++;
		}
		p = end;
		while (*p == ' ')
			p++;
	}
	return n;
}

static u32 key_before(const Mp4 *m, u32 sample)
{
	u32 i = sample;

	while (i > 0 && !mp4_is_key(m, i))
		i--;
	return i;
}

int play_available(void)
{
	static int known;
	static int yes;

	if (!known) {
		bool isNew = false;

		if (R_FAILED(APT_CheckNew3DS(&isNew)))
			isNew = false;
		yes = isNew ? 1 : 0;
		known = 1;
	}
	return yes;
}

static void draw_top(const Art *cover, u32 ms, u32 totalMs, int paused,
		     const char *note, int big)
{
	char line[180];
	u32 secs = ms / 1000;
	float frac = totalMs ? (float)ms / (float)totalMs : 0.0f;
	int i;

	C2D_DrawRectSolid(0, 0, 0.0f, TOP_W, TOP_H, C_BG);

	/* The bottom screen uses the same clock in both views. */
	if (!sTimeUp || secs != sTimeSecs || totalMs != sTimeTotal) {
		u32 tsecs = totalMs / 1000;

		C2D_TextBufClear(sTimeBuf);
		snprintf(line, sizeof(line), "%lu:%02lu / %lu:%02lu",
			 (unsigned long)(secs / 60), (unsigned long)(secs % 60),
			 (unsigned long)(tsecs / 60), (unsigned long)(tsecs % 60));
		C2D_TextParse(&tTime, sTimeBuf, line);
		C2D_TextOptimize(&tTime);
		sTimeSecs = secs;
		sTimeTotal = totalMs;
		sTimeUp = 1;
	}

	if (big) {
		draw_video_big();
		if (!sTexUp || !sOut)
			draw_now("Preparing the video...", 8, 8, 0.45f, 220,
				 C_DIM);
		if (paused) {
			/* two bars read in any direction */
			C2D_DrawRectSolid(190, 100, 0.9f, 8, 40, C_PINK);
			C2D_DrawRectSolid(202, 100, 0.9f, 8, 40, C_PINK);
		}
		if (note && note[0]) {
			/* dark strip, so the note reads over a bright frame */
			C2D_DrawRectSolid(0, 218, 0.75f, TOP_W, 18, C_BG);
			draw_now(note, 8, 222, 0.34f, 200, C_TEXT);
		}
		C2D_DrawRectSolid(0, TOP_H - 3, 0.7f, TOP_W, 3, C_BAR);
		if (frac < 0.0f)
			frac = 0.0f;
		if (frac > 1.0f)
			frac = 1.0f;
		C2D_DrawRectSolid(0, TOP_H - 3, 0.8f, TOP_W * frac, 3,
				  C_PINK);
		return;
	}

	draw_video(cover);
	draw_fit(&tUser, 154, 5, 0.5f, 236, C_CYAN);
	draw_fit(&tName, 154, 21, 0.4f, 236, C_DIM);
	for (i = 0; i < tCapN; i++)
		draw_fit(&tCap[i], 154, 38.0f + i * 13.0f, 0.43f, 238, C_TEXT);
	draw_fit(&tStats1, 154, 171, 0.42f, 238, C_DIM);
	draw_fit(&tStats2, 154, 185, 0.42f, 238, C_DIM);
	draw_fit(&tMusic, 154, 200, 0.38f, 238, C_DIM);
	draw_fit(&tSound, 154, 220, 0.32f, 238, C_DIM);
	draw_fit(&tTime, 8, 218, 0.45f, 132, C_TEXT);
	if (paused)
		draw_fit(&tTopPaused, 8, 188, 0.8f, 120, C_PINK);
	if (note && note[0])
		draw_now(note, 8, 230, 0.34f, 132, C_DIM);

	C2D_DrawRectSolid(0, TOP_H - 3, 0.7f, TOP_W, 3, C_BAR);
	if (frac < 0.0f)
		frac = 0.0f;
	if (frac > 1.0f)
		frac = 1.0f;
	C2D_DrawRectSolid(0, TOP_H - 3, 0.8f, TOP_W * frac, 3, C_PINK);
}

static void button_t(float x, float y, float w, float h, C2D_Text *t)
{
	float tw, th;
	float scale = 0.44f;

	/* A narrow button shrinks its label instead of overhanging. */
	C2D_TextGetDimensions(t, scale, scale, &tw, &th);
	if (tw > w - 8.0f) {
		scale *= (w - 8.0f) / tw;
		C2D_TextGetDimensions(t, scale, scale, &tw, &th);
	}
	C2D_DrawRectSolid(x, y, 0.1f, w, h, C_PANEL);
	C2D_DrawRectSolid(x, y + h - 2, 0.2f, w, 2, C_BAR);
	C2D_DrawText(t, C2D_WithColor, x + (w - tw) / 2.0f,
		     y + (h - th) / 2.0f + 1.0f, 0.5f, scale, scale, C_TEXT);
}

static void save_note(char *note, size_t cap)
{
	int sr = app_save_current();

	if (sr == 0)
		snprintf(note, cap, "Downloaded to Saved.");
	else if (sr == 1)
		snprintf(note, cap, "Already downloaded.");
	else if (sr == -1)
		snprintf(note, cap, "Saved is full.");
	else if (sr == -3)
		snprintf(note, cap, "The list did not save.");
	else
		snprintf(note, cap, "The download failed.");
}

static void draw_bot(u32 ms, u32 totalMs, int paused, int big)
{
	float frac = totalMs ? (float)ms / (float)totalMs : 0.0f;

	C2D_DrawRectSolid(0, 0, 0.0f, BOT_W, BOT_H, C_BG);
	C2D_DrawRectSolid(0, 0, 0.1f, BOT_W, 30, C_PANEL);
	draw_fit(&tNow, 8, 8, 0.45f, 100, C_PINK);
	draw_fit(&tTime, 232, 8, 0.45f, 80, C_DIM);

	draw_fit(&tBotUser, 8, 35, 0.45f, 300, C_CYAN);
	draw_fit(&tBotTitle, 8, 51, 0.4f, 304, C_TEXT);

	C2D_DrawRectSolid(8, 72, 0.1f, 304, 6, C_BAR);
	if (frac < 0.0f)
		frac = 0.0f;
	if (frac > 1.0f)
		frac = 1.0f;
	C2D_DrawRectSolid(8, 72, 0.2f, 304 * frac, 6, C_PINK);

	button_t(8, 92, 58, 34, paused ? &tResume : &tPause);
	button_t(70, 92, 58, 34, &tStop);
	button_t(132, 92, 58, 34, &tDownload);
	button_t(194, 92, 58, 34, big ? &tNormal : &tBig);
	button_t(256, 92, 58, 34, &tNext);

	draw_fit(&tHelp1, 8, 140, 0.42f, 304, C_DIM);
	draw_fit(&tHelp2, 8, 158, 0.42f, 304, C_DIM);
	draw_fit(&tSound2, 8, 182, 0.4f, 304, C_DIM);
	if (paused)
		draw_fit(&tBotPaused, 8, 210, 0.55f, 120, C_PINK);
	else
		draw_fit(&tBotMusic, 8, 210, 0.4f, 304, C_DIM);
}

/* One full frame, so a slow SD copy does not look like a crash. */
static void draw_once(const Art *cover, C3D_RenderTarget *top,
		      C3D_RenderTarget *bot, u32 shownMs, u32 totalMs,
		      int paused, int big, const char *note)
{
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	C2D_SceneBegin(top);
	C2D_TextBufClear(sBuf);
	draw_top(cover, shownMs, totalMs, paused, note, big);
	C2D_SceneBegin(bot);
	draw_bot(shownMs, totalMs, paused, big);
	C3D_FrameEnd(0);
}

static void save_now(const Art *cover, C3D_RenderTarget *top,
		     C3D_RenderTarget *bot, u32 shownMs, u32 totalMs,
		     int paused, int big, char *note, size_t cap)
{
	snprintf(note, cap, "Downloading to Saved...");
	draw_once(cover, top, bot, shownMs, totalMs, paused, big, note);
	save_note(note, cap);
}

/* A download blocks the loop: pause the sound, then move the clock past
 * the wait so the picture and the sound stay together. */
static void save_block(const Art *cover, C3D_RenderTarget *top,
		       C3D_RenderTarget *bot, u32 shownMs, u32 totalMs,
		       int paused, int big, char *note, size_t cap, u64 *startMs)
{
	u64 t0 = now_ms();
	int wasPaused = paused;

	if (!wasPaused)
		audio_pause(1);
	save_now(cover, top, bot, shownMs, totalMs, paused, big, note, cap);
	if (!wasPaused) {
		*startMs += now_ms() - t0;
		audio_pause(0);
	}
}

/* Append one diagnostic line to the audio log. When the file passes
 * AUDIO_LOG_MAX_BYTES, rewrite it with only its last AUDIO_LOG_KEEP
 * lines, so it stays small after many plays. */
static void audio_log_line(const AudioDiag *ad)
{
	char line[96];
	struct stat st;
	FILE *f;
	long sz;
	char *buf;
	char *p;
	int n;

	snprintf(line, sizeof(line),
		 "be=%u set=%u first=%u rate=%u ch=%u err=%u\n",
		 (unsigned)ad->backend, (unsigned)ad->firstResultSet,
		 (unsigned)ad->firstResult, (unsigned)ad->rate,
		 (unsigned)ad->channels, (unsigned)ad->errorCount);
	f = fopen(TT_AUDIO_LOG, "a");
	if (!f)
		return;
	fputs(line, f);
	fclose(f);

	if (stat(TT_AUDIO_LOG, &st) != 0 || st.st_size < AUDIO_LOG_MAX_BYTES)
		return;
	sz = (long)st.st_size;
	buf = (char *)malloc((size_t)sz + 1);
	if (!buf) {
		/* A very large old log: clear it, so trimming resumes from
		 * an empty file on the next play. */
		f = fopen(TT_AUDIO_LOG, "wb");
		if (f)
			fclose(f);
		return;
	}
	f = fopen(TT_AUDIO_LOG, "rb");
	if (!f || fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
		if (f)
			fclose(f);
		free(buf);
		return;
	}
	fclose(f);
	buf[sz] = 0;

	/* Walk back to the start of the last AUDIO_LOG_KEEP lines. */
	p = buf + sz;
	n = 0;
	while (p > buf && n <= AUDIO_LOG_KEEP) {
		p--;
		if (*p == '\n')
			n++;
	}
	if (p > buf) {
		p++;
		f = fopen(TT_AUDIO_LOG, "wb");
		if (f) {
			fwrite(p, 1, (size_t)(buf + sz - p), f);
			fclose(f);
		}
	}
	free(buf);
}

int play_video(const char *path, const TtVideo *v, const Art *cover,
	       C3D_RenderTarget *top, C3D_RenderTarget *bot)
{
	Mp4 m;
	u32 i;
	u32 totalMs;
	u64 startMs;
	int paused = 0;
	int big = 1;
	int rc;
	int result = PLAY_END;
	int firstFrame = 1;
	int late = 0;
	int blankChecked = 0;
	int diagLogged = 0;
	u32 shownMs = 0;
	char note[96];
	char capLines[9][96];
	int capCount = 0;
	u32 down;
	int au;
	int audioOn;
	u64 pausedAt = 0;
	u64 loopLast;

	if (!path || !top || !bot || !v)
		return PLAY_NOREAD;
	if (!play_available())
		return PLAY_NOMVD;
	memset(&m, 0, sizeof(m));
	rc = mp4_open(&m, path);
	if (rc != 0)
		return (rc == MP4_ERR_NOVIDEO) ? PLAY_NOPLAY : PLAY_NOREAD;
	/* MVD and the 3DS texture limit stop at 1024 pixels a side. */
	if (m.width > 1024 || m.height > 1024) {
		mp4_close(&m);
		return PLAY_TOOBIG;
	}
	/* With no samples the loop never reads input, so REPEAT would
	 * restart it forever. */
	if (m.sampleCount == 0) {
		mp4_close(&m);
		return PLAY_NOPLAY;
	}

	/* Sound is optional: a failure here leaves a silent video. */
	au = audio_open(&m);
	audioOn = (au == 1);

	sBuf = C2D_TextBufNew(4096);
	sStatic = C2D_TextBufNew(8192);
	sTimeBuf = C2D_TextBufNew(1024);
	sTimeUp = 0;
	if (!sBuf || !sStatic || !sTimeBuf) {
		audio_close();
		mp4_close(&m);
		player_free();
		return PLAY_NOREAD;
	}
	totalMs = m.timescale ? (u32)((u64)m.duration * 1000u / m.timescale) : 0;
	capCount = wrap_caption(v->title, capLines, 9, 238.0f, 0.43f);
	C2D_TextBufClear(sBuf);
	{
		char line[180];
		char count[24];
		char count2[24];
		int k;

		snprintf(line, sizeof(line), "@%s",
			 v->user[0] ? v->user : "tok3ds");
		make_static(&tUser, line);
		make_static(&tName, v->name[0] ? v->name : "TikTok on 3DS");
		for (k = 0; k < capCount; k++)
			make_static(&tCap[k], capLines[k]);
		tCapN = capCount;

		tt_format_count(v->plays, count, sizeof(count));
		tt_format_count(v->likes, count2, sizeof(count2));
		snprintf(line, sizeof(line), "%s plays   %s likes", count, count2);
		make_static(&tStats1, line);
		tt_format_count(v->comments, count, sizeof(count));
		tt_format_count(v->shares, count2, sizeof(count2));
		snprintf(line, sizeof(line), "%s comments   %s shares", count,
			 count2);
		make_static(&tStats2, line);
		if (v->music[0])
			snprintf(line, sizeof(line), "music: %s", v->music);
		else
			line[0] = 0;
		make_static(&tMusic, line);
		if (audioOn)
			make_static(&tSound, "SOUND ON - AAC audio");
		else if (!m.hasAudio)
			make_static(&tSound, "SOUND OFF - no sound track");
		else
			make_static(&tSound,
				    "SOUND OFF - the audio did not start");

		snprintf(line, sizeof(line), "@%s",
			 v->user[0] ? v->user : "tok3ds");
		make_static(&tBotUser, line);
		make_static(&tBotTitle, v->title[0] ? v->title : "");
		make_static(&tBotMusic, v->music[0] ? v->music : "Tok3DS");
		make_static(&tNow, "NOW PLAYING");
		make_static(&tHelp1,
			    "A pause   B stop   X view   Y download   R next   L prev");
		make_static(&tHelp2, "LEFT / RIGHT  jump 10 seconds");
		if (audioOn)
			make_static(&tSound2, "Sound: on. AAC audio plays.");
		else if (!m.hasAudio)
			make_static(&tSound2,
				    "Sound: off. This video has no sound track.");
		else
			make_static(&tSound2,
				    "Sound: off. The audio decoder did not start.");
		make_static(&tPause, "PAUSE");
		make_static(&tResume, "RESUME");
		make_static(&tStop, "STOP");
		make_static(&tNext, "NEXT");
		make_static(&tDownload, "DOWNLOAD");
		make_static(&tBig, "BIG");
		make_static(&tNormal, "NORMAL");
		make_static(&tBotPaused, "Paused");
		make_static(&tTopPaused, "PAUSED");
	}

	sRaw = (u8 *)malloc(m.maxSample + 16);
	sNalSize = m.maxSample + 64 * 1024;
	sNal = (u8 *)linearMemAlign(sNalSize, 0x1000);
	if (!sRaw || !sNal) {
		audio_close();
		mp4_close(&m);
		player_free();
		return PLAY_NOREAD;
	}
	/* MVD reads the input in the 0x30 window of a New 3DS. libctru only
	 * converts the physical address, so the virtual one is done here. */
	sNalNew = osConvertOldLINEARMemToNew(sNal);

	if (mvd_start(&m) != 0) {
		audio_close();
		mp4_close(&m);
		player_free();
		return PLAY_NOMVD;
	}
	if (!C3D_TexInit(&sTex, (u16)sTexW, (u16)sTexH, GPU_RGB565)) {
		audio_close();
		mp4_close(&m);
		player_free();
		return PLAY_NOREAD;
	}
	sTexUp = 1;
	C3D_TexSetFilter(&sTex, GPU_LINEAR, GPU_LINEAR);
	send_param(m.sps, m.spsLen);
	send_param(m.pps, m.ppsLen);

	startMs = now_ms();
	loopLast = startMs;
	i = 0;
	note[0] = 0;

	while (i < m.sampleCount) {
		long n;
		long ab;
		Result prc;
		u64 loopNow = now_ms();

		/* The Home Menu can stop us for a while. Move the clock and
		 * rebuild the sound ring at the last picture. */
		if (!paused && audioOn && loopNow > loopLast + 1000) {
			startMs += loopNow - loopLast;
			audio_seek(shownMs);
			audio_pause(0);
		}
		loopLast = loopNow;

		hidScanInput();
		if (!aptMainLoop()) {
			result = PLAY_STOP;
			break;
		}
		down = hidKeysDown();
		if (down & KEY_B) {
			result = PLAY_STOP;
			break;
		}
		if (down & KEY_A)
			toggle_pause(&paused, &pausedAt, &startMs);
		if (down & KEY_R) {
			result = PLAY_NEXT;
			break;
		}
		if (down & KEY_L) {
			result = PLAY_PREV;
			break;
		}
		if (down & KEY_X)
			big = !big;
		if (down & KEY_Y) {
			save_block(cover, top, bot, shownMs, totalMs, paused, big,
				   note, sizeof(note), &startMs);
			loopLast = now_ms();
		}
		if (down & KEY_TOUCH) {
			touchPosition tp;

			hidTouchRead(&tp);
			if (tp.px >= 8 && tp.px < 66 && tp.py >= 92 && tp.py < 126) {
				toggle_pause(&paused, &pausedAt, &startMs);
				continue;
			}
			if (tp.px >= 70 && tp.px < 128 && tp.py >= 92 && tp.py < 126) {
				result = PLAY_STOP;
				break;
			}
			if (tp.px >= 132 && tp.px < 190 && tp.py >= 92 &&
			    tp.py < 126) {
				save_block(cover, top, bot, shownMs, totalMs, paused,
					   big, note, sizeof(note), &startMs);
				loopLast = now_ms();
				continue;
			}
			if (tp.px >= 194 && tp.px < 252 && tp.py >= 92 &&
			    tp.py < 126) {
				big = !big;
				continue;
			}
			if (tp.px >= 256 && tp.px < 314 && tp.py >= 92 &&
			    tp.py < 126) {
				result = PLAY_NEXT;
				break;
			}
		}
		if (down & (KEY_LEFT | KEY_RIGHT)) {
			u32 here = mp4_sample_ms(&m, i);
			u32 want = (down & KEY_RIGHT) ? here + 10000
						     : (here > 10000 ? here - 10000 : 0);
			u32 s = key_before(&m, mp4_sample_at(&m, want));

			/* a fresh decoder is the clean way to jump */
			mvd_stop();
			if (mvd_start(&m) != 0) {
				result = PLAY_NOMVD;
				break;
			}
			send_param(m.sps, m.spsLen);
			send_param(m.pps, m.ppsLen);
			i = s;
			startMs = now_ms() - (u64)mp4_sample_ms(&m, i);
			if (audioOn)
				audio_seek(mp4_sample_ms(&m, i));
			firstFrame = 1;
			late = 0;
			loopLast = now_ms();
			continue;
		}

		if (paused) {
			C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
			C2D_SceneBegin(top);
			C2D_TextBufClear(sBuf);
			draw_top(cover, shownMs, totalMs, 1, note, big);
			C2D_SceneBegin(bot);
			draw_bot(shownMs, totalMs, 1, big);
			C3D_FrameEnd(0);
			svcSleepThread(30000000LL);
			continue;
		}

		n = mp4_sample(&m, i, sRaw, m.maxSample + 16);
		if (n <= 0) {
			result = PLAY_NOREAD;
			break;
		}
		ab = mp4_annexb(sRaw, (size_t)n, m.nalLenSize, sNal, sNalSize);
		if (ab <= 0) {
			i++;
			continue;
		}
		GSPGPU_FlushDataCache(sNal, (u32)ab);
		prc = mvdstdProcessVideoFrame(sNalNew, (size_t)ab, 0, NULL);
		if (!MVD_CHECKNALUPROC_SUCCESS(prc)) {
			i++;
			continue;
		}
		if (firstFrame) {
			/* the decoder needs a second look at the first unit */
			mvdstdProcessVideoFrame(sNalNew, (size_t)ab, 0, NULL);
			firstFrame = 0;
			/* Start the sound with this picture, or resume it after a
			 * seek; the clock starts at the same moment. */
			if (audioOn) {
				audio_start();
				audio_pause(0);
				/* Do not say the sound is on until PCM waits in
				 * the ring. A decoder that opened but made no sound
				 * gets the silent message. */
				if (!audio_playing()) {
					audioOn = 0;
					audio_pause(1);
					make_static(&tSound,
						    "SOUND OFF - the audio did not start");
					make_static(&tSound2,
						    "Sound: off. The audio decoder did not start.");
				}
			}
			if (au != 0 && !diagLogged) {
				AudioDiag ad;

				diagLogged = 1;
				audio_get_diag(&ad);
				audio_log_line(&ad);
			}
			startMs = now_ms() - (u64)mp4_sample_ms(&m, i);
		}
		{
			Result rrc = mvdstdRenderVideoFrame(NULL, true);
			int guard = 0;

			while (rrc == MVD_STATUS_BUSY && guard++ < 200)
				rrc = mvdstdRenderVideoFrame(NULL, true);
		}

		shownMs = mp4_sample_ms(&m, i);
		if (now_ms() > startMs + shownMs + 80ULL) {
			if (late < 6) {
				late++;
				i++;
				continue;
			}
			startMs = now_ms() - shownMs;
		}
		late = 0;

		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		upload_frame();
		/* Look once. A full scan of the picture costs too much to do at
		 * every frame; upload_frame() has just invalidated the cache, so
		 * these bytes are the decoder's output. */
		if (!blankChecked && i > 20) {
			blankChecked = 1;
			if (out_blank())
				snprintf(note, sizeof(note),
					 "The decoder did not draw a picture.");
		}
		C2D_SceneBegin(top);
		C2D_TextBufClear(sBuf);
		draw_top(cover, shownMs, totalMs, 0, note, big);
		C2D_SceneBegin(bot);
		draw_bot(shownMs, totalMs, 0, big);
		C3D_FrameEnd(0);
		audio_pump();
		i++;
		{
			u64 due = startMs + (u64)mp4_sample_ms(&m, i);
			u64 now = now_ms();

			if (due > now + 1ULL) {
				u64 wait = due - now;

				if (wait > 100ULL)
					wait = 100ULL;
				svcSleepThread((s64)(wait * 1000000ULL));
			}
		}
	}

	audio_close();
	mp4_close(&m);
	player_free();
	return result;
}
