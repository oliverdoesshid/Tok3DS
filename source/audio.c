/*
 * audio.c - the sound of a video. See audio.h.
 *
 * OpenDSP supplies an AAC decoder and its own DSP firmware, so the app
 * needs no dspfirm.cdc file. HE-AAC plays its LC core: mono at half the
 * stated rate. The decoder reads one ADTS frame at a time; mp4.c puts that
 * header in front of each AAC sample.
 *
 * A ring of four linear wave buffers feeds ndsp. A worker thread decodes
 * into the ring, so decode cost stays off the picture path; one buffer
 * holds about 0.19 s at 22050 Hz, so a slow frame does not empty it.
 *
 * OpenDSP and the wave buffers stay up for the whole app run. A new
 * video closes only its decoder and its queue, so it loads no firmware
 * and reserves no linear memory again.
 */
#include "audio.h"

#include <3ds.h>
#include <stdlib.h>
#include <string.h>

#include <opendsp.h>
#include <opendsp/aac.h>

#define A_CHN    0
#define A_BUFS   4
#define A_FRAMES 4096

typedef struct {
	s16 *pcm;             /* A_FRAMES frames, in linear memory */
	ndspWaveBuf wb;
	int frames;
	int queued;
} ABuf;

static ABuf sBuf[A_BUFS];
static opendspAacDecoder *sDec;
static Mp4 *sMp4;
static unsigned char *sIn;
static unsigned char *sAdts;
static s16 *sPcm;
static u32 sInCap;
static u32 sNext;
static u32 sRate;
static int sCh;
static int sUp;
static int sStarted;
static int sPaused;
static int sQueued;
static int sDspUp;     /* OpenDSP started; stays up until the app exits */

/* The decode worker. It alone calls the decoder and fills the ring.
 * The main thread sets flags under sLock and signals sWorkEv. sGen
 * changes on seek and close, so a buffer decoded for the old position
 * is dropped instead of queued. */
static LightLock sLock;
static LightEvent sWorkEv;
static Thread sWorkerThread;
static int sWorkerUp;
static int sThreadStop;
static int sWorkerBusy;
static u32 sGen;
static int sSeekPending;
static u32 sSeekMs;

static void audio_worker(void *arg);

static void wake_worker(void)
{
	if (sWorkerUp)
		LightEvent_Signal(&sWorkEv);
}

/* the sound test record of the current video */
static uint32_t sDiagFirstResult;
static int sDiagFirstSet;
static uint32_t sDiagRate;
static uint32_t sDiagCh;
static uint32_t sDiagErrs;

static void diag_reset(void)
{
	sDiagFirstResult = 0;
	sDiagFirstSet = 0;
	sDiagRate = 0;
	sDiagCh = 0;
	sDiagErrs = 0;
}

void audio_get_diag(AudioDiag *d)
{
	if (!d)
		return;
	memset(d, 0, sizeof(*d));
	d->backend = sDec ? opendspAacGetBackend(sDec) : 0;
	d->firstResultSet = sDiagFirstSet ? 1 : 0;
	d->firstResult = sDiagFirstResult;
	d->rate = sDiagRate;
	d->channels = sDiagCh;
	d->errorCount = sDiagErrs;
}

static void free_pcm(void)
{
	int i;

	for (i = 0; i < A_BUFS; i++) {
		if (sBuf[i].pcm) {
			linearFree(sBuf[i].pcm);
			sBuf[i].pcm = NULL;
		}
	}
}

/* Stop this video's sound. OpenDSP and the wave buffers stay ready: the
 * next video must not load the DSP firmware again. */
void audio_close(void)
{
	int i;

	if (sWorkerUp) {
		LightLock_Lock(&sLock);
		sGen++;
		sUp = 0;
		sStarted = 0;
		sPaused = 1;
		LightLock_Unlock(&sLock);
		wake_worker();
		while (sWorkerBusy)
			svcSleepThread(500000LL);
	}
	if (sDec) {
		ndspChnSetPaused(A_CHN, true);
		ndspChnWaveBufClear(A_CHN);
		opendspAacClose(sDec);
		sDec = NULL;
	}
	for (i = 0; i < A_BUFS; i++) {
		sBuf[i].queued = 0;
		sBuf[i].frames = 0;
		sBuf[i].wb.nsamples = 0;
	}
	free(sIn);
	sIn = NULL;
	free(sAdts);
	sAdts = NULL;
	free(sPcm);
	sPcm = NULL;
	sMp4 = NULL;
	sInCap = 0;
	sNext = 0;
	sRate = 0;
	sCh = 0;
	sStarted = 0;
	sPaused = 0;
	sQueued = 0;
}

