// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "adapters/obs/obs_output.hpp"

#include <cstring>
#include <stdexcept>

namespace playlist::obs {

ObsOutput::ObsOutput(obs_source_t* parent) : parent_(parent) {
    if (!parent_ || !obs_get_audio_info(&audio_info_))
        throw std::invalid_argument("OBS output requires a parent and initialized audio");
    channels_ = get_audio_channels(audio_info_.speakers);
    if (!channels_ || channels_ > MAX_AV_PLANES || !audio_info_.samples_per_sec)
        throw std::invalid_argument("Unsupported OBS audio layout");
    worker_ = std::jthread([this](std::stop_token stop) { run(stop); });
}

ObsOutput::~ObsOutput() {
    worker_.request_stop();
    ready_.notify_all();
    worker_.join();
}

void ObsOutput::publish(std::shared_ptr<obs_source_t> child) noexcept {
    // Do not release an OBS source under our queue mutex.
    std::shared_ptr<obs_source_t> old;
    {
        std::lock_guard lock(mutex_);
        old = child_.exchange(std::move(child), std::memory_order_acq_rel);
        packets_.clear();
        queued_frames_ = 0;
    }
}

std::shared_ptr<obs_source_t> ObsOutput::child() const noexcept {
    return child_.load(std::memory_order_acquire);
}

void ObsOutput::render() const noexcept {
    if (const auto source = child())
        obs_source_video_render(source.get());
}

uint32_t ObsOutput::width() const noexcept {
    const auto source = child();
    return source ? obs_source_get_width(source.get()) : 0;
}

uint32_t ObsOutput::height() const noexcept {
    const auto source = child();
    return source ? obs_source_get_height(source.get()) : 0;
}

gs_color_space ObsOutput::color_space(size_t count,
                                      const gs_color_space* preferred) const noexcept {
    const auto source = child();
    return source ? obs_source_get_color_space(source.get(), count, preferred) : GS_CS_SRGB;
}

void ObsOutput::forward_audio(obs_source_t* source, const audio_data* audio, bool muted) noexcept {
    if (muted || !audio || !audio->frames || audio->frames > audio_info_.samples_per_sec ||
        child().get() != source)
        return;
    try {
        // Capture is already resampled/remixed to OBS planar float. Preserve
        // the original capture timestamp and copy before the callback returns.
        Packet packet{{}, audio->frames, audio->timestamp};
        packet.planes.resize(channels_);
        for (size_t i = 0; i < channels_; ++i) {
            if (!audio->data[i])
                return;
            packet.planes[i].resize(audio->frames);
            std::memcpy(packet.planes[i].data(), audio->data[i], audio->frames * sizeof(float));
        }
        {
            std::lock_guard lock(mutex_);
            if (child().get() != source)
                return;
            // Bound queued audio to one second; drop oldest packets rather
            // than block the decoder or accumulate latency indefinitely.
            while (queued_frames_ + packet.frames > audio_info_.samples_per_sec) {
                queued_frames_ -= packets_.front().frames;
                packets_.pop_front();
            }
            packets_.push_back(std::move(packet));
            queued_frames_ += audio->frames;
        }
        ready_.notify_one();
    } catch (const std::exception& e) {
        blog(LOG_ERROR, "[obs-mplflow] Audio capture: %s", e.what());
    } catch (...) {
        blog(LOG_ERROR, "[obs-mplflow] Audio capture: unexpected exception");
    }
}

void ObsOutput::run(std::stop_token stop) noexcept {
    while (!stop.stop_requested()) {
        Packet packet{};
        {
            std::unique_lock lock(mutex_);
            ready_.wait(lock, stop, [this] { return !packets_.empty(); });
            if (stop.stop_requested())
                return;
            packet = std::move(packets_.front());
            packets_.pop_front();
            queued_frames_ -= packet.frames;
        }
        obs_source_audio output{};
        output.frames = packet.frames;
        output.timestamp = packet.timestamp;
        output.format = AUDIO_FORMAT_FLOAT_PLANAR;
        output.speakers = audio_info_.speakers;
        output.samples_per_sec = audio_info_.samples_per_sec;
        for (size_t i = 0; i < channels_; ++i)
            output.data[i] = reinterpret_cast<const uint8_t*>(packet.planes[i].data());
        // No child or bridge lock is held. In particular, rendering parent ->
        // child cannot deadlock against audio forwarding child -> parent.
        obs_source_output_audio(parent_, &output);
    }
}

} // namespace playlist::obs
