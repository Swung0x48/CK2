#include "CKBitmapData.h"

#include "VxMath.h"
#include "CKGlobals.h"
#include "CKFile.h"
#include "CKStateChunk.h"
#include "CKPluginManager.h"
#include "CKPathManager.h"

extern CKSTRING CKJustFile(CKSTRING path);

static bool ComputeImageBufferSize(int width, int height, size_t &outSize) {
    if (width <= 0 || height <= 0) {
        return false;
    }

    const size_t widthSize = static_cast<size_t>(width);
    const size_t heightSize = static_cast<size_t>(height);
    const size_t maxSize = SIZE_MAX;

    if (heightSize > maxSize / widthSize) {
        return false;
    }

    const size_t pixelCount = widthSize * heightSize;
    if (pixelCount > maxSize / sizeof(CKDWORD)) {
        return false;
    }

    outSize = pixelCount * sizeof(CKDWORD);
    return true;
}

CKMovieInfo::CKMovieInfo(const XString &FileName)
    : m_MovieFileName(FileName),
      m_MovieReader(nullptr),
      m_MovieCurrentSlot(-1) {
}

CKMovieInfo::~CKMovieInfo() {
    if (m_MovieReader)
        m_MovieReader->Release();
}

CKBOOL CKBitmapData::CreateImage(int Width, int Height, int BPP, int Slot) {
    (void)BPP;

    if (Slot < 0) {
        return FALSE;
    }

    size_t imageBufferSize = 0;
    if (!ComputeImageBufferSize(Width, Height, imageBufferSize)) {
        m_BitmapFlags |= CKBITMAPDATA_INVALID;
        return FALSE;
    }

    // Original condition: (flags & 1) || (slots.size <= 1 && Slot == 0)
    if ((m_BitmapFlags & CKBITMAPDATA_INVALID) != 0 || (m_Slots.Size() <= 1 && Slot == 0)) {
        m_Width = Width;
        m_Height = Height;
        // Original: LOBYTE(flags) = flags & ~5 | 4 (clears bits 0,2, sets bit 2)
        m_BitmapFlags = (m_BitmapFlags & ~(CKBITMAPDATA_INVALID | CKBITMAPDATA_FORCERESTORE)) | CKBITMAPDATA_FORCERESTORE;
    } else if (m_Width != Width || m_Height != Height) {
        return FALSE;
    }

    if (m_Width <= 0 || m_Height <= 0) {
        m_BitmapFlags |= CKBITMAPDATA_INVALID;
        return FALSE;
    }

    const int count = m_Slots.Size();
    if (Slot >= count) {
        m_Slots.Resize(Slot + 1);
        for (int i = count; i <= Slot; ++i) {
            m_Slots[i] = new CKBitmapSlot;
        }
    }

    CKBitmapSlot *slot = m_Slots[Slot];
    if (!slot) {
        slot = new CKBitmapSlot;
        m_Slots[Slot] = slot;
    }
    slot->m_FileName = "";
    VxDeleteAligned(slot->m_DataBuffer);
    slot->m_DataBuffer = static_cast<CKDWORD *>(VxNewAligned(imageBufferSize, 16));
    if (!slot->m_DataBuffer) {
        m_BitmapFlags |= CKBITMAPDATA_INVALID;
        return FALSE;
    }

    CKDWORD *buffer = slot->m_DataBuffer;
    const size_t dwordCount = imageBufferSize / sizeof(CKDWORD);
    if (dwordCount > 0) {
        for (size_t i = 0; i < dwordCount; ++i) {
            buffer[i] = A_MASK;
        }
    }

    if ((unsigned int)m_CurrentSlot >= (unsigned int)m_Slots.Size()) {
        m_CurrentSlot = Slot;
    }

    return TRUE;
}

CKBOOL CKBitmapData::SaveImage(CKSTRING Name, int Slot, CKBOOL CKUseFormat) {
    if (!Name) return FALSE;

    CKPathSplitter splitter(Name);
    XString extension = ".bmp";
    CKBitmapReader *reader = nullptr;
    CKBitmapProperties *saveProps = m_SaveProperties;

    if (CKUseFormat && saveProps) {
        reader = CKGetPluginManager()->GetBitmapReader(saveProps->m_Ext, &saveProps->m_ReaderGuid);
        if (reader) {
            extension = ".";
            extension << saveProps->m_Ext.m_Data;
        } else {
            saveProps = nullptr; // Fallback to default handling
        }
    } else {
        const char *ext = splitter.GetExtension();
        if (ext && *ext != '\0') {
            extension = ext;
        }
    }

    if (!reader) {
        CKFileExtension desiredExt(extension.CStr() + 1); // Skip leading dot
        reader = CKGetPluginManager()->GetBitmapReader(desiredExt, nullptr);
        if (reader) {
            reader->GetBitmapDefaultProperties(&saveProps);
        }
    }

    if (!reader || !saveProps) {
        if (reader) {
            reader->Release();
        }
        return FALSE;
    }

    CKBYTE *surfaceData = LockSurfacePtr(Slot);
    if (!surfaceData) {
        reader->Release();
        return FALSE;
    }

    CKPathMaker pathMaker(splitter.GetDrive(), splitter.GetDir(), splitter.GetName(), extension.CStr());
    XString fullPath = pathMaker.GetFileName();

    VxImageDescEx imgDesc;
    GetImageDesc(imgDesc);

    saveProps->m_Format = imgDesc;
    saveProps->m_Data = surfaceData;

    CKBOOL result = reader->SaveFile(fullPath.Str(), saveProps);

    saveProps->m_Data = nullptr;
    reader->Release();

    return result != 0;
}

