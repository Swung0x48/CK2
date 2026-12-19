#pragma once

#include "CKContext.h"

// A module owns its wire format. Check must be side-effect free. Restore runs
// in a newly prepared, paused context, which the caller discards on failure.
struct CKSnapshotSection {
    CKGUID guid;
    CKDWORD version;
    void *state;
    bool (*capture)(void *, XArray<CKBYTE> &);
    bool (*check)(void *, const CKBYTE *, int);
    bool (*restore)(void *, const CKBYTE *, int);
    // A registered owner can vouch for a reconstructed live handle.
    bool (*ownsHandle)(void *, CKParameter *) = nullptr;
};

enum CKSnapshotResult {
    CK_SNAPSHOT_OK,
    CK_SNAPSHOT_BUSY,
    CK_SNAPSHOT_INVALID,
    CK_SNAPSHOT_TOPOLOGY,
    CK_SNAPSHOT_UNSUPPORTED,
    CK_SNAPSHOT_MODULE,
    CK_SNAPSHOT_LIMIT
};

// Runtime overlay for the same initialized project. Object references are
// indices into its checked, class-ordered object catalog. No pointers on disk.
// The caller supplies a revision identifying the exact assets and script code.
class DLL_EXPORT CKRuntimeSnapshot {
public:
    static CKSnapshotResult Capture(CKContext *context, CKDWORD revision, XArray<CKBYTE> &output,
                                    const CKSnapshotSection *modules = nullptr, int count = 0);
    static CKSnapshotResult Restore(CKContext *context, CKDWORD revision, const CKBYTE *data, int size,
                                    const CKSnapshotSection *modules = nullptr, int count = 0);
};
