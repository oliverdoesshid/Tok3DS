/*
 * json.h - a small JSON reader for the API answers.
 *
 * The reader works in the buffer it is given: strings are unescaped in
 * place, so an answer costs one buffer and one arena of nodes. The arena
 * goes back in one call on the next answer.
 */
#ifndef TOK3DS_JSON_H
#define TOK3DS_JSON_H

#include <stddef.h>

typedef enum {
	JSON_NULL = 0,
	JSON_BOOL,
	JSON_NUM,
	JSON_STR,
	JSON_ARR,
	JSON_OBJ
} JsonType;

typedef struct JsonVal JsonVal;
struct JsonVal {
	JsonType type;
	char *key;       /* the name, when this value sits in an object */
	char *str;       /* the text of a string */
	double num;
	JsonVal *first;  /* the first child of an array or an object */
	JsonVal *next;   /* the next value of the same array or object */
};

/* Empty the arena. Call it before a parse; the old tree is dead after. */
void json_reset(void);

/* Parse text[0..len). The text is changed. Returns NULL on a bad answer. */
JsonVal *json_parse(char *text, size_t len);

/* A value by a dotted path: "data.videos", or "author.unique_id". */
JsonVal *json_get(const JsonVal *v, const char *path);

/* The string at path, or def when it is missing or not a string. */
const char *json_str(const JsonVal *v, const char *path, const char *def);

/* The number at path, or def. A number sent as text counts too. */
double json_num(const JsonVal *v, const char *path, double def);

/* Free the arena. The app does this once at exit. */
void json_free(void);

#endif
