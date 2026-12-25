#include <gtest/gtest.h>

#include "CKAll.h"
#include "CKDebugContext.h"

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

static int gSourceExecCount = 0;
static int gDestinationExecCount = 0;
static int gRetryFrames = 0;
static int gHighExecCount = 0;
static int gLowExecCount = 0;
static int gExecutionOrder[8] = {};
static int gExecutionOrderCount = 0;

static int OneShotActivateOutput(const CKBehaviorContext &context) {
    ++gSourceExecCount;
    context.Behavior->ActivateOutput(0, TRUE);
    return CKBR_OK;
}

static int ActivateOutputAndRetry(const CKBehaviorContext &context) {
    ++gSourceExecCount;
    context.Behavior->ActivateOutput(0, TRUE);
    return CKBR_ACTIVATENEXTFRAME;
}

static int CountDestinationExec(const CKBehaviorContext &) {
    ++gDestinationExecCount;
    return CKBR_OK;
}

static int ActivateTwoOutputs(const CKBehaviorContext &context) {
    ++gSourceExecCount;
    context.Behavior->ActivateOutput(0, TRUE);
    context.Behavior->ActivateOutput(1, TRUE);
    return CKBR_OK;
}

static int CountHighExec(const CKBehaviorContext &) {
    ++gHighExecCount;
    gExecutionOrder[gExecutionOrderCount++] = 2;
    return CKBR_OK;
}

static int CountLowExec(const CKBehaviorContext &) {
    ++gLowExecCount;
    gExecutionOrder[gExecutionOrderCount++] = 1;
    return CKBR_OK;
}

static int RetryThenStop(const CKBehaviorContext &) {
    ++gSourceExecCount;
    if (gRetryFrames > 0) {
        --gRetryFrames;
        return CKBR_ACTIVATENEXTFRAME;
    }
    return CKBR_OK;
}

static CKBehavior *CreateFunctionBehavior(CKContext *ctx, const char *name, CKBEHAVIORFCT fct) {
    CKBehavior *behavior = static_cast<CKBehavior *>(ctx->CreateObject(CKCID_BEHAVIOR, const_cast<char *>(name), CK_OBJECTCREATION_DYNAMIC));
    if (behavior) {
        behavior->SetFunction(fct);
    }
    return behavior;
}

static CKBehaviorLink *CreateLink(CKContext *ctx, CKBehaviorIO *sourceOut, CKBehaviorIO *targetIn, int initialDelay) {
    CKBehaviorLink *link = static_cast<CKBehaviorLink *>(ctx->CreateObject(CKCID_BEHAVIORLINK, const_cast<char *>("link"), CK_OBJECTCREATION_DYNAMIC));
    if (!link) {
        return nullptr;
    }

    if (link->SetInBehaviorIO(sourceOut) != CK_OK) {
        return nullptr;
    }
    if (link->SetOutBehaviorIO(targetIn) != CK_OK) {
        return nullptr;
    }

    link->SetInitialActivationDelay(initialDelay);
    link->SetActivationDelay(initialDelay);
    return link;
}

static XString MakeName(const char *prefix, int index) {
    XString name;
    name.Format("%s%d", prefix, index);
    return name;
}

