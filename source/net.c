/*
 * net.c - the HTTPS layer of Tok3DS.
 *
 * libcurl with the 3ds-curl and 3ds-mbedtls ports. The console needs the
 * certificate bundle at sdmc:/config/ssl/cacert.pem, the same file that
 * Browser 3DS uses.
 */
#include "net.h"

#include <3ds.h>
#include <curl/curl.h>

#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "app.h"

#define SOC_BUFFER_SIZE (1024 * 1024)

static u32 *sSoc;
static int sSocUp;
static int sSslUp;
static CURL *sCurl;
static volatile int sCancel;
static struct curl_slist *sHeaders;
static struct curl_slist *sApiHeaders;
static char sKey[160];
static volatile int sInRequest;
static long sStatus;
static long sRetryAfter = -1;
static long sLimitRemaining = -1;
static long sLimitReset = -1;
static unsigned sLimitSeq;

typedef struct {
	char *buf;
	size_t cap;
	size_t len;
	int over;
} MemSink;

typedef struct {
	FILE *f;
	size_t cap;
	size_t len;
	int over;
	int writeFail;
} FileSink;

static void human_error(CURLcode rc, const char *detail, char *err, size_t cap)
{
	const char *msg = detail && detail[0] ? detail : curl_easy_strerror(rc);

	if (sCancel) {
		snprintf(err, cap, "Cancelled.");
		return;
	}
	switch (rc) {
	case CURLE_SSL_CACERT_BADFILE:
	case CURLE_PEER_FAILED_VERIFICATION:
		snprintf(err, cap,
			 "Secure connection failed. Put cacert.pem in "
			 "sdmc:/config/ssl/.");
		break;
	case CURLE_COULDNT_RESOLVE_HOST:
	case CURLE_COULDNT_CONNECT:
		snprintf(err, cap, "No internet. Check the Wi-Fi connection.");
		break;
	case CURLE_OPERATION_TIMEDOUT:
		snprintf(err, cap, "The server took too long. Try again.");
		break;
	case CURLE_TOO_MANY_REDIRECTS:
		snprintf(err, cap, "The server sent too many redirects.");
		break;
	case CURLE_WRITE_ERROR:
		if (sCancel)
			snprintf(err, cap, "Cancelled.");
		else
			snprintf(err, cap, "The SD card did not take the file.");
		break;
	default:
		snprintf(err, cap, "%s", msg);
		break;
	}
}

static int progress_cb(void *ud, curl_off_t dltotal, curl_off_t dlnow,
		       curl_off_t ultotal, curl_off_t ulnow)
{
	NetProgressFn cb = (NetProgressFn)ud;

	(void)ultotal;
	(void)ulnow;
	if (sCancel)
		return 1;
	if (cb)
		cb((unsigned long long)(dlnow < 0 ? 0 : dlnow),
		   (unsigned long long)(dltotal < 0 ? 0 : dltotal), NULL);
	return 0;
}

static size_t mem_cb(char *ptr, size_t size, size_t nmemb, void *ud)
{
	MemSink *m = (MemSink *)ud;
	size_t n = size * nmemb;

	if (m->len + n + 1 > m->cap) {
		m->over = 1;
		return 0;
	}
	memcpy(m->buf + m->len, ptr, n);
	m->len += n;
	m->buf[m->len] = 0;
	return n;
}

static size_t file_cb(char *ptr, size_t size, size_t nmemb, void *ud)
{
	FileSink *f = (FileSink *)ud;
	size_t n = size * nmemb;

	if (f->len + n > f->cap) {
		f->over = 1;
		return 0;
	}
	if (n > 0 && (!f->f || fwrite(ptr, 1, n, f->f) != n)) {
		f->writeFail = 1;
		return 0;
	}
	f->len += n;
	return n;
}

/* Read the number of the named header. The callback buffer is counted, not
 * NUL-terminated, so copy the value out before atol. */
static int header_number(const char *p, size_t n, const char *name, long *out)
{
	size_t len = strlen(name);
	size_t pos, i;
	char tmp[32];

	if (n <= len || strncmp(p, name, len) != 0 || p[len] != ':')
		return 0;
	pos = len + 1;
	while (pos < n && (p[pos] == ' ' || p[pos] == '\t'))
		pos++;
	for (i = 0; pos + i < n && i < sizeof(tmp) - 1 &&
	     p[pos + i] != '\r' && p[pos + i] != '\n'; i++)
		tmp[i] = p[pos + i];
	tmp[i] = 0;
	*out = atol(tmp);
	return 1;
}

