#include <gtest/gtest.h>

#include <cstdio>
#include <cstring>

#include "CKAll.h"
#include "XArray.h"
#include "XClassArray.h"
#include "XString.h"

static const char FileName[] = "CKUnpackedFilesTest.nmo";

static bool SameBytes(const XArray<char> &a, const XArray<char> &b) {
    return a.Size() == b.Size() && (!a.Size() || !memcmp(a.Begin(), b.Begin(), a.Size()));
}

static void Write(const XArray<char> &bytes) {
    FILE *file = fopen(FileName, "wb");
    ASSERT_NE(nullptr, file);
    EXPECT_EQ(static_cast<size_t>(bytes.Size()), fwrite(bytes.Begin(), 1, bytes.Size(), file));
    fclose(file);
}

static XArray<char> ReadBack() {
    XArray<char> bytes;
    FILE *file = fopen(FileName, "rb");
    if (!file) return bytes;
    fseek(file, 0, SEEK_END);
    const long length = ftell(file);
    rewind(file);
    if (length > 0) {
        bytes.Resize(static_cast<int>(length));
        EXPECT_EQ(static_cast<size_t>(length), fread(bytes.Begin(), 1, length, file));
    }
    fclose(file);
    return bytes;
}

// Keeps one form, in memory.
class CKTestStore : public CKUnpackedFiles {
public:
    char *Load(CKSTRING filename, int &size) override {
        EXPECT_STREQ(FileName, filename);
        ++Asked;
        if (!Form.Size()) return nullptr;
        char *form = new char[Form.Size()];
        std::memcpy(form, Form.Begin(), Form.Size());
        size = Form.Size();
        return form;
    }
    void Keep(CKSTRING filename, const char *file, int fileSize, const char *form, int formSize) override {
        EXPECT_STREQ(FileName, filename);
        ++Kept;
        File.Resize(fileSize);
        memcpy(File.Begin(), file, fileSize);
        Form.Resize(formSize);
        memcpy(Form.Begin(), form, formSize);
    }

    int Asked = 0, Kept = 0;
    XArray<char> File, Form;
};

// What a load answers: its status, the headers' summary, the objects made with their names.
struct CKTestAnswer {
    CKERROR Opened, Loaded;
    CKFileInfo Info;
    XClassArray<XString> Names;

    bool operator==(const CKTestAnswer &o) const {
        if (Opened != o.Opened || Loaded != o.Loaded || memcmp(&Info, &o.Info, sizeof(Info)) ||
            Names.Size() != o.Names.Size())
            return false;
        for (int i = 0; i < Names.Size(); ++i)
            if (Names[i] != o.Names[i])
                return false;
        return true;
    }
};

class CKUnpackedFilesTest : public ::testing::TestWithParam<int> {
protected:
    void SetUp() override {
        ASSERT_EQ(CK_OK, CKStartUp());
        ASSERT_EQ(CK_OK, CKCreateContext(&Context, nullptr, 0, 0));
        Context->SetFileWriteMode(static_cast<CK_FILE_WRITEMODE>(GetParam()));
        CKFile file(Context);
        ASSERT_EQ(CK_OK, file.StartSave(FileName));
        for (int i = 0; i < 40; ++i) {
            char name[32];
            snprintf(name, sizeof(name), "Object %d", i);
            file.SaveObject(Context->CreateObject(CKCID_BEOBJECT, name));
        }
        ASSERT_EQ(CK_OK, file.EndSave());
        Context->ClearAll();
    }
    void TearDown() override {
        CKCloseContext(Context);
        CKShutdown();
        std::remove(FileName);
    }

    CKTestAnswer Load(CKUnpackedFiles *store) {
        Context->GetPathManager()->SetUnpackedFiles(store);
        CKTestAnswer answer;
        CKObjectArray objects;
        {
            CKFile file(Context);
            answer.Opened = file.OpenFile(FileName);
            memcpy(&answer.Info, &file.m_FileInfo, sizeof(answer.Info));
            answer.Loaded = answer.Opened == CK_OK ? file.LoadFileData(&objects) : answer.Opened;
        }
        for (objects.Reset(); !objects.EndOfList(); objects.Next())
            answer.Names.PushBack(XString(objects.GetData(Context)->GetName()));
        Context->ClearAll();
        Context->GetPathManager()->SetUnpackedFiles(nullptr);
        return answer;
    }

    CKContext *Context = nullptr;
};

TEST_P(CKUnpackedFilesTest, AFileLoadsTheSameFromTheStore) {
    const XArray<char> bytes = ReadBack();
    const CKTestAnswer plain = Load(nullptr);
    ASSERT_EQ(CK_OK, plain.Loaded);
    ASSERT_EQ(40, plain.Names.Size());

    CKTestStore store;
    EXPECT_TRUE(Load(&store) == plain);
    EXPECT_EQ(1, store.Kept);
    EXPECT_TRUE(SameBytes(bytes, store.File));
    if (GetParam() == CKFILE_UNCOMPRESSED) EXPECT_TRUE(SameBytes(bytes, store.Form));
    else EXPECT_GT(store.Form.Size(), bytes.Size());

    // The file is not read again: it could be gone.
    std::remove(FileName);
    EXPECT_TRUE(Load(&store) == plain);
    EXPECT_EQ(1, store.Kept);
    EXPECT_EQ(2, store.Asked);
}

TEST_P(CKUnpackedFilesTest, ADamagedFileIsNotKeptAndFailsAsWithoutAStore) {
    XArray<char> bytes = ReadBack();
    ASSERT_GE(bytes.Size(), 5);
    bytes[bytes.Size() - 5] ^= 1;
    Write(bytes);
    CKTestStore store;
    const CKTestAnswer answer = Load(&store);
    EXPECT_EQ(CKERR_FILECRCERROR, answer.Opened);
    EXPECT_TRUE(answer == Load(nullptr));
    EXPECT_EQ(0, store.Kept);

    std::remove(FileName);
    EXPECT_EQ(CKERR_INVALIDFILE, Load(&store).Opened);
    EXPECT_EQ(0, store.Kept);
}

TEST_P(CKUnpackedFilesTest, WhatFollowsTheTwoPartsStaysBehindThem) {
    XArray<char> bytes = ReadBack();
    const char tail[] = "included files";
    const int count = sizeof(tail) - 1;
    const int offset = bytes.Size();
    bytes.Resize(offset + count);
    memcpy(bytes.Begin() + offset, tail, count);
    Write(bytes);
    CKTestStore store;
    const CKTestAnswer plain = Load(nullptr);
    EXPECT_TRUE(Load(&store) == plain);
    EXPECT_TRUE(Load(&store) == plain);
    ASSERT_GE(store.Form.Size(), count);
    EXPECT_EQ(0, memcmp(store.Form.End() - count, tail, count));
}

INSTANTIATE_TEST_SUITE_P(Modes, CKUnpackedFilesTest, ::testing::Values(CKFILE_UNCOMPRESSED, CKFILE_WHOLECOMPRESSED));
