#pragma once
#include "bassio.h"
#include "../app/audio_band.h"
#include <algorithm>
#include <array>
#include <mutex>
#include <atomic>
#include <memory>
#include <deque>
#include <QDataStream>

std::array<float, 32> SpectrumLevels(const std::array<float, 4096 * 2>& stereo, int rate = 44100);

struct Effects {
    static constexpr int N = midnight_audio::kPoints;
    std::array<float, N> hz = midnight_audio::DefaultHz(), q = midnight_audio::DefaultQ(), gain{};
    std::array<int, N> type{};
    float preamp = 0;
    bool equalizer = false, automatic = true, dither = true, normalize = false;
    bool operator==(const Effects&) const = default;

    friend QDataStream& operator<<(QDataStream& s, const Effects& e)
    {
        for (int i = 0; i < N; ++i)
            s << e.hz[i] << e.q[i] << e.gain[i] << e.type[i];
        return s << e.preamp << e.equalizer << e.automatic << e.dither << e.normalize;
    }
    friend QDataStream& operator>>(QDataStream& s, Effects& e)
    {
        for (int i = 0; i < N; ++i)
            s >> e.hz[i] >> e.q[i] >> e.gain[i] >> e.type[i];
        return s >> e.preamp >> e.equalizer >> e.automatic >> e.dither >> e.normalize;
    }
};

// Only the final mix callback consumes this queue. File reads and pipe writes stay outside the lock.
class Playback : public bassio::Source {
public:
    // Change gain when frames reach the device, even if the entire song is already buffered.
    struct Gain {
        std::atomic<double> target{0.5};
        double heard = 0;
        bool resampled = false;  // to the rate of an exclusive device
        float Step(bool normalize)
        {
            const double aim = normalize ? target.load(std::memory_order_relaxed) : 1.;
            heard = heard ? heard + (aim - heard) * 5 / rate : aim;
            return float(heard);
        }
    };
    struct Section {
        int64_t start;
        std::shared_ptr<Gain> song, tail;
    };

private:
    using Frame = std::int64_t;
    int capacity = 2 * 44100;
    std::vector<float> samples = std::vector<float>(2 * capacity);
    std::vector<float> outgoing = std::vector<float>(2 * capacity);
    std::deque<Section> sections;
    std::mutex mutex;
    Frame cursor = 0, end = 0;
    bool finished = false;
    std::array<midnight_audio::Band, Effects::N> bands{};
    Effects settings, heard;
    double headroom = 1, target = 1, limit = 1;
    bool gliding = false;
    uint32_t random = 1;
    std::vector<float> voice;
    size_t spoken = 0;
    // Exclusive mode applies the volume here, not in BASS, so dither is added after it, at the device's own depth.
    bool exclusive = false;
    float deviceStep = 0, volume = 1, heardVolume = 1;

    float Noise()
    {
        random = random * 1664525u + 1013904223u;
        return float(random >> 8) / 16777216.f - 0.5f;
    }

    void Glide()
    {
        gliding = false;
        auto toward = [this](float& v, float goal) {
            v += (goal - v) * 0.1f;
            if (std::abs(goal - v) <= 0.002f * std::max(1.f, std::abs(goal)))
                v = goal;
            else
                gliding = true;
        };
        for (int i = 0; i < Effects::N; ++i) {
            toward(heard.hz[i], settings.hz[i]);
            toward(heard.q[i], settings.q[i]);
            toward(heard.gain[i], settings.equalizer ? settings.gain[i] : 0.f);
            bands[i].Set(heard.hz[i], heard.gain[i], 44100, heard.q[i], settings.type[i]);
        }
    }

public:
    int ahead = 44100 * 3 / 2;
    static constexpr int rate = 44100;
    int frequency = rate;  // of the stream; another rate only in exclusive mode, which skips all processing

    // Keeps the look-ahead the same length in time. Only while no stream is running.
    void SetRate(int hz)
    {
        if (hz == frequency)
            return;
        frequency = hz;
        capacity = 2 * hz;
        ahead = hz * 3 / 2;
        samples.assign(2 * capacity, 0.f);
        outgoing.assign(2 * capacity, 0.f);
    }

    void Exclusive(bool on, float step, float level)
    {
        std::lock_guard lock(mutex);
        exclusive = on;
        deviceStep = step;
        volume = heardVolume = level;
    }

    void Volume(float level)
    {
        std::lock_guard lock(mutex);
        volume = level;
    }

    void Reset()
    {
        cursor = end = 0;
        sections.clear();
        finished = false;
        limit = 1;
        headroom = target;
        voice.clear();
        spoken = 0;
        for (auto& band : bands)
            band.z1[0] = band.z1[1] = band.z2[0] = band.z2[1] = 0;
    }

    void Configure(const Effects& e)
    {
        std::array<midnight_audio::Band, Effects::N> curve{};
        for (int i = 0; i < Effects::N; ++i)
            curve[i].Set(e.hz[i], e.equalizer ? e.gain[i] : 0, rate, e.q[i], e.type[i]);
        const double peak = e.automatic && e.equalizer ? midnight_audio::CurvePeakDb(curve, rate) : 0;
        std::lock_guard lock(mutex);
        settings = e;
        target = e.equalizer ? std::pow(10., (e.preamp - peak) / 20) : 1;
        if (!cursor) {
            bands = curve;
            heard = e;
            if (!e.equalizer)
                heard.gain.fill(0);
            headroom = target;
            gliding = false;
        } else {
            gliding = true;
        }
    }

