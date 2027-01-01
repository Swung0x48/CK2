#include "CKStateChunk.h"

#include "VxMatrix.h"
#include "VxWindowFunctions.h"
#include "VxMath.h"
#include "CKFile.h"
#include "CKPluginManager.h"
#include "CKJpegDecoder.h"

#include <miniz.h>
#include <climits>

static thread_local XObjectPointerArray m_TempXOPA;
static thread_local XObjectArray m_TempXOA;

CKStateChunk *CreateCKStateChunk(CK_CLASSID id, CKFile *file) {
    return new CKStateChunk(id, file);
}

CKStateChunk *CreateCKStateChunk(CKStateChunk *chunk) {
    return new CKStateChunk(chunk);
}

void DeleteCKStateChunk(CKStateChunk *chunk) {
    delete chunk;
}

CKStateChunk::CKStateChunk(CKStateChunk *chunk) {
    m_Data = nullptr;
    m_ChunkClassID = 0;
    m_ChunkSize = 0;
    m_ChunkParser = nullptr;
    m_Ids = nullptr;
    m_Chunks = nullptr;
    m_DataVersion = 0;
    m_ChunkVersion = 0;
    m_Managers = nullptr;
    m_File = nullptr;
    m_Dynamic = TRUE;
    Clone(chunk);
}

CKStateChunk::CKStateChunk(CK_CLASSID Cid, CKFile *f) {
    m_Data = nullptr;
    m_ChunkSize = 0;
    m_ChunkParser = nullptr;
    m_Ids = nullptr;
    m_Chunks = nullptr;
    m_Managers = nullptr;
    m_DataVersion = 0;
    m_ChunkVersion = 0;
    m_ChunkClassID = Cid;
    m_File = f;
    m_Dynamic = TRUE;
}

CKStateChunk::~CKStateChunk() {
    Clear();
}

void CKStateChunk::Clear() {
    m_ChunkClassID = 0;
    m_ChunkSize = 0;

    delete[] m_Data;
    delete m_ChunkParser;
    if (m_Ids)
        delete m_Ids;
    if (m_Chunks)
        delete m_Chunks;
    if (m_Managers)
        delete m_Managers;

    m_Managers = nullptr;
    m_Data = nullptr;
    m_Chunks = nullptr;
    m_ChunkParser = nullptr;
    m_Ids = nullptr;
}

void CKStateChunk::Clone(CKStateChunk *chunk) {
    if (!chunk || chunk == this)
        return;

    Clear();

    m_DataVersion = chunk->m_DataVersion;
    m_ChunkVersion = chunk->m_ChunkVersion;
    m_ChunkClassID = chunk->m_ChunkClassID;
    m_ChunkSize = chunk->m_ChunkSize;

    if (chunk->m_ChunkParser)
        m_ChunkParser = new ChunkParser(*chunk->m_ChunkParser);

    if (chunk->m_Ids)
        m_Ids = new IntListStruct(*chunk->m_Ids);

    if (chunk->m_Chunks)
        m_Chunks = new IntListStruct(*chunk->m_Chunks);

    if (chunk->m_Managers)
        m_Managers = new IntListStruct(*chunk->m_Managers);

    if (chunk->m_Data) {
        // An open writer may have pending data beyond its published extent,
        // including data after a cursor moved backward for a fixup.
        int dataSize = m_ChunkSize;
        if (chunk->m_ChunkParser && chunk->m_ChunkParser->DataSize > dataSize)
            dataSize = chunk->m_ChunkParser->DataSize;
        m_Data = new int[dataSize];
        memcpy(m_Data, chunk->m_Data, dataSize * sizeof(int));
        if (m_ChunkParser)
            m_ChunkParser->DataSize = dataSize;
    }
    m_File = chunk->m_File;
    // IDA: m_Dynamic is NOT copied in Clone
}

CK_CLASSID CKStateChunk::GetChunkClassID() {
    return m_ChunkClassID;
}

short int CKStateChunk::GetChunkVersion() {
    return m_ChunkVersion;
}

short int CKStateChunk::GetDataVersion() {
    return m_DataVersion;
}

void CKStateChunk::SetDataVersion(short int version) {
    m_DataVersion = version;
}

int CKStateChunk::GetDataSize() {
    return m_ChunkSize * (int) sizeof(int);
}

void CKStateChunk::StartRead() {
    if (m_ChunkParser) {
        m_ChunkParser->CurrentPos = 0;
        m_ChunkParser->PrevIdentifierPos = 0;
    } else {
        m_ChunkParser = new ChunkParser;
    }
    m_ChunkParser->DataSize = m_ChunkSize;
}

void CKStateChunk::StartWrite() {
    delete[] m_Data;
    m_Data = nullptr;
    m_ChunkSize = 0;
    delete m_Ids;
    delete m_Chunks;
    delete m_Managers;
    m_Ids = nullptr;
    m_Chunks = nullptr;
    m_Managers = nullptr;
    m_ChunkVersion = CHUNK_VERSION4;
    if (m_ChunkParser) {
        m_ChunkParser->CurrentPos = 0;
        m_ChunkParser->PrevIdentifierPos = 0;
        m_ChunkParser->DataSize = 0;
    } else {
        m_ChunkParser = new ChunkParser;
    }
}

void CKStateChunk::CheckSize(int size) {
    if (!m_ChunkParser)
        return;

    int sz = size / static_cast<int>(sizeof(int));
    if (sz + m_ChunkParser->CurrentPos > m_ChunkParser->DataSize) {
        if (sz < 500)
            sz = 500;
        int newSize = m_ChunkParser->DataSize + sz;
        int *data = new int[newSize];
        if (m_Data) {
            // Preserve existing storage when reserving after a backward fixup.
            memcpy(data, m_Data, m_ChunkParser->DataSize * sizeof(int));
            delete[] m_Data;
        }
        m_Data = data;
        m_ChunkParser->DataSize = newSize;
    }
}

void CKStateChunk::CloseChunk() {
    if (!m_ChunkParser)
        return;

    if (m_ChunkParser->CurrentPos > m_ChunkSize)
        m_ChunkSize = m_ChunkParser->CurrentPos;

    if (m_ChunkSize > 0) {
        if (m_ChunkSize + 10 < m_ChunkParser->DataSize) {
            int *data = new int[m_ChunkSize];
            if (m_Data) {
                memcpy(data, m_Data, m_ChunkSize * sizeof(int));
                delete[] m_Data;
            }
            m_Data = data;
        }
    } else {
        delete[] m_Data;
        m_Data = nullptr;
    }

    delete m_ChunkParser;
    m_ChunkParser = nullptr;

    if (m_Ids)
        m_Ids->Compact();
    if (m_Chunks)
        m_Chunks->Compact();
    if (m_Managers)
        m_Managers->Compact();
}

void CKStateChunk::UpdateDataSize() {
    if (m_ChunkParser) {
        if (m_ChunkParser->CurrentPos > m_ChunkSize)
            m_ChunkSize = m_ChunkParser->CurrentPos;
    }
}

void CKStateChunk::WriteIdentifier(CKDWORD id) {
    if (!m_ChunkParser)
        StartWrite();

    CheckSize(8);
    if (m_ChunkParser->PrevIdentifierPos < m_ChunkParser->CurrentPos)
        m_Data[m_ChunkParser->PrevIdentifierPos + 1] = m_ChunkParser->CurrentPos;
    m_ChunkParser->PrevIdentifierPos = m_ChunkParser->CurrentPos;
    m_Data[m_ChunkParser->CurrentPos++] = (int) id;
    m_Data[m_ChunkParser->CurrentPos++] = 0;
}

// Offsets are absolute DWORD positions. Zero terminates the chain.
static int NextIdentifierPosition(const int *data, int size, int pos) {
    const int next = data[pos + 1];
    if (next && (next < pos + 2 || next > size - 2))
        return -1;
    return next;
}

CKDWORD CKStateChunk::ReadIdentifier() {
    if (!m_Data || !m_ChunkParser || m_ChunkSize < 2)
        return 0;
    const int pos = m_ChunkParser->CurrentPos;
    if (pos < 0 || pos > m_ChunkSize - 2)
        return 0;
    m_ChunkParser->PrevIdentifierPos = pos;
    m_ChunkParser->CurrentPos = pos + 2;
    return m_Data[pos];
}

CKBOOL CKStateChunk::SeekIdentifier(CKDWORD identifier) {
    if (!m_Data || m_ChunkSize < 2)
        return FALSE;
    if (!m_ChunkParser)
        StartRead();

    const int previous = m_ChunkParser->PrevIdentifierPos;
    if (previous < 0 || previous > m_ChunkSize - 2)
        return FALSE;
    const int start = NextIdentifierPosition(m_Data, m_ChunkSize, previous);
    if (start < 0)
        return FALSE;

    // Look after the previous identifier first, then wrap once.
    for (int pass = 0; pass < 2; ++pass) {
        const int end = pass ? start : m_ChunkSize;
        int pos = pass ? 0 : start;
        while (pos < end) {
            const int next = NextIdentifierPosition(m_Data, m_ChunkSize, pos);
            if (next < 0)
                return FALSE;
            if ((CKDWORD)m_Data[pos] == identifier) {
                m_ChunkParser->PrevIdentifierPos = pos;
                m_ChunkParser->CurrentPos = pos + 2;
                return TRUE;
            }
            if (!next)
                break;
            pos = next;
        }
    }
    return FALSE;
}

int CKStateChunk::SeekIdentifierAndReturnSize(CKDWORD identifier) {
    if (!m_Data || m_ChunkSize < 2)
        return -1;
    if (!m_ChunkParser)
        StartRead();

    int pos = 0;
    do {
        const int next = NextIdentifierPosition(m_Data, m_ChunkSize, pos);
        if (next < 0)
            return -1;
        if ((CKDWORD)m_Data[pos] == identifier) {
            const int words = (next ? next : m_ChunkSize) - pos - 2;
            if (words > INT_MAX / (int)sizeof(int))
                return -1;
            m_ChunkParser->PrevIdentifierPos = pos;
            m_ChunkParser->CurrentPos = pos + 2;
            return words * sizeof(int);
        }
        pos = next;
    } while (pos);
    return -1;
}

void CKStateChunk::Skip(int DwordCount) {
    CheckSize(DwordCount * sizeof(int));
    if (m_ChunkParser)
        m_ChunkParser->CurrentPos += DwordCount;
}

void CKStateChunk::Goto(int DwordOffset) {
    if (m_ChunkParser)
        m_ChunkParser->CurrentPos = DwordOffset;
}

int CKStateChunk::GetCurrentPos() {
    if (m_ChunkParser)
        return m_ChunkParser->CurrentPos;
    else
        return -1;
}

void *CKStateChunk::LockWriteBuffer(int DwordCount) {
    if (!m_ChunkParser)
        return nullptr;
    CheckSize(DwordCount * sizeof(int));
    return &m_Data[m_ChunkParser->CurrentPos];
}

void *CKStateChunk::LockReadBuffer() {
    if (!m_ChunkParser)
        return nullptr;
    return &m_Data[m_ChunkParser->CurrentPos];
}

void CKStateChunk::AddChunk(CKStateChunk *chunk) {
    if (!m_ChunkParser || !chunk || !chunk->m_Data || chunk->m_ChunkSize == 0)
        return;

    CheckSize(chunk->m_ChunkSize * sizeof(int));
    memcpy(&m_Data[m_ChunkParser->CurrentPos], chunk->m_Data, chunk->m_ChunkSize * sizeof(int));
    if (m_ChunkParser->PrevIdentifierPos != m_ChunkParser->CurrentPos)
        m_Data[m_ChunkParser->PrevIdentifierPos + 1] = m_ChunkParser->CurrentPos;

    // IDA: chunka starts as CurrentPos, then follows the linked list
    int j = m_ChunkParser->CurrentPos;
    if (m_Data[j + 1] != 0) {
        do {
            int *p = &m_Data[j + 1];
            j = *p + m_ChunkParser->CurrentPos;
            *p = j;
        } while (m_Data[j + 1] != 0);
    }

    if (chunk->m_Ids) {
        if (!m_Ids)
            m_Ids = new IntListStruct;
        m_Ids->Append(chunk->m_Ids, m_ChunkParser->CurrentPos);
    }

    if (chunk->m_Chunks) {
        if (!m_Chunks)
            m_Chunks = new IntListStruct;
        m_Chunks->Append(chunk->m_Chunks, m_ChunkParser->CurrentPos);
    }

    if (chunk->m_Managers) {
        if (!m_Managers)
            m_Managers = new IntListStruct;
        m_Managers->Append(chunk->m_Managers, m_ChunkParser->CurrentPos);
    }

    m_ChunkParser->PrevIdentifierPos = j;
    m_ChunkParser->CurrentPos += chunk->m_ChunkSize;;
    m_DataVersion = chunk->m_DataVersion;
    m_ChunkVersion = chunk->m_ChunkVersion;
    m_File = chunk->m_File;
}

void CKStateChunk::AddChunkAndDelete(CKStateChunk *chunk) {
    if (!m_ChunkParser || !chunk || !chunk->m_Data)
        return;

    m_Dynamic = chunk->m_Dynamic;
    if (m_ChunkParser->DataSize != 0
        || m_ChunkParser->CurrentPos != 0
        || m_ChunkParser->PrevIdentifierPos != 0
        || m_Ids
        || m_Chunks
        || m_Managers) {
        AddChunk(chunk);
    } else {
        // IDA: Copy ChunkParser contents (not pointer), then zero source
        if (chunk->m_ChunkParser) {
            *m_ChunkParser = *chunk->m_ChunkParser;
            chunk->m_ChunkParser->Clear();
        }
        m_ChunkSize = chunk->m_ChunkSize;
        m_Data = chunk->m_Data;
        m_Ids = chunk->m_Ids;
        m_Chunks = chunk->m_Chunks;
        m_Managers = chunk->m_Managers;
        m_File = chunk->m_File;
        m_DataVersion = chunk->m_DataVersion;
        m_ChunkVersion = chunk->m_ChunkVersion;
        chunk->m_ChunkSize = 0;
        chunk->m_Data = nullptr;
        chunk->m_Managers = nullptr;
        chunk->m_Chunks = nullptr;
        chunk->m_Ids = nullptr;
    }

    delete chunk;
}

