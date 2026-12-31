#include <gtest/gtest.h>

#include <cstring>

#include "CKAll.h"
#include "CKNewObjects.h"

class CKRuntimeFixture : public ::testing::Test {
protected:
    static void SetUpTestSuite() {
        ASSERT_EQ(CK_OK, CKStartUp());
        ASSERT_EQ(CK_OK, CKCreateContext(&context_, nullptr, 0, 0));
        ASSERT_NE(nullptr, context_);
    }

    static void TearDownTestSuite() {
        if (context_) {
            CKCloseContext(context_);
            context_ = nullptr;
        }
        CKShutdown();
    }

    static CKContext *context_;
};

CKContext *CKRuntimeFixture::context_ = nullptr;

TEST_F(CKRuntimeFixture, ObjectTableGrowthPreservesLifetimesAcrossIdReuse) {
    CKObject *first = context_->CreateObject(CKCID_BEOBJECT);
    ASSERT_NE(nullptr, first);
    const CK_ID id = first->GetID();
    const CKQWORD lifetime = context_->GetObjectHandle(id).Lifetime;
    ASSERT_NE(0u, lifetime);

    CKObject *last = first;
    for (int i = 0; i < 1001; ++i) {
        last = context_->CreateObject(CKCID_BEOBJECT);
        ASSERT_NE(nullptr, last);
    }
    ASSERT_GT(last->GetID(), 1000u);
    EXPECT_EQ(first, context_->GetObject(id));
    EXPECT_EQ(lifetime, context_->GetObjectHandle(id).Lifetime);
    const CK_ID lastId = last->GetID();
    const CKQWORD lastLifetime = context_->GetObjectHandle(lastId).Lifetime;

    first->ModifyObjectFlags(CK_OBJECT_FREEID, 0);
    ASSERT_EQ(CK_OK, context_->DestroyObject(first));
    CKObject *replacement = context_->CreateObject(CKCID_BEOBJECT);
    ASSERT_NE(nullptr, replacement);
    EXPECT_EQ(id, replacement->GetID());
    EXPECT_GT(context_->GetObjectHandle(id).Lifetime, lastLifetime);
    EXPECT_EQ(last, context_->GetObject(lastId));
    context_->ClearAll();
}

TEST_F(CKRuntimeFixture, NewObjectsFollowRegistrationAcrossDeletionAndIdReuse) {
    CKNewObjects cursor(CKCID_BEHAVIOR);
    cursor.Each(context_, [](CKObject *) {});
    CKNewObjects second = cursor;
    CKObject *first = context_->CreateObject(CKCID_BEHAVIOR);
    CKObject *last = context_->CreateObject(CKCID_BEHAVIOR);
    ASSERT_NE(nullptr, first);
    ASSERT_NE(nullptr, last);
    ASSERT_NE(nullptr, context_->CreateObject(CKCID_GROUP));

    XArray<CK_ID> found;
    auto record = [&](CKObject *object) { found.PushBack(object->GetID()); };
    cursor.Each(context_, record);
    cursor.Each(context_, record);
    ASSERT_EQ(2, found.Size());
    EXPECT_EQ(first->GetID(), found[0]);
    EXPECT_EQ(last->GetID(), found[1]);

    const CK_ID id = first->GetID();
    first->ModifyObjectFlags(CK_OBJECT_FREEID, 0);
    ASSERT_EQ(CK_OK, context_->DestroyObject(first));
    CKObject *replacement = context_->CreateObject(CKCID_BEHAVIOR);
    ASSERT_NE(nullptr, replacement);
    ASSERT_EQ(id, replacement->GetID());
    EXPECT_TRUE(CKNewObjects::IsInOrder(context_, CKCID_BEHAVIOR));
    found.Clear();
    cursor.Each(context_, record);
    ASSERT_EQ(1, found.Size());
    EXPECT_EQ(id, found[0]);
    found.Clear();
    second.Each(context_, record);
    ASSERT_EQ(2, found.Size());
    EXPECT_EQ(last->GetID(), found[0]);
    EXPECT_EQ(id, found[1]);
}

