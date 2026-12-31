#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace temposync {
inline double clamp(double x, double lo, double hi) { return std::max(lo, std::min(x, hi)); }
struct Grid {
    double period = 0.0, anchor = 0.0, stamp = 0.0, confidence = 0.0;
    bool valid() const { return std::isfinite(period) && std::isfinite(anchor) && period > 0.0 && confidence > 0.0; }
    double bpm(double sr) const { return valid() ? 60.0 * sr / period : 0.0; }
};

// Independent onset detector: independent of audio block size, no allocation.
class OnsetDetector {
    double rate = 48000, fast = 0, slow = 0, af = 0, as = 0, df = 0;
    double last = -1e12;
    bool armed = true;
public:
    void prepare(double sr) {
        rate = sr; af = 1 - std::exp(-1.0 / (rate * .0015));
        as = 1 - std::exp(-1.0 / (rate * .12));
        df = 1 - std::exp(-1.0 / (rate * .015)); reset();
    }
    void reset() { fast = slow = 0; last = -1e12; armed = true; }
    bool process(float amplitude, double time, double sensitivity) {
        const double a = std::min(4.0, std::abs(double(amplitude)));
        if (!std::isfinite(a)) return false;
        fast += (a - fast) * (a > fast ? af : df);
        slow += (a - slow) * as;
        const double floor = .0009 + .013 * (1.0 - sensitivity);
        const double threshold = slow * (3.4 - 1.55 * sensitivity) + floor;
        const bool active = fast > threshold;
        if (!active) armed = true;
        if (active && armed && time - last >= rate * .065) {
            armed = false; last = time; return true;
        }
        return false;
    }
};

// Beat estimation from a rolling onset-interval histogram. Half/double tempo
// can be ambiguous; confidence is a regularity heuristic, not a probability.
class BeatTracker {
    static constexpr size_t capacity = 24;
    std::array<double, capacity> events{};
    size_t count = 0;
    double sampleRate = 48000;
    Grid grid{};
public:
    void prepare(double sr) { sampleRate = sr; reset(); }
    void reset() { count = 0; grid = {}; }
    Grid snapshot(double now) const {
        auto g = grid;
        if (!g.valid() || now - g.stamp > std::max(g.period * 5.0, sampleRate * 3.0)
            || now < g.stamp - sampleRate * .5) return {};
        return g;
    }
    void onset(double t) {
        if (count && (t <= events[count - 1] || t - events[count - 1] > sampleRate * 4.0)) reset();
        if (count == capacity) {
            std::move(events.begin() + 1, events.end(), events.begin()); --count;
        }
        events[count++] = t;
        if (count < 4) return;
        double best = -1, bestBpm = 0, totalWeight = 0;
        const size_t first = count > 17 ? count - 17 : 1;
        for (size_t i = first; i < count; ++i) totalWeight += 0.7 + 0.3 * double(i) / count;
        for (int halfBpm = 80; halfBpm <= 480; ++halfBpm) {
            const double bpm = halfBpm * .5, beat = 60.0 * sampleRate / bpm;
            double score = 0;
            for (size_t i = first; i < count; ++i) {
                const double r = (events[i] - events[i-1]) / beat;
                auto match = [r](double target, double weight) {
                    const double e = std::abs(r - target);
                    return weight * std::max(0.0, 1.0 - e / .12);
                };
                double vote = std::max({match(.25,.47), match(.5,.72), match(1.,1.),
                    match(1.5,.48), match(2.,.62), match(3.,.40), match(4.,.32)});
                score += vote * (.7 + .3 * double(i) / count);
            }
            // Mild continuity/tempo prior resolves close octave ties only.
            score /= std::max(1.0, totalWeight);
            score -= .018 * std::abs(std::log2(bpm / 120.0));
            if (grid.valid()) score -= .06 * std::min(1.0, std::abs(std::log2(bpm / grid.bpm(sampleRate))));
            if (score > best) { best = score; bestBpm = bpm; }
        }
        if (best < .38) return;
        double target = sampleRate * 60.0 / bestBpm;
        if (!grid.valid() || std::abs(target / grid.period - 1.0) > .18) {
            grid = {target, t, t, clamp(best, 0.0, 1.0)};
        } else {
            // Maintain beat phase while adapting the estimated period slowly.
            const double n = std::round((t - grid.anchor) / grid.period);
            const double predicted = grid.anchor + n * grid.period;
            const double error = t - predicted;
            const double newPeriod = grid.period + .18 * (target - grid.period);
            if (std::abs(error) < .16 * grid.period)
                grid.anchor = predicted + error * .22;
            else
                grid.anchor = predicted;
            grid.period = newPeriod; grid.stamp = t;
            grid.confidence = clamp(best, 0.0, 1.0);
        }
    }
};

