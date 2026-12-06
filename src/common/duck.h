// Ducking of the overlay sound while the microphone is loud (see audio_engine.h).
// One step per audio frame at 48 kHz: the gain falls to `low` within 20 ms, stays 100 ms after the microphone
// dropped below `thr`, then rises back within 250 ms.
#pragma once
#include <math.h>

struct Duck
{
    float env = 0; // peak follower of the microphone
    float g = 1.f; // gain for the overlay
    int hold = 0;  // frames the overlay stays lowered after the microphone fell below the threshold
};

struct DuckParams
{
    float decay, down, up, low, thr;
    int hold;
    DuckParams(float thr_, float low_)
    {
        const float rate = 48000.f;
        decay = expf(-1.f / (0.02f * rate)); // peak follower falls over about 20 ms
        hold = (int)(0.1f * rate);
        const float depth = fmaxf(0.1f, 1.f - low_);
        down = depth / (0.02f * rate);
        up = depth / (0.25f * rate);
        low = low_;
        thr = thr_;
    }
};

// level: the microphone's absolute sample (0..1); active false = no ducking (gain returns to 1)
inline float DuckStep(Duck& d, const DuckParams& p, float level, bool active)
{
    float target = 1.f;
    if (active)
    {
        d.env = level > d.env ? level : d.env * p.decay;
        if (d.env > p.thr) d.hold = p.hold;
        else if (d.hold > 0) --d.hold;
        if (d.hold > 0) target = p.low;
    }
    d.g = d.g > target ? fmaxf(target, d.g - p.down) : fminf(target, d.g + p.up);
    return d.g;
}