TEST_F(CKRuntimeFixture, LocalParameterObjectClearsWidePointerStorage) {
    CKBehavior *behavior = static_cast<CKBehavior *>(context_->CreateObject(CKCID_BEHAVIOR));
    ASSERT_NE(nullptr, behavior);
    CKParameterLocal *param = behavior->CreateLocalParameter(nullptr, CKPGUID_POINTER);
    ASSERT_NE(nullptr, param);
    CK_ID words[2] = {1, 1};
    ASSERT_EQ(CK_OK, param->SetValue(words, sizeof(words)));
    ASSERT_EQ(CK_OK, behavior->SetLocalParameterObject(0, behavior));
    EXPECT_EQ(behavior, behavior->GetLocalParameterObject(0));
    ASSERT_EQ(CK_OK, param->GetValue(words));
    EXPECT_EQ(behavior->GetID(), words[0]);
    EXPECT_EQ(0u, words[1]);

    ASSERT_EQ(CK_OK, behavior->SetLocalParameterObject(0, nullptr));
    ASSERT_EQ(CK_OK, param->GetValue(words));
    EXPECT_EQ(0u, words[0]);
    EXPECT_EQ(0u, words[1]);
    context_->DestroyObject(behavior);
}

static size_t BoundedStringLength(const char *text, size_t capacity) {
    if (!text) {
        return 0;
    }

    size_t length = 0;
    while (length < capacity && text[length] != '\0') {
        ++length;
    }
    return length;
}

static XString MakeUniqueName(const char *prefix) {
    static int counter = 0;
    ++counter;
    XString name;
    name.Format("%s_%d", prefix, counter);
    return name;
}

static CKGUID MakeUniqueGuid() {
    static CKDWORD counter = 0;
    ++counter;
    return CKGUID(0x7C0FFEE0u, 0x42000000u + counter);
}

class ScopedAutomaticLoadModeReset {
public:
    explicit ScopedAutomaticLoadModeReset(CKContext *context) : context_(context) {}

    ~ScopedAutomaticLoadModeReset() {
        if (context_) {
            context_->SetAutomaticLoadMode(
                CKLOAD_INVALID,
                CKLOAD_INVALID,
                CKLOAD_INVALID,
                CKLOAD_INVALID);
        }
    }

private:
    CKContext *context_;
};

class CountingManager : public CKBaseManager {
public:
    CountingManager(CKContext *context, CKGUID guid, CKSTRING name)
        : CKBaseManager(context, guid, name), on_init_calls(0), on_end_calls(0) {}

    CKERROR OnCKInit() override {
        ++on_init_calls;
        return CK_OK;
    }

    CKERROR OnCKEnd() override {
        ++on_end_calls;
        return CK_OK;
    }

    CKDWORD GetValidFunctionsMask() override {
        return CKMANAGER_FUNC_OnCKInit | CKMANAGER_FUNC_OnCKEnd;
    }

    int on_init_calls;
    int on_end_calls;
};

class TestDependenciesContext : public CKDependenciesContext {
public:
    explicit TestDependenciesContext(CKContext *context) : CKDependenciesContext(context) {}

    void SetMapping(CK_ID source, CK_ID target) {
        m_MapID.Insert(source, target, TRUE);
    }
};

TEST_F(CKRuntimeFixture, GetSecureNameRespectsCallerProvidedBufferSize) {
    const XString baseName = MakeUniqueName("SecureNameBoundaryObject");
    CKObject *existing = context_->CreateObject(
        CKCID_OBJECT,
        baseName.CStr(),
        CK_OBJECTCREATION_NONAMECHECK);
    ASSERT_NE(nullptr, existing);

    struct BufferWithGuard {
        char buffer[8];
        char guard[4];
    } output = {};

    memset(&output, 'X', sizeof(output));
    memset(output.guard, 'G', sizeof(output.guard));

    context_->GetSecureName(output.buffer, baseName.CStr(), CKCID_OBJECT, sizeof(output.buffer));

    EXPECT_LT(BoundedStringLength(output.buffer, sizeof(output.buffer)), sizeof(output.buffer));
    EXPECT_EQ('G', output.guard[0]);
    EXPECT_EQ('G', output.guard[1]);
    EXPECT_EQ('G', output.guard[2]);
    EXPECT_EQ('G', output.guard[3]);
}

