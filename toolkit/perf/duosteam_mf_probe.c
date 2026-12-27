/*
 * duosteam_mf_probe.c — Standalone Win64 Windows Media Foundation Decode Probe
 *
 * Uses official mfplat.dll / mfreadwrite.dll (MFStartup + MFCreateSourceReaderFromURL)
 * to decode video frames from an input .mp4 (H.264 / HEVC / VP9 / VP8) under Hangover
 * Wine + winegstreamer, reporting negotiated format, resolution, frame count, timing,
 * and basic non-zero frame luma sanity so QA can verify Qualcomm Venus V4L2 hardware
 * decode (v4l2h264dec / v4l2vp9dec) vs software avdec_* fallback.
 *
 * Usage:
 *   duosteam_mf_probe.exe <input.mp4> [--max-frames N] [--fmt nv12|rgb32] [--no-vp] [--strict]
 */

#define COBJMACROS
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <objbase.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void guid_to_fourcc_str(const GUID *g, char out[64]) {
    if (IsEqualGUID(g, &MFVideoFormat_H264)) {
        snprintf(out, 64, "H264");
        return;
    }
    if (IsEqualGUID(g, &MFVideoFormat_HEVC)) {
        snprintf(out, 64, "HEVC");
        return;
    }
    if (IsEqualGUID(g, &MFVideoFormat_VP90)) {
        snprintf(out, 64, "VP90");
        return;
    }
    if (IsEqualGUID(g, &MFVideoFormat_VP80)) {
        snprintf(out, 64, "VP80");
        return;
    }
    if (IsEqualGUID(g, &MFVideoFormat_NV12)) {
        snprintf(out, 64, "NV12");
        return;
    }
    if (IsEqualGUID(g, &MFVideoFormat_I420)) {
        snprintf(out, 64, "I420");
        return;
    }
    if (IsEqualGUID(g, &MFVideoFormat_YUY2)) {
        snprintf(out, 64, "YUY2");
        return;
    }
    if (IsEqualGUID(g, &MFVideoFormat_RGB32)) {
        snprintf(out, 64, "RGB32");
        return;
    }
    if (IsEqualGUID(g, &MFVideoFormat_ARGB32)) {
        snprintf(out, 64, "ARGB32");
        return;
    }
    /* Printable FourCC check on Data1 */
    unsigned char c0 = (unsigned char)(g->Data1 & 0xFFu);
    unsigned char c1 = (unsigned char)((g->Data1 >> 8) & 0xFFu);
    unsigned char c2 = (unsigned char)((g->Data1 >> 16) & 0xFFu);
    unsigned char c3 = (unsigned char)((g->Data1 >> 24) & 0xFFu);
    if (c0 >= 32 && c0 < 127 && c1 >= 32 && c1 < 127 &&
        c2 >= 32 && c2 < 127 && c3 >= 32 && c3 < 127) {
        snprintf(out, 64, "%c%c%c%c", c0, c1, c2, c3);
        return;
    }
    snprintf(out, 64, "%08lX-%04X-%04X",
             (unsigned long)g->Data1, (unsigned int)g->Data2, (unsigned int)g->Data3);
}

static HRESULT set_output_subtype(IMFSourceReader *reader, const GUID *subtype) {
    IMFMediaType *out_type = NULL;
    HRESULT hr = MFCreateMediaType(&out_type);
    if (FAILED(hr))
        return hr;

    hr = IMFMediaType_SetGUID(out_type, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
    if (SUCCEEDED(hr))
        hr = IMFMediaType_SetGUID(out_type, &MF_MT_SUBTYPE, subtype);
    if (SUCCEEDED(hr))
        hr = IMFSourceReader_SetCurrentMediaType(
            reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, NULL, out_type);

    IMFMediaType_Release(out_type);
    return hr;
}

static wchar_t *utf8_path_to_win_wide(const char *path) {
    /* Convert POSIX /path/to/file.mp4 to Z:\path\to\file.mp4 for Wine MF convenience */
    char normalized[4096];
    if (path[0] == '/') {
        snprintf(normalized, sizeof(normalized), "Z:%s", path);
        for (size_t i = 0; normalized[i] != '\0'; ++i) {
            if (normalized[i] == '/')
                normalized[i] = '\\';
        }
        path = normalized;
    }
    int wlen = MultiByteToWideChar(CP_UTF8, 0, path, -1, NULL, 0);
    if (wlen <= 0)
        return NULL;
    wchar_t *wbuf = (wchar_t *)calloc((size_t)wlen, sizeof(wchar_t));
    if (!wbuf)
        return NULL;
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, wbuf, wlen) <= 0) {
        free(wbuf);
        return NULL;
    }
    return wbuf;
}