void CKStateChunk::StartManagerSequence(CKGUID man, int count) {
    if (!m_Managers)
        m_Managers = new IntListStruct;

    m_Managers->AddEntries(m_ChunkParser->CurrentPos);
    // IDA: CheckSize(4 * count + 12) - space for count + guid(2) + data
    CheckSize(4 * count + 12);
    m_Data[m_ChunkParser->CurrentPos++] = count;
    m_Data[m_ChunkParser->CurrentPos++] = man.d1;
    m_Data[m_ChunkParser->CurrentPos++] = man.d2;
}

void CKStateChunk::WriteManagerSequence(int val) {
    m_Data[m_ChunkParser->CurrentPos++] = val;
}

void CKStateChunk::WriteManagerInt(CKGUID Manager, int val) {
    // IDA: CheckSize called BEFORE checking m_Managers
    CheckSize(12);  // guid(2) + value = 3 ints = 12 bytes
    if (!m_Managers)
        m_Managers = new IntListStruct;

    m_Managers->AddEntry(m_ChunkParser->CurrentPos);
    m_Data[m_ChunkParser->CurrentPos++] = Manager.d1;
    m_Data[m_ChunkParser->CurrentPos++] = Manager.d2;
    m_Data[m_ChunkParser->CurrentPos++] = val;
}

void CKStateChunk::WriteArray_LEndian(int elementCount, int elementSize, void *srcData) {
    if (srcData && elementCount > 0 && elementSize > 0) {
        // Check for integer overflow in total bytes calculation
        if (elementCount > INT_MAX / elementSize) {
            // Handle overflow
            CheckSize(8);
            m_Data[m_ChunkParser->CurrentPos++] = 0;
            m_Data[m_ChunkParser->CurrentPos++] = 0;
            return;
        }

        // Calculate total bytes and required dword count (rounding up)
        const size_t totalBytes = static_cast<size_t>(elementSize) * static_cast<size_t>(elementCount);
        if (totalBytes > static_cast<size_t>(INT_MAX)) {
            CheckSize(8);
            m_Data[m_ChunkParser->CurrentPos++] = 0;
            m_Data[m_ChunkParser->CurrentPos++] = 0;
            return;
        }
        const size_t dwordCount = (totalBytes + sizeof(int) - 1) / sizeof(int); // Convert bytes to 4-byte dwords

        // Ensure buffer has space for: [totalBytes (int)] + [count (int)] + data
        const size_t requiredBytes = sizeof(int) * 2 + dwordCount * sizeof(int);
        if (requiredBytes > static_cast<size_t>(INT_MAX)) {
            CheckSize(8);
            m_Data[m_ChunkParser->CurrentPos++] = 0;
            m_Data[m_ChunkParser->CurrentPos++] = 0;
            return;
        }
        CheckSize(static_cast<int>(requiredBytes));

        // Write array header
        m_Data[m_ChunkParser->CurrentPos++] = static_cast<int>(totalBytes);
        m_Data[m_ChunkParser->CurrentPos++] = elementCount;

        // Copy array data
        memcpy(&m_Data[m_ChunkParser->CurrentPos], srcData, totalBytes);
        m_ChunkParser->CurrentPos += static_cast<int>(dwordCount);
    } else {
        // Write empty array marker
        CheckSize(8); // Space for two zero ints
        m_Data[m_ChunkParser->CurrentPos++] = 0;
        m_Data[m_ChunkParser->CurrentPos++] = 0;
    }
}

void CKStateChunk::WriteArray_LEndian16(int elementCount, int elementSize, void *srcData) {
    WriteArray_LEndian(elementCount, elementSize, srcData);
}

int CKStateChunk::StartManagerReadSequence(CKGUID *guid) {
    if (!m_ChunkParser || m_ChunkSize - m_ChunkParser->CurrentPos < 3)
        return 0;
    int i = m_Data[m_ChunkParser->CurrentPos++];
    if (guid)
        *guid = *(CKGUID *) &m_Data[m_ChunkParser->CurrentPos];
    m_ChunkParser->CurrentPos += 2;
    return i;
}

int CKStateChunk::ReadManagerInt(CKGUID *guid) {
    if (!m_ChunkParser || m_ChunkSize - m_ChunkParser->CurrentPos < 3)
        return 0;
    if (guid)
        *guid = *(CKGUID *) &m_Data[m_ChunkParser->CurrentPos];
    m_ChunkParser->CurrentPos += 2;
    return m_Data[m_ChunkParser->CurrentPos++];
}

int CKStateChunk::ReadArray_LEndian(void **array) {
    ChunkParser *parser = m_ChunkParser;
    if (parser && parser->CurrentPos < m_ChunkSize) {
        if (m_ChunkSize - parser->CurrentPos < 2) {
            *array = nullptr;
            parser->CurrentPos = m_ChunkSize;
            return 0;
        }
        // Read array metadata
        const int dataSizeBytes = m_Data[parser->CurrentPos++];
        const int elementCount = m_Data[parser->CurrentPos++];

        if (dataSizeBytes > 0 && elementCount > 0) {
            // Bounds check before allocation
            if (static_cast<size_t>(dataSizeBytes) > static_cast<size_t>(m_ChunkSize - parser->CurrentPos) * sizeof(int)) {
                *array = nullptr;
                return 0;
            }
            const int dwordCount = static_cast<int>((static_cast<size_t>(dataSizeBytes) + sizeof(int) - 1) / sizeof(int));

            // Allocate and check allocation success
            void *arrayData = new CKBYTE[dataSizeBytes];
            if (!arrayData) {
                *array = nullptr;
                return 0;
            }

            memcpy(arrayData, &m_Data[parser->CurrentPos], dataSizeBytes);
            // Update parser position
            parser->CurrentPos += dwordCount;
            *array = arrayData;
            return elementCount;
        }

        // Invalid size parameters
        *array = nullptr;
    } else if (m_File) {
        // Report read error through context
        m_File->m_Context->OutputToConsole("Chunk Read Error", true);
    }

    return 0;
}

int CKStateChunk::ReadArray_LEndian16(void **array) {
    return ReadArray_LEndian(array);
}

int CKStateChunk::ReadManagerIntSequence() {
    if (!m_ChunkParser || m_ChunkParser->CurrentPos >= m_ChunkSize)
        return 0;
    return m_Data[m_ChunkParser->CurrentPos++];
}

void CKStateChunk::WriteObjectID(CK_ID obj) {
    CheckSize(sizeof(int));
    if (m_File) {
        m_Data[m_ChunkParser->CurrentPos] = m_File->SaveFindObjectIndex(obj);
    } else if (obj) {
        if (!m_Ids)
            m_Ids = new IntListStruct;
        m_Ids->AddEntry(m_ChunkParser->CurrentPos);
        m_Data[m_ChunkParser->CurrentPos] = (int) obj;
    } else {
        m_Data[m_ChunkParser->CurrentPos] = 0;
    }
    ++m_ChunkParser->CurrentPos;
}

void CKStateChunk::WriteObject(CKObject *obj) {
    if (m_ChunkClassID == -1 || obj && (m_Dynamic || !obj->IsDynamic()))
        WriteObjectID((obj) ? obj->GetID() : 0);
    else
        WriteObjectID(0);
}

void CKStateChunk::WriteObjectIDSequence(CK_ID id) {
    CheckSize(sizeof(int));
    if (m_File)
        m_Data[m_ChunkParser->CurrentPos] = m_File->SaveFindObjectIndex(id);
    else
        m_Data[m_ChunkParser->CurrentPos] = (int) id;
    ++m_ChunkParser->CurrentPos;
}

void CKStateChunk::WriteObjectSequence(CKObject *obj) {
    if (m_ChunkClassID == -1 || obj && (m_Dynamic || !obj->IsDynamic()))
        WriteObjectIDSequence((obj) ? obj->GetID() : 0);
    else
        WriteObjectIDSequence(0);
}

void CKStateChunk::StartObjectIDSequence(int count) {
    CheckSize(sizeof(int));
    if (count != 0 && !m_File) {
        if (!m_Ids)
            m_Ids = new IntListStruct;
        m_Ids->AddEntries(m_ChunkParser->CurrentPos);
    }
    m_Data[m_ChunkParser->CurrentPos++] = count;
}

CK_ID CKStateChunk::ReadObjectID() {
    if (!m_ChunkParser || m_ChunkParser->CurrentPos >= m_ChunkSize) {
        if (m_File)
            m_File->m_Context->OutputToConsole("Chunk Read error");
        return 0;
    }

    int id = m_Data[m_ChunkParser->CurrentPos];
    if (m_ChunkVersion >= CHUNK_VERSION1) {
        ++m_ChunkParser->CurrentPos;
        if (!m_File)
            return id;
        if (id >= 0)
            return m_File->LoadFindObject(id);
    } else {
        ++m_ChunkParser->CurrentPos;
        if (id != 0) {
            if (m_ChunkParser->CurrentPos + 3 > m_ChunkSize) {
                if (m_File)
                    m_File->m_Context->OutputToConsole("Chunk Read error (legacy format)");
                return 0;
            }
            m_ChunkParser->CurrentPos += 2;
            return m_Data[m_ChunkParser->CurrentPos++];
        }
    }

    return 0;
}

CKObject *CKStateChunk::ReadObject(CKContext *context) {
    if (!m_ChunkParser || m_ChunkParser->CurrentPos >= m_ChunkSize) {
        if (m_File)
            m_File->m_Context->OutputToConsole("Chunk Read error");
        return nullptr;
    }
    return context->GetObject(ReadObjectID());
}

void CKStateChunk::WriteObjectArray(CKObjectArray *array, CKContext *context) {
    int objectCount = (array) ? array->GetCount() : 0;
    CheckSize((objectCount + 1) * sizeof(int));
    StartObjectIDSequence(objectCount);
    if (array) {
        array->Reset();
        while (!array->EndOfList()) {
            CK_ID id = 0;
            if (context) {
                CKObject *object = array->GetData(context);
                if (object && (m_ChunkClassID == -1 || m_Dynamic || !object->IsDynamic()))
                    id = object->GetID();
            } else {
                id = array->GetDataId();
            }
            if (m_File) {
                int index = -1;
                XFileObjectsTableIt it = m_File->m_ObjectsHashTable.Find(id);
                if (it != m_File->m_ObjectsHashTable.End())
                    index = *it;
                m_Data[m_ChunkParser->CurrentPos++] = index;
            } else {
                m_Data[m_ChunkParser->CurrentPos++] = id;
            }
            array->Next();
        }
    }
}

void CKStateChunk::ReadObjectArray(CKObjectArray *array) {
    if (!m_ChunkParser || m_ChunkParser->CurrentPos >= m_ChunkSize) {
        if (m_File)
            m_File->m_Context->OutputToConsole("Chunk Read error");
        return;
    }

    int count = m_Data[m_ChunkParser->CurrentPos++];
    if (count == 0) {
        if (array)
            array->Clear();
        return;
    }

    if (m_ChunkVersion < CHUNK_VERSION1) {
        if (m_ChunkSize - m_ChunkParser->CurrentPos < 5) {
            m_ChunkParser->CurrentPos = m_ChunkSize;
            if (array)
                array->Clear();
            return;
        }
        m_ChunkParser->CurrentPos += 4;
        count = m_Data[m_ChunkParser->CurrentPos++];
    }

    if (count < 0 || count > m_ChunkSize - m_ChunkParser->CurrentPos) {
        m_ChunkParser->CurrentPos = m_ChunkSize;
        if (array)
            array->Clear();
        return;
    }

    if (!array) {
        m_ChunkParser->CurrentPos += count;
        return;
    }

    array->Clear();
    if (count + m_ChunkParser->CurrentPos <= m_ChunkSize) {
        if (m_File) {
            for (int i = 0; i < count; ++i) {
                int index = m_Data[m_ChunkParser->CurrentPos++];
                CK_ID id = 0;
                if (index >= 0 && index < m_File->m_FileObjects.Size())
                    id = m_File->m_FileObjects[index].CreatedObject;
                array->InsertRear(id);
            }
        } else {
            for (int i = 0; i < count; ++i) {
                CK_ID id = m_Data[m_ChunkParser->CurrentPos++];
                array->InsertRear(id);
            }
        }
    }
}

