#include "CKRuntimeSnapshot.h"
#include "CKAll.h"
#include "CKObjectManager.h"

// The object table: which objects there are, by number, class, name and owner.
// Words are 32 bits, little endian. Objects stand in the order of the catalog
// CKRuntimeSnapshot::Restore compares, so the lists by class follow from it.

namespace {
constexpr CKDWORD Format = 0x314f4b43; // CKO1
constexpr int MaxBytes = 32 * 1024 * 1024;
constexpr int MaxObjects = 1 << 20;

enum Kind {
    KIND_FULL = 0
    // 1 is reserved for a difference: the base name and check name the full
    // table it goes on. Both are empty here.
};

enum Flags {
    OBJECT_DYNAMIC = 1,
    OBJECT_MADE_BY_OWNER = 2, // by its constructor: a level's own scene
    OBJECT_ALL_FLAGS = 3
};

struct Record {
    CK_ID number;
    CK_CLASSID cid;
    CKDWORD flags;
    CK_ID owner;
    const char *name; // in the caller's bytes, ends with 0
};

struct Table {
    int count;
    XArray<Record> objects;
    XObjectArray dynamic, free;
};

class Writer {
    XArray<CKBYTE> &out;

public:
    explicit Writer(XArray<CKBYTE> &bytes) : out(bytes) {}
    void Word(CKDWORD value) {
        for (int shift = 0; shift < 32; shift += 8) out.PushBack(CKBYTE(value >> shift));
    }
    // Its length with the closing 0, then both; 0 alone for no name.
    void Name(const char *name) {
        int length = name ? int(strlen(name)) + 1 : 0;
        Word(length);
        for (int i = 0; i < length; ++i) out.PushBack(CKBYTE(name[i]));
    }
    void List(const XObjectArray &ids) {
        Word(ids.Size());
        for (int i = 0; i < ids.Size(); ++i) Word(ids[i]);
    }
};

class Reader {
    const CKBYTE *bytes;
    int left;
    bool good = true;

public:
    Reader(const CKBYTE *data, int size) : bytes(data), left(size) {}
    bool Good() const { return good; }
    bool Done() const { return good && !left; }
    CKDWORD Word() {
        if (left < 4) good = false;
        if (!good) return 0;
        CKDWORD value = 0;
        for (int i = 0; i < 4; ++i) value |= CKDWORD(bytes[i]) << (8 * i);
        bytes += 4, left -= 4;
        return value;
    }
    int Count(int limit) {
        CKDWORD count = Word();
        if (count > CKDWORD(limit)) good = false;
        return good ? int(count) : 0;
    }
    const char *Name() {
        int length = Count(left);
        if (!length) return nullptr;
        auto *name = reinterpret_cast<const char *>(bytes);
        if (length > left || memchr(name, 0, length) != name + length - 1) {
            good = false;
            return nullptr;
        }
        bytes += length, left -= length;
        return name;
    }
    void List(XObjectArray &ids) {
        int count = Count(MaxObjects);
        for (int i = 0; i < count && good; ++i) ids.PushBack(Word());
    }
};

CKDWORD Checksum(const CKBYTE *bytes, int size) {
    return CKComputeDataCRC(reinterpret_cast<const char *>(bytes), size);
}

bool Ready(CKContext *ctx) {
    return ctx && !ctx->m_Init && !ctx->m_InLoad && !ctx->m_InClearAll && !ctx->m_Saving && !ctx->m_CurrentManager &&
           !ctx->m_DeferDestroyObjects;
}

bool IsA(CKObject *object, CK_CLASSID cid) { return CKIsChildClassOf(object, cid) != FALSE; }

CKLevel *LevelOf(CKObject *object) {
    return IsA(object, CKCID_SCENE) ? static_cast<CKScene *>(object)->GetLevel() : nullptr;
}

CKObject *OwnerOf(CKObject *object) {
    if (IsA(object, CKCID_BEHAVIOR)) return static_cast<CKBehavior *>(object)->GetOwner();
    if (IsA(object, CKCID_BEHAVIORIO)) return static_cast<CKBehaviorIO *>(object)->GetOwner();
    if (IsA(object, CKCID_PARAMETERIN)) return static_cast<CKParameterIn *>(object)->GetOwner();
    if (IsA(object, CKCID_PARAMETEROPERATION)) return static_cast<CKParameterOperation *>(object)->GetOwner();
    if (IsA(object, CKCID_PARAMETER)) return static_cast<CKParameter *>(object)->GetOwner();
    return LevelOf(object);
}

// False when the owner is not of a class that can own the object.
bool SetOwner(CKObject *object, CKObject *owner) {
    if (IsA(object, CKCID_PARAMETERIN)) static_cast<CKParameterIn *>(object)->SetOwner(owner);
    else if (IsA(object, CKCID_PARAMETER)) static_cast<CKParameter *>(object)->SetOwner(owner);
    else if (IsA(object, CKCID_BEHAVIOR))
        return IsA(owner, CKCID_BEOBJECT) &&
               static_cast<CKBehavior *>(object)->SetOwner(static_cast<CKBeObject *>(owner), FALSE) == CK_OK;
    else if (IsA(object, CKCID_BEHAVIORIO)) {
        if (!IsA(owner, CKCID_BEHAVIOR)) return false;
        static_cast<CKBehaviorIO *>(object)->SetOwner(static_cast<CKBehavior *>(owner));
    } else if (IsA(object, CKCID_PARAMETEROPERATION)) {
        if (!IsA(owner, CKCID_BEHAVIOR)) return false;
        static_cast<CKParameterOperation *>(object)->SetOwner(static_cast<CKBehavior *>(owner));
    } else if (IsA(object, CKCID_SCENE)) {
        if (!IsA(owner, CKCID_LEVEL)) return false;
        static_cast<CKScene *>(object)->SetLevel(static_cast<CKLevel *>(owner));
    } else return false;
    return true;
}

CKSnapshotResult Read(Table &table, CKDWORD revision, const CKBYTE *data, int size) {
    CKDWORD crc = Reader(data + size - 4, 4).Word();
    if (crc != Checksum(data, size - 4)) return CK_SNAPSHOT_INVALID;
    Reader in(data, size - 4);
    if (in.Word() != Format) return CK_SNAPSHOT_INVALID;
    if (in.Word() != revision) return CK_SNAPSHOT_TOPOLOGY;
    CKDWORD kind = in.Word();
    const char *baseName = in.Name();
    CKDWORD baseCheck = in.Word();
    if (kind != KIND_FULL || baseName || baseCheck) return CK_SNAPSHOT_UNSUPPORTED;
    table.count = in.Count(MaxObjects);
    int objects = in.Count(table.count);
    for (int i = 0; i < objects && in.Good(); ++i) {
        Record record;
        record.number = in.Word();
        record.cid = CK_CLASSID(in.Word());
        record.flags = in.Word();
        record.owner = in.Word();
        record.name = in.Name();
        table.objects.PushBack(record);
    }
    in.List(table.dynamic);
    in.List(table.free);
    return in.Done() ? CK_SNAPSHOT_OK : CK_SNAPSHOT_INVALID;
}

class Creation {
    CKContext *ctx;
    CKObjectManager *manager;
    Table &table;
    XArray<int> places; // by number, 1 + the record's place in the table; 0 for a number without an object

