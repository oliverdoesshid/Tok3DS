/*
 * tt.h - the TikTok lists: feed, search and one creator's posts.
 *
 * The app reads them from a small JSON service (tikwm.com by default).
 * The service does the TikTok API work and sends a plain answer with the
 * picture, the MP4 address and the numbers.
 */
#ifndef TOK3DS_TT_H
#define TOK3DS_TT_H

#include <stddef.h>

#include "app.h"

/* Build the address of a list. arg is the words for a search, or the
 * creator name (with or without the @) for a creator. */
void tt_build_url(char *out, size_t cap, const char *api, int kind,
		  const char *arg, int count, const char *cursor);

/* Read an answer into feed. Returns 0 when it holds a list; when it does
 * not, err says why in a few words. The answer buffer is changed. */
int tt_parse(char *json, size_t len, TtFeed *feed, char *err, size_t errcap);

/* "1.2M", "34.5K", "812" */
void tt_format_count(long n, char *out, size_t cap);

/* A name for the files of this video: the id, or a hash when it has none. */
void tt_file_id(const TtVideo *v, char *out, size_t cap);

#endif
