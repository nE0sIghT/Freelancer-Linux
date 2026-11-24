// Native synchronous ACM subset used by SoundManager and SoundStreamer.
// libmpg123 is a dynamically linked system dependency (LGPL-2.1).
#include "msacm.h"
#include <mpg123.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace {
struct DecoderDelete { void operator()(mpg123_handle* p) const { if (p) mpg123_delete(p); } };
using Decoder = std::unique_ptr<mpg123_handle, DecoderDelete>;
struct Stream {
    WAVEFORMATEX source{}, destination{};
    Decoder decoder;
    std::unordered_set<ACMSTREAMHEADER*> prepared;
};
struct State {
    std::mutex mutex;
    std::unordered_map<HACMDRIVER, std::unique_ptr<char>> drivers;
    bool initialized = mpg123_init() == MPG123_OK;
    std::unordered_map<HACMSTREAM, std::unique_ptr<Stream>> streams;
    ~State() { streams.clear(); if (initialized) mpg123_exit(); }
};
State& state() { static State value; return value; }
char driverIdToken;
HACMDRIVERID driver_id() { return reinterpret_cast<HACMDRIVERID>(&driverIdToken); }
bool valid_driver(HACMDRIVER driver) {
    return !driver || state().drivers.count(driver);
}
bool valid_source(const WAVEFORMATEX* f) {
    return f && (f->wFormatTag == WAVE_FORMAT_MPEGLAYER3 || f->wFormatTag == WAVE_FORMAT_MPEG) &&
        (f->nChannels == 1 || f->nChannels == 2) && f->nSamplesPerSec &&
        f->nSamplesPerSec <= 48000 && f->nAvgBytesPerSec && f->nBlockAlign && !f->wBitsPerSample;
}
bool pcm_format(const WAVEFORMATEX* f, WAVEFORMATEX& pcm) {
    if (!valid_source(f)) return false;
    pcm = {}; pcm.wFormatTag = WAVE_FORMAT_PCM;
    pcm.nChannels = f->nChannels; pcm.nSamplesPerSec = f->nSamplesPerSec;
    pcm.wBitsPerSample = 16; pcm.nBlockAlign = pcm.nChannels * 2;
    pcm.nAvgBytesPerSec = pcm.nSamplesPerSec * pcm.nBlockAlign;
    return true;
}
Decoder make_decoder(const WAVEFORMATEX& f) {
    Decoder decoder(mpg123_new(nullptr, nullptr));
    if (!decoder) return {};
    // Retail consumers trim encoder delay/fact themselves. Do not trim twice,
    // resample, or hide a declared/actual source channel mismatch.
    if (mpg123_param(decoder.get(), MPG123_REMOVE_FLAGS,
                    MPG123_GAPLESS | MPG123_AUTO_RESAMPLE, 0) != MPG123_OK ||
        mpg123_param(decoder.get(), MPG123_ADD_FLAGS, MPG123_QUIET, 0) != MPG123_OK ||
        mpg123_format_none(decoder.get()) != MPG123_OK ||
        mpg123_format(decoder.get(), f.nSamplesPerSec, f.nChannels,
                      MPG123_ENC_SIGNED_16) != MPG123_OK ||
        mpg123_open_feed(decoder.get()) != MPG123_OK) return {};
    return decoder;
}
Stream* find_stream(HACMSTREAM handle) {
    auto& streams = state().streams;
    auto it = streams.find(handle); return it == streams.end() ? nullptr : it->second.get();
}
bool valid_header(ACMSTREAMHEADER* h) {
    return h && h->cbStruct >= sizeof(*h) &&
        (!h->cbSrcLength || h->pbSrc) && (!h->cbDstLength || h->pbDst);
}
}