/* The app exits: stop ndsp and give the wave buffers back. */
void audio_shutdown(void)
{
	audio_close();
	if (sWorkerUp) {
		LightLock_Lock(&sLock);
		sThreadStop = 1;
		LightLock_Unlock(&sLock);
		wake_worker();
		threadJoin(sWorkerThread, U64_MAX);
		threadFree(sWorkerThread);
		sWorkerUp = 0;
	}
	if (sDspUp) {
		opendspExit();
		sDspUp = 0;
	}
	free_pcm();
}

/* Open the AAC decoder. A dead DSP session makes this fail: start OpenDSP
 * again once, then retry. */
static int decoder_open(const opendspAacConfig *cfg)
{
	Result rc = opendspAacOpen(&sDec, cfg);

	if (R_SUCCEEDED(rc))
		return 0;
	sDec = NULL;
	if (!sDspUp)
		return -1;
	opendspExit();
	sDspUp = 0;
	if (R_FAILED(opendspInit()))
		return -1;
	sDspUp = 1;
	rc = opendspAacOpen(&sDec, cfg);
	if (R_SUCCEEDED(rc))
		return 0;
	sDec = NULL;
	return -1;
}

/* OpenDSP first; it replaces ndspInit() and carries its own firmware. */
int audio_open(Mp4 *m)
{
	opendspAacConfig cfg;
	Result rc;
	int i;

	audio_close();
	diag_reset();
	if (!m || !m->audioAac || m->aSampleCount == 0 ||
	    m->aMaxSample == 0)
		return 0;
	sMp4 = m;
	sInCap = m->aMaxSample;
	sIn = (unsigned char *)malloc(sInCap);
	sAdts = (unsigned char *)malloc(sInCap + 7);
	sPcm = (s16 *)malloc(sizeof(s16) * A_FRAMES * 2);
	if (!sIn || !sAdts || !sPcm) {
		audio_close();
		return -1;
	}
	if (!sDspUp) {
		rc = opendspInit();
		if (R_FAILED(rc)) {
			audio_close();
			return -1;
		}
		sDspUp = 1;
	}
	sUp = 1;
	/* The DSP AAC decoder takes at most 2048 bytes including the ADTS
	 * header. Larger samples use the ARM11 decoder. */
	memset(&cfg, 0, sizeof(cfg));
	cfg.struct_size = sizeof(cfg);
	cfg.backend = (sInCap + 7 > 2048) ? OPENDSP_AAC_BACKEND_ARM11 :
					    OPENDSP_AAC_BACKEND_AUTO;
	if (decoder_open(&cfg) != 0) {
		/* The retry may have stopped ndsp. */
		sUp = 0;
		audio_close();
		return -1;
	}
	sRate = m->aRate ? m->aRate : 44100;
	sCh = (m->aChannels == 1) ? 1 : 2;
	ndspSetOutputMode(NDSP_OUTPUT_STEREO);
	ndspChnSetInterp(A_CHN, NDSP_INTERP_LINEAR);
	ndspChnSetFormat(A_CHN, sCh == 1 ? NDSP_FORMAT_MONO_PCM16 :
					    NDSP_FORMAT_STEREO_PCM16);
	ndspChnSetRate(A_CHN, (float)sRate);
	ndspSetMasterVol(1.0f);
	ndspChnSetPaused(A_CHN, true);

	for (i = 0; i < A_BUFS; i++) {
		if (!sBuf[i].pcm) {
			sBuf[i].pcm = (s16 *)linearMemAlign(
				A_FRAMES * 2 * sizeof(s16), 0x40);
			if (!sBuf[i].pcm) {
				audio_close();
				return -1;
			}
		}
		memset(sBuf[i].pcm, 0, A_FRAMES * 2 * sizeof(s16));
		memset(&sBuf[i].wb, 0, sizeof(sBuf[i].wb));
		sBuf[i].wb.data_vaddr = sBuf[i].pcm;
		sBuf[i].wb.nsamples = 0;
		sBuf[i].frames = 0;
		sBuf[i].queued = 0;
	}
	if (!sWorkerUp) {
		LightLock_Init(&sLock);
		LightEvent_Init(&sWorkEv, RESET_ONESHOT);
		sThreadStop = 0;
		sWorkerBusy = 0;
		sWorkerThread = threadCreate(audio_worker, NULL, 64 * 1024,
					   0x3d, -1, false);
		if (!sWorkerThread) {
			audio_close();
			return -1;
		}
		sWorkerUp = 1;
	}
	return 1;
}

