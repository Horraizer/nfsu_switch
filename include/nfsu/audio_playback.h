#pragma once

#include "nfsu/audio.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <istream>
#include <memory>
#include <mutex>
#include <condition_variable>
#include <string>
#include <thread>
#include <vector>

namespace nfsu::audio {

constexpr std::uint32_t kOutputRate = 48000;
constexpr std::size_t kMixVoices = 135;

// PCM is interleaved signed 16-bit at its original rate. Loop end is exclusive.
struct PcmClip {
    std::vector<std::int16_t> pcm;
    std::uint32_t rate = 0;
    std::uint32_t channels = 0;
    std::uint32_t loop_start = 0;
    std::uint32_t loop_end = 0;
    std::size_t frames() const noexcept { return channels ? pcm.size() / channels : 0; }
    bool valid() const noexcept;
};

// Recovered652FD0/6533C0/6512F0 software stereo publication. Fresh127
// normal gain, master1, speaker angles90/270; not DirectSound/HRTF mixing.
std::array<float,2> stereo_pan_gains(std::uint16_t azimuth,
                                  std::uint32_t gain_q15) noexcept;

// The caller serializes control and render calls. No allocation, clock or I/O
// occurs in render; all arithmetic and voice order are fixed.
class Mixer {
public:
    bool play(std::size_t slot, const PcmClip* clip, bool loop,
              std::uint32_t gain_q15 = 32768, std::uint32_t pitch_q16 = 65536,
              bool fade_in = false) noexcept;
    void control(std::size_t slot, std::uint32_t gain_q15,
                 std::uint32_t pitch_q16) noexcept;
    // Native64D280 applies angular panning only to mono sources. Generic
    // UI/music playback retains its existing level until explicitly bound.
    void pan(std::size_t slot, std::uint16_t azimuth) noexcept;
    void stop(std::size_t slot) noexcept;
    void release(std::size_t slot) noexcept;
    bool active(std::size_t slot) const noexcept;
    std::uint64_t clipped_samples() const noexcept { return clipped_samples_; }
    // Opt-in stereo-linked peak limiter. Instant attack, linear 50 ms release.
    // A port output policy, not a recovered retail mastering curve. Raw overflow
    // remains observable independently of final PCM saturation.
    void set_peak_limiter(bool enabled) noexcept;
    std::uint64_t overloaded_samples() const noexcept { return overloaded_samples_; }
    std::uint64_t limited_frames() const noexcept { return limited_frames_; }
    // Optional streamed voice is summed before the final clamp.
    void render(std::int16_t* stereo, std::size_t frames,
                const std::int16_t* stream = nullptr,
                std::uint32_t stream_gain_q15 = 0,
                std::uint32_t effects_gain_q15 = 32768) noexcept;
private:
    struct Voice {
        const PcmClip* clip = nullptr;
        std::uint64_t phase_q32 = 0;
        std::uint32_t gain_q15 = 0;
        std::uint32_t target_gain_q15 = 0;
        std::uint32_t ramp_origin_q15 = 0;
        std::uint32_t ramp_left = 0;
        std::uint32_t pitch_q16 = 65536;
        bool loop = false;
        bool angular_pan = false;
        std::uint16_t azimuth = 0;
        std::uint32_t pan_gain = UINT32_MAX;
        std::array<float,2> channel_gains{};
    };
    std::array<Voice, kMixVoices> voices_{};
    std::uint64_t clipped_samples_ = 0;
    std::uint64_t overloaded_samples_ = 0, limited_frames_ = 0;
    std::uint64_t limiter_gain_q32_ = 1ULL << 32;
    bool peak_limiter_ = false;
};

// Fades the completed stereo mix over five milliseconds on mute and unmute.
class OutputFade {
public:
    bool silent() const noexcept { return level_ == 0; }
    std::size_t audible_prefix(std::size_t count,bool muting) const noexcept {
        // A fade down decrements before mixing the current frame.
        return !muting||count<level_?count:(level_?level_-1:0);
    }
    void apply(std::int16_t* stereo, std::size_t frames, bool muted) noexcept;
private:
    std::uint32_t level_ = 0;
};

// Original FE music mix: profile8 music26500, speech profile9 music6300.
// The speech profile attacks over .25s and releases over 2s. This envelope
// applies the original absolute fresh-profile music descriptor gain as well.
// Relative mode preserves a caller's existing master and applies only the
// speech envelope ratio; the original default path is unchanged.
// Voice and menu cues retain their separately owned gain.
class SpeechMusicDuck {
public:
    void apply(std::int16_t* stereo,std::size_t frames,bool speech,bool relative=false) noexcept;
private:
    bool active_=false;
    std::uint32_t origin_=26500,level_=26500,elapsed_=0,duration_=0;
};

// Relate real (non-padding) music frames to output submissions. A seek
// starts a new span only when its first decoded frame reaches the mixer.
// Hardware holds at most three 1024-frame blocks. Keep extra history for
// partial blocks, with no heap work on the output thread.
class MusicTimeline {
    struct Span {std::uint64_t output=0,source=0,length=0;};
    std::array<Span,64> spans_{};
    std::size_t next_=0;
    mutable std::mutex mutex_;
public:
    void reset() noexcept {
        std::lock_guard<std::mutex> lock(mutex_);
        spans_={};next_=0;
    }
    void submit(std::uint64_t output,std::uint64_t source,std::size_t count) noexcept {
        if(!count)return;
        std::lock_guard<std::mutex> lock(mutex_);
        auto& prev=spans_[(next_+spans_.size()-1)%spans_.size()];
        if(prev.length && prev.output+prev.length==output && prev.source+prev.length==source){
            prev.length+=count;return;
        }
        spans_[next_]={output,source,count};
        next_=(next_+1)%spans_.size();
    }
    // Exclusive source end for the last frame acknowledged by the device.
    std::uint64_t heard(std::uint64_t played) const noexcept {
        std::lock_guard<std::mutex> lock(mutex_);
        for(std::size_t i=1;i<=spans_.size();++i){
            const auto& s=spans_[(next_+spans_.size()-i)%spans_.size()];
            if(!s.length)break;
            if(played>s.output){
                const auto n=played-s.output;
                return s.source+(n<s.length?n:s.length);
            }
        }
        return 0;
    }
};

// A fixed-capacity stereo frame queue. push/pop are nonblocking; short pop
// produces silence. push_wait applies backpressure to a decoder thread.
class StereoRing {
public:
    explicit StereoRing(std::size_t capacity_frames);
    std::size_t push(const std::int16_t* stereo, std::size_t frames);
    std::size_t pop(std::int16_t* stereo, std::size_t frames);
    bool push_wait(const std::int16_t* stereo, std::size_t frames);
    void close();
    std::size_t size() const;
    std::size_t capacity() const noexcept { return capacity_; }
    std::uint64_t underruns() const;
    std::uint64_t overruns() const;
private:
    friend class AstStreamer;
    // A seek cancels even a partial write blocked on a full ring. The same
    // lock protects the pending target and the buffered PCM it invalidates.
    bool redirect(std::size_t track);
    bool write_stream(const std::int16_t*,std::size_t,std::size_t& target);
    std::size_t target_ = SIZE_MAX;
    void write_frames(const std::int16_t* stereo, std::size_t frames);
    mutable std::mutex mutex_;
    std::condition_variable space_;
    std::vector<std::int16_t> data_;
    const std::size_t capacity_;
    std::size_t head_ = 0, tail_ = 0, size_ = 0;
    std::uint64_t underruns_ = 0, overruns_ = 0;
    bool closed_ = false;
};

// The decoder reads one AST block at a time on its own thread. Its sink
// resamples to 48 kHz stereo and waits for room in a bounded ring.
class AstStreamer {
public:
    // Keep decoded music ahead of SD stalls without adding to the mixer queue.
    explicit AstStreamer(std::size_t capacity_frames = 65536);
    ~AstStreamer();
    AstStreamer(const AstStreamer&) = delete;
    AstStreamer& operator=(const AstStreamer&) = delete;
    bool start(std::unique_ptr<std::istream> input, const Segment& segment,
               std::string& error,
               const std::function<bool()>& thread_setup = {});
    bool start_playlist(std::unique_ptr<std::istream> input,
                        std::vector<Segment> segments, bool loop,
                        std::string& error,
                        const std::function<bool()>& thread_setup = {});
    // Looping playlists only. Never joins a thread or seeks on the caller.
    bool select_track(std::size_t track);
    void stop();
    std::size_t pop(std::int16_t* stereo, std::size_t frames) {
        return ring_.pop(stereo, frames);
    }
    const StereoRing& ring() const noexcept { return ring_; }
    bool finished() const noexcept { return finished_.load(); }
    std::string error() const;
private:
    std::size_t looping_tracks_ = 0;
    StereoRing ring_;
    std::thread worker_;
    std::atomic<bool> stopping_{false};
    std::atomic<bool> finished_{false};
    mutable std::mutex error_mutex_;
    std::string error_;
};

} // namespace nfsu::audio
