#include <gtest/gtest.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "CKAll.h"

static const char FileName[] = "CKUnpackedFilesTest.nmo";

static void Write(const std::string &bytes) {
    FILE *file = fopen(FileName, "wb");
    ASSERT_NE(nullptr, file);
    EXPECT_EQ(bytes.size(), fwrite(bytes.data(), 1, bytes.size(), file));
    fclose(file);
}

static std::string ReadBack() {
    std::string bytes(1 << 16, '\0');
    FILE *file = fopen(FileName, "rb");
    if (!file) return std::string();
    bytes.resize(fread(&bytes[0], 1, bytes.size(), file));
    fclose(file);
    return bytes;
}

// Keeps one form, in memory.
class CKTestStore : public CKUnpackedFiles {
public:
    char *Load(CKSTRING filename, int &size) override {
        EXPECT_STREQ(FileName, filename);
        ++Asked;
        if (Form.empty()) return nullptr;
        char *form = new char[Form.size()];
        std::memcpy(form, Form.data(), Form.size());
        size = static_cast<int>(Form.size());
        return form;
    }
    void Keep(CKSTRING filename, const char *file, int fileSize, const char *form, int formSize) override {
        EXPECT_STREQ(FileName, filename);
        ++Kept;
        File.assign(file, fileSize);
        Form.assign(form, formSize);
    }

    int Asked = 0, Kept = 0;
    std::string File, Form;
};

// What a load answers: its status, the headers' summary, the objects made with their names.
struct CKTestAnswer {
    CKERROR Opened, Loaded;
    std::string Info;
    std::vector<std::string> Names;

    bool operator==(const CKTestAnswer &o) const {
        return Opened == o.Opened && Loaded == o.Loaded && Info == o.Info && Names == o.Names;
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
        for (int i = 0; i < 40; ++i)
            file.SaveObject(Context->CreateObject(CKCID_BEOBJECT, (CKSTRING) ("Object " + std::to_string(i)).c_str()));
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
        CKTestAnswer answer = {};
        CKObjectArray objects;
        {
            CKFile file(Context);
            answer.Opened = file.OpenFile(FileName);
            answer.Info.assign(reinterpret_cast<const char *>(&file.m_FileInfo), sizeof(file.m_FileInfo));
            answer.Loaded = answer.Opened == CK_OK ? file.LoadFileData(&objects) : answer.Opened;
        }
        for (objects.Reset(); !objects.EndOfList(); objects.Next())
            answer.Names.push_back(objects.GetData(Context)->GetName());
        Context->ClearAll();
        Context->GetPathManager()->SetUnpackedFiles(nullptr);
        return answer;
    }

    CKContext *Context = nullptr;
};

TEST_P(CKUnpackedFilesTest, AFileLoadsTheSameFromTheStore) {
    const std::string bytes = ReadBack();
    const CKTestAnswer plain = Load(nullptr);
    ASSERT_EQ(CK_OK, plain.Loaded);
    ASSERT_EQ(40u, plain.Names.size());

    CKTestStore store;
    EXPECT_TRUE(Load(&store) == plain);
    EXPECT_EQ(1, store.Kept);
    EXPECT_EQ(bytes, store.File);
    if (GetParam() == CKFILE_UNCOMPRESSED) EXPECT_EQ(bytes, store.Form);
    else EXPECT_GT(store.Form.size(), bytes.size());

    // The file is not read again: it could be gone.
    std::remove(FileName);
    EXPECT_TRUE(Load(&store) == plain);
    EXPECT_EQ(1, store.Kept);
    EXPECT_EQ(2, store.Asked);
}

TEST_P(CKUnpackedFilesTest, ADamagedFileIsNotKeptAndFailsAsWithoutAStore) {
    std::string bytes = ReadBack();
    bytes[bytes.size() - 5] ^= 1;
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
    Write(ReadBack() + "included files");
    CKTestStore store;
    const CKTestAnswer plain = Load(nullptr);
    EXPECT_TRUE(Load(&store) == plain);
    EXPECT_TRUE(Load(&store) == plain);
    EXPECT_EQ("included files", store.Form.substr(store.Form.size() - 14));
}

INSTANTIATE_TEST_SUITE_P(Modes, CKUnpackedFilesTest, ::testing::Values(CKFILE_UNCOMPRESSED, CKFILE_WHOLECOMPRESSED));
