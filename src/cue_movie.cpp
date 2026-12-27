// SPDX-License-Identifier: GPL-3.0-only
#include "cue_movie.hpp"
#include "quicktime_edits.hpp"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/error.h>
#include <libavutil/imgutils.h>
#include <libavutil/mem.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <utility>

namespace cue {
namespace {

template<class T, void (*Free)(T**)>
struct Release {
    void operator()(T* value) const { Free(&value); }
};

void free_io(AVIOContext** io)
{
    av_freep(&(*io)->buffer);
    avio_context_free(io);
}

void check(int result, const char* operation)
{
    if (result >= 0) return;
    std::array<char, AV_ERROR_MAX_STRING_SIZE> detail{};
    av_strerror(result, detail.data(), detail.size());
    throw std::runtime_error(std::string(operation) + ": " + detail.data());
}

struct Decoder {
    int stream = -1;
    std::unique_ptr<AVCodecContext, Release<AVCodecContext, avcodec_free_context>> context;

    Decoder(AVFormatContext& format, AVMediaType type, bool required)
    {
        const AVCodec* codec = nullptr;
        stream = av_find_best_stream(&format, type, -1, -1, &codec, 0);
        if (!required && stream == AVERROR_STREAM_NOT_FOUND) return;
        check(stream, "Could not find a movie stream");
        context.reset(avcodec_alloc_context3(codec));
        if (!context) throw std::bad_alloc();
        check(avcodec_parameters_to_context(context.get(), format.streams[stream]->codecpar), "Could not read codec parameters");
        context->pkt_timebase = format.streams[stream]->time_base;
        check(avcodec_open2(context.get(), codec, nullptr), "Could not start the movie decoder");
    }

    template<class Receive>
    void decode(const AVPacket* packet, AVFrame& frame, Receive receive)
    {
        if (!context) return;
        check(avcodec_send_packet(context.get(), packet), "Could not submit a movie packet");
        for (;;) {
            const int result = avcodec_receive_frame(context.get(), &frame);
            if (result == AVERROR(EAGAIN) || result == AVERROR_EOF) break;
            check(result, "Could not decode a movie frame");
            receive(frame);
            av_frame_unref(&frame);
        }
    }
};

} // namespace

struct Movie::State {
    disc::File source;
    std::vector<std::byte> buffered;
    std::uint64_t bytes_read = 0;
    std::unique_ptr<AVIOContext, Release<AVIOContext, free_io>> io;
    std::unique_ptr<AVFormatContext, Release<AVFormatContext, avformat_close_input>> format;
    std::unique_ptr<AVPacket, Release<AVPacket, av_packet_free>> packet{av_packet_alloc()};
    std::unique_ptr<AVFrame, Release<AVFrame, av_frame_free>> frame{av_frame_alloc()};
    std::unique_ptr<Decoder> video_decoder;
    std::unique_ptr<Decoder> audio_decoder;
    std::unique_ptr<SwsContext, decltype(&sws_freeContext)> scaler{nullptr, sws_freeContext};
    std::unique_ptr<SwrContext, Release<SwrContext, swr_free>> resampler;
    std::optional<MovieEdits> edits;
    std::vector<std::uint8_t> pcm;
    std::size_t audio_edit = 0;
    std::int64_t audio_samples = 0, output_frames = 0;
    double start = 0;
    double next_video = 0;
    double video_period = 1.0 / 30;
    bool drained = false;

