/*
 * image.c - decode a cover and make a texture. See image.h.
 */
#include "image.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#include "stb_image.h"

#include <stdlib.h>
#include <string.h>

#define IMG_SIDE_MAX 4096
#define IMG_PIXEL_MAX (4L * 1000L * 1000L)

static unsigned short *sScratch;
static size_t sScratchCap;

static unsigned short *scratch(size_t n)
{
	if (n > sScratchCap) {
		unsigned short *p = (unsigned short *)realloc(sScratch, n * sizeof(unsigned short));

		if (!p)
			return NULL;
		sScratch = p;
		sScratchCap = n;
	}
	return sScratch;
}

/* A box average from one part of the source into dst. Each screen pixel
 * takes the mean of the source box under it. */
static int scale_part(const unsigned char *rgb, int w, int h,
		      int sx0, int sy0, int sw, int sh,
		      unsigned short *dst, int dw, int dh)
{
	long long *sum;
	int x, y;

	sum = (long long *)malloc((size_t)dw * 3 * sizeof(long long));
	if (!sum)
		return -1;
	for (y = 0; y < dh; y++) {
		int sy_a = sy0 + (int)(((long long)y * sh) / dh);
		int sy_b = sy0 + (int)(((long long)(y + 1) * sh) / dh);
		int sy;

		if (sy_b <= sy_a)
			sy_b = sy_a + 1;
		if (sy_b > sy0 + sh)
			sy_b = sy0 + sh;
		memset(sum, 0, (size_t)dw * 3 * sizeof(long long));
		for (sy = sy_a; sy < sy_b; sy++) {
			const unsigned char *row = rgb + (size_t)sy * (size_t)w * 3;

			for (x = 0; x < dw; x++) {
				int sx_a = sx0 + (int)(((long long)x * sw) / dw);
				int sx_b = sx0 + (int)(((long long)(x + 1) * sw) / dw);
				const unsigned char *p;
				long long r = 0, g = 0, b = 0;
				int k;

				if (sx_b <= sx_a)
					sx_b = sx_a + 1;
				if (sx_b > sx0 + sw)
					sx_b = sx0 + sw;
				p = row + (size_t)sx_a * 3;
				for (k = sx_a; k < sx_b; k++) {
					r += p[0];
					g += p[1];
					b += p[2];
					p += 3;
				}
				sum[x * 3 + 0] += r;
				sum[x * 3 + 1] += g;
				sum[x * 3 + 2] += b;
			}
		}
		for (x = 0; x < dw; x++) {
			int cnt_a = sx0 + (int)(((long long)x * sw) / dw);
			int cnt_b = sx0 + (int)(((long long)(x + 1) * sw) / dw);
			long long n;
			unsigned short c;

			if (cnt_b <= cnt_a)
				cnt_b = cnt_a + 1;
			n = (long long)(sy_b - sy_a) * (cnt_b - cnt_a);
			if (n < 1)
				n = 1;
			c = (unsigned short)(
				(((unsigned)(sum[x * 3 + 0] / n) & 0xF8) << 8) |
				(((unsigned)(sum[x * 3 + 1] / n) & 0xFC) << 3) |
				((unsigned)(sum[x * 3 + 2] / n) >> 3));
			dst[(size_t)y * (size_t)dw + x] = c;
		}
	}
	free(sum);
	return 0;
}

static int decode(const char *path, unsigned char **rgb, int *w, int *h)
{
	int comp = 0;
	unsigned char *p;

	if (!path || !rgb || !w || !h)
		return -1;
	*rgb = NULL;
	*w = 0;
	*h = 0;
	if (!stbi_info(path, w, h, &comp))
		return -2;
	if (*w <= 0 || *h <= 0 || *w > IMG_SIDE_MAX || *h > IMG_SIDE_MAX)
		return -3;
	if ((long)(*w) * (long)(*h) > IMG_PIXEL_MAX)
		return -3;
	p = stbi_load(path, w, h, &comp, 3);
	if (!p)
		return -2;
	*rgb = p;
	return 0;
}

int image_load_fit(const char *path, int maxW, int maxH, Img *out)
{
	unsigned char *rgb = NULL;
	int w, h;
	int rc;
	int dw, dh;

	if (!out)
		return -1;
	memset(out, 0, sizeof(*out));
	rc = decode(path, &rgb, &w, &h);
	if (rc != 0)
		return rc;
	dw = w;
	dh = h;
	if (dw > maxW || dh > maxH) {
		if ((long)dw * maxH >= (long)dh * maxW) {
			dw = maxW;
			dh = (int)(((long)h * maxW) / w);
		} else {
			dh = maxH;
			dw = (int)(((long)w * maxH) / h);
		}
	}
	if (dw < 1)
		dw = 1;
	if (dh < 1)
		dh = 1;
	out->pixels = scratch((size_t)dw * (size_t)dh);
	if (!out->pixels) {
		free(rgb);
		return -4;
	}
	if (scale_part(rgb, w, h, 0, 0, w, h, out->pixels, dw, dh) != 0) {
		free(rgb);
		return -4;
	}
	out->width = dw;
	out->height = dh;
	free(rgb);
	return 0;
}

