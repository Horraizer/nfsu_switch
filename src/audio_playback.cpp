#include "nfsu/audio_playback.h"
#include "nfsu/race_audio_mix.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace nfsu::audio {
namespace {

std::int16_t sample_at(const PcmClip& clip, std::size_t frame,
                       std::uint32_t channel) noexcept {
    return clip.pcm[frame * clip.channels +
                    (clip.channels == 1 ? 0 : channel)];
}

std::int32_t interpolate(std::int32_t first, std::int32_t second,
                         std::uint64_t numerator,
                         std::uint64_t denominator) noexcept {
    return first + static_cast<std::int32_t>(
        (static_cast<std::int64_t>(second - first) *
         static_cast<std::int64_t>(numerator)) /
        static_cast<std::int64_t>(denominator));
}

constexpr std::uint32_t kGainRampFrames = 240;

// Original256-bin speaker table, generated once before audio callbacks.
// Quantize through integer bytes, including positive zero at the cardinals.
const std::array<std::array<float,2>,256> stereo_pan_table=[] {
    std::array<std::array<float,2>,256> table{};
    constexpr float rad=0.017453294F,half_pi=1.5707964F;
    const float first=90.F*rad,last=270.F*rad,wrap=-90.F*rad;
    for(unsigned i=0;i<table.size();++i) {
        const float deg=float(i)*1.40625F;
        const float phase=deg<90.F?((deg*rad-wrap)/(first-wrap))*half_pi:
            deg<270.F?((deg*rad-last)/(first-last))*half_pi:
            (((360.F-deg)*-1.F*rad-wrap)/(first-wrap))*half_pi;
        table[i]={float(int(std::nearbyint(std::sin(phase)*255.F)))*(1.F/255.F),
                  float(int(std::nearbyint(std::cos(phase)*255.F)))*(1.F/255.F)};
    }
    return table;
}();

std::int16_t clamp16(std::int64_t value) noexcept {
    return static_cast<std::int16_t>(std::max<std::int64_t>(-32768,
        std::min<std::int64_t>(32767, value)));
}

std::int16_t le16(const std::uint8_t* data) noexcept {
    return static_cast<std::int16_t>(static_cast<std::uint16_t>(data[0]) |
        (static_cast<std::uint16_t>(data[1]) << 8));
}

struct StreamStopped {};
struct StreamRedirect {};

} // namespace

std::array<float,2> stereo_pan_gains(std::uint16_t azimuth,
                                   std::uint32_t gain_q15) noexcept {
    const float volume=float(std::min(gain_q15,32767U))*(1.F/32767.F);
    // Keep6512F0's float products: cancelling127 changes rounded results.
    const float scalar=(127.F*volume)*(1.F/127.F);
    const auto& coefficient=stereo_pan_table[azimuth>>8];
    return {scalar*coefficient[0],scalar*coefficient[1]};
}

bool PcmClip::valid() const noexcept {
    if (rate < 8000 || rate > 192000 || (channels != 1 && channels != 2) ||
        pcm.empty() || pcm.size() % channels || frames() > 100000000)
        return false;
    return !loop_end || (loop_end <= frames() && loop_start < loop_end);
}

bool Mixer::play(std::size_t slot, const PcmClip* clip, bool loop,
                 std::uint32_t gain_q15, std::uint32_t pitch_q16,
                 bool fade_in) noexcept {
    if (slot >= voices_.size() || !clip || !clip->valid() || !pitch_q16)
        return false;
    const auto gain = std::min(gain_q15, 32768U);
    voices_[slot] = {clip, 0, fade_in ? 0U : gain, gain,
                     fade_in ? 0U : gain, fade_in ? kGainRampFrames : 0U,
                     std::min(pitch_q16, 262144U), loop};
    return true;
}

void Mixer::control(std::size_t slot, std::uint32_t gain_q15,
                    std::uint32_t pitch_q16) noexcept {
    if (slot >= voices_.size()) return;
    auto& voice = voices_[slot];
    const auto gain = std::min(gain_q15, 32768U);
    if (gain != voice.target_gain_q15) {
        voice.ramp_origin_q15 = voice.gain_q15;
        voice.target_gain_q15 = gain;
        voice.ramp_left = kGainRampFrames;
    }
    voice.pitch_q16 = std::max(1U, std::min(pitch_q16, 262144U));
}