    explicit State(disc::File file) : source(std::move(file))
    {
        if (!packet || !frame) throw std::bad_alloc();
        edits = read_movie_edits(source, bytes_read);
        source.seek(0);
        constexpr int buffer_size = 64 * 1024;
        auto* buffer = static_cast<unsigned char*>(av_malloc(buffer_size));
        if (!buffer) throw std::bad_alloc();
        io.reset(avio_alloc_context(buffer, buffer_size, 0, this, read_packet, nullptr, seek_packet));
        if (!io) {
            av_free(buffer);
            throw std::bad_alloc();
        }

        auto* open = avformat_alloc_context();
        if (!open) throw std::bad_alloc();
        open->pb = io.get();
        open->flags |= AVFMT_FLAG_CUSTOM_IO;
        const auto* mov = av_find_input_format("mov");
        if (!mov) {
            avformat_free_context(open);
            throw std::runtime_error("This FFmpeg build has no QuickTime demuxer");
        }
        // Let the codecs see the original media, including the reference
        // frames before a cut. Apply the disc edits once, after decoding.
        AVDictionary* options = nullptr;
        if (edits) av_dict_set(&options, "ignore_editlist", "1", 0);
        const auto result = avformat_open_input(&open, nullptr, mov, &options);
        const bool unhandled = av_dict_count(options) != 0;
        av_dict_free(&options);
        format.reset(open);
        check(result, "Could not open the QuickTime movie");
        if (unhandled) throw std::runtime_error("QuickTime demuxer cannot read unedited media");
        check(avformat_find_stream_info(format.get(), nullptr), "Could not read the movie tracks");
        video_decoder = std::make_unique<Decoder>(*format, AVMEDIA_TYPE_VIDEO, true);
        audio_decoder = std::make_unique<Decoder>(*format, AVMEDIA_TYPE_AUDIO, false);

        auto* track = format->streams[video_decoder->stream];
        const auto fps = av_guess_frame_rate(format.get(), track, nullptr);
        if (fps.num > 0 && fps.den > 0) video_period = static_cast<double>(fps.den) / fps.num;
        if (format->start_time != AV_NOPTS_VALUE) start = static_cast<double>(format->start_time) / AV_TIME_BASE;
        else if (track->start_time != AV_NOPTS_VALUE) start = static_cast<double>(track->start_time) * av_q2d(track->time_base);
    }

    static int read_packet(void* opaque, std::uint8_t* buffer, int size) noexcept
    {
        auto& state = *static_cast<State*>(opaque);
        try {
            auto destination = std::span(reinterpret_cast<std::byte*>(buffer), static_cast<std::size_t>(size));
            if (!state.buffered.empty()) {
                // Use the same cursor as seek_packet, including QuickTime edits.
                const auto position = static_cast<std::size_t>(state.source.position());
                const auto count = std::min(destination.size(), state.buffered.size()-position);
                if (!count) return AVERROR_EOF;
                std::copy_n(state.buffered.data()+position, count, destination.data());
                state.source.seek(position+count);
                return static_cast<int>(count);
            }
            const auto count = state.source.read(destination);
            state.bytes_read += count;
            return count ? static_cast<int>(count) : AVERROR_EOF;
        } catch (...) {
            return AVERROR(EIO);
        }
    }

    static std::int64_t seek_packet(void* opaque, std::int64_t offset, int origin) noexcept
    {
        auto& source = static_cast<State*>(opaque)->source;
        const auto size = static_cast<std::int64_t>(source.size());
        std::int64_t base = 0;
        switch (origin & ~AVSEEK_FORCE) {
        case AVSEEK_SIZE: return size;
        case SEEK_SET: break;
        case SEEK_CUR: base = static_cast<std::int64_t>(source.position()); break;
        case SEEK_END: base = size; break;
        default: return AVERROR(EINVAL);
        }
        if (offset < -base || offset > size - base) return AVERROR(EINVAL);
        try {
            source.seek(static_cast<std::uint64_t>(base + offset));
            return base + offset;
        } catch (...) {
            return AVERROR(EIO);
        }
    }

