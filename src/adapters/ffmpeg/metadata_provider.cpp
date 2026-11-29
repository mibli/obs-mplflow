// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "adapters/ffmpeg/metadata_provider.hpp"

extern "C" {
#include <libavformat/avformat.h>
#include <libavutil/dict.h>
#include <libavutil/error.h>
}

#include <memory>
#include <system_error>

namespace playlist::ffmpeg {
namespace {

struct CloseInput {
    void operator()(AVFormatContext* context) const noexcept {
        avformat_close_input(&context);
    }
};

struct Dictionary {
    AVDictionary* value = nullptr;
    ~Dictionary() {
        av_dict_free(&value);
    }
    Dictionary() = default;
    Dictionary(const Dictionary&) = delete;
    Dictionary& operator=(const Dictionary&) = delete;
};

std::string error_message(int code) {
    char buffer[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(code, buffer, sizeof(buffer));
    return buffer;
}

std::string tag(const AVDictionary* dictionary, const char* key) {
    const auto* entry = av_dict_get(dictionary, key, nullptr, 0);
    return entry ? entry->value : "";
}

void fill_tags(Metadata& metadata, const AVDictionary* dictionary) {
    if (metadata.title.empty())
        metadata.title = tag(dictionary, "title");
    if (metadata.artist.empty())
        metadata.artist = tag(dictionary, "artist");
    if (metadata.license.empty())
        metadata.license = tag(dictionary, "license");
    if (metadata.copyright.empty())
        metadata.copyright = tag(dictionary, "copyright");
}

} // namespace

ProbeResult probe_metadata(const Location& location) {
    if (std::holds_alternative<RemoteMedia>(location))
        return ProbeDeferred{};
    const auto& path = std::get<LocalFile>(location).path;
    std::error_code error;
    const auto absolute = std::filesystem::absolute(path, error);
    if (error || !std::filesystem::is_regular_file(absolute, error) || error) {
        return ProbeFailure{ProbeFailure::Reason::not_regular_file,
                            error ? error.message() : "Not a regular local file"};
    }
    const auto utf8 = absolute.u8string();
    const std::string filename(utf8.begin(), utf8.end());
    Dictionary options;
    // Never let a local manifest trigger network access during metadata discovery.
    const int option_result = av_dict_set(&options.value, "protocol_whitelist", "file", 0);
    if (option_result < 0) {
        return ProbeFailure{ProbeFailure::Reason::open_failed, error_message(option_result)};
    }
    AVFormatContext* raw = nullptr;
    const int opened = avformat_open_input(&raw, filename.c_str(), nullptr, &options.value);
    if (opened < 0)
        return ProbeFailure{ProbeFailure::Reason::open_failed, error_message(opened)};
    const std::unique_ptr<AVFormatContext, CloseInput> context(raw);
    const int info = avformat_find_stream_info(context.get(), nullptr);
    if (info < 0)
        return ProbeFailure{ProbeFailure::Reason::stream_info_failed, error_message(info)};

    const AVStream* first_audio = nullptr;
    const AVStream* first_video = nullptr;
    for (unsigned i = 0; i < context->nb_streams; ++i) {
        const auto* stream = context->streams[i];
        if (!first_audio && stream->codecpar->codec_type == AVMEDIA_TYPE_AUDIO)
            first_audio = stream;
        if (!first_video && stream->codecpar->codec_type == AVMEDIA_TYPE_VIDEO &&
            !(stream->disposition & AV_DISPOSITION_ATTACHED_PIC))
            first_video = stream;
    }
    if (!first_audio && !first_video) {
        return ProbeFailure{ProbeFailure::Reason::no_media_stream, "No audio or video stream"};
    }
    Metadata metadata;
    fill_tags(metadata, context->metadata);
    // Container tags win; use the first audio stream, otherwise first video stream.
    fill_tags(metadata, (first_audio ? first_audio : first_video)->metadata);
    if (context->duration != AV_NOPTS_VALUE && context->duration >= 0) {
        metadata.duration = std::chrono::milliseconds(context->duration / (AV_TIME_BASE / 1000));
    }
    return metadata;
}

} // namespace playlist::ffmpeg