const XObjectArray &CKStateChunk::ReadXObjectArray() {
    m_TempXOA.Resize(0);

    if (!m_ChunkParser || m_ChunkParser->CurrentPos >= m_ChunkSize) {
        if (m_File)
            m_File->m_Context->OutputToConsole("Chunk Read error");
        return m_TempXOA;
    }

    int count = StartReadSequence();
    if (count != 0) {
        if (m_ChunkVersion < CHUNK_VERSION1) {
            if (m_ChunkSize - m_ChunkParser->CurrentPos < 5) {
                m_ChunkParser->CurrentPos = m_ChunkSize;
                return m_TempXOA;
            }
            m_ChunkParser->CurrentPos += 4;
            count = ReadInt();
        }
        if (count < 0 || count > m_ChunkSize - m_ChunkParser->CurrentPos) {
            m_ChunkParser->CurrentPos = m_ChunkSize;
            return m_TempXOA;
        }
        if (m_ChunkVersion < CHUNK_VERSION1) {
            m_TempXOA.Resize(count);
            for (int i = 0; i < count; ++i)
                m_TempXOA[i] = m_Data[m_ChunkParser->CurrentPos++];
        } else {
            m_TempXOA.Resize(count);
            if (count + m_ChunkParser->CurrentPos <= m_ChunkSize) {
                if (m_File) {
                    for (int i = 0; i < count; ++i) {
                        int index = m_Data[m_ChunkParser->CurrentPos++];
                        CK_ID id = 0;
                        if (index >= 0 && index < m_File->m_FileObjects.Size())
                            id = m_File->m_FileObjects[index].CreatedObject;
                        m_TempXOA[i] = id;
                    }
                } else {
                    for (int i = 0; i < count; ++i)
                        m_TempXOA[i] = m_Data[m_ChunkParser->CurrentPos++];
                }
            }
        }
    }

    return m_TempXOA;
}

const XObjectPointerArray &CKStateChunk::ReadXObjectArray(CKContext *context) {
    m_TempXOPA.Resize(0);
    if (!m_ChunkParser || m_ChunkParser->CurrentPos >= m_ChunkSize) {
        if (m_File)
            m_File->m_Context->OutputToConsole("Chunk Read error");
        return m_TempXOPA;
    }

    int count = StartReadSequence();
    if (count != 0) {
        if (m_ChunkVersion < CHUNK_VERSION1) {
            if (m_ChunkSize - m_ChunkParser->CurrentPos < 5) {
                m_ChunkParser->CurrentPos = m_ChunkSize;
                return m_TempXOPA;
            }
            m_ChunkParser->CurrentPos += 4;
            count = ReadInt();
        }
        if (count < 0 || count > m_ChunkSize - m_ChunkParser->CurrentPos) {
            m_ChunkParser->CurrentPos = m_ChunkSize;
            return m_TempXOPA;
        }
        if (m_ChunkVersion < CHUNK_VERSION1) {
            m_TempXOPA.Reserve(count);
            for (int i = 0; i < count; ++i) {
                CK_ID id = m_Data[m_ChunkParser->CurrentPos++];
                CKObject *obj = context->GetObject(id);
                if (obj)
                    m_TempXOPA.PushBack(obj);
            }
        } else {
            m_TempXOPA.Reserve(count);
            if (count + m_ChunkParser->CurrentPos <= m_ChunkSize) {
                if (m_File) {
                    for (int i = 0; i < count; ++i) {
                        int index = m_Data[m_ChunkParser->CurrentPos++];
                        CK_ID id = 0;
                        if (index >= 0 && index < m_File->m_FileObjects.Size())
                            id = m_File->m_FileObjects[index].CreatedObject;
                        CKObject *obj = context->GetObject(id);
                        if (obj)
                            m_TempXOPA.PushBack(obj);
                    }
                } else {
                    for (int i = 0; i < count; ++i) {
                        CK_ID id = m_Data[m_ChunkParser->CurrentPos++];
                        CKObject *obj = context->GetObject(id);
                        if (obj)
                            m_TempXOPA.PushBack(obj);
                    }
                }
            }
        }
    }

    return m_TempXOPA;
}

CKObjectArray *CKStateChunk::ReadObjectArray() {
    if (!m_ChunkParser || m_ChunkParser->CurrentPos >= m_ChunkSize) {
        if (m_File)
            m_File->m_Context->OutputToConsole("Chunk Read error");
        return nullptr;
    }

    int count = m_Data[m_ChunkParser->CurrentPos++];
    if (count == 0)
        return nullptr;

    if (m_ChunkVersion < CHUNK_VERSION1) {
        if (m_ChunkSize - m_ChunkParser->CurrentPos < 5) {
            m_ChunkParser->CurrentPos = m_ChunkSize;
            return nullptr;
        }
        m_ChunkParser->CurrentPos += 4;
        count = m_Data[m_ChunkParser->CurrentPos++];
        if (count == 0)
            return nullptr;
    }

    if (count < 0 || count > m_ChunkSize - m_ChunkParser->CurrentPos) {
        m_ChunkParser->CurrentPos = m_ChunkSize;
        return nullptr;
    }

    CKObjectArray *array = nullptr;
    if (count + m_ChunkParser->CurrentPos <= m_ChunkSize) {
        array = new CKObjectArray;
        if (!array) {
            m_ChunkParser->CurrentPos += count;
            return nullptr;
        }

        if (m_File) {
            for (int i = 0; i < count; ++i) {
                int index = m_Data[m_ChunkParser->CurrentPos++];
                CK_ID id = 0;
                if (index >= 0 && index < m_File->m_FileObjects.Size())
                    id = m_File->m_FileObjects[index].CreatedObject;
                array->InsertRear(id);
            }
        } else {
            for (int i = 0; i < count; ++i) {
                CK_ID id = m_Data[m_ChunkParser->CurrentPos++];
                array->InsertRear(id);
            }
        }
    }

    return array;
}

void CKStateChunk::WriteSubChunk(CKStateChunk *sub) {
    int size = 4;
    if (sub) {
        size = 8 * sizeof(int);
        if (sub->m_ChunkSize != 0)
            size += sub->m_ChunkSize * sizeof(int);
        if (sub->m_Ids)
            size += sub->m_Ids->Size * sizeof(int);
        if (sub->m_Chunks)
            size += sub->m_Chunks->Size * sizeof(int);
        if (sub->m_Managers)
            size += sub->m_Managers->Size * sizeof(int);
    }
    CheckSize(size);
    m_Data[m_ChunkParser->CurrentPos++] = size / sizeof(int) - 1;
    if (sub) {
        if (!m_Chunks)
            m_Chunks = new IntListStruct;
        m_Chunks->AddEntry(m_ChunkParser->CurrentPos - 1);
        m_Data[m_ChunkParser->CurrentPos++] = sub->m_ChunkClassID;
        m_Data[m_ChunkParser->CurrentPos++] = static_cast<unsigned short>(sub->m_DataVersion) |
                                             (static_cast<unsigned int>(static_cast<unsigned short>(sub->m_ChunkVersion)) << 16);
        m_Data[m_ChunkParser->CurrentPos++] = sub->m_ChunkSize;
        m_Data[m_ChunkParser->CurrentPos++] = sub->m_File != nullptr;
        m_Data[m_ChunkParser->CurrentPos++] = (sub->m_Ids) ? sub->m_Ids->Size : 0;
        m_Data[m_ChunkParser->CurrentPos++] = (sub->m_Chunks) ? sub->m_Chunks->Size : 0;
        m_Data[m_ChunkParser->CurrentPos++] = (sub->m_Managers) ? sub->m_Managers->Size : 0;
        if (sub->m_ChunkSize != 0)
            WriteBufferNoSize_LEndian(sub->m_ChunkSize * sizeof(int), sub->m_Data);
        if (sub->m_Ids && sub->m_Ids->Size > 0)
            WriteBufferNoSize_LEndian(sub->m_Ids->Size * sizeof(int), sub->m_Ids->Data);
        if (sub->m_Chunks && sub->m_Chunks->Size > 0)
            WriteBufferNoSize_LEndian(sub->m_Chunks->Size * sizeof(int), sub->m_Chunks->Data);
        if (sub->m_Managers && sub->m_Managers->Size > 0)
            WriteBufferNoSize_LEndian(sub->m_Managers->Size * sizeof(int), sub->m_Managers->Data);
    }
}

void CKStateChunk::StartSubChunkSequence(int count) {
    if (!m_Chunks)
        m_Chunks = new IntListStruct;
    // IDA: AddEntries uses CurrentPos (not CurrentPos-1)
    m_Chunks->AddEntries(m_ChunkParser->CurrentPos);
    CheckSize(sizeof(int));
    m_Data[m_ChunkParser->CurrentPos++] = count;
}

int CKStateChunk::StartReadSequence() {
    if (!m_ChunkParser || m_ChunkParser->CurrentPos >= m_ChunkSize)
        return 0;

    return m_Data[m_ChunkParser->CurrentPos++];
}

void CKStateChunk::WriteSubChunkSequence(CKStateChunk *sub) {
    int size = 4;
    if (sub) {
        size = 8 * sizeof(int);
        if (sub->m_ChunkSize != 0)
            size += sub->m_ChunkSize * sizeof(int);
        if (sub->m_Ids)
            size += sub->m_Ids->Size * sizeof(int);
        if (sub->m_Chunks)
            size += sub->m_Chunks->Size * sizeof(int);
        if (sub->m_Managers)
            size += sub->m_Managers->Size * sizeof(int);
    }
    CheckSize(size);
    m_Data[m_ChunkParser->CurrentPos++] = size / sizeof(int) - 1;
    if (sub) {
        m_Data[m_ChunkParser->CurrentPos++] = sub->m_ChunkClassID;
        m_Data[m_ChunkParser->CurrentPos++] = static_cast<unsigned short>(sub->m_DataVersion) |
                                             (static_cast<unsigned int>(static_cast<unsigned short>(sub->m_ChunkVersion)) << 16);
        m_Data[m_ChunkParser->CurrentPos++] = sub->m_ChunkSize;
        m_Data[m_ChunkParser->CurrentPos++] = sub->m_File != nullptr;
        m_Data[m_ChunkParser->CurrentPos++] = (sub->m_Ids) ? sub->m_Ids->Size : 0;
        m_Data[m_ChunkParser->CurrentPos++] = (sub->m_Chunks) ? sub->m_Chunks->Size : 0;
        m_Data[m_ChunkParser->CurrentPos++] = (sub->m_Managers) ? sub->m_Managers->Size : 0;
        if (sub->m_ChunkSize != 0)
            WriteBufferNoSize_LEndian(sub->m_ChunkSize * sizeof(int), sub->m_Data);
        if (sub->m_Ids && sub->m_Ids->Size > 0)
            WriteBufferNoSize_LEndian(sub->m_Ids->Size * sizeof(int), sub->m_Ids->Data);
        if (sub->m_Chunks && sub->m_Chunks->Size > 0)
            WriteBufferNoSize_LEndian(sub->m_Chunks->Size * sizeof(int), sub->m_Chunks->Data);
        if (sub->m_Managers && sub->m_Managers->Size > 0)
            WriteBufferNoSize_LEndian(sub->m_Managers->Size * sizeof(int), sub->m_Managers->Data);
    }
}

CKStateChunk *CKStateChunk::ReadSubChunk() {
    if (!m_ChunkParser || m_ChunkParser->CurrentPos >= m_ChunkSize) {
        if (m_File)
            m_File->m_Context->OutputToConsole("Chunk Read error");
        return nullptr;
    }

    int size = m_Data[m_ChunkParser->CurrentPos++];
    if (size <= 0 || size > m_ChunkSize - m_ChunkParser->CurrentPos)
        return nullptr;

    const int endPos = m_ChunkParser->CurrentPos + size;
    if (size < 3) {
        m_ChunkParser->CurrentPos = endPos;
        return nullptr;
    }
    // Older embedded records can appear inside a newer parent chunk.
    const bool modernHeader = m_ChunkVersion >= CHUNK_VERSION1 &&
                              m_Data[m_ChunkParser->CurrentPos + 1] != size - 4;
    if (modernHeader && size < (m_ChunkVersion > CHUNK_VERSION1 ? 7 : 6)) {
        m_ChunkParser->CurrentPos = endPos;
        return nullptr;
    }

    int classID = m_Data[m_ChunkParser->CurrentPos++];
    CKStateChunk *sub = CreateCKStateChunk(classID, nullptr);

    if (modernHeader) {
        int version = m_Data[m_ChunkParser->CurrentPos++];
        sub->m_DataVersion = (short int) (version & 0x0000FFFF);
        sub->m_ChunkVersion = (short int) ((version & 0xFFFF0000) >> 16);
        sub->m_ChunkSize = m_Data[m_ChunkParser->CurrentPos++];
        CKBOOL hasFile = m_Data[m_ChunkParser->CurrentPos++];
        int idCount = m_Data[m_ChunkParser->CurrentPos++];
        int chunkCount = m_Data[m_ChunkParser->CurrentPos++];
        int managerCount = 0;
        if (m_ChunkVersion > 4)
            managerCount = m_Data[m_ChunkParser->CurrentPos++];
        const int remaining = endPos - m_ChunkParser->CurrentPos;
        if (sub->m_ChunkSize < 0 || idCount < 0 || chunkCount < 0 || managerCount < 0 ||
            sub->m_ChunkSize > remaining || idCount > remaining - sub->m_ChunkSize ||
            chunkCount > remaining - sub->m_ChunkSize - idCount ||
            managerCount > remaining - sub->m_ChunkSize - idCount - chunkCount) {
            delete sub;
            m_ChunkParser->CurrentPos = endPos;
            return nullptr;
        }
        if (sub->m_ChunkSize != 0) {
            sub->m_Data = new int[sub->m_ChunkSize];
            if (!sub->m_Data) {
                delete sub;
                return nullptr;
            }
            ReadAndFillBuffer(sub->m_ChunkSize * sizeof(int), sub->m_Data);
        }

        if (idCount > 0) {
            sub->m_Ids = new IntListStruct;
            sub->m_Ids->AllocatedSize = idCount;
            sub->m_Ids->Size = idCount;
            sub->m_Ids->Data = new int[idCount];
            if (!sub->m_Ids->Data) {
                delete sub;
                return nullptr;
            }
            ReadAndFillBuffer(idCount * sizeof(int), sub->m_Ids->Data);
        }

        if (chunkCount > 0) {
            sub->m_Chunks = new IntListStruct;
            sub->m_Chunks->AllocatedSize = chunkCount;
            sub->m_Chunks->Size = chunkCount;
            sub->m_Chunks->Data = new int[chunkCount];
            if (!sub->m_Chunks->Data) {
                delete sub;
                return nullptr;
            }
            ReadAndFillBuffer(chunkCount * sizeof(int), sub->m_Chunks->Data);
        }

        if (managerCount > 0) {
            sub->m_Managers = new IntListStruct;
            sub->m_Managers->AllocatedSize = managerCount;
            sub->m_Managers->Size = managerCount;
            sub->m_Managers->Data = new int[managerCount];
            if (!sub->m_Managers->Data) {
                delete sub;
                return nullptr;
            }
            ReadAndFillBuffer(managerCount * sizeof(int), sub->m_Managers->Data);
        }

        if (hasFile == 1 && m_File)
            sub->m_File = m_File;

        return sub;
    } else {
        sub->m_ChunkSize = m_Data[m_ChunkParser->CurrentPos++];
        ++m_ChunkParser->CurrentPos;
        if (sub->m_ChunkSize < 0 || sub->m_ChunkSize > endPos - m_ChunkParser->CurrentPos) {
            delete sub;
            m_ChunkParser->CurrentPos = endPos;
            return nullptr;
        }
        if (sub->m_ChunkSize == 0)
            return sub;
        sub->m_Data = new int[sub->m_ChunkSize];
        if (sub->m_Data) {
            memcpy(sub->m_Data, &m_Data[m_ChunkParser->CurrentPos], sub->m_ChunkSize * sizeof(int));
            m_ChunkParser->CurrentPos += sub->m_ChunkSize;
            return sub;
        }
    }

    delete sub;
    return nullptr;
}

