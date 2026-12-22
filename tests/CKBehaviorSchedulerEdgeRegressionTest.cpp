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

int main(int argc, char **argv) {
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
