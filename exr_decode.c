/*
 *  OpenEXR decoding for the libexr filter, on OpenEXRCore (the C library of
 *  OpenEXR 3). Sees only OpenEXR, never GPAC - see exr_decode.h.
 *
 *  OpenEXRCore leaves threading to its caller; chunks are decoded here one
 *  after the other.
 */

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <openexr.h>

#include "exr_decode.h"

/* Guard against display or data windows that would not fit in memory. */
#define EXR_MAX_PIXELS (1u << 26)

typedef struct
{
	const unsigned char *data;
	size_t size;
	char *msg;
	size_t msglen;
} exr_source;

static int64_t src_read(exr_const_context_t ctxt, void *userdata, void *buffer,
                        uint64_t sz, uint64_t offset, exr_stream_error_func_ptr_t error_cb)
{
	exr_source *src = (exr_source *)userdata;
	(void)ctxt;
	(void)error_cb;
	if (offset >= src->size)
		return 0;
	if (sz > src->size - offset)
		sz = src->size - offset;
	memcpy(buffer, src->data + offset, (size_t)sz);
	return (int64_t)sz;
}

static int64_t src_size(exr_const_context_t ctxt, void *userdata)
{
	(void)ctxt;
	return (int64_t)((exr_source *)userdata)->size;
}

static void src_error(exr_const_context_t ctxt, exr_result_t code, const char *msg)
{
	exr_source *src = NULL;
	if (exr_get_user_data(ctxt, (void **)&src) == EXR_ERR_SUCCESS && src && src->msg && !src->msg[0])
		snprintf(src->msg, src->msglen, "%s", msg ? msg : exr_get_default_error_message(code));
}

static int set_msg(char *msg, size_t msglen, int code, const char *text)
{
	if (msg && msglen && !msg[0])
		snprintf(msg, msglen, "%s", text);
	return code;
}

/* Index of the channel called name, or of "<layer>.<name>" for the layer
 * given (layer may be NULL for bare names). */
static int find_channel(const exr_attr_chlist_t *ch, const char *layer, const char *name)
{
	int i;
	size_t ll = layer ? strlen(layer) : 0;
	for (i = 0; i < ch->num_channels; i++)
	{
		const char *n = ch->entries[i].name.str;
		if (!layer)
		{
			if (!strcmp(n, name))
				return i;
		}
		else if (!strncmp(n, layer, ll) && n[ll] == '.' && !strcmp(n + ll + 1, name))
			return i;
	}
	return -1;
}

/* Picks the channels to show: R, G, B; or the R, G, B of the first layer that
 * has all three; or Y; or the only channel there is. Fills idx[3] (the same
 * index three times for grey). Returns 0, -1 when there is nothing to show,
 * or -2 for a luminance/chroma image (Y with RY and BY), whose colour would
 * need the chroma reconstruction this decoder does not do: showing its Y
 * alone would silently turn a colour picture grey. */
static int choose_channels(const exr_attr_chlist_t *ch, int idx[3], int *grey, char *layer, size_t layerlen)
{
	int i;
	idx[0] = find_channel(ch, NULL, "R");
	idx[1] = find_channel(ch, NULL, "G");
	idx[2] = find_channel(ch, NULL, "B");
	*grey = 0;
	layer[0] = 0;
	if (idx[0] >= 0 && idx[1] >= 0 && idx[2] >= 0)
		return 0;

	for (i = 0; i < ch->num_channels; i++)
	{
		const char *n = ch->entries[i].name.str;
		const char *dot = strrchr(n, '.');
		size_t ll;
		if (!dot || strcmp(dot + 1, "R"))
			continue;
		ll = (size_t)(dot - n);
		if (ll + 1 > layerlen)
			continue;
		memcpy(layer, n, ll);
		layer[ll] = 0;
		idx[0] = i;
		idx[1] = find_channel(ch, layer, "G");
		idx[2] = find_channel(ch, layer, "B");
		if (idx[1] >= 0 && idx[2] >= 0)
			return 0;
	}
	layer[0] = 0;

	i = find_channel(ch, NULL, "Y");
	if (i >= 0 && (find_channel(ch, NULL, "RY") >= 0 || find_channel(ch, NULL, "BY") >= 0))
		return -2;
	if (i < 0 && ch->num_channels == 1)
		i = 0;
	if (i < 0)
		return -1;
	idx[0] = idx[1] = idx[2] = i;
	*grey = 1;
	return 0;
}

