#include "msacm.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <vector>

static void require(bool ok, const char* reason)
{
    if (!ok) { std::fprintf(stderr, "FAIL %s\n", reason); std::exit(1); }
}
static BOOL CALLBACK capture(HACMDRIVERID id, DWORD_PTR context, DWORD)
{
    *reinterpret_cast<HACMDRIVERID*>(context) = id; return FALSE;
}
static double power(const std::vector<unsigned char>& pcm, unsigned channel, double frequency)
{
    double real = 0, imag = 0;
    constexpr double pi = 3.14159265358979323846;
    for (unsigned i = 4096; i < 8192; ++i) {
        const unsigned offset = (i * 2 + channel) * 2;
        const auto raw = std::uint16_t(pcm[offset]) | (std::uint16_t(pcm[offset + 1]) << 8);
        const double sample = raw < 32768 ? raw : int(raw) - 65536;
        const double angle = 2 * pi * frequency * i / 22050;
        real += sample * std::cos(angle); imag += sample * std::sin(angle);
    }
    return real * real + imag * imag;
}
int main(int argc, char** argv)
{
    if (argc != 3) return 2;
    const bool mismatch = std::strcmp(argv[2], "mismatch") == 0;
    const bool size = std::strcmp(argv[2], "size") == 0;
    std::ifstream input(argv[1], std::ios::binary);
    std::vector<unsigned char> source((std::istreambuf_iterator<char>(input)), {});
    require(!source.empty(), "synthetic stereo MP3 available");
    HACMDRIVERID id{};
    acmDriverEnum(capture, reinterpret_cast<DWORD_PTR>(&id), 0);
    HACMDRIVER driver{};
    require(acmDriverOpen(&driver, id, 0) == 0, "open actual ACM driver");
    WAVEFORMATEX src{}; src.wFormatTag = WAVE_FORMAT_MPEGLAYER3;
    src.nChannels = mismatch ? 1 : 2; src.nSamplesPerSec = 22050;
    src.nAvgBytesPerSec = size ? 1 : 16000; src.nBlockAlign = src.nChannels * 2;
    WAVEFORMATEX dst{}; dst.wFormatTag = WAVE_FORMAT_PCM;
    require(acmFormatSuggest(driver, &src, &dst, sizeof(dst), ACM_FORMATSUGGESTF_WFORMATTAG) == 0,
        "suggest PCM");
    HACMSTREAM stream{};
    require(acmStreamOpen(&stream, driver, &src, &dst, nullptr, 0, 0,
        ACM_STREAMOPENF_NONREALTIME) == 0, "open actual decoder");
    if (size) {
        DWORD output = 0x12345678;
        require(acmStreamSize(stream, std::numeric_limits<DWORD>::max(), &output,
            ACM_STREAMSIZEF_SOURCE) != 0 && output == 0x12345678,
            "overflow rejects without truncating or mutating output");
    } else {
        std::array<unsigned char, 544> buffer{};
        std::vector<unsigned char> pcm;
        unsigned position = 0;
        bool rejected = false;
        for (unsigned iteration = 0; iteration < 10000; ++iteration) {
            buffer.fill(0xCD);
            ACMSTREAMHEADER h{}; h.cbStruct = sizeof(h);
            h.pbSrc = position < source.size() ? source.data() + position : nullptr;
            h.cbSrcLength = source.size() - position;
            h.pbDst = buffer.data() + 16; h.cbDstLength = 512;
            require(acmStreamPrepareHeader(stream, &h, 0) == 0, "prepare header");
            const auto result = acmStreamConvert(stream, &h, ACM_STREAMCONVERTF_END);
            require(acmStreamUnprepareHeader(stream, &h, 0) == 0, "unprepare header");
            for (unsigned i = 0; i < 16; ++i)
                require(buffer[i] == 0xCD && buffer[528 + i] == 0xCD,
                    "output remains inside destination bounds");
            if (result) {
                require(mismatch && h.cbDstLengthUsed == 0,
                    "declared mono/actual stereo rejected before PCM delivery");
                rejected = true; break;
            }
            require(!mismatch || !h.cbDstLengthUsed, "no silently downmixed PCM");
            require(h.cbSrcLengthUsed <= h.cbSrcLength && h.cbDstLengthUsed <= 512 &&
                h.cbDstLengthUsed % dst.nBlockAlign == 0, "exact frame accounting");
            position += h.cbSrcLengthUsed;
            pcm.insert(pcm.end(), buffer.begin() + 16, buffer.begin() + 16 + h.cbDstLengthUsed);
            if (position == source.size() && !h.cbDstLengthUsed) break;
            require(h.cbSrcLengthUsed || h.cbDstLengthUsed, "bounded progress");
        }
        if (mismatch) require(rejected, "actual source channels must match the declared format");
        else {
            require(pcm.size() > 88200 && pcm.size() % 4 == 0, "untrimmed stereo frame count");
            require(power(pcm, 0, 337) > 100 * power(pcm, 0, 941), "left channel carries337Hz");
            require(power(pcm, 1, 941) > 100 * power(pcm, 1, 337), "right channel carries941Hz");
        }
    }
    require(acmStreamClose(stream, 0) == 0 && acmDriverClose(driver, 0) == 0,
        "ordinary stream/driver teardown");
    std::puts("OK independent stereo/metadata/size contract");
}