void CKStateChunk::WriteByte(CKCHAR byte) {
    CheckSize(sizeof(int));
    // Byte records sign-extend to a DWORD even when plain char is unsigned.
    m_Data[m_ChunkParser->CurrentPos++] = static_cast<signed char>(byte);
}

CKBYTE CKStateChunk::ReadByte() {
    if (!m_ChunkParser || m_ChunkParser->CurrentPos >= m_ChunkSize)
        return 0;
    return m_Data[m_ChunkParser->CurrentPos++];
}

void CKStateChunk::WriteWord(CKWORD data) {
    CheckSize(sizeof(int));
    m_Data[m_ChunkParser->CurrentPos++] = data;
}

CKWORD CKStateChunk::ReadWord() {
    if (!m_ChunkParser || m_ChunkParser->CurrentPos >= m_ChunkSize)
        return 0;
    return m_Data[m_ChunkParser->CurrentPos++];
}

void CKStateChunk::WriteInt(int data) {
    CheckSize(sizeof(int));
    m_Data[m_ChunkParser->CurrentPos++] = data;
}

int CKStateChunk::ReadInt() {
    if (!m_ChunkParser || m_ChunkParser->CurrentPos >= m_ChunkSize) {
        if (m_File)
            m_File->m_Context->OutputToConsole("Chunk Read error");
        return 0;
    }
    return m_Data[m_ChunkParser->CurrentPos++];
}

void CKStateChunk::WriteDword(CKDWORD data) {
    WriteInt(data);
}

CKDWORD CKStateChunk::ReadDword() {
    return ReadInt();
}

void CKStateChunk::WriteDwordAsWords(CKDWORD data) {
    WriteInt(data);
}

CKDWORD CKStateChunk::ReadDwordAsWords() {
    return ReadInt();
}

void CKStateChunk::WriteGuid(CKGUID data) {
    CheckSize(sizeof(CKGUID));
    m_Data[m_ChunkParser->CurrentPos++] = data.d1;
    m_Data[m_ChunkParser->CurrentPos++] = data.d2;
}

CKGUID CKStateChunk::ReadGuid() {
    CKGUID guid;
    if (!m_ChunkParser || m_ChunkParser->CurrentPos + 2 > m_ChunkSize)
        return guid;
    guid.d1 = m_Data[m_ChunkParser->CurrentPos++];
    guid.d2 = m_Data[m_ChunkParser->CurrentPos++];
    return guid;
}

void CKStateChunk::WriteFloat(float data) {
    WriteDword(*(CKDWORD *) &data);
}

float CKStateChunk::ReadFloat() {
    if (!m_ChunkParser || m_ChunkParser->CurrentPos >= m_ChunkSize) {
        if (m_File)
            m_File->m_Context->OutputToConsole("Chunk Read error");
        return 0;
    }
    return *(float *) &m_Data[m_ChunkParser->CurrentPos++];
}

void CKStateChunk::WriteBuffer(int size, void *buf) {
    WriteBuffer_LEndian(size, buf);
}

void CKStateChunk::WriteBuffer_LEndian(int size, void *buf) {
    if (!buf) {
        // IDA: CheckSize(4) for null buffer
        CheckSize(sizeof(int));
        m_Data[m_ChunkParser->CurrentPos++] = 0;
    } else {
        int sz = (size + 3) / sizeof(int);
        CheckSize((sz + 1) * sizeof(int));
        m_Data[m_ChunkParser->CurrentPos++] = size;
        if (sz > 0) m_Data[m_ChunkParser->CurrentPos + sz - 1] = 0;
        memcpy(&m_Data[m_ChunkParser->CurrentPos], buf, size);
        m_ChunkParser->CurrentPos += sz;
    }
}

void CKStateChunk::WriteBuffer_LEndian16(int size, void *buf) {
    WriteBuffer_LEndian(size, buf);
}

void CKStateChunk::WriteBufferNoSize(int size, void *buf) {
    WriteBufferNoSize_LEndian(size, buf);
}

void CKStateChunk::WriteBufferNoSize_LEndian(int size, void *buf) {
    if (buf) {
        int sz = (size + 3) / sizeof(int);
        CheckSize(sz * sizeof(int));
        if (sz > 0) m_Data[m_ChunkParser->CurrentPos + sz - 1] = 0;
        memcpy(&m_Data[m_ChunkParser->CurrentPos], buf, size);
        m_ChunkParser->CurrentPos += sz;
    }
}

void CKStateChunk::WriteBufferNoSize_LEndian16(int size, void *buf) {
    WriteBufferNoSize_LEndian(size, buf);
}

int CKStateChunk::ReadBuffer(void **buffer) {
    if (!m_ChunkParser || m_ChunkParser->CurrentPos >= m_ChunkSize) {
        if (m_File)
            m_File->m_Context->OutputToConsole("Chunk Read error");
        return 0;
    }

    CKBYTE *buf = nullptr;
    int size = m_Data[m_ChunkParser->CurrentPos];
    ++m_ChunkParser->CurrentPos;
    if (size >= 0 && static_cast<size_t>(size) <= static_cast<size_t>(m_ChunkSize - m_ChunkParser->CurrentPos) * sizeof(int)) {
        const int sz = static_cast<int>((static_cast<size_t>(size) + sizeof(int) - 1) / sizeof(int));
        if (size > 0) {
            buf = new CKBYTE[size];
            if (!buf) {
                *buffer = nullptr;
                return 0;
            }
            memcpy(buf, &m_Data[m_ChunkParser->CurrentPos], size);
            m_ChunkParser->CurrentPos += sz;
        }
        *buffer = buf;
        return size;
    }

    *buffer = nullptr;
    return 0;
}

void CKStateChunk::ReadAndFillBuffer(void *buffer) {
    ReadAndFillBuffer_LEndian(buffer);
}

void CKStateChunk::ReadAndFillBuffer_LEndian(void *buffer) {
    if (!m_ChunkParser || m_ChunkParser->CurrentPos >= m_ChunkSize) {
        if (m_File)
            m_File->m_Context->OutputToConsole("Chunk Read error");
        return;
    }

    int size = m_Data[m_ChunkParser->CurrentPos];
    ++m_ChunkParser->CurrentPos;
    // The destination size is unknown here, but the stored size must stay
    // within the chunk: the native copy reads past the data otherwise.
    if (size < 0 || static_cast<size_t>(size) > static_cast<size_t>(m_ChunkSize - m_ChunkParser->CurrentPos) * sizeof(int)) {
        if (m_File)
            m_File->m_Context->OutputToConsole("Chunk Read error");
        m_ChunkParser->CurrentPos = m_ChunkSize;
        return;
    }
    const int sz = static_cast<int>((static_cast<size_t>(size) + sizeof(int) - 1) / sizeof(int));
    if (size > 0) {
        // IDA: only copy if buffer is not null
        if (buffer)
            memcpy(buffer, &m_Data[m_ChunkParser->CurrentPos], size);
    }
    m_ChunkParser->CurrentPos += sz;
}

void CKStateChunk::ReadAndFillBuffer_LEndian16(void *buffer) {
    ReadAndFillBuffer_LEndian(buffer);
}

void CKStateChunk::ReadAndFillBuffer(int size, void *buffer) {
    ReadAndFillBuffer_LEndian(size, buffer);
}

void CKStateChunk::ReadAndFillBuffer_LEndian(int size, void *buffer) {
    if (!m_ChunkParser || size < 0) {
        if (m_File)
            m_File->m_Context->OutputToConsole("Chunk Read error");
        return;
    }

    const size_t dwordCount = (static_cast<size_t>(size) + sizeof(int) - 1) / sizeof(int);
    if (dwordCount > static_cast<size_t>(INT_MAX)) {
        if (m_File)
            m_File->m_Context->OutputToConsole("Chunk Read error");
        return;
    }

    const int dwords = static_cast<int>(dwordCount);
    if (m_ChunkParser->CurrentPos < 0 || m_ChunkParser->CurrentPos + dwords > m_ChunkSize) {
        if (m_File)
            m_File->m_Context->OutputToConsole("Chunk Read error");
        m_ChunkParser->CurrentPos = m_ChunkSize;
        return;
    }

    if (buffer && size > 0)
        memcpy(buffer, &m_Data[m_ChunkParser->CurrentPos], size);
    m_ChunkParser->CurrentPos += dwords;
}

void CKStateChunk::ReadAndFillBuffer_LEndian16(int size, void *buffer) {
    ReadAndFillBuffer_LEndian(size, buffer);
}

void CKStateChunk::WriteString(CKSTRING str) {
    if (!str) {
        CheckSize(sizeof(int));
        m_Data[m_ChunkParser->CurrentPos++] = 0;
    } else {
        int len = (int)strlen(str);
        int size = len + 1;
        int dwords = (size + sizeof(int) - 1) / sizeof(int);
        CheckSize((dwords + 1) * sizeof(int));
        m_Data[m_ChunkParser->CurrentPos++] = size;
        if (size > 0) {
            m_Data[m_ChunkParser->CurrentPos + dwords - 1] = 0;
            memcpy(&m_Data[m_ChunkParser->CurrentPos], str, size);
            m_ChunkParser->CurrentPos += dwords;
        }
    }
}

int CKStateChunk::ReadString(char **str) {
    if (!m_ChunkParser || m_ChunkParser->CurrentPos >= m_ChunkSize) {
        if (m_File)
            m_File->m_Context->OutputToConsole("Chunk Read error");
        return 0;
    }

    char *s = nullptr;
    int size = m_Data[m_ChunkParser->CurrentPos];
    ++m_ChunkParser->CurrentPos;
    if (size >= 0 && static_cast<size_t>(size) <= static_cast<size_t>(m_ChunkSize - m_ChunkParser->CurrentPos) * sizeof(int)) {
        const int sz = static_cast<int>((static_cast<size_t>(size) + sizeof(int) - 1) / sizeof(int));
        if (size > 0) {
            s = new char[size];
            if (!s) {
                *str = nullptr;
                return 0;
            }
            memcpy(s, &m_Data[m_ChunkParser->CurrentPos], size);
            m_ChunkParser->CurrentPos += sz;
        }
        *str = s;
        return size;
    }

    *str = nullptr;
    return 0;
}

void CKStateChunk::ReadString(XString &str) {
    if (!m_ChunkParser || m_ChunkParser->CurrentPos >= m_ChunkSize) {
        str = "";
        return;
    }

    const int length = m_Data[m_ChunkParser->CurrentPos++];
    if (length < 0 || static_cast<size_t>(length) > static_cast<size_t>(m_ChunkSize - m_ChunkParser->CurrentPos) * sizeof(int)) {
        str = "";
        return;
    }

    if (length == 0) {
        str = "";
        return;
    }

    const char *text = reinterpret_cast<const char *>(&m_Data[m_ChunkParser->CurrentPos]);
    if (!memchr(text, 0, static_cast<size_t>(length))) {
        str = "";
        return;
    }
    const int dwordCount = static_cast<int>((static_cast<size_t>(length) + sizeof(int) - 1) / sizeof(int));
    str = text;
    m_ChunkParser->CurrentPos += dwordCount;
}

void CKStateChunk::WriteVector(const VxVector &v) {
    CheckSize(sizeof(VxVector));
    memcpy(&m_Data[m_ChunkParser->CurrentPos], &v, sizeof(VxVector));
    m_ChunkParser->CurrentPos += sizeof(VxVector) / sizeof(int);
}

void CKStateChunk::WriteVector(const VxVector *v) {
    if (v)
        WriteVector(*v);
}

void CKStateChunk::ReadVector(VxVector &v) {
    const int vectorInts = sizeof(VxVector) / sizeof(int);
    if (!m_ChunkParser || m_ChunkParser->CurrentPos + vectorInts > m_ChunkSize) {
        if (m_File)
            m_File->m_Context->OutputToConsole("Chunk Read error");
        return;
    }

    memcpy(&v, &m_Data[m_ChunkParser->CurrentPos], sizeof(VxVector));
    m_ChunkParser->CurrentPos += vectorInts;
}