static const char *compression_name(exr_compression_t c)
{
	static const char *names[] = {"none", "rle", "zips", "zip", "piz", "pxr24", "b44", "b44a",
	                              "dwaa", "dwab", "htj2k256", "htj2k32", "lj2k", "zstd"};
	return (c >= 0 && (size_t)c < sizeof(names) / sizeof(names[0])) ? names[c] : "unknown";
}

/* Decodes one chunk into the picture's float buffer. */
static exr_result_t decode_chunk(exr_context_t ctxt, int part, const exr_chunk_info_t *cinfo,
                                 int px, int py, const int idx[3], exr_picture *pic,
                                 exr_decode_pipeline_t *decoder, int *initialized)
{
	exr_result_t rv;
	int c, k;

	if (!*initialized)
	{
		rv = exr_decoding_initialize(ctxt, part, cinfo, decoder);
		if (rv != EXR_ERR_SUCCESS)
			return rv;
		*initialized = 1;
	}
	else
	{
		rv = exr_decoding_update(ctxt, part, cinfo, decoder);
		if (rv != EXR_ERR_SUCCESS)
			return rv;
	}

	/* decoder->channels follows the order of the channel list. */
	for (c = 0; c < decoder->channel_count; c++)
	{
		exr_coding_channel_info_t *dc = &decoder->channels[c];
		dc->decode_to_ptr = NULL;
		for (k = 0; k < 3; k++)
		{
			if (idx[k] != c)
				continue;
			if (dc->x_samples != 1 || dc->y_samples != 1)
				return EXR_ERR_FEATURE_NOT_IMPLEMENTED;
			/* For grey, the one channel is decoded once into the first slot
			 * and copied afterwards. */
			dc->decode_to_ptr = (uint8_t *)(pic->pixels + ((size_t)py * pic->data_w + px) * 3 + k);
			dc->user_pixel_stride = 3 * sizeof(float);
			dc->user_line_stride = (int32_t)(pic->data_w * 3 * sizeof(float));
			dc->user_bytes_per_element = sizeof(float);
			dc->user_data_type = EXR_PIXEL_FLOAT;
			break;
		}
	}

	rv = exr_decoding_choose_default_routines(ctxt, part, decoder);
	if (rv != EXR_ERR_SUCCESS)
		return rv;
	return exr_decoding_run(ctxt, part, decoder);
}

