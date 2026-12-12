// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <mutex>

// An OFF followed by an ON must invalidate work even if both notifications
// arrived during a single blocking WinRT operation.
struct UkePenRadioInterrupted {};

class UkePenRadioPower {
public:
    void SetDisplay(bool on)
    {
        std::lock_guard<std::mutex> guard(lock_);
        if (on != on_) {
            on_ = on;
            ++generation_;
        }
    }

    uint64_t Begin()
    {
        std::lock_guard<std::mutex> guard(lock_);
        if (!on_) throw UkePenRadioInterrupted{};
        return generation_;
    }

    void Check(uint64_t generation)
    {
        std::lock_guard<std::mutex> guard(lock_);
        RequireCurrent(generation);
    }

    template<typename Start>
    auto Await(uint64_t generation, Start start)
    {
        // Only submitting the operation is serialized with display changes.
        // Windows can keep a connection request pending for several seconds.
        auto op = [&] {
            std::lock_guard<std::mutex> guard(lock_);
            RequireCurrent(generation);
            return start();
        }();
        auto result = op.get();
        Check(generation);
        return result;
    }

private:
    void RequireCurrent(uint64_t generation) const
    {
        if (!on_ || generation != generation_) throw UkePenRadioInterrupted{};
    }

    std::mutex lock_;
    uint64_t generation_ = 0;
    bool on_ = false;
};