static size_t header_cb(char *ptr, size_t size, size_t nmemb, void *ud)
{
	size_t n = size * nmemb;
	long v;

	(void)ud;
	if (header_number(ptr, n, "Retry-After", &v))
		sRetryAfter = v;
	else if (header_number(ptr, n, "X-Limit-Request-Remaining", &v)) {
		sLimitRemaining = v;
		sLimitSeq++;
	} else if (header_number(ptr, n, "X-Limit-Request-Reset", &v)) {
		sLimitReset = v;
		sLimitSeq++;
	} else if (header_number(ptr, n, "x-ratelimit-quota-remaining", &v)) {
		/* the paid service counts the plan's period, not a day */
		sLimitRemaining = v;
		sLimitSeq++;
	} else if (header_number(ptr, n, "x-ratelimit-quota-reset", &v)) {
		sLimitReset = v;
		sLimitSeq++;
	}
	return n;
}

static void reset_request(void)
{
	sCancel = 0;
	sStatus = 0;
	sRetryAfter = -1;
}

/* The one host that may see the account key. A prefix test, so a lookalike
 * host cannot take it. */
static int paid_url(const char *url)
{
	size_t n = strlen(TT_API_PAID);

	return url && strncmp(url, TT_API_PAID, n) == 0 &&
	       (url[n] == '/' || url[n] == 0);
}

/* An empty key turns the paid mode off. */
int net_set_key(const char *key)
{
	if (sInRequest)
		return -1;
	snprintf(sKey, sizeof(sKey), "%s", key ? key : "");
	/* Never free the old list here: a request that started just before
	 * this call can still be reading it on the other core. A sign-in or
	 * sign-out is rare, so a few short lists per run are fine. */
	sApiHeaders = NULL;
	if (sKey[0]) {
		char hdr[256];

		sApiHeaders = curl_slist_append(sApiHeaders,
			"Accept: application/json, */*;q=0.8");
		sApiHeaders = curl_slist_append(sApiHeaders, "Accept-Language: en");
		snprintf(hdr, sizeof(hdr), "x-tikwmapi-key: %s", sKey);
		sApiHeaders = curl_slist_append(sApiHeaders, hdr);
	}
	return 0;
}

