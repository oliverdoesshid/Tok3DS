/*
 * tt.c - build the list addresses and read the answers. See tt.h.
 */
#include "tt.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "json.h"

static void copy_clean(char *dst, size_t cap, const char *src, int oneLine)
{
	size_t o = 0;

	if (!dst || cap == 0)
		return;
	dst[0] = 0;
	if (!src)
		return;
	while (*src && o + 1 < cap) {
		unsigned char c = (unsigned char)*src++;

		if (c == '\r' || c == '\n' || c == '\t') {
			if (!oneLine && c == '\n' && o > 0 && dst[o - 1] != ' ')
				dst[o++] = ' ';
			else if (oneLine && o > 0 && dst[o - 1] != ' ')
				dst[o++] = ' ';
		} else if (c < 0x20) {
			/* control characters do nothing on the screen */
		} else {
			dst[o++] = (char)c;
		}
		if (o + 1 >= cap)
			break;
	}
	/* do not leave half a UTF-8 character at the end */
	while (o > 0 && ((unsigned char)dst[o - 1] & 0xC0) == 0x80)
		o--;
	if (o > 0 && ((unsigned char)dst[o - 1] & 0x80)) {
		unsigned char c = (unsigned char)dst[o - 1];

		if ((c & 0xE0) == 0xC0)
			o--;
		else if ((c & 0xF0) == 0xE0)
			o--;
		else if ((c & 0xF8) == 0xF0)
			o--;
	}
	dst[o] = 0;
	/* trim the ends */
	while (dst[0] == ' ')
		memmove(dst, dst + 1, strlen(dst));
	while (o > 0 && dst[o - 1] == ' ')
		dst[--o] = 0;
}

static void enc(char *out, size_t cap, const char *s)
{
	static const char hex[] = "0123456789ABCDEF";
	size_t o = 0;

	if (!out || cap == 0)
		return;
	out[0] = 0;
	for (; s && *s && o + 4 < cap; s++) {
		unsigned char c = (unsigned char)*s;

		if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
			out[o++] = (char)c;
		else {
			out[o++] = '%';
			out[o++] = hex[(c >> 4) & 0xF];
			out[o++] = hex[c & 0xF];
		}
	}
	out[o] = 0;
}

void tt_build_url(char *out, size_t cap, const char *api, int kind,
		  const char *arg, int count, const char *cursor)
{
	char e[512];
	char cur[64];

	if (!out || cap == 0)
		return;
	out[0] = 0;
	if (!api || !*api)
		api = TT_API_DEFAULT;
	cur[0] = 0;
	if (cursor && *cursor)
		snprintf(cur, sizeof(cur), "&cursor=%s", cursor);
	enc(e, sizeof(e), arg ? arg : "");
	switch (kind) {
	case TT_LIST_SEARCH:
		snprintf(out, cap, "%s/feed/search?keywords=%s&count=%d%s",
			 api, e, count, cur);
		break;
	case TT_LIST_USER: {
		const char *h = (arg && arg[0] == '@') ? arg + 1 : (arg ? arg : "");

		enc(e, sizeof(e), h);
		snprintf(out, cap, "%s/user/posts?unique_id=%s&count=%d%s",
			 api, e, count, cur);
		break;
	}
	default:
		snprintf(out, cap, "%s/feed/list?region=%s&count=%d",
			 api, (arg && *arg) ? arg : "US", count);
		break;
	}
}

static long as_long(const JsonVal *x, double def)
{
	if (!x)
		return (long)def;
	if (x->type == JSON_NUM)
		return (long)x->num;
	if (x->type == JSON_STR)
		return (long)strtod(x->str, NULL);
	return (long)def;
}

static void fill_one(const JsonVal *item, TtVideo *v)
{
	const char *s;

	memset(v, 0, sizeof(*v));
	s = json_str(item, "id", NULL);
	if (!s)
		s = json_str(item, "video_id", "");
	copy_clean(v->id, sizeof(v->id), s, 1);
	copy_clean(v->user, sizeof(v->user), json_str(item, "author.unique_id", ""), 1);
	copy_clean(v->name, sizeof(v->name), json_str(item, "author.nickname", ""), 1);
	copy_clean(v->title, sizeof(v->title), json_str(item, "title", ""), 1);
	s = json_str(item, "cover", NULL);
	if (!s || !*s)
		s = json_str(item, "origin_cover", NULL);
	if (!s || !*s)
		s = json_str(item, "ai_dynamic_cover", "");
	copy_clean(v->cover, sizeof(v->cover), s, 1);
	s = json_str(item, "play", NULL);
	if (!s || !*s)
		s = json_str(item, "wmplay", "");
	copy_clean(v->play, sizeof(v->play), s, 1);
	s = json_str(item, "music_info.title", NULL);
	if (!s || !*s)
		s = json_str(item, "music.title", "");
	copy_clean(v->music, sizeof(v->music), s, 1);
	v->duration = (int)json_num(item, "duration", 0);
	v->plays = as_long(json_get(item, "play_count"), 0);
	v->likes = as_long(json_get(item, "digg_count"), 0);
	v->comments = as_long(json_get(item, "comment_count"), 0);
	v->shares = as_long(json_get(item, "share_count"), 0);
}

