// Small ring buffer between an audio capture thread and an audio playback thread (48 kHz, stereo, float).
// The two sides run on different clocks: the reader waits until a short backlog exists before it starts,
// returns silence when it runs dry (and waits for the backlog again), and drops the oldest audio when
// the backlog grows too long. That keeps the delay near 30 ms without clicks in the normal case.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <mutex>
#include <vector>

class AudioRing
{
public:
    static constexpr size_t kRate = 48000;
    static constexpr size_t kPrime = kRate * 30 / 1000;   // backlog (frames) before playback starts
    static constexpr size_t kMax = kRate * 120 / 1000;    // longer backlog than this is cut back to kPrime
    static constexpr size_t kCapacity = kRate;            // one second

    AudioRing() : buf_(kCapacity * 2, 0.f) {}

    void Write(const float* in, size_t frames)
    {
        std::lock_guard<std::mutex> lock(m_);
        if (frames > kCapacity)
        {
            in += (frames - kCapacity) * 2;
            frames = kCapacity;
        }
        if (count_ + frames > kCapacity) Drop(count_ + frames - kCapacity);
        size_t w = (r_ + count_) % kCapacity;
        for (size_t i = 0; i < frames; ++i, w = (w + 1) % kCapacity)
        {
            buf_[w * 2] = in[i * 2];
            buf_[w * 2 + 1] = in[i * 2 + 1];
        }
        count_ += frames;
    }

    // Fills out with `frames` frames. Returns false when it had to fill with silence.
    bool Read(float* out, size_t frames)
    {
        std::lock_guard<std::mutex> lock(m_);
        if (!primed_)
        {
            if (count_ < kPrime)
            {
                std::memset(out, 0, frames * 2 * sizeof(float));
                return false;
            }
            primed_ = true;
        }
        if (count_ > kMax) Drop(count_ - kPrime);
        const size_t n = std::min(frames, count_);
        for (size_t i = 0; i < n; ++i, r_ = (r_ + 1) % kCapacity)
        {
            out[i * 2] = buf_[r_ * 2];
            out[i * 2 + 1] = buf_[r_ * 2 + 1];
        }
        count_ -= n;
        if (n < frames)
        {
            std::memset(out + n * 2, 0, (frames - n) * 2 * sizeof(float));
            primed_ = false;
            return false;
        }
        return true;
    }

    void Reset()
    {
        std::lock_guard<std::mutex> lock(m_);
        r_ = count_ = 0;
        primed_ = false;
    }

private:
    void Drop(size_t frames)
    {
        frames = std::min(frames, count_);
        r_ = (r_ + frames) % kCapacity;
        count_ -= frames;
    }

    std::mutex m_;
    std::vector<float> buf_;
    size_t r_ = 0, count_ = 0;
    bool primed_ = false;
};