CKBOOL CKBitmapData::SaveImageAlpha(CKSTRING Name, int Slot) {
    if (!Name)
        return FALSE;

    CKPathSplitter pathSplitter(Name);
    XString extension = ".bmp";
    CKBOOL result = FALSE;

    const char *fileExt = pathSplitter.GetExtension();
    if (fileExt && strlen(fileExt)) {
        extension = fileExt;
    }

    CKFileExtension desiredExt(extension.CStr() + 1); // Skip leading dot
    CKBitmapReader *reader = CKGetPluginManager()->GetBitmapReader(desiredExt, nullptr);
    if (!reader)
        return FALSE;

    CKBitmapProperties *saveProps = nullptr;
    reader->GetBitmapDefaultProperties(&saveProps);
    if (!saveProps) {
        reader->Release();
        return FALSE;
    }

    CKBYTE *surfaceData = (CKBYTE *)LockSurfacePtr(Slot);
    if (!surfaceData) {
        reader->Release();
        return FALSE;
    }

    CKPathMaker pathMaker(pathSplitter.GetDrive(), pathSplitter.GetDir(), pathSplitter.GetName(), extension.CStr());
    GetImageDesc(saveProps->m_Format);

    const int pixelCount = m_Width * m_Height;
    CKBYTE *alphaBuffer = new CKBYTE[4 * pixelCount];

    // Original loop: copy alpha byte to R,G,B channels, set A to 0xFF
    if (pixelCount > 0) {
        CKBYTE *srcAlpha = surfaceData + 3;  // Point to alpha byte (offset 3 in ARGB)
        CKBYTE *dst = alphaBuffer;
        for (int i = 0; i < pixelCount; ++i) {
            CKBYTE alpha = *srcAlpha;
            dst[0] = alpha;      // R
            dst[1] = alpha;      // G
            dst[2] = alpha;      // B
            dst[3] = 0xFF;       // A (opaque)
            srcAlpha += 4;
            dst += 4;
        }
    }

    saveProps->m_Data = alphaBuffer;
    result = reader->SaveFile(pathMaker.GetFileName(), saveProps);

    delete[] alphaBuffer;
    saveProps->m_Data = nullptr;
    reader->Release();

    return result;
}

CKSTRING CKBitmapData::GetMovieFileName() {
    if (!m_MovieInfo)
        return nullptr;
    return m_MovieInfo->m_MovieFileName.Str();
}

CKBYTE *CKBitmapData::LockSurfacePtr(int Slot) {
    if (m_Slots.IsEmpty()) {
        return nullptr;
    }

    // Original uses unsigned comparison: if slot >= size, use m_CurrentSlot
    if ((unsigned int)Slot >= (unsigned int)m_Slots.Size()) {
        Slot = m_CurrentSlot;
    }

    if ((unsigned int)Slot >= (unsigned int)m_Slots.Size()) {
        return nullptr;
    }

    CKBitmapSlot *slot = m_Slots[Slot];
    if (!slot) {
        return nullptr;
    }

    return (CKBYTE *)slot->m_DataBuffer;
}

CKBOOL CKBitmapData::ReleaseSurfacePtr(int Slot) {
    m_BitmapFlags |= CKBITMAPDATA_FORCERESTORE;
    return TRUE;
}

CKSTRING CKBitmapData::GetSlotFileName(int Slot) {
    // Original uses unsigned comparison
    if ((unsigned int)Slot >= (unsigned int)m_Slots.Size())
        return nullptr;

    CKSTRING result = m_Slots[Slot]->m_FileName.Str();
    if (!result)
        return "";
    return result;
}

CKBOOL CKBitmapData::SetSlotFileName(int Slot, CKSTRING Filename) {
    // Original uses unsigned comparison and doesn't check Filename for NULL
    if ((unsigned int)Slot >= (unsigned int)m_Slots.Size())
        return FALSE;

    m_Slots[Slot]->m_FileName = Filename;
    return TRUE;
}

CKBOOL CKBitmapData::GetImageDesc(VxImageDescEx &oDesc) {
    oDesc.AlphaMask = A_MASK;
    oDesc.RedMask = R_MASK;
    oDesc.GreenMask = G_MASK;
    oDesc.BlueMask = B_MASK;
    oDesc.Width = m_Width;
    oDesc.Height = m_Height;
    oDesc.BitsPerPixel = 32;
    oDesc.BytesPerLine = 4 * m_Width;
    oDesc.Image = nullptr;
    return TRUE;
}

int CKBitmapData::GetSlotCount() {
    if (!m_MovieInfo)
        return m_Slots.Size();

    CKMovieReader *reader = m_MovieInfo->m_MovieReader;
    return reader ? reader->GetMovieFrameCount() : 0;
}