    const Record *Find(CK_ID number) const {
        return number <= CK_ID(table.count) && places[number] ? &table.objects[places[number] - 1] : nullptr;
    }

    bool MadeByOwner(const Record &record) const { return (record.flags & OBJECT_MADE_BY_OWNER) != 0; }

    // Numbers in the order the objects get made: ascending, but what a
    // constructor makes comes right after the object it makes it for.
    void Order(XObjectArray &order) const {
        XArray<int> made; // by number of the owner, the number its constructor makes
        made.Resize(table.count + 1);
        made.Memset(0);
        for (int i = 0; i < table.objects.Size(); ++i) {
            const Record &record = table.objects[i];
            if (MadeByOwner(record)) made[record.owner] = int(record.number);
        }
        for (int number = 1; number <= table.count; ++number) {
            const Record *record = Find(number);
            if (!record || MadeByOwner(*record)) continue;
            order.PushBack(number);
            if (made[number]) order.PushBack(made[number]);
        }
    }

public:
    Creation(CKContext *context, Table &objects) : ctx(context), manager(context->m_ObjectManager), table(objects) {}

    // Looks only, at the table and at what is in the context already.
    CKSnapshotResult Check() {
        places.Resize(table.count + 1);
        places.Memset(0);
        int dynamic = 0;
        for (int i = 0; i < table.objects.Size(); ++i) {
            const Record &record = table.objects[i];
            if (!record.number || record.number > CK_ID(table.count) || places[record.number] ||
                (record.flags & ~CKDWORD(OBJECT_ALL_FLAGS)))
                return CK_SNAPSHOT_INVALID;
            places[record.number] = i + 1;
            if (record.cid <= 0 || record.cid >= CKGetClassCount()) return CK_SNAPSHOT_UNSUPPORTED;
            if (!ctx->GetObject(record.number) && !CKGetClassDesc(record.cid)->CreationFct)
                return CK_SNAPSHOT_UNSUPPORTED;
            if (record.flags & OBJECT_DYNAMIC) ++dynamic;
        }
        XBitArray owners;
        for (int i = 0; i < table.objects.Size(); ++i) {
            const Record &record = table.objects[i];
            const Record *owner = Find(record.owner);
            if (record.owner && !owner) return CK_SNAPSHOT_INVALID;
            if (!MadeByOwner(record)) continue;
            if (!owner || MadeByOwner(*owner) || owners.IsSet(record.owner)) return CK_SNAPSHOT_INVALID;
            owners.Set(record.owner);
        }
        if (table.dynamic.Size() != dynamic) return CK_SNAPSHOT_INVALID;
        XBitArray listed;
        listed.CheckSize(table.count + 1);
        for (int i = 0; i < dynamic; ++i) {
            const Record *record = Find(table.dynamic[i]);
            if (!record || !(record->flags & OBJECT_DYNAMIC) || listed.IsSet(record->number)) return CK_SNAPSHOT_INVALID;
            listed.Set(record->number);
        }
        for (int i = 0; i < table.free.Size(); ++i) {
            CK_ID number = table.free[i];
            if (!number || number > CK_ID(table.count) || Find(number) || listed.IsSet(number)) return CK_SNAPSHOT_INVALID;
            listed.Set(number);
        }
        if (manager->GetObjectsCount() > table.count) return CK_SNAPSHOT_TOPOLOGY;
        for (int number = 1; number <= manager->GetObjectsCount(); ++number) {
            CKObject *object = ctx->GetObject(number);
            const Record *record = Find(number);
            if (object && (!record || record->cid != object->GetClassID())) return CK_SNAPSHOT_TOPOLOGY;
        }
        return CK_SNAPSHOT_OK;
    }