TEST_F(CKRuntimeFixture, LoadVerifyObjectUnicityRenameHonorsBufferSizeParameter) {
    ScopedAutomaticLoadModeReset reset(context_);
    context_->SetAutomaticLoadMode(
        CKLOAD_RENAME,
        CKLOAD_INVALID,
        CKLOAD_INVALID,
        CKLOAD_INVALID);

    const XString baseName = MakeUniqueName("LoadRenameBoundaryObject");
    CKObject *existing = context_->CreateObject(
        CKCID_OBJECT,
        baseName.CStr(),
        CK_OBJECTCREATION_NONAMECHECK);
    ASSERT_NE(nullptr, existing);

    struct BufferWithGuard {
        char buffer[9];
        unsigned char guard;
    } output = {};

    memset(&output, 0xAB, sizeof(output));

    CKObject *resolvedObject = nullptr;
    const CK_LOADMODE mode = context_->LoadVerifyObjectUnicity(
        baseName.CStr(),
        CKCID_OBJECT,
        output.buffer,
        &resolvedObject,
        sizeof(output.buffer));

    ASSERT_EQ(CKLOAD_RENAME, mode);
    EXPECT_EQ(existing, resolvedObject);
    EXPECT_LT(BoundedStringLength(output.buffer, sizeof(output.buffer)), sizeof(output.buffer));
    EXPECT_EQ(static_cast<unsigned char>(0xAB), output.guard);
}

TEST_F(CKRuntimeFixture, ClearAllReactivatesInactiveManager) {
    ASSERT_EQ(CK_OK, context_->ClearAll());

    const XString managerName = MakeUniqueName("ClearAllSingleManager");
    CountingManager *manager = new CountingManager(context_, MakeUniqueGuid(), managerName.CStr());
    ASSERT_NE(nullptr, manager);
    ASSERT_EQ(CK_OK, context_->RegisterNewManager(manager));
    EXPECT_EQ(1, manager->on_init_calls);
    EXPECT_TRUE(context_->IsManagerActive(manager));

    context_->ActivateManager(manager, FALSE);
    EXPECT_FALSE(context_->IsManagerActive(manager));
    EXPECT_EQ(1, manager->on_end_calls);

    ASSERT_EQ(CK_OK, context_->ClearAll());
    EXPECT_TRUE(context_->IsManagerActive(manager));
    EXPECT_EQ(2, manager->on_init_calls);
}

TEST_F(CKRuntimeFixture, ClearAllReactivatesAllInactiveManagers) {
    ASSERT_EQ(CK_OK, context_->ClearAll());

    const int managerCount = 3;
    CountingManager *managers[managerCount] = {};
    for (int i = 0; i < managerCount; ++i) {
        const XString managerName = MakeUniqueName("ClearAllMultiManager");
        CountingManager *manager = new CountingManager(context_, MakeUniqueGuid(), managerName.CStr());
        ASSERT_NE(nullptr, manager);
        ASSERT_EQ(CK_OK, context_->RegisterNewManager(manager));
        context_->ActivateManager(manager, FALSE);
        managers[i] = manager;
    }

    EXPECT_EQ(managerCount, context_->GetInactiveManagerCount());

    ASSERT_EQ(CK_OK, context_->ClearAll());
    EXPECT_EQ(0, context_->GetInactiveManagerCount());
    for (int i = 0; i < managerCount; ++i) {
        EXPECT_TRUE(context_->IsManagerActive(managers[i]));
        EXPECT_EQ(2, managers[i]->on_init_calls);
        EXPECT_EQ(1, managers[i]->on_end_calls);
    }
}

// The detach callback of a behavior may use any other object, whichever of them has the higher id.
struct BlockDataAccess : CKBehavior {
    static BehaviorBlockData *Get(CKBehavior *behavior) { return behavior->*(&BlockDataAccess::m_BlockData); }
};

static CK_ID g_DetachedIds[2];
static int g_DetachCalls = 0;
static int g_LiveAtDetach = 0;

static CKERROR CountLiveAtDetach(const CKBehaviorContext &behcontext) {
    ++g_DetachCalls;
    for (int i = 0; i < 2; ++i)
        g_LiveAtDetach += behcontext.Context->GetObject(g_DetachedIds[i]) != nullptr;
    return CKBR_OK;
}

TEST_F(CKRuntimeFixture, ClearAllDetachesEveryBehaviorBeforeItDeletesOne) {
    ASSERT_EQ(CK_OK, context_->ClearAll());

    g_DetachCalls = 0;
    g_LiveAtDetach = 0;
    for (int i = 0; i < 2; ++i) {
        CKBehavior *behavior = static_cast<CKBehavior *>(context_->CreateObject(CKCID_BEHAVIOR));
        ASSERT_NE(nullptr, behavior);
        behavior->UseFunction();
        behavior->SetCallbackFunction(CountLiveAtDetach);
        BlockDataAccess::Get(behavior)->m_CallbackMask = CKCB_BEHAVIORDETACH;
        g_DetachedIds[i] = behavior->GetID();
    }

    ASSERT_EQ(CK_OK, context_->ClearAll());
    EXPECT_EQ(2, g_DetachCalls);
    EXPECT_EQ(4, g_LiveAtDetach);
}