int exr_decode(const unsigned char *data, size_t size, exr_picture *pic, char *msg, size_t msglen)
{
	exr_context_initializer_t init = EXR_DEFAULT_CONTEXT_INITIALIZER;
	exr_source src;
	exr_context_t ctxt = NULL;
	exr_decode_pipeline_t decoder = EXR_DECODE_PIPELINE_INITIALIZER;
	exr_attr_box2i_t dw, disp;
	const exr_attr_chlist_t *chlist = NULL;
	exr_storage_t storage;
	exr_compression_t comp;
	int nparts = 0, part = -1, p, idx[3] = {-1, -1, -1}, grey = 0, initialized = 0, yc = 0;
	char layer[256];
	exr_result_t rv = EXR_ERR_SUCCESS;
	int res = EXR_DEC_OK;

	if (msg && msglen)
		msg[0] = 0;
	memset(pic, 0, sizeof(*pic));

	src.data = data;
	src.size = size;
	src.msg = msg;
	src.msglen = msglen;
	init.user_data = &src;
	init.read_fn = src_read;
	init.size_fn = src_size;
	init.error_handler_fn = src_error;

	if (size < 4 || data[0] != 0x76 || data[1] != 0x2f || data[2] != 0x31 || data[3] != 0x01)
		return set_msg(msg, msglen, EXR_DEC_ERR_BITSTREAM, "not an OpenEXR file");

	if (exr_start_read(&ctxt, "stream", &init) != EXR_ERR_SUCCESS)
		return set_msg(msg, msglen, EXR_DEC_ERR_BITSTREAM, "unreadable OpenEXR header");

	exr_get_count(ctxt, &nparts);
	for (p = 0; p < nparts && part < 0; p++)
	{
		if (exr_get_storage(ctxt, p, &storage) != EXR_ERR_SUCCESS)
			continue;
		if (storage != EXR_STORAGE_SCANLINE && storage != EXR_STORAGE_TILED)
			continue;
		if (exr_get_channels(ctxt, p, &chlist) != EXR_ERR_SUCCESS || !chlist)
			continue;
		switch (choose_channels(chlist, idx, &grey, layer, sizeof(layer)))
		{
		case 0:
			part = p;
			break;
		case -2:
			yc = 1;
			break;
		}
	}
	if (part < 0 && yc)
	{
		res = set_msg(msg, msglen, EXR_DEC_ERR_LAYOUT, "luminance/chroma images (Y, RY, BY) are not supported");
		goto done;
	}
	if (part < 0)
	{
		res = set_msg(msg, msglen, EXR_DEC_ERR_LAYOUT,
		              "no scanline or tiled part with R, G, B, Y or a single channel (deep images are not supported)");
		goto done;
	}

	exr_get_storage(ctxt, part, &storage);
	exr_get_compression(ctxt, part, &comp);
	exr_get_data_window(ctxt, part, &dw);
	exr_get_display_window(ctxt, part, &disp);

	pic->compression = compression_name(comp);
	if (comp == EXR_COMPRESSION_HTJ2K256 || comp == EXR_COMPRESSION_HTJ2K32 || comp == EXR_COMPRESSION_LJ2K)
	{
		/* See exr_stubs.c. */
		res = set_msg(msg, msglen, EXR_DEC_ERR_DECODE, "HTJ2K compression is not supported");
		goto done;
	}
	pic->grey = grey;
	pic->data_x = dw.min.x;
	pic->data_y = dw.min.y;
	pic->data_w = dw.max.x - dw.min.x + 1;
	pic->data_h = dw.max.y - dw.min.y + 1;
	pic->disp_x = disp.min.x;
	pic->disp_y = disp.min.y;
	pic->disp_w = disp.max.x - disp.min.x + 1;
	pic->disp_h = disp.max.y - disp.min.y + 1;
	if (pic->data_w <= 0 || pic->data_h <= 0 || pic->disp_w <= 0 || pic->disp_h <= 0 ||
	    (uint64_t)pic->data_w * pic->data_h > EXR_MAX_PIXELS ||
	    (uint64_t)pic->disp_w * pic->disp_h > EXR_MAX_PIXELS)
	{
		res = set_msg(msg, msglen, EXR_DEC_ERR_LAYOUT, "data or display window empty or too large");
		goto done;
	}

	pic->pixels = (float *)calloc((size_t)pic->data_w * pic->data_h * 3, sizeof(float));
	if (!pic->pixels)
	{
		res = EXR_DEC_ERR_MEMORY;
		goto done;
	}

	if (storage == EXR_STORAGE_SCANLINE)
	{
		int32_t lines = 1, y;
		exr_get_scanlines_per_chunk(ctxt, part, &lines);
		for (y = dw.min.y; y <= dw.max.y && rv == EXR_ERR_SUCCESS; y += lines)
		{
			exr_chunk_info_t cinfo;
			rv = exr_read_scanline_chunk_info(ctxt, part, y, &cinfo);
			if (rv == EXR_ERR_SUCCESS)
				rv = decode_chunk(ctxt, part, &cinfo, 0, cinfo.start_y - dw.min.y, idx, pic, &decoder, &initialized);
		}
	}
	else
	{
		int32_t tw = 0, th = 0, lw = 0, lh = 0, tx, ty;
		rv = exr_get_tile_sizes(ctxt, part, 0, 0, &tw, &th);
		if (rv == EXR_ERR_SUCCESS)
			rv = exr_get_level_sizes(ctxt, part, 0, 0, &lw, &lh);
		for (ty = 0; rv == EXR_ERR_SUCCESS && ty * th < lh; ty++)
			for (tx = 0; rv == EXR_ERR_SUCCESS && tx * tw < lw; tx++)
			{
				exr_chunk_info_t cinfo;
				rv = exr_read_tile_chunk_info(ctxt, part, tx, ty, 0, 0, &cinfo);
				if (rv == EXR_ERR_SUCCESS)
					rv = decode_chunk(ctxt, part, &cinfo, tx * tw, ty * th, idx, pic, &decoder, &initialized);
			}
	}

	if (rv != EXR_ERR_SUCCESS)
	{
		char text[160];
		if (rv == EXR_ERR_FEATURE_NOT_IMPLEMENTED)
			snprintf(text, sizeof(text), "subsampled channels are not supported");
		else
			snprintf(text, sizeof(text), "%s", exr_get_default_error_message(rv));
		res = set_msg(msg, msglen, EXR_DEC_ERR_DECODE, text);
		goto done;
	}

	if (grey)
	{
		size_t i, n = (size_t)pic->data_w * pic->data_h;
		for (i = 0; i < n; i++)
			pic->pixels[3 * i + 1] = pic->pixels[3 * i + 2] = pic->pixels[3 * i];
	}

done:
	if (initialized)
		exr_decoding_destroy(ctxt, &decoder);
	exr_finish(&ctxt);
	if (res != EXR_DEC_OK)
	{
		free(pic->pixels);
		pic->pixels = NULL;
	}
	return res;
}

