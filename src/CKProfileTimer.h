#ifndef CKPROFILETIMER_H
#define CKPROFILETIMER_H

#include <new>

#include "CKTypes.h"
#include "VxTimeProfiler.h"

// If profiling starts during a callback, the enclosing span has no start time.
class CKProfileTimer {
public:
    explicit CKProfileTimer(CKBOOL start = FALSE) : m_Started(FALSE) {
        if (start)
            Reset();
    }

    ~CKProfileTimer() {
        if (m_Started)
            m_Timer.~VxTimeProfiler();
    }

    CKProfileTimer(const CKProfileTimer &) = delete;
    CKProfileTimer &operator=(const CKProfileTimer &) = delete;

    void Reset() {
        if (m_Started) {
            m_Timer.Reset();
        } else {
            new (&m_Timer) VxTimeProfiler();
            m_Started = TRUE;
        }
    }

    float Current() { return m_Started ? m_Timer.Current() : 0.0f; }

private:
    CKBOOL m_Started;
    union {
        VxTimeProfiler m_Timer; // constructed by the first Reset only
    };
};

#endif // CKPROFILETIMER_H