void CKStateChunk::ReadVector(VxVector *v) {
    if (v)
        ReadVector(*v);
}

void CKStateChunk::WriteMatrix(const VxMatrix &mat) {
    CheckSize(sizeof(VxMatrix));
    memcpy(&m_Data[m_ChunkParser->CurrentPos], &mat, sizeof(VxMatrix));
    m_ChunkParser->CurrentPos += sizeof(VxMatrix) / sizeof(int);
}

void CKStateChunk::ReadMatrix(VxMatrix &mat) {
    const int matrixInts = sizeof(VxMatrix) / sizeof(int);  // 16 ints
    if (!m_ChunkParser || m_ChunkParser->CurrentPos + matrixInts > m_ChunkSize) {
        if (m_File)
            m_File->m_Context->OutputToConsole("Chunk Read error");
        return;
    }

    memcpy(&mat, &m_Data[m_ChunkParser->CurrentPos], sizeof(VxMatrix));
    m_ChunkParser->CurrentPos += matrixInts;
}

int CKStateChunk::ConvertToBuffer(void *buffer) {
    const bool legacy = m_ChunkVersion <= CHUNK_VERSION2;
    const int headerWords = legacy ? (m_ChunkVersion == CHUNK_VERSION2 ? 7 : 6) : 2;
    const bool hasManagers = m_Managers && (!legacy || m_ChunkVersion == CHUNK_VERSION2);
    int size = (headerWords + m_ChunkSize) * sizeof(int);
    CKBYTE chunkOptions = 0;

    // Legacy counts belong to the fixed header; modern counts precede each list.
    if (m_Ids) {
        size += (m_Ids->Size + (legacy ? 0 : 1)) * sizeof(int);
        chunkOptions |= CHNK_OPTION_IDS;
    }
    if (m_Chunks) {
        size += (m_Chunks->Size + (legacy ? 0 : 1)) * sizeof(int);
        chunkOptions |= CHNK_OPTION_CHN;
    }
    if (hasManagers) {
        size += (m_Managers->Size + (legacy ? 0 : 1)) * sizeof(int);
        chunkOptions |= CHNK_OPTION_MAN;
    }
    if (m_File) {
        chunkOptions |= CHNK_OPTION_FILE;
    }

    if (buffer) {
        int *buf = (int *) buffer;

        if (legacy) {
            // Keep the envelope consistent with its version and payload layout.
            buf[0] = static_cast<int>(static_cast<CKWORD>(m_DataVersion) |
                                      (static_cast<CKDWORD>(static_cast<CKWORD>(m_ChunkVersion)) << 16));
            buf[1] = m_ChunkClassID;
            buf[2] = m_ChunkSize;
            buf[3] = 0;
            buf[4] = m_Ids ? m_Ids->Size : 0;
            buf[5] = m_Chunks ? m_Chunks->Size : 0;
            if (m_ChunkVersion == CHUNK_VERSION2)
                buf[6] = hasManagers ? m_Managers->Size : 0;
        } else {
            const CKWORD dataVersion = static_cast<CKWORD>(m_DataVersion) |
                                       (static_cast<CKBYTE>(m_ChunkClassID) << 8);
            const CKWORD chunkVersion = static_cast<CKWORD>(m_ChunkVersion) | (chunkOptions << 8);
            buf[0] = static_cast<int>(dataVersion | (static_cast<CKDWORD>(chunkVersion) << 16));
            buf[1] = m_ChunkSize;
        }

        // Copy main data
        memcpy(&buf[headerWords], m_Data, m_ChunkSize * sizeof(int));
        int *pos = &buf[m_ChunkSize + headerWords];

        if (m_Ids) {
            if (!legacy)
                *pos++ = m_Ids->Size;
            memcpy(pos, m_Ids->Data, m_Ids->Size * sizeof(int));
            pos += m_Ids->Size;
        }
        if (m_Chunks) {
            if (!legacy)
                *pos++ = m_Chunks->Size;
            memcpy(pos, m_Chunks->Data, m_Chunks->Size * sizeof(int));
            pos += m_Chunks->Size;
        }
        if (hasManagers) {
            if (!legacy)
                *pos++ = m_Managers->Size;
            memcpy(pos, m_Managers->Data, m_Managers->Size * sizeof(int));
            pos += m_Managers->Size;
        }
    }

    return size;
}

CKBOOL CKStateChunk::ConvertFromBuffer(void *buffer) {
    if (!buffer)
        return FALSE;

    int pos = 0;
    int *buf = (int *) buffer;

    Clear();
    int val = buf[pos++];

    // Extract raw version data - do NOT mask off high bytes yet
    // as VERSION3/4 formats encode options and classID in the high bytes
    int rawDataVersion = (val & 0x0000FFFF);
    int rawChunkVersion = ((val & 0xFFFF0000) >> 16);

    // For older formats, only the low byte is the actual version
    m_DataVersion = (short) (rawDataVersion & 0x00FF);
    m_ChunkVersion = (short) (rawChunkVersion & 0x00FF);

    if (m_ChunkVersion < CHUNK_VERSION2) {
        m_ChunkClassID = buf[pos++];
        m_ChunkSize = buf[pos++];
        ++pos;
        int idCount = buf[pos++];
        int chunkCount = buf[pos++];

        if (m_ChunkSize != 0) {
            m_Data = new int[m_ChunkSize];
            if (m_Data) {
                memcpy(m_Data, &buf[pos], m_ChunkSize * sizeof(int));
                pos += m_ChunkSize;
            }
        }

        if (idCount > 0) {
            m_Ids = new IntListStruct;
            m_Ids->AllocatedSize = idCount;
            m_Ids->Size = idCount;
            m_Ids->Data = new int[idCount];
            if (m_Ids->Data) {
                memcpy(m_Ids->Data, &buf[pos], idCount * sizeof(int));
                pos += idCount;
            }
        }

        if (chunkCount > 0) {
            m_Chunks = new IntListStruct;
            m_Chunks->AllocatedSize = chunkCount;
            m_Chunks->Size = chunkCount;
            m_Chunks->Data = new int[chunkCount];
            if (m_Chunks->Data) {
                memcpy(m_Chunks->Data, &buf[pos], chunkCount * sizeof(int));
                pos += chunkCount;
            }
        }

        m_File = nullptr;
        return TRUE;
    } else if (m_ChunkVersion == CHUNK_VERSION2) {
        m_ChunkClassID = buf[pos++];
        m_ChunkSize = buf[pos++];
        ++pos;
        int idCount = buf[pos++];
        int chunkCount = buf[pos++];
        int managerCount = buf[pos++];

        if (m_ChunkSize != 0) {
            m_Data = new int[m_ChunkSize];
            if (m_Data) {
                memcpy(m_Data, &buf[pos], m_ChunkSize * sizeof(int));
                pos += m_ChunkSize;
            }
        }

        if (idCount > 0) {
            m_Ids = new IntListStruct;
            m_Ids->AllocatedSize = idCount;
            m_Ids->Size = idCount;
            m_Ids->Data = new int[idCount];
            if (m_Ids->Data) {
                memcpy(m_Ids->Data, &buf[pos], idCount * sizeof(int));
                pos += idCount;
            }
        }

        if (chunkCount > 0) {
            m_Chunks = new IntListStruct;
            m_Chunks->AllocatedSize = chunkCount;
            m_Chunks->Size = chunkCount;
            m_Chunks->Data = new int[chunkCount];
            if (m_Chunks->Data) {
                memcpy(m_Chunks->Data, &buf[pos], chunkCount * sizeof(int));
                pos += chunkCount;
            }
        }

        if (managerCount > 0) {
            m_Managers = new IntListStruct;
            m_Managers->AllocatedSize = managerCount;
            m_Managers->Size = managerCount;
            m_Managers->Data = new int[managerCount];
            if (m_Managers->Data) {
                memcpy(m_Managers->Data, &buf[pos], managerCount * sizeof(int));
                pos += managerCount;
            }
        }

        m_File = nullptr;
        return TRUE;
    } else if (m_ChunkVersion <= CHUNK_VERSION4) {
        // VERSION3/4 format packs data as:
        // [ChunkVersion(high8:options, low8:version)][DataVersion(high8:classID, low8:version)]

        // Extract options and classID from the high bytes BEFORE they were masked
        CKBYTE chunkOptions = (rawChunkVersion & 0xFF00) >> 8;
        m_ChunkClassID = (rawDataVersion & 0xFF00) >> 8;

        m_ChunkSize = buf[pos++];
        if (m_ChunkSize != 0) {
            m_Data = new int[m_ChunkSize];
            if (m_Data) {
                memcpy(m_Data, &buf[pos], m_ChunkSize * sizeof(int));
                pos += m_ChunkSize;
            }
        }

        if ((chunkOptions & CHNK_OPTION_FILE) == 0)
            m_File = nullptr;

        if ((chunkOptions & CHNK_OPTION_IDS) != 0) {
            int idCount = buf[pos++];
            if (idCount >= 0) {
                m_Ids = new IntListStruct;
                m_Ids->AllocatedSize = idCount;
                m_Ids->Size = idCount;
                m_Ids->Data = new int[idCount];
                if (m_Ids->Data) {
                    memcpy(m_Ids->Data, &buf[pos], idCount * sizeof(int));
                    pos += idCount;
                }
            }
        }

        if ((chunkOptions & CHNK_OPTION_CHN) != 0) {
            int chunkCount = buf[pos++];
            if (chunkCount >= 0) {
                m_Chunks = new IntListStruct;
                m_Chunks->AllocatedSize = chunkCount;
                m_Chunks->Size = chunkCount;
                m_Chunks->Data = new int[chunkCount];
                if (m_Chunks->Data) {
                    memcpy(m_Chunks->Data, &buf[pos], chunkCount * sizeof(int));
                    pos += chunkCount;
                }
            }
        }

        if ((chunkOptions & CHNK_OPTION_MAN) != 0) {
            int managerCount = buf[pos++];
            if (managerCount >= 0) {
                m_Managers = new IntListStruct;
                m_Managers->AllocatedSize = managerCount;
                m_Managers->Size = managerCount;
                m_Managers->Data = new int[managerCount];
                if (m_Managers->Data) {
                    memcpy(m_Managers->Data, &buf[pos], managerCount * sizeof(int));
                    pos += managerCount;
                }
            }
        }

        return TRUE;
    }

    return FALSE;
}

int CKStateChunk::RemapObject(CK_ID old_id, CK_ID new_id) {
    CKDependenciesContext depContext(nullptr);
    depContext.m_MapID.Insert(old_id, new_id);
    return RemapObjects(nullptr, &depContext);
}

int CKStateChunk::RemapParameterInt(CKGUID ParameterType, int *ConversionTable, int NbEntries) {
    if (!ConversionTable)
        return 0;
    ChunkIteratorData data;
    data.ConversionTable = ConversionTable;
    data.NbEntries = NbEntries;
    data.Guid = ParameterType;
    data.Flag = TRUE;
    data.ChunkVersion = m_ChunkVersion;
    data.Data = m_Data;
    data.ChunkSize = m_ChunkSize;
    if (m_Chunks) {
        data.Chunks = m_Chunks->Data;
        data.ChunkCount = m_Chunks->Size;
    }
    if (m_Ids) {
        data.Ids = m_Ids->Data;
        data.IdCount = m_Ids->Size;
    }
    return IterateAndDo(ParameterRemapper, &data);
}

int CKStateChunk::RemapManagerInt(CKGUID Manager, int *ConversionTable, int NbEntries) {
    // IDA: early return if no conversion table OR no managers/chunks to process
    if (!ConversionTable || (!m_Managers && !m_Chunks))
        return 0;
    ChunkIteratorData data;
    data.ConversionTable = ConversionTable;
    data.NbEntries = NbEntries;
    data.Guid = Manager;
    data.Flag = TRUE;
    data.ChunkVersion = m_ChunkVersion;
    data.Data = m_Data;
    data.ChunkSize = m_ChunkSize;
    if (m_Chunks) {
        data.Chunks = m_Chunks->Data;
        data.ChunkCount = m_Chunks->Size;
    }
    if (m_Managers) {
        data.Managers = m_Managers->Data;
        data.ManagerCount = m_Managers->Size;
    }
    return IterateAndDo(ManagerRemapper, &data);
}

int CKStateChunk::RemapObjects(CKContext *context, CKDependenciesContext *Depcontext) {
    ChunkIteratorData data;
    data.Flag = TRUE;
    data.Context = context;
    data.DepContext = Depcontext;
    data.ChunkVersion = m_ChunkVersion;
    data.Data = m_Data;
    data.ChunkSize = m_ChunkSize;
    if (m_Chunks) {
        data.Chunks = m_Chunks->Data;
        data.ChunkCount = m_Chunks->Size;
    }
    if (m_Ids) {
        data.Ids = m_Ids->Data;
        data.IdCount = m_Ids->Size;
    }
    return IterateAndDo(ObjectRemapper, &data);
}

static thread_local CKDWORD g_RedShift_LSB;
static thread_local CKDWORD g_RedQuantShift_MSB; // 8 - RedBitCount
static thread_local CKDWORD g_GreenShift_LSB;
static thread_local CKDWORD g_GreenQuantShift_MSB;
static thread_local CKDWORD g_BlueShift_LSB;
static thread_local CKDWORD g_BlueQuantShift_MSB;
static thread_local CKDWORD g_AlphaShift_LSB;
static thread_local CKDWORD g_AlphaQuantShift_MSB;

