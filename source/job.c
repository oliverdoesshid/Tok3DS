/*
 * job.c - the one background worker. See job.h.
 */
#include "job.h"

#include <3ds.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "net.h"

#define JOB_STACK (160 * 1024)

static Thread sThread;
static LightEvent sWake;
static volatile int sQuit;
static volatile int sState = JOB_IDLE;
static volatile int sKind;          /* 1 JSON, 2 file */
static char sUrl[TT_URL_MAX + 64];
static char sPath[256];
static size_t sMax;
static char sErr[256];
static char *sBuf;
static int sLen;
static volatile unsigned long long sDone;
static volatile unsigned long long sTotal;
static u64 sLastJsonMs;

static void progress(unsigned long long done, unsigned long long total, void *ud)
{
	(void)ud;
	sDone = done;
	sTotal = total;
}

static void worker(void *arg)
{
	(void)arg;
	for (;;) {
		LightEvent_Wait(&sWake);
		LightEvent_Clear(&sWake);
		if (sQuit)
			break;
		if (sState != JOB_RUN)
			continue;

		if (sKind == 1) {
			/* tikwm asks for about one request a second; a gap
			 * also keeps a fast A press from a rate limit */
			u64 now = osGetTime();

			if (sLastJsonMs && now - sLastJsonMs < 1500)
				svcSleepThread((s64)(1500 - (now - sLastJsonMs)) * 1000000LL);
			sLastJsonMs = osGetTime();
			sBuf = (char *)malloc(1);
			{
				/* the answer buffer is made once and kept */
				static char *jsonBuf;
				static size_t jsonCap;
				char *err = sErr;
				int n;

				if (!jsonBuf) {
					jsonBuf = (char *)malloc(TT_JSON_MAX);
					jsonCap = jsonBuf ? TT_JSON_MAX : 0;
				}
				free(sBuf);
				sBuf = NULL;
				if (!jsonBuf) {
					snprintf(err, sizeof(sErr), "Out of memory.");
					sState = JOB_FAIL;
					continue;
				}
				sDone = 0;
				sTotal = 0;
				n = net_get(sUrl, jsonBuf, jsonCap, 45, err, sizeof(sErr));
				if (n < 0) {
					sState = net_cancelled() ? JOB_CANCEL : JOB_FAIL;
					continue;
				}
				sBuf = jsonBuf;
				sLen = n;
				sState = JOB_OK;
			}
		} else {
			sDone = 0;
			sTotal = 0;
			if (net_download(sUrl, sPath, sMax, progress, NULL,
					 sErr, sizeof(sErr)) == 0)
				sState = JOB_OK;
			else
				sState = net_cancelled() ? JOB_CANCEL : JOB_FAIL;
		}
	}
}

int job_init(void)
{
	LightEvent_Init(&sWake, RESET_ONESHOT);
	{
		bool isNew = false;
		s32 core = -1;

		if (R_SUCCEEDED(APT_CheckNew3DS(&isNew)) && isNew) {
			APT_SetAppCpuTimeLimit(80);
			core = 1;
		}
		sThread = threadCreate(worker, NULL, JOB_STACK, 0x3C, core, false);
		if (!sThread)
			return -1;
	}
	return 0;
}

void job_exit(void)
{
	if (!sThread)
		return;
	sQuit = 1;
	job_cancel();
	LightEvent_Signal(&sWake);
	threadJoin(sThread, U64_MAX);
	threadFree(sThread);
	sThread = NULL;
	net_clear_cancel();
}

/* Wait for the worker, but never forever on the main thread: a dead link
 * can hold a request after the cancel. */
static int post(int kind, const char *url, const char *path, size_t max)
{
	int i;

	for (i = 0; i < 2500 && sState == JOB_RUN; i++)
		svcSleepThread(2000000LL);
	if (sState == JOB_RUN)
		return -1;
	job_release();
	net_clear_cancel();
	snprintf(sUrl, sizeof(sUrl), "%s", url ? url : "");
	snprintf(sPath, sizeof(sPath), "%s", path ? path : "");
	sMax = max;
	sErr[0] = 0;
	sDone = 0;
	sTotal = 0;
	sLen = 0;
	sKind = kind;
	sState = JOB_RUN;
	LightEvent_Signal(&sWake);
	return 0;
}

int job_json(const char *url)
{
	if (!sThread || !url)
		return -1;
	return post(1, url, "", 0);
}

int job_file(const char *url, const char *path, size_t maxBytes)
{
	if (!sThread || !url || !path)
		return -1;
	return post(2, url, path, maxBytes);
}

int job_state(void)
{
	return sState;
}

const char *job_error(void)
{
	return sErr;
}

char *job_buffer(void)
{
	return sBuf;
}

int job_length(void)
{
	return sLen;
}

void job_release(void)
{
	/* the JSON buffer is static and comes back on the next job; only the
	 * file job has nothing to free */
	sBuf = NULL;
	sLen = 0;
}

unsigned long long job_done_bytes(void)
{
	return sDone;
}

unsigned long long job_total_bytes(void)
{
	return sTotal;
}

void job_cancel(void)
{
	net_cancel();
}
