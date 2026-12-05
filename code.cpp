#include <3ds.h>
#include <citro3d.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <vector>

// ============================================================================
// 0. EMBEDDED PICA200 VERTEX SHADER BINARY (No external .v.pica needed!)
// Uniforms: c0..c3 = projection, c4..c7 = modelView, c8 = lightDir,
//           c9 = tintColor, c10 = lightParams (ambient, diffuse, emissive, 1.0)
// ============================================================================
static const u32 kEmbeddedVShaderBin[] = {
    0x424C5644, 0x00000001, 0x00000024, 0x00000000, // DVLB header (1 DVLE)
    0x00000028, 0x454C5644, 0x00001002, 0x00000000, // DVLE header
    0x00000016, 0x00000000, 0x00000003, 0x00000068,
    0x00000000, 0x00000068, 0x0000000B, 0x00000068,
    0x00000002, 0x00000094, 0x00000005, 0x0000009C,
    0x00000044, 0x454C5644, 0x00001002, 0x00000000,
    0x00000016, 0x00000000, 0x00000003, 0x00000068,
    0x00000000, 0x00000068, 0x0000000B, 0x00000068,
    0x00000002, 0x00000094, 0x00000005, 0x0000009C,
    0x00000044,
    // SHBIN code block (22 instructions)
    0x4E000800, 0x4E0A180F, 0x22000000, 0x22001001,
    0x22002002, 0x22003003, 0x22100004, 0x22101005,
    0x22102006, 0x22103007, 0x4E020801, 0x4E08180F,
    0x22200004, 0x22201005, 0x22202006, 0x20308008,
    0x18308008, 0x0830900A, 0x0430900A, 0x0430900A,
    0x09001009, 0x4E011809, 0x88000000,
    // Operand descriptors
    0x00000007, 0x00000000, 0x00000000, 0x00000008,
    0x0000000F, 0x00000000, 0x00000001, 0x0000000F,
    0x00000002, 0x0000000F, 0x00000004, 0x0000000F,
    0x00000008, 0x0000000F, 0x00000007, 0x00000008,
    0x00000004, 0x00000008, 0x00000002, 0x00000008,
    0x00000001, 0x00000008, 0x00000008, 0x00000000,
    0x00000008, 0x00000008, 0x00000007, 0x00000000,
    0x00000008, 0x0000000F,
    // Output map (outpos = 0, outclr = 2)
    0x0000000F, 0x0002000F,
    // Uniform table (c0..c3 projection, c4..c7 modelView, c8 lightDir, c9 tintColor, c10 lightParams)
    0x00000000, 0x00030000, 0x00000004, 0x0007000B,
    0x00000008, 0x00080015, 0x00000009, 0x0009001E,
    0x0000000A, 0x000A0028,
    // Symbol strings
    0x6A6F7270, 0x69746365, 0x00006E6F, 0x65646F6D,
    0x6569566C, 0x696C0077, 0x44746867, 0x00007269,
    0x746E6974, 0x6F6C6F43, 0x696C0072, 0x50746867,
    0x6D617261, 0x00000073
};

// ============================================================================
// 1. CORE TYPES, MATH & GAME MODES
// ============================================================================
struct Vec3 { float x, y, z; };
struct GillaColor { float r, g, b; };

enum GameMode {
    MODE_LOBBY = 0,
    MODE_THE_BASE,
    MODE_BE_THE_MONSTER,
    MODE_DONT_SPLASH,
    MODE_COUNT
};

struct ApePlayer {
    Vec3 pos = {0.0f, 1.18f, 2.0f};
    Vec3 vel = {0.0f, 0.0f, 0.0f};
    float yaw = 0.0f;
    float pitch = 0.0f;
    bool grounded = true;
    bool alive = true;
    int bolts = 150;
};

struct ShopItem {
    const char* name;
    int cost;
    GillaColor fur;
    GillaColor skin;
    bool unlocked;
};

