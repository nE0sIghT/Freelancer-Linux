#include "msacm.h"
#include <array>
#include <cstdio>
#include <cstdlib>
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
static HACMSTREAM open(HACMDRIVER driver)
{
    WAVEFORMATEX source{};
    source.wFormatTag = WAVE_FORMAT_MPEGLAYER3;
    source.nChannels = 1; source.nSamplesPerSec = 22050;
    source.nAvgBytesPerSec = 8000; source.nBlockAlign = 1;
    WAVEFORMATEX destination{}; destination.wFormatTag = WAVE_FORMAT_PCM;
    require(acmFormatSuggest(driver, &source, &destination, sizeof(destination),
        ACM_FORMATSUGGESTF_WFORMATTAG) == 0, "suggest canonical PCM");
    HACMSTREAM handle{};
    require(acmStreamOpen(&handle, driver, &source, &destination, nullptr, 0, 0, 0) == 0,
        "zero flags open a synchronous stream");
    return handle;
}
static std::vector<unsigned char> decode(HACMSTREAM handle,
    const std::vector<unsigned char>& source, bool reset)
{
    std::vector<unsigned char> pcm;
    std::array<unsigned char, 512> buffer{};
    unsigned position = 0;
    for (unsigned iteration = 0; iteration < 10000; ++iteration) {
        ACMSTREAMHEADER header{}; header.cbStruct = sizeof(header);
        header.pbSrc = position < source.size()
            ? const_cast<unsigned char*>(source.data()) + position : nullptr;
        header.cbSrcLength = source.size() - position < 64 ? source.size() - position : 64;
        header.pbDst = buffer.data(); header.cbDstLength = buffer.size();
        require(acmStreamPrepareHeader(handle, &header, 0) == 0, "prepare chunk");
        const DWORD flags = iteration == 0 ? ACM_STREAMCONVERTF_START : ACM_STREAMCONVERTF_END;
        require(acmStreamConvert(handle, &header, flags) == 0, "convert chunk");
        require(header.cbSrcLengthUsed <= header.cbSrcLength &&
            header.cbDstLengthUsed <= buffer.size(), "bounded accounting");
        require(acmStreamUnprepareHeader(handle, &header, 0) == 0, "unprepare chunk");
        position += header.cbSrcLengthUsed;
        pcm.insert(pcm.end(), buffer.begin(), buffer.begin() + header.cbDstLengthUsed);
        if (reset && iteration == 0)
            require(acmStreamReset(handle, 0) == 0, "synchronous reset succeeds");
        if (position == source.size() && header.cbDstLengthUsed == 0) return pcm;
        require(header.cbSrcLengthUsed || header.cbDstLengthUsed, "progress");
    }
    require(false, "bounded completion"); return {};
}
int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    std::ifstream input(argv[1], std::ios::binary);
    std::vector<unsigned char> source((std::istreambuf_iterator<char>(input)), {});
    require(!source.empty(), "synthetic input available");
    HACMDRIVERID id{};
    require(acmDriverEnum(capture, reinterpret_cast<DWORD_PTR>(&id), 0) == 0,
        "stopping enumeration normally is success");
    HACMDRIVER a{}, b{};
    require(acmDriverOpen(&a, id, 0) == 0 && acmDriverOpen(&b, id, 0) == 0 && a != b,
        "independent owned driver handles");
    auto first = open(a), second = open(b);
    require(acmStreamClose(open(a), 0) == 0, "close never-converted stream");
    const auto baseline = decode(first, source, false);
    const auto reset = decode(second, source, true);
    require(acmStreamClose(first, 0) == 0 && acmStreamClose(second, 0) == 0,
        "ordinary stream teardown");
    require(acmDriverClose(a, 0) == 0 && acmDriverClose(b, 0) == 0,
        "ordinary driver teardown");
    require(!baseline.empty() && baseline == reset,
        "synchronous reset takes no action and preserves buffered prefix");
    std::printf("OK %zu exact PCM bytes across synchronous reset\n", baseline.size());
}