    CKSnapshotResult Make(const CKSnapshotObjectMaker *maker) {
        XObjectArray order, wanted;
        Order(order);
        for (int i = order.Size() - 1; i >= 0; --i)
            if (!ctx->GetObject(order[i])) wanted.PushBack(order[i]);
        if (manager->SetFreeObjectIDs(table.count, wanted) != CK_OK) return CK_SNAPSHOT_TOPOLOGY;
        for (int i = 0; i < order.Size(); ++i) {
            const Record &record = *Find(order[i]);
            CKBOOL dynamic = (record.flags & OBJECT_DYNAMIC) != 0;
            CKObject *object = ctx->GetObject(record.number);
            if (!object && maker) object = maker->make(maker->state, record.number, record.cid, record.name, dynamic);
            // Without a name: some classes take an existing object for a name.
            if (!object)
                object = ctx->CreateObject(record.cid, nullptr, dynamic ? CK_OBJECTCREATION_DYNAMIC
                                                                       : CK_OBJECTCREATION_NONAMECHECK);
            if (!object || object->GetID() != record.number || object->GetClassID() != record.cid)
                return CK_SNAPSHOT_TOPOLOGY;
            if (dynamic) manager->SetDynamic(object);
            else manager->UnSetDynamic(object);
            const char *name = object->GetName();
            if (!record.name || !name || strcmp(name, record.name)) object->SetName(const_cast<char *>(record.name));
        }
        return CK_SNAPSHOT_OK;
    }

