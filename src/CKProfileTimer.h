#ifndef CKPROFILETIMER_H
#define CKPROFILETIMER_H

#include <new>
#include <type_traits>

#include "CKTypes.h"
#include "VxTimeProfiler.h"

// A VxTimeProfiler that reads the clock only when it is started: the engine's profiler timers start only while the
// context profiles (CKContext::m_ProfilingEnabled), so a frame without profiling reads no clock for them. A started
// timer is the VxTimeProfiler itself, so the profiler's numbers are the same as before; one never started gives 0,
// so a span that profiling was switched on in the middle of (the Statistics block turns it on from inside a
// behaviour) adds nothing.
class CKProfileTimer {
public:
    explicit CKProfileTimer(CKBOOL start = FALSE) : m_Started(FALSE) {
        if (start)
            Reset();
    }

    // Starts or restarts the timer (VxTimeProfiler::Reset).
    void Reset() {
        if (m_Started) {
            m_Timer.Reset();
        } else {
            new (&m_Timer) VxTimeProfiler();
            m_Started = TRUE;
        }
    }

    // The milliseconds since the start (VxTimeProfiler::Current), 0 if the timer was never started.
    float Current() { return m_Started ? m_Timer.Current() : 0.0f; }

private:
    CKBOOL m_Started;
    // The union never destroys the timer, which is sound only while VxTimeProfiler has nothing to destroy.
    static_assert(std::is_trivially_destructible<VxTimeProfiler>::value, "VxTimeProfiler must be trivially destructible");
    union {
        VxTimeProfiler m_Timer; // constructed by the first Reset only
    };
};

#endif // CKPROFILETIMER_H
