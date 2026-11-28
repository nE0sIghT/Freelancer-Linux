// Combine an HD intro's video with the original localized audio, without encoding.
extern "C" {
#include <libavformat/avformat.h>
#include <libavutil/error.h>
}
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <string_view>

static void require(int result, const char* operation) {
    if (result >= 0) return;
    char error[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(result, error, sizeof(error));
    throw std::runtime_error(std::string(operation) + ": " + error);
}
struct Input {
    AVFormatContext* context = nullptr;
    AVPacket* packet = av_packet_alloc();
    int stream = -1;
    bool ready = false;
    Input(const char* path, AVMediaType type) {
        try {
            if (!packet) throw std::runtime_error("Cannot allocate packet");
            require(avformat_open_input(&context, path, nullptr, nullptr), "Open movie");
            require(avformat_find_stream_info(context, nullptr), "Read movie streams");
            stream = av_find_best_stream(context, type, -1, -1, nullptr, 0);
            require(stream, "Find movie stream");
            advance();
        } catch (...) { avformat_close_input(&context); av_packet_free(&packet); throw; }
    }
    ~Input() { avformat_close_input(&context); av_packet_free(&packet); }
    void advance() {
        av_packet_unref(packet);
        while (true) {
            int result = av_read_frame(context, packet);
            if (result == AVERROR_EOF) { ready = false; return; }
            require(result, "Read movie packet");
            if (packet->stream_index == stream) { ready = true; return; }
            av_packet_unref(packet);
        }
    }
    int64_t timestamp() const {
        int64_t stamp = packet->dts != AV_NOPTS_VALUE ? packet->dts : packet->pts;
        if (stamp == AV_NOPTS_VALUE) throw std::runtime_error("Movie has no packet timestamp");
        return av_rescale_q(stamp, context->streams[stream]->time_base, AV_TIME_BASE_Q) - origin();
    }
    int64_t origin() const { return context->start_time == AV_NOPTS_VALUE ? 0 : context->start_time; }
};
struct Output {
    AVFormatContext* context = nullptr;
    ~Output() {
        if (context) { if (context->pb) avio_closep(&context->pb); avformat_free_context(context); }
    }
};
int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--check-runtime") {
        if (!av_find_input_format("asf") || !av_guess_format("asf", nullptr, nullptr)) {
            std::fputs("Localized HD intro: FFmpeg requires both reading and writing ASF\n", stderr);
            return 1;
        }
        return 0;
    }
    if (argc != 4) { std::fprintf(stderr, "Usage: remux-intro HD_VIDEO LOCALIZED_MOVIE OUTPUT.wmv\n"); return 2; }
    try {
        av_log_set_level(AV_LOG_ERROR);
        Input video(argv[1], AVMEDIA_TYPE_VIDEO), audio(argv[2], AVMEDIA_TYPE_AUDIO);
        if (!video.ready || !audio.ready) throw std::runtime_error("Empty intro stream");
        const int64_t vd = video.context->duration, ad = audio.context->duration;
        // Do not stretch speech or silently substitute a different edit of the intro.
        if (vd == AV_NOPTS_VALUE || ad == AV_NOPTS_VALUE || std::abs(vd - ad) > AV_TIME_BASE)
            throw std::runtime_error("HD and localized intro durations differ; original movie retained");
        Output output;
        require(avformat_alloc_output_context2(&output.context, nullptr, "asf", argv[3]), "Create movie output");
        for (Input* input : {&video, &audio}) {
            AVStream* target = avformat_new_stream(output.context, nullptr);
            if (!target) throw std::runtime_error("Cannot allocate output stream");
            require(avcodec_parameters_copy(target->codecpar, input->context->streams[input->stream]->codecpar), "Copy stream format");
            target->codecpar->codec_tag = 0;
            target->time_base = input->context->streams[input->stream]->time_base;
        }
        require(avio_open(&output.context->pb, argv[3], AVIO_FLAG_WRITE), "Open movie output");
        require(avformat_write_header(output.context, nullptr), "Write movie header");
        unsigned counts[2]{};
        while (video.ready || audio.ready) {
            int index = !audio.ready || (video.ready && video.timestamp() <= audio.timestamp()) ? 0 : 1;
            Input& input = index == 0 ? video : audio;
            AVPacket* packet = input.packet;
            AVRational sourceTime = input.context->streams[input.stream]->time_base;
            const int64_t origin = av_rescale_q(input.origin(), AV_TIME_BASE_Q, sourceTime);
            if (packet->pts != AV_NOPTS_VALUE) packet->pts -= origin;
            if (packet->dts != AV_NOPTS_VALUE) packet->dts -= origin;
            av_packet_rescale_ts(packet, sourceTime, output.context->streams[index]->time_base);
            packet->stream_index = index;
            packet->pos = -1;
            require(av_interleaved_write_frame(output.context, packet), "Write movie packet");
            ++counts[index];
            input.advance();
        }
        require(av_write_trailer(output.context), "Finish movie");
        std::printf("Localized HD intro: %u video / %u audio packets copied; durations %.3f / %.3f seconds\n",
                    counts[0], counts[1], vd / double(AV_TIME_BASE), ad / double(AV_TIME_BASE));
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Localized HD intro: %s\n", error.what());
        return 1;
    }
}
