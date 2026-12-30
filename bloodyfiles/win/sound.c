#define COBJMACROS
#define CINTERFACE
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <codecapi.h>
#include <stdint.h>
#include <stdlib.h>
#include <wchar.h>

#define RELEASE(type, p) do { if (p) { type##_Release(p); p = NULL; } } while (0)
#define FIRST_AUDIO ((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM)
#define FIRST_VIDEO ((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM)

enum { TO_MP3 = 4, TO_M4A, TO_WAV, TO_FLAC, TO_WMA, TO_MP4 };

static UINT32 number(IMFMediaType *t, const GUID *key) {
    UINT32 v = 0;
    IMFMediaType_GetUINT32(t, key, &v);
    return v;
}

static IMFMediaType *offered(const GUID *subtype, UINT32 rate, UINT32 channels) {
    IMFCollection *all = NULL;
    IMFMediaType *best = NULL;
    DWORD count = 0;
    long best_off = 0x7FFFFFFF;
    if (FAILED(MFTranscodeGetAudioOutputAvailableTypes(subtype, MFT_ENUM_FLAG_ALL, NULL, &all))) return NULL;
    IMFCollection_GetElementCount(all, &count);
    for (DWORD k = 0; k < count; k++) {
        IUnknown *u = NULL;
        IMFMediaType *t = NULL;
        if (FAILED(IMFCollection_GetElement(all, k, &u))) continue;
        if (SUCCEEDED(IUnknown_QueryInterface(u, &IID_IMFMediaType, (void **)&t)) &&
            number(t, &MF_MT_AUDIO_SAMPLES_PER_SECOND) == rate && number(t, &MF_MT_AUDIO_NUM_CHANNELS) == channels) {
            UINT32 bits = number(t, &MF_MT_AUDIO_BITS_PER_SAMPLE);
            long off = labs((long)number(t, &MF_MT_AUDIO_AVG_BYTES_PER_SECOND) - 24000) + (bits && bits != 16 ? 1000000 : 0);
            if (off < best_off) {
                RELEASE(IMFMediaType, best);
                best = t;
                IMFMediaType_AddRef(best);
                best_off = off;
            }
        }
        RELEASE(IMFMediaType, t);
        IUnknown_Release(u);
    }
    IMFCollection_Release(all);
    return best;
}