void Mixer::pan(std::size_t slot,std::uint16_t azimuth) noexcept {
    if(slot>=voices_.size())return;
    auto& voice=voices_[slot];
    if(!voice.clip||voice.clip->channels!=1)return;
    if(!voice.angular_pan||voice.azimuth!=azimuth)voice.pan_gain=UINT32_MAX;
    voice.angular_pan=true;voice.azimuth=azimuth;
}

void Mixer::stop(std::size_t slot) noexcept {
    if (slot < voices_.size()) voices_[slot] = {};
}

void Mixer::release(std::size_t slot) noexcept {
    if (slot < voices_.size()) voices_[slot].loop = false;
}

bool Mixer::active(std::size_t slot) const noexcept {
    return slot < voices_.size() && voices_[slot].clip;
}

void Mixer::set_peak_limiter(bool enabled) noexcept {
    peak_limiter_ = enabled;
    limiter_gain_q32_ = 1ULL << 32;
}

void Mixer::render(std::int16_t* stereo, std::size_t frames,
                   const std::int16_t* stream,
                   std::uint32_t stream_gain_q15,
                   std::uint32_t effects_gain_q15) noexcept {
    if (!stereo) return;
    std::array<std::uint64_t, kMixVoices> steps{};
    std::array<std::size_t,kMixVoices> active{};
    std::size_t active_count=0;
    for (std::size_t i = 0; i < voices_.size(); ++i)
        if (voices_[i].clip) {
            active[active_count++]=i;
            steps[i] = std::max<std::uint64_t>(1,
                (static_cast<std::uint64_t>(voices_[i].clip->rate) *
                 voices_[i].pitch_q16 * 65536ULL) / kOutputRate);
        }
    for (std::size_t frame = 0; frame < frames; ++frame) {
        std::int64_t left = 0, right = 0;
        for (std::size_t at = 0; at < active_count; ++at) {
            const auto i=active[at];
            auto& voice = voices_[i];
            if (!voice.clip) continue;
            const auto& clip = *voice.clip;
            const std::uint64_t loop_begin =
                static_cast<std::uint64_t>(clip.loop_end ? clip.loop_start : 0) << 32;
            const std::uint64_t loop_end =
                static_cast<std::uint64_t>(clip.loop_end ? clip.loop_end : clip.frames()) << 32;
            if (voice.loop && voice.phase_q32 >= loop_end)
                voice.phase_q32 = loop_begin +
                    (voice.phase_q32 - loop_end) % (loop_end - loop_begin);
            const auto index = static_cast<std::size_t>(voice.phase_q32 >> 32);
            if (index >= clip.frames()) { voice = {}; continue; }
            if (voice.ramp_left) {
                const auto elapsed = kGainRampFrames - voice.ramp_left + 1;
                const auto delta = static_cast<std::int32_t>(voice.target_gain_q15) -
                                   static_cast<std::int32_t>(voice.ramp_origin_q15);
                voice.gain_q15 = static_cast<std::uint32_t>(
                    static_cast<std::int32_t>(voice.ramp_origin_q15) +
                    delta * static_cast<std::int32_t>(elapsed) /
                    static_cast<std::int32_t>(kGainRampFrames));
                --voice.ramp_left;
            }
            std::size_t next = index + 1;
            if (voice.loop && next >= static_cast<std::size_t>(clip.loop_end ?
                    clip.loop_end : clip.frames()))
                next = clip.loop_end ? clip.loop_start : 0;
            else if (next >= clip.frames()) next = index;
            const auto fraction = voice.phase_q32 & 0xFFFFFFFFULL;
            const auto sample_left = interpolate(sample_at(clip, index, 0),
                sample_at(clip, next, 0), fraction, 1ULL << 32);
            const auto sample_right = interpolate(sample_at(clip, index, 1),
                sample_at(clip, next, 1), fraction, 1ULL << 32);
            if(voice.angular_pan) {
                if(voice.pan_gain!=voice.gain_q15) {
                    voice.channel_gains=stereo_pan_gains(voice.azimuth,voice.gain_q15);
                    voice.pan_gain=voice.gain_q15;
                }
                // Portable PCM accumulator/resampler remains a backend boundary.
                left+=static_cast<std::int64_t>(float(sample_left)*voice.channel_gains[0]);
                right+=static_cast<std::int64_t>(float(sample_right)*voice.channel_gains[1]);
            }else {
                left += static_cast<std::int64_t>(sample_left) * voice.gain_q15 / 32768;
                right += static_cast<std::int64_t>(sample_right) * voice.gain_q15 / 32768;
            }
            voice.phase_q32 += steps[i];
        }
        // Adjust effects in the wide accumulator so both stereo channels
        // see the same limiter even when the pause sliders are in use.
        if(effects_gain_q15<32768){
            left=left*effects_gain_q15/32768;
            right=right*effects_gain_q15/32768;
        }
        if (stream) {
            const auto gain = std::min(stream_gain_q15, 32768U);
            left += static_cast<std::int64_t>(stream[frame * 2]) * gain / 32768;
            right += static_cast<std::int64_t>(stream[frame * 2 + 1]) * gain / 32768;
        }
        overloaded_samples_ += left < -32768 || left > 32767;
        overloaded_samples_ += right < -32768 || right > 32767;
        if (peak_limiter_) {
            constexpr std::uint64_t unity = 1ULL << 32;
            constexpr std::uint64_t release = unity / (kOutputRate / 20);
            const auto peak = static_cast<std::uint64_t>(std::max(
                left < 0 ? -left : left, right < 0 ? -right : right));
            // Division rounds down: neither polarity can exceed 32767 after
            // scaling, even for all nine voices plus a full-scale stream.
            const auto target = peak > 32767 ? (32767ULL * unity) / peak : unity;
            limiter_gain_q32_ = std::min<std::uint64_t>(target,
                std::min(unity, limiter_gain_q32_ + release));
            limited_frames_ += limiter_gain_q32_ < unity;
            left = left * static_cast<std::int64_t>(limiter_gain_q32_) /
                   static_cast<std::int64_t>(unity);
            right = right * static_cast<std::int64_t>(limiter_gain_q32_) /
                    static_cast<std::int64_t>(unity);
        }
        clipped_samples_ += left < -32768 || left > 32767;
        clipped_samples_ += right < -32768 || right > 32767;
        stereo[frame * 2] = clamp16(left);
        stereo[frame * 2 + 1] = clamp16(right);
    }
}