static CKBOOL CalculateShiftsForComponent(CKDWORD mask, CKDWORD &outLsbShift, CKDWORD &outQuantShift) {
    if (mask == 0) {
        outLsbShift = 0;
        outQuantShift = 8; // Effectively no quantization or full range if 0 bits
        return TRUE;
    }

    CKDWORD lsbShift = 0;
    CKDWORD tempMask = 1;
    while ((tempMask & mask) == 0) {
        tempMask <<= 1;
        lsbShift++;
        if (lsbShift >= 32) {
            // Should not happen for valid masks
            outLsbShift = 0;
            outQuantShift = 8;
            return FALSE;
        }
    }

    CKDWORD bitCount = 0;
    // tempMask now aligns with the LSB of the component mask
    while ((tempMask & mask) != 0) {
        tempMask <<= 1;
        bitCount++;
        if (bitCount > 8) return FALSE; // Component uses more than 8 bits
        if (bitCount >= 32) break;      // Safety break
    }
    if (bitCount == 0) {
        // Mask was present but no contiguous bits from LSB? Invalid mask.
        outLsbShift = 0;
        outQuantShift = 8;
        return FALSE;
    }

    outLsbShift = lsbShift;
    outQuantShift = 8 - bitCount;
    return TRUE;
}

static CKBOOL CalculateMaskShifts(CKDWORD RedMask, CKDWORD GreenMask, CKDWORD BlueMask, CKDWORD AlphaMask) {
    if (!CalculateShiftsForComponent(RedMask, g_RedShift_LSB, g_RedQuantShift_MSB)) return FALSE;
    if (!CalculateShiftsForComponent(GreenMask, g_GreenShift_LSB, g_GreenQuantShift_MSB)) return FALSE;
    if (!CalculateShiftsForComponent(BlueMask, g_BlueShift_LSB, g_BlueQuantShift_MSB)) return FALSE;
    if (!CalculateShiftsForComponent(AlphaMask, g_AlphaShift_LSB, g_AlphaQuantShift_MSB)) return FALSE;
    return TRUE;
}

void CKStateChunk::WriteReaderBitmap(const VxImageDescEx &desc, CKBitmapReader *reader, CKBitmapProperties *bp) {
    if (!m_ChunkParser)
        return;

    if (!desc.Image || !reader || !bp) {
        WriteDword(0);
        return;
    }

    CKBOOL alphaIsSaved = reader->IsAlphaSaved(bp);
    void *savedBuffer = nullptr;
    CKBYTE *converted32Bits = nullptr;

    if (desc.BitsPerPixel == 32) {
        bp->m_Format = desc;
        bp->m_Data = desc.Image;
    } else {
        VxImageDescEx tempDesc = {};
        tempDesc.Width = desc.Width;
        tempDesc.Height = desc.Height;
        tempDesc.BitsPerPixel = 32;
        tempDesc.BytesPerLine = desc.Width * 4;
        tempDesc.RedMask = R_MASK;
        tempDesc.GreenMask = G_MASK;
        tempDesc.BlueMask = B_MASK;
        tempDesc.AlphaMask = A_MASK;

        const size_t convertedSize = static_cast<size_t>(tempDesc.Height) * tempDesc.BytesPerLine;
        converted32Bits = (convertedSize > 0) ? new CKBYTE[convertedSize] : nullptr;
        if (!converted32Bits) {
            WriteDword(0);
            return;
        }
        tempDesc.Image = converted32Bits;
        VxDoBlit(desc, tempDesc);
        bp->m_Format = tempDesc;
        bp->m_Data = converted32Bits;
    }

    const size_t savedSize = reader->SaveMemory(&savedBuffer, bp);
    delete[] converted32Bits;

    if (!savedBuffer || savedSize == 0) {
        WriteDword(0);
        if (savedBuffer)
            reader->ReleaseMemory(savedBuffer);
        return;
    }

    if (alphaIsSaved || !desc.AlphaMask) {
        WriteDword(1);
        WriteBufferNoSize_LEndian(sizeof(CKFileExtension), bp->m_Ext.m_Data);
        WriteGuid(bp->m_ReaderGuid);
        WriteBuffer_LEndian(static_cast<int>(savedSize), savedBuffer);
        reader->ReleaseMemory(savedBuffer);
        return;
    }

    WriteDword(2);
    CKDWORD extensionValue = 0;
    memcpy(&extensionValue, bp->m_Ext.m_Data, sizeof(extensionValue));
    WriteDword(extensionValue);
    WriteGuid(bp->m_ReaderGuid);
    WriteBuffer_LEndian(static_cast<int>(savedSize), savedBuffer);

    CKBYTE alphaHistogram[256];
    memset(alphaHistogram, 0, sizeof(alphaHistogram));
    CalculateMaskShifts(desc.RedMask, desc.GreenMask, desc.BlueMask, desc.AlphaMask);
    const int bytesPerPixel = desc.BitsPerPixel >> 3;
    // Count actual pixels, excluding pitch padding, and expand the alpha
    // component after shifting its mask to bit zero.
    for (int y = 0; y < desc.Height; ++y) {
        const CKBYTE *pixel = desc.Image + y * desc.BytesPerLine;
        for (int x = 0; x < desc.Width; ++x) {
            CKDWORD sample = 0;
            memcpy(&sample, pixel, bytesPerPixel);
            const CKBYTE alpha = static_cast<CKBYTE>(((sample & desc.AlphaMask) >> g_AlphaShift_LSB) << g_AlphaQuantShift_MSB);
            alphaHistogram[alpha] = 1;
            pixel += bytesPerPixel;
        }
    }
    int distinctAlpha = 0;
    for (int i = 0; i < 256; ++i)
        distinctAlpha += alphaHistogram[i];
    WriteInt(distinctAlpha);
    if (distinctAlpha == 1) {
        for (int i = 0; i < 256; ++i) {
            if (alphaHistogram[i]) {
                WriteInt(i);
                break;
            }
        }
    } else {
        const size_t planeSize = static_cast<size_t>(desc.Width) * desc.Height;
        CKBYTE *alphaPlane = new CKBYTE[planeSize];
        CKBYTE *alphaOut = alphaPlane;
        for (int y = 0; y < desc.Height; ++y) {
            const CKBYTE *pixel = desc.Image + y * desc.BytesPerLine;
            for (int x = 0; x < desc.Width; ++x) {
                CKDWORD sample = 0;
                memcpy(&sample, pixel, bytesPerPixel);
                *alphaOut++ = static_cast<CKBYTE>(((sample & desc.AlphaMask) >> g_AlphaShift_LSB) << g_AlphaQuantShift_MSB);
                pixel += bytesPerPixel;
            }
        }
        WriteBuffer_LEndian(static_cast<int>(planeSize), alphaPlane);
        delete[] alphaPlane;
    }

    reader->ReleaseMemory(savedBuffer);
}

CKBOOL CKStateChunk::ReadReaderBitmap(const VxImageDescEx &desc) {
    CKDWORD formatType = ReadDword();
    if (formatType == 0 || !desc.Image)
        return FALSE;

    if (!m_ChunkParser || m_ChunkSize - m_ChunkParser->CurrentPos < 3)
        return FALSE;

    CKFileExtension ext;
    memset(ext.m_Data, 0, sizeof(ext.m_Data));
    ReadAndFillBuffer_LEndian(sizeof(CKFileExtension), ext.m_Data);
    CKGUID readerGuid = ReadGuid();

    CKBitmapReader *reader = CKGetPluginManager()->GetBitmapReader(ext, &readerGuid);
    if (!reader)
        return FALSE;

    if (m_ChunkParser->CurrentPos >= m_ChunkSize) {
        reader->Release();
        return FALSE;
    }
    CKBitmapProperties *props = nullptr;
    int size = ReadInt();
    if (size < 0) {
        reader->Release();
        return FALSE;
    }
    int dwordCount = size / sizeof(int) + ((size & 3) != 0);
    if (!m_ChunkParser || m_ChunkParser->CurrentPos + dwordCount > m_ChunkSize) {
        reader->Release();
        return FALSE;
    }

    if (size > 0) {
        if (reader->ReadMemory(&m_Data[m_ChunkParser->CurrentPos], size, &props) != 0) {
            reader->Release();
            return FALSE;
        }

        if (props) {
            props->m_Format.Image = (CKBYTE *) props->m_Data;
            VxDoBlit(props->m_Format, desc);

            reader->ReleaseMemory(props->m_Data);
            props->m_Data = nullptr;
            delete[] (CKBYTE *) props->m_Format.ColorMap;
            props->m_Format.ColorMap = nullptr;
        }
    }
    Skip(dwordCount);

    if (formatType == 2) {
        if (m_ChunkParser->CurrentPos >= m_ChunkSize) {
            reader->Release();
            return FALSE;
        }
        int distinctAlphaCount = ReadInt();
        if (distinctAlphaCount == 1) {
            if (m_ChunkParser->CurrentPos >= m_ChunkSize) {
                reader->Release();
                return FALSE;
            }
            CKBYTE alpha = static_cast<CKBYTE>(ReadDword());
            VxDoAlphaBlit(desc, alpha);
        } else {
            void *buffer = nullptr;
            const int alphaSize = ReadBuffer(&buffer);
            const size_t planeSize = static_cast<size_t>(desc.Width) * desc.Height;
            if (!buffer || static_cast<size_t>(alphaSize) < planeSize) {
                delete[] static_cast<CKBYTE *>(buffer);
                reader->Release();
                return FALSE;
            }
            VxDoAlphaBlit(desc, static_cast<CKBYTE *>(buffer));
            delete[] static_cast<CKBYTE *>(buffer);
        }
    }

    reader->Release();
    return TRUE;
}

void CKStateChunk::WriteRawBitmap(const VxImageDescEx &desc) {
    if (!m_ChunkParser)
        return;

    if (!desc.Image) {
        WriteInt(0);
        return;
    }

    const int bitsPerPixel = desc.BitsPerPixel;
    const int width = desc.Width;
    const int height = desc.Height;

    WriteInt(bitsPerPixel);
    WriteInt(width);
    WriteInt(height);
    WriteDword(desc.AlphaMask);
    WriteDword(desc.RedMask);
    WriteDword(desc.GreenMask);
    WriteDword(desc.BlueMask);
    WriteDword(0); // Raw planes preserve the image without JPEG loss.

    const size_t planeSize = static_cast<size_t>(width) * static_cast<size_t>(height);
    CKBYTE *bluePlane = new CKBYTE[planeSize];
    CKBYTE *greenPlane = new CKBYTE[planeSize];
    CKBYTE *redPlane = new CKBYTE[planeSize];
    CKBYTE *alphaPlane = (desc.AlphaMask != 0) ? new CKBYTE[planeSize] : nullptr;

    if (!bluePlane || !greenPlane || !redPlane || (desc.AlphaMask && !alphaPlane)) {
        delete[] bluePlane;
        delete[] greenPlane;
        delete[] redPlane;
        delete[] alphaPlane;
        WriteBuffer_LEndian(0, nullptr);
        WriteBuffer_LEndian(0, nullptr);
        WriteBuffer_LEndian(0, nullptr);
        WriteBuffer_LEndian(0, nullptr);
        return;
    }

    const int bytesPerPixel = bitsPerPixel >> 3;
    const CKBYTE *scanline = desc.Image + desc.BytesPerLine * (height - 1);
    CKBYTE *blueOut = bluePlane;
    CKBYTE *greenOut = greenPlane;
    CKBYTE *redOut = redPlane;
    CKBYTE *alphaOut = alphaPlane;

    CalculateMaskShifts(desc.RedMask, desc.GreenMask, desc.BlueMask, desc.AlphaMask);
    for (int y = 0; y < height; ++y) {
        const CKBYTE *pixel = scanline;
        for (int x = 0; x < width; ++x) {
            CKDWORD sample = 0;
            memcpy(&sample, pixel, bytesPerPixel);
            *blueOut++ = static_cast<CKBYTE>(((sample & desc.BlueMask) >> g_BlueShift_LSB) << g_BlueQuantShift_MSB);
            *greenOut++ = static_cast<CKBYTE>(((sample & desc.GreenMask) >> g_GreenShift_LSB) << g_GreenQuantShift_MSB);
            *redOut++ = static_cast<CKBYTE>(((sample & desc.RedMask) >> g_RedShift_LSB) << g_RedQuantShift_MSB);
            if (alphaOut)
                *alphaOut++ = static_cast<CKBYTE>(((sample & desc.AlphaMask) >> g_AlphaShift_LSB) << g_AlphaQuantShift_MSB);
            pixel += bytesPerPixel;
        }
        scanline -= desc.BytesPerLine;
    }

    WriteBuffer_LEndian(static_cast<int>(planeSize), bluePlane);
    WriteBuffer_LEndian(static_cast<int>(planeSize), greenPlane);
    WriteBuffer_LEndian(static_cast<int>(planeSize), redPlane);
    WriteBuffer_LEndian(alphaPlane ? static_cast<int>(planeSize) : 0, alphaPlane);

    delete[] bluePlane;
    delete[] greenPlane;
    delete[] redPlane;
    delete[] alphaPlane;
}

