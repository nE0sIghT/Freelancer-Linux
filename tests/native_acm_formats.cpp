#include "msacm.h"
#include <cstdio>
#include <cstring>

static unsigned failures;
static void check(bool ok, const char* reason)
{
    std::printf("%s %s\n", ok ? "OK" : "FAIL", reason);
    failures += !ok;
}
static BOOL CALLBACK capture(HACMDRIVERID id, DWORD_PTR context, DWORD)
{
    *reinterpret_cast<HACMDRIVERID*>(context) = id;
    return FALSE;
}
int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    HACMDRIVERID id{};
    // FALSE terminates enumeration normally; its return code is checked by a
    // separate driver-enumeration contract, not the format oracle below.
    acmDriverEnum(capture, reinterpret_cast<DWORD_PTR>(&id), 0);
    HACMDRIVER driver{};
    check(id && acmDriverOpen(&driver, id, 0) == 0, "open actual ACM adapter");
    if (!driver) return 1;
    WAVEFORMATEX src{};
    src.wFormatTag = WAVE_FORMAT_MPEGLAYER3;
    src.nChannels = 1;
    src.nSamplesPerSec = 22050;
    src.nAvgBytesPerSec = 8000;
    src.nBlockAlign = std::strcmp(argv[1], "alignment") == 0 ? 1 : 2;
    src.wBitsPerSample = 0;
    src.cbSize = MPEGLAYER3_WFX_EXTRA_BYTES;
    WAVEFORMATEX dst{};
    dst.wFormatTag = WAVE_FORMAT_PCM;
    if (std::strcmp(argv[1], "alignment") == 0) {
        auto hr = acmFormatSuggest(driver, &src, &dst, sizeof(dst),
                                  ACM_FORMATSUGGESTF_WFORMATTAG);
        check(hr == 0, "standard MP3 block alignment one is accepted");
        check(dst.nChannels == 1 && dst.nSamplesPerSec == 22050 &&
              dst.wBitsPerSample == 16 && dst.nBlockAlign == 2 &&
              dst.nAvgBytesPerSec == 44100 && dst.cbSize == 0,
              "PCM suggestion has exact shape and no extension");
    } else if (std::strcmp(argv[1], "constraints") == 0) {
        dst.nChannels = 2;
        auto saved = dst;
        auto hr = acmFormatSuggest(driver, &src, &dst, sizeof(dst),
                    ACM_FORMATSUGGESTF_WFORMATTAG | ACM_FORMATSUGGESTF_NCHANNELS);
        check(hr != 0 && std::memcmp(&saved, &dst, sizeof(dst)) == 0,
              "unsupported requested channels fail without changing destination");
        dst = {}; dst.wFormatTag = WAVE_FORMAT_PCM;
        dst.nChannels = 1; dst.nSamplesPerSec = 22050; dst.wBitsPerSample = 16;
        hr = acmFormatSuggest(driver, &src, &dst, sizeof(dst),
                    ACM_FORMATSUGGESTF_WFORMATTAG | ACM_FORMATSUGGESTF_NCHANNELS |
                    ACM_FORMATSUGGESTF_NSAMPLESPERSEC | ACM_FORMATSUGGESTF_WBITSPERSAMPLE);
        check(hr == 0 && dst.cbSize == 0 && dst.nAvgBytesPerSec == 44100,
              "supported initialized constraints produce canonical PCM");
        dst = {}; dst.wFormatTag = WAVE_FORMAT_PCM; saved = dst;
        hr = acmFormatSuggest(driver, &src, &dst, sizeof(dst), 0x80000000u);
        check(hr != 0 && std::memcmp(&saved, &dst, sizeof(dst)) == 0,
              "unknown suggestion flags fail without mutation");
    } else return 2;
    check(acmDriverClose(driver, 0) == 0, "ordinary driver close");
    return failures ? 1 : 0;
}
