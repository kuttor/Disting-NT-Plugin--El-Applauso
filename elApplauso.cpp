/*
 * El Applauso v2.3.2 - Multi-Clapper Percussion Synthesizer
 * Expert Sleepers Disting NT
 *
 * v2.3.2 Changes:
 *   - FIX: TR-909 level properly matched to other models
 *         Output reduced from 0.7 to 0.5, plus internal gain reductions
 *         bodyMix: 0.85+body*0.25 (was 1.0+body*0.30)
 *         tailGain: 0.30+body*0.15 (was 0.45+body*0.20)
 *   - FIX: Finger Snap rewritten based on Georgia Tech 2021 research
 *         Two-component model: impact shock + hand chamber resonance
 *         Impact: 7ms transient at 2000-2800Hz (shock wave from finger hitting palm)
 *         Chamber: cupped fingers create resonance cavity, varies with style
 *         0% = loose hand, more body/resonance at 1200Hz, longer decay
 *         100% = tight hand, less resonance, higher freq, punchier
 *         Duration: 20-60ms (research: actual snap is 7ms, sound is 20-60ms)
 *
 * v2.3.1 Changes (kept):
 *   - Audio Input L/R for venue injection (bypasses CrowdEngine)
 *
 * v2.3.0 Changes (kept):
 *   - TR-808: correct 1000Hz bandpass, 10ms tap spacing, proper reverb path
 *   - TR-909: correct 1140Hz bandpass, 11ms spacing, 31-bit LFSR noise  
 *   - Tank modulation for Lexicon-style shimmer
 *   - Per-venue physical characteristics (modal, flutter, material damping)
 *   - Air absorption modeling for Arena
 *
 * Memory budget: ~78KB reverb (under working 136KB limit)
 *
 * GUID: 0x70416B49 (v2.3.2)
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
// 31-bit LFSR for TR-909 authentic noise
// ============================================================================

class LFSR31 {
public:
    void reset(uint32_t s = 0x7FFFFFFF) { 
        state = s ? s : 0x7FFFFFFF;
        sampleCounter = 0;
    }
    
    float process() {
        if (++sampleCounter >= 6) {
            sampleCounter = 0;
            uint32_t bit = ((state >> 30) ^ (state >> 12)) & 1;
            state = ((state << 1) | bit) & 0x7FFFFFFF;
        }
        return (state & 1) ? 1.0f : -1.0f;
    }
    
private:
    uint32_t state = 0x7FFFFFFF;
    int sampleCounter = 0;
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
    float processHP(float x) {
        float hp = (x - (k + g) * s1 - s2) / (1.0f + k * g + g * g);
        float bp = g * hp + s1;
        float lp = g * bp + s2;
        s1 = g * hp + bp; s2 = g * bp + lp;
        return hp;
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
    float distance;
    float clapQuality;
};

// ============================================================================
// SYNTHESIS MODELS
// ============================================================================

// ----------------------------------------------------------------------------
// Helmholtz Clap - Physical modeling of hand cavity resonance
// ----------------------------------------------------------------------------

class HelmholtzClap {
public:
    void setSampleRate(float sr) { sampleRate = sr; bpf.setSampleRate(sr); lpf.setSampleRate(sr); }

    void trigger(float pitchMult, float decay, float excitation, float brightness, 
                 float clapQuality, uint32_t seed) {
        active = true;
        samplePos = 0;
        rngState = seed;

        float qualityPitch = pitchMult * (0.85f + clapQuality * 0.3f);
        float qualityQ = 1.2f + clapQuality * 3.0f;
        
        float baseFreq = 700.0f * qualityPitch * (1.0f + (1.0f - decay) * 0.3f) * brightness;
        float q = qualityQ + (1.0f - excitation) * 2.5f;
        bpf.setParams(clampf(baseFreq, 200.0f, 4000.0f), clampf(q, 1.2f, 5.0f));
        lpf.setParams(clampf(3000.0f + excitation * 6000.0f + brightness * 2000.0f, 2000.0f, 12000.0f), 0.7f);

        attackSamples = (int)(sampleRate * (0.0001f + (1.0f - excitation) * 0.0008f));
        decaySamples = (int)(sampleRate * (0.008f + decay * 0.077f));
        totalSamples = attackSamples + decaySamples;
        
        amplitude = (0.8f + excitation * 0.4f) * (0.6f + clapQuality * 0.4f);
        this->excitation = excitation;
        this->clapQuality = clapQuality;
        bpf.reset(); lpf.reset();
    }

    float process() {
        if (!active) return 0.0f;
        rngState = rngState * 1103515245 + 12345;
        float noise = (float)(int32_t)rngState / 2147483648.0f;
        float env = (samplePos < attackSamples) 
            ? (float)samplePos / (float)attackSamples
            : expf(-(float)(samplePos - attackSamples) / (float)decaySamples * (3.0f + excitation * 2.0f));
        
        float bodyAmt = (1.0f - excitation * 0.4f) * (0.5f + clapQuality * 0.5f);
        float noiseAmt = 0.4f + (1.0f - clapQuality) * 0.3f;
        
        float body = bpf.processBP(noise) * bodyAmt;
        float crack = noise * excitation * env * env * noiseAmt;
        if (++samplePos > totalSamples) active = false;
        return lpf.processLP(body + crack) * env * amplitude;
    }

    bool isActive() const { return active; }
    void reset() { active = false; }

private:
    float sampleRate = 48000.0f;
    bool active = false;
    int samplePos = 0, attackSamples = 10, decaySamples = 1000, totalSamples = 1010;
    float amplitude = 1.0f, excitation = 0.5f, clapQuality = 1.0f;
    uint32_t rngState = 12345;
    SVFilter bpf, lpf;
};

// ----------------------------------------------------------------------------
// TR-808 Clap - v2.3.0 CORRECTED
// ----------------------------------------------------------------------------

class Clap808 {
public:
    void setSampleRate(float sr) { 
        sampleRate = sr; 
        bp.setSampleRate(sr); 
        lp.setSampleRate(sr); 
        reverbBP.setSampleRate(sr);
        reverbLP.setSampleRate(sr);
    }

    void trigger(float pitchMult, float decay, float tone, float body, float noise, 
                 float clapQuality, uint32_t seed) {
        active = true;
        samplePos = 0;
        this->decay = decay;
        rngState = seed;

        float qualityPitch = pitchMult * (0.9f + clapQuality * 0.2f);
        float bpFreq = (1000.0f + (tone - 0.5f) * 400.0f) * qualityPitch;
        float bpQ = 2.8f + body * 1.2f - (1.0f - clapQuality) * 0.8f;
        bp.setParams(clampf(bpFreq, 700.0f, 1400.0f), clampf(bpQ, 2.0f, 4.5f));
        lp.setParams(clampf(4000.0f + tone * 4000.0f, 3000.0f, 10000.0f), 0.7f);
        
        reverbBP.setParams(clampf(bpFreq * 0.7f, 500.0f, 1000.0f), 1.8f);
        reverbLP.setParams(3500.0f, 0.7f);

        tapStart[0] = 0;
        tapStart[1] = (int)(sampleRate * 0.010f);
        tapStart[2] = (int)(sampleRate * 0.020f);
        tapStart[3] = (int)(sampleRate * 0.030f);
        tapDecay = (int)(sampleRate * 0.006f);
        
        tapGain[0] = 1.0f;
        tapGain[1] = 0.72f;
        tapGain[2] = 0.52f;
        tapGain[3] = 0.38f;
        
        tailStart = (int)(sampleRate * 0.035f);
        reverbDecaySamples = (int)(sampleRate * (0.080f + decay * 0.040f));
        totalSamples = tailStart + reverbDecaySamples;

        noiseMix = 0.06f + noise * 0.20f + (1.0f - clapQuality) * 0.12f;
        bodyMix = (0.90f + body * 0.20f) * (0.7f + clapQuality * 0.3f);
        reverbMix = 0.30f + body * 0.15f;
        this->clapQuality = clapQuality;
        bp.reset(); lp.reset(); reverbBP.reset(); reverbLP.reset();
    }

    float process() {
        if (!active) return 0.0f;
        rngState = rngState * 1103515245 + 12345;
        float n = (float)(int32_t)rngState / 2147483648.0f;
        
        float crack = bp.processBP(n) * bodyMix + n * noiseMix;
        crack = lp.processLP(crack);

        float reverbSig = reverbBP.processBP(n);
        reverbSig = reverbLP.processLP(reverbSig);

        float tapEnv = 0.0f;
        for (int k = 0; k < 4; k++) {
            int nextStart = (k < 3) ? tapStart[k + 1] : tailStart;
            if (samplePos >= tapStart[k] && samplePos < nextStart) {
                float t = (float)(samplePos - tapStart[k]) / (float)tapDecay;
                tapEnv += expf(-t * 3.5f) * tapGain[k];
            }
        }
        
        float reverbEnv = 0.0f;
        if (samplePos >= 0) {
            float t = (float)samplePos / (float)reverbDecaySamples;
            float attack = clampf((float)samplePos / (sampleRate * 0.008f), 0.0f, 1.0f);
            reverbEnv = attack * expf(-t * (1.8f + (1.0f - decay) * 1.5f)) * reverbMix;
        }

        if (++samplePos > totalSamples) active = false;
        return (crack * tapEnv + reverbSig * reverbEnv) * 0.9f * (0.7f + clapQuality * 0.3f);
    }

    bool isActive() const { return active; }
    void reset() { active = false; }

private:
    float sampleRate = 48000.0f;
    bool active = false;
    int samplePos = 0;
    int tapStart[4] = {}, tapDecay = 300, tailStart = 0;
    int reverbDecaySamples = 4000, totalSamples = 6000;
    float tapGain[4] = {1.0f, 0.72f, 0.52f, 0.38f};
    float decay = 0.5f, noiseMix = 0.15f, bodyMix = 1.0f, reverbMix = 0.3f;
    float clapQuality = 1.0f;
    uint32_t rngState = 12345;
    SVFilter bp, lp, reverbBP, reverbLP;
};

// ----------------------------------------------------------------------------
// TR-909 Clap - v2.3.0 CORRECTED
// ----------------------------------------------------------------------------

class Clap909 {
public:
    void setSampleRate(float sr) {
        sampleRate = sr;
        bp.setSampleRate(sr); lp.setSampleRate(sr);
        clickHP.setSampleRate(sr);
        clickHP.setFreq(2500.0f);
    }

    void trigger(float pitchMult, float decay, float tone, float body, float noise,
                 float clapQuality, uint32_t seed) {
        active = true;
        samplePos = 0;
        this->decay = decay;
        lfsr.reset(seed | 0x1);

        float qualityPitch = pitchMult * (0.9f + clapQuality * 0.2f);
        float bpFreq = (1140.0f + (tone - 0.5f) * 300.0f) * qualityPitch;
        float bpQ = 1.95f + body * 0.8f - (1.0f - clapQuality) * 0.5f;
        
        bp.setParams(clampf(bpFreq, 900.0f, 1500.0f), clampf(bpQ, 1.5f, 3.0f));
        lp.setParams(clampf(5000.0f + tone * 5000.0f + body * 1500.0f, 3000.0f, 12000.0f), 0.7f);

        tapStart[0] = 0;
        tapStart[1] = (int)(sampleRate * 0.011f);
        tapStart[2] = (int)(sampleRate * 0.022f);
        tapStart[3] = (int)(sampleRate * 0.033f);
        tapDecay = (int)(sampleRate * 0.008f);
        
        tapGain[0] = 1.0f;
        tapGain[1] = 0.85f;
        tapGain[2] = 0.68f;
        tapGain[3] = 0.50f;
        
        tailStart = (int)(sampleRate * 0.040f);
        tailDecaySamples = (int)(sampleRate * (0.015f + decay * 0.085f + body * 0.025f));
        totalSamples = tailStart + tailDecaySamples;

        noiseMix = 0.05f + noise * 0.18f + (1.0f - clapQuality) * 0.10f;
        // v2.3.2: Reduced bodyMix to match 808 levels (was 1.0+body*0.30)
        bodyMix = (0.85f + body * 0.25f) * (0.7f + clapQuality * 0.3f);
        // v2.3.2: Reduced tailGain (was 0.45+body*0.20)
        tailGain = 0.30f + body * 0.15f;
        clickGain = 0.10f + tone * 0.10f;
        crunch = 0.12f + body * 0.18f;
        this->clapQuality = clapQuality;
        bp.reset(); lp.reset(); clickHP.reset();
    }

    float process() {
        if (!active) return 0.0f;
        
        float n = lfsr.process();
        rngState = rngState * 1103515245 + 12345;
        float lcNoise = (float)(int32_t)rngState / 2147483648.0f;
        n = n * 0.7f + lcNoise * 0.3f;

        float click = 0.0f;
        int clickLen = (int)(sampleRate * 0.003f);
        if (samplePos < clickLen) {
            float e = 1.0f - (float)samplePos / clickLen;
            click = clickHP.processHP(lcNoise) * e * e * clickGain;
        }

        float sig = bp.processBP(n) * bodyMix + n * noiseMix + click;
        sig = lp.processLP(sig);

        float env = 0.0f;
        for (int k = 0; k < 4; k++) {
            int nextStart = (k < 3) ? tapStart[k + 1] : tailStart;
            if (samplePos >= tapStart[k] && samplePos < nextStart) {
                int pos = samplePos - tapStart[k];
                float a = clampf((float)pos / (tapDecay * 0.15f), 0.0f, 1.0f);
                env += a * expf(-(float)pos / (float)tapDecay) * tapGain[k];
            }
        }
        
        if (samplePos >= tailStart) {
            float t = (float)(samplePos - tailStart) / (float)tailDecaySamples;
            env += expf(-t * (2.2f + (1.0f - decay) * 2.0f)) * tailGain;
        }

        float out = sig * env;
        out = lerpf(out, fastTanh(out * 1.5f), crunch);
        
        if (++samplePos > totalSamples) active = false;
        // v2.3.2: Further reduced output - 909 runs hot due to internal gains
        return out * 0.50f * (0.7f + clapQuality * 0.3f);
    }

    bool isActive() const { return active; }
    void reset() { active = false; lfsr.reset(); }

private:
    float sampleRate = 48000.0f;
    bool active = false;
    int samplePos = 0;
    int tapStart[4] = {}, tapDecay = 500, tailStart = 0;
    int tailDecaySamples = 3000, totalSamples = 6000;
    float tapGain[4] = {1.0f, 0.85f, 0.68f, 0.50f};
    float decay = 0.5f, noiseMix = 0.20f, bodyMix = 1.0f;
    // v2.3.2: Reduced tailGain to help level matching
    float tailGain = 0.35f, clickGain = 0.12f, crunch = 0.2f, clapQuality = 1.0f;
    uint32_t rngState = 12345;
    LFSR31 lfsr;
    SVFilter bp, lp;
    OnePole clickHP;
};

// ----------------------------------------------------------------------------
// Finger Snap - v2.3.2 RESEARCH-BASED REDESIGN
// 
// Based on Georgia Tech 2021 research (Bhamla Lab):
// - Snap motion: ~7ms from release to impact
// - Finger strikes thenar eminence (fleshy pad at thumb base)
// - Air compression creates shock wave (similar to clap but higher freq)
// - Cupped ring/pinky fingers form resonance chamber
// - Fundamental frequency: 2000-2500Hz
// - Total sound duration: ~20-60ms
//
// Snap Style 0-100:
//   0%: Loose hand - more chamber resonance, lower freq, more body
//   50%: Normal snap - balanced
//   100%: Tight hand - less resonance, higher freq, punchier/brighter
// ----------------------------------------------------------------------------

class FingerSnap {
public:
    void setSampleRate(float sr) {
        sampleRate = sr;
        // Impact/shock component
        impactBP.setSampleRate(sr);
        // Hand chamber resonance
        chamberBP.setSampleRate(sr);
        // Output
        outLP.setSampleRate(sr);
    }

    void trigger(float pitchMult, float decay, float snapStyle, uint32_t seed) {
        active = true;
        samplePos = 0;
        rngState = seed;
        this->snapStyle = snapStyle;
        this->decay = decay;

        // =====================================================================
        // The sound has two components:
        // 1. Impact transient - shock wave from finger hitting palm (~7ms)
        // 2. Chamber resonance - cupped hand amplifies and colors the sound
        // =====================================================================
        
        // --- IMPACT SHOCK (the "crack") ---
        // Higher snapStyle = tighter hand = brighter, sharper impact
        float impactFreq = (2000.0f + snapStyle * 800.0f) * pitchMult;  // 2000-2800Hz
        float impactQ = 1.8f + snapStyle * 1.5f;  // 1.8-3.3 (moderate, not ringy)
        impactBP.setParams(clampf(impactFreq, 1500.0f, 4500.0f), impactQ);
        
        // --- CHAMBER RESONANCE (the "body") ---
        // Cupped fingers create cavity that resonates
        // Loose hand (0%) = bigger cavity = lower freq, more body
        // Tight hand (100%) = smaller/no cavity = higher freq, less body
        float chamberFreq = (1200.0f - snapStyle * 400.0f + snapStyle * snapStyle * 200.0f) * pitchMult;
        // Q is HIGHER at 0% (more resonant cavity), LOWER at 100% (tight, damped)
        float chamberQ = 4.0f - snapStyle * 2.5f;  // 4.0 at 0%, 1.5 at 100%
        chamberBP.setParams(clampf(chamberFreq, 600.0f, 2000.0f), clampf(chamberQ, 1.5f, 5.0f));
        
        // --- OUTPUT FILTER ---
        float lpFreq = 7000.0f + snapStyle * 7000.0f;  // 7000-14000Hz
        outLP.setParams(clampf(lpFreq, 6000.0f, 14000.0f), 0.7f);
        
        // --- TIMING ---
        // Impact event is ~7ms (from research)
        impactSamples = (int)(sampleRate * 0.007f);
        
        // Chamber resonance decays over 15-50ms depending on hand shape
        // Loose hand (0%) = longer resonance, Tight hand (100%) = shorter
        float chamberDecayMs = 45.0f - snapStyle * 30.0f + decay * 15.0f;  // 15-60ms
        chamberDecaySamples = (int)(sampleRate * chamberDecayMs / 1000.0f);
        
        totalSamples = impactSamples + chamberDecaySamples;
        
        // --- MIX AMOUNTS ---
        // Impact: always present, slightly more at high style (sharper)
        impactAmt = 0.55f + snapStyle * 0.25f;  // 0.55-0.80
        
        // Chamber body: MORE at 0% (cupped hand), LESS at 100% (tight)
        chamberAmt = 0.50f - snapStyle * 0.35f;  // 0.50 at 0%, 0.15 at 100%
        
        impactBP.reset(); chamberBP.reset(); outLP.reset();
    }

    float process() {
        if (!active) return 0.0f;
        
        // Generate noise
        rngState = rngState * 1103515245 + 12345;
        float n = (float)(int32_t)rngState / 2147483648.0f;
        
        // === IMPACT PHASE (first 7ms) ===
        float impactEnv = 0.0f;
        if (samplePos < impactSamples) {
            float t = (float)samplePos / (float)impactSamples;
            // Very fast attack (~0.5ms), then decay through impact
            if (t < 0.07f) {
                impactEnv = t / 0.07f;  // Attack
            } else {
                impactEnv = expf(-(t - 0.07f) * 4.0f);  // Decay
            }
        }
        
        // === CHAMBER RESONANCE (body/tail) ===
        float chamberEnv = 0.0f;
        if (samplePos >= impactSamples * 0.3f) {  // Chamber excitation starts slightly after impact begins
            float chamberPos = samplePos - impactSamples * 0.3f;
            float t = chamberPos / (float)chamberDecaySamples;
            // Resonance builds then decays
            float attack = clampf(chamberPos / (sampleRate * 0.003f), 0.0f, 1.0f);  // 3ms attack
            // Decay rate: faster at high snapStyle (tight hand damps quicker)
            float decayRate = 2.5f + snapStyle * 2.0f;  // 2.5-4.5
            chamberEnv = attack * expf(-t * decayRate);
        }
        
        // === INITIAL TRANSIENT CLICK ===
        float click = 0.0f;
        int clickLen = (int)(sampleRate * 0.0005f);  // 0.5ms
        if (samplePos < clickLen) {
            float ce = 1.0f - (float)samplePos / clickLen;
            click = n * ce * ce * ce * (0.35f + snapStyle * 0.35f);
        }
        
        // === GENERATE COMPONENTS ===
        float impact = impactBP.processBP(n) * impactAmt * impactEnv;
        float chamber = chamberBP.processBP(n) * chamberAmt * chamberEnv;
        
        // Mix
        float sig = click + impact + chamber;
        sig = outLP.processLP(sig);
        
        if (++samplePos > totalSamples) active = false;
        
        // === OUTPUT LEVEL ===
        // Consistent level across styles
        float level = 0.55f + snapStyle * 0.20f;  // 0.55-0.75
        
        return sig * level;
    }

    bool isActive() const { return active; }
    void reset() { active = false; }

private:
    float sampleRate = 48000.0f;
    bool active = false;
    int samplePos = 0;
    int impactSamples = 336;      // ~7ms at 48kHz
    int chamberDecaySamples = 1500;
    int totalSamples = 2000;
    float snapStyle = 0.5f;
    float decay = 0.5f;
    
    float impactAmt = 0.65f;
    float chamberAmt = 0.35f;
    
    uint32_t rngState = 12345;
    
    SVFilter impactBP;
    SVFilter chamberBP;
    SVFilter outLP;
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
        fingerSnap.setSampleRate(sr);
        distLPF.setSampleRate(sr);
        distanceLP.setSampleRate(sr);
    }

    void trigger(int model, float basePitch, float decay, const ClapperPersonality& p, uint32_t seed) {
        if (p.muted) { active = false; return; }
        
        this->model = model;
        this->velocity = p.velocity;
        this->pan = p.pan;
        this->distance = p.distance;
        active = true;

        predelaySamples = (int)(sampleRate * p.predelaySec);
        predelayCounter = 0;

        float distHF = 12000.0f - p.distance * 6000.0f;
        distLPF.setFreq(clampf(distHF - p.predelaySec * 20000.0f, 2000.0f, 12000.0f));
        distLPF.reset();
        
        distanceLP.setFreq(clampf(8000.0f - p.distance * 4000.0f, 3000.0f, 10000.0f));
        distanceLP.reset();

        float pitch = basePitch * p.pitchMult;
        float dec = clampf(decay * p.decayMult, 0.0f, 1.0f);

        switch (model) {
            case 0: helmholtz.trigger(pitch, dec, p.excitation, p.brightness, p.clapQuality, seed); break;
            case 1: clap808.trigger(pitch, dec, p.tone, p.body, p.noise, p.clapQuality, seed); break;
            case 2: clap909.trigger(pitch, dec, p.tone, p.body, p.noise, p.clapQuality, seed); break;
            case 3: fingerSnap.trigger(pitch, dec, p.excitation, seed); break;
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
            case 3: out = fingerSnap.process(); if (!fingerSnap.isActive()) active = false; break;
        }
        
        out = distLPF.processLP(out);
        if (distance > 0.3f) {
            out = distanceLP.processLP(out);
        }
        
        float distAmp = 1.0f / (1.0f + distance * 1.5f);
        return out * velocity * distAmp;
    }

    bool isActive() const { return active; }
    float getPan() const { return pan; }
    float getDistance() const { return distance; }
    void reset() { active = false; helmholtz.reset(); clap808.reset(); clap909.reset(); fingerSnap.reset(); }

private:
    float sampleRate = 48000.0f;
    int model = 0;
    bool active = false;
    float velocity = 1.0f, pan = 0.0f, distance = 0.0f;
    int predelaySamples = 0, predelayCounter = 0;
    HelmholtzClap helmholtz;
    Clap808 clap808;
    Clap909 clap909;
    FingerSnap fingerSnap;
    OnePole distLPF, distanceLP;
};

// ============================================================================
// CROWD ENGINE
// ============================================================================

static constexpr int MAX_CLAPPERS = 8;
static constexpr int NUM_CLUSTERS = 3;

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
    int velocity, mute, pitch, decay, pan, humanize;
};

class CrowdEngine {
public:
    void setSampleRate(float sr) {
        sampleRate = sr;
        for (int i = 0; i < MAX_CLAPPERS; i++) clappers[i].setSampleRate(sr);
    }

    void enableApplause(bool enable, float density = 0.5f) {
        if (enable && !applauseMode) {
            applauseMode = true;
            applauseTimer = 0;
            applauseDensity = density;
            applauseInterval = (int)(sampleRate * 0.10f);
            for (int i = 0; i < NUM_CLUSTERS; i++) {
                applauseClusterPan[i] = (float)(i - 1) * 0.6f;
            }
        } else if (!enable && applauseMode) {
            applauseMode = false;
        } else if (enable) {
            applauseDensity = density;
        }
    }
    
    void setApplauseParams(int model, float spread, const VariationParams& var,
                           float decay, float handStyle, float tone, float body, float noise,
                           int windowShape, float pitchMod, float width) {
        aModel = model; aSpread = spread; aVar = var; aDecay = decay;
        aHandStyle = handStyle; aTone = tone; aBody = body; aNoise = noise;
        aWindow = windowShape; aPitch = pitchMod; aWidth = width;
    }

    void trigger(int model, int amount, float spread, const VariationParams& var,
                 float decay, float handStyle, float tone, float body, float noise,
                 int windowShape, float pitchMod, float width, uint32_t seed) {

        masterRng.setSeed(seed);

        for (int i = 0; i < MAX_CLAPPERS; i++) {
            clappers[i].reset();
            windowAmps[i] = 1.0f;
        }

        amount = (int)clampf((float)amount, 1.0f, (float)MAX_CLAPPERS);
        float maxSpreadSec = spread * 0.300f;
        
        float humanizeAmt = (float)var.humanize / 10.0f;
        float humanizeMax = humanizeAmt * 0.040f;

        float clusterPans[NUM_CLUSTERS];
        clusterPans[0] = -0.7f * width;
        clusterPans[1] = 0.0f;
        clusterPans[2] = 0.7f * width;

        float timings[MAX_CLAPPERS];
        timings[0] = 0.0f;
        for (int i = 1; i < amount; i++) {
            timings[i] = masterRng.unipolar() * maxSpreadSec + masterRng.unipolar() * humanizeMax;
        }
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
            
            float velAmt = (float)var.velocity / 10.0f;
            float velBase = 0.7f + rng.unipolar() * 0.3f;
            float velVar = rng.gaussian() * 0.8f * velAmt;
            p.velocity = clampf(velBase + velVar, 0.1f, 1.8f);
            
            p.muted = (var.mute > 0 && n > 0) ? (rng.unipolar() < (float)var.mute * 0.03f) : false;
            
            float pitchAmt = (float)var.pitch / 10.0f;
            float pitchBase = 0.9f + rng.unipolar() * 0.2f;
            float pitchVar = rng.gaussian() * 0.7f * pitchAmt;
            p.pitchMult = clampf(pitchBase + pitchVar, 0.5f, 2.0f);
            
            float decayAmt = (float)var.decay / 10.0f;
            float decayBase = 0.8f + rng.unipolar() * 0.4f;
            float decayVar = rng.gaussian() * 0.8f * decayAmt;
            p.decayMult = clampf(decayBase + decayVar, 0.3f, 2.5f);
            
            p.excitation = clampf(handStyle + rng.gaussian() * 0.2f, 0.0f, 1.0f);
            p.brightness = clampf(1.0f + rng.gaussian() * 0.2f, 0.6f, 1.4f);
            
            p.tone  = clampf(tone  + rng.gaussian() * 0.15f, 0.0f, 1.0f);
            p.body  = clampf(body  + rng.gaussian() * 0.15f, 0.0f, 1.0f);
            p.noise = clampf(noise + rng.gaussian() * 0.12f, 0.0f, 1.0f);
            
            int cluster = n % NUM_CLUSTERS;
            if (amount <= 3) cluster = n;
            float panAmt = (float)var.pan / 10.0f;
            float clusterOffset = rng.gaussian() * 0.12f * (1.0f + panAmt);
            p.pan = clampf(clusterPans[cluster] + clusterOffset, -1.0f, 1.0f);
            
            float timeNorm = (amount > 1) ? (float)n / (float)(amount - 1) : 0.0f;
            p.distance = timeNorm * spread * 0.8f;
            
            float badClapChance = humanizeAmt * 0.4f;
            if (n > 0 && rng.unipolar() < badClapChance) {
                p.clapQuality = 0.3f + rng.unipolar() * 0.5f;
            } else {
                p.clapQuality = 0.85f + rng.unipolar() * 0.15f;
            }
            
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
            
            float intervalMs = 50.0f - applauseDensity * 30.0f;
            intervalMs += (applauseRng.unipolar() - 0.5f) * intervalMs * 0.6f;
            if (intervalMs < 15.0f) intervalMs = 15.0f;
            int spawnInterval = (int)(sampleRate * intervalMs / 1000.0f);
            
            if (applauseTimer >= spawnInterval) {
                applauseTimer = 0;
                
                int slot = -1;
                for (int i = 0; i < MAX_CLAPPERS; i++) {
                    if (!clappers[i].isActive()) { slot = i; break; }
                }
                
                bool doubleTap = (applauseRng.unipolar() < 0.25f);
                int spawnCount = doubleTap ? 2 : 1;
                
                for (int s = 0; s < spawnCount && slot >= 0; s++) {
                    uint32_t seed = applauseRng.raw();
                    FastRandom rng(seed);
                    
                    ClapperPersonality p;
                    p.predelaySec = (s == 0) ? 0.0f : (0.005f + rng.unipolar() * 0.010f);
                    p.velocity = 0.4f + rng.unipolar() * 0.8f;
                    p.muted = false;
                    p.pitchMult = 0.75f + rng.unipolar() * 0.5f;
                    p.decayMult = 1.1f + rng.unipolar() * 0.5f;
                    p.excitation = clampf(aHandStyle + rng.gaussian() * 0.3f, 0.0f, 1.0f);
                    p.brightness = 0.8f + rng.unipolar() * 0.4f;
                    p.tone = clampf(aTone + rng.gaussian() * 0.25f, 0.0f, 1.0f);
                    p.body = clampf(aBody + rng.gaussian() * 0.25f, 0.0f, 1.0f);
                    p.noise = clampf(aNoise + rng.gaussian() * 0.2f, 0.0f, 1.0f);
                    p.pan = rng.bipolar() * aWidth * 0.9f;
                    p.distance = rng.unipolar() * 0.6f;
                    
                    if (rng.unipolar() < 0.25f) {
                        p.clapQuality = 0.4f + rng.unipolar() * 0.4f;
                    } else {
                        p.clapQuality = 0.8f + rng.unipolar() * 0.2f;
                    }
                    
                    float applauseDecay = clampf(aDecay, 0.6f, 1.0f);
                    clappers[slot].trigger(aModel, aPitch, applauseDecay, p, seed);
                    windowAmps[slot] = 0.5f + rng.unipolar() * 0.5f;
                    
                    if (s == 0 && doubleTap) {
                        slot = -1;
                        for (int i = 0; i < MAX_CLAPPERS; i++) {
                            if (!clappers[i].isActive()) { slot = i; break; }
                        }
                    }
                }
            }
        }

        int activeCount = 0;
        for (int i = 0; i < MAX_CLAPPERS; i++) {
            if (clappers[i].isActive()) {
                activeCount++;
                float mono = clappers[i].process() * windowAmps[i];
                float pan = clappers[i].getPan();
                float panR = (pan + 1.0f) * 0.5f;
                float panL = 1.0f - panR;
                panL = sqrtf(panL);
                panR = sqrtf(panR);
                outL += mono * panL;
                outR += mono * panR;
            }
        }

        if (burstActive && activeCount == 0 && !applauseMode) {
            burstActive = false;
        }
    }

    int getActiveCount() const {
        int c = 0;
        for (int i = 0; i < MAX_CLAPPERS; i++) if (clappers[i].isActive()) c++;
        return c;
    }

private:
    float sampleRate = 48000.0f;
    Clapper clappers[MAX_CLAPPERS];
    float windowAmps[MAX_CLAPPERS] = {};
    bool burstActive = false;
    FastRandom masterRng, applauseRng;
    
    bool applauseMode = false;
    int applauseTimer = 0;
    int applauseInterval = 2400;
    float applauseDensity = 0.5f;
    float applauseClusterPan[NUM_CLUSTERS] = {-0.6f, 0.0f, 0.6f};
    int aModel = 0;
    float aSpread = 0, aDecay = 0.5f, aHandStyle = 0.7f;
    float aTone = 0.5f, aBody = 0.5f, aNoise = 0.5f, aPitch = 1.0f;
    float aWidth = 0.8f;
    VariationParams aVar = {};
    int aWindow = 0;
};

// ============================================================================
// FDN REVERB v2.3.0 - Enhanced with physical venue modeling
// ============================================================================

enum VenueType {
    kVenueStudio = 0,
    kVenueGarage,
    kVenueBar,
    kVenueBasement,
    kVenueArena
};

struct VenueConfig {
    float rt60;
    float predelayMs;
    float hfDamping;
    float lfDamping;
    float diffusion;
    float erLevel;
    float lateLevel;
    float erSpacing;
    float modDepth;
    float modRate;
    float flutterAmount;
    float modalEmphasis;
    float airAbsorption;
};

static const VenueConfig venues[5] = {
    // Studio
    { 0.30f, 2.0f, 0.80f, 0.55f, 0.35f, 0.20f, 0.10f, 0.4f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
    // Garage
    { 1.80f, 8.0f, 0.15f, 0.25f, 0.20f, 0.85f, 0.55f, 1.4f, 0.02f, 0.8f, 0.65f, 0.25f, 0.0f },
    // Bar
    { 0.95f, 18.0f, 0.60f, 0.40f, 0.60f, 0.45f, 0.35f, 1.0f, 0.03f, 0.6f, 0.10f, 0.15f, 0.0f },
    // Basement
    { 2.20f, 4.0f, 0.35f, 0.12f, 0.30f, 0.80f, 0.50f, 0.5f, 0.01f, 0.4f, 0.35f, 0.75f, 0.0f },
    // Arena
    { 3.80f, 95.0f, 0.70f, 0.35f, 0.92f, 0.18f, 0.80f, 2.5f, 0.06f, 0.5f, 0.0f, 0.0f, 0.85f }
};

class FDNReverb {
public:
    void setSampleRate(float sr) {
        sampleRate = sr;
        
        tankLen[0] = (int)(sr * 0.0293f);
        tankLen[1] = (int)(sr * 0.0337f);
        tankLen[2] = (int)(sr * 0.0391f);
        tankLen[3] = (int)(sr * 0.0447f);
        
        for (int i = 0; i < 4; i++) {
            if (tankLen[i] >= TANK_SIZE) tankLen[i] = TANK_SIZE - 1;
            tankIdx[i] = 0;
        }
        
        apLen[0] = (int)(sr * 0.0047f);
        apLen[1] = (int)(sr * 0.0036f);
        apLen[2] = (int)(sr * 0.0127f);
        apLen[3] = (int)(sr * 0.0093f);
        for (int i = 0; i < 4; i++) {
            if (apLen[i] >= AP_SIZE) apLen[i] = AP_SIZE - 1;
            apIdx[i] = 0;
        }
        
        maxPredelay = (int)(sr * 0.150f);
        if (maxPredelay >= PREDELAY_SIZE) maxPredelay = PREDELAY_SIZE - 1;
        predelayIdx = 0;
        
        modalFreqs[0] = 68.0f;
        modalFreqs[1] = 101.0f;
        modalFreqs[2] = 164.0f;
        modalFreqs[3] = 272.0f;
        
        for (int i = 0; i < 4; i++) {
            modalFilters[i].setSampleRate(sr);
            modalFilters[i].setParams(modalFreqs[i], 8.0f + i * 2.0f);
        }
        
        flutterLen[0] = (int)(sr * 0.0175f);
        flutterLen[1] = (int)(sr * 0.0183f);
        for (int i = 0; i < 2; i++) {
            if (flutterLen[i] >= FLUTTER_SIZE) flutterLen[i] = FLUTTER_SIZE - 1;
            flutterIdx[i] = 0;
        }
        
        airAbsFilter[0].setSampleRate(sr);
        airAbsFilter[1].setSampleRate(sr);
        
        reset();
    }
    
    void setVenue(int venue, float amt) {
        if (venue < 0) venue = 0;
        if (venue > 4) venue = 4;
        currentVenue = venue;
        amount = amt;
        
        const VenueConfig& v = venues[venue];
        
        float avgDelay = (tankLen[0] + tankLen[1] + tankLen[2] + tankLen[3]) * 0.25f;
        float targetRT60 = v.rt60 * amt + 0.1f * (1.0f - amt);
        feedback = powf(0.001f, avgDelay / (targetRT60 * sampleRate));
        if (feedback > 0.985f) feedback = 0.985f;
        
        float hfDampFreq = 1500.0f + (1.0f - v.hfDamping) * 10000.0f;
        float lfDampFreq = 80.0f + v.lfDamping * 300.0f;
        
        float whf = 2.0f * PI * hfDampFreq / sampleRate;
        hfDampCoef = whf / (whf + 1.0f);
        
        float wlf = 2.0f * PI * lfDampFreq / sampleRate;
        lfDampCoef = 1.0f - (wlf / (wlf + 1.0f));
        
        predelaySamples = (int)(v.predelayMs * sampleRate / 1000.0f * amt);
        if (predelaySamples >= PREDELAY_SIZE) predelaySamples = PREDELAY_SIZE - 1;
        
        erLevel = v.erLevel * amt;
        lateLevel = v.lateLevel * amt;
        diffusion = v.diffusion;
        erSpacing = v.erSpacing;
        
        modDepth = v.modDepth;
        modRate = v.modRate;
        flutterAmount = v.flutterAmount;
        modalEmphasis = v.modalEmphasis;
        airAbsorption = v.airAbsorption;
        
        float airFreq = 8000.0f - airAbsorption * 5000.0f;
        airAbsFilter[0].setFreq(airFreq);
        airAbsFilter[1].setFreq(airFreq * 0.95f);
    }
    
    void process(float inL, float inR, float& outL, float& outR) {
        if (amount < 0.001f) {
            outL = 0.0f;
            outR = 0.0f;
            return;
        }
        
        float input = (inL + inR) * 0.5f;
        inputLP += 0.25f * (input - inputLP);
        input = inputLP;
        
        predelayBuf[predelayIdx] = input;
        int readIdx = (predelayIdx - predelaySamples + PREDELAY_SIZE) % PREDELAY_SIZE;
        float delayed = predelayBuf[readIdx];
        predelayIdx = (predelayIdx + 1) % PREDELAY_SIZE;
        
        float diffused = delayed;
        float apCoef1 = 0.75f * diffusion;
        float apCoef2 = 0.625f * diffusion;
        
        for (int i = 0; i < 4; i++) {
            float coef = (i < 2) ? apCoef1 : apCoef2;
            int rIdx = (apIdx[i] - apLen[i] + AP_SIZE) % AP_SIZE;
            float del = apBuf[i][rIdx];
            float temp = diffused + del * coef;
            apBuf[i][apIdx[i]] = temp;
            diffused = del - temp * coef;
            apIdx[i] = (apIdx[i] + 1) % AP_SIZE;
        }
        
        erBuf[erIdx] = diffused;
        float erL = 0.0f, erR = 0.0f;
        
        float erGains[6] = {0.8f, 0.7f, 0.55f, 0.45f, 0.35f, 0.25f};
        float erPans[6] = {-0.4f, 0.5f, -0.2f, 0.3f, -0.6f, 0.4f};
        
        for (int i = 0; i < 6; i++) {
            float tapMs = 3.0f + i * 8.0f * erSpacing;
            int tapSamples = (int)(tapMs * sampleRate / 1000.0f);
            if (tapSamples >= ER_SIZE) tapSamples = ER_SIZE - 1;
            
            int tapIdx = (erIdx - tapSamples + ER_SIZE) % ER_SIZE;
            float tap = erBuf[tapIdx] * erGains[i] * erLevel;
            float panR = (erPans[i] + 1.0f) * 0.5f;
            erL += tap * (1.0f - panR);
            erR += tap * panR;
        }
        erIdx = (erIdx + 1) % ER_SIZE;
        
        if (flutterAmount > 0.01f) {
            flutterBuf[0][flutterIdx[0]] = diffused + flutterBuf[0][(flutterIdx[0] - flutterLen[0] + FLUTTER_SIZE) % FLUTTER_SIZE] * 0.6f;
            float flutterL = flutterBuf[0][(flutterIdx[0] - flutterLen[0] + FLUTTER_SIZE) % FLUTTER_SIZE];
            flutterIdx[0] = (flutterIdx[0] + 1) % FLUTTER_SIZE;
            
            flutterBuf[1][flutterIdx[1]] = diffused + flutterBuf[1][(flutterIdx[1] - flutterLen[1] + FLUTTER_SIZE) % FLUTTER_SIZE] * 0.6f;
            float flutterR = flutterBuf[1][(flutterIdx[1] - flutterLen[1] + FLUTTER_SIZE) % FLUTTER_SIZE];
            flutterIdx[1] = (flutterIdx[1] + 1) % FLUTTER_SIZE;
            
            erL += flutterL * flutterAmount * 0.4f;
            erR += flutterR * flutterAmount * 0.4f;
        }
        
        if (modalEmphasis > 0.01f) {
            float modalSig = 0.0f;
            for (int i = 0; i < 4; i++) {
                modalSig += modalFilters[i].processBP(diffused) * (0.4f - i * 0.08f);
            }
            float modalMix = modalSig * modalEmphasis * 0.35f;
            erL += modalMix;
            erR += modalMix;
            diffused += modalMix * 0.5f;
        }
        
        modPhase += modRate * TWO_PI / sampleRate;
        if (modPhase > TWO_PI) modPhase -= TWO_PI;
        float modOffset = sinf(modPhase) * modDepth * 32.0f;
        
        float tankOut[4];
        for (int i = 0; i < 4; i++) {
            float modMult = (i & 1) ? 1.0f : -1.0f;
            float modLen = (float)tankLen[i] + modOffset * modMult;
            int intLen = (int)modLen;
            float frac = modLen - intLen;
            
            if (intLen < 1) intLen = 1;
            if (intLen >= TANK_SIZE - 1) intLen = TANK_SIZE - 2;
            
            int rIdx0 = (tankIdx[i] - intLen + TANK_SIZE) % TANK_SIZE;
            int rIdx1 = (tankIdx[i] - intLen - 1 + TANK_SIZE) % TANK_SIZE;
            
            float raw = tankBuf[i][rIdx0] * (1.0f - frac) + tankBuf[i][rIdx1] * frac;
            
            hfDampState[i] += hfDampCoef * (raw - hfDampState[i]);
            float hfDamped = hfDampState[i];
            
            lfDampState[i] = lfDampCoef * (raw + lfDampState[i] - lfPrevIn[i]);
            lfPrevIn[i] = raw;
            
            tankOut[i] = hfDamped - lfDampState[i] * (1.0f - lfDampCoef) * 0.5f;
        }
        
        float mixed[4];
        mixed[0] = 0.5f * (tankOut[0] + tankOut[1] + tankOut[2] + tankOut[3]);
        mixed[1] = 0.5f * (tankOut[0] - tankOut[1] + tankOut[2] - tankOut[3]);
        mixed[2] = 0.5f * (tankOut[0] + tankOut[1] - tankOut[2] - tankOut[3]);
        mixed[3] = 0.5f * (tankOut[0] - tankOut[1] - tankOut[2] + tankOut[3]);
        
        float inputScaled = diffused * 0.25f;
        for (int i = 0; i < 4; i++) {
            tankBuf[i][tankIdx[i]] = mixed[i] * feedback + inputScaled;
            tankIdx[i] = (tankIdx[i] + 1) % TANK_SIZE;
        }
        
        float lateL = (tankOut[0] + tankOut[2]) * 0.5f * lateLevel;
        float lateR = (tankOut[1] + tankOut[3]) * 0.5f * lateLevel;
        
        if (airAbsorption > 0.01f) {
            lateL = airAbsFilter[0].processLP(lateL);
            lateR = airAbsFilter[1].processLP(lateR);
        }
        
        outL = erL + lateL;
        outR = erR + lateR;
        
        float dcL = outL - dcInL + 0.995f * dcOutL;
        dcInL = outL; dcOutL = dcL; outL = dcL;
        
        float dcR = outR - dcInR + 0.995f * dcOutR;
        dcInR = outR; dcOutR = dcR; outR = dcR;
    }
    
    void reset() {
        memset(tankBuf, 0, sizeof(tankBuf));
        memset(apBuf, 0, sizeof(apBuf));
        memset(erBuf, 0, sizeof(erBuf));
        memset(predelayBuf, 0, sizeof(predelayBuf));
        memset(hfDampState, 0, sizeof(hfDampState));
        memset(lfDampState, 0, sizeof(lfDampState));
        memset(lfPrevIn, 0, sizeof(lfPrevIn));
        memset(flutterBuf, 0, sizeof(flutterBuf));
        for (int i = 0; i < 4; i++) { 
            tankIdx[i] = 0; 
            apIdx[i] = 0;
            modalFilters[i].reset();
        }
        for (int i = 0; i < 2; i++) {
            flutterIdx[i] = 0;
            airAbsFilter[i].reset();
        }
        erIdx = 0; predelayIdx = 0;
        inputLP = 0.0f;
        dcInL = dcInR = dcOutL = dcOutR = 0.0f;
        modPhase = 0.0f;
    }
    
private:
    static constexpr int TANK_SIZE = 2048;
    static constexpr int AP_SIZE = 640;
    static constexpr int ER_SIZE = 2048;
    static constexpr int PREDELAY_SIZE = 7200;
    static constexpr int FLUTTER_SIZE = 1024;
    
    float sampleRate = 48000.0f;
    float amount = 0.5f;
    int currentVenue = 0;
    
    float tankBuf[4][TANK_SIZE] = {};
    int tankLen[4] = {};
    int tankIdx[4] = {};
    float feedback = 0.5f;
    float hfDampCoef = 0.3f;
    float lfDampCoef = 0.1f;
    float hfDampState[4] = {};
    float lfDampState[4] = {};
    float lfPrevIn[4] = {};
    
    float modPhase = 0.0f;
    float modDepth = 0.0f;
    float modRate = 0.0f;
    
    float apBuf[4][AP_SIZE] = {};
    int apLen[4] = {};
    int apIdx[4] = {};
    float diffusion = 0.7f;
    
    float erBuf[ER_SIZE] = {};
    int erIdx = 0;
    float erLevel = 0.4f;
    float erSpacing = 1.0f;
    
    float predelayBuf[PREDELAY_SIZE] = {};
    int predelayIdx = 0;
    int predelaySamples = 0;
    int maxPredelay = 0;
    
    float flutterBuf[2][FLUTTER_SIZE] = {};
    int flutterLen[2] = {};
    int flutterIdx[2] = {};
    float flutterAmount = 0.0f;
    
    SVFilter modalFilters[4];
    float modalFreqs[4] = {};
    float modalEmphasis = 0.0f;
    
    OnePole airAbsFilter[2];
    float airAbsorption = 0.0f;
    
    float inputLP = 0.0f;
    float dcInL = 0.0f, dcInR = 0.0f;
    float dcOutL = 0.0f, dcOutR = 0.0f;
    
    float lateLevel = 0.4f;
};

// ============================================================================
// Parameters - v2.3.1: Added Audio Input L/R
// ============================================================================

enum {
    // Page 1: El Applauso (Sound)
    kParamModel, kParamPitch, kParamGain, kParamDecay,
    kParamHandStyle,
    kParamTone, kParamBody, kParamNoise,
    // Page 2: Crowd
    kParamAmount, kParamSpread, kParamEnvelope,
    // Page 3: Variation
    kParamVarVelocity, kParamVarMute, kParamVarPitch,
    kParamVarDecay, kParamVarPan, kParamVarHumanize,
    // Page 4: Venue
    kParamVenue, kParamReverb, kParamWidth,
    // Page 5: Routing - v2.3.1: Added Input L/R
    kParamTrigger, kParamInputL, kParamInputR,
    kParamOutputL, kParamOutputR, kParamOutputMode,
    kNumParams
};

static const char* const modelNames[] = { "Helmholtz", "TR-808", "TR-909", "Finger Snap", nullptr };
static const char* const windowNames[] = { "Off", "Hamming", "Up Ramp", "Triangle", "Exp Down", "Square", nullptr };
static const char* const outModeNames[] = { "Add", "Replace", nullptr };
static const char* const amountNames[] = { "1", "2", "3", "4", "5", "6", "7", "8", "Applause", nullptr };
static const char* const venueNames[] = { "Studio", "Garage", "Bar", "Basement", "Arena", nullptr };

static _NT_parameter parameters[] = {
    // Page 1: El Applauso
    { .name = "Model", .min = 0, .max = 3, .def = 0, .unit = kNT_unitEnum, .scaling = 0, .enumStrings = modelNames },
    { .name = "Pitch", .min = -24, .max = 24, .def = 0, .unit = kNT_unitSemitones, .scaling = 0, .enumStrings = nullptr },
    { .name = "Gain", .min = 0, .max = 106, .def = 100, .unit = kNT_unitNone, .scaling = 0, .enumStrings = nullptr },
    { .name = "Decay", .min = 0, .max = 10, .def = 5, .unit = kNT_unitNone, .scaling = 0, .enumStrings = nullptr },
    { .name = "Hand Style", .min = 0, .max = 100, .def = 50, .unit = kNT_unitPercent, .scaling = 0, .enumStrings = nullptr },
    { .name = "Tone", .min = 0, .max = 100, .def = 50, .unit = kNT_unitPercent, .scaling = 0, .enumStrings = nullptr },
    { .name = "Body", .min = 0, .max = 100, .def = 50, .unit = kNT_unitPercent, .scaling = 0, .enumStrings = nullptr },
    { .name = "Noise", .min = 0, .max = 100, .def = 50, .unit = kNT_unitPercent, .scaling = 0, .enumStrings = nullptr },
    // Page 2: Crowd
    { .name = "Clappers", .min = 0, .max = 8, .def = 0, .unit = kNT_unitEnum, .scaling = 0, .enumStrings = amountNames },
    { .name = "Spread", .min = 0, .max = 100, .def = 0, .unit = kNT_unitPercent, .scaling = 0, .enumStrings = nullptr },
    { .name = "Envelope", .min = 0, .max = 5, .def = 0, .unit = kNT_unitEnum, .scaling = 0, .enumStrings = windowNames },
    // Page 3: Variation
    { .name = "Velocity", .min = 0, .max = 10, .def = 0, .unit = kNT_unitNone, .scaling = 0, .enumStrings = nullptr },
    { .name = "Mute", .min = 0, .max = 10, .def = 0, .unit = kNT_unitNone, .scaling = 0, .enumStrings = nullptr },
    { .name = "Pitch", .min = 0, .max = 10, .def = 0, .unit = kNT_unitNone, .scaling = 0, .enumStrings = nullptr },
    { .name = "Decay", .min = 0, .max = 10, .def = 0, .unit = kNT_unitNone, .scaling = 0, .enumStrings = nullptr },
    { .name = "Pan", .min = 0, .max = 10, .def = 0, .unit = kNT_unitNone, .scaling = 0, .enumStrings = nullptr },
    { .name = "Humanize", .min = 0, .max = 10, .def = 0, .unit = kNT_unitNone, .scaling = 0, .enumStrings = nullptr },
    // Page 4: Venue
    { .name = "Space", .min = 0, .max = 4, .def = 0, .unit = kNT_unitEnum, .scaling = 0, .enumStrings = venueNames },
    { .name = "Reverb", .min = 0, .max = 100, .def = 0, .unit = kNT_unitPercent, .scaling = 0, .enumStrings = nullptr },
    { .name = "Width", .min = 0, .max = 100, .def = 50, .unit = kNT_unitPercent, .scaling = 0, .enumStrings = nullptr },
    // Page 5: Routing - v2.3.1: Added Input L/R
    { .name = "Trigger", .min = 0, .max = 28, .def = 1, .unit = kNT_unitCvInput, .scaling = 0, .enumStrings = nullptr },
    { .name = "Input L", .min = 0, .max = 28, .def = 0, .unit = kNT_unitAudioInput, .scaling = 0, .enumStrings = nullptr },
    { .name = "Input R", .min = 0, .max = 28, .def = 0, .unit = kNT_unitAudioInput, .scaling = 0, .enumStrings = nullptr },
    { .name = "Output L", .min = 1, .max = 28, .def = 13, .unit = kNT_unitAudioOutput, .scaling = 0, .enumStrings = nullptr },
    { .name = "Output R", .min = 0, .max = 28, .def = 14, .unit = kNT_unitAudioOutput, .scaling = 0, .enumStrings = nullptr },
    { .name = "Out Mode", .min = 0, .max = 1, .def = 0, .unit = kNT_unitEnum, .scaling = 0, .enumStrings = outModeNames },
};

static const uint8_t pageSound[] = { kParamModel, kParamPitch, kParamGain, kParamDecay, kParamHandStyle, kParamTone, kParamBody, kParamNoise };
static const uint8_t pageCrowd[] = { kParamAmount, kParamSpread, kParamEnvelope };
static const uint8_t pageVar[] = { kParamVarVelocity, kParamVarMute, kParamVarPitch, kParamVarDecay, kParamVarPan, kParamVarHumanize };
static const uint8_t pageVenue[] = { kParamVenue, kParamReverb, kParamWidth };
static const uint8_t pageRouting[] = { kParamTrigger, kParamInputL, kParamInputR, kParamOutputL, kParamOutputR, kParamOutputMode };

static const _NT_parameterPage pages[] = {
    { .name = "El Applauso", .numParams = ARRAY_SIZE(pageSound), .params = pageSound },
    { .name = "Crowd", .numParams = ARRAY_SIZE(pageCrowd), .params = pageCrowd },
    { .name = "Variation", .numParams = ARRAY_SIZE(pageVar), .params = pageVar },
    { .name = "Venue", .numParams = ARRAY_SIZE(pageVenue), .params = pageVenue },
    { .name = "Routing", .numParams = ARRAY_SIZE(pageRouting), .params = pageRouting },
};

static const _NT_parameterPages parameterPages = { .numPages = ARRAY_SIZE(pages), .pages = pages };

// ============================================================================
// DTC
// ============================================================================

struct _elApplausoDTC {
    CrowdEngine crowd;
    FDNReverb reverb;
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
    dtc->reverb.setVenue(0, 0.0f);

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

    if (p == kParamReverb || p == kParamVenue) {
        dtc->reverb.setVenue(alg->v[kParamVenue], alg->v[kParamReverb] / 100.0f);
    } else if (p == kParamModel) {
        int model = alg->v[kParamModel];
        bool isHelmholtz = (model == 0);
        bool isSnap = (model == 3);
        int algIdx = NT_algorithmIndex(self);
        int offset = NT_parameterOffset();
        
        NT_setParameterGrayedOut(algIdx, kParamHandStyle + offset, !(isHelmholtz || isSnap));
        NT_setParameterGrayedOut(algIdx, kParamTone + offset, isHelmholtz || isSnap);
        NT_setParameterGrayedOut(algIdx, kParamBody + offset, isHelmholtz || isSnap);
        NT_setParameterGrayedOut(algIdx, kParamNoise + offset, isHelmholtz || isSnap);
    }
}

void step(_NT_algorithm* self, float* busFrames, int numFramesBy4) {
    _elApplausoAlgorithm* alg = (_elApplausoAlgorithm*)self;
    _elApplausoDTC* dtc = alg->dtc;
    int numFrames = numFramesBy4 * 4;

    int trigIdx = alg->v[kParamTrigger] - 1;
    int inLIdx = alg->v[kParamInputL] - 1;   // v2.3.1: Audio input L
    int inRIdx = alg->v[kParamInputR] - 1;   // v2.3.1: Audio input R
    int outLIdx = alg->v[kParamOutputL] - 1;
    int outRIdx = alg->v[kParamOutputR] - 1;
    bool replace = alg->v[kParamOutputMode];

    const float* trig = (trigIdx >= 0) ? busFrames + trigIdx * numFrames : nullptr;
    const float* inL = (inLIdx >= 0) ? busFrames + inLIdx * numFrames : nullptr;   // v2.3.1
    const float* inR = (inRIdx >= 0) ? busFrames + inRIdx * numFrames : nullptr;   // v2.3.1
    float* outL = (outLIdx >= 0) ? busFrames + outLIdx * numFrames : nullptr;
    float* outR = (outRIdx >= 0) ? busFrames + outRIdx * numFrames : nullptr;

    VariationParams var = {
        alg->v[kParamVarVelocity], alg->v[kParamVarMute], alg->v[kParamVarPitch],
        alg->v[kParamVarDecay], alg->v[kParamVarPan], alg->v[kParamVarHumanize]
    };

    int model = alg->v[kParamModel];
    float pitch = (float)alg->v[kParamPitch];
    float pitchMod = powf(2.0f, pitch / 12.0f);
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
    float width = alg->v[kParamWidth] / 100.0f;

    dtc->reverb.setVenue(alg->v[kParamVenue], alg->v[kParamReverb] / 100.0f);
    
    float density = 1.0f - spread;
    
    if (applauseMode != dtc->wasApplauseMode) {
        dtc->crowd.enableApplause(applauseMode, density);
        dtc->wasApplauseMode = applauseMode;
    } else if (applauseMode) {
        dtc->crowd.enableApplause(true, density);
    }
    
    if (applauseMode) {
        dtc->crowd.setApplauseParams(model, spread, var, decay, handStyle, tone, body, noise, windowShape, pitchMod, width);
    }

    float peakL = 0, peakR = 0;

    for (int i = 0; i < numFrames; i++) {
        if (trig && !applauseMode) {
            bool t = trig[i] > 1.0f;
            if (t && !dtc->lastTrig) {
                dtc->trigCount++;
                dtc->crowd.trigger(model, amount, spread, var, decay, handStyle, tone, body, noise,
                                   windowShape, pitchMod, width, dtc->trigCount * 12345 + (uint32_t)(dtc->sampleRate));
            }
            dtc->lastTrig = t;
        }

        // CrowdEngine output (claps/snaps)
        float crowdL, crowdR;
        dtc->crowd.process(crowdL, crowdR);
        crowdL = dtc->dcL.process(crowdL) * totalGain;
        crowdR = dtc->dcR.process(crowdR) * totalGain;

        // v2.3.1: Audio input - goes DIRECTLY to reverb, bypasses CrowdEngine
        // This injects external audio into the venue space
        float extL = inL ? inL[i] : 0.0f;
        float extR = inR ? inR[i] : (inL ? inL[i] : 0.0f);  // Mono to stereo if only L patched
        
        // Combine crowd + external for reverb input
        float reverbInL = crowdL + extL;
        float reverbInR = crowdR + extR;

        float wetL, wetR;
        dtc->reverb.process(reverbInL, reverbInR, wetL, wetR);
        wetL = fastTanh(wetL * 0.65f) * 2.8f;
        wetR = fastTanh(wetR * 0.65f) * 2.8f;
        
        // Mix dry + wet
        // Dry = crowd + external, Wet = reverb output
        float outSigL = crowdL + extL + wetL;
        float outSigR = crowdR + extR + wetR;

        if (fabsf(outSigL) > peakL) peakL = fabsf(outSigL);
        if (fabsf(outSigR) > peakR) peakR = fabsf(outSigR);

        if (outL) outL[i] = replace ? outSigL : outL[i] + outSigL;
        if (outR) outR[i] = replace ? outSigR : outR[i] + outSigR;
        else if (outL) outL[i] = replace ? (outSigL + outSigR) * 0.5f : outL[i] + (outSigL + outSigR) * 0.5f;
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

    char buf[24];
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
    
    NT_drawText(95, 40, "VENUE", 7);
    NT_drawText(135, 40, venueNames[alg->v[kParamVenue]], 10);
    
    NT_drawText(185, 40, "WIDTH", 7);
    NT_intToString(buf, alg->v[kParamWidth]);
    NT_drawText(225, 40, buf, 10);

    // Variation display
    NT_drawText(5, 52, "V", 6);   drawBar(12, 52, 28, 7, alg->v[kParamVarVelocity] / 10.0f, 10);
    NT_drawText(45, 52, "M", 6);  drawBar(52, 52, 28, 7, alg->v[kParamVarMute] / 10.0f, 9);
    NT_drawText(85, 52, "P", 6);  drawBar(92, 52, 28, 7, alg->v[kParamVarPitch] / 10.0f, 11);
    NT_drawText(125, 52, "D", 6); drawBar(132, 52, 28, 7, alg->v[kParamVarDecay] / 10.0f, 12);
    NT_drawText(165, 52, "S", 6); drawBar(172, 52, 28, 7, alg->v[kParamVarPan] / 10.0f, 13);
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
    .guid = 0x70416B49,  // v2.3.2
    .name = "El Applauso",
    .description = "Multi-clapper percussion synthesizer v2.3.2",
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
