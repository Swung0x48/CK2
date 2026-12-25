#include "CKRuntimeSnapshot.h"
#include "CKAll.h"
#include "CKDebugContext.h"
#include "CKObjectManager.h"

namespace {
constexpr int MaxBytes = 32 * 1024 * 1024;
constexpr int MaxEntries = 262144;
constexpr CKDWORD Format = 0x32534b43; // CKS2, little endian

bool Ready(CKContext *ctx) {
    return ctx && !ctx->m_Init && !ctx->m_InLoad && !ctx->m_InClearAll && !ctx->m_Saving &&
           !ctx->m_CurrentManager && !ctx->m_DeferDestroyObjects && !ctx->GetDebugContext()->InDebug;
}

bool ModulesValid(const CKSnapshotSection *modules, int count) {
    if (count < 0 || count > 256 || (count && !modules)) return false;
    for (int i = 0; i < count; ++i) {
        const auto &m = modules[i];
        if (!m.version || !m.capture || !m.restore || !m.check) return false;
        for (int j = 0; j < i; ++j)
            if (modules[j].guid == m.guid) return false;
    }
    return true;
}

CKDWORD Checksum(const CKBYTE *bytes, int size) {
    return CKComputeDataCRC(reinterpret_cast<const char *>(bytes), size);
}
}

class CKSnapshotCodec {
    CKContext *ctx;
    XArray<CKBYTE> *out;
    const CKBYTE *input;
    int limit, pos = 0;
    bool apply;
    CKSnapshotResult status = CK_SNAPSHOT_OK;
    XObjectPointerArray objects;
    XSHashTable<int, CK_ID> indices;
    XArray<CKMessage *> messages;
    const CKSnapshotSection *sections = nullptr;
    int sectionCount = 0;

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
        int *index = indices.FindPtr(object->GetID());
        if (!index) Fail(CK_SNAPSHOT_TOPOLOGY);
        return index ? *index : 0;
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
    void List(XObjectPointerArray &list, CK_CLASSID type, CKBehavior *owner = nullptr) {
        int count = Count(list.Size());
        if (apply) list.Resize(0);
        for (int i = 0; i < count && Good(); ++i) {
            auto *object = Ref(out ? list[i] : nullptr, type);
            if (owner && object && !owner->m_GraphData->m_SubBehaviorLinks.IsHere(object))
                Fail(CK_SNAPSHOT_TOPOLOGY);
            if (apply) list.PushBack(object);
        }
    }

    void Parameter(CKParameter *parameter) {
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

    void Object(CKObject *object) {
        CK_CLASSID type = object->GetClassID();
        if (type == CKCID_SCENE) {
            auto *scene = static_cast<CKScene *>(object);
            Expect(scene->GetObjectCount());
            for (auto it = scene->GetObjectIterator(); Good() && !it.End(); it++) {
                auto *member = Ref(out ? ctx->GetObject(it.GetObjectID()) : nullptr, CKCID_SCENEOBJECT);
                auto *desc = scene->GetSceneObjectDesc(static_cast<CKSceneObject *>(member));
                if (!desc) return Fail(CK_SNAPSHOT_TOPOLOGY);
                CKDWORD active = Value(desc->IsActive());
                if (active & ~CK_SCENEOBJECT_ACTIVE) return Fail(CK_SNAPSHOT_INVALID);
                // Schedule() restores the queues. Activate() would enqueue callbacks twice.
                if (apply) desc->m_Flags = (desc->m_Flags & ~CK_SCENEOBJECT_ACTIVE) | active;
            }
        }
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
            if (bits & ~runtime) return Fail(CK_SNAPSHOT_INVALID);
            if (apply) b->m_Flags = (b->m_Flags & ~runtime) | bits;
            Expect(b->m_GraphData ? 1 : 0);
            if (b->m_GraphData) {
                if (b->m_GraphData->m_BehaviorIteratorIndex) return Fail(CK_SNAPSHOT_BUSY);
                List(b->m_GraphData->m_Links, CKCID_BEHAVIORLINK, b);
            }
        } else if (type == CKCID_BEHAVIORLINK) {
            auto *link = static_cast<CKBehaviorLink *>(object);
            Expect(Index(link->m_InIO));
            Expect(Index(link->m_OutIO));
            int delay = Value(int(link->m_ActivationDelay));
            int initial = Value(int(link->m_InitialActivationDelay));
            if (short(delay) != delay || short(initial) != initial) return Fail(CK_SNAPSHOT_INVALID);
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
        } else if (CKIsChildClassOf(type, CKCID_BEOBJECT)) {
            auto *be = static_cast<CKBeObject *>(object);
            Field(be->m_Waiting);
            Expect(be->GetScriptCount());
            for (int i = 0; i < be->GetScriptCount(); ++i) Expect(Index(be->GetScript(i)));
        }
    }