TEST_F(CKRuntimeFixture, DelayedLinkDoesNotDoubleTriggerWhilePending) {
    gSourceExecCount = 0;
    gDestinationExecCount = 0;

    CKBehavior *parent = static_cast<CKBehavior *>(context_->CreateObject(CKCID_BEHAVIOR, "parentPending", CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, parent);
    parent->UseGraph();

    CKBehavior *source = CreateFunctionBehavior(context_, "sourcePending", ActivateOutputAndRetry);
    CKBehavior *destination = CreateFunctionBehavior(context_, "destinationPending", CountDestinationExec);
    ASSERT_NE(nullptr, source);
    ASSERT_NE(nullptr, destination);

    CKBehaviorIO *sourceOut = source->CreateOutput("sourceOutPending");
    CKBehaviorIO *destinationIn = destination->CreateInput("destinationInPending");
    ASSERT_NE(nullptr, sourceOut);
    ASSERT_NE(nullptr, destinationIn);

    CKBehaviorLink *link = CreateLink(context_, sourceOut, destinationIn, 2);
    ASSERT_NE(nullptr, link);

    ASSERT_EQ(CK_OK, parent->AddSubBehavior(source));
    ASSERT_EQ(CK_OK, parent->AddSubBehavior(destination));
    ASSERT_EQ(CK_OK, parent->AddSubBehaviorLink(link));

    source->Activate(TRUE, FALSE);
    parent->Activate(TRUE, FALSE);

    parent->Execute(0.016f);
    EXPECT_EQ(0, gDestinationExecCount);

    parent->Execute(0.016f);
    EXPECT_EQ(0, gDestinationExecCount);

    parent->Execute(0.016f);
    EXPECT_EQ(1, gDestinationExecCount);
    EXPECT_GE(gSourceExecCount, 2);
}

TEST_F(CKRuntimeFixture, FunctionBehaviorRetriesThenDeactivates) {
    gSourceExecCount = 0;

    CKBehavior *worker = CreateFunctionBehavior(context_, "workerRetry", RetryThenStop);
    ASSERT_NE(nullptr, worker);

    gRetryFrames = 1;
    worker->Activate(TRUE, FALSE);

    const int first = worker->Execute(0.016f);
    EXPECT_EQ(CKBR_ACTIVATENEXTFRAME, first);
    EXPECT_TRUE(worker->IsActive());

    const int second = worker->Execute(0.016f);
    EXPECT_EQ(CKBR_OK, second);
    EXPECT_FALSE(worker->IsActive());
    EXPECT_EQ(2, gSourceExecCount);
}

TEST_F(CKRuntimeFixture, ParentRemainsActiveUntilDelayedLinkResolves) {
    gSourceExecCount = 0;
    gDestinationExecCount = 0;

    CKBehavior *parent = static_cast<CKBehavior *>(context_->CreateObject(CKCID_BEHAVIOR, "parentActivity", CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, parent);
    parent->UseGraph();

    CKBehavior *source = CreateFunctionBehavior(context_, "sourceActivity", OneShotActivateOutput);
    CKBehavior *destination = CreateFunctionBehavior(context_, "destinationActivity", CountDestinationExec);
    ASSERT_NE(nullptr, source);
    ASSERT_NE(nullptr, destination);

    CKBehaviorIO *sourceOut = source->CreateOutput("sourceOutActivity");
    CKBehaviorIO *destinationIn = destination->CreateInput("destinationInActivity");
    ASSERT_NE(nullptr, sourceOut);
    ASSERT_NE(nullptr, destinationIn);

    CKBehaviorLink *link = CreateLink(context_, sourceOut, destinationIn, 2);
    ASSERT_NE(nullptr, link);

    ASSERT_EQ(CK_OK, parent->AddSubBehavior(source));
    ASSERT_EQ(CK_OK, parent->AddSubBehavior(destination));
    ASSERT_EQ(CK_OK, parent->AddSubBehaviorLink(link));

    source->Activate(TRUE, FALSE);
    parent->Activate(TRUE, FALSE);

    parent->Execute(0.016f);
    EXPECT_TRUE(parent->IsActive());

    parent->Execute(0.016f);
    EXPECT_TRUE(parent->IsActive());

    parent->Execute(0.016f);
    EXPECT_EQ(1, gDestinationExecCount);

    for (int i = 0; i < 3; ++i) {
        parent->Execute(0.016f);
    }

    EXPECT_FALSE(parent->IsActive());
}

TEST_F(CKRuntimeFixture, CyclicImmediateLinksReturnInfiniteLoopCode) {
    gSourceExecCount = 0;

    CKBehavior *parent = static_cast<CKBehavior *>(context_->CreateObject(CKCID_BEHAVIOR, "parentCycle", CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, parent);
    parent->UseGraph();

    CKBehavior *a = CreateFunctionBehavior(context_, "cycleA", OneShotActivateOutput);
    CKBehavior *b = CreateFunctionBehavior(context_, "cycleB", OneShotActivateOutput);
    ASSERT_NE(nullptr, a);
    ASSERT_NE(nullptr, b);

    CKBehaviorIO *aOut = a->CreateOutput("aOut");
    CKBehaviorIO *aIn = a->CreateInput("aIn");
    CKBehaviorIO *bOut = b->CreateOutput("bOut");
    CKBehaviorIO *bIn = b->CreateInput("bIn");
    ASSERT_NE(nullptr, aOut);
    ASSERT_NE(nullptr, aIn);
    ASSERT_NE(nullptr, bOut);
    ASSERT_NE(nullptr, bIn);

    CKBehaviorLink *aToB = CreateLink(context_, aOut, bIn, 0);
    CKBehaviorLink *bToA = CreateLink(context_, bOut, aIn, 0);
    ASSERT_NE(nullptr, aToB);
    ASSERT_NE(nullptr, bToA);

    ASSERT_EQ(CK_OK, parent->AddSubBehavior(a));
    ASSERT_EQ(CK_OK, parent->AddSubBehavior(b));
    ASSERT_EQ(CK_OK, parent->AddSubBehaviorLink(aToB));
    ASSERT_EQ(CK_OK, parent->AddSubBehaviorLink(bToA));

    CKBehaviorManager *manager = context_->GetBehaviorManager();
    ASSERT_NE(nullptr, manager);
    const int oldLimit = manager->GetBehaviorMaxIteration();
    manager->SetBehaviorMaxIteration(4);

    a->Activate(TRUE, FALSE);
    parent->Activate(TRUE, FALSE);
    const int result = parent->Execute(0.016f);

    manager->SetBehaviorMaxIteration(oldLimit);

    EXPECT_EQ(CKBR_INFINITELOOP, result);
}

TEST_F(CKRuntimeFixture, ImmediateMultiDestinationSchedulingFollowsPriority) {
    gSourceExecCount = 0;
    gHighExecCount = 0;
    gLowExecCount = 0;
    gExecutionOrderCount = 0;

    CKBehavior *parent = static_cast<CKBehavior *>(context_->CreateObject(CKCID_BEHAVIOR, "parentPriority", CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, parent);
    parent->UseGraph();

    CKBehavior *source = CreateFunctionBehavior(context_, "sourcePriority", ActivateTwoOutputs);
    CKBehavior *highPriorityDst = CreateFunctionBehavior(context_, "highPriorityDst", CountHighExec);
    CKBehavior *lowPriorityDst = CreateFunctionBehavior(context_, "lowPriorityDst", CountLowExec);
    ASSERT_NE(nullptr, source);
    ASSERT_NE(nullptr, highPriorityDst);
    ASSERT_NE(nullptr, lowPriorityDst);

    highPriorityDst->SetPriority(100);
    lowPriorityDst->SetPriority(10);

    CKBehaviorIO *sourceOut0 = source->CreateOutput("sourceOut0Priority");
    CKBehaviorIO *sourceOut1 = source->CreateOutput("sourceOut1Priority");
    CKBehaviorIO *highIn = highPriorityDst->CreateInput("highInPriority");
    CKBehaviorIO *lowIn = lowPriorityDst->CreateInput("lowInPriority");
    ASSERT_NE(nullptr, sourceOut0);
    ASSERT_NE(nullptr, sourceOut1);
    ASSERT_NE(nullptr, highIn);
    ASSERT_NE(nullptr, lowIn);

    CKBehaviorLink *toHigh = CreateLink(context_, sourceOut0, highIn, 0);
    CKBehaviorLink *toLow = CreateLink(context_, sourceOut1, lowIn, 0);
    ASSERT_NE(nullptr, toHigh);
    ASSERT_NE(nullptr, toLow);

    ASSERT_EQ(CK_OK, parent->AddSubBehavior(source));
    ASSERT_EQ(CK_OK, parent->AddSubBehavior(highPriorityDst));
    ASSERT_EQ(CK_OK, parent->AddSubBehavior(lowPriorityDst));
    ASSERT_EQ(CK_OK, parent->AddSubBehaviorLink(toHigh));
    ASSERT_EQ(CK_OK, parent->AddSubBehaviorLink(toLow));

    source->Activate(TRUE, FALSE);
    parent->Activate(TRUE, FALSE);

    parent->Execute(0.016f);

    ASSERT_EQ(1, gHighExecCount);
    ASSERT_EQ(1, gLowExecCount);
    ASSERT_EQ(2, gExecutionOrderCount);
    EXPECT_EQ(2, gExecutionOrder[0]);
    EXPECT_EQ(1, gExecutionOrder[1]);
}

TEST_F(CKRuntimeFixture, SimultaneousDelayedLinksExpireAndExecuteInSameCycle) {
    gSourceExecCount = 0;
    gHighExecCount = 0;
    gLowExecCount = 0;

    CKBehavior *parent = static_cast<CKBehavior *>(context_->CreateObject(CKCID_BEHAVIOR, "parentSimDelay", CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, parent);
    parent->UseGraph();

    CKBehavior *source = CreateFunctionBehavior(context_, "sourceSimDelay", ActivateTwoOutputs);
    CKBehavior *dstA = CreateFunctionBehavior(context_, "dstASimDelay", CountHighExec);
    CKBehavior *dstB = CreateFunctionBehavior(context_, "dstBSimDelay", CountLowExec);
    ASSERT_NE(nullptr, source);
    ASSERT_NE(nullptr, dstA);
    ASSERT_NE(nullptr, dstB);

    CKBehaviorIO *sourceOutA = source->CreateOutput("sourceOutASimDelay");
    CKBehaviorIO *sourceOutB = source->CreateOutput("sourceOutBSimDelay");
    CKBehaviorIO *dstInA = dstA->CreateInput("dstInASimDelay");
    CKBehaviorIO *dstInB = dstB->CreateInput("dstInBSimDelay");
    ASSERT_NE(nullptr, sourceOutA);
    ASSERT_NE(nullptr, sourceOutB);
    ASSERT_NE(nullptr, dstInA);
    ASSERT_NE(nullptr, dstInB);

    CKBehaviorLink *linkA = CreateLink(context_, sourceOutA, dstInA, 2);
    CKBehaviorLink *linkB = CreateLink(context_, sourceOutB, dstInB, 2);
    ASSERT_NE(nullptr, linkA);
    ASSERT_NE(nullptr, linkB);

    ASSERT_EQ(CK_OK, parent->AddSubBehavior(source));
    ASSERT_EQ(CK_OK, parent->AddSubBehavior(dstA));
    ASSERT_EQ(CK_OK, parent->AddSubBehavior(dstB));
    ASSERT_EQ(CK_OK, parent->AddSubBehaviorLink(linkA));
    ASSERT_EQ(CK_OK, parent->AddSubBehaviorLink(linkB));

    source->Activate(TRUE, FALSE);
    parent->Activate(TRUE, FALSE);

    parent->Execute(0.016f);
    EXPECT_EQ(0, gHighExecCount);
    EXPECT_EQ(0, gLowExecCount);

    parent->Execute(0.016f);
    EXPECT_EQ(0, gHighExecCount);
    EXPECT_EQ(0, gLowExecCount);

    parent->Execute(0.016f);
    EXPECT_EQ(1, gHighExecCount);
    EXPECT_EQ(1, gLowExecCount);

    parent->Execute(0.016f);
    EXPECT_EQ(1, gHighExecCount);
    EXPECT_EQ(1, gLowExecCount);
}

TEST_F(CKRuntimeFixture, ImmediatePropagationStress100Rounds) {
    for (int round = 0; round < 100; ++round) {
        gSourceExecCount = 0;
        gDestinationExecCount = 0;

        CKBehavior *parent = static_cast<CKBehavior *>(
            context_->CreateObject(CKCID_BEHAVIOR, const_cast<char *>(MakeName("stressParentImmediate_", round).CStr()), CK_OBJECTCREATION_DYNAMIC));
        ASSERT_NE(nullptr, parent);
        parent->UseGraph();

        CKBehavior *source = CreateFunctionBehavior(context_, MakeName("stressSourceImmediate_", round).CStr(), OneShotActivateOutput);
        CKBehavior *destination = CreateFunctionBehavior(context_, MakeName("stressDestinationImmediate_", round).CStr(), CountDestinationExec);
        ASSERT_NE(nullptr, source);
        ASSERT_NE(nullptr, destination);

        CKBehaviorIO *sourceOut = source->CreateOutput(const_cast<char *>(MakeName("outImmediate_", round).CStr()));
        CKBehaviorIO *destinationIn = destination->CreateInput(const_cast<char *>(MakeName("inImmediate_", round).CStr()));
        ASSERT_NE(nullptr, sourceOut);
        ASSERT_NE(nullptr, destinationIn);

        CKBehaviorLink *link = CreateLink(context_, sourceOut, destinationIn, 0);
        ASSERT_NE(nullptr, link);

        ASSERT_EQ(CK_OK, parent->AddSubBehavior(source));
        ASSERT_EQ(CK_OK, parent->AddSubBehavior(destination));
        ASSERT_EQ(CK_OK, parent->AddSubBehaviorLink(link));

        source->Activate(TRUE, FALSE);
        parent->Activate(TRUE, FALSE);

        parent->Execute(0.016f);
        EXPECT_EQ(1, gDestinationExecCount) << "round=" << round;

        parent->Execute(0.016f);
        EXPECT_EQ(1, gDestinationExecCount) << "round=" << round;
    }
}

TEST_F(CKRuntimeFixture, DelayedPropagationStress100Rounds) {
    for (int round = 0; round < 100; ++round) {
        gSourceExecCount = 0;
        gDestinationExecCount = 0;

        const int delay = (round % 5) + 1;

        CKBehavior *parent = static_cast<CKBehavior *>(
            context_->CreateObject(CKCID_BEHAVIOR, const_cast<char *>(MakeName("stressParentDelayed_", round).CStr()), CK_OBJECTCREATION_DYNAMIC));
        ASSERT_NE(nullptr, parent);
        parent->UseGraph();

        CKBehavior *source = CreateFunctionBehavior(context_, MakeName("stressSourceDelayed_", round).CStr(), OneShotActivateOutput);
        CKBehavior *destination = CreateFunctionBehavior(context_, MakeName("stressDestinationDelayed_", round).CStr(), CountDestinationExec);
        ASSERT_NE(nullptr, source);
        ASSERT_NE(nullptr, destination);

        CKBehaviorIO *sourceOut = source->CreateOutput(const_cast<char *>(MakeName("outDelayed_", round).CStr()));
        CKBehaviorIO *destinationIn = destination->CreateInput(const_cast<char *>(MakeName("inDelayed_", round).CStr()));
        ASSERT_NE(nullptr, sourceOut);
        ASSERT_NE(nullptr, destinationIn);

        CKBehaviorLink *link = CreateLink(context_, sourceOut, destinationIn, delay);
        ASSERT_NE(nullptr, link);

        ASSERT_EQ(CK_OK, parent->AddSubBehavior(source));
        ASSERT_EQ(CK_OK, parent->AddSubBehavior(destination));
        ASSERT_EQ(CK_OK, parent->AddSubBehaviorLink(link));

        source->Activate(TRUE, FALSE);
        parent->Activate(TRUE, FALSE);

        for (int frame = 0; frame < delay; ++frame) {
            parent->Execute(0.016f);
            EXPECT_EQ(0, gDestinationExecCount) << "round=" << round << ",frame=" << frame;
        }

        parent->Execute(0.016f);
        EXPECT_EQ(1, gDestinationExecCount) << "round=" << round;
    }
}

TEST_F(CKRuntimeFixture, BalancedActivityRequestsRegisterAnInactiveOwner) {
    CKBehaviorManager *manager = context_->GetBehaviorManager();
    ASSERT_NE(nullptr, manager);
    const int before = manager->GetObjectsCount();
    CKBeObject *owner = static_cast<CKBeObject *>(context_->CreateObject(CKCID_BEOBJECT));
    ASSERT_NE(nullptr, owner);

    // CK2.dll's deferred activity processing includes zero balances in the
    // active branch (0x2400C80A), so equal requests still register the owner.
    manager->AddObjectNextFrame(owner);
    manager->RemoveObjectNextFrame(owner);
    manager->ManageObjectsActivity();
    EXPECT_EQ(before + 1, manager->GetObjectsCount());
    bool present = false;
    for (int i = 0; i < manager->GetObjectsCount(); ++i)
        if (manager->GetObject(i) == owner) present = true;
    EXPECT_TRUE(present);

    manager->RemoveObjectNextFrame(owner);
    manager->ManageObjectsActivity();
    EXPECT_EQ(before, manager->GetObjectsCount());
    context_->DestroyObject(owner);
}

// Scripts X, Y and Z, each with one block that executes in every frame.
static CKBeObject *gScriptOwner = nullptr;
static CKBehavior *gScripts[3] = {};
static int gScriptExecCount[3] = {};

static int ExecuteScriptBlock(const CKBehaviorContext &context) {
    for (int i = 0; i < 3; ++i) {
        if (context.Behavior->GetParent() == gScripts[i])
            ++gScriptExecCount[i];
    }
    return CKBR_ACTIVATENEXTFRAME;
}

static int RemoveAndRestoreLaterScript(const CKBehaviorContext &context) {
    ExecuteScriptBlock(context);
    if (gScriptExecCount[0] == 2)
        gScriptOwner->RemoveScript(gScripts[1]->GetID());
    if (gScriptExecCount[0] == 3)
        gScriptOwner->AddScript(gScripts[1]);
    return CKBR_ACTIVATENEXTFRAME;
}

static int RemoveEveryScript(const CKBehaviorContext &context) {
    ExecuteScriptBlock(context);
    if (gScriptExecCount[0] == 2) {
        gScriptOwner->RemoveScript(gScripts[1]->GetID());
        gScriptOwner->RemoveScript(gScripts[0]->GetID());
    }
    return CKBR_ACTIVATENEXTFRAME;
}

// Plays in a context of its own: the shared one keeps the objects of the other tests.
class CKScriptListTest : public ::testing::Test {
protected:
    void SetUp() override {
        ASSERT_EQ(CK_OK, CKStartUp());
        ASSERT_EQ(CK_OK, CKCreateContext(&context_, nullptr, 0, 0));
        CKLevel *level = static_cast<CKLevel *>(context_->CreateObject(CKCID_LEVEL, "level"));
        ASSERT_NE(nullptr, level);
        context_->SetCurrentLevel(level);
        for (int i = 0; i < 3; ++i)
            gScriptExecCount[i] = 0;
    }

    void TearDown() override {
        if (context_)
            CKCloseContext(context_);
        CKShutdown();
    }

    CKContext *context_ = nullptr;
};

static CKBeObject *CreateScriptOwner(CKContext *ctx, const char *name) {
    CKBeObject *owner = static_cast<CKBeObject *>(ctx->CreateObject(CKCID_GROUP, const_cast<char *>(name)));
    if (owner)
        ctx->GetCurrentLevel()->AddObject(owner);
    return owner;
}

// Play() resets the level, which deletes dynamic objects: CreateFunctionBehavior and CreateLink cannot be used here.
static CKBehavior *CreateScript(CKContext *ctx, CKBeObject *owner, const char *name, int priority, CKBEHAVIORFCT fct) {
    CKBehavior *script = static_cast<CKBehavior *>(ctx->CreateObject(CKCID_BEHAVIOR, const_cast<char *>(name)));
    CKBehavior *block = static_cast<CKBehavior *>(ctx->CreateObject(CKCID_BEHAVIOR, "block"));
    CKBehaviorLink *start = static_cast<CKBehaviorLink *>(ctx->CreateObject(CKCID_BEHAVIORLINK, "start"));
    if (!script || !block || !start)
        return nullptr;
    script->SetType(CKBEHAVIORTYPE_SCRIPT);
    script->UseGraph();
    script->SetPriority(priority);
    block->SetFunction(fct);
    start->SetInBehaviorIO(script->CreateInput("in"));
    start->SetOutBehaviorIO(block->CreateInput("in"));
    start->SetInitialActivationDelay(0);
    start->SetActivationDelay(0);
    if (script->AddSubBehavior(block) != CK_OK || script->AddSubBehaviorLink(start) != CK_OK ||
        owner->AddScript(script) != CK_OK)
        return nullptr;
    return script;
}

static void ExpectScriptExecCounts(int x, int y, int z) {
    EXPECT_EQ(x, gScriptExecCount[0]);
    EXPECT_EQ(y, gScriptExecCount[1]);
    EXPECT_EQ(z, gScriptExecCount[2]);
}

// The expected counts of the next two tests were observed by running the same scripts in CK2.dll.
TEST_F(CKScriptListTest, ScriptRestoredWhileOwnerExecutesDoesNotHideTheLastScript) {
    gScriptOwner = CreateScriptOwner(context_, "ownerRestoredScript");
    ASSERT_NE(nullptr, gScriptOwner);
    gScripts[0] = CreateScript(context_, gScriptOwner, "X", 3, RemoveAndRestoreLaterScript);
    gScripts[1] = CreateScript(context_, gScriptOwner, "Y", 2, ExecuteScriptBlock);
    gScripts[2] = CreateScript(context_, gScriptOwner, "Z", 1, ExecuteScriptBlock);
    for (int i = 0; i < 3; ++i)
        ASSERT_NE(nullptr, gScripts[i]);

    ASSERT_EQ(CK_OK, context_->Play());
    context_->Process();
    ExpectScriptExecCounts(1, 1, 1);
    context_->Process(); // X removes Y.
    ExpectScriptExecCounts(2, 1, 2);
    context_->Process(); // X adds Y again, before Z.
    ExpectScriptExecCounts(3, 2, 3);
    context_->Process();
    ExpectScriptExecCounts(4, 3, 4);
}

TEST_F(CKScriptListTest, ScriptRemovingEveryScriptOfItsOwnerLeavesOtherOwnersRunning) {
    gScriptOwner = CreateScriptOwner(context_, "ownerRemovedScripts");
    CKBeObject *otherOwner = CreateScriptOwner(context_, "otherOwnerRemovedScripts");
    ASSERT_NE(nullptr, gScriptOwner);
    ASSERT_NE(nullptr, otherOwner);
    gScripts[0] = CreateScript(context_, gScriptOwner, "X", 2, RemoveEveryScript);
    gScripts[1] = CreateScript(context_, gScriptOwner, "Y", 1, ExecuteScriptBlock);
    gScripts[2] = CreateScript(context_, otherOwner, "Z", 0, ExecuteScriptBlock);
    for (int i = 0; i < 3; ++i)
        ASSERT_NE(nullptr, gScripts[i]);

    ASSERT_EQ(CK_OK, context_->Play());
    context_->Process();
    ExpectScriptExecCounts(1, 1, 1);
    context_->Process(); // X removes Y and itself.
    EXPECT_EQ(0, gScriptOwner->GetScriptCount());
    ExpectScriptExecCounts(2, 1, 2);
    context_->Process();
    ExpectScriptExecCounts(2, 1, 3);
}

TEST_F(CKRuntimeFixture, DebuggerAppliesNextFrameActivationAtTheSameBoundaryAsExecute) {
    auto *manager = context_->GetBehaviorManager();
    auto *debug = context_->GetDebugContext();
    auto *owner = static_cast<CKBeObject *>(context_->CreateObject(CKCID_BEOBJECT));
    auto *root = CreateFunctionBehavior(context_, "debugRoot", CountDestinationExec);
    ASSERT_NE(nullptr, owner);
    ASSERT_NE(nullptr, root);
    root->SetCompatibleClassID(CKCID_BEOBJECT);
    ASSERT_EQ(CK_OK, owner->AddScript(root));
    ASSERT_EQ(CK_OK, manager->AddObject(owner));

    gDestinationExecCount = 0;
    root->Activate(FALSE, FALSE);
    ASSERT_EQ(CK_OK, manager->ExecuteDebugStart(16.f));
    // A request made after frame setup belongs to the following frame.
    root->ModifyFlags(CKBEHAVIOR_ACTIVATENEXTFRAME, 0);
    while (debug->DebugStep()) {}
    debug->Clear();
    EXPECT_EQ(0, gDestinationExecCount);
    EXPECT_NE(0u, root->GetFlags() & CKBEHAVIOR_ACTIVATENEXTFRAME);

    ASSERT_EQ(CK_OK, manager->ExecuteDebugStart(16.f));
    while (debug->DebugStep()) {}
    debug->Clear();
    EXPECT_EQ(1, gDestinationExecCount);
    EXPECT_EQ(0u, root->GetFlags() & CKBEHAVIOR_ACTIVATENEXTFRAME);

    root->Activate(TRUE, FALSE);
    ASSERT_EQ(CK_OK, manager->Execute(16.f));
    EXPECT_EQ(2, gDestinationExecCount);
    manager->RemoveObjectNextFrame(owner);
    manager->ManageObjectsActivity();
    context_->DestroyObject(owner);
}

static CK_ID gDebugVictim = 0;

static int DestroyDuringDebugFrame(const CKBehaviorContext &context) {
    auto *ctx = context.Behavior->GetCKContext();
    EXPECT_FLOAT_EQ(17.f, context.DeltaTime);
    EXPECT_EQ(CK_OK, ctx->DestroyObject(gDebugVictim));
    EXPECT_NE(nullptr, ctx->GetObject(gDebugVictim));
    return CKBR_OK;
}

TEST_F(CKRuntimeFixture, LiveDebugFrameUsesScaledTimeAndDefersDeletionUntilPostProcess) {
    CKContext *ctx = nullptr;
    ASSERT_EQ(CK_OK, CKCreateContext(&ctx, nullptr, 0, 0));
    ctx->SetCurrentLevel(static_cast<CKLevel *>(ctx->CreateObject(CKCID_LEVEL)));
    ASSERT_EQ(CK_OK, ctx->Play());
    auto *clock = ctx->GetTimeManager();
    clock->SetMinimumDeltaTime(34);
    clock->SetMaximumDeltaTime(34);
    clock->SetTimeScaleFactor(.5f);
    auto *owner = static_cast<CKBeObject *>(ctx->CreateObject(CKCID_BEOBJECT));
    auto *script = CreateFunctionBehavior(ctx, "Destroy", DestroyDuringDebugFrame);
    script->SetCompatibleClassID(CKCID_BEOBJECT);
    ASSERT_EQ(CK_OK, owner->AddScript(script));
    ASSERT_EQ(CK_OK, ctx->GetBehaviorManager()->AddObject(owner));
    script->Activate(TRUE, FALSE);
    gDebugVictim = ctx->CreateObject(CKCID_BEOBJECT)->GetID();
    ASSERT_EQ(CK_OK, ctx->ProcessDebugStartRealtime());
    while (ctx->ProcessDebugStep()) {}
    EXPECT_NE(nullptr, ctx->GetObject(gDebugVictim));
    ASSERT_EQ(CK_OK, ctx->ProcessDebugEnd());
    EXPECT_EQ(nullptr, ctx->GetObject(gDebugVictim));
    ASSERT_EQ(CK_OK, ctx->ProcessDebugStart(12.f));
    EXPECT_FLOAT_EQ(12.f, ctx->GetDebugContext()->delta);
    ASSERT_EQ(CK_OK, ctx->ProcessDebugEnd());
    ASSERT_EQ(CK_OK, ctx->ProcessDebugStart());
    EXPECT_FLOAT_EQ(20.f, ctx->GetDebugContext()->delta);
    ASSERT_EQ(CK_OK, ctx->ProcessDebugEnd());
    CKCloseContext(ctx);
}

#ifdef CK2_ENABLE_RUNTIME_SNAPSHOT
#include "CKRuntimeSnapshot.h"

namespace {
struct SnapshotWorld {
    CKContext *ctx = nullptr;
    CKBehavior *root = nullptr, *source = nullptr;
    CKBehaviorLink *link = nullptr;
    CKBeObject *owner = nullptr;
    CKParameterLocal *counter = nullptr;
    CKMessageType event = 0;

    SnapshotWorld() {
        CKCreateContext(&ctx, nullptr, 0, 0);
        root = static_cast<CKBehavior *>(ctx->CreateObject(CKCID_BEHAVIOR, "Graph"));
        root->UseGraph();
        source = CreateFunctionBehavior(ctx, "Pulse", OneShotActivateOutput);
        auto *dest = CreateFunctionBehavior(ctx, "Sink", CountDestinationExec);
        link = CreateLink(ctx, source->CreateOutput("Pulse"), dest->CreateInput("Sink"), 2);
        root->AddSubBehavior(source);
        root->AddSubBehavior(dest);
        root->AddSubBehaviorLink(link);
        owner = static_cast<CKBeObject *>(ctx->CreateObject(CKCID_BEOBJECT, "Owner"));
        counter = ctx->CreateCKParameterLocal("Counter", CKPGUID_INT);
        event = ctx->GetMessageManager()->AddMessageType("Tick");
    }
    ~SnapshotWorld() { CKCloseContext(ctx); }
};
}

TEST_F(CKRuntimeFixture, SnapshotResumesDelayedLinkInFreshContextExactlyOnce) {
    XArray<CKBYTE> data;
    int expected;
    gDestinationExecCount = 0;
    {
        SnapshotWorld a;
        a.source->Activate(TRUE, FALSE);
        a.root->Activate(TRUE, FALSE);
        a.root->Execute(16);
        ASSERT_EQ(0, gDestinationExecCount);
        a.ctx->SetRandomSeed(984);
        int value = 71;
        a.counter->SetValue(&value);
        a.ctx->GetBehaviorManager()->AddObjectNextFrame(a.owner);
        a.ctx->GetMessageManager()->SendMessageSingle(a.event, a.owner);
        ASSERT_EQ(CK_SNAPSHOT_OK, CKRuntimeSnapshot::Capture(a.ctx, 91, data));
        expected = a.ctx->Random();
        a.root->Execute(16);
        EXPECT_EQ(0, gDestinationExecCount);
        a.root->Execute(16);
        EXPECT_EQ(1, gDestinationExecCount);
    }
    SnapshotWorld b;
    ASSERT_EQ(CK_SNAPSHOT_OK, CKRuntimeSnapshot::Restore(b.ctx, 91, data.Begin(), data.Size()));
    EXPECT_FALSE(b.ctx->IsPlaying());
    EXPECT_EQ(expected, b.ctx->Random());
    int value = 0;
    b.counter->GetValue(&value);
    EXPECT_EQ(71, value);
    XArray<CKBYTE> copy;
    b.ctx->SetRandomSeed(984);
    ASSERT_EQ(CK_SNAPSHOT_OK, CKRuntimeSnapshot::Capture(b.ctx, 91, copy));
    ASSERT_EQ(data.Size(), copy.Size());
    EXPECT_EQ(0, memcmp(data.Begin(), copy.Begin(), copy.Size()));
    b.ctx->GetBehaviorManager()->ManageObjectsActivity();
    EXPECT_EQ(b.owner, b.ctx->GetBehaviorManager()->GetObject(0));
    b.root->Execute(16);
    EXPECT_EQ(1, gDestinationExecCount);
    b.root->Execute(16);
    b.root->Execute(16);
    EXPECT_EQ(2, gDestinationExecCount);
}

TEST_F(CKRuntimeFixture, SnapshotRestoresSceneActivationBeforeReschedulingOwner) {
    SnapshotWorld live, fresh;
    SnapshotWorld *worlds[] = {&live, &fresh};
    for (auto *world : worlds) {
        auto *level = static_cast<CKLevel *>(world->ctx->CreateObject(CKCID_LEVEL, "Level"));
        world->ctx->SetCurrentLevel(level);
        world->root->SetCompatibleClassID(CKCID_BEOBJECT);
        ASSERT_EQ(CK_OK, world->owner->AddScript(world->root));
        level->GetLevelScene()->AddObjectToScene(world->owner);
        ASSERT_EQ(CK_OK, level->LaunchScene(nullptr));
        world->ctx->GetCurrentScene()->Activate(world->owner, FALSE);
        world->ctx->GetBehaviorManager()->ManageObjectsActivity();
    }
    live.ctx->GetCurrentScene()->DeActivate(live.owner);
    live.ctx->GetBehaviorManager()->ManageObjectsActivity();
    auto *scene = fresh.ctx->GetCurrentScene();
    ASSERT_TRUE(scene->IsObjectActive(fresh.owner));
    XArray<CKBYTE> data;
    ASSERT_EQ(CK_SNAPSHOT_OK, CKRuntimeSnapshot::Capture(live.ctx, 51, data));
    ASSERT_EQ(CK_SNAPSHOT_OK, CKRuntimeSnapshot::Restore(fresh.ctx, 51, data.Begin(), data.Size()));
    EXPECT_FALSE(scene->IsObjectActive(fresh.owner));
    auto *manager = fresh.ctx->GetBehaviorManager();
    int before = manager->GetObjectsCount();
    scene->Activate(fresh.owner, FALSE);
    manager->ManageObjectsActivity();
    EXPECT_EQ(before + 1, manager->GetObjectsCount());
}

TEST_F(CKRuntimeFixture, SnapshotRestoresTimeScaleAndDeltaLimits) {
    SnapshotWorld source;
    auto *clock = source.ctx->GetTimeManager();
    clock->SetTimeScaleFactor(.5f);
    clock->OnCKPlay();
    clock->SetMinimumDeltaTime(22);
    clock->SetMaximumDeltaTime(22);
    ASSERT_EQ(CK_OK, clock->PreProcess());
    clock->SetMinimumDeltaTime(34);
    clock->SetMaximumDeltaTime(34);
    XArray<CKBYTE> data;
    ASSERT_EQ(CK_SNAPSHOT_OK, CKRuntimeSnapshot::Capture(source.ctx, 123, data));
    SnapshotWorld destination;
    ASSERT_EQ(CK_SNAPSHOT_OK, CKRuntimeSnapshot::Restore(destination.ctx, 123, data.Begin(), data.Size()));
    auto *restored = destination.ctx->GetTimeManager();
    EXPECT_EQ(clock->GetMainTickCount(), restored->GetMainTickCount());
    EXPECT_FLOAT_EQ(11.f, restored->GetAbsoluteTime());
    restored->OnCKPlay();
    ASSERT_EQ(CK_OK, restored->PreProcess());
    EXPECT_FLOAT_EQ(34.f, restored->GetMinimumDeltaTime());
    EXPECT_FLOAT_EQ(34.f, restored->GetMaximumDeltaTime());
    EXPECT_FLOAT_EQ(17.f, restored->GetLastDeltaTime());
    EXPECT_FLOAT_EQ(28.f, restored->GetAbsoluteTime());
}

TEST_F(CKRuntimeFixture, SnapshotRefusesUnownedNativePointerAndKeepsPreviousBytes) {
    SnapshotWorld source;
    XArray<CKBYTE> data;
    ASSERT_EQ(CK_SNAPSHOT_OK, CKRuntimeSnapshot::Capture(source.ctx, 123, data));
    XArray<CKBYTE> previous(data);
    auto *parameter = source.ctx->CreateCKParameterLocal("Native", CKPGUID_POINTER);
    ASSERT_NE(nullptr, parameter);
    void *livePointer = source.owner;
    parameter->SetValue(&livePointer);
    EXPECT_EQ(CK_SNAPSHOT_UNSUPPORTED, CKRuntimeSnapshot::Capture(source.ctx, 123, data));
    ASSERT_EQ(previous.Size(), data.Size());
    EXPECT_EQ(0, memcmp(previous.Begin(), data.Begin(), data.Size()));
}

TEST_F(CKRuntimeFixture, SnapshotRejectsPartialFramesAndMismatchesBeforeMutation) {
    SnapshotWorld a;
    XArray<CKBYTE> data;
    a.ctx->GetTimeManager()->SetTimeScaleFactor(.5f);
    ASSERT_EQ(CK_SNAPSHOT_OK, CKRuntimeSnapshot::Capture(a.ctx, 33, data));
    const int size = data.Size();
    XObjectPointerArray objects;
    a.ctx->GetDebugContext()->Init(objects, 16);
    EXPECT_EQ(CK_SNAPSHOT_BUSY, CKRuntimeSnapshot::Capture(a.ctx, 33, data));
    EXPECT_EQ(size, data.Size());
    a.ctx->GetDebugContext()->Clear();
    SnapshotWorld b;
    EXPECT_EQ(CK_SNAPSHOT_TOPOLOGY, CKRuntimeSnapshot::Restore(b.ctx, 34, data.Begin(), size));
    EXPECT_EQ(CK_SNAPSHOT_INVALID, CKRuntimeSnapshot::Restore(b.ctx, 33, data.Begin(), size - 1));
    data[size / 2] ^= 1;
    EXPECT_EQ(CK_SNAPSHOT_INVALID, CKRuntimeSnapshot::Restore(b.ctx, 33, data.Begin(), size));
    data[size / 2] ^= 1;
    b.owner->SetName("Different");
    EXPECT_EQ(CK_SNAPSHOT_TOPOLOGY, CKRuntimeSnapshot::Restore(b.ctx, 33, data.Begin(), size));
    EXPECT_FLOAT_EQ(1.f, b.ctx->GetTimeManager()->GetTimeScaleFactor());
}

#endif

int main(int argc, char **argv) {
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