int tt_parse(char *json, size_t len, TtFeed *feed, char *err, size_t errcap)
{
	JsonVal *root;
	JsonVal *data;
	JsonVal *arr = NULL;
	const JsonVal *e;
	double code;

	if (err && errcap)
		err[0] = 0;
	if (!feed)
		return -1;
	feed->n = 0;
	feed->more = 0;
	feed->cursor[0] = 0;

	json_reset();
	root = json_parse(json, len);
	if (!root || root->type != JSON_OBJ) {
		if (err)
			snprintf(err, errcap, "The data service sent a broken answer.");
		return -1;
	}
	code = json_num(root, "code", 0);
	if ((int)code != 0) {
		const char *msg = json_str(root, "msg", "The data service refused the request.");

		if (err)
			snprintf(err, errcap, "%s", msg);
		return -1;
	}
	data = json_get(root, "data");
	if (!data) {
		if (err)
			snprintf(err, errcap, "The answer has no data.");
		return -1;
	}
	if (data->type == JSON_ARR) {
		arr = data;
	} else {
		arr = json_get(data, "videos");
		/* a single video answer holds the video itself */
		if (!arr && json_str(data, "id", NULL))
			arr = data;
	}
	if (!arr) {
		if (err)
			snprintf(err, errcap, "The answer holds no videos.");
		return -1;
	}
	if (arr->type == JSON_OBJ) {
		fill_one(arr, &feed->v[0]);
		feed->n = 1;
		return 0;
	}
	if (arr->type != JSON_ARR) {
		if (err)
			snprintf(err, errcap, "The answer holds no videos.");
		return -1;
	}
	for (e = arr->first; e && feed->n < TT_MAX_VIDEOS; e = e->next) {
		if (e->type != JSON_OBJ)
			continue;
		fill_one(e, &feed->v[feed->n]);
		if (feed->v[feed->n].id[0] || feed->v[feed->n].play[0])
			feed->n++;
	}
	copy_clean(feed->cursor, sizeof(feed->cursor),
		   json_str(data, "cursor", ""), 1);
	feed->more = json_num(data, "hasMore", 0) != 0;
	if (feed->n == 0) {
		if (err)
			snprintf(err, errcap, "No videos were found.");
		return -1;
	}
	return 0;
}

void tt_format_count(long n, char *out, size_t cap)
{
	if (!out || cap == 0)
		return;
	if (n < 0)
		n = 0;
	if (n < 1000) {
		snprintf(out, cap, "%ld", n);
	} else if (n < 1000000) {
		double d = (double)n / 1000.0;

		if (d < 10.0)
			snprintf(out, cap, "%.1fK", d);
		else
			snprintf(out, cap, "%ldK", (long)(d + 0.5));
	} else if (n < 1000000000L) {
		double d = (double)n / 1000000.0;

		if (d < 10.0)
			snprintf(out, cap, "%.1fM", d);
		else
			snprintf(out, cap, "%ldM", (long)(d + 0.5));
	} else {
		snprintf(out, cap, "%.1fB", (double)n / 1000000000.0);
	}
}

void tt_file_id(const TtVideo *v, char *out, size_t cap)
{
	size_t o = 0;
	const char *p;

	if (!out || cap == 0)
		return;
	out[0] = 0;
	if (!v)
		return;
	for (p = v->id; *p && o + 1 < cap; p++) {
		if (isalnum((unsigned char)*p))
			out[o++] = *p;
	}
	if (o == 0) {
		/* a stable name from the address when the id is missing */
		unsigned long h = 2166136261u;
		const char *s = v->play[0] ? v->play : v->cover;

		for (; s && *s; s++)
			h = (h ^ (unsigned char)*s) * 16777619u;
		snprintf(out, cap, "x%08lx", h & 0xFFFFFFFFul);
		return;
	}
	out[o] = 0;
}
