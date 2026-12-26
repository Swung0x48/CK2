#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

#include "CKAll.h"
#include "CKObjectManager.h"
#include "CKRuntimeSnapshot.h"

namespace {
constexpr CKDWORD Revision = 7;

class CKRuntimeSnapshotObjectsTest : public ::testing::Test {
protected:
    static void SetUpTestSuite() { ASSERT_EQ(CK_OK, CKStartUp()); }
    static void TearDownTestSuite() { CKShutdown(); }
};

struct World {
    CKContext *ctx = nullptr;

    World() { CKCreateContext(&ctx, nullptr, 0, 0); }
    ~World() { CKCloseContext(ctx); }

    template<class T = CKObject> T *Make(CK_CLASSID cid, const char *name, bool dynamic = false) {
        return static_cast<T *>(ctx->CreateObject(cid, const_cast<char *>(name),
                                                  dynamic ? CK_OBJECTCREATION_DYNAMIC : CK_OBJECTCREATION_NONAMECHECK));
    }
    XArray<CKBYTE> Table() const {
        XArray<CKBYTE> bytes;
        EXPECT_EQ(CK_SNAPSHOT_OK, CKRuntimeSnapshot::CaptureObjects(ctx, Revision, bytes));
        return bytes;
    }
    CKSnapshotResult Create(const XArray<CKBYTE> &table, const CKSnapshotObjectMaker *maker = nullptr) const {
        return CKRuntimeSnapshot::CreateObjects(ctx, Revision, table.Begin(), table.Size(), maker);
    }
};

std::vector<CKBYTE> Bytes(const XArray<CKBYTE> &array) { return {array.Begin(), array.Begin() + array.Size()}; }

// Numbers with gaps and numbers given out twice, equal names and none, owners,
// dynamic objects, and a level whose scene has a lower number than the level.
void Fill(World &world) {
    CKContext *ctx = world.ctx;
    CKObject *gone = world.Make(CKCID_BEOBJECT, "Gone"), *passing = world.Make(CKCID_BEOBJECT, "Passing", true);
    CKObject *other = world.Make(CKCID_GROUP, "Other", true);
    const CK_ID gap = gone->GetID(), sceneNumber = passing->GetID(), levelNumber = other->GetID();
    ctx->DestroyObject(gone);
    ctx->DestroyObject(passing);
    ctx->DestroyObject(other);
    XObjectArray &free = ctx->m_ObjectManager->m_FreeObjectIDs;
    ASSERT_EQ(2, free.Size());
    ASSERT_EQ(levelNumber, free[1]);
    auto *level = world.Make<CKLevel>(CKCID_LEVEL, "Level");
    ASSERT_EQ(levelNumber, level->GetID());
    ASSERT_EQ(sceneNumber, level->GetLevelScene()->GetID());
    EXPECT_EQ(nullptr, ctx->GetObject(gap));
    ctx->SetCurrentLevel(level);

    auto *owner = world.Make<CKBeObject>(CKCID_BEOBJECT, "Same");
    world.Make(CKCID_BEOBJECT, "Same", true);
    world.Make(CKCID_BEOBJECT, nullptr);
    world.Make(CKCID_BEOBJECT, "", true);
    auto *behavior = world.Make<CKBehavior>(CKCID_BEHAVIOR, "Block");
    behavior->SetOwner(owner, FALSE);
    behavior->CreateInput("In");
    behavior->CreateOutput("Out");
    behavior->CreateInputParameter("Value", CKPGUID_INT);
    behavior->CreateLocalParameter("Local", CKPGUID_FLOAT);
    ctx->CreateCKParameterLocal("Free", CKPGUID_INT)->SetOwner(owner);
    ctx->DestroyObject(world.Make(CKCID_BEOBJECT, "Leaves its number", true));
}
}

