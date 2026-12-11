/*
 * json.c - a small JSON reader. See json.h.
 *
 * A node is 48 bytes and the arena is 4 MB, so an answer with about 80,000
 * values still fits. A real answer holds about 4,000.
 */
#include "json.h"

#include <stdlib.h>
#include <string.h>

#define JSON_ARENA_BYTES (4u * 1024u * 1024u)
#define JSON_DEPTH_MAX   48

static unsigned char *sArena;
static size_t sUsed;
static size_t sCap;

typedef struct {
	char *p;
	char *end;
	int depth;
	int bad;
} P;

static void *arena_take(size_t n)
{
	void *p;

	n = (n + 7u) & ~7u;
	if (sUsed + n > sCap)
		return NULL;
	p = sArena + sUsed;
	sUsed += n;
	memset(p, 0, n);
	return p;
}

void json_reset(void)
{
	if (!sArena) {
		sArena = (unsigned char *)malloc(JSON_ARENA_BYTES);
		if (!sArena) {
			sCap = 0;
			return;
		}
		sCap = JSON_ARENA_BYTES;
	}
	sUsed = 0;
}

void json_free(void)
{
	free(sArena);
	sArena = NULL;
	sUsed = 0;
	sCap = 0;
}

static JsonVal *node_new(JsonType t)
{
	JsonVal *v = (JsonVal *)arena_take(sizeof(JsonVal));

	if (!v)
		return NULL;
	v->type = t;
	return v;
}

static void skip_ws(P *p)
{
	while (p->p < p->end) {
		char c = *p->p;

		if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
			p->p++;
		else
			break;
	}
}

static int hex4(const char *s, unsigned *out)
{
	unsigned v = 0;
	int i;

	for (i = 0; i < 4; i++) {
		char c = s[i];

		v <<= 4;
		if (c >= '0' && c <= '9')
			v |= (unsigned)(c - '0');
		else if (c >= 'a' && c <= 'f')
			v |= (unsigned)(c - 'a' + 10);
		else if (c >= 'A' && c <= 'F')
			v |= (unsigned)(c - 'A' + 10);
		else
			return 0;
	}
	*out = v;
	return 1;
}

