#pragma once

#include <cmath>

struct HeardTime {
    void Reset(double position)
    {
        lastPosition_ = position;
        heard_ = 0;
    }

    void Tick(double position)
    {
        const double elapsed = position - lastPosition_;
        if (elapsed > 0 && elapsed <= 2)
            heard_ += elapsed;
        lastPosition_ = position;
    }

    void Seek(double position) { lastPosition_ = position; }

    // Position is sampled every half second, so a song that played to its end was last seen up to a tick before it
    void ReachedEnd(double duration)
    {
        if (std::isfinite(duration) && lastPosition_ < duration && duration - lastPosition_ <= kTickSlack) {
            heard_ += duration - lastPosition_;
            lastPosition_ = duration;
        }
    }
    double seconds() const { return heard_; }

private:
    static constexpr double kTickSlack = 0.75;  // the 500 ms tick timer, plus some lateness
    double lastPosition_ = 0;
    double heard_ = 0;
};
