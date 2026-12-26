#include "CKSnapshotCodec.h"
#include "CKDebugContext.h"
#include "CKObjectManager.h"

namespace {
constexpr int MaxBytes = 32 * 1024 * 1024;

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

void CKSnapshotCodec::Object(CKObject *object) {
    if (Script(object)) return;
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
    if (CKIsChildClassOf(type, CKCID_BEOBJECT)) {
        auto *be = static_cast<CKBeObject *>(object);
        Field(be->m_Waiting);
        Expect(be->GetScriptCount());
        for (int i = 0; i < be->GetScriptCount(); ++i) Expect(Index(be->GetScript(i)));
    }
}

CKMessage *CKSnapshotCodec::Message(CKMessage *source) {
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

void CKSnapshotCodec::Queues() {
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

void CKSnapshotCodec::Clock() {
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

CKSnapshotResult CKSnapshotCodec::Run(CKDWORD revision, const CKSnapshotSection *modules, int count) {
    sections = modules;
    sectionCount = count;
    Expect(Format);
    Expect(revision);
    Expect(count);
    ctx->m_ObjectManager->GetObjectListByType(CKCID_OBJECT, objects, TRUE);
    Expect(objects.Size());
    places.Resize(ctx->m_ObjectManager->GetObjectsCount() + 1);
    places.Memset(0);
    for (int i = 0; i < objects.Size() && Good(); ++i) {
        CKObject *obj = objects[i];
        places[obj->GetID()] = i+1;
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