CKBOOL CKBitmapData::SetSlotCount(int Count) {
    if (m_MovieInfo) return FALSE;
    if (Count < 0) return FALSE;

    const int oldSlotCount = m_Slots.Size();
    if (Count < oldSlotCount) {
        for (int i = Count; i < oldSlotCount; ++i) {
            CKBitmapSlot *slot = m_Slots[i];
            if (slot) {
                delete slot;
            }
        }
    }
    m_Slots.Resize(Count);
    if (Count > oldSlotCount) {
        for (int i = oldSlotCount; i < Count; ++i) {
            m_Slots[i] = new CKBitmapSlot;
        }
    }
    if (Count == 0) {
        m_BitmapFlags |= CKBITMAPDATA_INVALID;
        m_CurrentSlot = -1;
    } else {
        if (m_CurrentSlot < 0 || m_CurrentSlot >= Count) {
            m_CurrentSlot = 0;
        }
    }
    return TRUE;
}

CKBOOL CKBitmapData::SetCurrentSlot(int Slot) {
    if (Slot < 0) {
        return FALSE;
    }

    if (!m_MovieInfo) {
        // Original uses unsigned comparison
        if ((unsigned int)Slot >= (unsigned int)m_Slots.Size())
            return FALSE;
        if (Slot != m_CurrentSlot) {
            m_CurrentSlot = Slot;
            if (!(m_BitmapFlags & CKBITMAPDATA_CUBEMAP)) {
                m_BitmapFlags |= CKBITMAPDATA_FORCERESTORE;
            }
        }
        return TRUE;
    }

    // Movie mode: check if same slot requested
    if (Slot == m_MovieInfo->m_MovieCurrentSlot)
        return TRUE;

    CKMovieReader *reader = m_MovieInfo->m_MovieReader;
    if (!reader)
        return FALSE;

    const int frameCount = reader->GetMovieFrameCount();
    if (Slot >= frameCount) {
        return FALSE;
    }

    CKMovieProperties *movieProps = nullptr;
    if (reader->ReadFrame(Slot, &movieProps) != CK_OK)
        return FALSE;
    if (!movieProps || !movieProps->m_Data)
        return FALSE;

    // Get buffer from first slot
    if (m_Slots.IsEmpty())
        return FALSE;
    CKBitmapSlot *slot0 = m_Slots[0];
    if (!slot0 || !slot0->m_DataBuffer)
        return FALSE;
    CKBYTE *buffer = (CKBYTE *)slot0->m_DataBuffer;

    VxImageDescEx dstDesc;
    GetImageDesc(dstDesc);
    dstDesc.Image = buffer;
    movieProps->m_Format.Image = (CKBYTE *)movieProps->m_Data;
    VxDoBlitUpsideDown(movieProps->m_Format, dstDesc);
    m_MovieInfo->m_MovieCurrentSlot = Slot;
    m_BitmapFlags |= CKBITMAPDATA_FORCERESTORE;
    return TRUE;
}

int CKBitmapData::GetCurrentSlot() {
    return m_MovieInfo ? m_MovieInfo->m_MovieCurrentSlot : m_CurrentSlot;
}

CKBOOL CKBitmapData::ReleaseSlot(int Slot) {
    if (m_MovieInfo)
        return FALSE;
    if ((unsigned int)Slot >= (unsigned int)m_Slots.Size())
        return FALSE;

    CKBitmapSlot *slot = m_Slots[Slot];
    if (slot) {
        delete slot;
    }
    m_Slots.RemoveAt(Slot);

    if (m_CurrentSlot >= m_Slots.Size()) {
        m_BitmapFlags |= CKBITMAPDATA_FORCERESTORE;
        m_CurrentSlot = m_Slots.Size() - 1;
    }
    if (m_Slots.IsEmpty())
        m_BitmapFlags |= CKBITMAPDATA_INVALID;
    return TRUE;
}

CKBOOL CKBitmapData::ReleaseAllSlots() {
    if (m_MovieInfo)
        return FALSE;

    int size = m_Slots.Size();
    for (int i = 0; i < size; ++i) {
        CKBitmapSlot *slot = m_Slots[i];
        if (slot) {
            delete slot;
        }
    }

    // Clear() uses Free() internally which handles memory deallocation
    m_Slots.Clear();

    m_BitmapFlags |= CKBITMAPDATA_INVALID;
    m_CurrentSlot = -1;
    return TRUE;
}

CKBOOL CKBitmapData::SetPixel(int x, int y, CKDWORD col, int slot) {
    unsigned int targetSlot = (slot < 0) ? m_CurrentSlot : slot;
    if (targetSlot >= (unsigned int)m_Slots.Size())
        return FALSE;

    CKDWORD *buffer = m_Slots[targetSlot]->m_DataBuffer;
    if (!buffer)
        return FALSE;

    buffer[x + y * m_Width] = col;
    return TRUE;
}

CKDWORD CKBitmapData::GetPixel(int x, int y, int slot) {
    unsigned int targetSlot = (slot < 0) ? m_CurrentSlot : slot;
    if (targetSlot >= (unsigned int)m_Slots.Size())
        return 0;

    CKDWORD *buffer = m_Slots[targetSlot]->m_DataBuffer;
    if (!buffer)
        return 0;

    return buffer[x + y * m_Width];
}

void CKBitmapData::SetTransparentColor(CKDWORD Color) {
    if ((m_BitmapFlags & CKBITMAPDATA_TRANSPARENT) && (m_TransColor != Color)) {
        m_BitmapFlags |= CKBITMAPDATA_FORCERESTORE;
    }
    m_TransColor = Color;
}