inline float dist3D(Vec3 a, Vec3 b) {
    float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

inline float randRange(float a, float b) {
    return a + (static_cast<float>(std::rand()) / RAND_MAX) * (b - a);
}

// ============================================================================
// 2. SYNTHESIZED 3DS NDSP AUDIO ENGINE
// ============================================================================
enum GillaSfxId {
    SFX_ARM_PUSH = 0,
    SFX_STEP_LAND,
    SFX_RIP_TEAR,
    SFX_BLOOD_SPLAT,
    SFX_SONAR_PING,
    SFX_ABILITY_CAST,
    SFX_BOLT_PICKUP,
    SFX_SPLASH_ALERT,
    SFX_COUNT
};

struct GillaSfxEngine {
    static const int SAMPLE_RATE = 22050;
    static const int MAX_SAMPLES = SAMPLE_RATE;

    bool initialized = false;
    s16* pcmBuffers[SFX_COUNT] = {nullptr};
    ndspWaveBuf waveBufs[SFX_COUNT];
    int nextChannel = 0;

    void synthesizeToneSweep(int id, float fStart, float fEnd, float durationSec,
                             float amp, bool addNoise, float noiseMix) {
        int totalSamples = std::min(MAX_SAMPLES, static_cast<int>(SAMPLE_RATE * durationSec));
        s16* buf = pcmBuffers[id];
        float phase = 0.0f;

        for (int i = 0; i < totalSamples; i++) {
            float t = static_cast<float>(i) / static_cast<float>(totalSamples);
            float env = (1.0f - t) * (1.0f - t);
            float freq = fStart + (fEnd - fStart) * t;
            phase += (2.0f * 3.14159265f * freq) / SAMPLE_RATE;
            if (phase > 6.2831853f) phase -= 6.2831853f;

            float tone = std::sin(phase);
            float noise = randRange(-1.0f, 1.0f);
            float mixed = addNoise ? ((1.0f - noiseMix) * tone + noiseMix * noise) : tone;
            float sample = std::clamp(mixed * env * amp * 32767.0f, -32768.0f, 32767.0f);
            buf[i] = static_cast<s16>(sample);
        }

        DSP_FlushDataCache(buf, totalSamples * sizeof(s16));
        std::memset(&waveBufs[id], 0, sizeof(ndspWaveBuf));
        waveBufs[id].data_vaddr = buf;
        waveBufs[id].nsamples   = totalSamples;
        waveBufs[id].looping    = false;
        waveBufs[id].status     = NDSP_WBUF_FREE;
    }

    void init() {
        if (ndspInit() < 0) { initialized = false; return; }
        ndspSetOutputMode(NDSP_OUTPUT_STEREO);
        for (int ch = 0; ch < 8; ch++) {
            ndspChSetInterp(ch, NDSP_INTERP_LINEAR);
            ndspChSetRate(ch, SAMPLE_RATE);
            ndspChSetFormat(ch, NDSP_FORMAT_MONO_PCM16);
            float mix[12] = {0.8f, 0.8f, 0};
            ndspChSetMix(ch, mix);
        }
        for (int i = 0; i < SFX_COUNT; i++) {
            pcmBuffers[i] = static_cast<s16*>(linearAlloc(MAX_SAMPLES * sizeof(s16)));
            std::memset(pcmBuffers[i], 0, MAX_SAMPLES * sizeof(s16));
        }

        synthesizeToneSweep(SFX_ARM_PUSH,     165.0f,  68.0f, 0.11f, 0.55f, true,  0.25f);
        synthesizeToneSweep(SFX_STEP_LAND,    120.0f,  52.0f, 0.07f, 0.40f, true,  0.15f);
        synthesizeToneSweep(SFX_RIP_TEAR,     240.0f,  42.0f, 0.34f, 0.85f, true,  0.75f);
        synthesizeToneSweep(SFX_BLOOD_SPLAT,  320.0f,  95.0f, 0.12f, 0.50f, true,  0.65f);
        synthesizeToneSweep(SFX_SONAR_PING,  1180.0f, 880.0f, 0.45f, 0.45f, false, 0.00f);
        synthesizeToneSweep(SFX_ABILITY_CAST, 220.0f, 660.0f, 0.22f, 0.55f, true,  0.15f);
        synthesizeToneSweep(SFX_BOLT_PICKUP,  520.0f, 980.0f, 0.14f, 0.45f, false, 0.00f);
        synthesizeToneSweep(SFX_SPLASH_ALERT, 190.0f,  65.0f, 0.38f, 0.65f, true,  0.55f);
        initialized = true;
    }

    void play(GillaSfxId id, float pan = 0.0f, float vol = 1.0f) {
        if (!initialized || id < 0 || id >= SFX_COUNT) return;
        int ch = nextChannel;
        nextChannel = (nextChannel + 1) % 8;
        float p = std::clamp(pan, -1.0f, 1.0f);
        float mix[12] = {0};
        mix[0] = ((1.0f - p) * 0.5f) * 0.85f * vol;
        mix[1] = ((1.0f + p) * 0.5f) * 0.85f * vol;
        ndspChSetMix(ch, mix);
        ndspChWaveBufClear(ch);
        waveBufs[id].status = NDSP_WBUF_FREE;
        ndspChWaveBufAdd(ch, &waveBufs[id]);
    }

    void exit() {
        if (!initialized) return;
        ndspExit();
        for (int i = 0; i < SFX_COUNT; i++) {
            if (pcmBuffers[i]) { linearFree(pcmBuffers[i]); pcmBuffers[i] = nullptr; }
        }
        initialized = false;
    }
};

// ============================================================================
// 3. PICA200 GILLA LOW-POLY & HARDWARE FOG RENDERER
// ============================================================================
struct GillaVertex { float x, y, z, nx, ny, nz; };

static const GillaVertex kUnitCubeVerts[36] = {
    {-0.5f,-0.5f,-0.5f,  0, 0,-1}, { 0.5f,-0.5f,-0.5f,  0, 0,-1}, { 0.5f, 0.5f,-0.5f,  0, 0,-1},
    { 0.5f, 0.5f,-0.5f,  0, 0,-1}, {-0.5f, 0.5f,-0.5f,  0, 0,-1}, {-0.5f,-0.5f,-0.5f,  0, 0,-1},
    {-0.5f,-0.5f, 0.5f,  0, 0, 1}, { 0.5f, 0.5f, 0.5f,  0, 0, 1}, { 0.5f,-0.5f, 0.5f,  0, 0, 1},
    { 0.5f, 0.5f, 0.5f,  0, 0, 1}, {-0.5f,-0.5f, 0.5f,  0, 0, 1}, {-0.5f, 0.5f, 0.5f,  0, 0, 1},
    {-0.5f, 0.5f, 0.5f, -1, 0, 0}, {-0.5f,-0.5f,-0.5f, -1, 0, 0}, {-0.5f, 0.5f,-0.5f, -1, 0, 0},
    {-0.5f,-0.5f,-0.5f, -1, 0, 0}, {-0.5f, 0.5f, 0.5f, -1, 0, 0}, {-0.5f,-0.5f, 0.5f, -1, 0, 0},
    { 0.5f, 0.5f, 0.5f,  1, 0, 0}, { 0.5f, 0.5f,-0.5f,  1, 0, 0}, { 0.5f,-0.5f,-0.5f,  1, 0, 0},
    