int net_init(char *err, size_t cap)
{
	struct stat st;

	if (err && cap)
		err[0] = 0;
	if (R_SUCCEEDED(sslcInit(0)))
		sSslUp = 1;
	sSoc = (u32 *)memalign(0x1000, SOC_BUFFER_SIZE);
	if (!sSoc) {
		if (err)
			snprintf(err, cap, "Out of memory.");
		return -1;
	}
	if (R_FAILED(socInit(sSoc, SOC_BUFFER_SIZE))) {
		free(sSoc);
		sSoc = NULL;
		if (err)
			snprintf(err, cap, "The console network did not start.");
		return -1;
	}
	sSocUp = 1;
	curl_global_init(CURL_GLOBAL_DEFAULT);
	sCurl = curl_easy_init();
	if (!sCurl) {
		if (err)
			snprintf(err, cap, "The web library did not start.");
		return -1;
	}
	curl_easy_setopt(sCurl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(sCurl, CURLOPT_MAXREDIRS, 8L);
	curl_easy_setopt(sCurl, CURLOPT_USERAGENT,
			 "Mozilla/5.0 (Nintendo 3DS; Tok3DS/1.0)");
	curl_easy_setopt(sCurl, CURLOPT_ACCEPT_ENCODING, "");
	curl_easy_setopt(sCurl, CURLOPT_CAINFO, TT_CA_PATH);
	curl_easy_setopt(sCurl, CURLOPT_SSL_VERIFYPEER, 1L);
	curl_easy_setopt(sCurl, CURLOPT_SSL_VERIFYHOST, 2L);
	curl_easy_setopt(sCurl, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(sCurl, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(sCurl, CURLOPT_XFERINFOFUNCTION, progress_cb);
	curl_easy_setopt(sCurl, CURLOPT_XFERINFODATA, NULL);
	curl_easy_setopt(sCurl, CURLOPT_BUFFERSIZE, (long)(128 * 1024));
	curl_easy_setopt(sCurl, CURLOPT_TCP_NODELAY, 1L);
	curl_easy_setopt(sCurl, CURLOPT_CONNECTTIMEOUT, 10L);
	curl_easy_setopt(sCurl, CURLOPT_LOW_SPEED_LIMIT, 700L);
	curl_easy_setopt(sCurl, CURLOPT_LOW_SPEED_TIME, 20L);
	sHeaders = curl_slist_append(sHeaders,
		"Accept: application/json, image/jpeg, video/mp4, */*;q=0.8");
	sHeaders = curl_slist_append(sHeaders, "Accept-Language: en");
	curl_easy_setopt(sCurl, CURLOPT_HTTPHEADER, sHeaders);
	curl_easy_setopt(sCurl, CURLOPT_HEADERFUNCTION, header_cb);
	curl_easy_setopt(sCurl, CURLOPT_HEADERDATA, NULL);

	if (stat(TT_CA_PATH, &st) != 0) {
		/* the app still starts: the screen explains the file */
		if (err)
			snprintf(err, cap,
				 "The certificate file is missing. Copy "
				 "cacert.pem to sdmc:/config/ssl/.");
	}
	return 0;
}

void net_exit(void)
{
	if (sCurl) {
		curl_easy_cleanup(sCurl);
		sCurl = NULL;
	}
	if (sHeaders) {
		curl_slist_free_all(sHeaders);
		sHeaders = NULL;
	}
	if (sApiHeaders) {
		curl_slist_free_all(sApiHeaders);
		sApiHeaders = NULL;
	}
	if (sSocUp) {
		curl_global_cleanup();
		socExit();
		sSocUp = 0;
	}
	if (sSslUp) {
		sslcExit();
		sSslUp = 0;
	}
	if (sSoc) {
		free(sSoc);
		sSoc = NULL;
	}
}

long net_http_status(void)
{
	return sStatus;
}

long net_retry_after(void)
{
	return sRetryAfter;
}

long net_limit_remaining(void)
{
	return sLimitRemaining;
}

long net_limit_reset(void)
{
	return sLimitReset;
}

unsigned net_limit_seq(void)
{
	return sLimitSeq;
}

void net_cancel(void)
{
	sCancel = 1;
}

void net_clear_cancel(void)
{
	sCancel = 0;
}

int net_cancelled(void)
{
	return sCancel;
}

/* Only Cloudflare's page is a busy answer. A plain 403 from the paid
 * service is a refusal of the key or the plan, and must say so. */
static int is_challenge(const char *body, long status)
{
	if (status == 429)
		return 1;
	if (body && (strstr(body, "Just a moment") ||
		     strstr(body, "cf-mitigated") ||
		     strstr(body, "cf-chl") ||
		     strstr(body, "<!DOCTYPE html")))
		return 1;
	return 0;
}

int net_get(const char *url, char *buf, size_t cap, long timeout,
	    char *err, size_t capErr)
{
	CURLcode rc;
	MemSink sink;
	char detail[CURL_ERROR_SIZE];
	long status = 0;
	char ctype[128];
	int paidApi;

	if (err && capErr)
		err[0] = 0;
	if (!sCurl || !sSocUp) {
		if (err)
			snprintf(err, capErr, "The network is not ready.");
		return -1;
	}
	if (!url || !buf || cap < 2) {
		if (err)
			snprintf(err, capErr, "Bad request.");
		return -1;
	}
	if (paid_url(url) && !sApiHeaders) {
		if (err)
			snprintf(err, capErr, "No account key. Add one in Settings, "
				 "or use the free service.");
		return -1;
	}
	buf[0] = 0;
	memset(&sink, 0, sizeof(sink));
	sink.buf = buf;
	sink.cap = cap;
	sink.len = 0;
	detail[0] = 0;
	ctype[0] = 0;
	reset_request();
	/* from here to the end of the transfer, the key list stays put */
	sInRequest = 1;

	paidApi = paid_url(url) && sApiHeaders;
	curl_easy_setopt(sCurl, CURLOPT_URL, url);
	curl_easy_setopt(sCurl, CURLOPT_HTTPHEADER,
			 paidApi ? sApiHeaders : sHeaders);
	/* a redirect would carry the key to the new host; do not follow it */
	if (paidApi)
		curl_easy_setopt(sCurl, CURLOPT_FOLLOWLOCATION, 0L);
	curl_easy_setopt(sCurl, CURLOPT_WRITEFUNCTION, mem_cb);
	curl_easy_setopt(sCurl, CURLOPT_WRITEDATA, &sink);
	curl_easy_setopt(sCurl, CURLOPT_ERRORBUFFER, detail);
	curl_easy_setopt(sCurl, CURLOPT_TIMEOUT, timeout > 0 ? timeout : 30L);
	curl_easy_setopt(sCurl, CURLOPT_CONNECTTIMEOUT, 10L);
	/* the callback is also how a cancel reaches the JSON request */
	curl_easy_setopt(sCurl, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(sCurl, CURLOPT_XFERINFODATA, NULL);

	rc = curl_easy_perform(sCurl);
	sInRequest = 0;
	curl_easy_setopt(sCurl, CURLOPT_ERRORBUFFER, NULL);
	curl_easy_setopt(sCurl, CURLOPT_WRITEDATA, NULL);
	curl_easy_getinfo(sCurl, CURLINFO_RESPONSE_CODE, &status);
	sStatus = status;
	if (paidApi)
		curl_easy_setopt(sCurl, CURLOPT_FOLLOWLOCATION, 1L);
	{
		char *ct = NULL;

		curl_easy_getinfo(sCurl, CURLINFO_CONTENT_TYPE, &ct);
		if (ct)
			snprintf(ctype, sizeof(ctype), "%s", ct);
	}
	if (rc != CURLE_OK || sink.over) {
		if (sink.over) {
			if (err)
				snprintf(err, capErr, "The answer is too big.");
		} else {
			human_error(rc, detail, err, capErr);
		}
		return -1;
	}
	if (is_challenge(buf, status)) {
		if (err)
			snprintf(err, capErr,
				 "The data service is busy. Wait one minute, "
				 "then touch REFRESH.");
		return -1;
	}
	if (paidApi && status >= 300 && status < 400) {
		if (err)
			snprintf(err, capErr,
				 "The service tried to redirect the key. It was stopped.");
		return -1;
	}
	if (status == 401) {
		if (err)
			snprintf(err, capErr,
				 "The account key was refused. Check it in Settings, "
				 "or sign out to use the free service.");
		return -1;
	}
	if (status >= 400) {
		if (err)
			snprintf(err, capErr, "The server answered %ld.", status);
		return -1;
	}
	if (ctype[0] && strstr(ctype, "text/html") &&
	    strstr(buf, "<html")) {
		if (err)
			snprintf(err, capErr,
				 "The data service sent a web page, not data.");
		return -1;
	}
	return (int)sink.len;
}

int net_download(const char *url, const char *path, size_t maxBytes,
		 NetProgressFn cb, void *ud, char *err, size_t capErr)
{
	CURLcode rc;
	FileSink sink;
	char detail[CURL_ERROR_SIZE];
	char tmp[320];
	long status = 0;

	if (err && capErr)
		err[0] = 0;
	if (!sCurl || !sSocUp || !url || !path) {
		if (err)
			snprintf(err, capErr, "The network is not ready.");
		return -1;
	}
	snprintf(tmp, sizeof(tmp), "%s.part", path);
	memset(&sink, 0, sizeof(sink));
	sink.cap = maxBytes ? maxBytes : (size_t)64 * 1024 * 1024;
	sink.f = fopen(tmp, "wb");
	if (!sink.f) {
		if (err)
			snprintf(err, capErr, "Can not write to the SD card.");
		return -1;
	}
	detail[0] = 0;
	reset_request();

	curl_easy_setopt(sCurl, CURLOPT_URL, url);
	curl_easy_setopt(sCurl, CURLOPT_WRITEFUNCTION, file_cb);
	curl_easy_setopt(sCurl, CURLOPT_WRITEDATA, &sink);
	curl_easy_setopt(sCurl, CURLOPT_ERRORBUFFER, detail);
	curl_easy_setopt(sCurl, CURLOPT_TIMEOUT, 300L);
	curl_easy_setopt(sCurl, CURLOPT_CONNECTTIMEOUT, 10L);
	curl_easy_setopt(sCurl, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(sCurl, CURLOPT_XFERINFODATA, (void *)cb);
	/* a video never goes to the API host, so it never gets the key */
	curl_easy_setopt(sCurl, CURLOPT_HTTPHEADER, sHeaders);

	sInRequest = 1;
	rc = curl_easy_perform(sCurl);
	sInRequest = 0;
	curl_easy_setopt(sCurl, CURLOPT_ERRORBUFFER, NULL);
	curl_easy_setopt(sCurl, CURLOPT_WRITEDATA, NULL);
	curl_easy_getinfo(sCurl, CURLINFO_RESPONSE_CODE, &status);
	sStatus = status;
	fflush(sink.f);
	fclose(sink.f);

	if (rc != CURLE_OK || sink.over || sink.writeFail) {
		remove(tmp);
		if (sink.over) {
			if (err)
				snprintf(err, capErr,
					 "The video is bigger than the %d MB limit.",
					 (int)(sink.cap / (1024 * 1024)));
		} else if (sink.writeFail) {
			if (err)
				snprintf(err, capErr, "The SD card did not take the file.");
		} else {
			human_error(rc, detail, err, capErr);
		}
		return -1;
	}
	if (status >= 400 || status == 0) {
		remove(tmp);
		if (err)
			snprintf(err, capErr, "The server answered %ld.", status);
		return -1;
	}
	if (sink.len < 1000) {
		remove(tmp);
		if (err)
			snprintf(err, capErr, "The file is too small to play.");
		return -1;
	}
	if (rename(tmp, path) != 0) {
		remove(tmp);
		if (err)
			snprintf(err, capErr, "The file did not reach the SD card.");
		return -1;
	}
	return 0;
}
