// The script half of CKRuntimeSnapshot, for the script classes of this library.

#include "CKSnapshotCodec.h"

const CKDWORD CKSnapshotCodec::Format = 0x32534b43; // CKS2, little endian

bool CKSnapshotCodec::Script(CKObject *object) {
    CK_CLASSID type = object->GetClassID();
    if (type == CKCID_BEHAVIOR) {
        auto *b = static_cast<CKBehavior *>(object);
        Expect(Index(b->GetOwner()));
        Expect(Index(b->GetParent()));
        Expect(b->GetPrototypeGuid().d1);
        Expect(b->GetPrototypeGuid().d2);
        Expect(b->m_Priority);
        constexpr CKDWORD runtime = CKBEHAVIOR_ACTIVE | CKBEHAVIOR_WAITSFORMESSAGE |
            CKBEHAVIOR_EXECUTEDLASTFRAME | CKBEHAVIOR_DEACTIVATENEXTFRAME |
            CKBEHAVIOR_RESETNEXTFRAME | CKBEHAVIOR_ACTIVATENEXTFRAME;
        Expect(b->m_Flags & ~runtime);
        CKDWORD bits = Value(b->m_Flags & runtime);
        if (bits & ~runtime) return Fail(CK_SNAPSHOT_INVALID), true;
        if (apply) b->m_Flags = (b->m_Flags & ~runtime) | bits;
        Expect(b->m_GraphData ? 1 : 0);
        if (b->m_GraphData) {
            if (b->m_GraphData->m_BehaviorIteratorIndex) return Fail(CK_SNAPSHOT_BUSY), true;
            List(b->m_GraphData->m_Links, CKCID_BEHAVIORLINK, &b->m_GraphData->m_SubBehaviorLinks);
        }
    } else if (type == CKCID_BEHAVIORLINK) {
        auto *link = static_cast<CKBehaviorLink *>(object);
        Expect(Index(link->m_InIO));
        Expect(Index(link->m_OutIO));
        int delay = Value(int(link->m_ActivationDelay));
        int initial = Value(int(link->m_InitialActivationDelay));
        if (short(delay) != delay || short(initial) != initial) return Fail(CK_SNAPSHOT_INVALID), true;
        Field(link->m_OldFlags);
        if (apply) {
            link->m_ActivationDelay = short(delay);
            link->m_InitialActivationDelay = short(initial);
        }
    } else if (type == CKCID_BEHAVIORIO) {
        auto *io = static_cast<CKBehaviorIO *>(object);
        Expect(Index(io->GetOwner()));
        Expect(io->GetType());
        int active = Value(io->IsActive() ? 1 : 0);
        if (apply) io->Activate(active);
    } else if (CKIsChildClassOf(type, CKCID_PARAMETER)) {
        Parameter(static_cast<CKParameter *>(object));
    } else {
        return false;
    }
    return true;
}

void CKSnapshotCodec::Parameter(CKParameter *parameter) {
    CKGUID guid = parameter->GetGUID();
    Expect(guid.d1);
    Expect(guid.d2);
    int size = parameter->GetDataSize();
    Expect(size);
    if (!size || !Good()) return;
    void *value = parameter->CKParameter::GetReadDataPtr(FALSE);
    if (!value) return Fail(CK_SNAPSHOT_UNSUPPORTED);
    if (guid == CKPGUID_POINTER) {
        if (size != sizeof(void *)) return Fail(CK_SNAPSHOT_UNSUPPORTED);
        void *handle = nullptr;
        memcpy(&handle, value, sizeof(handle));
        Expect(handle ? 1 : 0);
        if (!handle) return;
        for (int i = 0; i < sectionCount; ++i) {
            const auto &module = sections[i];
            if (module.ownsHandle && module.ownsHandle(module.state, parameter)) {
                Expect(i);
                return;
            }
        }
        return Fail(CK_SNAPSHOT_UNSUPPORTED);
    }
    if (parameter->GetParameterClassID() && size == sizeof(CK_ID)) {
        CK_ID id;
        memcpy(&id, value, sizeof(id));
        CKObject *target = ctx->GetObject(id);
        if (out && id && !target) return Fail(CK_SNAPSHOT_TOPOLOGY);
        target = Ref(target, parameter->GetParameterClassID(), true);
        id = CKOBJID(target);
        if (apply) memcpy(value, &id, sizeof(id));
        return;
    }
    // Unknown local types can hold native handles, e.g. a spring or a FIFO.
    // Never treat an arbitrary pointer-sized parameter as an integer.
    auto *desc = parameter->GetParameterType();
    if (!desc || !desc->Valid || desc->DeleteFunction || desc->SaveLoadFunction ||
        desc->Saver_Manager.IsValid() || desc->CreatorDll || guid == CKPGUID_VOIDBUF ||
        guid == CKPGUID_PARAMETERTYPE || ctx->GetParameterManager()->IsDerivedFrom(guid, CKPGUID_POINTER))
        return Fail(CK_SNAPSHOT_UNSUPPORTED);
    if (guid == CKPGUID_STRING && size > 0 && size <= limit - pos &&
        (out ? static_cast<CKBYTE *>(value)[size-1] : input[pos+size-1]) != 0)
        return Fail(CK_SNAPSHOT_INVALID);
    Bytes(value, size, apply);
}

void CKSnapshotCodec::Schedule() {
    auto *manager = ctx->GetBehaviorManager();
    List(manager->m_BeObjects, CKCID_BEOBJECT);
    List(manager->m_Behaviors, CKCID_BEHAVIOR);
    Field(manager->m_BehaviorMaxIteration);
    auto &next = manager->m_BeObjectNextFrame;
    int count = Count(next.Size());
    if (apply) next.Clear();
    auto it = next.Begin();
    for (int i = 0; i < count && Good(); ++i) {
        auto *be = Ref(out ? ctx->GetObject(it.GetKey()) : nullptr, CKCID_BEOBJECT);
        int action = Value(out ? *it : 0);
        if (out) ++it;
        if (apply && be) next.Insert(be->GetID(), action, FALSE);
    }
}