DWORD ACMAPI acmGetVersion() { return 0x04000000u; }
MMRESULT ACMAPI acmDriverEnum(ACMDRIVERENUMCB callback, DWORD_PTR instance, DWORD flags) {
    if (!callback || (flags & ~(ACM_DRIVERENUMF_DISABLED | ACM_DRIVERENUMF_NOLOCAL)))
        return MMSYSERR_INVALPARAM;
    callback(driver_id(), instance, ACMDRIVERDETAILS_SUPPORTF_CODEC);
    return MMSYSERR_NOERROR;
}
MMRESULT ACMAPI acmDriverDetailsA(HACMDRIVERID id, LPACMDRIVERDETAILSA details, DWORD flags) {
    if (id != driver_id()) return MMSYSERR_INVALHANDLE;
    if (!details || details->cbStruct < sizeof(*details) || flags) return MMSYSERR_INVALPARAM;
    *details = {}; details->cbStruct = sizeof(*details);
    details->fccType = ACMDRIVERDETAILS_FCCTYPE_AUDIOCODEC;
    details->fdwSupport = ACMDRIVERDETAILS_SUPPORTF_CODEC;
    details->cFormatTags = 2;
    // These strings are the original consumers' codec selection keys, not a
    // claim that the proprietary Fraunhofer implementation is being loaded.
    std::snprintf(details->szShortName, sizeof(details->szShortName), "Fraun");
    std::snprintf(details->szLongName, sizeof(details->szLongName),
                  "Fraunhofer IIS MPEG Layer-3 Codec (decode only)");
    std::snprintf(details->szCopyright, sizeof(details->szCopyright), "mpg123 project");
    std::snprintf(details->szLicensing, sizeof(details->szLicensing), "System libmpg123, LGPL-2.1");
    std::snprintf(details->szFeatures, sizeof(details->szFeatures), "Native synchronous libmpg123 feed decoder");
    return MMSYSERR_NOERROR;
}
MMRESULT ACMAPI acmDriverOpen(LPHACMDRIVER output, HACMDRIVERID id, DWORD flags) {
    if (!output || flags) return MMSYSERR_INVALPARAM;
    *output = nullptr;
    if (id != driver_id()) return MMSYSERR_INVALHANDLE;
    auto& s = state(); std::lock_guard<std::mutex> lock(s.mutex);
    if (!s.initialized) return MMSYSERR_NOMEM;
    try {
        auto token = std::make_unique<char>();
        auto handle = reinterpret_cast<HACMDRIVER>(token.get());
        s.drivers.emplace(handle, std::move(token)); *output = handle;
        return MMSYSERR_NOERROR;
    } catch (const std::bad_alloc&) { return MMSYSERR_NOMEM; }
}
MMRESULT ACMAPI acmDriverClose(HACMDRIVER driver, DWORD flags) {
    auto& s = state(); std::lock_guard<std::mutex> lock(s.mutex);
    if (flags) return MMSYSERR_INVALFLAG;
    if (!driver || !valid_driver(driver)) return MMSYSERR_INVALHANDLE;
    s.drivers.erase(driver); return MMSYSERR_NOERROR;
}
MMRESULT ACMAPI acmDriverID(HACMOBJ object, LPHACMDRIVERID output, DWORD flags) {
    if (!output || flags) return MMSYSERR_INVALPARAM;
    auto& s = state(); std::lock_guard<std::mutex> lock(s.mutex);
    if (!s.drivers.count(reinterpret_cast<HACMDRIVER>(object)) &&
        !find_stream(reinterpret_cast<HACMSTREAM>(object))) return MMSYSERR_INVALHANDLE;
    *output = driver_id(); return MMSYSERR_NOERROR;
}
LRESULT ACMAPI acmDriverMessage(HACMDRIVER, UINT, LPARAM, LPARAM) { return MMSYSERR_NOTSUPPORTED; }
MMRESULT ACMAPI acmStreamMessage(HACMSTREAM, UINT, LPARAM, LPARAM) { return MMSYSERR_NOTSUPPORTED; }