    void convert_video(const AVFrame& decoded, std::deque<VideoFrame>& output)
    {
        const auto w = decoded.width;
        const auto h = decoded.height;
        check(av_image_check_size(static_cast<unsigned>(w), static_cast<unsigned>(h), 0, nullptr), "Invalid movie frame dimensions");
        const int bytes = av_image_get_buffer_size(AV_PIX_FMT_RGBA, w, h, 1);
        check(bytes, "Invalid movie frame size");

        scaler.reset(sws_getCachedContext(scaler.release(), w, h, static_cast<AVPixelFormat>(decoded.format),
                                          w, h, AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr, nullptr, nullptr));
        if (!scaler) throw std::runtime_error("Could not convert the movie's pixel format");

        const auto time_base = format->streams[video_decoder->stream]->time_base;
        const auto timestamp = decoded.best_effort_timestamp;
        const auto time = timestamp == AV_NOPTS_VALUE ? next_video :
            std::max(0.0, static_cast<double>(timestamp) * av_q2d(time_base) - start);
        // Show a frame already on screen at the cut, even when the edit
        // starts between samples. YA0021 reuses frames in its last edits.
        std::array<double, MovieEdits::max_edits> times;
        std::size_t presentations = 0;
        if (edits) {
            const auto tick = std::llround(time * edits->rate);
#if LIBAVUTIL_VERSION_MAJOR >= 58
            const auto length = decoded.duration;
#else
            const auto length = decoded.pkt_duration;
#endif
            const auto period = length > 0 ? length * av_q2d(time_base) : video_period;
            const auto end = tick + std::llround(period * edits->rate);
            next_video = time + period;
            for (const auto& edit : edits->video) {
                if (end <= edit.media || tick >= edit.media + edit.end - edit.begin) continue;
                times[presentations++] = double(edit.begin + std::max<std::int64_t>(0, tick - edit.media)) / edits->rate;
            }
            if (!presentations) return;
        } else {
            times[presentations++] = time;
            next_video = time + video_period;
        }
        VideoFrame video{w, h, times[0], std::vector<std::uint8_t>(static_cast<std::size_t>(bytes))};
        video.indexed = decoded.format == AV_PIX_FMT_PAL8;
        std::uint8_t* destinations[] = {video.rgba.data(), nullptr, nullptr, nullptr};
        int strides[] = {w * 4, 0, 0, 0};
        check(sws_scale(scaler.get(), decoded.data, decoded.linesize, 0, h, destinations, strides), "Could not convert the movie frame");
        // The 128x84 QuickTime Animation inset in Hayes's testimony
        // (HA0001) stores zero padding in the ARGB alpha channel. SDL
        // would blend away the entire picture. Preserve actual alpha masks.
        if (w == 128 && h == 84 && decoded.format == AV_PIX_FMT_ARGB &&
            video_decoder->context->codec_id == AV_CODEC_ID_QTRLE) {
            std::size_t p = 3;
            while (p < video.rgba.size() && video.rgba[p] == 0) p += 4;
            if (p >= video.rgba.size())
                for (p = 3; p < video.rgba.size(); p += 4) video.rgba[p] = 255;
        }
        for (std::size_t i = 1; i < presentations; ++i) {
            output.push_back(video);
            video.seconds = times[i];
        }
        output.push_back(std::move(video));
    }

    void resample(const std::uint8_t** input, int samples, std::vector<float>& output)
    {
        const int count = swr_get_out_samples(resampler.get(), samples);
        check(count, "Could not size the movie audio buffer");
        if (!count) return;
        const auto start = output.size();
        output.resize(start + static_cast<std::size_t>(count) * audio_channels);
        auto* buffer = reinterpret_cast<std::uint8_t*>(output.data() + start);
        const int written = swr_convert(resampler.get(), &buffer, count, input, samples);
        check(written, "Could not resample the movie audio");
        auto keep = written;
        if (edits) {
            const auto end = edits->audio[audio_edit].end * audio_rate / edits->rate;
            keep = static_cast<int>(std::min<std::int64_t>(written, end - output_frames));
        }
        output_frames += keep;
        output.resize(start + static_cast<std::size_t>(keep) * audio_channels);
    }

