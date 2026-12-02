#pragma once
// Thread-safe owner of the reference trace (REF) and whether it is shown.
//
// The GUI replaces it (capture, RFC/AMR load, session restore) while cursor
// readouts, session export and report generation read it; every access goes
// through this class.
#include "hantek/dsp/reference_trace.hpp"

#include <mutex>
#include <utility>

namespace hantek::presentation {

class ReferenceStore {
public:
    [[nodiscard]] dsp::ReferenceTrace snapshot() const {
        std::scoped_lock lock(mutex_);
        return trace_;
    }
    template <class F> decltype(auto) read(F&& f) const {
        std::scoped_lock lock(mutex_);
        return std::forward<F>(f)(std::as_const(trace_));
    }
    template <class F> decltype(auto) update(F&& f) {
        std::scoped_lock lock(mutex_);
        return std::forward<F>(f)(trace_);
    }
    // Replaces the trace and shows it.
    void set(dsp::ReferenceTrace trace, bool enabled = true) {
        std::scoped_lock lock(mutex_);
        trace_ = std::move(trace);
        enabled_ = enabled;
    }
    void clear() { set({}, false); }

    [[nodiscard]] bool enabled() const {
        std::scoped_lock lock(mutex_);
        return enabled_;
    }
    // Returns whether the flag changed.
    bool set_enabled(bool enabled) {
        std::scoped_lock lock(mutex_);
        return std::exchange(enabled_, enabled) != enabled;
    }

private:
    mutable std::mutex mutex_;
    dsp::ReferenceTrace trace_{};
    bool enabled_{false};
};

} // namespace hantek::presentation
