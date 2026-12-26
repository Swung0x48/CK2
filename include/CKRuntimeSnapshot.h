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

// Makes an object of CreateObjects in the caller's own way, for classes that
// need more than CKContext::CreateObject. The next number the object manager
// gives out is the one wanted. The object gets its name afterwards; here it
// tells which object is meant. Null leaves the object to CreateObject.
struct CKSnapshotObjectMaker {
    void *state;
    CKObject *(*make)(void *, CK_ID number, CK_CLASSID cid, const char *name, CKBOOL dynamic);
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

    // Which objects there are, for a context that has none yet: the number,
    // class, name and owner of each, the order they are listed in and the
    // numbers given out next. Nothing of their contents, so CreateObjects makes
    // them as their constructors leave them. Restore can follow once the
    // contents it checks are there.
    static CKSnapshotResult CaptureObjects(CKContext *context, CKDWORD revision, XArray<CKBYTE> &output);
    // An object the context has already must be the one in the table: same
    // number, same class. A context is changed only if the table fits it; if
    // making the objects fails after that, the caller discards the context.
    static CKSnapshotResult CreateObjects(CKContext *context, CKDWORD revision, const CKBYTE *data, int size,
                                          const CKSnapshotObjectMaker *maker = nullptr);
};
