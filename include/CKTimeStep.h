#pragma once

#include "CKTimeManager.h"

// After CKTimeManager::PreProcess, a fixed-step host can supply the raw
// delta that scripts read. Leave the scaled delta and the clocks alone.
inline void CKSetLastDeltaTimeFree(CKTimeManager& time, float milliseconds)
{
    struct Access : CKTimeManager {
        static void Set(CKTimeManager& manager, float value) {
            manager.*&Access::m_DeltaTimeFree = value;
        }
    };
    Access::Set(time, milliseconds);
}