/* Copy one UTF-8 character for a code point. */
static int put_utf8(char *w, unsigned cp)
{
	if (cp < 0x80) {
		w[0] = (char)cp;
		return 1;
	}
	if (cp < 0x800) {
		w[0] = (char)(0xC0 | (cp >> 6));
		w[1] = (char)(0x80 | (cp & 0x3F));
		return 2;
	}
	if (cp < 0x10000) {
		w[0] = (char)(0xE0 | (cp >> 12));
		w[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
		w[2] = (char)(0x80 | (cp & 0x3F));
		return 3;
	}
	w[0] = (char)(0xF0 | (cp >> 18));
	w[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
	w[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
	w[3] = (char)(0x80 | (cp & 0x3F));
	return 4;
}

/* A string at p->p, which points at the opening quote. The unescaped text
 * takes the place of the escaped text. */
static char *parse_string(P *p)
{
	char *start;
	char *w;

	if (p->p >= p->end || *p->p != '"') {
		p->bad = 1;
		return NULL;
	}
	p->p++;
	start = p->p;
	w = p->p;
	while (p->p < p->end) {
		unsigned char c = (unsigned char)*p->p;

		if (c == '"') {
			p->p++;
			*w = 0;
			return start;
		}
		if (c == '\\') {
			p->p++;
			if (p->p >= p->end)
				break;
			c = (unsigned char)*p->p++;
			switch (c) {
			case '"':  *w++ = '"';  break;
			case '\\': *w++ = '\\'; break;
			case '/':  *w++ = '/';  break;
			case 'b':  *w++ = '\b'; break;
			case 'f':  *w++ = '\f'; break;
			case 'n':  *w++ = '\n'; break;
			case 'r':  *w++ = '\r'; break;
			case 't':  *w++ = '\t'; break;
			case 'u': {
				unsigned cp = 0;

				if (p->p + 4 > p->end || !hex4(p->p, &cp)) {
					p->bad = 1;
					return NULL;
				}
				p->p += 4;
				/* a pair of surrogates is one character */
				if (cp >= 0xD800 && cp <= 0xDBFF &&
				    p->p + 6 <= p->end && p->p[0] == '\\' &&
				    p->p[1] == 'u') {
					unsigned lo = 0;

					if (hex4(p->p + 2, &lo) &&
					    lo >= 0xDC00 && lo <= 0xDFFF) {
						cp = 0x10000 + ((cp - 0xD800) << 10) +
						     (lo - 0xDC00);
						p->p += 6;
					}
				}
				if (cp == 0)
					cp = '?';
				w += put_utf8(w, cp);
				break;
			}
			default:
				*w++ = (char)c;
				break;
			}
			continue;
		}
		if (c < 0x20)
			c = ' ';
		*w++ = (char)c;
		p->p++;
	}
	p->bad = 1;
	return NULL;
}

static JsonVal *parse_value(P *p);

static JsonVal *parse_array(P *p)
{
	JsonVal *arr = node_new(JSON_ARR);
	JsonVal *last = NULL;

	if (!arr) {
		p->bad = 1;
		return NULL;
	}
	p->p++; /* [ */
	skip_ws(p);
	if (p->p < p->end && *p->p == ']') {
		p->p++;
		return arr;
	}
	while (p->p < p->end) {
		JsonVal *v = parse_value(p);

		if (!v)
			return NULL;
		if (last)
			last->next = v;
		else
			arr->first = v;
		last = v;
		skip_ws(p);
		if (p->p < p->end && *p->p == ',') {
			p->p++;
			skip_ws(p);
			continue;
		}
		if (p->p < p->end && *p->p == ']') {
			p->p++;
			return arr;
		}
		p->bad = 1;
		return NULL;
	}
	p->bad = 1;
	return NULL;
}

static JsonVal *parse_object(P *p)
{
	JsonVal *obj = node_new(JSON_OBJ);
	JsonVal *last = NULL;

	if (!obj) {
		p->bad = 1;
		return NULL;
	}
	p->p++; /* { */
	skip_ws(p);
	if (p->p < p->end && *p->p == '}') {
		p->p++;
		return obj;
	}
	while (p->p < p->end) {
		char *key;
		JsonVal *v;

		skip_ws(p);
		key = parse_string(p);
		if (!key)
			return NULL;
		skip_ws(p);
		if (p->p >= p->end || *p->p != ':') {
			p->bad = 1;
			return NULL;
		}
		p->p++;
		v = parse_value(p);
		if (!v)
			return NULL;
		v->key = key;
		if (last)
			last->next = v;
		else
			obj->first = v;
		last = v;
		skip_ws(p);
		if (p->p < p->end && *p->p == ',') {
			p->p++;
			continue;
		}
		if (p->p < p->end && *p->p == '}') {
			p->p++;
			return obj;
		}
		p->bad = 1;
		return NULL;
	}
	p->bad = 1;
	return NULL;
}

static JsonVal *parse_value(P *p)
{
	JsonVal *v;

	skip_ws(p);
	if (p->p >= p->end || p->bad)
		return NULL;
	if (p->depth++ > JSON_DEPTH_MAX) {
		p->depth--;
		p->bad = 1;
		return NULL;
	}
	switch (*p->p) {
	case '{':
		v = parse_object(p);
		break;
	case '[':
		v = parse_array(p);
		break;
	case '"':
		v = node_new(JSON_STR);
		if (v)
			v->str = parse_string(p);
		break;
	case 't':
		if (p->end - p->p >= 4 && memcmp(p->p, "true", 4) == 0) {
			p->p += 4;
			v = node_new(JSON_BOOL);
			if (v)
				v->num = 1;
		} else {
			p->bad = 1;
			v = NULL;
		}
		break;
	case 'f':
		if (p->end - p->p >= 5 && memcmp(p->p, "false", 5) == 0) {
			p->p += 5;
			v = node_new(JSON_BOOL);
		} else {
			p->bad = 1;
			v = NULL;
		}
		break;
	case 'n':
		if (p->end - p->p >= 4 && memcmp(p->p, "null", 4) == 0) {
			p->p += 4;
			v = node_new(JSON_NULL);
		} else {
			p->bad = 1;
			v = NULL;
		}
		break;
	default: {
		char *endp = NULL;
		double d = strtod(p->p, &endp);

		if (!endp || endp == p->p) {
			p->bad = 1;
			v = NULL;
		} else {
			p->p = endp;
			v = node_new(JSON_NUM);
			if (v)
				v->num = d;
		}
		break;
	}
	}
	p->depth--;
	return v;
}

JsonVal *json_parse(char *text, size_t len)
{
	P p;

	if (!text || len == 0 || !sArena)
		return NULL;
	p.p = text;
	p.end = text + len;
	p.depth = 0;
	p.bad = 0;
	{
		JsonVal *v = parse_value(&p);

		if (p.bad)
			return NULL;
		return v;
	}
}

JsonVal *json_get(const JsonVal *v, const char *path)
{
	char part[48];
	const char *p;
	const JsonVal *cur = v;

	if (!v || !path)
		return NULL;
	p = path;
	while (*p && cur) {
		size_t n = 0;
		const JsonVal *child;
		int index = -1;

		while (*p && *p != '.') {
			if (n + 1 < sizeof(part))
				part[n++] = *p;
			p++;
		}
		part[n] = 0;
		if (*p == '.')
			p++;
		if (part[0] >= '0' && part[0] <= '9') {
			char *endp = NULL;
			long i = strtol(part, &endp, 10);

			if (endp && *endp == 0)
				index = (int)i;
		}
		if (cur->type == JSON_ARR) {
			int i = 0;

			if (index < 0)
				return NULL;
			child = cur->first;
			while (child && i < index) {
				child = child->next;
				i++;
			}
			cur = child;
		} else {
			child = cur->first;
			while (child && (!child->key || strcmp(child->key, part) != 0))
				child = child->next;
			cur = child;
		}
	}
	return (JsonVal *)cur;
}

const char *json_str(const JsonVal *v, const char *path, const char *def)
{
	JsonVal *x = json_get(v, path);

	if (!x)
		return def;
	if (x->type == JSON_STR)
		return x->str ? x->str : def;
	return def;
}

double json_num(const JsonVal *v, const char *path, double def)
{
	JsonVal *x = json_get(v, path);

	if (!x)
		return def;
	if (x->type == JSON_NUM || x->type == JSON_BOOL)
		return x->num;
	if (x->type == JSON_STR) {
		char *endp = NULL;
		double d = strtod(x->str, &endp);

		if (endp && endp != x->str)
			return d;
	}
	return def;
}
