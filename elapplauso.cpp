/*
 * El Applauso v7 - Multi-Clapper Percussion Synthesizer
 * Expert Sleepers Disting NT
 *
 * v7 Fixes:
 *   1. APPLAUSE MODE: Fixed timer reset bug - now actually works
 *   2. TIMING: Truly random, not a pattern
 *   3. VELOCITY: Much wider range (0.25-1.4) for audible difference
 *   4. ALL VARIATION: Increased ranges for audible effect
 *   5. HUMANIZE: Independent per-clapper jitter (works at spread=0)
 */

#include <math.h>
#include <string.h>
#include <new>
#include <distingnt/api.h>

#ifndef ARRAY_SIZE
#define ARRAY_SIZE(x) (sizeof(x) / sizeof((x)[0]))
#endif

static constexpr float PI = 3.14159265358979323846f;
static constexpr float TWO_PI = 6.28318530717958647692f;

static inline float clampf(float x, float lo, float hi) {
    return x < lo ? lo : (x > hi ? hi : x);
}

static inline float lerpf(float a, float b, float t) {
    return a + t * (b - a);
}

static inline float fastTanh(float x) {
    if (x < -3.0f) return -1.0f;
    if (x > 3.0f) return 1.0f;
    float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

// ============================================================================
// Fast Random
// ============================================================================

class FastRandom {
public:
    FastRandom(uint32_t s = 12345) : seed(s) {}
    void setSeed(uint32_t s) { seed = s; }

    float unipolar() {
        seed = seed * 1103515245 + 12345;
        return (float)(seed >> 8) / 16777216.0f;
    }

    float bipolar() { return unipolar() * 2.0f - 1.0f; }

    float gaussian() {
        return (unipolar() + unipolar() + unipolar() - 1.5f) * 0.667f;
    }

    uint32_t raw() {
        seed = seed * 1103515245 + 12345;
        return seed;
    }

private:
    uint32_t seed;
};

// ============================================================================
// Filters
// ============================================================================

class OnePole {
public:
    void setSampleRate(float sr) { sampleRate = sr; }
    void setFreq(float freq) {
        freq = clampf(freq, 20.0f, sampleRate * 0.49f);
        coef = expf(-TWO_PI * freq / sampleRate);
    }
    float processLP(float x) { return state = x * (1.0f - coef) + state * coef; }
    float processHP(float x) { return x - processLP(x); }
    void reset() { state = 0.0f; }
private:
    float sampleRate = 48000.0f, state = 0.0f, coef = 0.0f;
};

class SVFilter {
public:
    void setSampleRate(float sr) { sampleRate = sr; }
    void setParams(float freq, float q) {
        freq = clampf(freq, 20.0f, sampleRate * 0.45f);
        q = clampf(q, 0.5f, 20.0f);
        g = tanf(PI * freq / sampleRate);
        k = 1.0f / q;
    }
    float processBP(float x) {
        float hp = (x - (k + g) * s1 - s2) / (1.0f + k * g + g * g);
        float bp = g * hp + s1;
        float lp = g * bp + s2;
        s1 = g * hp + bp; s2 = g * bp + lp;
        return bp;
    }
    float processLP(float x) {
        float hp = (x - (k + g) * s1 - s2) / (1.0f + k * g + g * g);
        float bp = g * hp + s1;
        float lp = g * bp + s2;
        s1 = g * hp + bp; s2 = g * bp + lp;
        return lp;
    }
    void reset() { s1 = s2 = 0.0f; }
private:
    float sampleRate = 48000.0f, g = 0.0f, k = 0.0f, s1 = 0.0f, s2 = 0.0f;
};

class DCBlocker {
public:
    float process(float x) {
        float y = x - xm1 + 0.995f * ym1;
        xm1 = x; ym1 = y;
        return y;
    }
    void reset() { xm1 = ym1 = 0.0f; }
private:
    float xm1 = 0.0f, ym1 = 0.0f;
};

// ============================================================================
// Reverb Components
// ============================================================================

class AllpassDelay {
public:
    void init(float* buf, int size, float coef) { buffer = buf; bufSize = size; g = coef; idx = 0; }
    float process(float x) {
        float delayed = buffer[idx];
        float temp = x + delayed * g;
        buffer[idx] = temp;
        idx = (idx + 1) % bufSize;
        return delayed - temp * g;
    }
    void reset() { if (buffer) memset(buffer, 0, bufSize * sizeof(float)); idx = 0; }
private:
    float* buffer = nullptr;
    int bufSize = 0, idx = 0;
    float g = 0.5f;
};

class CombFilter {
public:
    void init(float* buf, int size) { buffer = buf; bufSize = size; idx = 0; }
    void setFeedback(float fb) { feedback = fb; }
    void setDamping(float d) { damp = d; }
    float process(float x) {
        float delayed = buffer[idx];
        filterState = delayed * (1.0f - damp) + filterState * damp;
        buffer[idx] = x + filterState * feedback;
        idx = (idx + 1) % bufSize;
        return delayed;
    }
    void reset() { if (buffer) memset(buffer, 0, bufSize * sizeof(float)); filterState = 0; idx = 0; }
private:
    float* buffer = nullptr;
    int bufSize = 0, idx = 0;
    float feedback = 0.8f, damp = 0.3f, filterState = 0.0f;
};

// ============================================================================
// CLAPPER PERSONALITY
// ============================================================================

struct ClapperPersonality {
    float pitchMult;
    float excitation;
    float brightness;
    float decayMult;
    float predelaySec;
    float pan;
    float velocity;
    bool muted;
    float tone, body, noise;
};

// ============================================================================
// SYNTHESIS MODELS
// ============================================================================

class HelmholtzClap {
public:
    void setSampleRate(float sr) { sampleRate = sr; bpf.setSampleRate(sr); lpf.setSampleRate(sr); }

    void trigger(float pitchMult, float decay, float excitation, float brightness, uint32_t seed) {
        active = true;
        samplePos = 0;
        rngState = seed;

        float baseFreq = 700.0f * pitchMult * (1.0f + (1.0f - decay) * 0.3f) * brightness;
        float q = 1.8f + (1.0f - excitation) * 2.5f;
        bpf.setParams(clampf(baseFreq, 200.0f, 4000.0f), clampf(q, 1.2f, 5.0f));
        lpf.setParams(clampf(3000.0f + excitation * 6000.0f + brightness * 2000.0f, 2000.0f, 12000.0f), 0.7f);

        attackSamples = (int)(sampleRate * (0.0002f + (1.0f - excitation) * 0.001f));
        decaySamples = (int)(sampleRate * (0.015f + decay * 0.070f));
        totalSamples = attackSamples + decaySamples;
        amplitude = 0.6f + excitation * 0.3f;
        this->excitation = excitation;
        bpf.reset(); lpf.reset();
    }

    float process() {
        if (!active) return 0.0f;
        rngState = rngState * 1103515245 + 12345;
        float noise = (float)(int32_t)rngState / 2147483648.0f;
        float env = (samplePos < attackSamples) 
            ? (float)samplePos / (float)attackSamples
            : expf(-(float)(samplePos - attackSamples) / (float)decaySamples * (3.0f + excitation * 2.0f));
        float body = bpf.processBP(noise) * (1.0f - excitation * 0.4f);
        float crack = noise * excitation * env * env * 0.4f;
        if (++samplePos > totalSamples) active = false;
        return lpf.processLP(body + crack) * env * amplitude;
    }

    bool isActive() const { return active; }
    void reset() { active = false; }

private:
    float sampleRate = 48000.0f;
    bool active = false;
    int samplePos = 0, attackSamples = 10, decaySamples = 1000, totalSamples = 1010;
    float amplitude = 1.0f, excitation = 0.5f;
    uint32_t rngState = 12345;
    SVFilter bpf, lpf;
};

class Clap808 {
public:
    void setSampleRate(float sr) { sampleRate = sr; bp.setSampleRate(sr); lp.setSampleRate(sr); hp.setSampleRate(sr); }

    void trigger(float pitchMult, float decay, float tone, float body, float noise, uint32_t seed) {
        active = true;
        samplePos = 0;
        this->decay = decay;
        rngState = seed;

        bp.setParams(clampf((950.0f + tone * 750.0f) * pitchMult, 600.0f, 2800.0f), 3.8f - body * 1.6f);
        hp.setFreq(clampf(2600.0f + tone * 2600.0f, 800.0f, 9000.0f));
        lp.setParams(clampf(5200.0f + tone * 5200.0f + body * 1200.0f, 2500.0f, 12000.0f), 0.7f);

        tapStart[0] = 0;
        tapStart[1] = (int)(sampleRate * 0.0085f);
        tapStart[2] = (int)(sampleRate * 0.0170f);
        tapStart[3] = (int)(sampleRate * 0.0255f);
        tapDecay = (int)(sampleRate * 0.0065f);
        tailStart = (int)(sampleRate * 0.028f);
        tailDecaySamples = (int)(sampleRate * (0.020f + decay * 0.060f));
        totalSamples = tailStart + tailDecaySamples;

        noiseMix = 0.08f + noise * 0.27f;
        crackMix = 0.20f + tone * 0.22f;
        bodyMix = 0.85f + body * 0.25f;
        tailGain = 0.34f + body * 0.10f;
        bp.reset(); lp.reset(); hp.reset();
    }

    float process() {
        if (!active) return 0.0f;
        rngState = rngState * 1103515245 + 12345;
        float n = (float)(int32_t)rngState / 2147483648.0f;
        float sig = bp.processBP(n) * bodyMix + hp.processHP(n) * crackMix + n * noiseMix;
        sig = lp.processLP(sig);

        float env = 0.0f;
        for (int k = 0; k < 4; k++) {
            int nextStart = (k < 3) ? tapStart[k + 1] : tailStart;
            if (samplePos >= tapStart[k] && samplePos < nextStart)
                env += expf(-(float)(samplePos - tapStart[k]) / (float)tapDecay) * tapGain[k];
        }
        if (samplePos >= tailStart) {
            float t = (float)(samplePos - tailStart) / (float)tailDecaySamples;
            env += expf(-t * (2.4f + (1.0f - decay) * 2.2f)) * tailGain;
        }
        if (++samplePos > totalSamples) active = false;
        return sig * env * 0.95f;
    }

    bool isActive() const { return active; }
    void reset() { active = false; }

private:
    float sampleRate = 48000.0f;
    bool active = false;
    int samplePos = 0;
    int tapStart[4] = {}, tapDecay = 300, tailStart = 0, tailDecaySamples = 2000, totalSamples = 4000;
    float tapGain[4] = {1.0f, 0.88f, 0.76f, 0.62f};
    float decay = 0.5f, noiseMix = 0.25f, crackMix = 0.30f, bodyMix = 1.0f, tailGain = 0.4f;
    uint32_t rngState = 12345;
    SVFilter bp, lp;
    OnePole hp;
};

class Clap909 {
public:
    void setSampleRate(float sr) {
        sampleRate = sr;
        bp.setSampleRate(sr); lp.setSampleRate(sr);
        hp.setSampleRate(sr); clickHP.setSampleRate(sr);
        clickHP.setFreq(2500.0f);
    }

    void trigger(float pitchMult, float decay, float tone, float body, float noise, uint32_t seed) {
        active = true;
        samplePos = 0;
        this->decay = decay;
        rngState = seed;

        bp.setParams(clampf((820.0f + tone * 620.0f) * pitchMult, 450.0f, 2400.0f), 2.6f - body * 1.0f);
        hp.setFreq(clampf(2200.0f + tone * 2400.0f, 700.0f, 9000.0f));
        lp.setParams(clampf(5200.0f + tone * 6200.0f + body * 1800.0f, 2500.0f, 12000.0f), 0.7f);

        tapStart[0] = 0;
        tapStart[1] = (int)(sampleRate * 0.0140f);
        tapStart[2] = (int)(sampleRate * 0.0290f);
        tapDecay = (int)(sampleRate * 0.0105f);
        tailStart = (int)(sampleRate * 0.035f);
        tailDecaySamples = (int)(sampleRate * (0.025f + decay * 0.075f + body * 0.020f));
        totalSamples = tailStart + tailDecaySamples;

        noiseMix = 0.06f + noise * 0.22f;
        crackMix = 0.20f + tone * 0.24f;
        bodyMix = 0.95f + body * 0.35f;
        tailGain = 0.40f + body * 0.16f;
        clickGain = 0.10f + tone * 0.10f;
        crunch = 0.10f + body * 0.20f;
        bp.reset(); lp.reset(); hp.reset(); clickHP.reset();
    }

    float process() {
        if (!active) return 0.0f;
        rngState = rngState * 1103515245 + 12345;
        float n = (float)(int32_t)rngState / 2147483648.0f;

        float click = 0.0f;
        int clickLen = (int)(sampleRate * 0.0035f);
        if (samplePos < clickLen) {
            float e = 1.0f - (float)samplePos / clickLen;
            click = clickHP.processHP(n) * e * e * clickGain;
        }

        float sig = bp.processBP(n) * bodyMix + hp.processHP(n) * crackMix + n * noiseMix + click;
        sig = lp.processLP(sig);

        float env = 0.0f;
        for (int k = 0; k < 3; k++) {
            int nextStart = (k < 2) ? tapStart[k + 1] : tailStart;
            if (samplePos >= tapStart[k] && samplePos < nextStart) {
                int pos = samplePos - tapStart[k];
                float a = clampf((float)pos / (tapDecay * 0.18f), 0.0f, 1.0f);
                env += a * expf(-(float)pos / (float)tapDecay) * tapGain[k];
            }
        }
        if (samplePos >= tailStart) {
            float t = (float)(samplePos - tailStart) / (float)tailDecaySamples;
            env += expf(-t * (2.0f + (1.0f - decay) * 2.4f)) * tailGain;
        }

        float out = sig * env;
        out = lerpf(out, fastTanh(out * 1.6f), crunch);
        if (++samplePos > totalSamples) active = false;
        return out;
    }

    bool isActive() const { return active; }
    void reset() { active = false; }

private:
    float sampleRate = 48000.0f;
    bool active = false;
    int samplePos = 0;
    int tapStart[3] = {}, tapDecay = 500, tailStart = 0, tailDecaySamples = 3000, totalSamples = 6000;
    float tapGain[3] = {1.0f, 0.92f, 0.78f};
    float decay = 0.5f, noiseMix = 0.25f, crackMix = 0.28f, bodyMix = 1.0f;
    float tailGain = 0.5f, clickGain = 0.15f, crunch = 0.2f;
    uint32_t rngState = 12345;
    SVFilter bp, lp;
    OnePole hp, clickHP;
};

// ============================================================================
// UNIFIED CLAPPER
// ============================================================================

class Clapper {
public:
    void setSampleRate(float sr) {
        sampleRate = sr;
        helmholtz.setSampleRate(sr);
        clap808.setSampleRate(sr);
        clap909.setSampleRate(sr);
        distLPF.setSampleRate(sr);
    }

    void trigger(int model, float basePitch, float decay, const ClapperPersonality& p, uint32_t seed) {
        if (p.muted) { active = false; return; }
        
        this->model = model;
        this->velocity = p.velocity;
        this->pan = p.pan;
        active = true;

        predelaySamples = (int)(sampleRate * p.predelaySec);
        predelayCounter = 0;

        distLPF.setFreq(clampf(12000.0f - p.predelaySec * 35000.0f, 2500.0f, 12000.0f));
        distLPF.reset();

        float pitch = basePitch * p.pitchMult;
        float dec = clampf(decay * p.decayMult, 0.0f, 1.0f);

        switch (model) {
            case 0: helmholtz.trigger(pitch, dec, p.excitation, p.brightness, seed); break;
            case 1: clap808.trigger(pitch, dec, p.tone, p.body, p.noise, seed); break;
            case 2: clap909.trigger(pitch, dec, p.tone, p.body, p.noise, seed); break;
        }
    }

    float process() {
        if (!active) return 0.0f;
        if (predelayCounter < predelaySamples) { predelayCounter++; return 0.0f; }

        float out = 0.0f;
        switch (model) {
            case 0: out = helmholtz.process(); if (!helmholtz.isActive()) active = false; break;
            case 1: out = clap808.process();   if (!clap808.isActive())   active = false; break;
            case 2: out = clap909.process();   if (!clap909.isActive())   active = false; break;
        }
        return distLPF.processLP(out) * velocity;
    }

    bool isActive() const { return active; }
    float getPan() const { return pan; }
    void reset() { active = false; helmholtz.reset(); clap808.reset(); clap909.reset(); }

private:
    float sampleRate = 48000.0f;
    int model = 0;
    bool active = false;
    float velocity = 1.0f, pan = 0.0f;
    int predelaySamples = 0, predelayCounter = 0;
    HelmholtzClap helmholtz;
    Clap808 clap808;
    Clap909 clap909;
    OnePole distLPF;
};

// ============================================================================
// CROWD ENGINE
// ============================================================================

static constexpr int MAX_CLAPPERS = 8;

enum WindowShape { kWindowOff = 0, kWindowHamming, kWindowUpRamp, kWindowTriangle, kWindowExpDown, kWindowSquare };

static float calcWindow(int shape, float pos) {
    switch (shape) {
        case kWindowHamming:  return 0.54f - 0.46f * cosf(PI * pos);
        case kWindowUpRamp:   return pos;
        case kWindowTriangle: return 1.0f - fabsf(2.0f * pos - 1.0f);
        case kWindowExpDown:  return expf(-3.0f * pos);
        default: return 1.0f;
    }
}

struct VariationParams {
    int velocity, mute, pitch, decay, intensity, humanize;
};

class CrowdEngine {
public:
    void setSampleRate(float sr) {
        sampleRate = sr;
        for (int i = 0; i < MAX_CLAPPERS; i++) clappers[i].setSampleRate(sr);
    }

    void enableApplause(bool enable) {
        if (enable && !applauseMode) {
            applauseMode = true;
            applauseTimer = 0;
            applauseInterval = (int)(sampleRate * 0.05f);
        } else if (!enable && applauseMode) {
            applauseMode = false;
        }
    }
    
    void setApplauseParams(int model, float spread, const VariationParams& var,
                           float decay, float handStyle, float tone, float body, float noise,
                           int windowShape, float pitchMod) {
        aModel = model; aSpread = spread; aVar = var; aDecay = decay;
        aHandStyle = handStyle; aTone = tone; aBody = body; aNoise = noise;
        aWindow = windowShape; aPitch = pitchMod;
    }

    void trigger(int model, int amount, float spread, const VariationParams& var,
                 float decay, float handStyle, float tone, float body, float noise,
                 int windowShape, float pitchMod, uint32_t seed) {

        masterRng.setSeed(seed);

        for (int i = 0; i < MAX_CLAPPERS; i++) {
            clappers[i].reset();
            windowAmps[i] = 1.0f;
        }

        amount = (int)clampf((float)amount, 1.0f, (float)MAX_CLAPPERS);
        float maxSpreadSec = spread * 0.300f;
        float humanizeMax = (float)var.humanize / 10.0f * 0.030f;
        float maxPan = clampf(spread * 0.9f + 0.1f, 0.1f, 0.95f);

        // Generate RANDOM timing (not a pattern!)
        float timings[MAX_CLAPPERS];
        timings[0] = 0.0f;
        for (int i = 1; i < amount; i++) {
            timings[i] = masterRng.unipolar() * maxSpreadSec + masterRng.unipolar() * humanizeMax;
        }
        // Sort
        for (int i = 0; i < amount - 1; i++) {
            for (int j = i + 1; j < amount; j++) {
                if (timings[j] < timings[i]) {
                    float tmp = timings[i]; timings[i] = timings[j]; timings[j] = tmp;
                }
            }
        }

        for (int n = 0; n < amount; n++) {
            uint32_t clapperSeed = seed ^ (n * 2654435761u);
            FastRandom rng(clapperSeed);
            
            ClapperPersonality p;
            p.predelaySec = timings[n];
            
            // VELOCITY - wide range
            float velAmt = (float)var.velocity / 10.0f;
            p.velocity = clampf(0.7f + rng.unipolar() * 0.3f + rng.gaussian() * 0.5f * velAmt, 0.25f, 1.4f);
            
            // MUTE
            p.muted = (var.mute > 0 && n > 0) ? (rng.unipolar() < (float)var.mute * 0.025f) : false;
            
            // PITCH - wide range
            float pitchAmt = (float)var.pitch / 10.0f;
            p.pitchMult = clampf(0.85f + rng.unipolar() * 0.30f + rng.gaussian() * 0.35f * pitchAmt, 0.5f, 1.6f);
            
            // DECAY
            float decayAmt = (float)var.decay / 10.0f;
            p.decayMult = clampf(0.8f + rng.unipolar() * 0.4f + rng.gaussian() * 0.5f * decayAmt, 0.3f, 2.0f);
            
            // EXCITATION
            float excitAmt = (float)var.decay / 10.0f;
            p.excitation = clampf(handStyle + rng.gaussian() * 0.15f + rng.gaussian() * 0.35f * excitAmt, 0.0f, 1.0f);
            p.brightness = clampf(1.0f + rng.gaussian() * 0.15f + rng.gaussian() * 0.25f * excitAmt, 0.6f, 1.5f);
            
            // INTENSITY
            float intAmt = (float)var.intensity / 10.0f;
            p.tone  = clampf(tone  + rng.gaussian() * 0.1f + rng.gaussian() * 0.4f * intAmt, 0.0f, 1.0f);
            p.body  = clampf(body  + rng.gaussian() * 0.1f + rng.gaussian() * 0.4f * intAmt, 0.0f, 1.0f);
            p.noise = clampf(noise + rng.gaussian() * 0.08f + rng.gaussian() * 0.3f * intAmt, 0.0f, 1.0f);
            
            // PAN
            p.pan = clampf(rng.bipolar() * maxPan, -1.0f, 1.0f);
            
            clappers[n].trigger(model, pitchMod, decay, p, rng.raw());
            
            float crowdPos = (amount > 1) ? (float)n / (float)(amount - 1) : 0.0f;
            windowAmps[n] = (n == 0 || amount == 1) ? 1.0f : calcWindow(windowShape, crowdPos);
        }

        burstActive = true;
    }

    void process(float& outL, float& outR) {
        outL = outR = 0.0f;

        if (applauseMode) {
            applauseTimer++;
            if (applauseTimer >= applauseInterval) {
                applauseTimer = 0;
                applauseInterval = (int)(sampleRate * (0.06f + applauseRng.unipolar() * 0.12f));
                
                int slot = -1;
                for (int i = 0; i < MAX_CLAPPERS; i++) {
                    if (!clappers[i].isActive()) { slot = i; break; }
                }
                
                if (slot >= 0) {
                    uint32_t seed = applauseRng.raw();
                    FastRandom rng(seed);
                    
                    ClapperPersonality p;
                    p.predelaySec = rng.unipolar() * 0.02f;
                    p.velocity = 0.5f + rng.unipolar() * 0.6f;
                    p.muted = false;
                    p.pitchMult = 0.8f + rng.unipolar() * 0.4f;
                    p.decayMult = 0.7f + rng.unipolar() * 0.6f;
                    p.excitation = clampf(aHandStyle + rng.gaussian() * 0.25f, 0.0f, 1.0f);
                    p.brightness = 0.85f + rng.unipolar() * 0.3f;
                    p.tone = clampf(aTone + rng.gaussian() * 0.2f, 0.0f, 1.0f);
                    p.body = clampf(aBody + rng.gaussian() * 0.2f, 0.0f, 1.0f);
                    p.noise = clampf(aNoise + rng.gaussian() * 0.15f, 0.0f, 1.0f);
                    p.pan = rng.bipolar() * 0.85f;
                    
                    clappers[slot].trigger(aModel, aPitch, aDecay, p, seed);
                    windowAmps[slot] = 0.6f + rng.unipolar() * 0.4f;
                }
            }
        }

        int activeCount = 0;
        for (int i = 0; i < MAX_CLAPPERS; i++) {
            if (clappers[i].isActive()) {
                float s = clappers[i].process() * windowAmps[i];
                float pan = clappers[i].getPan();
                float panR = (pan + 1.0f) * 0.5f;
                outL += s * sqrtf(1.0f - panR);
                outR += s * sqrtf(panR);
                activeCount++;
            }
        }

        if (activeCount > 0) {
            float scale = 1.0f / sqrtf((float)activeCount * 0.4f + 0.6f);
            outL *= scale;
            outR *= scale;
        } else if (!applauseMode) {
            burstActive = false;
        }
    }

    bool isActive() const { return burstActive || applauseMode; }
    bool isApplauseMode() const { return applauseMode; }
    int getActiveCount() const {
        int c = 0;
        for (int i = 0; i < MAX_CLAPPERS; i++) if (clappers[i].isActive()) c++;
        return c;
    }

    void reset() {
        for (int i = 0; i < MAX_CLAPPERS; i++) clappers[i].reset();
        burstActive = false;
        applauseMode = false;
    }

private:
    float sampleRate = 48000.0f;
    FastRandom masterRng;
    FastRandom applauseRng{98765};
    Clapper clappers[MAX_CLAPPERS];
    float windowAmps[MAX_CLAPPERS] = {};
    bool burstActive = false;
    
    bool applauseMode = false;
    int applauseTimer = 0;
    int applauseInterval = 4800;
    int aModel = 0;
    float aSpread = 0, aDecay = 0.5f, aHandStyle = 0.7f;
    float aTone = 0.5f, aBody = 0.5f, aNoise = 0.5f, aPitch = 1.0f;
    VariationParams aVar = {};
    int aWindow = 0;
};

// ============================================================================
// SCHROEDER REVERB
// ============================================================================

class SchroederReverb {
public:
    void setSampleRate(float sr) {
        sampleRate = sr;
        combLen[0] = (int)(sr * 0.0297f);
        combLen[1] = (int)(sr * 0.0371f);
        combLen[2] = (int)(sr * 0.0411f);
        combLen[3] = (int)(sr * 0.0437f);
        for (int i = 0; i < 4; i++) {
            if (combLen[i] >= COMB_SIZE) combLen[i] = COMB_SIZE - 1;
            combs[i].init(combBuf[i], combLen[i]);
        }
        apLen[0] = (int)(sr * 0.0050f);
        apLen[1] = (int)(sr * 0.0017f);
        for (int i = 0; i < 2; i++) {
            if (apLen[i] >= AP_SIZE) apLen[i] = AP_SIZE - 1;
            allpass[i].init(apBuf[i], apLen[i], 0.5f);
        }
        inputLP.setSampleRate(sr); inputLP.setFreq(8000.0f);
        inputHP.setSampleRate(sr); inputHP.setFreq(100.0f);
        reset();
    }
    
    void setParams(float amt, float damp) {
        amount = clampf(amt, 0.0f, 1.0f);
        float rt60 = 0.3f + amount * 1.2f;
        for (int i = 0; i < 4; i++) {
            float fb = powf(10.0f, -3.0f * (float)combLen[i] / sampleRate / rt60);
            combs[i].setFeedback(clampf(fb, 0.0f, 0.98f));
            combs[i].setDamping(0.2f + damp * 0.5f);
        }
        wetGain = amount * 0.45f;
    }
    
    void process(float inL, float inR, float& outL, float& outR) {
        if (amount < 0.001f) { outL = inL; outR = inR; return; }
        float in = inputLP.processLP(inputHP.processHP((inL + inR) * 0.5f));
        float cOut = 0;
        for (int i = 0; i < 4; i++) cOut += combs[i].process(in);
        cOut *= 0.25f;
        float diff = allpass[1].process(allpass[0].process(cOut));
        outL = inL + diff * wetGain;
        outR = inR + diff * wetGain * 0.95f + cOut * wetGain * 0.05f;
    }
    
    void reset() {
        for (int i = 0; i < 4; i++) combs[i].reset();
        for (int i = 0; i < 2; i++) allpass[i].reset();
        inputLP.reset(); inputHP.reset();
    }
    
private:
    static constexpr int COMB_SIZE = 4096, AP_SIZE = 512;
    float sampleRate = 48000.0f, amount = 0.0f, wetGain = 0.3f;
    float combBuf[4][COMB_SIZE] = {};
    int combLen[4] = {};
    CombFilter combs[4];
    float apBuf[2][AP_SIZE] = {};
    int apLen[2] = {};
    AllpassDelay allpass[2];
    OnePole inputLP, inputHP;
};

// ============================================================================
// Parameters
// ============================================================================

enum {
    kParamModel, kParamPitch, kParamGain, kParamDecay, kParamReverb,
    kParamHandStyle, kParamTone, kParamBody, kParamNoise,
    kParamAmount, kParamSpread, kParamEnvelope,
    kParamVarVelocity, kParamVarMute, kParamVarPitch,
    kParamVarDecay, kParamVarIntensity, kParamVarHumanize,
    kParamTrigger, kParamOutputL, kParamOutputR, kParamOutputMode,
    kNumParams
};

static const char* const modelNames[] = { "Helmholtz", "TR-808", "TR-909", nullptr };
static const char* const windowNames[] = { "Off", "Hamming", "Up Ramp", "Triangle", "Exp Down", "Square", nullptr };
static const char* const outModeNames[] = { "Add", "Replace", nullptr };
static const char* const amountNames[] = { "1", "2", "3", "4", "5", "6", "7", "8", "Applause", nullptr };

static _NT_parameter parameters[] = {
    { .name = "Model", .min = 0, .max = 2, .def = 0, .unit = kNT_unitEnum, .scaling = 0, .enumStrings = modelNames },
    { .name = "Pitch", .min = -12, .max = 12, .def = 0, .unit = kNT_unitSemitones, .scaling = 0, .enumStrings = nullptr },
    { .name = "Gain", .min = 0, .max = 106, .def = 100, .unit = kNT_unitNone, .scaling = 0, .enumStrings = nullptr },
    { .name = "Decay", .min = 0, .max = 10, .def = 5, .unit = kNT_unitNone, .scaling = 0, .enumStrings = nullptr },
    { .name = "Reverb", .min = 0, .max = 100, .def = 0, .unit = kNT_unitPercent, .scaling = 0, .enumStrings = nullptr },
    { .name = "Hand Style", .min = 0, .max = 100, .def = 70, .unit = kNT_unitPercent, .scaling = 0, .enumStrings = nullptr },
    { .name = "Tone", .min = 0, .max = 100, .def = 50, .unit = kNT_unitPercent, .scaling = 0, .enumStrings = nullptr },
    { .name = "Body", .min = 0, .max = 100, .def = 50, .unit = kNT_unitPercent, .scaling = 0, .enumStrings = nullptr },
    { .name = "Noise", .min = 0, .max = 100, .def = 50, .unit = kNT_unitPercent, .scaling = 0, .enumStrings = nullptr },
    { .name = "Clappers", .min = 0, .max = 8, .def = 0, .unit = kNT_unitEnum, .scaling = 0, .enumStrings = amountNames },
    { .name = "Spread", .min = 0, .max = 100, .def = 0, .unit = kNT_unitPercent, .scaling = 0, .enumStrings = nullptr },
    { .name = "Envelope", .min = 0, .max = 5, .def = 0, .unit = kNT_unitEnum, .scaling = 0, .enumStrings = windowNames },
    { .name = "Velocity", .min = 0, .max = 10, .def = 0, .unit = kNT_unitNone, .scaling = 0, .enumStrings = nullptr },
    { .name = "Mute", .min = 0, .max = 10, .def = 0, .unit = kNT_unitNone, .scaling = 0, .enumStrings = nullptr },
    { .name = "Pitch", .min = 0, .max = 10, .def = 0, .unit = kNT_unitNone, .scaling = 0, .enumStrings = nullptr },
    { .name = "Decay", .min = 0, .max = 10, .def = 0, .unit = kNT_unitNone, .scaling = 0, .enumStrings = nullptr },
    { .name = "Intensity", .min = 0, .max = 10, .def = 0, .unit = kNT_unitNone, .scaling = 0, .enumStrings = nullptr },
    { .name = "Humanize", .min = 0, .max = 10, .def = 0, .unit = kNT_unitNone, .scaling = 0, .enumStrings = nullptr },
    { .name = "Trigger", .min = 0, .max = 28, .def = 1, .unit = kNT_unitCvInput, .scaling = 0, .enumStrings = nullptr },
    { .name = "Output L", .min = 1, .max = 28, .def = 13, .unit = kNT_unitAudioOutput, .scaling = 0, .enumStrings = nullptr },
    { .name = "Output R", .min = 0, .max = 28, .def = 14, .unit = kNT_unitAudioOutput, .scaling = 0, .enumStrings = nullptr },
    { .name = "Out Mode", .min = 0, .max = 1, .def = 0, .unit = kNT_unitEnum, .scaling = 0, .enumStrings = outModeNames },
};

static const uint8_t pageMain[] = { kParamModel, kParamPitch, kParamGain, kParamDecay, kParamReverb, kParamHandStyle, kParamTone, kParamBody, kParamNoise };
static const uint8_t pageCrowd[] = { kParamAmount, kParamSpread, kParamEnvelope };
static const uint8_t pageVar[] = { kParamVarVelocity, kParamVarMute, kParamVarPitch, kParamVarDecay, kParamVarIntensity, kParamVarHumanize };
static const uint8_t pageRouting[] = { kParamTrigger, kParamOutputL, kParamOutputR, kParamOutputMode };

static const _NT_parameterPage pages[] = {
    { .name = "Sound", .numParams = ARRAY_SIZE(pageMain), .params = pageMain },
    { .name = "Crowd", .numParams = ARRAY_SIZE(pageCrowd), .params = pageCrowd },
    { .name = "Variation", .numParams = ARRAY_SIZE(pageVar), .params = pageVar },
    { .name = "Routing", .numParams = ARRAY_SIZE(pageRouting), .params = pageRouting },
};

static const _NT_parameterPages parameterPages = { .numPages = ARRAY_SIZE(pages), .pages = pages };

// ============================================================================
// DTC
// ============================================================================

struct _elApplausoDTC {
    CrowdEngine crowd;
    SchroederReverb reverb;
    DCBlocker dcL, dcR;
    bool lastTrig;
    uint32_t trigCount;
    float sampleRate;
    float peakL, peakR;
    bool wasApplauseMode;
};

struct _elApplausoAlgorithm : public _NT_algorithm {
    _elApplausoAlgorithm(_elApplausoDTC* d) : dtc(d) {}
    _elApplausoDTC* dtc;
};

// ============================================================================
// API
// ============================================================================

void calculateRequirements(_NT_algorithmRequirements& req, const int32_t*) {
    req.numParameters = kNumParams;
    req.sram = sizeof(_elApplausoAlgorithm);
    req.dtc = sizeof(_elApplausoDTC);
}

_NT_algorithm* construct(const _NT_algorithmMemoryPtrs& ptrs, const _NT_algorithmRequirements&, const int32_t*) {
    _elApplausoDTC* dtc = new (ptrs.dtc) _elApplausoDTC();
    _elApplausoAlgorithm* alg = new (ptrs.sram) _elApplausoAlgorithm(dtc);

    alg->parameters = parameters;
    alg->parameterPages = &parameterPages;

    dtc->sampleRate = (float)NT_globals.sampleRate;
    dtc->lastTrig = false;
    dtc->trigCount = 0;
    dtc->peakL = dtc->peakR = 0.0f;
    dtc->wasApplauseMode = false;

    dtc->crowd.setSampleRate(dtc->sampleRate);
    dtc->reverb.setSampleRate(dtc->sampleRate);
    dtc->reverb.setParams(0.0f, 0.30f);

    int algIdx = NT_algorithmIndex(alg);
    int offset = NT_parameterOffset();
    NT_setParameterGrayedOut(algIdx, kParamHandStyle + offset, false);
    NT_setParameterGrayedOut(algIdx, kParamTone + offset, true);
    NT_setParameterGrayedOut(algIdx, kParamBody + offset, true);
    NT_setParameterGrayedOut(algIdx, kParamNoise + offset, true);

    return alg;
}

void parameterChanged(_NT_algorithm* self, int p) {
    _elApplausoAlgorithm* alg = (_elApplausoAlgorithm*)self;
    _elApplausoDTC* dtc = alg->dtc;

    if (p == kParamReverb) {
        dtc->reverb.setParams(alg->v[kParamReverb] / 100.0f, 0.30f);
    } else if (p == kParamModel) {
        bool isHelm = (alg->v[kParamModel] == 0);
        int algIdx = NT_algorithmIndex(self);
        int offset = NT_parameterOffset();
        NT_setParameterGrayedOut(algIdx, kParamHandStyle + offset, !isHelm);
        NT_setParameterGrayedOut(algIdx, kParamTone + offset, isHelm);
        NT_setParameterGrayedOut(algIdx, kParamBody + offset, isHelm);
        NT_setParameterGrayedOut(algIdx, kParamNoise + offset, isHelm);
    }
}

void step(_NT_algorithm* self, float* busFrames, int numFramesBy4) {
    _elApplausoAlgorithm* alg = (_elApplausoAlgorithm*)self;
    _elApplausoDTC* dtc = alg->dtc;
    int numFrames = numFramesBy4 * 4;

    int trigIdx = alg->v[kParamTrigger] - 1;
    int outLIdx = alg->v[kParamOutputL] - 1;
    int outRIdx = alg->v[kParamOutputR] - 1;
    bool replace = alg->v[kParamOutputMode];

    const float* trig = (trigIdx >= 0) ? busFrames + trigIdx * numFrames : nullptr;
    float* outL = (outLIdx >= 0) ? busFrames + outLIdx * numFrames : nullptr;
    float* outR = (outRIdx >= 0) ? busFrames + outRIdx * numFrames : nullptr;

    VariationParams var = {
        alg->v[kParamVarVelocity], alg->v[kParamVarMute], alg->v[kParamVarPitch],
        alg->v[kParamVarDecay], alg->v[kParamVarIntensity], alg->v[kParamVarHumanize]
    };

    int model = alg->v[kParamModel];
    float pitch = (float)alg->v[kParamPitch];
    float pitchMod = powf(2.0f, pitch / 24.0f);
    float gain = (alg->v[kParamGain] <= 100) ? alg->v[kParamGain] / 100.0f : 1.0f + (alg->v[kParamGain] - 100) * 0.1f;
    float totalGain = 4.35f * gain;

    int amountSel = alg->v[kParamAmount];
    bool applauseMode = (amountSel == 8);
    int amount = applauseMode ? 8 : (amountSel + 1);
    
    float spread = alg->v[kParamSpread] / 100.0f;
    float decay = alg->v[kParamDecay] / 10.0f;
    float handStyle = alg->v[kParamHandStyle] / 100.0f;
    float tone = alg->v[kParamTone] / 100.0f;
    float body = alg->v[kParamBody] / 100.0f;
    float noise = alg->v[kParamNoise] / 100.0f;
    int windowShape = alg->v[kParamEnvelope];

    dtc->reverb.setParams(alg->v[kParamReverb] / 100.0f, 0.30f);
    
    // Only call enableApplause when state CHANGES
    if (applauseMode != dtc->wasApplauseMode) {
        dtc->crowd.enableApplause(applauseMode);
        dtc->wasApplauseMode = applauseMode;
    }
    
    if (applauseMode) {
        dtc->crowd.setApplauseParams(model, spread, var, decay, handStyle, tone, body, noise, windowShape, pitchMod);
    }

    float peakL = 0, peakR = 0;

    for (int i = 0; i < numFrames; i++) {
        if (trig && !applauseMode) {
            bool t = trig[i] > 1.0f;
            if (t && !dtc->lastTrig) {
                dtc->trigCount++;
                dtc->crowd.trigger(model, amount, spread, var, decay, handStyle, tone, body, noise,
                                   windowShape, pitchMod, dtc->trigCount * 12345 + (uint32_t)(dtc->sampleRate));
            }
            dtc->lastTrig = t;
        }

        float dryL, dryR;
        dtc->crowd.process(dryL, dryR);
        dryL = dtc->dcL.process(dryL) * totalGain;
        dryR = dtc->dcR.process(dryR) * totalGain;

        float wetL, wetR;
        dtc->reverb.process(dryL, dryR, wetL, wetR);
        wetL = fastTanh(wetL * 0.27f) * 3.0f;
        wetR = fastTanh(wetR * 0.27f) * 3.0f;

        if (fabsf(wetL) > peakL) peakL = fabsf(wetL);
        if (fabsf(wetR) > peakR) peakR = fabsf(wetR);

        if (outL) outL[i] = replace ? wetL : outL[i] + wetL;
        if (outR) outR[i] = replace ? wetR : outR[i] + wetR;
        else if (outL) outL[i] = replace ? (wetL + wetR) * 0.5f : outL[i] + (wetL + wetR) * 0.5f;
    }

    dtc->peakL = dtc->peakL * 0.9f + peakL * 0.1f;
    dtc->peakR = dtc->peakR * 0.9f + peakR * 0.1f;
}

// ============================================================================
// UI
// ============================================================================

static void drawBar(int x, int y, int w, int h, float value, int color) {
    NT_drawShapeI(kNT_box, x, y, x + w, y + h, 6);
    int fill = (int)(value * (w - 2));
    if (fill > 0) NT_drawShapeI(kNT_rectangle, x + 1, y + 1, x + 1 + fill, y + h - 1, color);
}

bool draw(_NT_algorithm* self) {
    _elApplausoAlgorithm* alg = (_elApplausoAlgorithm*)self;
    _elApplausoDTC* dtc = alg->dtc;

    NT_drawText(128, 2, "EL APPLAUSO", 15, kNT_textCentre, kNT_textLarge);

    int model = alg->v[kParamModel];
    NT_drawText(128, 16, modelNames[model], 14, kNT_textCentre);

    char buf[16];
    int pitch = alg->v[kParamPitch];
    
    NT_drawText(10, 28, "PITCH", 7);
    if (pitch >= 0) { buf[0] = '+'; NT_intToString(buf + 1, pitch); }
    else { NT_intToString(buf, pitch); }
    NT_drawText(50, 28, buf, 12);
    
    NT_drawText(95, 28, "GAIN", 7);
    NT_intToString(buf, alg->v[kParamGain]);
    NT_drawText(130, 28, buf, 12);
    
    NT_drawText(175, 28, "DECAY", 7);
    NT_intToString(buf, alg->v[kParamDecay]);
    NT_drawText(220, 28, buf, 12);

    int amountSel = alg->v[kParamAmount];
    bool applause = (amountSel == 8);
    
    NT_drawText(10, 40, "HANDS", 7);
    if (applause) {
        NT_drawText(50, 40, "APPLAUSE", 11);
    } else {
        NT_intToString(buf, amountSel + 1);
        NT_drawText(50, 40, buf, 14);
    }
    
    NT_drawText(95, 40, "SPREAD", 7);
    NT_intToString(buf, alg->v[kParamSpread]);
    NT_drawText(145, 40, buf, 10);
    
    NT_drawText(175, 40, "REVERB", 7);
    NT_intToString(buf, alg->v[kParamReverb]);
    NT_drawText(225, 40, buf, 10);

    NT_drawText(5, 52, "V", 6);   drawBar(12, 52, 28, 7, alg->v[kParamVarVelocity] / 10.0f, 10);
    NT_drawText(45, 52, "M", 6);  drawBar(52, 52, 28, 7, alg->v[kParamVarMute] / 10.0f, 9);
    NT_drawText(85, 52, "P", 6);  drawBar(92, 52, 28, 7, alg->v[kParamVarPitch] / 10.0f, 11);
    NT_drawText(125, 52, "D", 6); drawBar(132, 52, 28, 7, alg->v[kParamVarDecay] / 10.0f, 12);
    NT_drawText(165, 52, "I", 6); drawBar(172, 52, 28, 7, alg->v[kParamVarIntensity] / 10.0f, 13);
    NT_drawText(205, 52, "H", 6); drawBar(212, 52, 28, 7, alg->v[kParamVarHumanize] / 10.0f, 14);

    NT_drawText(5, 64, "OUT", 7);
    drawBar(28, 64, 50, 7, clampf(dtc->peakL / 5.0f, 0, 1), dtc->peakL > 4.5f ? 15 : 12);
    drawBar(82, 64, 50, 7, clampf(dtc->peakR / 5.0f, 0, 1), dtc->peakR > 4.5f ? 15 : 12);
    
    int activeCount = dtc->crowd.getActiveCount();
    for (int i = 0; i < 8; i++) {
        int x = 145 + i * 12;
        NT_drawShapeI(kNT_rectangle, x, 64, x + 8, 71, (i < activeCount) ? 15 : 4);
    }
    
    if (applause) {
        NT_drawText(245, 64, "~", 15);
    }

    return false;
}

// ============================================================================
// Factory
// ============================================================================

static const _NT_factory factory = {
    .guid = NT_MULTICHAR('A', 'k', 'A', 'p'),
    .name = "El Applauso",
    .description = "Multi-clapper percussion synthesizer v7",
    .numSpecifications = 0,
    .specifications = nullptr,
    .calculateStaticRequirements = nullptr,
    .initialise = nullptr,
    .calculateRequirements = calculateRequirements,
    .construct = construct,
    .parameterChanged = parameterChanged,
    .step = step,
    .draw = draw,
    .midiRealtime = nullptr,
    .midiMessage = nullptr,
    .tags = kNT_tagInstrument,
};

extern "C" uintptr_t pluginEntry(_NT_selector selector, uint32_t data) {
    switch (selector) {
        case kNT_selector_version: return kNT_apiVersionCurrent;
        case kNT_selector_numFactories: return 1;
        case kNT_selector_factoryInfo: return (data == 0) ? (uintptr_t)&factory : 0;
    }
    return 0;
}
