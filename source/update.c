/*
 * update.c - the Tok3DS auto updater. See update.h.
 */
#include "update.h"

#include <3ds.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "json.h"

/* Read up to four dot-separated numbers. A leading "v" and other text
 * before the first number are skipped. */
static void ver_parts(const char *s, int *out, int n)
{
	int i;

	for (i = 0; i < n; i++)
		out[i] = 0;
	if (!s)
		return;
	while (*s && (*s < '0' || *s > '9'))
		s++;
	for (i = 0; i < n && *s; i++) {
		long v = 0;

		while (*s >= '0' && *s <= '9') {
			v = v * 10 + (*s - '0');
			s++;
		}
		out[i] = (int)v;
		while (*s && *s != '.')
			s++;
		if (*s == '.')
			s++;
	}
}

int update_is_newer(const char *latest, const char *current)
{
	int l[4], c[4];
	int i;

	ver_parts(latest, l, 4);
	ver_parts(current, c, 4);
	for (i = 0; i < 4; i++) {
		if (l[i] != c[i])
			return l[i] > c[i];
	}
	return 0;
}

int update_parse_release(char *json, size_t len,
			 char *ver, size_t capVer,
			 char *url, size_t capUrl)
{
	JsonVal *root, *assets, *a;
	const char *tag;

	if (!json || !ver || !url || capVer < 2 || capUrl < 2)
		return 0;
	ver[0] = 0;
	url[0] = 0;
	json_reset();
	root = json_parse(json, len);
	if (!root)
		return 0;
	tag = json_str(root, "tag_name", "");
	while (*tag == 'v' || *tag == 'V')
		tag++;
	if (!*tag)
		return 0;
	snprintf(ver, capVer, "%s", tag);
	assets = json_get(root, "assets");
	for (a = assets ? assets->first : NULL; a; a = a->next) {
		const char *u;

		if (strcmp(json_str(a, "name", ""), "tiktok3ds.cia") != 0)
			continue;
		u = json_str(a, "browser_download_url", "");
		if (strncmp(u, "https://", 8) != 0)
			return 0;
		snprintf(url, capUrl, "%s", u);
		return url[0] != 0;
	}
	return 0;
}

#define UPD_CHUNK (128u * 1024u)

int update_install_cia(const char *path, char *err, size_t capErr)
{
	static u8 buf[UPD_CHUNK];
	FILE *f;
	Handle h;
	Result rc;
	u64 off = 0;
	size_t n;

	if (err && capErr)
		err[0] = 0;
	f = fopen(path, "rb");
	if (!f) {
		snprintf(err, capErr, "The update file is not on the SD card.");
		return -1;
	}
	rc = amInit();
	if (R_FAILED(rc)) {
		fclose(f);
		snprintf(err, capErr, "The install service did not start (0x%08lx).",
			 (unsigned long)rc);
		return -1;
	}
	h = 0;
	rc = AM_StartCiaInstallOverwrite(&h, MEDIATYPE_SD);
	if (R_FAILED(rc)) {
		amExit();
		fclose(f);
		snprintf(err, capErr, "The install did not start (0x%08lx).",
			 (unsigned long)rc);
		return -1;
	}
	while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
		u32 written = 0;

		rc = FSFILE_Write(h, &written, off, buf, (u32)n, FS_WRITE_FLUSH);
		if (R_FAILED(rc) || written != (u32)n) {
			AM_CancelCIAInstall(h);
			svcCloseHandle(h);
			amExit();
			fclose(f);
			snprintf(err, capErr,
				 "The install stopped (0x%08lx).", (unsigned long)rc);
			return -1;
		}
		off += n;
	}
	fclose(f);
	rc = AM_FinishCiaInstall(h);
	amExit();
	if (R_FAILED(rc)) {
		snprintf(err, capErr, "The install did not finish (0x%08lx).",
			 (unsigned long)rc);
		return -1;
	}
	remove(path);
	return 0;
}