/* Calls fn(pixel or NULL, k) for each display-window pixel, in order. */
#define FOR_DISPLAY_PIXELS(pic, BODY)                                                   \
	do                                                                                  \
	{                                                                                   \
		int _x, _y;                                                                     \
		for (_y = 0; _y < (pic)->disp_h; _y++)                                          \
		{                                                                               \
			int _sy = (pic)->disp_y + _y - (pic)->data_y;                               \
			for (_x = 0; _x < (pic)->disp_w; _x++)                                      \
			{                                                                           \
				int _sx = (pic)->disp_x + _x - (pic)->data_x;                           \
				const float *src = (_sy >= 0 && _sy < (pic)->data_h && _sx >= 0 &&      \
				                    _sx < (pic)->data_w)                                \
				                       ? (pic)->pixels + ((size_t)_sy * (pic)->data_w + _sx) * 3 \
				                       : NULL;                                          \
				size_t o = ((size_t)_y * (pic)->disp_w + _x) * 3;                       \
				BODY                                                                    \
			}                                                                           \
		}                                                                               \
	} while (0)

static unsigned char to_srgb8(float v)
{
	double d;
	if (!(v > 0.0f)) /* also NaN */
		return 0;
	if (v >= 1.0f)
		return 255;
	d = v <= 0.0031308 ? 12.92 * v : 1.055 * pow(v, 1.0 / 2.4) - 0.055;
	return (unsigned char)(d * 255.0 + 0.5);
}

void exr_picture_to_rgb8(const exr_picture *pic, unsigned char *out)
{
	FOR_DISPLAY_PIXELS(pic, {
		int k;
		for (k = 0; k < 3; k++)
			out[o + k] = src ? to_srgb8(src[k]) : 0;
	});
}

void exr_picture_to_float(const exr_picture *pic, float *out)
{
	FOR_DISPLAY_PIXELS(pic, {
		int k;
		for (k = 0; k < 3; k++)
			out[o + k] = src ? src[k] : 0.0f;
	});
}

void exr_picture_free(exr_picture *pic)
{
	free(pic->pixels);
	pic->pixels = NULL;
}
