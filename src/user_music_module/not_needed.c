/* Parts of FFmpeg that its general code names but no audio decoder reaches: pictures, encoders, hardware, options in words, noise.
 * Defined here, the linker leaves FFmpeg's own out of the module (about 90 KiB). */
#include <libavcodec/codec_desc.h>
#include <stddef.h>

#define NONE(name) int name(void); int name(void) { return -1; }
#define NIL(name) void* name(void); void* name(void) { return NULL; }

/* What decode.c looks at of the kind of a codec: that it is sound */
const AVCodecDescriptor* avcodec_descriptor_get(enum AVCodecID id)
{
    static AVCodecDescriptor d = {.type = AVMEDIA_TYPE_AUDIO, .name = "", .props = AV_CODEC_PROP_INTRA_ONLY};
    d.id = id;
    return &d;
}

NIL(av_pix_fmt_desc_get)
NIL(av_get_pix_fmt_name)
NONE(av_get_pix_fmt)
NONE(av_pix_fmt_get_chroma_sub_sample)
NONE(av_pix_fmt_count_planes)
NONE(av_parse_video_size)
NONE(av_parse_video_rate)
NONE(av_parse_color)
NONE(av_parse_time)
NONE(av_expr_parse_and_eval)
NONE(av_sscanf)
NONE(av_get_random_seed)
NONE(ff_encode_preinit)
NIL(ff_encode_internal_alloc)
NONE(ff_encode_receive_frame)
NONE(ff_encode_flush_buffers)
NIL(av_hwdevice_get_type_name)
NONE(av_hwframe_get_buffer)
NONE(av_image_check_size2)
NONE(av_image_check_sar)
NONE(av_image_fill_linesizes)
NONE(av_image_fill_plane_sizes)
NONE(swri_rematrix_init)
NONE(swri_rematrix)
NONE(swri_rematrix_free)
NONE(swri_get_dither)
NONE(swri_dither_init)
NONE(swri_noise_shaping_int16)
NONE(swri_noise_shaping_int32)
NONE(swri_noise_shaping_float)
NONE(swri_noise_shaping_double)
NONE(av_hwframe_ctx_alloc)
NONE(av_image_fill_pointers)
NONE(av_write_image_line2)
NONE(avcodec_default_get_encode_buffer)
NONE(av_get_bits_per_pixel)
NONE(av_hwframe_transfer_data)
NONE(av_image_check_size)
NONE(av_color_range_name)
NONE(av_hwframe_ctx_init)
NONE(av_image_copy)
NONE(av_color_primaries_name)
NONE(av_color_transfer_name)
NONE(av_color_space_name)
NONE(av_chroma_location_name)