TEST_F(CKRuntimeFixture, RemoveSceneByIndexRejectsInvalidIndices) {
    ASSERT_EQ(CK_OK, context_->ClearAll());

    const XString levelName = MakeUniqueName("RemoveSceneInvalidIndexLevel");
    CKLevel *level = static_cast<CKLevel *>(
        context_->CreateObject(CKCID_LEVEL, levelName.CStr(), CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, level);

    const XString sceneName = MakeUniqueName("RemoveSceneInvalidIndexScene");
    CKScene *scene = static_cast<CKScene *>(
        context_->CreateObject(CKCID_SCENE, sceneName.CStr(), CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, scene);
    ASSERT_EQ(CK_OK, level->AddScene(scene));

    ASSERT_EQ(1, level->GetSceneCount());
    EXPECT_EQ(nullptr, level->RemoveScene(-1));
    EXPECT_EQ(nullptr, level->RemoveScene(1));
    EXPECT_EQ(1, level->GetSceneCount());
    EXPECT_EQ(level, scene->GetLevel());
    EXPECT_TRUE(scene->IsObjectHere(level));
}

TEST_F(CKRuntimeFixture, RemoveSceneByIndexClearsSceneLinks) {
    ASSERT_EQ(CK_OK, context_->ClearAll());

    const XString levelName = MakeUniqueName("RemoveSceneByIndexLevel");
    CKLevel *level = static_cast<CKLevel *>(
        context_->CreateObject(CKCID_LEVEL, levelName.CStr(), CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, level);

    const XString sceneName = MakeUniqueName("RemoveSceneByIndexScene");
    CKScene *scene = static_cast<CKScene *>(
        context_->CreateObject(CKCID_SCENE, sceneName.CStr(), CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, scene);
    ASSERT_EQ(CK_OK, level->AddScene(scene));
    ASSERT_EQ(1, level->GetSceneCount());

    CKScene *removed = level->RemoveScene(0);
    ASSERT_EQ(scene, removed);
    EXPECT_EQ(0, level->GetSceneCount());
    EXPECT_EQ(nullptr, scene->GetLevel());
    EXPECT_FALSE(scene->IsObjectHere(level));
}

TEST_F(CKRuntimeFixture, DependenciesContextRemapIdMappedToZeroClearsId) {
    ASSERT_EQ(CK_OK, context_->ClearAll());

    CKObject *obj = context_->CreateObject(
        CKCID_OBJECT,
        MakeUniqueName("DepsRemapIdZero").CStr(),
        CK_OBJECTCREATION_DYNAMIC);
    ASSERT_NE(nullptr, obj);

    TestDependenciesContext depsContext(context_);
    CK_ID id = obj->GetID();
    depsContext.SetMapping(id, 0);

    EXPECT_EQ((CK_ID)0, depsContext.RemapID(id));
    EXPECT_EQ((CK_ID)0, id);
}

TEST_F(CKRuntimeFixture, DependenciesContextRemapMappedToZeroReturnsNull) {
    ASSERT_EQ(CK_OK, context_->ClearAll());

    CKObject *obj = context_->CreateObject(
        CKCID_OBJECT,
        MakeUniqueName("DepsRemapObjZero").CStr(),
        CK_OBJECTCREATION_DYNAMIC);
    ASSERT_NE(nullptr, obj);

    TestDependenciesContext depsContext(context_);
    depsContext.SetMapping(obj->GetID(), 0);

    EXPECT_EQ(nullptr, depsContext.Remap(obj));
}

TEST_F(CKRuntimeFixture, DataArrayRemapClearsMappedToZeroEntries) {
    ASSERT_EQ(CK_OK, context_->ClearAll());

    CKDataArray *array = static_cast<CKDataArray *>(
        context_->CreateObject(CKCID_DATAARRAY, MakeUniqueName("DepsRemapArray").CStr(), CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, array);

    array->InsertColumn(-1, CKARRAYTYPE_OBJECT, "ObjCol");
    array->InsertColumn(-1, CKARRAYTYPE_PARAMETER, "ParamCol", CKPGUID_INT);
    array->AddRow();

    CKObject *obj = context_->CreateObject(
        CKCID_OBJECT,
        MakeUniqueName("DepsRemapArrayObj").CStr(),
        CK_OBJECTCREATION_DYNAMIC);
    ASSERT_NE(nullptr, obj);
    ASSERT_TRUE(array->SetElementObject(0, 0, obj));

    CKUINTPTR *paramCell = array->GetElement(0, 1);
    ASSERT_NE(nullptr, paramCell);
    CKObject *paramObject = reinterpret_cast<CKObject *>(*paramCell);
    ASSERT_NE(nullptr, paramObject);

    TestDependenciesContext depsContext(context_);
    depsContext.SetOperationMode(CK_DEPENDENCIES_COPY);

    CKDependencies fullDeps;
    fullDeps.m_Flags = CK_DEPENDENCIES_FULL;
    depsContext.StartDependencies(&fullDeps);
    depsContext.SetMapping(obj->GetID(), 0);
    depsContext.SetMapping(paramObject->GetID(), 0);

    EXPECT_EQ(CK_OK, array->RemapDependencies(depsContext));
    depsContext.StopDependencies();

    CK_ID objectCellId = -1;
    EXPECT_TRUE(array->GetElementValue(0, 0, &objectCellId));
    EXPECT_EQ((CK_ID)0, objectCellId);

    paramCell = array->GetElement(0, 1);
    ASSERT_NE(nullptr, paramCell);
    EXPECT_EQ((CKUINTPTR)0, *paramCell);
}

TEST_F(CKRuntimeFixture, BehaviorRemapClearsSceneLinksWhenOwnerMappedToZero) {
    ASSERT_EQ(CK_OK, context_->ClearAll());

    CKScene *scene = static_cast<CKScene *>(
        context_->CreateObject(CKCID_SCENE, MakeUniqueName("BehaviorRemapScene").CStr(), CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, scene);

    CKBeObject *owner = static_cast<CKBeObject *>(
        context_->CreateObject(CKCID_BEOBJECT, MakeUniqueName("BehaviorRemapOwner").CStr(), CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, owner);
    scene->AddObject(owner);

    CKBehavior *script = static_cast<CKBehavior *>(
        context_->CreateObject(CKCID_BEHAVIOR, MakeUniqueName("BehaviorRemapScript").CStr(), CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, script);
    script->SetType(CKBEHAVIORTYPE_SCRIPT);
    ASSERT_EQ(CK_OK, owner->AddScript(script));
    ASSERT_EQ(owner, script->GetOwner());
    ASSERT_TRUE(script->IsInScene(scene));

    TestDependenciesContext depsContext(context_);
    depsContext.SetMapping(owner->GetID(), 0);

    EXPECT_EQ(CK_OK, script->RemapDependencies(depsContext));
    EXPECT_EQ(nullptr, script->GetOwner());
    EXPECT_FALSE(script->IsInScene(scene));
}

TEST_F(CKRuntimeFixture, ParameterRemapClearsObjectValueWhenMappedToZero) {
    ASSERT_EQ(CK_OK, context_->ClearAll());

    CKParameter *param = static_cast<CKParameter *>(
        context_->CreateObject(CKCID_PARAMETER, MakeUniqueName("ParamRemapObjectValue").CStr(), CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, param);

    CKObject *obj = context_->CreateObject(
        CKCID_OBJECT,
        MakeUniqueName("ParamRemapTarget").CStr(),
        CK_OBJECTCREATION_DYNAMIC);
    ASSERT_NE(nullptr, obj);

    CKParameterManager *pm = context_->GetParameterManager();
    ASSERT_NE(nullptr, pm);
    CKParameterType objectType = pm->ParameterGuidToType(CKPGUID_OBJECT);
    ASSERT_GE(objectType, 0);
    param->SetType(objectType);

    CK_ID objectId = obj->GetID();
    ASSERT_EQ(CK_OK, param->SetValue(&objectId, sizeof(objectId)));

    TestDependenciesContext depsContext(context_);
    depsContext.SetMapping(obj->GetID(), 0);

    EXPECT_EQ(CK_OK, param->RemapDependencies(depsContext));

    CK_ID *storedId = reinterpret_cast<CK_ID *>(param->GetReadDataPtr());
    ASSERT_NE(nullptr, storedId);
    EXPECT_EQ((CK_ID)0, *storedId);
}

TEST_F(CKRuntimeFixture, GroupCopyReplacesMembershipLinks) {
    ASSERT_EQ(CK_OK, context_->ClearAll());

    CKGroup *srcGroup = static_cast<CKGroup *>(
        context_->CreateObject(CKCID_GROUP, MakeUniqueName("SrcGroupCopy").CStr(), CK_OBJECTCREATION_DYNAMIC));
    CKGroup *dstGroup = static_cast<CKGroup *>(
        context_->CreateObject(CKCID_GROUP, MakeUniqueName("DstGroupCopy").CStr(), CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, srcGroup);
    ASSERT_NE(nullptr, dstGroup);

    CKBeObject *srcMember = static_cast<CKBeObject *>(
        context_->CreateObject(CKCID_BEOBJECT, MakeUniqueName("SrcGroupMember").CStr(), CK_OBJECTCREATION_DYNAMIC));
    CKBeObject *dstMember = static_cast<CKBeObject *>(
        context_->CreateObject(CKCID_BEOBJECT, MakeUniqueName("DstGroupMember").CStr(), CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, srcMember);
    ASSERT_NE(nullptr, dstMember);

    ASSERT_EQ(CK_OK, srcGroup->AddObject(srcMember));
    ASSERT_EQ(CK_OK, dstGroup->AddObject(dstMember));
    ASSERT_TRUE(srcMember->IsInGroup(srcGroup));
    ASSERT_TRUE(dstMember->IsInGroup(dstGroup));

    CKDependenciesContext depsContext(context_);
    EXPECT_EQ(CK_OK, dstGroup->Copy(*srcGroup, depsContext));

    EXPECT_EQ(1, dstGroup->GetObjectCount());
    EXPECT_EQ(srcMember, dstGroup->GetObject(0));
    EXPECT_TRUE(srcMember->IsInGroup(dstGroup));
    EXPECT_FALSE(dstMember->IsInGroup(dstGroup));
}

TEST_F(CKRuntimeFixture, DataArrayCopyClearsDestinationBeforeClone) {
    ASSERT_EQ(CK_OK, context_->ClearAll());

    CKDataArray *src = static_cast<CKDataArray *>(
        context_->CreateObject(CKCID_DATAARRAY, MakeUniqueName("SrcArrayCopy").CStr(), CK_OBJECTCREATION_DYNAMIC));
    CKDataArray *dst = static_cast<CKDataArray *>(
        context_->CreateObject(CKCID_DATAARRAY, MakeUniqueName("DstArrayCopy").CStr(), CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, src);
    ASSERT_NE(nullptr, dst);

    src->InsertColumn(-1, CKARRAYTYPE_INT, "SrcCol");
    src->AddRow();
    int srcValue = 42;
    ASSERT_TRUE(src->SetElementValue(0, 0, &srcValue, sizeof(srcValue)));

    dst->InsertColumn(-1, CKARRAYTYPE_INT, "DstCol");
    dst->AddRow();
    dst->AddRow();
    int dstValue = 7;
    ASSERT_TRUE(dst->SetElementValue(0, 0, &dstValue, sizeof(dstValue)));

    CKDependenciesContext depsContext(context_);
    EXPECT_EQ(CK_OK, dst->Copy(*src, depsContext));

    EXPECT_EQ(src->GetColumnCount(), dst->GetColumnCount());
    EXPECT_EQ(src->GetRowCount(), dst->GetRowCount());

    int copiedValue = 0;
    ASSERT_TRUE(dst->GetElementValue(0, 0, &copiedValue));
    EXPECT_EQ(srcValue, copiedValue);
}

TEST_F(CKRuntimeFixture, ParameterOutCopyReplacesDestinationList) {
    ASSERT_EQ(CK_OK, context_->ClearAll());

    CKParameterOut *srcOut = static_cast<CKParameterOut *>(
        context_->CreateObject(CKCID_PARAMETEROUT, MakeUniqueName("SrcParameterOutCopy").CStr(), CK_OBJECTCREATION_DYNAMIC));
    CKParameterOut *dstOut = static_cast<CKParameterOut *>(
        context_->CreateObject(CKCID_PARAMETEROUT, MakeUniqueName("DstParameterOutCopy").CStr(), CK_OBJECTCREATION_DYNAMIC));
    CKParameter *srcDest = static_cast<CKParameter *>(
        context_->CreateObject(CKCID_PARAMETER, MakeUniqueName("SrcParameterDest").CStr(), CK_OBJECTCREATION_DYNAMIC));
    CKParameter *dstDest = static_cast<CKParameter *>(
        context_->CreateObject(CKCID_PARAMETER, MakeUniqueName("DstParameterDest").CStr(), CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, srcOut);
    ASSERT_NE(nullptr, dstOut);
    ASSERT_NE(nullptr, srcDest);
    ASSERT_NE(nullptr, dstDest);

    CKParameterManager *pm = context_->GetParameterManager();
    ASSERT_NE(nullptr, pm);
    CKParameterType intType = pm->ParameterGuidToType(CKPGUID_INT);
    ASSERT_GE(intType, 0);
    srcOut->SetType(intType);
    dstOut->SetType(intType);
    srcDest->SetType(intType);
    dstDest->SetType(intType);

    ASSERT_EQ(CK_OK, srcOut->AddDestination(srcDest, TRUE));
    ASSERT_EQ(CK_OK, dstOut->AddDestination(dstDest, TRUE));

    CKDependenciesContext depsContext(context_);
    EXPECT_EQ(CK_OK, dstOut->Copy(*srcOut, depsContext));

    EXPECT_EQ(1, dstOut->GetDestinationCount());
    EXPECT_EQ(srcDest, dstOut->GetDestination(0));
}

class WaveLoadSoundManager : public CKSoundManager {
public:
    explicit WaveLoadSoundManager(CKContext *context) : CKSoundManager(context, (CKSTRING)"Sound probe") {}
    int created = 0;
    CKBYTE sample = 0;

    void *CreateSource(CK_WAVESOUND_TYPE, CKWaveFormat *, CKDWORD, CKBOOL) override {
        ++created;
        return this;
    }
    CKERROR Lock(void *, CKDWORD, CKDWORD, void **data, CKDWORD *size, void **, CKDWORD *,
                 CK_WAVESOUND_LOCKMODE) override {
        *data = &sample;
        *size = 1;
        return CK_OK;
    }
    CK_SOUNDMANAGER_CAPS GetCaps() override { return {}; }
    void *DuplicateSource(void *) override { return {}; }
    void ReleaseSource(void *) override {}
    void Play(CKWaveSound *, void *, CKBOOL) override {}
    void Pause(CKWaveSound *, void *) override {}
    void SetPlayPosition(void *, int) override {}
    int GetPlayPosition(void *) override { return {}; }
    CKBOOL IsPlaying(void *) override { return {}; }
    CKERROR SetWaveFormat(void *, CKWaveFormat &) override { return {}; }
    CKERROR GetWaveFormat(void *, CKWaveFormat &) override { return {}; }
    int GetWaveSize(void *) override { return {}; }
    CKERROR Unlock(void *, void *, CKDWORD, void *, CKDWORD) override { return {}; }
    void SetType(void *, CK_WAVESOUND_TYPE) override {}
    CK_WAVESOUND_TYPE GetType(void *) override { return {}; }
    void UpdateSettings(void *, CK_SOUNDMANAGER_CAPS, CKWaveSoundSettings &, CKBOOL) override {}
    void Update3DSettings(void *, CK_SOUNDMANAGER_CAPS, CKWaveSound3DSettings &, CKBOOL) override {}
    void UpdateListenerSettings(CK_SOUNDMANAGER_CAPS, CKListenerSettings &, CKBOOL) override {}
    CKBOOL IsInitialized() override { return {}; }
    void InternalPause(void *) override {}
    void InternalPlay(void *, CKBOOL) override {}
};

TEST_F(CKRuntimeFixture, SilentWaveSourceIsAnIndependentLoadChoice) {
    CKContext *other = nullptr;
    ASSERT_EQ(CK_OK, CKCreateContext(&other, nullptr, 0, 0));
    WaveLoadSoundManager *manager = new WaveLoadSoundManager(other);
    other->RegisterNewManager(manager);
    auto *sound = static_cast<CKWaveSound *>(other->CreateObject(CKCID_WAVESOUND));
    ASSERT_NE(nullptr, sound);
    ASSERT_EQ(CK_OK, sound->SetSoundFileName((CKSTRING)"missing.xyz"));
    EXPECT_EQ(CKERR_INVALIDPARAMETER, sound->Recreate(FALSE));
    EXPECT_EQ(0, manager->created);

    other->SetLoadSoundData(FALSE);
    EXPECT_TRUE(context_->GetLoadSoundData());
    EXPECT_TRUE(other->GetLoadBitmapData());
    EXPECT_EQ(CK_OK, sound->Recreate(FALSE));
    EXPECT_EQ(nullptr, sound->GetReader());
    EXPECT_EQ(1, manager->created);
    EXPECT_EQ(0x80, manager->sample);
    EXPECT_STREQ("missing.xyz", sound->GetSoundFileName());

    other->SetLoadSoundData(TRUE);
    EXPECT_EQ(CKERR_INVALIDPARAMETER, sound->Recreate(FALSE));
    other->DestroyObject(sound);
    CKCloseContext(other);
}

TEST_F(CKRuntimeFixture, WaveSoundRecreationWithoutAudioManagerPreservesState) {
    ASSERT_EQ(nullptr, context_->GetManagerByGuid(SOUND_MANAGER_GUID));
    CKWaveSound *sound = static_cast<CKWaveSound *>(context_->CreateObject(CKCID_WAVESOUND));
    ASSERT_NE(nullptr, sound);
    const CKDWORD state = sound->GetState();
    EXPECT_EQ(CKERR_INVALIDPARAMETER, sound->Recreate(FALSE));
    EXPECT_EQ(state, sound->GetState());
    EXPECT_EQ(CKERR_INVALIDPARAMETER, sound->Recreate(TRUE));
    EXPECT_EQ(state, sound->GetState());
    context_->DestroyObject(sound);
}

TEST_F(CKRuntimeFixture, DefaultObjectCopyClonesAttributeParameters) {
    CKAttributeManager *attributes = context_->GetAttributeManager();
    const CKAttributeType type = attributes->RegisterNewAttributeType(
        "CopyAttributeParameter", CKPGUID_INT, CKCID_BEOBJECT);
    ASSERT_GE(type, 0);
    CKBeObject *source = static_cast<CKBeObject *>(context_->CreateObject(CKCID_BEOBJECT));
    ASSERT_NE(nullptr, source);
    ASSERT_TRUE(source->SetAttribute(type));
    CKParameterOut *parameter = source->GetAttributeParameter(type);
    ASSERT_NE(nullptr, parameter);
    const int expected = 137;
    ASSERT_EQ(CK_OK, parameter->SetValue(&expected));
    CKBeObject *copy = static_cast<CKBeObject *>(context_->CopyObject(source));
    ASSERT_NE(nullptr, copy);
    ASSERT_TRUE(copy->HasAttribute(type));
    CKParameterOut *copiedParameter = copy->GetAttributeParameter(type);
    ASSERT_NE(nullptr, copiedParameter);
    EXPECT_NE(parameter, copiedParameter);
    EXPECT_EQ(copy, copiedParameter->GetOwner());
    EXPECT_EQ(source, parameter->GetOwner());
    int actual = 0;
    ASSERT_EQ(CK_OK, copiedParameter->GetValue(&actual));
    EXPECT_EQ(expected, actual);
    actual = 241;
    ASSERT_EQ(CK_OK, copiedParameter->SetValue(&actual));
    ASSERT_EQ(CK_OK, parameter->GetValue(&actual));
    EXPECT_EQ(expected, actual);
    context_->DestroyObject(copy);
    context_->DestroyObject(source);
    attributes->UnRegisterAttribute(type);
}

TEST_F(CKRuntimeFixture, DefaultObjectCopySkipsNoncopyableAttributes) {
    CKAttributeManager *attributes = context_->GetAttributeManager();
    const CKAttributeType type = attributes->RegisterNewAttributeType(
        "SkipCopyAttribute", CKPGUID_INT, CKCID_BEOBJECT, CK_ATTRIBUT_DONOTCOPY);
    ASSERT_GE(type, 0);
    CKBeObject *source = static_cast<CKBeObject *>(context_->CreateObject(CKCID_BEOBJECT));
    ASSERT_NE(nullptr, source);
    ASSERT_TRUE(source->SetAttribute(type));
    CKBeObject *copy = static_cast<CKBeObject *>(context_->CopyObject(source));
    ASSERT_NE(nullptr, copy);
    EXPECT_FALSE(copy->HasAttribute(type));
    context_->DestroyObject(copy);
    context_->DestroyObject(source);
    attributes->UnRegisterAttribute(type);
}

int main(int argc, char **argv) {
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