int image_load_cover(const char *path, int maxW, int maxH, Img *out)
{
	unsigned char *rgb = NULL;
	int w, h;
	int rc;
	int sw, sh, sx, sy;
	int dw = maxW, dh = maxH;

	if (!out)
		return -1;
	memset(out, 0, sizeof(*out));
	rc = decode(path, &rgb, &w, &h);
	if (rc != 0)
		return rc;
	/* cover the box, then take the middle */
	if ((long)w * maxH > (long)h * maxW) {
		sh = h;
		sw = (int)(((long)h * maxW) / maxH);
		sx = (w - sw) / 2;
		sy = 0;
	} else {
		sw = w;
		sh = (int)(((long)w * maxH) / maxW);
		sx = 0;
		sy = (h - sh) / 2;
	}
	if (sw < 1)
		sw = 1;
	if (sh < 1)
		sh = 1;
	out->pixels = scratch((size_t)dw * (size_t)dh);
	if (!out->pixels) {
		free(rgb);
		return -4;
	}
	if (scale_part(rgb, w, h, sx, sy, sw, sh, out->pixels, dw, dh) != 0) {
		free(rgb);
		return -4;
	}
	out->width = dw;
	out->height = dh;
	free(rgb);
	return 0;
}

void image_free(Img *img)
{
	if (!img)
		return;
	/* the pixels live in the shared scratch buffer */
	memset(img, 0, sizeof(*img));
}

void image_exit(void)
{
	free(sScratch);
	sScratch = NULL;
	sScratchCap = 0;
}

int art_set(Art *art, const Img *img)
{
	if (!art || !img)
		return -1;
	art_clear(art);
	if (image_texture(img, &art->tex) != 0)
		return -1;
	art->up = 1;
	art->w = img->width;
	art->h = img->height;
	art->sub.width = (u16)img->width;
	art->sub.height = (u16)img->height;
	art->sub.left = 0.0f;
	art->sub.top = 1.0f;
	art->sub.right = (float)img->width / (float)art->tex.width;
	art->sub.bottom = 1.0f - (float)img->height / (float)art->tex.height;
	return 0;
}

void art_clear(Art *art)
{
	if (!art)
		return;
	if (art->up)
		C3D_TexDelete(&art->tex);
	memset(art, 0, sizeof(*art));
}

C2D_Image art_image(Art *art)
{
	C2D_Image img;

	img.tex = art ? &art->tex : NULL;
	img.subtex = art ? &art->sub : NULL;
	return img;
}

static u32 pow2(u32 v)
{
	u32 p = 8;

	while (p < v && p < 4096)
		p <<= 1;
	return p;
}

/* The 3DS GPU keeps a texture as 8x8 tiles, side by side in rows. Inside a
 * tile the pixels are in Morton order. */
static unsigned tile_index(unsigned x, unsigned y)
{
	unsigned m = 0;
	unsigned i;

	for (i = 0; i < 3; i++) {
		m |= ((x >> i) & 1u) << (2 * i);
		m |= ((y >> i) & 1u) << (2 * i + 1);
	}
	return m;
}

static void tile_to(const unsigned short *src, int w, int h,
		    unsigned short *dst, int dstW, int dstH)
{
	int bw = dstW / 8;
	int bx, by, x, y;

	if (!src || !dst || w <= 0 || h <= 0 || dstW < w || dstH < h ||
	    (dstW & 7) || (dstH & 7))
		return;
	for (by = 0; by * 8 < h; by++) {
		for (bx = 0; bx * 8 < w; bx++) {
			unsigned short *blk = dst + (size_t)(by * bw + bx) * 64;

			for (y = 0; y < 8; y++) {
				int sy = by * 8 + y;
				const unsigned short *row;

				if (sy >= h)
					break;
				row = src + (size_t)sy * (size_t)w + (size_t)bx * 8;
				for (x = 0; x < 8; x++) {
					if (bx * 8 + x >= w)
						break;
					blk[tile_index((unsigned)x, (unsigned)y)] = row[x];
				}
			}
		}
	}
}

int image_texture(const Img *img, C3D_Tex *tex)
{
	u32 tw, th;
	unsigned short *tiled;
	size_t bytes;

	if (!img || !tex || !img->pixels || img->width <= 0 || img->height <= 0)
		return -1;
	tw = pow2((u32)img->width);
	th = pow2((u32)img->height);
	if (!C3D_TexInit(tex, (u16)tw, (u16)th, GPU_RGB565))
		return -1;
	C3D_TexSetFilter(tex, GPU_LINEAR, GPU_LINEAR);
	C3D_TexSetWrap(tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
	bytes = (size_t)tw * (size_t)th * 2;
	tiled = (unsigned short *)malloc(bytes);
	if (!tiled) {
		C3D_TexDelete(tex);
		return -1;
	}
	memset(tiled, 0, bytes);
	tile_to(img->pixels, img->width, img->height, tiled, (int)tw, (int)th);
	GSPGPU_FlushDataCache(tiled, (u32)bytes);
	C3D_TexUpload(tex, tiled);
	C3D_TexFlush(tex);
	free(tiled);
	return 0;
}

void image_texture_free(C3D_Tex *tex)
{
	if (tex)
		C3D_TexDelete(tex);
}