/* Decode samples until the buffer holds maxFrames frames. */
static int decode_into(s16 *out, int maxFrames)
{
	int frames = 0;

	while (frames < maxFrames && sNext < sMp4->aSampleCount) {
		size_t used = 0, got = 0;
		opendspAacInfo info;
		Result r;
		long n;
		int alen;

		n = mp4_audio_sample(sMp4, sNext, sIn, sInCap);
		if (n <= 0) {
			sDiagErrs++;
			sNext++;
			continue;
		}
		alen = mp4_audio_adts(sMp4, sIn, (size_t)n, sAdts,
				      sInCap + 7);
		if (alen <= 0) {
			sDiagErrs++;
			sNext++;
			continue;
		}
		memset(&info, 0, sizeof(info));
		r = opendspAacDecode(sDec, sAdts, (size_t)alen, &used, sPcm,
				     A_FRAMES, &got, &info);
		/* These consume nothing: try the same frame again later. */
		if (r == OPENDSP_AAC_ERR_NEED_MORE_DATA ||
		    r == OPENDSP_AAC_ERR_OUTPUT_TOO_SMALL ||
		    r == OPENDSP_AAC_ERR_BUSY)
			return frames;
		if (r == OPENDSP_AAC_ERR_TIMEOUT) {
			sDiagErrs++;
			opendspAacReset(sDec);
			return frames;
		}
		sNext++;
		if (!sDiagFirstSet) {
			sDiagFirstSet = 1;
			sDiagFirstResult = (uint32_t)r;
			if (info.sample_rate)
				sDiagRate = info.sample_rate;
			if (info.channels >= 1 && info.channels <= 2)
				sDiagCh = info.channels;
		}
		if (R_FAILED(r)) {
			sDiagErrs++;
			continue;
		}
		if (info.flags & OPENDSP_AAC_INFO_DISCONTINUITY)
			opendspAacReset(sDec);
		if (info.sample_rate && (int)info.sample_rate != (int)sRate) {
			sRate = info.sample_rate;
			ndspChnSetRate(A_CHN, (float)sRate);
		}
		if (info.channels == 1 || info.channels == 2) {
			if ((int)info.channels != sCh) {
				sCh = (int)info.channels;
				ndspChnSetFormat(A_CHN,
					sCh == 1 ? NDSP_FORMAT_MONO_PCM16 :
						   NDSP_FORMAT_STEREO_PCM16);
			}
		}
		if (sCh == 0)
			sCh = 2;
		if (got == 0)
			continue;
		if (got > (size_t)(maxFrames - frames))
			got = (size_t)(maxFrames - frames);
		memcpy(out + (size_t)frames * (size_t)sCh, sPcm,
		       got * (size_t)sCh * sizeof(s16));
		frames += (int)got;
	}
	return frames;
}

/* Decode and queue the free buffers. Worker thread only. Returns how
 * many were queued. A seek or close during a decode drops that buffer:
 * its generation no longer matches. */