    void edited_audio(const AVFrame& decoded, std::vector<float>& output)
    {
        if (decoded.format != AV_SAMPLE_FMT_U8 || decoded.ch_layout.nb_channels != 1 ||
            decoded.sample_rate != edits->sample_rate)
            throw std::runtime_error("Unexpected QuickTime PCM track");
        if (audio_edit == edits->audio.size()) return;
        const auto* samples = decoded.extended_data[0];
        // Only the eight multi-edit tracks need to revisit earlier PCM.
        // Example: 412 cuts backwards after a short silent interval.
        const bool buffered = edits->audio.size() > 1 || edits->audio[0].media != 0;
        if (buffered) {
            if (pcm.size() + decoded.nb_samples > 32u * 1024u * 1024u)
                throw std::runtime_error("QuickTime audio edits exceed the supported track size");
            pcm.insert(pcm.end(), samples, samples + decoded.nb_samples);
            samples = pcm.data();
        }
        const auto base = buffered ? 0 : audio_samples;
        const auto available = base + (buffered ? static_cast<std::int64_t>(pcm.size()) : decoded.nb_samples);
        while (audio_edit < edits->audio.size()) {
            const auto& edit = edits->audio[audio_edit];
            const auto length = av_rescale(edit.end - edit.begin, decoded.sample_rate, edits->rate);
            if (edit.media >= 0) {
                const auto pos = edit.media + audio_samples;
                if (pos >= available) return;
                const auto count = static_cast<int>(std::min<std::int64_t>(available - pos, length - audio_samples));
                const auto* data = samples + (pos - base);
                resample(&data, count, output);
                audio_samples += count;
                if (audio_samples < length) return;
                resample(nullptr, 0, output);
            }
            const auto end = edit.end * audio_rate / edits->rate;
            output.insert(output.end(), static_cast<std::size_t>(end - output_frames) * audio_channels, 0.0f);
            output_frames = end;
            audio_samples = 0;
            if (++audio_edit < edits->audio.size())
                check(swr_init(resampler.get()), "Could not restart audio at the QuickTime edit");
        }
    }

    void convert_audio(const AVFrame& decoded, std::vector<float>& output)
    {
        if (!resampler) {
            AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
            SwrContext* next = nullptr;
            const auto result = swr_alloc_set_opts2(&next, &stereo, AV_SAMPLE_FMT_FLT, audio_rate,
                &decoded.ch_layout, static_cast<AVSampleFormat>(decoded.format), decoded.sample_rate, 0, nullptr);
            resampler.reset(next);
            check(result, "Could not configure movie audio");
            check(swr_init(resampler.get()), "Could not start the movie audio converter");
        }
        if (edits) return edited_audio(decoded, output);
        const auto planar = av_sample_fmt_is_planar(static_cast<AVSampleFormat>(decoded.format));
        const auto planes = planar ? decoded.ch_layout.nb_channels : 1;
        std::vector<const std::uint8_t*> input(decoded.extended_data, decoded.extended_data + planes);
        resample(input.data(), decoded.nb_samples, output);
    }

    bool advance(std::deque<VideoFrame>& video, std::vector<float>& audio)
    {
        if (drained) return false;
        const auto receive_video = [&](const AVFrame& decoded) { convert_video(decoded, video); };
        const auto receive_audio = [&](const AVFrame& decoded) { convert_audio(decoded, audio); };
        const int result = av_read_frame(format.get(), packet.get());
        if (result == AVERROR_EOF) {
            video_decoder->decode(nullptr, *frame, receive_video);
            audio_decoder->decode(nullptr, *frame, receive_audio);
            if (resampler && (!edits || audio_edit < edits->audio.size())) resample(nullptr, 0, audio);
            drained = true;
            return false;
        }
        check(result, "Could not read the next movie packet");
        if (packet->stream_index == video_decoder->stream) video_decoder->decode(packet.get(), *frame, receive_video);
        if (packet->stream_index == audio_decoder->stream) audio_decoder->decode(packet.get(), *frame, receive_audio);
        av_packet_unref(packet.get());
        return true;
    }
};

Movie::Movie(disc::File source) : state_(std::make_unique<State>(std::move(source))) {}
Movie::~Movie() = default;

void Movie::preload()
{
    auto& file = state_->source;
    if (!state_->buffered.empty() || file.size() > 8*1024*1024) return;
    const auto position = file.position();
    std::vector<std::byte> data(static_cast<std::size_t>(file.size()));
    file.seek(0);
    state_->bytes_read += file.read(data);
    file.seek(position);
    state_->buffered = std::move(data);
}

bool Movie::advance(std::deque<VideoFrame>& video, std::vector<float>& audio) { return state_->advance(video, audio); }
bool Movie::has_audio() const { return static_cast<bool>(state_->audio_decoder->context); }
double Movie::duration() const
{
    if (state_->edits) return double(state_->edits->duration) / state_->edits->rate;
    if (state_->format->duration > 0) return double(state_->format->duration) / AV_TIME_BASE;
    return state_->next_video;
}
std::pair<int, int> Movie::video_size() const
{
    const auto& video = *state_->video_decoder->context;
    return {video.width, video.height};
}
std::uint64_t Movie::bytes_read() const { return state_->bytes_read; }

} // namespace cue