    void Schedule() {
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

    CKMessage *Message(CKMessage *source) {
        int index = out ? messages.GetPosition(source) : -1;
        index = Value(index);
        if (index >= 0 && index < messages.Size()) return messages[index];
        if (index != -1 || messages.Size() >= MaxEntries || (out && !source)) {
            Fail(CK_SNAPSHOT_INVALID);
            return nullptr;
        }
        CKMessage *message = out ? source : (apply ? new CKMessage(ctx) : nullptr);
        messages.PushBack(message);
        int type = Value(out ? int(source->m_MessageType) : 0);
        int mode = Value(out ? int(source->m_SendingType) : 0);
        if (type < 0 || type >= ctx->GetMessageManager()->GetMessageTypeCount() ||
            mode < CK_MESSAGE_BROADCAST || mode > CK_MESSAGE_GROUP) {
            Fail(CK_SNAPSHOT_INVALID);
            return nullptr;
        }
        auto *sender = Ref(out ? source->GetSender() : nullptr, CKCID_BEOBJECT, true);
        if (apply) {
            message->m_Sender = CKOBJID(sender);
            message->m_MessageType = type;
            message->m_SendingType = CK_MESSAGE_SENDINGTYPE(mode);
        }
        if (mode == CK_MESSAGE_BROADCAST) {
            int cid = Value(out ? int(source->m_BroadcastCid) : 0);
            if (!CKIsChildClassOf(cid, CKCID_BEOBJECT)) Fail(CK_SNAPSHOT_INVALID);
            if (apply) message->m_BroadcastCid = cid;
        } else {
            auto *recipient = Ref(out ? source->GetRecipient() : nullptr, CKCID_BEOBJECT);
            if (apply) message->m_Recipient = CKOBJID(recipient);
        }
        int count = Count(out ? source->GetParameterCount() : 0);
        for (int i = 0; i < count && Good(); ++i) {
            auto *p = Ref(out ? source->GetParameter(i) : nullptr, CKCID_PARAMETER);
            if (p && p->GetObjectFlags() & CK_PARAMETEROUT_DELETEAFTERUSE) Fail(CK_SNAPSHOT_UNSUPPORTED);
            if (apply && p) message->AddParameter(static_cast<CKParameter *>(p), FALSE);
        }
        return message;
    }

    void Queues() {
        auto *m = ctx->GetMessageManager();
        Expect(m->GetMessageTypeCount());
        if (apply) m->OnCKReset();
        for (int i = 0; i < m->GetMessageTypeCount() && Good(); ++i) {
            Identity(m->GetMessageTypeName(i));
            auto *&list = m->m_MsgWaitingList[i];
            int count = Count(list ? list->Size() : 0);
            if (apply && count && !list) list = new CKWaitingObjectArray;
            for (int j = 0; j < count && Good(); ++j) {
                CKWaitingObject item = {};
                if (out) item = (*list)[j];
                item.m_BeObject = static_cast<CKBeObject *>(Ref(item.m_BeObject, CKCID_BEOBJECT, true));
                item.m_Behavior = static_cast<CKBehavior *>(Ref(item.m_Behavior, CKCID_BEHAVIOR));
                item.m_Output = static_cast<CKBehaviorIO *>(Ref(item.m_Output, CKCID_BEHAVIORIO, true));
                if (item.m_Output && item.m_Output->GetOwner() != item.m_Behavior) Fail(CK_SNAPSHOT_TOPOLOGY);
                if (apply) list->PushBack(item);
            }
        }
        auto &pending = m->m_ReceivedMsgThisFrame;
        int count = Count(pending.Size());
        for (int i = 0; i < count && Good(); ++i) {
            auto *msg = Message(out ? pending[i] : nullptr);
            if (apply && msg) {
                msg->AddRef();
                pending.PushBack(msg);
            }
        }
        auto &last = m->m_LastFrameObjects;
        count = Count(last.Size());
        for (int i = 0; i < count && Good(); ++i) {
            auto *be = static_cast<CKBeObject *>(Ref(out ? last[i] : nullptr, CKCID_BEOBJECT));
            if (!be) break;
            if (apply) last.PushBack(be);
            int length = Count(be->GetLastFrameMessageCount());
            for (int j = 0; j < length && Good(); ++j) {
                auto *msg = Message(out ? be->GetLastFrameMessage(j) : nullptr);
                if (apply && msg) be->AddLastFrameMessage(msg);
            }
        }
        if (apply) for (auto *message : messages) message->Release();
    }

    void Clock() {
        auto *time = ctx->GetTimeManager();
        Field(ctx->m_RandomState);
        Field(time->m_MainTickCount);
        Field(time->m_PlayTime);
        // No elapsed frame exists before the first PreProcess.
        float delta = out && time->m_MainTickCount ? time->m_DeltaTime : 0.0f;
        float freeDelta = out && time->m_MainTickCount ? time->m_DeltaTimeFree : 0.0f;
        Field(delta);
        Field(freeDelta);
        Field(time->m_TimeScaleFactor);
        Field(time->m_MaximumDeltaTime);
        Field(time->m_MinimumDeltaTime);
        // CKS1 reserved this slot for a clock override. Only accept native timing.
        if (Value(-1.0f) != -1.0f) Fail(CK_SNAPSHOT_UNSUPPORTED);
        if (apply) {
            time->m_DeltaTime = delta;
            time->m_DeltaTimeFree = freeDelta;
            ctx->m_Reseted = FALSE;
            ctx->m_BehaviorContext.DeltaTime = time->m_DeltaTime;
            time->m_CurrentTime = time->m_LastTime = time->m_StartupChrono.Current();
            time->ResetChronos(TRUE, TRUE);
        }
    }

public:
    CKSnapshotCodec(CKContext *context, XArray<CKBYTE> *output, const CKBYTE *bytes, int size, bool publish)
        : ctx(context), out(output), input(bytes), limit(size), apply(publish) {}

    CKSnapshotResult Run(CKDWORD revision, const CKSnapshotSection *modules, int count) {
        sections = modules;
        sectionCount = count;
        Expect(Format);
        Expect(revision);
        Expect(count);
        ctx->m_ObjectManager->GetObjectListByType(CKCID_OBJECT, objects, TRUE);
        Expect(objects.Size());
        for (int i = 0; i < objects.Size() && Good(); ++i) {
            CKObject *obj = objects[i];
            indices.Insert(obj->GetID(), i+1, FALSE);
            Expect(obj->GetClassID());
            Identity(obj->GetName());
        }
        Expect(Index(ctx->GetCurrentLevel()));
        Expect(Index(ctx->GetCurrentScene()));
        if (!Good()) return status;
        Clock();
        for (int i = 0; i < objects.Size() && Good(); ++i) Object(objects[i]);
        if (Good()) Schedule();
        if (Good()) Queues();
        for (int i = 0; i < count && Good(); ++i) {
            auto &m = modules[i];
            Expect(m.guid.d1);
            Expect(m.guid.d2);
            Expect(m.version);
            XArray<CKBYTE> payload;
            if (out && !m.capture(m.state, payload)) return CK_SNAPSHOT_UNSUPPORTED;
            int length = Value(payload.Size());
            if (!Good()) break;
            if (length < 0 || length > limit - pos) return CK_SNAPSHOT_INVALID;
            if (out) Bytes(payload.Begin(), length, false);
            else {
                auto consume = apply ? m.restore : m.check;
                if (!consume(m.state, input + pos, length)) return CK_SNAPSHOT_MODULE;
                pos += length;
            }
        }
        if (!out && pos != limit) Fail(CK_SNAPSHOT_INVALID);
        return status;
    }
};

CKSnapshotResult CKRuntimeSnapshot::Capture(CKContext *context, CKDWORD revision, XArray<CKBYTE> &output,
                                           const CKSnapshotSection *modules, int count) {
    if (!Ready(context)) return CK_SNAPSHOT_BUSY;
    if (!revision || !ModulesValid(modules, count)) return CK_SNAPSHOT_INVALID;
    XArray<CKBYTE> scratch;
    CKSnapshotCodec writer(context, &scratch, nullptr, MaxBytes - 4, false);
    auto result = writer.Run(revision, modules, count);
    if (result != CK_SNAPSHOT_OK) return result;
    CKDWORD crc = Checksum(scratch.Begin(), scratch.Size());
    scratch.Expand(4);
    memcpy(scratch.Begin() + scratch.Size() - 4, &crc, 4);
    output.Swap(scratch);
    return CK_SNAPSHOT_OK;
}

CKSnapshotResult CKRuntimeSnapshot::Restore(CKContext *context, CKDWORD revision, const CKBYTE *data, int size,
                                           const CKSnapshotSection *modules, int count) {
    if (!Ready(context) || context->IsPlaying()) return CK_SNAPSHOT_BUSY;
    if (!data || size < 20 || size > MaxBytes || !revision || !ModulesValid(modules, count))
        return CK_SNAPSHOT_INVALID;
    CKDWORD crc;
    memcpy(&crc, data + size - 4, 4);
    if (crc != Checksum(data, size - 4)) return CK_SNAPSHOT_INVALID;
    CKSnapshotCodec validate(context, nullptr, data, size - 4, false);
    auto result = validate.Run(revision, modules, count);
    if (result != CK_SNAPSHOT_OK) return result;
    CKSnapshotCodec restore(context, nullptr, data, size - 4, true);
    return restore.Run(revision, modules, count);
}