void CKBitmapData::SetTransparent(CKBOOL Transparency) {
    if (Transparency) {
        if (!(m_BitmapFlags & CKBITMAPDATA_TRANSPARENT)) {
            m_BitmapFlags |= CKBITMAPDATA_TRANSPARENT | CKBITMAPDATA_FORCERESTORE;
        }
    } else {
        m_BitmapFlags &= ~CKBITMAPDATA_TRANSPARENT;
    }
}

void CKBitmapData::SetSaveFormat(CKBitmapProperties *format) {
    CKBitmapProperties *copy = CKCopyBitmapProperties(format);
    if (copy && copy->m_Size >= sizeof(CKBitmapProperties)) {
        // Saving options do not own a reader's temporary image or palette.
        copy->m_Data = nullptr;
        copy->m_Format.Image = nullptr;
        copy->m_Format.ColorMap = nullptr;
        copy->m_Format.ColorMapEntries = 0;
        copy->m_Format.BytesPerColorEntry = 0;
    }
    delete[] reinterpret_cast<CKBYTE *>(m_SaveProperties);
    m_SaveProperties = copy;
}

CKBOOL CKBitmapData::ResizeImages(int Width, int Height) {
    if (m_MovieInfo)
        return FALSE;
    if (m_Slots.IsEmpty())
        return FALSE;
    if (m_Width <= 0 || m_Height <= 0)
        return FALSE;
    if (Width <= 0 || Height <= 0)
        return FALSE;
    if (m_Width == Width && m_Height == Height)
        return TRUE;

    VxImageDescEx srcDesc;
    srcDesc.Width = m_Width;
    srcDesc.Height = m_Height;
    srcDesc.BitsPerPixel = 32;
    srcDesc.BytesPerLine = m_Width * 4;
    srcDesc.RedMask = R_MASK;
    srcDesc.GreenMask = G_MASK;
    srcDesc.BlueMask = B_MASK;
    srcDesc.AlphaMask = A_MASK;

    VxImageDescEx dstDesc;
    dstDesc.Width = Width;
    dstDesc.Height = Height;
    dstDesc.BitsPerPixel = 32;
    dstDesc.BytesPerLine = Width * 4;
    dstDesc.RedMask = R_MASK;
    dstDesc.GreenMask = G_MASK;
    dstDesc.BlueMask = B_MASK;
    dstDesc.AlphaMask = A_MASK;

    for (int i = 0; i < m_Slots.Size(); ++i) {
        CKBitmapSlot *slot = m_Slots[i];
        if (slot) {
            slot->Resize(srcDesc, dstDesc);
        }
    }

    m_Width = Width;
    m_Height = Height;
    return TRUE;
}

CKBOOL CKBitmapData::LoadSlotImage(XString Name, int Slot) {
    if (Slot < 0) {
        return FALSE;
    }

    CKSTRING nameStr = Name.Str();

    CKPathSplitter splitter(nameStr);
    const char *extStr = splitter.GetExtension();

    CKFileExtension extension(extStr && extStr[0] == '.' ? extStr + 1 : extStr);
    CKPluginManager *pm = CKGetPluginManager();
    CKBitmapReader *reader = pm->GetBitmapReader(extension);
    if (!reader)
        return FALSE;

    nameStr = Name.Str();

    CKBitmapProperties *props = nullptr;
    if (reader->ReadFile(nameStr, &props) != 0 || !props || !props->m_Data) {
        reader->Release();
        return FALSE;
    }

    const int slotCount = GetSlotCount();
    if (Slot >= slotCount && !SetSlotCount(Slot + 1)) {
        reader->ReleaseMemory(props->m_Data);
        props->m_Data = nullptr;
        if (props->m_Format.ColorMap)
            reader->ReleaseMemory(props->m_Format.ColorMap);
        props->m_Format.ColorMap = nullptr;
        reader->Release();
        return FALSE;
    }

    if (!CreateImage(props->m_Format.Width, props->m_Format.Height, 32, Slot)) {
        SetSlotCount(slotCount);
        reader->ReleaseMemory(props->m_Data);
        props->m_Data = nullptr;
        if (props->m_Format.ColorMap)
            reader->ReleaseMemory(props->m_Format.ColorMap);
        props->m_Format.ColorMap = nullptr;
        reader->Release();
        return FALSE;
    }

    CKBYTE *data = LockSurfacePtr(Slot);
    if (!data) {
        reader->ReleaseMemory(props->m_Data);
        props->m_Data = nullptr;

        if (props->m_Format.ColorMap)
            reader->ReleaseMemory(props->m_Format.ColorMap);
        props->m_Format.ColorMap = nullptr;

        reader->Release();
        return FALSE;
    }

    VxImageDescEx desc;
    GetImageDesc(desc);

    props->m_Format.Image = (XBYTE *)props->m_Data;
    desc.Image = data;

    VxDoBlit(props->m_Format, desc);

    if (props->m_Format.AlphaMask == 0)
        VxDoAlphaBlit(desc, 0xFF);

    nameStr = Name.Str();
    SetSlotFileName(Slot, nameStr);
    SetSaveFormat(props);

    reader->ReleaseMemory(props->m_Data);
    props->m_Data = nullptr;

    if (props->m_Format.ColorMap)
        reader->ReleaseMemory(props->m_Format.ColorMap);
    props->m_Format.ColorMap = nullptr;

    reader->Release();
    return TRUE;
}

