/*
 *  Minimal C surface over OpenEXRCore, free of both OpenEXR and GPAC types,
 *  so that the decoding half of the filter also builds natively and can be
 *  checked against another EXR decoder before any .wasm is produced.
 */

#ifndef _EXR_DECODE_H_
#define _EXR_DECODE_H_

#include <stddef.h>

typedef struct
{
	/* Linear RGB, 3 floats per pixel, covering the data window. */
	float *pixels;
	int data_x, data_y, data_w, data_h;
	/* The display window: what a viewer shows. Pixels of it that the data
	 * window does not cover are black; data outside it is not shown. */
	int disp_x, disp_y, disp_w, disp_h;
	/* 1 when the picture came from a single channel (Y, or the only one). */
	int grey;
	/* Compression of the part decoded, as named by OpenEXR. */
	const char *compression;
} exr_picture;

/* Decodes the first scanline or tiled part of a whole .exr file that has
 * R, G and B channels (bare or in one layer), a Y channel, or a single
 * channel. Tiled parts are read at their full-resolution level.
 *
 * Returns 0 on success; otherwise one of the negative codes below, with a
 * message in msg. */
int exr_decode(const unsigned char *data, size_t size, exr_picture *pic,
               char *msg, size_t msglen);

/* The display window as 8-bit RGB: values clamped to [0, 1], NaN taken as
 * 0, then encoded with the sRGB transfer curve. out holds disp_w * disp_h * 3
 * bytes. */
void exr_picture_to_rgb8(const exr_picture *pic, unsigned char *out);

/* The display window as linear float RGB, as decoded (out holds
 * disp_w * disp_h * 3 floats). */
void exr_picture_to_float(const exr_picture *pic, float *out);

void exr_picture_free(exr_picture *pic);

#define EXR_DEC_OK              0
#define EXR_DEC_ERR_MEMORY     -1
#define EXR_DEC_ERR_BITSTREAM  -2   /* not an EXR file, or a broken one */
#define EXR_DEC_ERR_LAYOUT     -3   /* no part or channel set we can show */
#define EXR_DEC_ERR_DECODE     -4   /* the pixel data itself failed to decode */

#endif