static void print_usage(void) {
    fprintf(stderr,
            "Usage: duosteam_mf_probe.exe <input.mp4> [--max-frames N] [--fmt nv12|rgb32] [--no-vp] [--strict]\n");
}

int main(int argc, char **argv) {
    if (argc < 2) {
        print_usage();
        return 2;
    }

    const char *input_path = NULL;
    int max_frames = 120;
    int want_rgb32 = 0;
    int enable_vp = 1;
    int strict_fmt = 0;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--max-frames") == 0 && i + 1 < argc) {
            max_frames = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--fmt") == 0 && i + 1 < argc) {
            const char *f = argv[++i];
            if (_stricmp(f, "rgb32") == 0) {
                want_rgb32 = 1;
            } else if (_stricmp(f, "nv12") == 0) {
                want_rgb32 = 0;
            } else {
                fprintf(stderr, "MF_PROBE_ERR: unsupported --fmt '%s' (use nv12 or rgb32)\n", f);
                return 2;
            }
        } else if (strcmp(argv[i], "--no-vp") == 0) {
            enable_vp = 0;
        } else if (strcmp(argv[i], "--strict") == 0) {
            strict_fmt = 1;
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            print_usage();
            return 0;
        } else if (argv[i][0] != '-' && input_path == NULL) {
            input_path = argv[i];
        } else {
            fprintf(stderr, "MF_PROBE_ERR: unknown argument '%s'\n", argv[i]);
            print_usage();
            return 2;
        }
    }

    if (!input_path || input_path[0] == '\0') {
        print_usage();
        return 2;
    }

    wchar_t *wurl = utf8_path_to_win_wide(input_path);
    if (!wurl) {
        fprintf(stderr, "MF_PROBE_ERR: failed converting path to UTF-16\n");
        return 1;
    }

    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (FAILED(hr)) {
        fprintf(stderr, "MF_PROBE_ERR: CoInitializeEx failed hr=0x%08lX\n", (unsigned long)hr);
        free(wurl);
        return 1;
    }

    hr = MFStartup(MF_VERSION, MFSTARTUP_FULL);
    if (FAILED(hr)) {
        fprintf(stderr, "MF_PROBE_ERR: MFStartup failed hr=0x%08lX\n", (unsigned long)hr);
        CoUninitialize();
        free(wurl);
        return 1;
    }

    IMFAttributes *attrs = NULL;
    IMFSourceReader *reader = NULL;
    if (enable_vp) {
        hr = MFCreateAttributes(&attrs, 1);
        if (SUCCEEDED(hr) && attrs) {
            IMFAttributes_SetUINT32(attrs, &MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
        }
    }

    LARGE_INTEGER freq, t_open_start, t_decode_start, t_first_frame, t_decode_end;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t_open_start);

    hr = MFCreateSourceReaderFromURL(wurl, attrs, &reader);
    if (attrs)
        IMFAttributes_Release(attrs);
    free(wurl);

    if (FAILED(hr) || !reader) {
        fprintf(stderr, "MF_PROBE_ERR: MFCreateSourceReaderFromURL failed hr=0x%08lX path=%s\n",
                (unsigned long)hr, input_path);
        MFShutdown();
        CoUninitialize();
        return 1;
    }

    /* Disable all non-video streams to isolate video decoder CPU/VPU load */
    IMFSourceReader_SetStreamSelection(reader, (DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
    IMFSourceReader_SetStreamSelection(reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);

    /* Inspect native source video codec & dimensions */
    char src_fmt[64] = "UNKNOWN";
    UINT32 src_w = 0, src_h = 0;
    {
        IMFMediaType *native_type = NULL;
        if (SUCCEEDED(IMFSourceReader_GetNativeMediaType(
                reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &native_type)) &&
            native_type) {
            GUID sub = {0};
            if (SUCCEEDED(IMFMediaType_GetGUID(native_type, &MF_MT_SUBTYPE, &sub)))
                guid_to_fourcc_str(&sub, src_fmt);
            UINT64 frame_sz = 0;
            if (SUCCEEDED(IMFMediaType_GetUINT64(native_type, &MF_MT_FRAME_SIZE, &frame_sz))) {
                src_w = (UINT32)(frame_sz >> 32);
                src_h = (UINT32)(frame_sz & 0xFFFFFFFFu);
            }
            IMFMediaType_Release(native_type);
        }
    }

    /* Request uncompressed output subtype (default NV12 for direct Venus V4L2 caps match) */
    const GUID *primary_sub = want_rgb32 ? &MFVideoFormat_RGB32 : &MFVideoFormat_NV12;
    const GUID *fallback_sub = want_rgb32 ? &MFVideoFormat_NV12 : &MFVideoFormat_RGB32;
    int used_fallback = 0;

    hr = set_output_subtype(reader, primary_sub);
    if (FAILED(hr)) {
        fprintf(stderr, "MF_PROBE_WARN: SetCurrentMediaType(%s) failed hr=0x%08lX\n",
                want_rgb32 ? "RGB32" : "NV12", (unsigned long)hr);
        if (!strict_fmt) {
            hr = set_output_subtype(reader, fallback_sub);
            if (SUCCEEDED(hr))
                used_fallback = 1;
        }
    }
    if (FAILED(hr)) {
        fprintf(stderr, "MF_PROBE_ERR: SetCurrentMediaType failed hr=0x%08lX\n", (unsigned long)hr);
        IMFSourceReader_Release(reader);
        MFShutdown();
        CoUninitialize();
        return 1;
    }

    char out_fmt[64] = "UNKNOWN";
    UINT32 out_w = src_w, out_h = src_h;
    {
        IMFMediaType *cur_type = NULL;
        if (SUCCEEDED(IMFSourceReader_GetCurrentMediaType(
                reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur_type)) &&
            cur_type) {
            GUID sub = {0};
            if (SUCCEEDED(IMFMediaType_GetGUID(cur_type, &MF_MT_SUBTYPE, &sub)))
                guid_to_fourcc_str(&sub, out_fmt);
            UINT64 frame_sz = 0;
            if (SUCCEEDED(IMFMediaType_GetUINT64(cur_type, &MF_MT_FRAME_SIZE, &frame_sz))) {
                out_w = (UINT32)(frame_sz >> 32);
                out_h = (UINT32)(frame_sz & 0xFFFFFFFFu);
            }
            IMFMediaType_Release(cur_type);
        }
    }

    QueryPerformanceCounter(&t_decode_start);
    t_first_frame = t_decode_start;

    int frames = 0;
    int nonzero_frames = 0;
    uint64_t total_bytes = 0;
    uint64_t luma_checksum = 0;
    int eof = 0;

    while (max_frames <= 0 || frames < max_frames) {
        DWORD stream_idx = 0;
        DWORD flags = 0;
        LONGLONG ts = 0;
        IMFSample *sample = NULL;

        hr = IMFSourceReader_ReadSample(
            reader,
            (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM,
            0,
            &stream_idx,
            &flags,
            &ts,
            &sample);

        if (FAILED(hr)) {
            fprintf(stderr, "MF_PROBE_ERR: ReadSample failed at frame=%d hr=0x%08lX\n",
                    frames, (unsigned long)hr);
            if (sample)
                IMFSample_Release(sample);
            break;
        }

        if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) {
            IMFMediaType *cur_type = NULL;
            if (SUCCEEDED(IMFSourceReader_GetCurrentMediaType(
                    reader, (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur_type)) &&
                cur_type) {
                GUID sub = {0};
                if (SUCCEEDED(IMFMediaType_GetGUID(cur_type, &MF_MT_SUBTYPE, &sub)))
                    guid_to_fourcc_str(&sub, out_fmt);
                UINT64 frame_sz = 0;
                if (SUCCEEDED(IMFMediaType_GetUINT64(cur_type, &MF_MT_FRAME_SIZE, &frame_sz))) {
                    out_w = (UINT32)(frame_sz >> 32);
                    out_h = (UINT32)(frame_sz & 0xFFFFFFFFu);
                }
                IMFMediaType_Release(cur_type);
            }
        }

        if (sample) {
            if (frames == 0)
                QueryPerformanceCounter(&t_first_frame);

            IMFMediaBuffer *buf = NULL;
            if (SUCCEEDED(IMFSample_ConvertToContiguousBuffer(sample, &buf)) && buf) {
                BYTE *data = NULL;
                DWORD max_len = 0, cur_len = 0;
                if (SUCCEEDED(IMFMediaBuffer_Lock(buf, &data, &max_len, &cur_len)) && data) {
                    total_bytes += (uint64_t)cur_len;
                    /* Sample up to 256 evenly spaced bytes to verify non-empty frame data */
                    if (cur_len > 0) {
                        uint64_t acc = 0;
                        DWORD step = (cur_len > 256) ? (cur_len / 256) : 1;
                        for (DWORD off = 0; off < cur_len; off += step)
                            acc += data[off];
                        if (acc > 0)
                            ++nonzero_frames;
                        luma_checksum ^= (acc + (uint64_t)frames * 2654435761ULL);
                    }
                    IMFMediaBuffer_Unlock(buf);
                }
                IMFMediaBuffer_Release(buf);
            }
            IMFSample_Release(sample);
            ++frames;
        }

        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
            eof = 1;
            break;
        }
    }

    QueryPerformanceCounter(&t_decode_end);

    double open_ms = 1000.0 * (double)(t_decode_start.QuadPart - t_open_start.QuadPart) / (double)freq.QuadPart;
    double first_frame_ms = (frames > 0)
        ? (1000.0 * (double)(t_first_frame.QuadPart - t_decode_start.QuadPart) / (double)freq.QuadPart)
        : 0.0;
    double elapsed_ms = 1000.0 * (double)(t_decode_end.QuadPart - t_decode_start.QuadPart) / (double)freq.QuadPart;
    double fps = (elapsed_ms > 0.001) ? ((double)frames * 1000.0 / elapsed_ms) : 0.0;
    uint64_t avg_bytes = (frames > 0) ? (total_bytes / (uint64_t)frames) : 0;

    IMFSourceReader_Release(reader);
    MFShutdown();
    CoUninitialize();

    printf("MF_PROBE_%s frames=%d nonzero=%d src=%s out=%s fallback=%d res=%ux%u open_ms=%.2f first_frame_ms=%.2f elapsed_ms=%.2f fps=%.2f avg_bytes=%llu eof=%d csum=%016llx\n",
           (frames > 0) ? "OK" : "FAIL",
           frames,
           nonzero_frames,
           src_fmt,
           out_fmt,
           used_fallback,
           (unsigned int)out_w,
           (unsigned int)out_h,
           open_ms,
           first_frame_ms,
           elapsed_ms,
           fps,
           (unsigned long long)avg_bytes,
           eof,
           (unsigned long long)luma_checksum);

    return (frames > 0) ? 0 : 1;
}