CKBOOL CKBitmapData::LoadMovieFile(XString Name) {
    // Original deletes existing movie info first
    if (m_MovieInfo) {
        delete m_MovieInfo;
        m_MovieInfo = nullptr;
    }

    // Create new movie information
    CKMovieProperties *movieProps = nullptr;
    m_MovieInfo = CreateMovieInfo(Name, &movieProps);
    if (!m_MovieInfo) {
        return FALSE;
    }
    if (!movieProps) {
        delete m_MovieInfo;
        m_MovieInfo = nullptr;
        return FALSE;
    }

    // Create image slot with movie dimensions
    if (!CreateImage(movieProps->m_Format.Width, movieProps->m_Format.Height, 32, 0)) {
        delete m_MovieInfo;
        m_MovieInfo = nullptr;
        return FALSE;
    }

    // Set active slot for movie playback
    if (!SetCurrentSlot(0)) {
        delete m_MovieInfo;
        m_MovieInfo = nullptr;
        return FALSE;
    }

    return TRUE;
}

CKMovieInfo *CKBitmapData::CreateMovieInfo(XString s, CKMovieProperties **mp) {
    CKMovieInfo *movieInfo = new CKMovieInfo(s);
    if (!movieInfo)
        return nullptr;

    CKPathSplitter splitter(s.Str());
    CKFileExtension ext(splitter.GetExtension());

    CKPluginManager *pm = CKGetPluginManager();
    CKMovieReader *reader = pm->GetMovieReader(ext, nullptr);
    
    // Original sets m_MovieReader immediately
    movieInfo->m_MovieReader = reader;
    
    if (!reader) {
        delete movieInfo;
        return nullptr;
    }

    if (reader->OpenFile(s.Str()) != CK_OK ||
        movieInfo->m_MovieReader->ReadFrame(0, mp) != CK_OK) {
        movieInfo->m_MovieReader->Release();
        movieInfo->m_MovieReader = nullptr;
        delete movieInfo;
        return nullptr;
    }

    return movieInfo;
}

void CKBitmapData::SetMovieInfo(CKMovieInfo *mi) {
    if (m_MovieInfo && m_MovieInfo != mi)
        delete m_MovieInfo;
    m_MovieInfo = mi;
}

CKBitmapData::CKBitmapData() {
    m_Width = -1;
    m_Height = -1;
    m_MovieInfo = nullptr;
    m_PickThreshold = 0;
    m_BitmapFlags = CKBITMAPDATA_INVALID;
    m_TransColor = 0;
    m_CurrentSlot = 0;
    m_SaveProperties = nullptr;
    m_SaveOptions = CKTEXTURE_USEGLOBAL;
}

CKBitmapData::~CKBitmapData() {
    if (m_MovieInfo) {
        delete m_MovieInfo;
        m_MovieInfo = nullptr;
    }

    ReleaseAllSlots();
    delete[] reinterpret_cast<CKBYTE *>(m_SaveProperties);
}

void CKBitmapData::SetAlphaForTransparentColor(const VxImageDescEx &desc) {
    // Keep the native color-key comparison and RGB quantization.
    const CKDWORD transRGB = m_TransColor & 0x00FEFEFE;

    CKBYTE *row = desc.Image;
    if (!row || desc.Width <= 0 || desc.Height <= 0 || desc.BytesPerLine < 4)
        return;

    // The descriptor may contain padding after the visible pixels.
    // Process each row independently instead of including that padding.
    for (int y = 0; y < desc.Height; ++y) {
        CKDWORD *pixels = (CKDWORD *)row;
        for (int x = 0; x < desc.Width; ++x) {
            const CKDWORD pixelRGB = pixels[x] & 0x00FEFEFE;

            // Existing alpha is replaced by the color-key result.
            if (pixelRGB == transRGB) {
                pixels[x] = pixelRGB;
            } else {
                pixels[x] = pixelRGB | 0xFF000000;
            }
        }

        // Keep caller-owned row padding intact.
        row += desc.BytesPerLine;
    }
}

void CKBitmapData::SetBorderColorForClamp(const VxImageDescEx &desc) {
    m_BitmapFlags |= CKBITMAPDATA_CLAMPUPTODATE;

    CKBYTE *Image = desc.Image;
    int Height = desc.Height;
    int BytesPerLine = desc.BytesPerLine;
    int Width = desc.Width;
    if (!Image || Height <= 0 || Width <= 0 || BytesPerLine < 4)
        return;

    // First loop: clear alpha on left (first pixel) and right (last pixel) of each row
    CKBYTE *leftPtr = Image;
    CKDWORD *rightPtr = (CKDWORD *)(Image + (Width - 1) * sizeof(CKDWORD));
    do {
        CKDWORD rightVal = *rightPtr & 0x00FFFFFF;
        *(CKDWORD *)leftPtr &= 0x00FFFFFF;
        *rightPtr = rightVal;
        leftPtr += BytesPerLine;
        rightPtr = (CKDWORD *)((CKBYTE *)rightPtr + BytesPerLine);
        --Height;
    } while (Height);

    // Second loop: clear alpha on top row and bottom row
    // After first loop, rightPtr points one row past the image
    // v9 = rightPtr - BytesPerLine = last pixel of last row
    CKBYTE *topPtr = Image;
    CKDWORD *bottomPtr = (CKDWORD *)((CKBYTE *)rightPtr - BytesPerLine);
    do {
        CKDWORD bottomVal = *bottomPtr & 0x00FFFFFF;
        *(CKDWORD *)topPtr &= 0x00FFFFFF;
        *bottomPtr = bottomVal;
        topPtr += 4;
        --bottomPtr;
        --Width;
    } while (Width);
}

