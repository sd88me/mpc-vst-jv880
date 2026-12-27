// Offline test for RateBridge (#26): no ROMs, no device. A stand-in engine renders a 440 Hz sine at 44.1 kHz in 128-frame blocks,
// the way render_block does; the test reads it at other host rates and measures the pitch and the length that come out.
// Before the fix the plugin handed the 44.1 kHz frames to a 48 kHz host as they were: 440 Hz came out at 479 Hz (+1.47 semitones).
//   tests/rate.sh   must print OK
#include "rate_bridge.h"

#include <cmath>
#include <cstdio>
#include <vector>

namespace {

struct SineEngine   // render_block() stand-in: 44.1 kHz, int16, interleaved stereo, kEngineBlock frames a call
{
    double phase = 0.0, hz = 440.0;
    long frames = 0;
    void render(int16_t* out)
    {
        for (int i = 0; i < RateBridge::kEngineBlock; ++i)
        {
            const int16_t v = (int16_t)std::lrint(std::sin(phase) * 16000.0);
            out[i * 2] = v;
            out[i * 2 + 1] = (int16_t)-v;   // R inverted, so a channel mix-up shows
            phase += 2.0 * M_PI * hz / RateBridge::kEngineRate;
            if (phase > 2.0 * M_PI) phase -= 2.0 * M_PI;
        }
        frames += RateBridge::kEngineBlock;
    }
};

// Frequency from upward zero crossings, interpolated, skipping the start (the converter's filter fills first).
double measureHz(const std::vector<float>& x, double rate)
{
    double first = -1, last = -1;
    int n = 0;
    for (size_t i = (size_t)(rate * 0.05); i + 1 < x.size(); ++i)
        if (x[i] <= 0.0f && x[i + 1] > 0.0f)
        {
            const double t = i + x[i] / (double)(x[i] - x[i + 1]);
            if (first < 0) first = t; else ++n;
            last = t;
        }
    return n > 0 ? n * rate / (last - first) : 0.0;
}

double semis(double hz) { return 12.0 * std::log2(hz / 440.0); }

int fails = 0;

void check(bool ok, const char* what)
{
    std::printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++fails;
}

void runRate(double rate, const int* blocks, int nBlocks)
{
    RateBridge b;
    const bool on = b.configure(rate);
    SineEngine eng;
    std::vector<float> L, R;
    const int total = (int)(rate * 2.0);   // two seconds at the host rate
    std::vector<float> l(4096), r(4096);
    for (int done = 0, k = 0; done < total; ++k)
    {
        const int n = std::min(blocks[k % nBlocks], total - done);
        if (on)
            b.pull(l.data(), r.data(), n, [&](int16_t* o) { eng.render(o); });
        else
        {
            static int16_t blk[RateBridge::kEngineBlock * 2];   // the plugin's own path at 44.1 kHz (and the old path at any rate)
            static int pos = RateBridge::kEngineBlock;
            for (int i = 0; i < n; ++i)
            {
                if (pos >= RateBridge::kEngineBlock) { eng.render(blk); pos = 0; }
                l[i] = blk[pos * 2] / 32768.0f;
                r[i] = blk[pos * 2 + 1] / 32768.0f;
                ++pos;
            }
        }
        L.insert(L.end(), l.begin(), l.begin() + n);
        R.insert(R.end(), r.begin(), r.begin() + n);
        done += n;
    }
    const double hz = measureHz(L, rate);
    // The engine's time used for two seconds of host audio: 2 s of engine frames, give or take the read-ahead.
    const double engineSeconds = eng.frames / RateBridge::kEngineRate;
    double peak = 0, sumLR = 0;
    for (size_t i = (size_t)(rate * 0.05); i < L.size(); ++i) { peak = std::max(peak, (double)std::fabs(L[i])); sumLR += std::fabs(L[i] + R[i]); }
    std::printf("%6.0f Hz host, bridge %s: %.2f Hz (%+.3f semitones), engine time %.3f s for 2 s, peak %.3f\n",
                rate, on ? "on " : "off", hz, semis(hz), engineSeconds, peak);
    char what[160];
    std::snprintf(what, sizeof what, "pitch at %.0f Hz within 1 cent", rate);
    check(std::fabs(semis(hz)) < 0.01, what);
    std::snprintf(what, sizeof what, "engine time at %.0f Hz within 10 ms of 2 s", rate);
    check(std::fabs(engineSeconds - 2.0) < 0.01, what);
    std::snprintf(what, sizeof what, "level at %.0f Hz kept (peak 0.45 to 0.52)", rate);
    check(peak > 0.45 && peak < 0.52, what);
    std::snprintf(what, sizeof what, "channels at %.0f Hz kept apart", rate);
    check(sumLR / L.size() < 1e-3, what);
}

void oldPath(double rate)   // what 2.0.6 did: the 44.1 kHz frames played at the host's rate
{
    SineEngine eng;
    std::vector<float> L;
    int16_t blk[RateBridge::kEngineBlock * 2];
    while (L.size() < (size_t)(rate * 2.0))
    {
        eng.render(blk);
        for (int i = 0; i < RateBridge::kEngineBlock; ++i) L.push_back(blk[i * 2] / 32768.0f);
    }
    const double hz = measureHz(L, rate);
    std::printf("%6.0f Hz host, 2.0.6 path: %.2f Hz (%+.3f semitones)\n", rate, hz, semis(hz));
}

} // namespace

int main()
{
    const int mpc[] = {512};
    const int odd[] = {32, 512, 96, 1, 191, 128, 300};   // any block size, changing from call to call
    oldPath(48000.0);
    oldPath(96000.0);
    runRate(44100.0, mpc, 1);
    runRate(48000.0, mpc, 1);
    runRate(48000.0, odd, 7);
    runRate(88200.0, odd, 7);
    runRate(96000.0, mpc, 1);
    runRate(32000.0, odd, 7);

    RateBridge b;   // switching back to 44.1 kHz turns the bridge off (the live engine after an export)
    check(b.configure(48000.0) && b.active(), "48 kHz turns the bridge on");
    check(!b.configure(44100.0) && !b.active(), "44.1 kHz turns it off again");
    check(!b.configure(0.0) && !b.active(), "a rate of 0 leaves it off");
    check(b.configure(48000.0) && b.engineFrames(512) == 472, "engine read-ahead for a 512-frame block at 48 kHz is 472 frames");

    std::printf(fails ? "FAILED (%d)\n" : "OK\n", fails);
    return fails ? 1 : 0;
}