CKBYTE *CKStateChunk::ReadRawBitmap(VxImageDescEx &desc) {
    if (!m_ChunkParser)
        return nullptr;

    int bitsPerPixel = ReadInt();
    if (bitsPerPixel == 0)
        return nullptr;

    if (m_ChunkSize - m_ChunkParser->CurrentPos < 7)
        return nullptr;

    desc.Width = ReadInt();
    desc.Height = ReadInt();
    desc.AlphaMask = ReadDword();
    desc.RedMask = ReadDword();
    desc.GreenMask = ReadDword();
    desc.BlueMask = ReadDword();
    if (desc.Width <= 0 || desc.Height <= 0 || desc.Width > INT_MAX / 4)
        return nullptr;
    const size_t planeSize = static_cast<size_t>(desc.Width) * desc.Height;
    desc.BytesPerLine = desc.Width * 4;
    desc.BitsPerPixel = 32;

    void *bluePlane = nullptr;
    void *greenPlane = nullptr;
    void *redPlane = nullptr;
    void *alphaPlane = nullptr;
    bool alphaAlreadyRead = false;
    int blueSize = 0, greenSize = 0, redSize = 0, alphaSize = 0;

    int compression = ReadDword() & 0xF;
    if (compression == 0) {
        blueSize = ReadBuffer(&bluePlane);
        greenSize = ReadBuffer(&greenPlane);
        redSize = ReadBuffer(&redPlane);
    } else if (compression == 1) {
        void *encodedBlue = nullptr;
        void *encodedGreen = nullptr;
        void *encodedRed = nullptr;

        const int blueEncodedSize = ReadBuffer(&encodedBlue);
        const int greenEncodedSize = ReadBuffer(&encodedGreen);
        const int redEncodedSize = ReadBuffer(&encodedRed);

        CKBYTE *decodedBlue = nullptr;
        CKBYTE *decodedGreen = nullptr;
        CKBYTE *decodedRed = nullptr;

        bool decodeOk = blueEncodedSize > 0 && greenEncodedSize > 0 && redEncodedSize > 0;
        if (decodeOk)
            decodeOk = CKJpegDecoder::DecodeGrayscalePlane(static_cast<CKBYTE *>(encodedBlue), blueEncodedSize, desc.Width, desc.Height, &decodedBlue);
        if (decodeOk)
            decodeOk = CKJpegDecoder::DecodeGrayscalePlane(static_cast<CKBYTE *>(encodedGreen), greenEncodedSize, desc.Width, desc.Height, &decodedGreen);
        if (decodeOk)
            decodeOk = CKJpegDecoder::DecodeGrayscalePlane(static_cast<CKBYTE *>(encodedRed), redEncodedSize, desc.Width, desc.Height, &decodedRed);

        delete[] static_cast<CKBYTE *>(encodedBlue);
        delete[] static_cast<CKBYTE *>(encodedGreen);
        delete[] static_cast<CKBYTE *>(encodedRed);

        if (!decodeOk) {
            delete[] decodedBlue;
            delete[] decodedGreen;
            delete[] decodedRed;
            void *alphaDiscard = nullptr;
            ReadBuffer(&alphaDiscard);
            delete[] static_cast<CKBYTE *>(alphaDiscard);
            return nullptr;
        }

        bluePlane = decodedBlue;
        greenPlane = decodedGreen;
        redPlane = decodedRed;
        blueSize = greenSize = redSize = static_cast<int>(planeSize);

        alphaSize = ReadBuffer(&alphaPlane);
        alphaAlreadyRead = true;
    } else {
        for (int plane = 0; plane < 3; ++plane) {
            void *discard = nullptr;
            ReadBuffer(&discard);
            delete[] static_cast<CKBYTE *>(discard);
        }
        void *alphaDiscard = nullptr;
        ReadBuffer(&alphaDiscard);
        delete[] static_cast<CKBYTE *>(alphaDiscard);
        return nullptr;
    }

    if (!alphaAlreadyRead)
        alphaSize = ReadBuffer(&alphaPlane);

    if (!bluePlane || !greenPlane || !redPlane ||
        static_cast<size_t>(blueSize) < planeSize ||
        static_cast<size_t>(greenSize) < planeSize ||
        static_cast<size_t>(redSize) < planeSize ||
        (alphaPlane && static_cast<size_t>(alphaSize) < planeSize)) {
        delete[] static_cast<CKBYTE *>(bluePlane);
        delete[] static_cast<CKBYTE *>(greenPlane);
        delete[] static_cast<CKBYTE *>(redPlane);
        delete[] static_cast<CKBYTE *>(alphaPlane);
        return nullptr;
    }

    CKBYTE *output = new CKBYTE[planeSize * 4];
    if (!output) {
        delete[] static_cast<CKBYTE *>(bluePlane);
        delete[] static_cast<CKBYTE *>(greenPlane);
        delete[] static_cast<CKBYTE *>(redPlane);
        delete[] static_cast<CKBYTE *>(alphaPlane);
        return nullptr;
    }

    CKBYTE *blue = static_cast<CKBYTE *>(bluePlane);
    CKBYTE *green = static_cast<CKBYTE *>(greenPlane);
    CKBYTE *red = static_cast<CKBYTE *>(redPlane);
    CKBYTE *alpha = static_cast<CKBYTE *>(alphaPlane);

    int rows = desc.Height;
    int columns = desc.Width;
    CKBYTE *dst = output;

    if (rows > 0 && columns > 0 && blue && green && red) {
        if (alpha) {
            for (int y = 0; y < rows; ++y) {
                for (int x = 0; x < columns; ++x) {
                    *dst++ = *blue++;
                    *dst++ = *green++;
                    *dst++ = *red++;
                    *dst++ = *alpha++;
                }
            }
        } else {
            for (int y = 0; y < rows; ++y) {
                for (int x = 0; x < columns; ++x) {
                    *dst++ = *blue++;
                    *dst++ = *green++;
                    *dst++ = *red++;
                    *dst++ = 0xFF;
                }
            }
        }
    }

    desc.RedMask = R_MASK;
    desc.GreenMask = G_MASK;
    desc.BlueMask = B_MASK;
    desc.AlphaMask = A_MASK;

    delete[] static_cast<CKBYTE *>(bluePlane);
    delete[] static_cast<CKBYTE *>(greenPlane);
    delete[] static_cast<CKBYTE *>(redPlane);
    delete[] static_cast<CKBYTE *>(alphaPlane);

    return output;
}

void CKStateChunk::WriteBitmap(BITMAP_HANDLE bitmap, CKSTRING ext) {
    if (!m_ChunkParser)
        return;

    CKFileExtension fileExt(ext);
    CKBitmapReader *reader = CKGetPluginManager()->GetBitmapReader(fileExt, nullptr);
    if (!reader) {
        // Fallback to BMP if the provided extension's reader is not found
        CKFileExtension bmpExt("bmp");
        reader = CKGetPluginManager()->GetBitmapReader(bmpExt, nullptr);
        if (!reader) {
            // If still no reader, write empty data
            WriteInt(0);
            WriteBuffer(0, nullptr);
            return;
        }
        fileExt = bmpExt;
    }

    if (!bitmap) {
        reader->Release();
        WriteInt(0);
        WriteBuffer(0, nullptr);
        return;
    }

    // Prepare the "CKxxx" signature (5 bytes + null terminator)
    char signature[6];
    signature[0] = 'C';
    signature[1] = 'K';
    int sigLen = 2;
    for (int i = 0; i < 3 && fileExt.m_Data[i] && sigLen < 5; ++i) {
        signature[sigLen++] = fileExt.m_Data[i];
    }
    signature[sigLen] = '\0';
    for (int i = 0; signature[i] && i < 5; ++i) {
        signature[i] = (char) toupper(signature[i]);
    }
    signature[5] = '\0';

    VxImageDescEx desc;
    CKBYTE *imageData = VxConvertBitmap(bitmap, desc);
    if (!imageData) {
        reader->Release();
        WriteInt(0);
        WriteBuffer(0, nullptr);
        return;
    }

    CKBitmapProperties props;
    props.m_Data = imageData;
    props.m_Format = desc;

    void *buffer = nullptr;
    int bufferSize = reader->SaveMemory(&buffer, &props);

    delete[] imageData;

    if (bufferSize > 0 && buffer != nullptr) {
        // Total size to write: signature (5 bytes) + savedMemorySize
        int size = 5 + bufferSize;
        WriteInt(size);
        WriteInt(size);

        // Lock a buffer in the chunk big enough for signature + saved data
        // Size is in DWORDS for LockWriteBuffer
        int dwords = (size + sizeof(CKDWORD) - 1) / sizeof(CKDWORD);
        CKDWORD *chunkBuffer = (CKDWORD *) LockWriteBuffer(dwords);
        if (chunkBuffer) {
            memcpy(chunkBuffer, signature, 5);
            memcpy((char *) chunkBuffer + 5, buffer, bufferSize);
            m_ChunkParser->CurrentPos += dwords;
        } else {
            // LockWriteBuffer failed, major issue.
            // Chunk is likely corrupted from this point.
        }

        reader->ReleaseMemory(buffer);
    } else {
        // SaveMemory failed
        WriteInt(0);
        WriteBuffer(0, nullptr);
    }

    reader->Release();
}

BITMAP_HANDLE CKStateChunk::ReadBitmap() {
    if (!m_ChunkParser || m_ChunkParser->CurrentPos >= m_ChunkSize)
        return nullptr;

    void *buffer = nullptr;

    // Read bitmap header information
    ReadInt();
    int bufferSize = ReadBuffer(&buffer);
    if (!buffer || bufferSize < 5) {
        delete[] (CKBYTE *) buffer;
        return nullptr;
    }

    // Detect file format from header
    char signature[6] = {0};
    memcpy(signature, buffer, 5);

    const char *fileExtension = nullptr;
    bool hasCustomHeader = true;

    if (!stricmp(signature, "CKTGA")) {
        fileExtension = "TGA";
    } else if (!stricmp(signature, "CKJPG")) {
        fileExtension = "JPG";
    } else if (!stricmp(signature, "CKDIB") || !stricmp(signature, "CKBMP")) {
        fileExtension = "BMP";
    } else if (!stricmp(signature, "CKTIF")) {
        fileExtension = "TIF";
    } else if (!stricmp(signature, "CKGIF")) {
        fileExtension = "GIF";
    } else if (!stricmp(signature, "CKPCX")) {
        fileExtension = "PCX";
    } else {
        fileExtension = "TGA";
        hasCustomHeader = false;
    }

    // Get appropriate bitmap reader
    CKFileExtension ext(fileExtension);
    CKBitmapReader *reader = CKGetPluginManager()->GetBitmapReader(ext);
    if (!reader) {
        delete[] (CKBYTE *) buffer;
        return nullptr;
    }

    char *dataStart = static_cast<char *>(buffer);
    int dataSize = bufferSize;

    // Skip custom header if present
    if (hasCustomHeader) {
        dataStart += 5;
        dataSize -= 5;
    }

    BITMAP_HANDLE bitmapHandle = nullptr;

    // Read bitmap from memory
    CKBitmapProperties *bitmapProps = nullptr;
    if (reader->ReadMemory(dataStart, dataSize, &bitmapProps) == 0 && bitmapProps) {
        // Create bitmap from decoded data
        bitmapProps->m_Format.Image = (XBYTE *) bitmapProps->m_Data;
        bitmapHandle = VxCreateBitmap(bitmapProps->m_Format);

        // Cleanup reader allocations
        reader->ReleaseMemory(bitmapProps->m_Data);
        reader->ReleaseMemory(bitmapProps->m_Format.ColorMap);
        bitmapProps->m_Data = nullptr;
        bitmapProps->m_Format.ColorMap = nullptr;
    }

    reader->Release();

    delete[] (CKBYTE *) buffer;
    return bitmapHandle;
}

CKBYTE *CKStateChunk::ReadBitmap2(VxImageDescEx &desc) {
    if (!m_ChunkParser || m_ChunkParser->CurrentPos >= m_ChunkSize)
        return nullptr;

    CKBYTE *bitmapData = nullptr;
    void *buffer = nullptr;

    // Read bitmap header information
    ReadInt();
    int bufferSize = ReadBuffer(&buffer);
    if (!buffer || bufferSize < 5) {
        delete[] (CKBYTE *) buffer;
        return nullptr;
    }

    // Detect file format from header
    char signature[6] = {0};
    memcpy(signature, buffer, 5);

    const char *fileExtension = nullptr;
    bool hasCustomHeader = true;

    if (!stricmp(signature, "CKTGA")) {
        fileExtension = "TGA";
    } else if (!stricmp(signature, "CKJPG")) {
        fileExtension = "JPG";
    } else if (!stricmp(signature, "CKDIB") || !stricmp(signature, "CKBMP")) {
        fileExtension = "BMP";
    } else if (!stricmp(signature, "CKTIF")) {
        fileExtension = "TIF";
    } else if (!stricmp(signature, "CKGIF")) {
        fileExtension = "GIF";
    } else if (!stricmp(signature, "CKPCX")) {
        fileExtension = "PCX";
    } else {
        fileExtension = "TGA";
        hasCustomHeader = false;
    }

    // Get appropriate bitmap reader
    CKFileExtension ext(fileExtension);
    CKBitmapReader *reader = CKGetPluginManager()->GetBitmapReader(ext);
    if (!reader) {
        delete[] (CKBYTE*) buffer;
        return nullptr;
    }

    char *dataStart = static_cast<char *>(buffer);
    int dataSize = bufferSize;

    // Skip custom header if present
    if (hasCustomHeader) {
        dataStart += 5;
        dataSize -= 5;
    }

    // Read bitmap from memory
    CKBitmapProperties *bitmapProps = nullptr;
    if (reader->ReadMemory(dataStart, dataSize, &bitmapProps) == 0 && bitmapProps) {
        desc = bitmapProps->m_Format;
        bitmapData = (CKBYTE *) bitmapProps->m_Data;
        bitmapProps->m_Data = nullptr;
    }

    reader->Release();

    delete[] (CKBYTE *) buffer;
    return bitmapData;
}

CKDWORD CKStateChunk::ComputeCRC(CKDWORD adler) {
    return adler32(adler, (unsigned char *) m_Data, m_ChunkSize * sizeof(int));
}

