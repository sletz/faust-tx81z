// The 8-voice engine of bench/bench.cpp compiled to wasm with clang (no libc):
// 8 instances of the Faust C++ voice (bench/generated/TAG.voice.cpp), mixed,
// then the output stage, with the parameters of bench/generated/programs.h.
// Driven by cpp-engine.mjs; the minimal headers it needs are in inc/.
#define FAUSTFLOAT float
struct Meta { void declare(const char*, const char*) {} };
struct UI {
    const char* labels[128]; float* zones[128]; int n = 0;
    void add(const char* l, float* z) { labels[n] = l; zones[n++] = z; }
    void openVerticalBox(const char*) {} void openHorizontalBox(const char*) {} void openTabBox(const char*) {}
    void closeBox() {} void declare(float*, const char*, const char*) {}
    void addButton(const char* l, float* z) { add(l, z); } void addCheckButton(const char* l, float* z) { add(l, z); }
    void addHorizontalSlider(const char* l, float* z, float, float, float, float) { add(l, z); }
    void addVerticalSlider(const char* l, float* z, float, float, float, float) { add(l, z); }
    void addNumEntry(const char* l, float* z, float, float, float, float) { add(l, z); }
    void addHorizontalBargraph(const char* l, float* z, float, float) { add(l, z); }
    void addVerticalBargraph(const char* l, float* z, float, float) { add(l, z); }
};
struct dsp { virtual ~dsp() {} };
static char heap[1 << 20]; static unsigned long heapTop = 0;
void* operator new(unsigned long n) { void* p = heap + heapTop; heapTop += (n + 15) & ~15ul; return p; }
void operator delete(void*) noexcept {} void operator delete(void*, unsigned long) noexcept {}
extern "C" void* memset(void* d, int c, unsigned long n) { auto p = (unsigned char*)d; while (n--) *p++ = (unsigned char)c; return d; }
extern "C" void* memcpy(void* d, const void* s, unsigned long n) { auto p = (unsigned char*)d; auto q = (const unsigned char*)s; while (n--) *p++ = *q++; return d; }
extern "C" void __cxa_pure_virtual() {}
#include <cmath>
#define STR2(x) #x
#define STR(x) STR2(x)
#include STR(GEN/TAG.voice.cpp)
#include STR(GEN/TAG.effect.cpp)
#include STR(GEN/programs.h)
static bool same(const char* a, const char* b) { while (*a && *a == *b) { ++a; ++b; } return *a == *b; }
static void set(UI& ui, const char* label, float v) { for (int i = 0; i < ui.n; ++i) if (same(ui.labels[i], label)) *ui.zones[i] = v; }
constexpr int maxBlock = 512;
static TxVoice voices[8]; static UI voiceUI[8]; static TxEffect effect; static UI effectUI;
static float vout[2][maxBlock], mix[2][maxBlock], out[2][maxBlock];
static bool on[8];
extern "C" {
__attribute__((export_name("setup"))) void setup(int program, int rate) {
    for (int v = 0; v < 8; ++v) { voices[v].init(rate); voiceUI[v].n = 0; voices[v].buildUserInterface(&voiceUI[v]); on[v] = false; }
    effect.init(rate); effectUI.n = 0; effect.buildUserInterface(&effectUI);
    for (auto& p : programs[program - 1]) {
        if (same(p.id, "volumeIn")) set(effectUI, p.label, p.value);
        else for (int v = 0; v < 8; ++v) set(voiceUI[v], p.label, p.value);
    }
}
__attribute__((export_name("keyOn"))) void keyOn(int v, int note, int vel) {
    set(voiceUI[v], "key", note); set(voiceUI[v], "gain", vel / 127.f); set(voiceUI[v], "gate", 1); on[v] = true;
}
__attribute__((export_name("render"))) double render(int frames) {
    float* vo[2] = { vout[0], vout[1] }; float* mi[2] = { mix[0], mix[1] }; float* ou[2] = { out[0], out[1] };
    for (int i = 0; i < frames; ++i) mix[0][i] = mix[1][i] = 0;
    for (int v = 0; v < 8; ++v) {
        if (!on[v]) continue;
        voices[v].compute(frames, nullptr, vo);
        for (int i = 0; i < frames; ++i) { mix[0][i] += vout[0][i]; mix[1][i] += vout[1][i]; }
    }
    effect.compute(frames, mi, ou);
    double s = 0; for (int i = 0; i < frames; ++i) s += double(out[0][i]) * out[0][i];
    return s;
}
}