CKBOOL CKBitmapData::SetSlotImage(int Slot, void *buffer, VxImageDescEx &bdesc) {
    if (!buffer)
        return FALSE;

    if (!CreateImage(bdesc.Width, bdesc.Height, 0, Slot))
        return FALSE;

    VxImageDescEx desc;
    GetImageDesc(desc);

    CKBYTE *data = LockSurfacePtr(Slot);
    if (!data)
        return FALSE;

    desc.Image = data;
    bdesc.Image = (XBYTE *)buffer;
    VxDoBlit(bdesc, desc);

    m_BitmapFlags |= CKBITMAPDATA_FORCERESTORE;
    delete[] static_cast<CKBYTE *>(buffer);
    delete[] bdesc.ColorMap;
    return TRUE;
}

CKBOOL CKBitmapData::DumpToChunk(CKStateChunk *chnk, CKContext *ctx, CKFile *f, CKDWORD Identifiers[4]) {
    // 1. Determine initial save options
    CK_BITMAP_SAVEOPTIONS effectiveSaveOptions = m_SaveOptions;
    if (effectiveSaveOptions == CKTEXTURE_USEGLOBAL) {
        effectiveSaveOptions = ctx->m_GlobalImagesSaveOptions;
    }

    const int slotCount = GetSlotCount();
    VxImageDescEx imageDescForSaving;
    GetImageDesc(imageDescForSaving);

    // 2. Handle Movie files (Highest Priority)
    CKSTRING movieFile = GetMovieFileName();
    if (movieFile && *movieFile) {
        // Ensure movieFile is not NULL and not empty
        chnk->WriteIdentifier(Identifiers[0]);
        chnk->WriteString(CKJustFile(movieFile));
        if (f && effectiveSaveOptions == CKTEXTURE_INCLUDEORIGINALFILE) {
            f->IncludeFile(movieFile, BITMAP_PATH_IDX);
        }
        return TRUE;
    }

    // 3. Adjust save options based on context
    // If it was global, and not a movie, it might become RAWDATA if global options are not well-defined for images.
    // More importantly, if not saving to a file, force RAWDATA.
    if (effectiveSaveOptions == CKTEXTURE_USEGLOBAL) {
        effectiveSaveOptions = CKTEXTURE_RAWDATA;
    }
    if (!f) {
        // If f is NULL, we are not saving to a persistent CKFile, must be raw.
        effectiveSaveOptions = CKTEXTURE_RAWDATA;
    }

    XBitArray externalOrIncludedSlots(1);
    externalOrIncludedSlots.CheckSize(slotCount);

    // 4. Process CKTEXTURE_EXTERNAL: Mark slots that have explicit filenames
    if (effectiveSaveOptions == CKTEXTURE_EXTERNAL) {
        for (int i = 0; i < slotCount; ++i) {
            if (GetSlotFileName(i) && *(GetSlotFileName(i)) != '\0') {
                // Slot has a filename
                externalOrIncludedSlots.Set(i);
            } else {
                // Embed unnamed slots while keeping named slots external.
                effectiveSaveOptions = CKTEXTURE_RAWDATA;
            }
        }
    }

    // 5. Determine effective CKBitmapProperties to use for saving
    CKBitmapProperties *propertiesForImageFormat = nullptr;
    if (m_SaveOptions == CKTEXTURE_USEGLOBAL) {
        propertiesForImageFormat = ctx->m_GlobalImagesSaveFormat;
    } else {
        propertiesForImageFormat = m_SaveProperties;
    }

    // 6. Process CKTEXTURE_INCLUDEORIGINALFILE (only if saving to a CKFile)
    if (f && effectiveSaveOptions == CKTEXTURE_INCLUDEORIGINALFILE) {
        for (int i = 0; i < slotCount; ++i) {
            CKSTRING slotFileName = GetSlotFileName(i);
            if (slotFileName && *slotFileName) {
                if (f->IncludeFile(slotFileName, BITMAP_PATH_IDX)) {
                    externalOrIncludedSlots.Set(i); // Mark as "included"
                } else {
                    // Embed this slot, but continue including later files.
                    effectiveSaveOptions = CKTEXTURE_RAWDATA;
                }
            } else {
                // A slot without a filename must be embedded.
                effectiveSaveOptions = CKTEXTURE_RAWDATA;
            }
        }
    }

    // 7. Save data based on the final effectiveSaveOptions
    bool savedViaImageFormat = false;
    if (effectiveSaveOptions == CKTEXTURE_IMAGEFORMAT) {
        if (propertiesForImageFormat) {
            CKPluginManager *pluginManager = CKGetPluginManager();
            CKBitmapReader *reader = pluginManager->GetBitmapReader(
                propertiesForImageFormat->m_Ext,
                &propertiesForImageFormat->m_ReaderGuid
            );

            if (reader) {
                chnk->WriteIdentifier(Identifiers[1]); // IMAGEFORMAT_CHUNK_ID
                chnk->WriteInt(slotCount);
                chnk->WriteInt(imageDescForSaving.Width);
                chnk->WriteInt(imageDescForSaving.Height);
                chnk->WriteInt(imageDescForSaving.BitsPerPixel); // BPP of the source data

                const VxImageDescEx savedFormat = propertiesForImageFormat->m_Format;
                void *const savedData = propertiesForImageFormat->m_Data;
                for (int i = 0; i < slotCount; ++i) {
                    // Prepare a temporary VxImageDescEx for this slot's data
                    VxImageDescEx currentSlotDesc = imageDescForSaving; // Copy general desc
                    currentSlotDesc.Image = LockSurfacePtr(i);
                    chnk->WriteReaderBitmap(currentSlotDesc, reader, propertiesForImageFormat);
                }
                propertiesForImageFormat->m_Format = savedFormat;
                propertiesForImageFormat->m_Data = savedData;
                reader->Release();
                savedViaImageFormat = true;
            } else {
                // Reader for specified IMAGEFORMAT not found, fallback to RAWDATA
                effectiveSaveOptions = CKTEXTURE_RAWDATA;
            }
        } else {
            // No propertiesForImageFormat specified, fallback to RAWDATA
            effectiveSaveOptions = CKTEXTURE_RAWDATA;
        }
    }

    // External/included slots need raw placeholders only when another slot is embedded.
    if (!savedViaImageFormat && effectiveSaveOptions == CKTEXTURE_RAWDATA) {
        chnk->WriteIdentifier(Identifiers[2]); // RAWDATA_CHUNK_ID
        chnk->WriteInt(slotCount);

        for (int i = 0; i < slotCount; ++i) {
            VxImageDescEx currentSlotDesc = imageDescForSaving; // Copy general desc
            if (externalOrIncludedSlots.IsSet(i)) {
                currentSlotDesc.Image = nullptr; // Marked as external/included, don't save raw bytes
            } else {
                currentSlotDesc.Image = LockSurfacePtr(i);
            }
            chnk->WriteRawBitmap(currentSlotDesc);
            // Assuming LockSurfacePtr/WriteRawBitmap handles release or next Lock will
        }
    }

    // 8. Write slot filenames
    chnk->WriteIdentifier(Identifiers[3]); // FILENAMES_CHUNK_ID
    chnk->WriteInt(slotCount);
    for (int i = 0; i < slotCount; ++i) {
        chnk->WriteString(CKJustFile(GetSlotFileName(i)));
    }

    return TRUE;
}