void CKStateChunk::Pack(int CompressionLevel) {
    if (!m_Data || m_ChunkSize <= 0)
        return;
    // miniz clamps levels that the original zlib interface rejects.
    if (CompressionLevel < -1 || CompressionLevel > 9)
        return;

    uLongf srcSize = m_ChunkSize * sizeof(int);
    uLongf destSize = srcSize;
    Bytef *buf = new Bytef[destSize];
    if (!buf) return;

    if (compress2(buf, &destSize, (const Bytef *) m_Data, srcSize, CompressionLevel) == Z_OK) {
        // Packed size is a byte count, but Clone/CRC/export expose that field
        // as a DWORD extent. Back the whole existing view with owned storage.
        int *data = new int[destSize];
        if (data) {
            memset(data, 0, destSize * sizeof(int));
            memcpy(data, buf, destSize);
            delete[] m_Data;
            m_Data = data;
            // IDA stores raw byte size, not DWORD count
            m_ChunkSize = destSize;
            if (m_ChunkParser)
                m_ChunkParser->DataSize = m_ChunkSize;
        }
    }
    delete[] buf;
}

CKBOOL CKStateChunk::UnPack(int DestSize) {
    if (!m_Data || m_ChunkSize <= 0)
        return FALSE;
    if (DestSize <= 0)
        return FALSE;

    uLongf size = DestSize;
    Bytef *buf = new Bytef[DestSize];
    if (!buf) return FALSE;

    // Pass raw m_ChunkSize as compressed byte count (from Pack)
    int err = uncompress(buf, &size, (const Bytef *) m_Data, m_ChunkSize);
    // DestSize is a capacity; only the actual decoded payload counts as data.
    if (err != Z_OK || (size & (sizeof(int) - 1)) != 0) {
        delete[] buf;
        return FALSE;
    }

    // Store as DWORD count after decompression
    const int newChunkSize = static_cast<int>(size / sizeof(int));
    int *data = new int[newChunkSize];
    if (!data) {
        delete[] buf;
        return FALSE;
    }

    memcpy(data, buf, size);
    delete[] m_Data;
    m_Data = data;
    m_ChunkSize = newChunkSize;
    if (m_ChunkParser)
        m_ChunkParser->DataSize = newChunkSize;

    delete[] buf;
    return TRUE;
}

void CKStateChunk::AttributePatch(CKBOOL preserveData, int *ConversionTable, int NbEntries) {
    if (m_Managers)
        return;

    const int sequenceCount = StartReadSequence();
    Skip(sequenceCount);

    if (!preserveData) {
        StartReadSequence();
        int remaining = sequenceCount;
        while (remaining-- > 0) {
            CKStateChunk *subChunk = ReadSubChunk();
            if (subChunk)
                delete subChunk;
        }
    }

    m_Managers = new IntListStruct();
    m_Managers->AddEntries(GetCurrentPos());

    Skip(3); // Skip attribute header (GUID + count)

    if (ConversionTable && NbEntries > 0 && sequenceCount > 0) {
        int remaining = sequenceCount;
        while (remaining-- > 0) {
            int *value = &m_Data[m_ChunkParser->CurrentPos];
            if (*value >= 0 && *value < NbEntries)
                *value = ConversionTable[*value];
            m_ChunkParser->CurrentPos++;
        }
    }

    SeekIdentifier(CK_STATESAVE_NEWATTRIBUTES);
}

int CKStateChunk::IterateAndDo(ChunkIterateFct fct, ChunkIteratorData *it) {
    if (!it)
        return 0;

    int totalResult = fct(it);
    if (!it->Chunks || it->ChunkCount <= 0 || !it->Data)
        return totalResult;

    const bool parentUsesLegacyLayout = (it->ChunkVersion <= CHUNK_VERSION1);
    int chunkIndex = 0;

    while (chunkIndex < it->ChunkCount) {
        ChunkIteratorData child;
        child.CopyFctData(it);

        const int entry = it->Chunks[chunkIndex];
        if (entry >= 0) {
            int *data = it->Data;
            const int blockSize = data[entry];
            if (blockSize > 0 && data[entry + 2] + 4 != blockSize) {
                child.ChunkVersion = static_cast<short>(data[entry + 2] >> 16);
                child.ChunkSize = data[entry + 3];
                child.IdCount = data[entry + 5];
                child.ChunkCount = data[entry + 6];

                int payloadOffset = entry + 7;
                int managerCount = data[payloadOffset];
                if (parentUsesLegacyLayout) {
                    managerCount = 0;
                } else {
                    payloadOffset++;
                }
                child.ManagerCount = managerCount;

                child.Data = &data[payloadOffset];
                int *cursor = child.Data + child.ChunkSize;

                child.Ids = (child.IdCount > 0) ? cursor : nullptr;
                cursor += child.IdCount;

                child.Chunks = (child.ChunkCount > 0) ? cursor : nullptr;
                cursor += child.ChunkCount;

                child.Managers = (child.ManagerCount > 0) ? cursor : nullptr;
                child.Flag = 0;

                totalResult += IterateAndDo(fct, &child);
            }

            ++chunkIndex;
            continue;
        }

        // Packed sequence marker (-1 followed by offset to packed payload)
        ++chunkIndex;
        if (chunkIndex >= it->ChunkCount)
            break;

        const int sequenceOffset = it->Chunks[chunkIndex];
        if (sequenceOffset < 0 || sequenceOffset >= it->ChunkSize) {
            ++chunkIndex;
            continue;
        }

        int *data = it->Data;
        int packedCount = data[sequenceOffset];
        int cursor = sequenceOffset + 1;

        while (packedCount-- > 0) {
            if (cursor >= it->ChunkSize)
                break;

            const int blockSize = data[cursor++];
            if (blockSize <= 0)
                continue;

            if (cursor + 2 >= it->ChunkSize)
                break;

            const int chunkSizeToken = data[cursor + 1];
            if (chunkSizeToken + 4 == blockSize) {
                cursor += chunkSizeToken + 4;
                continue;
            }

            child.ChunkVersion = static_cast<short>(data[cursor + 1] >> 16);
            child.ChunkSize = data[cursor + 2];
            child.IdCount = data[cursor + 4];
            child.ChunkCount = data[cursor + 5];

            int payloadOffset = cursor + 6;
            int managerCount = data[cursor + 6];
            if (parentUsesLegacyLayout) {
                managerCount = 0;
            } else {
                payloadOffset = cursor + 7;
            }
            child.ManagerCount = managerCount;

            child.Data = &data[payloadOffset];
            int *packedCursor = child.Data + child.ChunkSize;

            child.Ids = (child.IdCount > 0) ? packedCursor : nullptr;
            packedCursor += child.IdCount;

            child.Chunks = (child.ChunkCount > 0) ? packedCursor : nullptr;
            packedCursor += child.ChunkCount;

            child.Managers = (child.ManagerCount > 0) ? packedCursor : nullptr;
            child.Flag = 0;

            totalResult += IterateAndDo(fct, &child);

            cursor = payloadOffset + child.ChunkSize + child.IdCount + child.ChunkCount + child.ManagerCount;
        }

        ++chunkIndex;
    }

    return totalResult;
}

bool CKStateChunk::RemapObjectId(ChunkIteratorData *it, CK_ID &value) {
    if (!it)
        return false;

    const CK_ID oldValue = value;
    if (it->DepContext) {
        const XHashID &mapId = it->DepContext->GetDependenciesMap();
        XHashID::ConstIterator mapIt = mapId.Find(value);
        if (mapIt != mapId.End() && *mapIt != 0)
            value = *mapIt;
    } else if (it->Context && it->Context->m_ObjectManager) {
        value = it->Context->m_ObjectManager->RealId(value);
    }

    return value != oldValue;
}

int CKStateChunk::ObjectRemapper(ChunkIteratorData *it) {
    if (!it || !it->Data)
        return 0;

    int remappedCount = 0;

    if (it->ChunkVersion >= CHUNK_VERSION1) {
        if (!it->Ids || it->IdCount <= 0)
            return 0;

        for (int idx = 0; idx < it->IdCount;) {
            int dataOffset = it->Ids[idx];
            if (dataOffset >= 0) {
                if (dataOffset >= 0 && dataOffset < it->ChunkSize) {
                    CK_ID &value = reinterpret_cast<CK_ID &>(it->Data[dataOffset]);
                    RemapObjectId(it, value);
                    ++remappedCount;
                }
                ++idx;
                continue;
            }

            ++idx;
            if (idx >= it->IdCount)
                break;

            const int sequenceOffset = it->Ids[idx];
            if (sequenceOffset < 0 || sequenceOffset >= it->ChunkSize) {
                ++idx;
                continue;
            }

            const int count = it->Data[sequenceOffset];
            const int firstEntry = sequenceOffset + 1;
            const int lastEntry = firstEntry + count;
            if (count > 0 && lastEntry <= it->ChunkSize) {
                for (int cursor = firstEntry; cursor < lastEntry; ++cursor) {
                    CK_ID &value = reinterpret_cast<CK_ID &>(it->Data[cursor]);
                    RemapObjectId(it, value);
                    ++remappedCount;
                }
            }

            ++idx;
        }
        return remappedCount;
    }

    static constexpr CKDWORD OBJID_MARKER[3] = {0xE32BC4C9, 0x134212E3, 0xFCBAE9DC};
    static constexpr CKDWORD SEQ_MARKER[5] = {0xE192BD47, 0x13246628, 0x13EAB3CE, 0x7891AEFC, 0x13984562};

    for (int pos = 3; pos < it->ChunkSize; ++pos) {
        if (it->Data[pos - 3] == OBJID_MARKER[0] &&
            it->Data[pos - 2] == OBJID_MARKER[1] &&
            it->Data[pos - 1] == OBJID_MARKER[2]) {
            CK_ID &value = reinterpret_cast<CK_ID &>(it->Data[pos]);
            RemapObjectId(it, value);
            ++remappedCount;
        }
    }

    if (it->ChunkSize > 5) {
        for (int pos = 2; pos < it->ChunkSize - 3; ++pos) {
            if (it->Data[pos - 2] == SEQ_MARKER[0] &&
                it->Data[pos - 1] == SEQ_MARKER[1] &&
                it->Data[pos] == SEQ_MARKER[2] &&
                it->Data[pos + 1] == SEQ_MARKER[3] &&
                it->Data[pos + 2] == SEQ_MARKER[4]) {
                const int count = it->Data[pos + 3];
                if (count > 0) {
                    const int firstEntry = pos + 4;
                    const int lastEntry = firstEntry + count;
                    if (lastEntry <= it->ChunkSize) {
                        for (int cursor = firstEntry; cursor < lastEntry; ++cursor) {
                            CK_ID &value = reinterpret_cast<CK_ID &>(it->Data[cursor]);
                            RemapObjectId(it, value);
                            ++remappedCount;
                        }
                    }
                }
            }
        }
    }

    return remappedCount;
}

int CKStateChunk::ManagerRemapper(ChunkIteratorData *it) {
    if (!it || !it->Managers || it->ManagerCount <= 0 || !it->Data || !it->ConversionTable)
        return 0;

    int total = 0;
    for (int idx = 0; idx < it->ManagerCount;) {
        int offset = it->Managers[idx];
        if (offset >= 0) {
            if (offset + 2 < it->ChunkSize) {
                CKGUID guid(it->Data[offset], it->Data[offset + 1]);
                if (guid == it->Guid) {
                    int &value = it->Data[offset + 2];
                    if (value >= 0 && value < it->NbEntries) {
                        value = it->ConversionTable[value];
                        ++total;
                    }
                }
            }
            ++idx;
            continue;
        }

        ++idx;
        if (idx >= it->ManagerCount)
            break;

        const int sequenceOffset = it->Managers[idx];
        if (sequenceOffset < 0 || sequenceOffset + 2 >= it->ChunkSize) {
            ++idx;
            continue;
        }

        const int count = it->Data[sequenceOffset];
        if (count <= 0) {
            ++idx;
            continue;
        }

        CKGUID guid(it->Data[sequenceOffset + 1], it->Data[sequenceOffset + 2]);
        if (guid == it->Guid) {
            const int firstValue = sequenceOffset + 3;
            const int endValue = firstValue + count;
            if (endValue <= it->ChunkSize) {
                for (int cursor = firstValue; cursor < endValue; ++cursor) {
                    int &value = it->Data[cursor];
                    if (value >= 0 && value < it->NbEntries) {
                        value = it->ConversionTable[value];
                    }
                }
                total += count;
            }
        }

        ++idx;
    }

    return total;
}

int CKStateChunk::ParameterRemapper(ChunkIteratorData *it) {
    if (!it || !it->Data || it->ChunkSize == 0 || !it->ConversionTable)
        return 0;

    int currentPos = 0;
    while (currentPos + 1 < it->ChunkSize) {
        if (it->Data[currentPos] == 0x40) {
            const int headerStart = currentPos + 2;
            if (headerStart + 4 < it->ChunkSize) {
                CKGUID storedGuid(it->Data[headerStart], it->Data[headerStart + 1]);
                if (storedGuid == it->Guid && it->Data[headerStart + 2] == 1) {
                    // GUID, storage kind and buffer byte count precede the value.
                    int &value = it->Data[headerStart + 4];
                    if (value >= 0 && value < it->NbEntries)
                        value = it->ConversionTable[value];
                    else
                        value = 0;
                    return 1;
                }
            }
            return 0;
        }

        const int nextPos = it->Data[currentPos + 1];
        if (nextPos == 0 || nextPos <= currentPos || nextPos >= it->ChunkSize)
            break;
        currentPos = nextPos;
    }

    return 0;
}