void OutputFade::apply(std::int16_t* stereo, std::size_t frames,
                       bool muted) noexcept {
    if (!stereo) return;
    for (std::size_t i = 0; i < frames; ++i) {
        if (muted) {
            if (level_) --level_;
        } else if (level_ < kGainRampFrames) ++level_;
        const auto level = static_cast<std::int32_t>(level_);
        stereo[i * 2] = static_cast<std::int16_t>(
            static_cast<std::int32_t>(stereo[i * 2]) * level /
            static_cast<std::int32_t>(kGainRampFrames));
        stereo[i * 2 + 1] = static_cast<std::int16_t>(
            static_cast<std::int32_t>(stereo[i * 2 + 1]) * level /
            static_cast<std::int32_t>(kGainRampFrames));
    }
}

void SpeechMusicDuck::apply(std::int16_t* stereo,std::size_t frames,bool speech,bool relative) noexcept {
    if(!stereo)return;
    if(speech!=active_) {
        active_=speech;origin_=level_;elapsed_=0;duration_=speech?12000U:96000U;
    }
    const std::int64_t target=active_?6300:26500;
    for(std::size_t i=0;i<frames;++i) {
        if(elapsed_<duration_) {
            ++elapsed_;
            level_=static_cast<std::uint32_t>(std::int64_t(origin_)+
                (target-origin_)*elapsed_/duration_);
        }
        const auto gain=RaceAudioMix::music_output(int(level_));
        for(unsigned c=0;c<2;++c)stereo[i*2+c]=static_cast<std::int16_t>(
            std::int64_t(stereo[i*2+c])*gain/(relative?RaceAudioMix::music_output(26500):32768));
    }
}

