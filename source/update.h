/*
 * update.h - the Tok3DS auto updater.
 *
 * The check asks GitHub for the newest release (TT_UPDATE_API). When
 * the release tag is newer than TT_VERSION, the app downloads its
 * tiktok3ds.cia to the SD card and installs it with the AM service.
 * If the install step fails, the CIA stays on the SD card so FBI can
 * install it by hand.
 */
#ifndef TOK3DS_UPDATE_H
#define TOK3DS_UPDATE_H

#include <stddef.h>

/* Read a GitHub latest-release answer. On success ver holds the release
 * version without the leading "v" and url holds the tiktok3ds.cia
 * download address. The JSON text is changed by the parse. Returns 1,
 * or 0 when the answer has no usable release. */
int update_parse_release(char *json, size_t len,
			 char *ver, size_t capVer,
			 char *url, size_t capUrl);

/* 1 when latest is a higher dotted version than current ("1.2.0" beats
 * "1.1.9"), else 0. A leading "v" is ignored. */
int update_is_newer(const char *latest, const char *current);

/* Install the CIA at path over this title (SD card). The file is
 * removed on success and kept on failure, so FBI can install it.
 * Returns 0, or -1 with err set. Runs on the calling thread. */
int update_install_cia(const char *path, char *err, size_t capErr);

#endif
