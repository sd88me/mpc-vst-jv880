// The number of parameter updates the plugin sends while the host's main thread is busy (tests/flood.sh). MPC copies each update to 16
// listeners on a queue of 10240 messages; nothing leaves it while the main thread adds a track or loads a project, and a full queue
// freezes MPC. Two JV-880s are added, one takes a saved state and one changes patch, and the "main thread" stays busy for 8 seconds.
// Afterwards the host must have been told every value.
#include "mpc_plugin.h"
#include "params_gen.h"
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

extern "C" AEffect* VSTPluginMain(audioMasterCallback);
extern "C" int jv_dbg_ready(AEffect*);
extern "C" int jv_dbg_engine(AEffect*, const char*, char*, int);
extern "C" void jv_dbg_engine_set(AEffect*, const char*, const char*);

static int g_fail = 0;
#define CHECK(c, ...) do { if (c) { std::printf("  ok   "); } else { std::printf("  FAIL "); g_fail++; } std::printf(__VA_ARGS__); std::printf("\n"); } while (0)
static const int kCopies = 16, kQueue = 10240;
static std::atomic<int> g_sent{0};
static std::atomic<AEffect*> g_first{nullptr};
static std::atomic<float> g_host[kNumParams];
static std::atomic<int> g_told[kNumParams];

static VstIntPtr host(AEffect* e, VstInt32 op, VstInt32 i, VstIntPtr, void*, float v)
{
    if (op == audioMasterVersion) return 2400;
    if (op == audioMasterAutomate)
    {
        g_sent++;
        if (e == g_first.load() && i >= 0 && i < kNumParams) { g_host[i] = v; g_told[i]++; }
    }
    return 0;
}
static void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
static int idx(const char* k) { for (int i = 0; i < kNumParams; i++) if (!std::strcmp(g_pspecs[i].key, k)) return i; return -1; }

static void audio(std::vector<AEffect*> es, std::atomic<bool>* quit)
{
    std::vector<float> L(512), R(512);
    float* out[2] = {L.data(), R.data()};
    while (!quit->load()) { for (AEffect* e : es) e->processReplacing(e, nullptr, out, 512); sleepMs(11); }
}

int main(int argc, char** argv)
{
    AEffect* a = VSTPluginMain(host);
    g_first = a;
    for (int i = 0; i < kNumParams; i++) if (!g_told[i]) g_host[i] = a->getParameter(a, i);   // as a host does
    if (argc > 1 && !std::strcmp(argv[1], "warm"))
    {
        for (int t = 0; t < 600 && !jv_dbg_ready(a); t++) sleepMs(100);
        sleepMs(500);
        const bool ready = jv_dbg_ready(a) != 0;
        a->dispatcher(a, effClose, 0, 0, nullptr, 0);
        return ready ? 0 : 1;
    }
    std::printf("== one new track\n");
    for (int t = 0; t < 40 && !jv_dbg_ready(a); t++) sleepMs(100);
    sleepMs(500);
    int different = 0;   // a new track is in step quickly: the values that are not at their default have been sent
    for (int i = 0; i < kNumParams; i++) different += (g_pspecs[i].flags & (kTile | kPolled)) && std::fabs(g_host[i] - a->getParameter(a, i)) > 1e-4f;
    CHECK(different == 0, "0.5 s after the load %d values are out of date in the host (%d updates sent)", different, g_sent.load());
    AEffect* b = VSTPluginMain(host);
    for (AEffect* e : {a, b}) { e->dispatcher(e, effSetSampleRate, 0, 0, nullptr, 44100.f); e->dispatcher(e, effSetBlockSize, 0, 512, nullptr, 0); e->dispatcher(e, effMainsChanged, 0, 1, nullptr, 0); }
    std::atomic<bool> quit{false};
    std::thread th(audio, std::vector<AEffect*>{a, b}, &quit);

    std::printf("== the host's main thread is busy for 8 s\n");
    for (int t = 0; t < 40 && !(jv_dbg_ready(a) && jv_dbg_ready(b)); t++) sleepMs(100);
    CHECK(jv_dbg_ready(a) && jv_dbg_ready(b), "both are up");
    sleepMs(500);
    const int n0 = g_sent;
    void* chunk = nullptr;
    const VstIntPtr len = a->dispatcher(a, effGetChunk, 0, 0, &chunk, 0);
    std::vector<char> copy((char*)chunk, (char*)chunk + len);
    a->dispatcher(a, effSetChunk, 0, len, copy.data(), 0);   // a project load: every value again
    jv_dbg_engine_set(b, "preset", "40");
    sleepMs(6500);
    const int sent = g_sent;
    CHECK(sent * kCopies < kQueue, "%d updates (%d while loading) x %d = %d messages, the queue holds %d", sent, n0, kCopies, sent * kCopies, kQueue);

    std::printf("== then every value arrives\n");
    int wrong = 0, waited = 0;
    for (;; waited++)
    {
        wrong = 0;
        for (int i = 0; i < kNumParams; i++)
        {
            const PSpec& s = g_pspecs[i];
            if (!(s.flags & (kTile | kPolled | kAnchor))) continue;
            if (std::fabs(g_host[i] - a->getParameter(a, i)) > 1e-4f) wrong++;
        }
        if (!wrong || waited >= 20) break;
        sleepMs(1000);
    }
    CHECK(!wrong, "after %d s more %d values are out of date", waited, wrong);

    std::printf("== a tap is answered at once, a patch change soon\n");
    const int next = idx("patch_next") >= 0 ? idx("patch_next") : idx("preset_next"), preset = idx("preset");
    if (next >= 0)
    {
        const int before = g_told[preset];
        a->setParameter(a, next, 1.0f);
        int ms = 0;
        while (g_told[preset] == before && ms < 2000) { sleepMs(5); ms += 5; }
        CHECK(ms < 300, "PATCH + : the host has the new patch number after %d ms", ms);
    }
    jv_dbg_engine_set(a, "preset", "90");
    sleepMs(1500);
    wrong = 0;
    for (int i = 0; i < kNumParams; i++) if ((g_pspecs[i].flags & kPolled) && std::fabs(g_host[i] - a->getParameter(a, i)) > 1e-4f) wrong++;
    CHECK(!wrong, "1.5 s after a patch change %d values are out of date", wrong);
    if (wrong)
        for (int k = 0; k < 6; k++, sleepMs(500))
            for (int i = 0; i < kNumParams; i++)
                if ((g_pspecs[i].flags & kPolled) && std::fabs(g_host[i] - a->getParameter(a, i)) > 1e-4f)
                {
                    char b[64] = {};
                    jv_dbg_engine(a, g_pspecs[i].key, b, sizeof b);
                    std::printf("       +%d ms: %s (flags %d) host %.4f plugin %.4f engine %s, told %d times\n", k * 500, g_pspecs[i].key, g_pspecs[i].flags, g_host[i].load(), a->getParameter(a, i), b, g_told[i].load());
                }

    quit = true;
    th.join();
    for (AEffect* e : {a, b}) { e->dispatcher(e, effMainsChanged, 0, 0, nullptr, 0); e->dispatcher(e, effClose, 0, 0, nullptr, 0); }
    std::printf(g_fail ? "%d FAILED\n" : "OK\n", g_fail);
    return g_fail ? 1 : 0;
}
