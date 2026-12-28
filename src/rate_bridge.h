// RateBridge: the engine always renders at 44.1 kHz (the JV-880's 64 kHz output goes through a fixed 64000 -> 44100 resampler
// in the emulator thread). The MPC runs its live engine at 44.1 kHz, but it can prepare the plugin at another rate, for example
// for an audio export or a project preview. The engine's 44.1 kHz audio then came out as if it were at the host's rate: at 48 kHz
// everything played about 1.5 semitones sharp and slightly fast (#26). When the host rate is not 44.1 kHz this converts the
// engine's output to the host rate (libresample, high quality, already part of the build); at 44.1 kHz it is not used at all.
//
// configure() allocates and runs on the host's prepare (UI thread). pull() allocates nothing (audio thread).
#pragma once

#include "dsp/resample/libresample.h"

#include <cmath>
#include <cstdint>
#include <cstring>

class RateBridge
{
public:
    static constexpr double kEngineRate = 44100.0;
    static constexpr int kEngineBlock = 128;     // frames the engine renders per call (int16, interleaved stereo)

    RateBridge() = default;
    RateBridge(const RateBridge&) = delete;
    RateBridge& operator=(const RateBridge&) = delete;
    ~RateBridge() { close(); }

    // hostRate: the rate the host prepared the plugin at. Returns true when the output is converted.
    bool configure(double hostRate)
    {
        close();
        if (!(hostRate >= 8000.0 && hostRate <= 384000.0) || std::fabs(hostRate - kEngineRate) < 0.5) return false;
        factor_ = hostRate / kEngineRate;
        h_[0] = resample_open(1, factor_, factor_);
        h_[1] = resample_open(1, factor_, factor_);
        if (!h_[0] || !h_[1]) { close(); return false; }
        return true;
    }

    bool active() const { return h_[0] != nullptr; }
    double factor() const { return active() ? factor_ : 1.0; }

    // Engine frames needed for `hostFrames` host frames (for the engine's read-ahead), rounded up.
    int engineFrames(int hostFrames) const
    {
        return active() ? (int)std::ceil(hostFrames / factor_) + 1 : hostFrames;
    }

    // Writes n host-rate frames to L (and R when not null). render(int16_t* out) must fill kEngineBlock interleaved stereo frames.
    template <class Render>
    void pull(float* L, float* R, int n, Render&& render)
    {
        int done = 0;
        while (done < n)
        {
            if (have_ == 0) refill(render);
            int take = n - done < have_ ? n - done : have_;
            for (int i = 0; i < take; ++i)
            {
                L[done + i] = out_[0][pos_ + i];
                if (R) R[done + i] = out_[1][pos_ + i];
            }
            pos_ += take;
            have_ -= take;
            done += take;
        }
    }

private:
    // One engine block through both channels. The first blocks give fewer frames (the filter's reach), then about 128 * factor.
    template <class Render>
    void refill(Render&& render)
    {
        pos_ = 0;
        for (int guard = 0; have_ == 0 && guard < 64; ++guard)
        {
            render(block_);
            for (int i = 0; i < kEngineBlock; ++i)
            {
                in_[0][i] = block_[i * 2] * (1.0f / 32768.0f);
                in_[1][i] = block_[i * 2 + 1] * (1.0f / 32768.0f);
            }
            int got[2] = {0, 0};
            for (int c = 0; c < 2; ++c)
            {
                int used = 0, off = 0;
                // Both channels see the same input, so they give the same count; one call takes the whole block when the
                // output has room (kOut holds the largest factor's output for a block and then some).
                while (used < kEngineBlock)
                {
                    int u = 0;
                    const int g = resample_process(h_[c], factor_, in_[c] + used, kEngineBlock - used, 0, &u, out_[c] + off, kOut - off);
                    if (g < 0) break;
                    off += g;
                    used += u;
                    if (u == 0 && g == 0) break;
                }
                // Anything still waiting in the converter (only when kOut was too small) comes out on the next call.
                got[c] = off;
            }
            have_ = got[0] < got[1] ? got[0] : got[1];
        }
        if (have_ == 0)   // the converter gave nothing for 64 blocks (cannot happen with a valid factor): silence, never a hang
        {
            std::memset(out_[0], 0, sizeof out_[0]);
            std::memset(out_[1], 0, sizeof out_[1]);
            have_ = kEngineBlock;
        }
    }

    void close()
    {
        for (void*& h : h_)
            if (h) { resample_close(h); h = nullptr; }
        have_ = pos_ = 0;
        factor_ = 1.0;
    }

    static constexpr int kOut = 4096;   // 128 frames at the largest factor (384000 / 44100 = 8.7) is about 1115
    void* h_[2] = {nullptr, nullptr};
    double factor_ = 1.0;
    int16_t block_[kEngineBlock * 2] = {};
    float in_[2][kEngineBlock] = {};
    float out_[2][kOut] = {};
    int have_ = 0, pos_ = 0;
};