TEST_F(CKRuntimeSnapshotObjectsTest, AnEmptyContextGetsTheSameObjects) {
    World a;
    Fill(a);
    const XArray<CKBYTE> table = a.Table();
    World b;
    ASSERT_EQ(CK_SNAPSHOT_OK, b.Create(table));
    EXPECT_EQ(Bytes(table), Bytes(b.Table()));
    const int count = a.ctx->m_ObjectManager->GetObjectsCount();
    ASSERT_EQ(count, b.ctx->m_ObjectManager->GetObjectsCount());
    for (int number = 1; number <= count; ++number) {
        CKObject *x = a.ctx->GetObject(number), *y = b.ctx->GetObject(number);
        ASSERT_EQ(!x, !y) << number;
        if (!x) continue;
        EXPECT_EQ(x->GetClassID(), y->GetClassID());
        EXPECT_STREQ(x->GetName(), y->GetName());
        EXPECT_EQ(x->IsDynamic(), y->IsDynamic());
    }
    // The next ones get the same numbers: first the free one, then a new one.
    for (int i = 0; i < 2; ++i)
        EXPECT_EQ(a.Make(CKCID_GROUP, "Next")->GetID(), b.Make(CKCID_GROUP, "Next")->GetID());
}

TEST_F(CKRuntimeSnapshotObjectsTest, RestoreTakesTheObjectsMade) {
    XArray<CKBYTE> table, state;
    int expected;
    {
        World a;
        a.ctx->DestroyObject(a.Make(CKCID_GROUP, "Gone"));
        a.Make(CKCID_GROUP, "Group");
        auto *waiting = a.Make<CKBeObject>(CKCID_BEOBJECT, "Waiting");
        a.Make(CKCID_BEOBJECT, "Waiting", true);
        a.ctx->GetBehaviorManager()->AddObjectNextFrame(waiting);
        a.ctx->SetRandomSeed(984);
        table = a.Table();
        ASSERT_EQ(CK_SNAPSHOT_OK, CKRuntimeSnapshot::Capture(a.ctx, Revision, state));
        expected = a.ctx->Random();
    }
    World b;
    EXPECT_EQ(CK_SNAPSHOT_TOPOLOGY, CKRuntimeSnapshot::Restore(b.ctx, Revision, state.Begin(), state.Size()));
    ASSERT_EQ(CK_SNAPSHOT_OK, b.Create(table));
    ASSERT_EQ(CK_SNAPSHOT_OK, CKRuntimeSnapshot::Restore(b.ctx, Revision, state.Begin(), state.Size()));
    EXPECT_EQ(expected, b.ctx->Random());
    b.ctx->GetBehaviorManager()->ManageObjectsActivity();
    ASSERT_EQ(1, b.ctx->GetBehaviorManager()->GetObjectsCount());
    EXPECT_FALSE(b.ctx->GetBehaviorManager()->GetObject(0)->IsDynamic());
}

// The catalog goes by class, the numbers do not: they alternate, with gaps, and
// the highest one is in use.
TEST_F(CKRuntimeSnapshotObjectsTest, ReferencesFindObjectsWhoseNumbersAreNotInCatalogOrder) {
    XArray<CKBYTE> table, state;
    std::vector<CK_ID> waiting;
    {
        World a;
        for (int i = 0; i < 300; ++i) {
            a.Make(CKCID_GROUP, "Group");
            CKObject *gone = i % 7 ? nullptr : a.Make(CKCID_GROUP, "Gone");
            auto *object = a.Make<CKBeObject>(CKCID_BEOBJECT, "Waiting");
            if (gone) a.ctx->DestroyObject(gone);
            if (i % 50 && i != 299) continue;
            a.ctx->GetBehaviorManager()->AddObjectNextFrame(object);
            waiting.push_back(object->GetID());
        }
        ASSERT_EQ(waiting.back(), CK_ID(a.ctx->m_ObjectManager->GetObjectsCount()));
        table = a.Table();
        ASSERT_EQ(CK_SNAPSHOT_OK, CKRuntimeSnapshot::Capture(a.ctx, Revision, state));
    }
    World b;
    ASSERT_EQ(CK_SNAPSHOT_OK, b.Create(table));
    ASSERT_EQ(CK_SNAPSHOT_OK, CKRuntimeSnapshot::Restore(b.ctx, Revision, state.Begin(), state.Size()));
    CKBehaviorManager *manager = b.ctx->GetBehaviorManager();
    manager->ManageObjectsActivity();
    std::vector<CK_ID> found;
    for (int i = 0; i < manager->GetObjectsCount(); ++i) found.push_back(manager->GetObject(i)->GetID());
    std::sort(found.begin(), found.end());
    EXPECT_EQ(waiting, found);
}

