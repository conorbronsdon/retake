#pragma once

// Offline comparison only. One gain per transverse mode, upstream of the
// existing radiation filters. String coordinates and force use no weights.
#ifdef CHIMERAX_PIANO_HARNESS
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace chimerax::dsp::piano_model::voicing {

struct BassEnvelopes {
    static constexpr int first = 30, keys = 18, partials = 64;
    static constexpr std::array<double, 16> ms{
        0, 8, 16, 24, 36, 52, 72, 100, 140, 188, 248, 316, 404, 512, 644, 800
    };
    using Row = std::array<double, partials>;
    using Curve = std::array<Row, ms.size()>;
    using Key = std::array<Curve, 3>;
    std::array<Key, keys> values{};
    bool enabled = false;

    explicit BassEnvelopes(const unsigned char (&data)[keys * 3 * ms.size() * partials]) noexcept {
        size_t index = 0;
        std::array<double, 241> gain{};
        for (size_t j = 0; j < gain.size(); ++j)
            gain[j] = std::pow(10., (double(j) - 120.) / 100.);
        for (auto& key : values) for (auto& curve : key) for (auto& row : curve) {
            for (double& value : row) {
                const auto code = data[index++];
                if (code > 240) return;
                value = gain[code];
            }
        }
        enabled = true;
    }
};

#include "keys3.hpp"
inline const BassEnvelopes bassEnvelopes{bassFit};
inline const BassEnvelopes upperEnvelopes{upperFit};

template<size_t Capacity>
struct PartialGains {
    using Table = BassEnvelopes;
    static_assert(Capacity >= Table::partials);
    std::array<double, Capacity> gain;
    Table::Row left{}, right{};
    const Table::Curve* low = nullptr;
    const Table::Curve* high = nullptr;
    double weight = 0;
    size_t next = 0;

    PartialGains() noexcept { gain.fill(1.); }

    void read(size_t index, Table::Row& out) const noexcept {
        const auto& a = (*low)[index];
        const auto& b = (*high)[index];
        for (size_t i = 0; i < out.size(); ++i)
            out[i] = a[i] + weight * (b[i] - a[i]);
    }

    void strike(int note, double velocity, bool ringing) noexcept {
        const int offset = note - Table::first;
        if (offset < 0 || offset >= 2 * Table::keys) return;
        const auto& bank = offset < Table::keys ? bassEnvelopes : upperEnvelopes;
        if (!bank.enabled) return;
        const auto& key = bank.values[offset % Table::keys];
        const double touch = std::clamp(velocity * 127., 48., 108.);
        low = &key[touch < 74 ? 0 : 1];
        high = low + 1;
        weight = touch < 74 ? (touch - 48) / 26 : (touch - 74) / 34;
        // A re-attack must not step the gain of an already ringing wire.
        if (ringing) std::copy_n(gain.begin(), Table::partials, left.begin());
        else read(0, left);
        next = 1;
        read(next, right);
    }

    void advance(double age) noexcept {
        if (next == 0) return;
        const double time = age * 1000;
        while (time >= Table::ms[next]) {
            left = right;
            if (++next == Table::ms.size()) {
                std::copy(left.begin(), left.end(), gain.begin());
                next = 0;
                return;
            }
            read(next, right);
        }
        const double start = Table::ms[next - 1];
        const double blend = (time - start) / (Table::ms[next] - start);
        for (size_t i = 0; i < left.size(); ++i)
            gain[i] = left[i] + blend * (right[i] - left[i]);
    }
};

} // namespace chimerax::dsp::piano_model::voicing
#endif