// A process-local group with exactly one writer. All fields atomic; readers
// use a bounded sequence check rather than locking the real-time thread.
class SharedGrid {
    std::atomic<uintptr_t> owner{0};
    std::atomic<uint64_t> sequence{0};
    std::atomic<double> period{0}, anchor{0}, stamp{0}, confidence{0};
public:
    bool claim(uintptr_t id) {
        auto current = owner.load();
        if (current == id) return true;
        if (current != 0) return false;
        return owner.compare_exchange_strong(current, id);
    }
    void publish(uintptr_t id, Grid g) {
        if (owner.load() != id) return;
        sequence.fetch_add(1);
        period.store(g.period); anchor.store(g.anchor);
        stamp.store(g.stamp); confidence.store(g.confidence);
        sequence.fetch_add(1);
    }
    void release(uintptr_t id) {
        if (owner.load() == id) {
            publish(id, {});
            owner.store(0);
        }
    }
    bool read(Grid& g) const {
        for (int attempt = 0; attempt < 3; ++attempt) {
            const auto a = sequence.load();
            if (a & 1) continue;
            Grid v{period.load(), anchor.load(), stamp.load(), confidence.load()};
            const auto b = sequence.load();
            if (a == b && !(b & 1) && owner.load() != 0 && v.valid()) { g = v; return true; }
        }
        g = {}; return false;
    }
};

struct CorrectionSettings {
    double strength = .85, toleranceMs = 12, maxMs = 24;
    int subdivisions = 1;
};
inline double correctionFor(double t, Grid g, double sr, CorrectionSettings s) {
    if (!g.valid() || s.subdivisions < 1 || sr <= 0) return 0;
    const double step = g.period / s.subdivisions;
    const double closest = g.anchor + std::round((t - g.anchor) / step) * step;
    const double error = closest - t;
    const double tolerance = std::max(0.0, s.toleranceMs) * sr / 1000.0;
    const double corrected = std::copysign(std::max(0.0, std::abs(error) - tolerance), error)
                           * clamp(s.strength, 0.0, 1.0);
    const double limit = std::max(0.0, s.maxMs) * sr / 1000.0;
    return clamp(corrected, -limit, limit);
}

// Fixed nominal lookahead, bounded event-triggered dual-tap corrections.
// Crossfades avoid abrupt splices and continuous pitch-modulation. It is not
// a full time-stretch engine; crossfades can still alter dense/tonal material.
class DelayAligner {
    std::array<std::vector<float>, 2> ring;
    size_t pos = 0, size = 0;
    double nominal = 0, current = 0, previous = 0, pending = 0;
    int fade = 0, fadeLength = 1;
    bool hasPending = false;
    float tap(int channel, double delay) const {
        double index = double(pos) - delay;
        if (index < 0) index += double(size);
        const size_t a = static_cast<size_t>(index);
        const size_t b = (a + 1) % size;
        const float f = float(index - double(a));
        return ring[size_t(channel)][a] * (1-f) + ring[size_t(channel)][b] * f;
    }
public:
    void prepare(double sr, double latencyMs = 80.0) {
        nominal = std::round(sr * latencyMs / 1000.0);
        size = size_t(std::ceil(nominal + sr * .080)) + 8;
        for (auto& channel : ring) channel.assign(size, 0.0f);
        reset();
    }
    void reset() {
        for (auto& channel : ring) std::fill(channel.begin(), channel.end(), 0.f);
        pos = 0; current = previous = pending = nominal;
        fade = 0; hasPending = false;
    }
    int latency() const { return int(nominal); }
    void setShift(double samples, int transitionSamples) {
        if (size == 0) return;
        const double target = clamp(nominal + samples, 1.0, double(size - 2));
        if (fade > 0) {
            pending = target; hasPending = true;
            return;
        }
        if (std::abs(target - current) < .5) return;
        previous = current; current = target;
        // Finish the fade before the earliest arriving new event, even at the correction limit.
        fadeLength = std::max(1, std::min(transitionSamples, int(std::min(current, previous) * .66)));
        fade = fadeLength;
    }
    void process(float& left, float& right, int channels, int transitionSamples) {
        if (!size) return;
        ring[0][pos] = left;
        ring[1][pos] = channels > 1 ? right : left;
        const float mix = fade > 0 ? 1.0f - float(fade) / float(fadeLength) : 1.0f;
        left = tap(0, current) * mix + (fade > 0 ? tap(0, previous) * (1 - mix) : 0);
        if (channels > 1) right = tap(1, current) * mix + (fade > 0 ? tap(1, previous) * (1 - mix) : 0);
        pos = (pos + 1) % size;
        if (fade > 0 && --fade == 0 && hasPending) {
            hasPending = false;
            setShift(pending - nominal, transitionSamples);
        }
    }
};
} // namespace temposync