CKBOOL CKBitmapData::ReadFromChunk(CKStateChunk *chnk, CKContext *ctx, CKFile *f, CKDWORD Identifiers[5]) {
    if (ctx && !ctx->GetLoadBitmapData()) {
        // A string needs at least its length word. Check the count before
        // allocating slots even when the embedded image blocks are skipped.
        const int size = chnk->SeekIdentifierAndReturnSize(Identifiers[3]);
        int count = 0;
        if (size >= 0) {
            const int words = size / static_cast<int>(sizeof(int));
            if (words == 0)
                return FALSE;
            count = chnk->ReadInt();
            if (count < 0 || count > words - 1)
                return FALSE;
        }
        SetMovieInfo(nullptr);
        if (!ReleaseAllSlots() || !SetSlotCount(count))
            return FALSE;
        m_Width = m_Height = -1;
        for (int i = 0; i < count; ++i) {
            XString name;
            chnk->ReadString(name);
            SetSlotFileName(i, name.CStr());
        }
        return TRUE;
    }

    XBitArray slotsMissing(1);
    CKBOOL anyDataBlockProcessed = FALSE;

    // --- 1. Identifiers[1] (Reader-formatted bitmap data) ---
    if (chnk->SeekIdentifier(Identifiers[1])) {
        anyDataBlockProcessed = TRUE;
        VxImageDescEx desc;
        const int blockSize = chnk->SeekIdentifierAndReturnSize(Identifiers[1]);
        if (blockSize < 4 * static_cast<int>(sizeof(int)))
            return FALSE;
        const int blockEnd = chnk->GetCurrentPos() + blockSize / static_cast<int>(sizeof(int));

        const int slotCount = chnk->ReadInt();
        const int width = chnk->ReadInt();
        const int height = chnk->ReadInt();
        const int bpp = chnk->ReadInt();
        if (slotCount < 0 || (slotCount > 0 && (width <= 0 || height <= 0))) {
            return FALSE;
        }

        if (!SetSlotCount(slotCount)) {
            return FALSE;
        }
        slotsMissing.CheckSize(slotCount);

        for (int i = 0; i < slotCount; ++i) {
            slotsMissing.Set(i);
            // A reader can fail before advancing past its encoded payload.
            // Frame the record first so a missing slot cannot consume the next one.
            const int entryStart = chnk->GetCurrentPos();
            if (entryStart >= blockEnd)
                return FALSE;
            const int type = chnk->ReadInt();
            if (type != 0) {
                if (blockEnd - chnk->GetCurrentPos() < 4)
                    return FALSE;
                chnk->Skip(3); // Extension DWORD and reader GUID.
                const int size = chnk->ReadInt();
                const int words = size < 0 ? -1 : size / 4 + ((size & 3) != 0);
                if (words < 0 || words > blockEnd - chnk->GetCurrentPos())
                    return FALSE;
                chnk->Skip(words);
                if (type == 2) {
                    if (chnk->GetCurrentPos() >= blockEnd)
                        return FALSE;
                    const int alphaCount = chnk->ReadInt();
                    if (alphaCount == 1) {
                        if (chnk->GetCurrentPos() >= blockEnd)
                            return FALSE;
                        chnk->Skip(1);
                    } else {
                        if (chnk->GetCurrentPos() >= blockEnd)
                            return FALSE;
                        const int alphaSize = chnk->ReadInt();
                        const int alphaWords = alphaSize < 0 ? -1 : alphaSize / 4 + ((alphaSize & 3) != 0);
                        if (alphaWords < 0 || alphaWords > blockEnd - chnk->GetCurrentPos())
                            return FALSE;
                        chnk->Skip(alphaWords);
                    }
                }
            }
            const int entryEnd = chnk->GetCurrentPos();
            chnk->Goto(entryStart);
            if (CreateImage(width, height, bpp, i)) {
                GetImageDesc(desc);
                desc.Image = LockSurfacePtr(i);
                if (chnk->ReadReaderBitmap(desc)) {
                    slotsMissing.Unset(i);
                    ReleaseSurfacePtr(i);
                }
            }
            chnk->Goto(entryEnd);
        }
    }
    // --- 2. Identifiers[2] (Raw bitmap data) ---
    else if (chnk->SeekIdentifier(Identifiers[2])) {
        anyDataBlockProcessed = TRUE;
        const int slotCount = chnk->ReadInt();
        if (slotCount < 0) {
            return FALSE;
        }
        if (!SetSlotCount(slotCount)) {
            return FALSE;
        }
        slotsMissing.CheckSize(slotCount);

        for (int i = 0; i < slotCount; ++i) {
            slotsMissing.Set(i);
            VxImageDescEx srcDesc;
            VxImageDescEx destDesc;
            
            CKBYTE *srcImageData = chnk->ReadRawBitmap(srcDesc);
            if (srcImageData) {
                if (CreateImage(srcDesc.Width, srcDesc.Height, srcDesc.BitsPerPixel, i)) {
                    GetImageDesc(destDesc);
                    CKBYTE *destImageData = LockSurfacePtr(i);
                    if (destImageData) {
                        srcDesc.Image = srcImageData;
                        destDesc.Image = destImageData;
                        VxDoBlitUpsideDown(srcDesc, destDesc);
                        ReleaseSurfacePtr(i);
                        slotsMissing.Unset(i);
                    }
                }
                delete[] srcImageData;
            } else {
                slotsMissing.Set(i);
            }
        }
    }
    // --- 3. Identifiers[4] (Bitmap2 format - old format) ---
    else if (chnk->SeekIdentifier(Identifiers[4])) {
        anyDataBlockProcessed = TRUE;
        VxImageDescEx desc;

        const int slotCount = chnk->ReadInt();
        if (slotCount < 0) {
            return FALSE;
        }
        if (!SetSlotCount(slotCount)) {
            return FALSE;
        }
        slotsMissing.CheckSize(slotCount);

        for (int i = 0; i < slotCount; ++i) {
            slotsMissing.Set(i);
            CKBYTE *imageData = chnk->ReadBitmap2(desc);
            if (imageData) {
                if (SetSlotImage(i, imageData, desc)) {
                    slotsMissing.Unset(i);
                } else {
                    delete[] imageData;
                    delete[] desc.ColorMap;
                    desc.ColorMap = nullptr;
                }
            } else {
                slotsMissing.Set(i);
            }
        }
    }

    // --- 4. Identifiers[3] (Slot Filenames / External references) ---
    if (chnk->SeekIdentifier(Identifiers[3])) {
        const int slotCount = chnk->ReadInt();
        if (slotCount < 0) {
            return FALSE;
        }
        if (!SetSlotCount(slotCount)) {
            return FALSE;
        }
        slotsMissing.CheckSize(slotCount);

        for (int i = 0; i < slotCount; ++i) {
            XString fileName;
            chnk->ReadString(fileName);
            if (fileName.Length() > 1) {
                const CKBOOL hasDataLoaded = !slotsMissing.IsSet(i);
                if ((hasDataLoaded && anyDataBlockProcessed)) {
                    SetSlotFileName(i, fileName.Str() ? fileName.Str() : "");
                } else {
                    ctx->GetPathManager()->ResolveFileName(fileName, BITMAP_PATH_IDX);
                    if (!LoadSlotImage(fileName, i)) {
                        SetSlotFileName(i, fileName.Str() ? fileName.Str() : "");
                    }
                }
            }
        }
    }

    // --- 5. Identifiers[0] (Movie file reference) ---
    if (chnk->SeekIdentifier(Identifiers[0])) {
        XString movieFile;
        chnk->ReadString(movieFile);
        if (movieFile.Length() > 1) {
            ctx->GetPathManager()->ResolveFileName(movieFile, BITMAP_PATH_IDX);
            LoadMovieFile(movieFile);
        }
    }

    // 6. Update CKBITMAPDATA_INVALID flag based on final dimensions
    if (m_Width <= 0 || m_Height <= 0) {
        m_BitmapFlags |= CKBITMAPDATA_INVALID;
    }

    return TRUE;
}
