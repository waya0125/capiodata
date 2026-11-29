#include "internal.h"
#include <stdlib.h>
#include <string.h>

#ifdef CAPIODATA_HAVE_FFMPEG
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>

typedef struct {
    capiodata_usb_t *usb;
    uint8_t ep;
    volatile int *running;
    capiodata_video_cb_t on_video;
    capiodata_audio_cb_t on_audio;
    void *userdata;
} mpeg2_io_t;

static int usb_avio_read(void *opaque, uint8_t *buf, int buf_size)
{
    mpeg2_io_t *io = (mpeg2_io_t *)opaque;
    while (*io->running) {
        int got = 0;
        int rc = cap_usb_bulk_read(io->usb, io->ep, buf, buf_size, &got, 500);
        if (rc == 0 && got > 0)
            return got;
    }
    return AVERROR_EOF;
}

int cap_gvmctz_decode_loop(capiodata_usb_t *usb, uint8_t ep, volatile int *running,
                           capiodata_video_cb_t on_video, capiodata_audio_cb_t on_audio,
                           void *userdata)
{
    mpeg2_io_t io = {usb, ep, running, on_video, on_audio, userdata};
    const int avio_buf_sz = 16384;
    uint8_t *avio_buf = av_malloc((size_t)avio_buf_sz);
    if (!avio_buf)
        return -1;

    AVIOContext *avio = avio_alloc_context(avio_buf, avio_buf_sz, 0, &io, usb_avio_read, NULL, NULL);
    if (!avio) {
        av_free(avio_buf);
        return -1;
    }

    AVFormatContext *fmt = avformat_alloc_context();
    if (!fmt) {
        avio_context_free(&avio);
        return -1;
    }
    fmt->pb = avio;
    fmt->flags |= AVFMT_FLAG_CUSTOM_IO | AVFMT_FLAG_NOBUFFER;

    if (avformat_open_input(&fmt, NULL, NULL, NULL) < 0) {
        avformat_free_context(fmt);
        avio_context_free(&avio);
        return -1;
    }
    if (avformat_find_stream_info(fmt, NULL) < 0) {
        avformat_close_input(&fmt);
        avio_context_free(&avio);
        return -1;
    }

    int v_idx = -1, a_idx = -1;
    for (unsigned int i = 0; i < fmt->nb_streams; i++) {
        enum AVMediaType t = fmt->streams[i]->codecpar->codec_type;
        if (t == AVMEDIA_TYPE_VIDEO && v_idx < 0) v_idx = (int)i;
        else if (t == AVMEDIA_TYPE_AUDIO && a_idx < 0) a_idx = (int)i;
    }

    AVCodecContext *vdec = NULL, *adec = NULL;
    if (v_idx >= 0) {
        const AVCodec *c = avcodec_find_decoder(fmt->streams[v_idx]->codecpar->codec_id);
        if (c) {
            vdec = avcodec_alloc_context3(c);
            avcodec_parameters_to_context(vdec, fmt->streams[v_idx]->codecpar);
            if (avcodec_open2(vdec, c, NULL) < 0) {
                avcodec_free_context(&vdec);
            }
        }
    }
    if (a_idx >= 0 && on_audio) {
        const AVCodec *c = avcodec_find_decoder(fmt->streams[a_idx]->codecpar->codec_id);
        if (c) {
            adec = avcodec_alloc_context3(c);
            avcodec_parameters_to_context(adec, fmt->streams[a_idx]->codecpar);
            if (avcodec_open2(adec, c, NULL) < 0) {
                avcodec_free_context(&adec);
            }
        }
    }

    AVPacket *pkt = av_packet_alloc();
    AVFrame *frm = av_frame_alloc();
    AVFrame *nv12 = av_frame_alloc();
    struct SwsContext *sws = NULL;
    struct SwrContext *swr = NULL;
    int nv12_w = 0, nv12_h = 0;
    uint8_t *pcm_buf = NULL;
    int pcm_cap = 0;

    while (*running && av_read_frame(fmt, pkt) >= 0) {
        if (pkt->stream_index == v_idx && vdec && on_video) {
            if (avcodec_send_packet(vdec, pkt) == 0) {
                while (avcodec_receive_frame(vdec, frm) == 0) {
                    if (frm->width != nv12_w || frm->height != nv12_h) {
                        av_frame_unref(nv12);
                        nv12->format = AV_PIX_FMT_NV12;
                        nv12->width = frm->width;
                        nv12->height = frm->height;
                        if (av_frame_get_buffer(nv12, 32) < 0)
                            break;
                        sws_freeContext(sws);
                        sws = sws_getContext(
                            frm->width, frm->height, (enum AVPixelFormat)frm->format,
                            frm->width, frm->height, AV_PIX_FMT_NV12,
                            SWS_BILINEAR, NULL, NULL, NULL);
                        nv12_w = frm->width;
                        nv12_h = frm->height;
                    }
                    if (sws) {
                        sws_scale(sws, (const uint8_t *const *)frm->data, frm->linesize,
                                  0, frm->height, nv12->data, nv12->linesize);
                        capiodata_video_frame_t vf;
                        memset(&vf, 0, sizeof(vf));
                        vf.data[0] = nv12->data[0];
                        vf.data[1] = nv12->data[1];
                        vf.linesize[0] = (uint32_t)nv12->linesize[0];
                        vf.linesize[1] = (uint32_t)nv12->linesize[1];
                        vf.width = (uint32_t)nv12->width;
                        vf.height = (uint32_t)nv12->height;
                        vf.format = CAPIODATA_PIXFMT_NV12;
                        vf.timestamp_ns = cap_now_ns();
                        on_video(&vf, userdata);
                    }
                }
            }
        } else if (pkt->stream_index == a_idx && adec && on_audio) {
            if (avcodec_send_packet(adec, pkt) == 0) {
                while (avcodec_receive_frame(adec, frm) == 0) {
                    if (!swr) {
                        AVChannelLayout out_ch = AV_CHANNEL_LAYOUT_STEREO;
                        swr_alloc_set_opts2(&swr, &out_ch, AV_SAMPLE_FMT_S16, 48000,
                                            &frm->ch_layout, (enum AVSampleFormat)frm->format,
                                            frm->sample_rate, 0, NULL);
                        if (swr && swr_init(swr) < 0)
                            swr_free(&swr);
                    }
                    if (swr) {
                        int out_samples = av_rescale_rnd(
                            swr_get_delay(swr, frm->sample_rate) + frm->nb_samples,
                            48000, frm->sample_rate, AV_ROUND_UP);
                        int need = out_samples * 4; /* 2ch * S16 */
                        if (need > pcm_cap) {
                            uint8_t *nb = realloc(pcm_buf, (size_t)need);
                            if (!nb) break;
                            pcm_buf = nb;
                            pcm_cap = need;
                        }
                        uint8_t *out_planes[1] = {pcm_buf};
                        int got = swr_convert(swr, out_planes, out_samples,
                                              (const uint8_t **)frm->extended_data, frm->nb_samples);
                        if (got > 0) {
                            capiodata_audio_frame_t af;
                            memset(&af, 0, sizeof(af));
                            af.data = pcm_buf;
                            af.frames = (uint32_t)got;
                            af.sample_rate = 48000;
                            af.channels = 2;
                            af.timestamp_ns = cap_now_ns();
                            on_audio(&af, userdata);
                        }
                    }
                }
            }
        }
        av_packet_unref(pkt);
    }

    free(pcm_buf);
    swr_free(&swr);
    sws_freeContext(sws);
    av_frame_free(&nv12);
    av_frame_free(&frm);
    av_packet_free(&pkt);
    avcodec_free_context(&vdec);
    avcodec_free_context(&adec);
    avformat_close_input(&fmt);
    avio_context_free(&avio);
    return 0;
}
#endif