TEST_F(CKRuntimeSnapshotObjectsTest, TheMakerIsAskedForEveryObjectThatIsMissing) {
    World a;
    a.Make(CKCID_GROUP, "First");
    a.Make(CKCID_BEOBJECT, "Second");
    const XArray<CKBYTE> table = a.Table();
    World b;
    b.Make(CKCID_GROUP, "There already");
    struct Asked {
        CKContext *ctx;
        std::vector<CK_ID> numbers;
    } asked{b.ctx, {}};
    CKSnapshotObjectMaker maker{&asked, [](void *state, CK_ID number, CK_CLASSID cid, const char *name, CKBOOL) -> CKObject * {
        EXPECT_STREQ("Second", name);
        auto &self = *static_cast<Asked *>(state);
        self.numbers.push_back(number);
        return self.ctx->CreateObject(cid);
    }};
    ASSERT_EQ(CK_SNAPSHOT_OK, b.Create(table, &maker));
    EXPECT_EQ(1u, asked.numbers.size());
    EXPECT_EQ(Bytes(table), Bytes(b.Table()));
}

TEST_F(CKRuntimeSnapshotObjectsTest, ATableThatDoesNotFitChangesNothing) {
    World a;
    Fill(a);
    XArray<CKBYTE> table = a.Table();
    World b;
    EXPECT_EQ(CK_SNAPSHOT_TOPOLOGY,
              CKRuntimeSnapshot::CreateObjects(b.ctx, Revision + 1, table.Begin(), table.Size()));
    for (int size = 0; size < table.Size(); ++size)
        ASSERT_EQ(CK_SNAPSHOT_INVALID, CKRuntimeSnapshot::CreateObjects(b.ctx, Revision, table.Begin(), size));
    table[table.Size() / 2] ^= 1;
    EXPECT_EQ(CK_SNAPSHOT_INVALID, b.Create(table));
    table[table.Size() / 2] ^= 1;
    // A right checksum over a list of dynamic objects that is not theirs. The
    // table ends with that list, the one free number and the checksum.
    const int free = a.ctx->m_ObjectManager->m_FreeObjectIDs.Size();
    CKBYTE *last = table.End() - 4 - 4 * (free + 1) - 4;
    const CKBYTE kept = last[3];
    last[3] = 0x80;
    CKDWORD crc = CKComputeDataCRC(reinterpret_cast<const char *>(table.Begin()), table.Size() - 4);
    for (int i = 0; i < 4; ++i) table[table.Size() - 4 + i] = CKBYTE(crc >> (8 * i));
    EXPECT_EQ(CK_SNAPSHOT_INVALID, b.Create(table));
    last[3] = kept;
    crc = CKComputeDataCRC(reinterpret_cast<const char *>(table.Begin()), table.Size() - 4);
    for (int i = 0; i < 4; ++i) table[table.Size() - 4 + i] = CKBYTE(crc >> (8 * i));
    EXPECT_EQ(0, b.ctx->m_ObjectManager->GetObjectsCount());
    b.Make(CKCID_BEOBJECT, "In the way");
    EXPECT_EQ(CK_SNAPSHOT_TOPOLOGY, b.Create(table));
    EXPECT_EQ(1, b.ctx->m_ObjectManager->GetObjectsCount());
}
