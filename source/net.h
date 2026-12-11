/*
 * net.h - HTTPS for Tok3DS.
 *
 * One connection handle for every request. The API answers come into RAM,
 * the videos and the covers go to the SD card.
 */
#ifndef TOK3DS_NET_H
#define TOK3DS_NET_H

#include <stddef.h>

/* Bytes moved so far, and the total when the server announced it (0 when
 * it did not). */
typedef void (*NetProgressFn)(unsigned long long done,
			      unsigned long long total, void *ud);

/* Start the network. err gets a few words for the screen on failure. */
int net_init(char *err, size_t cap);
void net_exit(void);

/* An API key for the paid service. It is sent only to TT_API_PAID, never
 * to the free service or to the video servers. Returns -1 while a request
 * is running, so the header list is never freed under libcurl. */
int net_set_key(const char *key);

/* GET a small answer into buf (NUL terminated). Returns the length, or -1
 * with err set. timeout is in seconds. */
int net_get(const char *url, char *buf, size_t cap, long timeout,
	    char *err, size_t capErr);

/* Save url to path. The file appears only when the transfer completed.
 * Returns 0, or -1 with err set. */
int net_download(const char *url, const char *path, size_t maxBytes,
		 NetProgressFn cb, void *ud, char *err, size_t capErr);

/* What the last finished request saw. The limit values are -1 until the
 * service sends them: the free daily counter, or a paid plan's quota. */
long net_http_status(void);
long net_retry_after(void);
long net_limit_remaining(void);
long net_limit_reset(void);
/* Goes up only when a response carried a fresh counter. */
unsigned net_limit_seq(void);

/* Stop the running request at the next block. */
void net_cancel(void);
void net_clear_cancel(void);
int net_cancelled(void);

#endif
