#include "msacm.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

static void require(bool ok, const char* reason)
{
    if (!ok) { std::fprintf(stderr, "FAIL %s\n", reason); std::exit(1); }
}
static BOOL CALLBACK capture(HACMDRIVERID id, DWORD_PTR context, DWORD)
{
    *reinterpret_cast<HACMDRIVERID*>(context) = id; return FALSE;
}
static std::vector<unsigned char> convert(HACMDRIVER driver,
    const std::vector<unsigned char>& source, unsigned chunk, unsigned capacity)
{
    WAVEFORMATEX src{};
    src.wFormatTag = WAVE_FORMAT_MPEGLAYER3;
    src.nChannels = 1; src.nSamplesPerSec = 22050;
    src.nAvgBytesPerSec = 8000; src.nBlockAlign = 2;
    src.cbSize = MPEGLAYER3_WFX_EXTRA_BYTES;
    WAVEFORMATEX dst{}; dst.wFormatTag = WAVE_FORMAT_PCM;
    require(acmFormatSuggest(driver, &src, &dst, sizeof(dst),
        ACM_FORMATSUGGESTF_WFORMATTAG) == 0, "suggest supported PCM");
    HACMSTREAM stream{};
    require(acmStreamOpen(&stream, driver, &src, &dst, nullptr, 0, 0,
        ACM_STREAMOPENF_NONREALTIME) == 0, "open actual decoder");
    std::array<unsigned char, 200000> output{};
    require(capacity <= output.size(), "bounded destination fixture");
    std::vector<unsigned char> pcm;
    unsigned position = 0;
    bool first = true;
    for (unsigned iteration = 0; iteration < 100000; ++iteration) {
        const unsigned remaining = source.size() - position;
        ACMSTREAMHEADER header{}; header.cbStruct = sizeof(header);
        header.pbSrc = remaining ? const_cast<unsigned char*>(source.data()) + position : nullptr;
        header.cbSrcLength = remaining < chunk ? remaining : chunk;
        header.pbDst = output.data(); header.cbDstLength = capacity;
        require(acmStreamPrepareHeader(stream, &header, 0) == 0, "prepare ordinary header");
        const DWORD flags = (first ? ACM_STREAMCONVERTF_START : 0) |
            (header.cbSrcLength == remaining ? ACM_STREAMCONVERTF_END : 0);
        require(acmStreamConvert(stream, &header, flags) == 0, "convert input or drain pending PCM");
        require(header.cbSrcLengthUsed <= header.cbSrcLength &&
            header.cbDstLengthUsed <= header.cbDstLength && header.cbDstLengthUsed % 2 == 0,
            "exact bounded byte accounting");
        require(acmStreamUnprepareHeader(stream, &header, 0) == 0, "unprepare ordinary header");
        position += header.cbSrcLengthUsed;
        pcm.insert(pcm.end(), output.begin(), output.begin() + header.cbDstLengthUsed);
        first = false;
        if (position == source.size() && header.cbDstLengthUsed == 0) break;
        require(iteration != 99999 && (header.cbSrcLengthUsed || header.cbDstLengthUsed),
            "decoder makes bounded progress");
    }
    require(acmStreamClose(stream, 0) == 0, "ordinary stream close");
    return pcm;
}
int main(int argc, char** argv)
{
    if (argc != 3) return 2;
    std::ifstream input(argv[1], std::ios::binary);
    std::vector<unsigned char> source((std::istreambuf_iterator<char>(input)), {});
    require(!source.empty(), "synthetic MP3 fixture exists");
    HACMDRIVERID id{};
    acmDriverEnum(capture, reinterpret_cast<DWORD_PTR>(&id), 0);
    HACMDRIVER driver{}; require(acmDriverOpen(&driver, id, 0) == 0, "open actual driver");
    const auto reference = convert(driver, source, source.size(), 200000);
    require(reference.size() > 44100, "whole-stream decode preserves untrimmed encoder delay");
    const auto candidate = std::strcmp(argv[2], "chunks") == 0
        ? convert(driver, source, 1, 512)
        : convert(driver, source, source.size(), 64);
    require(candidate == reference, "chunked input and bounded output drain preserve exact PCM");
    require(acmDriverClose(driver, 0) == 0, "ordinary driver close");
    std::printf("OK %zu PCM bytes, exact chunk/drain equivalence\n", reference.size());
}