StereoRing::StereoRing(std::size_t capacity_frames) :
    data_([&] {
        if (!capacity_frames || capacity_frames > 1U << 20)
            throw std::invalid_argument("bad stereo ring capacity");
        return capacity_frames * 2;
    }()), capacity_(capacity_frames) {}

void StereoRing::write_frames(const std::int16_t* stereo, std::size_t frames) {
    // Callers reserve at most the free space, so there is at most
    // one wrap. Copy both channels together under the existing lock.
    const auto first = std::min(frames, capacity_ - tail_);
    std::copy_n(stereo, first * 2, data_.data() + tail_ * 2);
    if (frames > first)
        std::copy_n(stereo + first * 2, (frames - first) * 2, data_.data());
    tail_ += frames;
    if (tail_ >= capacity_) tail_ -= capacity_;
    size_ += frames;
}

std::size_t StereoRing::push(const std::int16_t* stereo, std::size_t frames) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!stereo || closed_) return 0;
    const auto accepted = std::min(frames, capacity_ - size_);
    write_frames(stereo, accepted);
    overruns_ += frames - accepted;
    return accepted;
}

std::size_t StereoRing::pop(std::int16_t* stereo, std::size_t frames) {
    if (!stereo) return 0;
    std::unique_lock<std::mutex> lock(mutex_);
    const auto available = std::min(frames, size_);
    const auto first = std::min(available, capacity_ - head_);
    std::copy_n(data_.data() + head_ * 2, first * 2, stereo);
    if (available > first)
        std::copy_n(data_.data(), (available - first) * 2, stereo + first * 2);
    head_ += available;
    if (head_ >= capacity_) head_ -= capacity_;
    for (std::size_t i = available; i < frames; ++i)
        stereo[i * 2] = stereo[i * 2 + 1] = 0;
    size_ -= available;
    underruns_ += frames - available;
    lock.unlock();
    space_.notify_one();
    return available;
}

bool StereoRing::push_wait(const std::int16_t* stereo, std::size_t frames) {
    std::size_t unused = SIZE_MAX;
    return write_stream(stereo, frames, unused);
}

bool StereoRing::redirect(std::size_t track) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (closed_) return false;
        head_ = tail_ = size_ = 0;
        target_ = track;
    }
    space_.notify_one();
    return true;
}

bool StereoRing::write_stream(const std::int16_t* stereo, std::size_t frames,
                              std::size_t& target) {
    if (!stereo) return false;
    std::unique_lock<std::mutex> lock(mutex_);
    std::size_t done = 0;
    while (done < frames) {
        space_.wait(lock, [&] { return closed_ || target_ != SIZE_MAX || size_ < capacity_; });
        if (closed_) return false;
        if (target_ != SIZE_MAX) {
            target = target_;
            target_ = SIZE_MAX;
            return false;
        }
        const auto count = std::min(frames - done, capacity_ - size_);
        write_frames(stereo + done * 2, count);
        done += count;
    }
    return true;
}

void StereoRing::close() {
    { std::lock_guard<std::mutex> lock(mutex_); closed_ = true; }
    space_.notify_all();
}

std::size_t StereoRing::size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return size_;
}

std::uint64_t StereoRing::underruns() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return underruns_;
}

std::uint64_t StereoRing::overruns() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return overruns_;
}

AstStreamer::AstStreamer(std::size_t capacity_frames) : ring_(capacity_frames) {}
AstStreamer::~AstStreamer() { stop(); }

bool AstStreamer::start(std::unique_ptr<std::istream> input,
                        const Segment& segment, std::string& error,
                        const std::function<bool()>& thread_setup) {
    return start_playlist(std::move(input), {segment}, false, error,
                          thread_setup);
}