MMRESULT ACMAPI acmFormatSuggest(HACMDRIVER driver, LPWAVEFORMATEX source,
    LPWAVEFORMATEX destination, DWORD size, DWORD flags) {
    auto& s = state(); std::lock_guard<std::mutex> lock(s.mutex);
    if (!valid_driver(driver)) return MMSYSERR_INVALHANDLE;
    constexpr DWORD supported = ACM_FORMATSUGGESTF_WFORMATTAG | ACM_FORMATSUGGESTF_NCHANNELS |
        ACM_FORMATSUGGESTF_NSAMPLESPERSEC | ACM_FORMATSUGGESTF_WBITSPERSAMPLE;
    if (!destination || size < sizeof(*destination) || (flags & ~supported)) return MMSYSERR_INVALPARAM;
    WAVEFORMATEX pcm{};
    if (!pcm_format(source, pcm)) return ACMERR_NOTPOSSIBLE;
    if (((flags & ACM_FORMATSUGGESTF_WFORMATTAG) && destination->wFormatTag != pcm.wFormatTag) ||
        ((flags & ACM_FORMATSUGGESTF_NCHANNELS) && destination->nChannels != pcm.nChannels) ||
        ((flags & ACM_FORMATSUGGESTF_NSAMPLESPERSEC) && destination->nSamplesPerSec != pcm.nSamplesPerSec) ||
        ((flags & ACM_FORMATSUGGESTF_WBITSPERSAMPLE) && destination->wBitsPerSample != pcm.wBitsPerSample))
        return ACMERR_NOTPOSSIBLE;
    *destination = pcm; return MMSYSERR_NOERROR;
}
MMRESULT ACMAPI acmStreamOpen(LPHACMSTREAM output, HACMDRIVER driver, LPWAVEFORMATEX source,
    LPWAVEFORMATEX destination, LPWAVEFILTER filter, DWORD_PTR callback, DWORD_PTR instance, DWORD flags) {
    if (output) *output = nullptr;
    if (filter || callback || instance || (flags & ~(ACM_STREAMOPENF_QUERY | ACM_STREAMOPENF_NONREALTIME)))
        return MMSYSERR_NOTSUPPORTED;
    if (!output && !(flags & ACM_STREAMOPENF_QUERY)) return MMSYSERR_INVALPARAM;
    auto& s = state(); std::lock_guard<std::mutex> lock(s.mutex);
    if (!valid_driver(driver)) return MMSYSERR_INVALHANDLE;
    WAVEFORMATEX pcm{};
    if (!destination || !pcm_format(source, pcm) ||
        destination->wFormatTag != pcm.wFormatTag || destination->nChannels != pcm.nChannels ||
        destination->nSamplesPerSec != pcm.nSamplesPerSec || destination->wBitsPerSample != 16 ||
        destination->nBlockAlign != pcm.nBlockAlign || destination->nAvgBytesPerSec != pcm.nAvgBytesPerSec)
        return ACMERR_NOTPOSSIBLE;
    if (!s.initialized) return MMSYSERR_NOMEM;
    try {
        auto stream = std::make_unique<Stream>();
        stream->source = *source; stream->destination = *destination;
        stream->decoder = make_decoder(pcm);
        if (!stream->decoder) return ACMERR_NOTPOSSIBLE;
        if (flags & ACM_STREAMOPENF_QUERY) return MMSYSERR_NOERROR;
        auto handle = reinterpret_cast<HACMSTREAM>(stream.get());
        s.streams.emplace(handle, std::move(stream)); *output = handle;
        return MMSYSERR_NOERROR;
    } catch (const std::bad_alloc&) { return MMSYSERR_NOMEM; }
}
MMRESULT ACMAPI acmStreamClose(HACMSTREAM handle, DWORD flags) {
    auto& s = state(); std::lock_guard<std::mutex> lock(s.mutex);
    if (flags) return MMSYSERR_INVALFLAG;
    auto stream = find_stream(handle); if (!stream) return MMSYSERR_INVALHANDLE;
    if (!stream->prepared.empty()) return ACMERR_BUSY;
    s.streams.erase(handle); return MMSYSERR_NOERROR;
}
MMRESULT ACMAPI acmStreamReset(HACMSTREAM handle, DWORD flags) {
    auto& s = state(); std::lock_guard<std::mutex> lock(s.mutex);
    if (flags) return MMSYSERR_INVALFLAG;
    auto stream = find_stream(handle); if (!stream) return MMSYSERR_INVALHANDLE;
    auto replacement = make_decoder(stream->destination);
    if (!replacement) return MMSYSERR_NOMEM;
    stream->decoder = std::move(replacement); return MMSYSERR_NOERROR;
}
MMRESULT ACMAPI acmStreamSize(HACMSTREAM handle, DWORD input, LPDWORD output, DWORD flags) {
    auto& s = state(); std::lock_guard<std::mutex> lock(s.mutex);
    auto stream = find_stream(handle); if (!stream) return MMSYSERR_INVALHANDLE;
    if (!output || (flags != ACM_STREAMSIZEF_SOURCE && flags != ACM_STREAMSIZEF_DESTINATION))
        return MMSYSERR_INVALPARAM;
    const bool source = flags == ACM_STREAMSIZEF_SOURCE;
    const auto numerator = source ? stream->destination.nAvgBytesPerSec : stream->source.nAvgBytesPerSec;
    const auto denominator = source ? stream->source.nAvgBytesPerSec : stream->destination.nAvgBytesPerSec;
    const auto alignment = source ? stream->destination.nBlockAlign : stream->source.nBlockAlign;
    std::uint64_t count = (std::uint64_t(input) * numerator + denominator - 1) / denominator;
    count = (count + alignment - 1) / alignment * alignment;
    if (count > std::numeric_limits<DWORD>::max()) return MMSYSERR_INVALPARAM;
    *output = static_cast<DWORD>(count); return MMSYSERR_NOERROR;
}
MMRESULT ACMAPI acmStreamPrepareHeader(HACMSTREAM handle, LPACMSTREAMHEADER header, DWORD flags) {
    auto& s = state(); std::lock_guard<std::mutex> lock(s.mutex);
    auto stream = find_stream(handle); if (!stream) return MMSYSERR_INVALHANDLE;
    if (flags || !valid_header(header)) return MMSYSERR_INVALPARAM;
    try { stream->prepared.insert(header); } catch (const std::bad_alloc&) { return MMSYSERR_NOMEM; }
    header->fdwStatus |= ACMSTREAMHEADER_STATUSF_PREPARED; return MMSYSERR_NOERROR;
}
MMRESULT ACMAPI acmStreamUnprepareHeader(HACMSTREAM handle, LPACMSTREAMHEADER header, DWORD flags) {
    auto& s = state(); std::lock_guard<std::mutex> lock(s.mutex);
    auto stream = find_stream(handle); if (!stream) return MMSYSERR_INVALHANDLE;
    if (flags || !header || header->cbStruct < sizeof(*header)) return MMSYSERR_INVALPARAM;
    if (!stream->prepared.erase(header)) return ACMERR_UNPREPARED;
    header->fdwStatus &= ~ACMSTREAMHEADER_STATUSF_PREPARED; return MMSYSERR_NOERROR;
}
MMRESULT ACMAPI acmStreamConvert(HACMSTREAM handle, LPACMSTREAMHEADER header, DWORD flags) {
    auto& s = state(); std::lock_guard<std::mutex> lock(s.mutex);
    auto stream = find_stream(handle); if (!stream) return MMSYSERR_INVALHANDLE;
    if (!valid_header(header) || (flags & ~(ACM_STREAMCONVERTF_START | ACM_STREAMCONVERTF_END |
                                          ACM_STREAMCONVERTF_BLOCKALIGN))) return MMSYSERR_INVALPARAM;
    if (!stream->prepared.count(header) || !(header->fdwStatus & ACMSTREAMHEADER_STATUSF_PREPARED))
        return ACMERR_UNPREPARED;
    header->cbSrcLengthUsed = 0; header->cbDstLengthUsed = 0;
    if (flags & ACM_STREAMCONVERTF_START) {
        auto decoder = make_decoder(stream->destination);
        if (!decoder) return MMSYSERR_NOMEM;
        stream->decoder = std::move(decoder);
    }
    const auto capacity = header->cbDstLength / stream->destination.nBlockAlign * stream->destination.nBlockAlign;
    const auto source_size = (flags & ACM_STREAMCONVERTF_BLOCKALIGN)
        ? header->cbSrcLength / stream->source.nBlockAlign * stream->source.nBlockAlign : header->cbSrcLength;
    while (header->cbDstLengthUsed < capacity) {
        std::size_t produced = 0;
        int result = mpg123_read(stream->decoder.get(), header->pbDst + header->cbDstLengthUsed,
                                capacity - header->cbDstLengthUsed, &produced);
        header->cbDstLengthUsed += produced;
        if (result == MPG123_NEW_FORMAT) {
            long rate{}; int channels{}, encoding{}; mpg123_frameinfo frame{};
            if (mpg123_getformat(stream->decoder.get(), &rate, &channels, &encoding) != MPG123_OK ||
                mpg123_info(stream->decoder.get(), &frame) != MPG123_OK ||
                rate != stream->destination.nSamplesPerSec || channels != stream->destination.nChannels ||
                frame.rate != stream->source.nSamplesPerSec ||
                (frame.mode == MPG123_M_MONO ? 1 : 2) != stream->source.nChannels ||
                encoding != MPG123_ENC_SIGNED_16) return ACMERR_NOTPOSSIBLE;
            continue;
        }
        if (result != MPG123_OK && result != MPG123_NEED_MORE && result != MPG123_DONE)
            return ACMERR_NOTPOSSIBLE;
        if (result == MPG123_DONE || header->cbDstLengthUsed == capacity) break;
        if (result == MPG123_NEED_MORE) {
            if (header->cbSrcLengthUsed == source_size) break;
            const auto bytes = std::min<DWORD>(4096, source_size - header->cbSrcLengthUsed);
            if (mpg123_feed(stream->decoder.get(), header->pbSrc + header->cbSrcLengthUsed, bytes) != MPG123_OK)
                return ACMERR_NOTPOSSIBLE;
            header->cbSrcLengthUsed += bytes;
        } else if (!produced) return ACMERR_NOTPOSSIBLE;
    }
    header->fdwStatus |= ACMSTREAMHEADER_STATUSF_DONE;
    return MMSYSERR_NOERROR;
}