    CKSnapshotResult Arrange() {
        for (int i = 0; i < table.objects.Size(); ++i) {
            CKObject *object = ctx->GetObject(table.objects[i].number);
            CKObject *owner = ctx->GetObject(table.objects[i].owner);
            if (OwnerOf(object) != owner && !(owner && SetOwner(object, owner))) return CK_SNAPSHOT_TOPOLOGY;
        }
        for (int first = 0, end; first < table.objects.Size(); first = end) {
            XObjectArray ids;
            CK_CLASSID cid = table.objects[first].cid;
            for (end = first; end < table.objects.Size() && table.objects[end].cid == cid; ++end)
                ids.PushBack(table.objects[end].number);
            // Refuses as well when something not in the table got made.
            if (manager->SetClassObjectOrder(cid, ids) != CK_OK) return CK_SNAPSHOT_TOPOLOGY;
        }
        if (manager->SetDynamicObjectOrder(table.dynamic) != CK_OK) return CK_SNAPSHOT_TOPOLOGY;
        XObjectPointerArray all;
        manager->GetObjectListByType(CKCID_OBJECT, all, TRUE);
        if (all.Size() != table.objects.Size()) return CK_SNAPSHOT_TOPOLOGY;
        return manager->GetObjectsCount() == table.count && manager->SetFreeObjectIDs(table.count, table.free) == CK_OK
                   ? CK_SNAPSHOT_OK
                   : CK_SNAPSHOT_TOPOLOGY;
    }
};
}

CKSnapshotResult CKRuntimeSnapshot::CaptureObjects(CKContext *context, CKDWORD revision, XArray<CKBYTE> &output) {
    if (!Ready(context)) return CK_SNAPSHOT_BUSY;
    if (!revision) return CK_SNAPSHOT_INVALID;
    CKObjectManager *manager = context->m_ObjectManager;
    XObjectPointerArray objects;
    manager->GetObjectListByType(CKCID_OBJECT, objects, TRUE);
    if (manager->GetObjectsCount() > MaxObjects) return CK_SNAPSHOT_LIMIT;
    XArray<CKBYTE> scratch;
    Writer out(scratch);
    out.Word(Format);
    out.Word(revision);
    out.Word(KIND_FULL);
    out.Name(nullptr); // base name
    out.Word(0);       // base check
    out.Word(manager->GetObjectsCount());
    out.Word(objects.Size());
    for (int i = 0; i < objects.Size(); ++i) {
        CKObject *object = objects[i], *owner = OwnerOf(object);
        CKLevel *level = LevelOf(object);
        CKDWORD flags = object->IsDynamic() ? OBJECT_DYNAMIC : 0;
        if (level && level->GetLevelScene() == object) flags |= OBJECT_MADE_BY_OWNER;
        out.Word(object->GetID());
        out.Word(object->GetClassID());
        out.Word(flags);
        out.Word(owner ? owner->GetID() : 0);
        out.Name(object->GetName());
    }
    out.List(manager->m_DynamicObjects);
    out.List(manager->m_FreeObjectIDs);
    out.Word(Checksum(scratch.Begin(), scratch.Size()));
    if (scratch.Size() > MaxBytes) return CK_SNAPSHOT_LIMIT;
    output.Swap(scratch);
    return CK_SNAPSHOT_OK;
}

CKSnapshotResult CKRuntimeSnapshot::CreateObjects(CKContext *context, CKDWORD revision, const CKBYTE *data, int size,
                                                 const CKSnapshotObjectMaker *maker) {
    if (!Ready(context) || context->IsPlaying()) return CK_SNAPSHOT_BUSY;
    if (!data || size < 4 || size > MaxBytes || !revision || (maker && !maker->make)) return CK_SNAPSHOT_INVALID;
    Table table;
    CKSnapshotResult result = Read(table, revision, data, size);
    if (result != CK_SNAPSHOT_OK) return result;
    Creation creation(context, table);
    result = creation.Check();
    if (result == CK_SNAPSHOT_OK) result = creation.Make(maker);
    if (result == CK_SNAPSHOT_OK) result = creation.Arrange();
    return result;
}