    void Speak(std::vector<float> data)
    {
        std::lock_guard lock(mutex);
        voice.swap(data);
        spoken = 0;
    }

    double VoicePosition()
    {
        std::lock_guard lock(mutex);
        return spoken < voice.size() ? double(spoken) / (2 * frequency) : -1;
    }

    Frame Cursor()
    {
        std::lock_guard lock(mutex);
        return cursor;
    }

    // The producer also reads back the frames handed to BASS for the visualizer.
    void Copy(Frame first, float* out, int frames) const
    {
        const int offset = int(first % capacity);
        const int n = std::min(frames, capacity - offset);
        std::copy_n(samples.data() + 2 * offset, 2 * n, out);
        std::copy_n(samples.data(), 2 * (frames - n), out + 2 * n);
    }

    int Render(float* out, int frames, bool& done) override
    {
        std::lock_guard lock(mutex);
        const int count = std::min(frames, int(end - cursor));
        // Apply new settings to the very next device block, including buffered audio.
        for (int i = 0; i < count; ++i) {
            if (gliding && (i % 64 == 0))
                Glide();
            float* pair = samples.data() + 2 * ((cursor + i) % capacity);
            while (sections.size() > 1 && sections[1].start <= cursor + i)
                sections.pop_front();
            const auto& section = sections.front();
            const float gain = section.song->Step(settings.normalize);
            const float old = section.tail ? section.tail->Step(settings.normalize) : 0;
            if (exclusive) {
                const float slide = 1000.f / (frequency * 150);  // the Windows volume slide
                heardVolume += std::clamp(volume - heardVolume, -slide, slide);
            }
            const bool speaking = spoken < voice.size();
            const bool process = settings.equalizer || gliding || std::abs(headroom - 1) > 1e-7;
            for (int ch = 0; ch < 2; ++ch) {
                pair[ch] *= gain;
                if (old)
                    pair[ch] += old * outgoing[2 * ((cursor + i) % capacity) + ch];
                if (process) {
                    headroom += (target - headroom) * 0.001;
                    double x = pair[ch] * headroom;
                    for (auto& band : bands)
                        if (band.on)
                            x = band.Run(x, ch);
                    pair[ch] = float(x);
                }
                if (exclusive)  // here, not later: as on Windows, the volume turns the music down and not the DJ
                    pair[ch] *= heardVolume;
                if (speaking)
                    pair[ch] += voice[spoken++];
            }
            const double peak = std::max(std::abs(pair[0]), std::abs(pair[1]));
            if (limit < 1)
                limit = std::min(1., limit + (1 - limit) * 0.0005 + 1e-6);
            if (peak * limit > 1)
                limit = 1 / peak;
            // As on Windows, exclusive mode dithers only sound it changed. The shared BASS stream carries 24
            // significant bits in a float.
            const float step = !exclusive ? 1.f / 8388608 : deviceStep;
            const bool changed = !exclusive ? process || speaking || settings.normalize || limit < 1 :
                speaking || heardVolume != 1 || section.song->resampled;
            for (int ch = 0; ch < 2; ++ch) {
                float value = float(pair[ch] * limit);
                if (settings.dither && changed)
                    value += (Noise() + Noise()) * step;
                pair[ch] = std::clamp(value, -1.f, 1.f);
            }
        }
        Copy(cursor, out, count);
        cursor += count;
        done = finished && cursor == end;
        return count;
    }

    // A seek starts at the next device frame. A queue edit keeps the original timeline.
    Frame Publish(Frame first, const std::vector<float>& data, const std::vector<float>& tails,
                  const std::vector<Section>& parts, bool last, bool seek, bool restartFade)
    {
        std::lock_guard lock(mutex);
        if (seek)
            first = cursor;
        const auto start = std::max(first, cursor);
        const auto stop = first + Frame(data.size() / 2);
        while (!sections.empty() && sections.back().start >= start)
            sections.pop_back();
        for (const auto& part : parts) {
            if (!sections.empty() && sections.back().song == part.song && sections.back().tail == part.tail)
                continue;
            sections.push_back({first + part.start, part.song, part.tail});
        }
        // The fade already ramps in the new song. Smooth only seeks and cuts farther into the mix.
        constexpr Frame ramp = 220;
        const Frame blend = restartFade && start - first < ramp ? 0 : std::min({ramp, end - start, stop - start});
        for (Frame i = start; i < stop; ++i) {
            const int index = 2 * int(i % capacity);
            const float mix = i - start < blend ? float(i - start + 1) / blend : 1.f;
            for (int ch = 0; ch < 2; ++ch) {
                outgoing[index + ch] = tails[2 * (i - first) + ch];
                float& sample = samples[index + ch];
                const float value = data[2 * (i - first) + ch];
                sample = mix == 1 ? value : sample + mix * (value - sample);
            }
        }
        end = std::max(stop, cursor);
        finished = last;
        return first;
    }
};