static int fill_all(void)
{
	int i;
	int added = 0;

	for (i = 0; i < A_BUFS; i++) {
		ABuf *b = &sBuf[i];
		int frames;
		u32 gen;

		LightLock_Lock(&sLock);
		if (!sUp || !sDec || sSeekPending) {
			LightLock_Unlock(&sLock);
			break;
		}
		if (b->queued) {
			if (b->wb.status == NDSP_WBUF_FREE ||
			    b->wb.status == NDSP_WBUF_DONE) {
				b->queued = 0;
				if (sQueued > 0)
					sQueued--;
			} else {
				LightLock_Unlock(&sLock);
				continue;
			}
		}
		if (sNext >= sMp4->aSampleCount) { /* end of the track */
			LightLock_Unlock(&sLock);
			break;
		}
		gen = sGen;
		LightLock_Unlock(&sLock);

		frames = decode_into(b->pcm, A_FRAMES);

		LightLock_Lock(&sLock);
		if (sUp && sDec && gen == sGen && !b->queued && frames > 0) {
			b->frames = frames;
			DSP_FlushDataCache(b->pcm,
					   (u32)frames * (u32)sCh * sizeof(s16));
			b->wb.nsamples = (u32)frames * (u32)sCh;
			ndspChnWaveBufAdd(A_CHN, &b->wb);
			b->queued = 1;
			sQueued++;
			added++;
		}
		LightLock_Unlock(&sLock);
	}
	return added;
}

/* The decode thread. It waits until sound is started and not paused,
 * or a seek waits. A seek is applied here, between decodes, so the
 * decoder is only ever touched by this thread. */
static void audio_worker(void *arg)
{
	(void)arg;
	for (;;) {
		int doseek = 0;
		u32 seekMs = 0;

		LightLock_Lock(&sLock);
		while (!sThreadStop && !sSeekPending &&
		       !(sUp && sStarted && !sPaused)) {
			LightLock_Unlock(&sLock);
			LightEvent_Wait(&sWorkEv);
			LightLock_Lock(&sLock);
		}
		if (sThreadStop) {
			LightLock_Unlock(&sLock);
			return;
		}
		sWorkerBusy = 1;
		if (sSeekPending) {
			seekMs = sSeekMs;
			sSeekPending = 0;
			doseek = 1;
		}
		LightLock_Unlock(&sLock);

		if (doseek) {
			sNext = mp4_audio_at(sMp4, seekMs);
			opendspAacReset(sDec);
			if (sStarted) /* pre-fill, as the old seek did */
				fill_all();
		} else if (fill_all() == 0) {
			svcSleepThread(2000000LL); /* ring full or track end */
		}

		LightLock_Lock(&sLock);
		sWorkerBusy = 0;
		LightLock_Unlock(&sLock);
	}
}

int audio_playing(void)
{
	return sQueued > 0;
}

void audio_start(void)
{
	int waited = 0;

	if (!sUp)
		return;
	LightLock_Lock(&sLock);
	sStarted = 1;
	sPaused = 0;
	LightLock_Unlock(&sLock);
	wake_worker();
	/* The first buffer is decoded on the worker. Wait briefly for it,
	 * so the caller can tell sound-on from sound-off. This also runs
	 * after a seek, when the ring was just cleared and refills here. */
	while (!audio_playing() && waited < 500) {
		svcSleepThread(1000000LL);
		waited++;
	}
	ndspChnSetPaused(A_CHN, false);
}

void audio_pump(void)
{
	if (!sUp || !sStarted || sPaused)
		return;
	wake_worker();
}

void audio_pause(int on)
{
	if (!sUp)
		return;
	LightLock_Lock(&sLock);
	sPaused = on ? 1 : 0;
	LightLock_Unlock(&sLock);
	if (on) {
		ndspChnSetPaused(A_CHN, true);
	} else {
		wake_worker();
		ndspChnSetPaused(A_CHN, false);
	}
}

/* The worker resets the decoder and refills; the channel stays paused
 * until audio_pause(0) at the first new picture. */
void audio_seek(u32 ms)
{
	int i;

	if (!sUp || !sMp4)
		return;
	LightLock_Lock(&sLock);
	sGen++;
	sSeekMs = ms;
	sSeekPending = 1;
	for (i = 0; i < A_BUFS; i++) {
		sBuf[i].queued = 0;
		sBuf[i].frames = 0;
	}
	sQueued = 0;
	LightLock_Unlock(&sLock);
	ndspChnSetPaused(A_CHN, true);
	ndspChnWaveBufClear(A_CHN);
	wake_worker();
}
