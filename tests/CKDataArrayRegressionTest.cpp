#include <gtest/gtest.h>

#include <climits>
#include <cstdio>
#include <cstdint>
#include <cstring>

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

TEST_F(CKRuntimeFixture, SetElementValueFromParameterClearsUpperBitsForObjectColumn) {
    CKDataArray *array = static_cast<CKDataArray *>(
        context_->CreateObject(CKCID_DATAARRAY, "DataArrayRegression", CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, array);

    array->InsertColumn(-1, CKARRAYTYPE_OBJECT, "ObjectRef");
    array->AddRow();

    CKUINTPTR *element = array->GetElement(0, 0);
    ASSERT_NE(nullptr, element);
#if UINTPTR_MAX > UINT32_MAX
    *element = (static_cast<CKUINTPTR>(0x12345678u) << 32) | static_cast<CKUINTPTR>(0xFFFFFFFFu);
#else
    *element = static_cast<CKUINTPTR>(0xFFFFFFFFu);
#endif

    CKObject *target = context_->CreateObject(CKCID_OBJECT, "TargetObject", CK_OBJECTCREATION_DYNAMIC);
    ASSERT_NE(nullptr, target);
    const CK_ID targetId = target->GetID();

    CKParameterOut *objectParam = context_->CreateCKParameterOut("ObjectParam", CKPGUID_OBJECT, TRUE);
    ASSERT_NE(nullptr, objectParam);
    ASSERT_EQ(CK_OK, objectParam->SetValue((void *)&targetId));

    ASSERT_TRUE(array->SetElementValueFromParameter(0, 0, objectParam));

    EXPECT_EQ(static_cast<CKUINTPTR>(targetId), *element);
    EXPECT_EQ(target, array->GetElementObject(0, 0));
    EXPECT_TRUE(array->IsObjectUsed(target, CKCID_OBJECT));
}

#if defined(_MSC_VER) || defined(__ANDROID__)
TEST_F(CKRuntimeFixture, SortKeepsWin32RowOrderForRepeatedKeys) {
    CKDataArray *array = static_cast<CKDataArray *>(
        context_->CreateObject(CKCID_DATAARRAY, "SortOrder", CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, array);
    array->InsertColumn(-1, CKARRAYTYPE_INT, "Key");
    array->InsertColumn(-1, CKARRAYTYPE_INT, "Index");

    int keys[] = {2, 3, 1, 2, 1, 3, 1, 2, 2, 3, 1, 1, 3, 3, 2, 1, 2};
    const int expected[] = {10, 15, 2, 6, 4, 11, 7, 8, 14, 3, 0, 16, 13, 5, 1, 12, 9};
    const int count = sizeof(keys) / sizeof(keys[0]);
    for (int i = 0; i < count; ++i) {
        array->AddRow();
        ASSERT_TRUE(array->SetElementValue(i, 0, &keys[i]));
        ASSERT_TRUE(array->SetElementValue(i, 1, &i));
    }
    array->Sort(0, TRUE);
    for (int i = 0; i < count; ++i)
        EXPECT_EQ(static_cast<CKUINTPTR>(expected[i]), *array->GetElement(i, 1));
}
#endif

TEST_F(CKRuntimeFixture, UniqueRemovesDuplicatesOnly) {
    CKDataArray *array = static_cast<CKDataArray *>(
        context_->CreateObject(CKCID_DATAARRAY, "DataArrayUniqueRegression", CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, array);

    array->InsertColumn(-1, CKARRAYTYPE_INT, "Id");
    array->InsertColumn(-1, CKARRAYTYPE_STRING, "Label");

    array->AddRow();
    array->AddRow();
    array->AddRow();

    int id = 1;
    ASSERT_TRUE(array->SetElementValue(0, 0, &id));
    ASSERT_TRUE(array->SetElementStringValue(0, 1, "first"));

    id = 1;
    ASSERT_TRUE(array->SetElementValue(1, 0, &id));
    ASSERT_TRUE(array->SetElementStringValue(1, 1, "duplicate"));

    id = 2;
    ASSERT_TRUE(array->SetElementValue(2, 0, &id));
    ASSERT_TRUE(array->SetElementStringValue(2, 1, "second"));

    array->Unique(0);

    ASSERT_EQ(2, array->GetRowCount());
    int out = 0;
    ASSERT_TRUE(array->GetElementValue(0, 0, &out));
    EXPECT_EQ(1, out);
    ASSERT_TRUE(array->GetElementValue(1, 0, &out));
    EXPECT_EQ(2, out);
}

TEST_F(CKRuntimeFixture, SetElementStringValueDuplicateKeyPreservesExistingValue) {
    CKDataArray *array = static_cast<CKDataArray *>(
        context_->CreateObject(CKCID_DATAARRAY, "DataArrayStringKeyRegression", CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, array);

    array->InsertColumn(-1, CKARRAYTYPE_STRING, "Name");
    array->SetKeyColumn(0);

    array->AddRow();
    array->AddRow();

    ASSERT_TRUE(array->SetElementStringValue(0, 0, "Alpha"));
    ASSERT_TRUE(array->SetElementStringValue(1, 0, "Beta"));

    EXPECT_FALSE(array->SetElementStringValue(0, 0, "Beta"));

    char buffer[64] = {};
    const int length = array->GetElementStringValue(0, 0, buffer, sizeof(buffer));
    ASSERT_GT(length, 0);
    EXPECT_STREQ("Alpha", buffer);
}

TEST_F(CKRuntimeFixture, InsertAndMoveColumnDoNotRemapKeyColumnIndex) {
    CKDataArray *array = static_cast<CKDataArray *>(
        context_->CreateObject(CKCID_DATAARRAY, "DataArrayKeyColumnRegression", CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, array);

    array->InsertColumn(-1, CKARRAYTYPE_INT, "A");
    array->InsertColumn(-1, CKARRAYTYPE_INT, "B");
    array->InsertColumn(-1, CKARRAYTYPE_INT, "C");

    array->SetKeyColumn(1);
    EXPECT_EQ(1, array->GetKeyColumn());

    array->InsertColumn(0, CKARRAYTYPE_INT, "Inserted");
    EXPECT_EQ(1, array->GetKeyColumn());

    array->MoveColumn(2, 0);
    EXPECT_EQ(1, array->GetKeyColumn());

    array->MoveColumn(0, -1);
    EXPECT_EQ(1, array->GetKeyColumn());
}

TEST_F(CKRuntimeFixture, SaveLoadInMemoryHandlesNullParameterCell) {
    CKDataArray *source = static_cast<CKDataArray *>(
        context_->CreateObject(CKCID_DATAARRAY, "DataArraySaveNullParamRegressionSrc", CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, source);

    source->InsertColumn(-1, CKARRAYTYPE_PARAMETER, "ParamCol", CKPGUID_FLOAT);
    source->AddRow();

    CKUINTPTR *cell = source->GetElement(0, 0);
    ASSERT_NE(nullptr, cell);
    *cell = 0;

    CKStateChunk *chunk = source->Save(nullptr, 0xFFFFFFFFu);
    ASSERT_NE(nullptr, chunk);

    CKDataArray *loaded = static_cast<CKDataArray *>(
        context_->CreateObject(CKCID_DATAARRAY, "DataArraySaveNullParamRegressionDst", CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, loaded);

    EXPECT_EQ(CK_OK, loaded->Load(chunk, nullptr));
    EXPECT_EQ(1, loaded->GetRowCount());
    EXPECT_NE(nullptr, loaded->GetElement(0, 0));

    delete chunk;
}

TEST_F(CKRuntimeFixture, SetColumnTypeParameterToParameterKeepsUsableCell) {
    CKDataArray *array = static_cast<CKDataArray *>(
        context_->CreateObject(CKCID_DATAARRAY, "DataArrayParamToParamRegression", CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, array);

    array->InsertColumn(-1, CKARRAYTYPE_PARAMETER, "ParamCol", CKPGUID_INT);
    array->AddRow();

    int intValue = 42;
    CKParameterOut *intParam = context_->CreateCKParameterOut("IntParam", CKPGUID_INT, TRUE);
    ASSERT_NE(nullptr, intParam);
    ASSERT_EQ(CK_OK, intParam->SetValue(&intValue, sizeof(intValue)));
    ASSERT_TRUE(array->SetElementValueFromParameter(0, 0, intParam));

    array->SetColumnType(0, CKARRAYTYPE_PARAMETER, CKPGUID_FLOAT);

    CKUINTPTR *cell = array->GetElement(0, 0);
    ASSERT_NE(nullptr, cell);
    ASSERT_NE(static_cast<CKUINTPTR>(0), *cell);

    CKParameterOut *converted = reinterpret_cast<CKParameterOut *>(*cell);
    ASSERT_NE(nullptr, converted);
    EXPECT_TRUE(converted->GetGUID() == CKPGUID_FLOAT);

    float floatValue = 3.5f;
    CKParameterOut *floatParam = context_->CreateCKParameterOut("FloatParam", CKPGUID_FLOAT, TRUE);
    ASSERT_NE(nullptr, floatParam);
    ASSERT_EQ(CK_OK, floatParam->SetValue(&floatValue, sizeof(floatValue)));
    ASSERT_TRUE(array->SetElementValueFromParameter(0, 0, floatParam));

    float out = 0.0f;
    ASSERT_TRUE(array->GetElementValue(0, 0, &out));
    EXPECT_FLOAT_EQ(floatValue, out);
}

TEST_F(CKRuntimeFixture, LoadElementsNegativeColumnDoesNotModifyRows) {
    CKDataArray *array = static_cast<CKDataArray *>(
        context_->CreateObject(CKCID_DATAARRAY, "DataArrayNegativeColumnRegression", CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, array);

    array->InsertColumn(-1, CKARRAYTYPE_INT, "Value");

    const char *filename = "CKDataArray_LoadElements_NegativeColumn.tmp";
    FILE *file = fopen(filename, "wb");
    ASSERT_NE(nullptr, file);
    fputs("123\n", file);
    fclose(file);

    EXPECT_TRUE(array->LoadElements(filename, FALSE, -1));
    EXPECT_EQ(0, array->GetRowCount());

    remove(filename);
}

TEST_F(CKRuntimeFixture, SortHandlesExtremeIntegersWithoutComparatorOverflow) {
    CKDataArray *array = static_cast<CKDataArray *>(
        context_->CreateObject(CKCID_DATAARRAY, "DataArraySortOverflowRegression", CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, array);

    array->InsertColumn(-1, CKARRAYTYPE_INT, "Value");
    array->AddRow();
    array->AddRow();
    array->AddRow();

    int value = INT_MAX;
    ASSERT_TRUE(array->SetElementValue(0, 0, &value));
    value = INT_MIN;
    ASSERT_TRUE(array->SetElementValue(1, 0, &value));
    value = 0;
    ASSERT_TRUE(array->SetElementValue(2, 0, &value));

    array->Sort(0, TRUE);

    int out = 0;
    ASSERT_TRUE(array->GetElementValue(0, 0, &out));
    EXPECT_EQ(INT_MIN, out);
    ASSERT_TRUE(array->GetElementValue(1, 0, &out));
    EXPECT_EQ(0, out);
    ASSERT_TRUE(array->GetElementValue(2, 0, &out));
    EXPECT_EQ(INT_MAX, out);
}

TEST_F(CKRuntimeFixture, GetElementStringValueRespectsDestinationCapacity) {
    CKDataArray *array = static_cast<CKDataArray *>(
        context_->CreateObject(CKCID_DATAARRAY, "DataArrayStringBufferRegression", CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, array);

    array->InsertColumn(-1, CKARRAYTYPE_STRING, "Text");
    array->AddRow();
    ASSERT_TRUE(array->SetElementStringValue(0, 0, "ABCDEFGHIJKLMNOPQRSTUVWXYZ"));

    char small[8] = {};
    const int needed = array->GetElementStringValue(0, 0, small, sizeof(small));
    ASSERT_EQ(static_cast<int>(strlen("ABCDEFGHIJKLMNOPQRSTUVWXYZ")) + 1, needed);
    EXPECT_STREQ("ABCDEFG", small);
}

TEST_F(CKRuntimeFixture, CopyDeepCopiesOwnedParameterCells) {
    CKDataArray *source = static_cast<CKDataArray *>(
        context_->CreateObject(CKCID_DATAARRAY, "DataArrayCopyParameterRegressionSrc", CK_OBJECTCREATION_DYNAMIC));
    CKDataArray *dest = static_cast<CKDataArray *>(
        context_->CreateObject(CKCID_DATAARRAY, "DataArrayCopyParameterRegressionDst", CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, source);
    ASSERT_NE(nullptr, dest);

    source->InsertColumn(-1, CKARRAYTYPE_PARAMETER, "Param", CKPGUID_INT);
    source->AddRow();

    int value = 1337;
    CKParameterOut *sourceParam = reinterpret_cast<CKParameterOut *>(*source->GetElement(0, 0));
    ASSERT_NE(nullptr, sourceParam);
    ASSERT_EQ(CK_OK, sourceParam->SetValue(&value, sizeof(value)));

    CKDependenciesContext depsContext(context_);
    ASSERT_EQ(CK_OK, dest->Copy(*source, depsContext));
    ASSERT_EQ(1, dest->GetRowCount());

    CKParameterOut *copiedParam = reinterpret_cast<CKParameterOut *>(*dest->GetElement(0, 0));
    ASSERT_NE(nullptr, copiedParam);
    EXPECT_NE(sourceParam, copiedParam);
    EXPECT_EQ(dest, copiedParam->GetOwner());

    int copiedValue = 0;
    ASSERT_TRUE(dest->GetElementValue(0, 0, &copiedValue));
    EXPECT_EQ(value, copiedValue);
}

TEST_F(CKRuntimeFixture, LoadRejectsNegativeColumnCount) {
    CKDataArray *array = static_cast<CKDataArray *>(
        context_->CreateObject(CKCID_DATAARRAY, "DataArrayNegativeColumnCountRegression", CK_OBJECTCREATION_DYNAMIC));
    ASSERT_NE(nullptr, array);

    CKStateChunk *chunk = array->Save(nullptr, CK_STATESAVE_ALL);
    ASSERT_NE(nullptr, chunk);
    chunk->StartRead();
    ASSERT_TRUE(chunk->SeekIdentifier(CK_STATESAVE_DATAARRAYFORMAT));

    int *columnCount = static_cast<int *>(chunk->LockReadBuffer());
    ASSERT_NE(nullptr, columnCount);
    *columnCount = -1;

    EXPECT_EQ(CKERR_INVALIDPARAMETER, array->Load(chunk, nullptr));

    delete chunk;
}

int main(int argc, char **argv) {
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}

TEST_F(CKRuntimeFixture, RepeatedStateRestoreRecyclesOwnedParameterIdsAndInvalidatesHandles) {
    CKDataArray *array = static_cast<CKDataArray *>(context_->CreateObject(CKCID_DATAARRAY));
    ASSERT_NE(nullptr, array);
    array->InsertColumn(-1, CKARRAYTYPE_PARAMETER, "First", CKPGUID_INT);
    array->InsertColumn(-1, CKARRAYTYPE_PARAMETER, "Second", CKPGUID_INT);
    array->AddRow();
    array->AddRow();
    CKObjectHandle handles[4];
    for (int row = 0; row < 2; ++row) {
        for (int col = 0; col < 2; ++col) {
            int value = row * 10 + col;
            ASSERT_TRUE(array->SetElementValue(row, col, &value));
            CKParameter *parameter = reinterpret_cast<CKParameter *>(*array->GetElement(row, col));
            ASSERT_NE(nullptr, parameter);
            handles[row * 2 + col] = context_->GetObjectHandle(parameter->GetID());
        }
    }
    CKStateChunk *state = array->Save(nullptr, CK_STATESAVE_ALL);
    ASSERT_NE(nullptr, state);
    const int high = context_->GetObjectCount();
    for (int iteration = 0; iteration < 20; ++iteration) {
        ASSERT_EQ(CK_OK, array->Load(state, nullptr));
        EXPECT_EQ(high, context_->GetObjectCount());
        for (int row = 0; row < 2; ++row) {
            for (int col = 0; col < 2; ++col) {
                int value = -1;
                ASSERT_TRUE(array->GetElementValue(row, col, &value));
                EXPECT_EQ(row * 10 + col, value);
                EXPECT_EQ(nullptr, context_->GetObjectByHandle(handles[row * 2 + col]));
            }
        }
    }
    DeleteCKStateChunk(state);
    context_->DestroyObject(array);
}

TEST_F(CKRuntimeFixture, ParameterRemovalRecyclesIdsAndPreservesExternalShortcuts) {
    for (int operation = 0; operation < 4; ++operation) {
        CKDataArray *array = static_cast<CKDataArray *>(context_->CreateObject(CKCID_DATAARRAY));
        ASSERT_NE(nullptr, array);
        array->InsertColumn(-1, CKARRAYTYPE_PARAMETER, "Value", CKPGUID_INT);
        array->AddRow();
        CKParameter *parameter = reinterpret_cast<CKParameter *>(*array->GetElement(0, 0));
        ASSERT_NE(nullptr, parameter);
        const CK_ID id = parameter->GetID();
        const CKObjectHandle handle = context_->GetObjectHandle(id);
        CKParameterOut *external = context_->CreateCKParameterOut("External shortcut", CKPGUID_INT);
        ASSERT_NE(nullptr, external);
        int expected = 71;
        ASSERT_EQ(CK_OK, external->SetValue(&expected));
        switch (operation) {
        case 0: array->RemoveRow(0); break;
        case 1: array->RemoveColumn(0); break;
        case 2: array->SetColumnType(0, CKARRAYTYPE_INT); break;
        case 3: ASSERT_TRUE(array->PasteShortcut(0, 0, external)); break;
        }
        CKObject *replacement = context_->CreateObject(CKCID_OBJECT);
        ASSERT_NE(nullptr, replacement);
        EXPECT_EQ(id, replacement->GetID()) << operation;
        EXPECT_EQ(nullptr, context_->GetObjectByHandle(handle));
        if (operation == 3) {
            EXPECT_EQ(reinterpret_cast<CKUINTPTR>(external), *array->GetElement(0, 0));
            int value = 0;
            ASSERT_TRUE(array->GetElementValue(0, 0, &value));
            EXPECT_EQ(expected, value);
        }
        context_->DestroyObject(array);
        EXPECT_EQ(external, context_->GetObject(external->GetID()));
        context_->DestroyObject(external);
        context_->DestroyObject(replacement);
    }
}