bool AstStreamer::start_playlist(std::unique_ptr<std::istream> input,
                                 std::vector<Segment> segments, bool loop,
                                 std::string& error,
                                 const std::function<bool()>& thread_setup) {
    const auto valid = [](const Segment& segment) {
        return segment.frames && segment.end > segment.offset &&
            segment.rate >= 8000 && segment.rate <= 192000 &&
            (segment.channels == 1 || segment.channels == 2);
    };
    if (worker_.joinable() || !input || !*input || segments.empty() ||
        segments.size() > 128 ||
        !std::all_of(segments.begin(), segments.end(), valid)) {
        error = "invalid AST stream source";
        return false;
    }
    looping_tracks_ = loop ? segments.size() : 0;
    stopping_ = false;
    finished_ = false;
    worker_ = std::thread([this, input = std::move(input),
                           segments = std::move(segments), loop,
                           thread_setup]() mutable {
        try {
            if (thread_setup && !thread_setup())
                throw std::runtime_error("audio decoder core setup failed");
            std::size_t next = 0;
            do {
                const auto& segment = segments[next];
                next = (next + 1) % segments.size();
                try {
                    if (stopping_) throw StreamStopped{};
                    std::array<std::int16_t, 512 * 2> converted{};
                    std::size_t used = 0;
                    std::uint64_t source_index = 0, output_index = 0;
                    std::array<std::int16_t, 2> previous{};
                    const auto flush = [&] {
                        std::size_t target = SIZE_MAX;
                        if (used && !ring_.write_stream(converted.data(), used, target)) {
                            if (target == SIZE_MAX) throw StreamStopped{};
                            next = target;
                            throw StreamRedirect{};
                        }
                        used = 0;
                    };
                    const auto emit = [&](std::int16_t left, std::int16_t right) {
                        converted[used * 2] = left;
                        converted[used * 2 + 1] = right;
                        if (++used == 512) flush();
                    };
                    decode_ast_segment(*input, segment,
                        [&](const std::uint8_t* bytes, std::size_t size) {
                            const std::size_t stride = segment.channels * 2;
                            if (size % stride)
                                throw std::runtime_error("unaligned AST PCM block");
                            for (std::size_t frame = 0; frame < size / stride; ++frame) {
                                if (stopping_) throw StreamStopped{};
                                const auto left = le16(bytes + frame * stride);
                                const auto right = segment.channels == 1 ? left :
                                    le16(bytes + frame * stride + 2);
                                if (!source_index) {
                                    emit(left, right);
                                    ++output_index;
                                } else {
                                    const auto end = source_index * kOutputRate;
                                    const auto begin = (source_index - 1) * kOutputRate;
                                    while (output_index * segment.rate <= end) {
                                        const auto fraction = output_index * segment.rate - begin;
                                        emit(static_cast<std::int16_t>(interpolate(
                                                 previous[0], left, fraction, kOutputRate)),
                                             static_cast<std::int16_t>(interpolate(
                                                 previous[1], right, fraction, kOutputRate)));
                                        ++output_index;
                                    }
                                }
                                previous = {left, right};
                                ++source_index;
                            }
                        });
                    while (output_index * segment.rate < source_index * kOutputRate) {
                        emit(previous[0], previous[1]);
                        ++output_index;
                    }
                    flush();
                } catch (const StreamRedirect&) {
                    // Start with fresh codec and resampler state on the worker.
                }
            } while ((loop || next != 0) && !stopping_);
        } catch (const StreamStopped&) {
        } catch (const std::exception& e) {
            std::lock_guard<std::mutex> lock(error_mutex_);
            error_ = e.what();
        }
        finished_ = true;
    });
    return true;
}

bool AstStreamer::select_track(std::size_t track) {
    return track < looping_tracks_ && !finished_ && !stopping_ && ring_.redirect(track);
}

void AstStreamer::stop() {
    stopping_ = true;
    ring_.close();
    if (worker_.joinable()) worker_.join();
}

std::string AstStreamer::error() const {
    std::lock_guard<std::mutex> lock(error_mutex_);
    return error_;
}

} // namespace nfsu::audio
