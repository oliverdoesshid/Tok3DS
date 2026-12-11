/*
 * image.h - covers from TikTok: decode, fit, and upload to the GPU.
 *
 * stb_image does the JPEG decoding. A cover is small (about 30 KB), so the
 * decode runs on the main thread after the download.
 */
#ifndef TOK3DS_IMAGE_H
#define TOK3DS_IMAGE_H

#include <citro2d.h>

typedef struct {
	int width;
	int height;
	unsigned short *pixels; /* RGB565, top row first */
} Img;

/* A picture on the GPU: the texture, its size on the screen and the part
 * of the texture that holds the picture. */
typedef struct {
	C3D_Tex tex;
	int up;
	int w;   /* the picture size on the screen */
	int h;
	Tex3DS_SubTexture sub;
} Art;

/* Decode a file and fit all of it into maxW x maxH. The shape stays. */
int image_load_fit(const char *path, int maxW, int maxH, Img *out);

/* Decode a file and fill a box of maxW x maxH by cutting the middle of the
 * picture. A cover is tall, so this is how a list makes a square thumb. */
int image_load_cover(const char *path, int maxW, int maxH, Img *out);

void image_free(Img *img);

/* Make a power of two RGB565 texture from the picture and put it in the
 * top left corner. Returns 0 on success. */
int image_texture(const Img *img, C3D_Tex *tex);

void image_texture_free(C3D_Tex *tex);

/* Put the picture in a texture of this Art. Returns 0 on success. */
int art_set(Art *art, const Img *img);

/* Free the texture of an Art. */
void art_clear(Art *art);

/* The image handle for a draw call. */
C2D_Image art_image(Art *art);

/* Free the shared buffers of the app run. */
void image_exit(void);

#endif
