/*
 *			GPAC - Multimedia Framework C SDK
 *
 *  This file is part of GPAC / OpenEXR decoder filter, based on OpenEXRCore,
 *  the C library of OpenEXR (https://github.com/AcademySoftwareFoundation/openexr).
 *
 *  Takes a whole .exr file and outputs one raw RGB frame: the display window,
 *  linear values clamped to [0, 1] and encoded with the sRGB transfer curve,
 *  as an image viewer shows an EXR at exposure 0. The OpenEXR calls live in
 *  exr_decode.c - see exr_decode.h.
 */

#include <gpac/filters.h>
#include <gpac/constants.h>
#include <string.h>
#include <stdlib.h>

#include "exr_decode.h"

typedef struct
{
	GF_FilterPid *ipid, *opid;
} GF_EXRDecCtx;

static GF_Err exrdec_configure_pid(GF_Filter *filter, GF_FilterPid *pid, Bool is_remove)
{
	GF_EXRDecCtx *ctx = (GF_EXRDecCtx *)gf_filter_get_udta(filter);

	if (is_remove)
	{
		if (ctx->opid)
		{
			gf_filter_pid_remove(ctx->opid);
			ctx->opid = NULL;
		}
		ctx->ipid = NULL;
		return GF_OK;
	}
	if (!gf_filter_pid_check_caps(pid))
		return GF_NOT_SUPPORTED;

	ctx->ipid = pid;
	gf_filter_pid_set_framing_mode(pid, GF_TRUE);

	if (!ctx->opid)
		ctx->opid = gf_filter_pid_new(filter);

	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_STREAM_TYPE, &PROP_UINT(GF_STREAM_VISUAL));
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_CODECID, &PROP_UINT(GF_CODECID_RAW));
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_PIXFMT, &PROP_UINT(GF_PIXEL_RGB));

	return GF_OK;
}

static GF_Err exrdec_process(GF_Filter *filter)
{
	GF_FilterPacket *pck, *dst_pck;
	u8 *data, *output;
	u32 size, width, height;
	exr_picture pic;
	char msg[256];
	int res;
	GF_EXRDecCtx *ctx = (GF_EXRDecCtx *)gf_filter_get_udta(filter);

	pck = gf_filter_pid_get_packet(ctx->ipid);
	if (!pck)
	{
		if (gf_filter_pid_is_eos(ctx->ipid))
		{
			gf_filter_pid_set_eos(ctx->opid);
			return GF_EOS;
		}
		return GF_OK;
	}
	data = (u8 *)gf_filter_pck_get_data(pck, &size);
	if (!data)
	{
		gf_filter_pid_drop_packet(ctx->ipid);
		return GF_IO_ERR;
	}

	res = exr_decode(data, size, &pic, msg, sizeof(msg));
	gf_filter_pid_drop_packet(ctx->ipid);

	switch (res)
	{
	case EXR_DEC_OK:
		break;
	case EXR_DEC_ERR_MEMORY:
		return GF_OUT_OF_MEM;
	case EXR_DEC_ERR_LAYOUT:
		GF_LOG(GF_LOG_ERROR, GF_LOG_CODEC, ("[EXRDec] %s\n", msg));
		return GF_NOT_SUPPORTED;
	default:
		GF_LOG(GF_LOG_ERROR, GF_LOG_CODEC, ("[EXRDec] %s\n", msg));
		return GF_NON_COMPLIANT_BITSTREAM;
	}

	width = (u32)pic.disp_w;
	height = (u32)pic.disp_h;
	GF_LOG(GF_LOG_INFO, GF_LOG_CODEC, ("[EXRDec] %ux%u, %s, %s compression\n", width, height,
	                                   pic.grey ? "single channel" : "RGB", pic.compression));

	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_WIDTH, &PROP_UINT(width));
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_HEIGHT, &PROP_UINT(height));
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_STRIDE, &PROP_UINT(width * 3));
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_PIXFMT, &PROP_UINT(GF_PIXEL_RGB));

	dst_pck = gf_filter_pck_new_alloc(ctx->opid, width * height * 3, &output);
	if (!dst_pck)
	{
		exr_picture_free(&pic);
		return GF_OUT_OF_MEM;
	}
	exr_picture_to_rgb8(&pic, output);
	exr_picture_free(&pic);

	gf_filter_pck_set_cts(dst_pck, 0);
	gf_filter_pck_set_sap(dst_pck, GF_FILTER_SAP_1);
	gf_filter_pck_send(dst_pck);

	gf_filter_pid_set_eos(ctx->opid);
	return GF_EOS;
}

static const char *exrdec_probe_data(const u8 *data, u32 size, GF_FilterProbeScore *score)
{
	if (size >= 4 && data[0] == 0x76 && data[1] == 0x2f && data[2] == 0x31 && data[3] == 0x01)
	{
		*score = GF_FPROBE_SUPPORTED;
		return "image/x-exr";
	}
	return NULL;
}

static const GF_FilterCapability EXRDecCaps[] =
	{
		CAP_UINT(GF_CAPS_INPUT, GF_PROP_PID_STREAM_TYPE, GF_STREAM_FILE),
		CAP_STRING(GF_CAPS_INPUT, GF_PROP_PID_FILE_EXT, "exr"),
		CAP_STRING(GF_CAPS_INPUT, GF_PROP_PID_MIME, "image/x-exr|image/aces"),
		CAP_UINT(GF_CAPS_OUTPUT, GF_PROP_PID_STREAM_TYPE, GF_STREAM_VISUAL),
		CAP_UINT(GF_CAPS_OUTPUT, GF_PROP_PID_CODECID, GF_CODECID_RAW),
};

GF_FilterRegister EXRDecoderRegister = {
	.name = "exrdec",
	GF_FS_SET_DESCRIPTION("OpenEXR decoder")
		GF_FS_SET_HELP("This filter decodes OpenEXR high dynamic range images using OpenEXRCore, shown as an image viewer does at exposure 0: linear values clamped to [0, 1] and encoded with the sRGB curve.")
			.private_size = sizeof(GF_EXRDecCtx),
	SETCAPS(EXRDecCaps),
	.configure_pid = exrdec_configure_pid,
	.process = exrdec_process,
	.probe_data = exrdec_probe_data,
};

const GF_FilterRegister *EMSCRIPTEN_KEEPALIVE exrdec_register(GF_FilterSession *session)
{
	return &EXRDecoderRegister;
}

#include "filter_register.h"
__attribute__((constructor))
void register_exrdec(void) {
    gf_filter_auto_register("exrdec", exrdec_register);
}
