#include <gtest/gtest.h>

#include "CKAll.h"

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

static XString MakeUniqueName(const char *prefix) {
    static int counter = 0;
    ++counter;
    XString name;
    name.Format("%s_%d", prefix, counter);
    return name;
}

TEST_F(CKRuntimeFixture, RemoveAllObjectsClearsSceneMembership) {
    ASSERT_EQ(CK_OK, context_->ClearAll());

    CKScene *scene = static_cast<CKScene *>(
        context_->CreateObject(CKCID_SCENE, MakeUniqueName("SceneRemoveAll").CStr(), CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, scene);

    CKSceneObject *obj = static_cast<CKSceneObject *>(
        context_->CreateObject(CKCID_SCENEOBJECT, MakeUniqueName("SceneObjectRemoveAll").CStr(), CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, obj);

    scene->AddObject(obj);
    ASSERT_TRUE(obj->IsInScene(scene));
    ASSERT_NE(nullptr, scene->GetSceneObjectDesc(obj));

    scene->RemoveAllObjects();

    EXPECT_EQ(0, scene->GetObjectCount());
    EXPECT_FALSE(obj->IsInScene(scene));
    EXPECT_EQ(nullptr, scene->GetSceneObjectDesc(obj));
}

TEST_F(CKRuntimeFixture, AddObjectDescUsesOwnerLevelDefaultSceneForLevelScripts) {
    ASSERT_EQ(CK_OK, context_->ClearAll());

    CKLevel *ownerLevel = static_cast<CKLevel *>(
        context_->CreateObject(CKCID_LEVEL, MakeUniqueName("OwnerLevel").CStr(), CK_OBJECTCREATION_DYNAMIC));
    CKLevel *currentLevel = static_cast<CKLevel *>(
        context_->CreateObject(CKCID_LEVEL, MakeUniqueName("CurrentLevel").CStr(), CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, ownerLevel);
    ASSERT_NE(nullptr, currentLevel);
    context_->SetCurrentLevel(currentLevel);

    CKBehavior *script = static_cast<CKBehavior *>(
        context_->CreateObject(CKCID_BEHAVIOR, MakeUniqueName("LevelScript").CStr(), CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, script);
    script->SetType(CKBEHAVIORTYPE_SCRIPT);
    ASSERT_EQ(CK_OK, ownerLevel->AddScript(script));

    CKScene *targetScene = currentLevel->GetLevelScene();
    ASSERT_NE(nullptr, targetScene);

    CKSceneObjectDesc *desc = targetScene->AddObjectDesc(script);
    ASSERT_NE(nullptr, desc);
    EXPECT_EQ(0u, desc->m_Flags & CK_SCENEOBJECT_START_RESET);
}

TEST_F(CKRuntimeFixture, CopySelfKeepsSceneObjects) {
    ASSERT_EQ(CK_OK, context_->ClearAll());

    CKScene *scene = static_cast<CKScene *>(
        context_->CreateObject(CKCID_SCENE, MakeUniqueName("SceneCopySelf").CStr(), CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, scene);

    CKSceneObject *obj = static_cast<CKSceneObject *>(
        context_->CreateObject(CKCID_SCENEOBJECT, MakeUniqueName("SceneObjectCopySelf").CStr(), CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, obj);

    scene->AddObject(obj);
    ASSERT_EQ(1, scene->GetObjectCount());
    ASSERT_TRUE(obj->IsInScene(scene));
    ASSERT_NE(nullptr, scene->GetSceneObjectDesc(obj));

    CKDependenciesContext depsContext(context_);
    EXPECT_EQ(CK_OK, scene->Copy(*scene, depsContext));
    EXPECT_EQ(1, scene->GetObjectCount());
    EXPECT_TRUE(obj->IsInScene(scene));
    EXPECT_NE(nullptr, scene->GetSceneObjectDesc(obj));
}

int main(int argc, char **argv) {
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}

TEST_F(CKRuntimeFixture, ScriptsArePutBackInTheirOrderWithoutTellingThem) {
    ASSERT_EQ(CK_OK, context_->ClearAll());

    auto *owner = static_cast<CKBeObject *>(context_->CreateObject(CKCID_BEOBJECT, MakeUniqueName("Owner").Str()));
    auto *other = static_cast<CKBeObject *>(context_->CreateObject(CKCID_BEOBJECT, MakeUniqueName("Other").Str()));
    CKBehavior *scripts[3];
    for (auto *&script : scripts) {
        script = static_cast<CKBehavior *>(context_->CreateObject(CKCID_BEHAVIOR, MakeUniqueName("Script").Str()));
        ASSERT_EQ(CK_OK, script->SetOwner(&script == &scripts[2] ? other : owner, FALSE));
    }

    XObjectPointerArray list;
    list.PushBack(scripts[1]);
    list.PushBack(scripts[0]);
    ASSERT_EQ(CK_OK, owner->SetScripts(list));
    ASSERT_EQ(2, owner->GetScriptCount());
    EXPECT_EQ(scripts[1], owner->GetScript(0));
    EXPECT_EQ(scripts[0], owner->GetScript(1));

    list.PushBack(scripts[2]);
    EXPECT_EQ(CKERR_INVALIDPARAMETER, owner->SetScripts(list));
    list[2] = scripts[1];
    EXPECT_EQ(CKERR_ALREADYPRESENT, owner->SetScripts(list));
    EXPECT_EQ(2, owner->GetScriptCount());

    list.Clear();
    EXPECT_EQ(CK_OK, owner->SetScripts(list));
    EXPECT_EQ(0, owner->GetScriptCount());
    EXPECT_EQ(owner, scripts[0]->GetOwner());
}

TEST_F(CKRuntimeFixture, ObjectDescsArePutBackInTheirOrder) {
    ASSERT_EQ(CK_OK, context_->ClearAll());

    auto *scene = static_cast<CKScene *>(context_->CreateObject(CKCID_SCENE, MakeUniqueName("SceneFrom").Str()));
    auto *copy = static_cast<CKScene *>(context_->CreateObject(CKCID_SCENE, MakeUniqueName("SceneTo").Str()));
    XObjectPointerArray objects;
    for (int i = 0; i < 100; ++i) {
        objects.PushBack(context_->CreateObject(CKCID_SCENEOBJECT, nullptr));
        scene->AddObject(static_cast<CKSceneObject *>(objects[i]));
    }
    for (int i = 0; i < 90; i += 3) // the table stays as large as it was
        scene->RemoveObject(static_cast<CKSceneObject *>(objects[i]));
    auto *first = static_cast<CKSceneObject *>(objects[1]), *gone = static_cast<CKSceneObject *>(objects[0]);
    copy->AddObject(first);
    copy->AddObject(gone);
    copy->SetObjectInitialValue(first, CKSaveObjectState(first));

    XArray<CKSceneObjectDesc> descs;
    for (auto it = scene->GetObjectIterator(); !it.End(); it++) {
        CKSceneObjectDesc desc = *it.GetObjectDesc();
        desc.m_Flags = CK_SCENEOBJECT_START_LEAVE | CK_SCENEOBJECT_ACTIVE;
        if (desc.m_Object == first->GetID()) desc.m_InitialValue = CKSaveObjectState(first);
        descs.PushBack(desc);
    }
    ASSERT_EQ(CK_OK, copy->SetObjectDescs(descs));
    ASSERT_EQ(descs.Size(), copy->GetObjectCount());
    int place = 0;
    for (auto it = copy->GetObjectIterator(); !it.End(); it++, ++place) {
        EXPECT_EQ(descs[place].m_Object, it.GetObjectID());
        EXPECT_EQ(descs[place].m_Flags, it.GetObjectDesc()->m_Flags);
        EXPECT_TRUE(static_cast<CKSceneObject *>(context_->GetObject(it.GetObjectID()))->IsInScene(copy));
    }
    EXPECT_NE(nullptr, copy->GetObjectInitialValue(first));
    EXPECT_FALSE(gone->IsInScene(copy));
    ASSERT_EQ(CK_OK, copy->SetObjectDescs(descs)); // the same initial value stays
    EXPECT_NE(nullptr, copy->GetObjectInitialValue(first));

    descs.PushBack(descs[0]);
    EXPECT_EQ(CKERR_ALREADYPRESENT, copy->SetObjectDescs(descs));
    descs[descs.Size() - 1].m_Object = scene->GetID();
    EXPECT_EQ(CKERR_INVALIDPARAMETER, copy->SetObjectDescs(descs));
    EXPECT_EQ(descs.Size() - 1, copy->GetObjectCount());
}