static int sound(IMFSourceReader *in, IMFSinkWriter *out, uint32_t format, DWORD *stream) {
    IMFMediaType *native = NULL, *want = NULL, *got = NULL, *to = NULL;
    int ok = 0;
    if (FAILED(IMFSourceReader_GetNativeMediaType(in, FIRST_AUDIO, 0, &native))) return 0;
    UINT32 rate = number(native, &MF_MT_AUDIO_SAMPLES_PER_SECOND), channels = number(native, &MF_MT_AUDIO_NUM_CHANNELS);
    // The encoders take these two rates and at most two channels; only WAV keeps any rate.
    if (format != TO_WAV) rate = rate == 44100 || rate == 22050 || rate == 11025 ? 44100 : 48000;
    else if (!rate) rate = 44100;
    // Windows' WMA encoder has next to nothing for one channel.
    channels = channels == 1 && format != TO_WMA ? 1 : 2;
    if (FAILED(MFCreateMediaType(&want))) goto done;
    IMFMediaType_SetGUID(want, &MF_MT_MAJOR_TYPE, &MFMediaType_Audio);
    IMFMediaType_SetGUID(want, &MF_MT_SUBTYPE, &MFAudioFormat_PCM);
    IMFMediaType_SetUINT32(want, &MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    IMFMediaType_SetUINT32(want, &MF_MT_AUDIO_SAMPLES_PER_SECOND, rate);
    IMFMediaType_SetUINT32(want, &MF_MT_AUDIO_NUM_CHANNELS, channels);
    IMFMediaType_SetUINT32(want, &MF_MT_AUDIO_BLOCK_ALIGNMENT, channels * 2);
    IMFMediaType_SetUINT32(want, &MF_MT_AUDIO_AVG_BYTES_PER_SECOND, rate * channels * 2);
    if (FAILED(IMFSourceReader_SetCurrentMediaType(in, FIRST_AUDIO, NULL, want))) goto done;
    if (FAILED(IMFSourceReader_GetCurrentMediaType(in, FIRST_AUDIO, &got))) goto done;
    if (format == TO_WAV) { to = got; IMFMediaType_AddRef(to); }
    else to = offered(format == TO_MP3 ? &MFAudioFormat_MP3 : format == TO_FLAC ? &MFAudioFormat_FLAC
                      : format == TO_WMA ? &MFAudioFormat_WMAudioV9 : &MFAudioFormat_AAC, rate, channels);
    if (!to) goto done;
    ok = SUCCEEDED(IMFSinkWriter_AddStream(out, to, stream)) && SUCCEEDED(IMFSinkWriter_SetInputMediaType(out, *stream, got, NULL));
done:
    RELEASE(IMFMediaType, to);
    RELEASE(IMFMediaType, got);
    RELEASE(IMFMediaType, want);
    RELEASE(IMFMediaType, native);
    return ok;
}

static int picture(IMFSourceReader *in, IMFSinkWriter *out, DWORD *stream) {
    IMFMediaType *native = NULL, *want = NULL, *got = NULL, *to = NULL;
    int ok = 0;
    UINT64 size = 0, pace = 0;
    if (FAILED(IMFSourceReader_GetNativeMediaType(in, FIRST_VIDEO, 0, &native))) return 0;
    IMFMediaType_GetUINT64(native, &MF_MT_FRAME_SIZE, &size);
    IMFMediaType_GetUINT64(native, &MF_MT_FRAME_RATE, &pace);
    UINT32 w = (UINT32)(size >> 32), h = (UINT32)size;
    UINT32 longer = w > h ? w : h, shorter = w > h ? h : w;
    if (longer > 3840 || shorter > 2160) {
        double fit = 3840.0 / longer < 2160.0 / shorter ? 3840.0 / longer : 2160.0 / shorter;
        w = (UINT32)(w * fit);
        h = (UINT32)(h * fit);
    }
    w = (w + 1) & ~1u;
    h = (h + 1) & ~1u;
    UINT32 up = (UINT32)(pace >> 32), down = (UINT32)pace;
    if (!up || !down) { up = 30; down = 1; }
    if (!w || !h) goto done;
    if (FAILED(MFCreateMediaType(&want))) goto done;
    IMFMediaType_SetGUID(want, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
    IMFMediaType_SetGUID(want, &MF_MT_SUBTYPE, &MFVideoFormat_NV12);
    IMFMediaType_SetUINT64(want, &MF_MT_FRAME_SIZE, (UINT64)w << 32 | h);
    if (FAILED(IMFSourceReader_SetCurrentMediaType(in, FIRST_VIDEO, NULL, want))) goto done;
    if (FAILED(IMFSourceReader_GetCurrentMediaType(in, FIRST_VIDEO, &got))) goto done;
    double rate = (double)w * h * up / down * 0.125;
    if (FAILED(MFCreateMediaType(&to))) goto done;
    IMFMediaType_SetGUID(to, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
    IMFMediaType_SetGUID(to, &MF_MT_SUBTYPE, &MFVideoFormat_H264);
    IMFMediaType_SetUINT32(to, &MF_MT_AVG_BITRATE, rate > 40e6 ? 40000000 : rate < 500e3 ? 500000 : (UINT32)rate);
    IMFMediaType_SetUINT32(to, &MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    IMFMediaType_SetUINT32(to, &MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High);
    IMFMediaType_SetUINT64(to, &MF_MT_FRAME_SIZE, (UINT64)w << 32 | h);
    IMFMediaType_SetUINT64(to, &MF_MT_FRAME_RATE, (UINT64)up << 32 | down);
    UINT32 turn = 0;
    if (SUCCEEDED(IMFMediaType_GetUINT32(native, &MF_MT_VIDEO_ROTATION, &turn))) IMFMediaType_SetUINT32(to, &MF_MT_VIDEO_ROTATION, turn);
    ok = SUCCEEDED(IMFSinkWriter_AddStream(out, to, stream)) && SUCCEEDED(IMFSinkWriter_SetInputMediaType(out, *stream, got, NULL));
done:
    RELEASE(IMFMediaType, to);
    RELEASE(IMFMediaType, got);
    RELEASE(IMFMediaType, want);
    RELEASE(IMFMediaType, native);
    return ok;
}

int blood_bf_to_media(const wchar_t *from, const wchar_t *to, uint32_t format) {
    IMFSourceReader *in = NULL;
    IMFSinkWriter *out = NULL;
    IMFAttributes *how = NULL;
    DWORD audio = 0, video = 0;
    int ok = 0, begun = 0, has_audio = 0, has_video = 0;
    if (FAILED(MFStartup(MF_VERSION, MFSTARTUP_LITE))) return 0;
    if (FAILED(MFCreateAttributes(&how, 2))) goto done;
    IMFAttributes_SetUINT32(how, &MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);
    if (FAILED(MFCreateSourceReaderFromURL(from, how, &in))) goto done;
    IMFAttributes_DeleteAllItems(how);
    IMFAttributes_SetUINT32(how, &MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
    if (FAILED(MFCreateSinkWriterFromURL(to, NULL, how, &out))) goto done;
    begun = 1;
    IMFSourceReader_SetStreamSelection(in, (DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
    if (format == TO_MP4) {
        IMFSourceReader_SetStreamSelection(in, FIRST_VIDEO, TRUE);
        if (!picture(in, out, &video)) goto done;
        has_video = 1;
    }
    IMFSourceReader_SetStreamSelection(in, FIRST_AUDIO, TRUE);
    IMFMediaType *any = NULL;
    if (SUCCEEDED(IMFSourceReader_GetNativeMediaType(in, FIRST_AUDIO, 0, &any))) {
        RELEASE(IMFMediaType, any);
        if (!sound(in, out, format, &audio)) goto done;
        has_audio = 1;
    } else {
        IMFSourceReader_SetStreamSelection(in, FIRST_AUDIO, FALSE);
        if (!has_video) goto done;
    }
    if (FAILED(IMFSinkWriter_BeginWriting(out))) goto done;
    DWORD video_at = MAXDWORD;
    for (DWORD k = 0; has_video && k < 32; k++) {
        IMFMediaType *t = NULL;
        GUID major;
        BOOL on = FALSE;
        if (FAILED(IMFSourceReader_GetStreamSelection(in, k, &on))) break;
        if (on && SUCCEEDED(IMFSourceReader_GetCurrentMediaType(in, k, &t))) {
            if (SUCCEEDED(IMFMediaType_GetGUID(t, &MF_MT_MAJOR_TYPE, &major)) && IsEqualGUID(&major, &MFMediaType_Video)) video_at = k;
            IMFMediaType_Release(t);
        }
    }
    int left = has_audio + has_video;
    while (left > 0) {
        DWORD from_stream = 0, flags = 0;
        LONGLONG when = 0;
        IMFSample *sample = NULL;
        if (FAILED(IMFSourceReader_ReadSample(in, (DWORD)MF_SOURCE_READER_ANY_STREAM, 0, &from_stream, &flags, &when, &sample))) goto done;
        DWORD target = has_video && from_stream == video_at ? video : audio;
        if (flags & MF_SOURCE_READERF_ERROR) { RELEASE(IMFSample, sample); goto done; }
        if (flags & MF_SOURCE_READERF_STREAMTICK) IMFSinkWriter_SendStreamTick(out, target, when);
        if (sample && FAILED(IMFSinkWriter_WriteSample(out, target, sample))) { RELEASE(IMFSample, sample); goto done; }
        RELEASE(IMFSample, sample);
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
            IMFSinkWriter_NotifyEndOfSegment(out, target);
            left--;
        }
    }
    ok = SUCCEEDED(IMFSinkWriter_Finalize(out));
done:
    RELEASE(IMFSinkWriter, out);
    RELEASE(IMFSourceReader, in);
    RELEASE(IMFAttributes, how);
    if (!ok && begun) DeleteFileW(to);
    MFShutdown();
    return ok;
}
