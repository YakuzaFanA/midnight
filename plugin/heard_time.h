#pragma once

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
    double seconds() const { return heard_; }

private:
    double lastPosition_ = 0;
    double heard_ = 0;
};
