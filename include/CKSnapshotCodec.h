#pragma once

#include "CKRuntimeSnapshot.h"
#include "CKAll.h"

// Inside CKRuntimeSnapshot: one walk over the project that writes a snapshot,
// checks one or restores it, always in the same order. Not for users of it.
//
// What it does for the classes of scripts (CKBehavior, CKBehaviorIO,
// CKBehaviorLink, CKParameter and those made of it, CKBehaviorManager) is the
// script half, in a source file of its own (CKSnapshotScripts.cpp). A build
// with other implementations of these classes replaces that file with them.
class CKSnapshotCodec {
public:
    CKSnapshotCodec(CKContext *context, XArray<CKBYTE> *output, const CKBYTE *bytes, int size, bool publish)
        : ctx(context), out(output), input(bytes), limit(size), apply(publish) {}

    CKSnapshotResult Run(CKDWORD revision, const CKSnapshotSection *modules, int count);

private:
    // ---- The script half

    // The first word of a snapshot. Another script half writes other bytes, so
    // it has a word of its own.
    static const CKDWORD Format;
    // Whether the object is of a class of scripts, and then its state.
    bool Script(CKObject *object);
    void Parameter(CKParameter *parameter);
    // What the behavior manager has for the next frame.
    void Schedule();

    // ---- The other half

    void Clock();
    void Object(CKObject *object);
    CKMessage *Message(CKMessage *source);
    void Queues();

    // ---- For both

    static constexpr int MaxEntries = 262144;

    bool Good() const { return status == CK_SNAPSHOT_OK; }
    void Fail(CKSnapshotResult error) { if (Good()) status = error; }

    // Transfer into temporaries during both read passes. Only the last pass
    // may publish values to the staged world.
    void Bytes(void *value, int length, bool writeBack) {
        if (!Good()) return;
        if (length < 0 || length > limit - pos || (length && !value)) {
            Fail(out ? CK_SNAPSHOT_LIMIT : CK_SNAPSHOT_INVALID);
            return;
        }
        if (length) {
            if (out) {
                out->Expand(length);
                memcpy(out->Begin() + pos, value, length);
            } else if (writeBack) memcpy(value, input + pos, length);
            pos += length;
        }
    }

    template<class T> T Value(T value) {
        static_assert(sizeof(T) == 4, "Expected 32-bit wire value");
        Bytes(&value, 4, true);
        return value;
    }
    template<class T> void Field(T &field) {
        T result = Value(field);
        if (apply) field = result;
    }
    void Expect(CKDWORD expected) {
        if (Value(expected) != expected) Fail(CK_SNAPSHOT_TOPOLOGY);
    }
    void Identity(const char *name) {
        if (!name) name = "";
        int length = int(strlen(name));
        Expect(length);
        if (!out && Good() && (length > limit - pos || memcmp(input + pos, name, length)))
            Fail(CK_SNAPSHOT_TOPOLOGY);
        Bytes(const_cast<char *>(name), length, false);
    }
    int Count(int current) {
        int count = Value(current);
        if (count < 0 || count > MaxEntries) Fail(CK_SNAPSHOT_LIMIT);
        return Good() ? count : 0;
    }
    int Index(CKObject *object) {
        if (!object) return 0;
        const CK_ID number = object->GetID();
        const int index = number < CK_ID(places.Size()) ? places[number] : 0;
        if (!index) Fail(CK_SNAPSHOT_TOPOLOGY);
        return index;
    }
    CKObject *Ref(CKObject *source, CK_CLASSID type, bool optional = false) {
        int index = Value(out ? Index(source) : 0);
        if (!index && optional) return nullptr;
        if (!Good() || index <= 0 || index > objects.Size() || !CKIsChildClassOf(objects[index-1], type)) {
            Fail(CK_SNAPSHOT_TOPOLOGY);
            return nullptr;
        }
        return objects[index-1];
    }
    // Restores the list too. Its objects have to be in `among`, if that is given.
    void List(XObjectPointerArray &list, CK_CLASSID type, XObjectPointerArray *among = nullptr) {
        int count = Count(list.Size());
        if (apply) list.Resize(0);
        for (int i = 0; i < count && Good(); ++i) {
            auto *object = Ref(out ? list[i] : nullptr, type);
            if (among && object && !among->IsHere(object)) Fail(CK_SNAPSHOT_TOPOLOGY);
            if (apply) list.PushBack(object);
        }
    }

    CKContext *ctx;
    XArray<CKBYTE> *out; // null while reading
    const CKBYTE *input;
    int limit, pos = 0;
    bool apply; // the last pass, which restores
    CKSnapshotResult status = CK_SNAPSHOT_OK;
    XObjectPointerArray objects;
    XArray<int> places; // by number, 1 + the object's place in objects; 0 for a number without an object
    XArray<CKMessage *> messages;
    const CKSnapshotSection *sections = nullptr;
    int sectionCount = 0;
};
