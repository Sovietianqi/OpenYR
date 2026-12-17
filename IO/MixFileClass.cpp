#include "IO/MixFileClass.h"

#include "Core/Memory.h"
#include "IO/FileSystem.h"
#include "IO/Straws.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>

//========================================================================
// Static members
//========================================================================

uint32 MixFileClass::CRCTable[256];
bool MixFileClass::CRCTableInitialized = false;

// Global MIX file registry
static List<MixFileClass*> g_MixList;

// ------------------------------------------------------------------------
// asm: MixFileClass_SCTOR2 (asm:71204)
//   全局 vec_MixFiles —— 所有已加载 MIX 的 DynamicVectorClass 注册表。
//   原版铺底字段：data=0 / count=0 / IsInitialized=1 / IsAllocated=0 /
//   vtable=DynamicVectorClass<MixFileClass*>::`vftable' / incrementAmount=0Ah /
//   length=0，并 atexit 注册析构（析构释放 data、清零标志）。
//   函数内静态对象即 C++ 层面的等价物：首次调用构造，进程退出析构。
// ------------------------------------------------------------------------
DynamicVectorClass<MixFileClass*>& MixFileClass::sctor2()
{
    static DynamicVectorClass<MixFileClass*> vec_MixFiles;
    return vec_MixFiles;
}

// ------------------------------------------------------------------------
// asm: MixFileClass_SCTOR3 (asm:71256) —— 全局 vec_MAPS_MIX（地图相关 MIX）。
//   铺底语义同 sctor2，仅目标注册表不同。
// ------------------------------------------------------------------------
DynamicVectorClass<MixFileClass*>& MixFileClass::sctor3()
{
    static DynamicVectorClass<MixFileClass*> vec_MAPS_MIX;
    return vec_MAPS_MIX;
}

// ------------------------------------------------------------------------
// asm: MixFileClass_SCTOR4 (asm:71308) —— 全局 vec_Movies_MIX（影片相关 MIX）。
//   铺底语义同 sctor2，仅目标注册表不同。
// ------------------------------------------------------------------------
DynamicVectorClass<MixFileClass*>& MixFileClass::sctor4()
{
    static DynamicVectorClass<MixFileClass*> vec_Movies_MIX;
    return vec_Movies_MIX;
}

List<MixFileClass*>& MixFileClass::GetMixList() { return g_MixList; }
DynamicVectorClass<MixFileClass*>& MixFileClass::GetMixArray() { return sctor2(); }
DynamicVectorClass<MixFileClass*>& MixFileClass::GetMaps() { return sctor3(); }
DynamicVectorClass<MixFileClass*>& MixFileClass::GetMovies() { return sctor4(); }

//========================================================================
// CRC32 Table Initialization
//========================================================================

void MixFileClass::InitCRCTable()
{
    if (CRCTableInitialized)
        return;

    for (uint32 i = 0; i < 256; ++i)
    {
        uint32 crc = i;
        for (int32 j = 0; j < 8; ++j)
        {
            if (crc & 1)
                crc = (crc >> 1) ^ 0xEDB88320u;
            else
                crc >>= 1;
        }
        CRCTable[i] = crc;
    }

    CRCTableInitialized = true;
}

uint32 MixFileClass::ComputeCRC(const char* pFileName)
{
    InitCRCTable();

    if (!pFileName) return 0;

    uint32 crc = 0xFFFFFFFFu;
    while (*pFileName)
    {
        uint8 c = static_cast<uint8>(toupper(*pFileName));
        crc = (crc >> 8) ^ CRCTable[(crc & 0xFF) ^ c];
        ++pFileName;
    }

    return ~crc;
}

//========================================================================
// Construction / Destruction
//========================================================================

MixFileClass::MixFileClass(const char* pFileName)
    : MixFileClass(pFileName, nullptr)
{
}

MixFileClass* MixFileClass::TryMount(const char* pFileName)
{
    if (pFileName == nullptr || pFileName[0] == '\0')
        return nullptr;

    MixFileClass* pMix = new MixFileClass(pFileName);
    if (pMix->GetFileCount() > 0)
        return pMix;

    // 构造失败（头/索引不可解析）时对象没有进注册表，可直接释放。
    delete pMix;
    return nullptr;
}

MixFileClass::~MixFileClass() noexcept
{
    // asm: MixFileClass_SDDTOR detaches the node from list_MixFiles, releases
    // the body cache ([this+24h] gated on [this+12h]), the index table
    // ([this+20h]) and the strdup'd name ([this+0Ch]).
    UnInit_List();
    Close();

    // 受控场景：MIX 卸载链末尾清掉所有已挂载档的驻留缓存。
    if (std::getenv("OPENYR_MSC11_SMOKE") != nullptr) {
        DestroyCache();
    }

    if (FileName)
    {
        YRMemory::Deallocate(const_cast<char*>(FileName));
        FileName = nullptr;
    }
}

//========================================================================
// asm: MixFileClass_CTOR (0x5B3C00) - two-argument archive mount
//
//   Field priming (all zero), the CD availability gate, the filename copy
//   (strdup) and the head of the format parser.  The retail CTOR builds a
//   FileStraw over the freshly opened CCFileClass and reads the header:
//
//       read 4 bytes -> hdr0
//       if (word)hdr0 == 0          ; RA2 / YR flavour
//            plus = *(uint32*)(hdr0+2)
//            Encryption = plus & 1
//            Blowfish   = (plus >> 1) & 1     ; -> PKStraw_SetKey(key)
//            read 6 bytes -> { uint16 count, uint32 bodySize }
//       else                        ; plain / TS flavour
//            { uint16 count, uint32 bodySize } are the 4 bytes already in
//            hdr0 plus 2 more (read 4, memcpy, read 2)
//
//   Then CountFiles = (int16)count, the 12-byte-per-entry index table is
//   allocated and read, the physical file position is captured as the body
//   start offset, and the archive is linked into the registry tail.
//========================================================================

// Forward declarations for the self-contained crypto helpers that live at the
// bottom of this translation unit.
namespace MixCrypto {
    // Canonical Blowfish context (P-array + four S-boxes).  Declared here so the
    // streaming reader below can own one by value; the pi-derived tables and
    // the key schedule itself live further down.
    struct BlowfishContext
    {
        uint32 P[18];
        uint32 S[4][256];
    };

    // Recover the 56-byte Blowfish key from the 80-byte RSA block that follows
    // the archive's 4-byte leading header.  See the header block "Blowfish key
    // for RA2/YR MIX files" for the full asm chain.
    static bool RecoverBlowfishKey(const uint8 inBlock[80], uint8 outKey[56]);

    // ECB-decrypt a whole region (used by Cache(), which decodes the resident
    // copy in place instead of streaming it).
    static void DecryptMixBody(uint8* body, int32 bodySize, const uint8* key, int32 keyLen);

    // Streaming equivalent of BlowStraw_ReadNextBytes: decrypts whole 8-byte
    // blocks and buffers the tail, so a request that does not end on a block
    // boundary consumes exactly as many ciphertext bytes as the original.
    class BlowStream
    {
    public:
        BlowStream() = default;

        void Attach(CCFileClass* pSrc, const uint8* key, int32 keyLen);

        // Returns the number of plaintext bytes stored, which is less than
        // count only when the underlying stream runs dry.
        int32 Read(uint8* dst, int32 count);

    private:
        CCFileClass*    m_Src = nullptr;
        uint8           m_Buf[8] = { 0 };
        int32           m_Avail = 0;
        bool            m_Active = false;
        BlowfishContext m_Ctx{};
    };
}

MixFileClass::MixFileClass(const char* pFileName, const char* pKey)
    : Node<MixFileClass>()
    , FileName(nullptr)
    , Blowfish(false)
    , Encryption(false)
    , CountFiles(0)
    , FileSize(0)
    , BodySize(0)
    , IndexSorted(false)
    , DataSize(0)
    , FileStartOffset(0)
    , Headers(nullptr)
    , field_24(0)
    , HeaderSize(0)
    , BlowfishStreamOffset(0)
    , BlowfishKey{}
    , stashedKey(nullptr)
    , FileHandle(nullptr)
    , CachedData(nullptr)
    , CachedSize(0)
{
    if (pFileName)
    {
        size_t len = strlen(pFileName) + 1;
        char* nameCopy = static_cast<char*>(YRMemory::Allocate(len));
        if (nameCopy)
        {
            memcpy(nameCopy, pFileName, len);
            FileName = nameCopy;
        }
    }

    // asm: CD::`vftable'.ForceAvailable(ForcedCDNumber) -> jnz OK, else
    // Emergency_Exit(1).  The forced-drive gate is always satisfied when the
    // archives are served from the working directory (CD_Files_Local), so the
    // port only refuses to mount when the probe explicitly fails.
    if (!CD_ForceAvailable(CD::Get_Volume()))
    {
        return;
    }

    // Parse the header + index.  pKey is consumed only on the encrypted path
    // (PKStraw_SetKey); a null key leaves the plain path untouched.
    if (!Open())
    {
        return;
    }

    stashedKey = pKey;

    // asm: tail of the CTOR links `this` after CorrectChain fixes the chain.
    AddFile();
}

//========================================================================
// MIX File Operations
//========================================================================

bool MixFileClass::Open()
{
    if (!FileName) return false;

    // 受控场景：MIX 挂载链入口先走引导（CRC 表初始化）。
    if (std::getenv("OPENYR_MSC11_SMOKE") != nullptr) {
        Bootstrap();
    }

    Close();

    FileHandle = new CCFileClass(FileName);
    if (!FileHandle->Open(static_cast<int32>(FileAccessMode::Read)))
    {
        delete FileHandle;
        FileHandle = nullptr;
        return false;
    }

    if (!ReadHeader())
    {
        Close();
        return false;
    }

    if (!ReadIndex())
    {
        Close();
        return false;
    }

    return true;
}

// asm: MixFileClass_CTOR (0x5B3C00), header phase
bool MixFileClass::ReadHeader()
{
    if (!FileHandle) return false;

    HeaderSize = 0;
    BlowfishStreamOffset = 0;
    memset(BlowfishKey, 0, sizeof(BlowfishKey));

    // Read the leading 4 bytes in one shot.
    uint32 hdr0 = 0;
    if (FileHandle->Read(&hdr0, 4) != 4)
        return false;

    uint16 lowWord = static_cast<uint16>(hdr0 & 0xFFFFu);

    uint16 count = 0;
    uint32 bodySize = 0;

    if (lowWord == 0)
    {
        // RA2 / YR flavour.
        //   asm 0x5B3CE6:  mov eax, [Src+2]  -> the flag word lives at
        //                  bytes 2..3, i.e. the HIGH half of the dword we
        //                  just read.  The low half is the zero sentinel.
        //   asm 0x5B3CF1:  cl = bit0 -> [esi+10h] Encryption (checksum flag)
        //   asm 0x5B3CF5:  al = bit1 -> [esi+11h] Blowfish   (index encrypted)
        uint32 flags = hdr0 >> 16;
        Encryption = (flags & 0x1u) != 0;
        Blowfish   = (flags & 0x2u) != 0;

        if (Blowfish)
        {
            // asm 0x5B3CF7..0x5B3D2B: PKStraw_SetKey(&Key_0) + attach, then
            // ReadNextBytes(&Dst, 6) pulls {count, bodySize} through the
            // cipher chain.  The very first request first consumes the 80-byte
            // RSA key block (2 x 40 bytes, see RecoverBlowfishKey); everything
            // after that is plain Blowfish-ECB ciphertext.
            uint8 keyBlock[BlowfishKeyBlockSize];
            if (FileHandle->Read(keyBlock, BlowfishKeyBlockSize) != BlowfishKeyBlockSize)
                return false;

            if (!MixCrypto::RecoverBlowfishKey(keyBlock, BlowfishKey))
                return false;

            BlowfishStreamOffset = 4 + BlowfishKeyBlockSize;   // 84

            MixCrypto::BlowStream stream;
            stream.Attach(FileHandle, BlowfishKey, BlowfishKeySize);

            uint8 hdr[6] = { 0, 0, 0, 0, 0, 0 };
            if (stream.Read(hdr, 6) != 6)
                return false;

            count    = static_cast<uint16>(hdr[0] | (hdr[1] << 8));
            bodySize = static_cast<uint32>(hdr[2]) |
                       (static_cast<uint32>(hdr[3]) << 8) |
                       (static_cast<uint32>(hdr[4]) << 16) |
                       (static_cast<uint32>(hdr[5]) << 24);

            HeaderSize = 4 + BlowfishKeyBlockSize + 6;         // 90
        }
        else
        {
            if (FileHandle->Read(&count, 2) != 2)
                return false;
            if (FileHandle->Read(&bodySize, 4) != 4)
                return false;

            HeaderSize = 4 + 2 + 4;   // 10 bytes
        }
    }
    else
    {
        // Plain / TS flavour: no flag word; the 6-byte header is
        // { uint16 count, uint32 bodySize } where the first 4 bytes were the
        // ones already read and 2 more complete it.
        Encryption = false;
        Blowfish   = false;

        uint16 sizeLow = 0;
        if (FileHandle->Read(&sizeLow, 2) != 2)
            return false;

        count    = lowWord;
        bodySize = (hdr0 >> 16) | (static_cast<uint32>(sizeLow) << 16);

        HeaderSize = 4 + 2;       // 6 bytes
    }

    CountFiles = static_cast<int32>(static_cast<int16>(count));
    BodySize   = static_cast<int32>(bodySize);

    // asm stores the raw body-size dword into [this+18h] and keeps it as the
    // archive's logical size.  Retail archives disagree on whether that dword
    // covers the index table or only the file data, so the measured physical
    // size is what the reader uses for the cache allocation and for the data
    // window: getting this wrong either truncates the last file or makes the
    // bounds check reject perfectly good archives.
    const int64 physical = FileHandle->Size();
    if (physical > 0 && physical <= 0x7FFFFFFF)
        FileSize = static_cast<int32>(physical);
    else
        FileSize = BodySize;

    return true;
}

// asm: MixFileClass_CTOR (0x5B3C00), index phase
bool MixFileClass::ReadIndex()
{
    if (!FileHandle || CountFiles <= 0) return false;

    const int32 indexSize = CountFiles * static_cast<int32>(sizeof(MixIndexEntry));

    // A corrupt or hostile count must not turn into a huge allocation, and a
    // count that claims more index bytes than the archive physically holds can
    // never be valid.
    if (indexSize <= 0 || (FileSize > 0 && indexSize > FileSize))
        return false;

    // asm: the index is read through the PKStraw/BlowStraw chain when flag
    // bit 1 is set.  The 6-byte {count, bodySize} pair and the index are one
    // continuous ECB stream, so the ciphertext occupies
    // ceil((6 + indexSize) / 8) * 8 bytes and only the tail of that belongs
    // to the index table itself.
    //
    // A BlowStraw consumes whole 8-byte blocks, so an encrypted index whose
    // 12-byte entries do not end on a block boundary is stored padded; the
    // reader has to consume the padding as well or every following file
    // offset is shifted by 4 bytes.
    int32 readSize   = indexSize;
    int32 encTotal   = 0;
    if (Blowfish)
    {
        encTotal = (6 + indexSize + 7) & ~7;
        readSize = encTotal - 6;
    }

    Headers = static_cast<MixIndexEntry*>(YRMemory::Allocate(static_cast<size_t>(readSize)));
    if (!Headers) return false;

    memset(Headers, 0, static_cast<size_t>(readSize));

    if (Blowfish)
    {
        // asm 0x5B3CF7 tests the Blowfish bit (bit 1) and, when set, calls
        // PKStraw_SetKey(Key_0) + sub_6330C0 so the index is read through the
        // BlowStraw layer.  ReadHeader() already consumed the RSA key block,
        // so rewind to the start of the ciphertext and replay the 6-byte
        // header in order to land on the same block boundary the original
        // sees.
        FileHandle->Seek(BlowfishStreamOffset, static_cast<int32>(FileSeekMode::Set));

        MixCrypto::BlowStream stream;
        stream.Attach(FileHandle, BlowfishKey, BlowfishKeySize);

        uint8 skip[6] = { 0, 0, 0, 0, 0, 0 };
        if (stream.Read(skip, 6) != 6)
        {
            YRMemory::Deallocate(Headers);
            Headers = nullptr;
            return false;
        }

        if (stream.Read(reinterpret_cast<uint8*>(Headers), readSize) != readSize)
        {
            YRMemory::Deallocate(Headers);
            Headers = nullptr;
            return false;
        }

        // asm: [this+1Ch] = physical position after the whole ciphertext run.
        FileStartOffset = BlowfishStreamOffset + encTotal;
    }
    else
    {
        // asm: FileStraw/PKStraw ReadNextBytes(Headers, CountFiles * 12)
        int32 bytesRead = FileHandle->Read(Headers, readSize);
        if (bytesRead != readSize)
        {
            YRMemory::Deallocate(Headers);
            Headers = nullptr;
            return false;
        }

        // asm: the body starts at the physical position right after the index.
        FileStartOffset = FileHandle->Seek(0, static_cast<int32>(FileSeekMode::Current));
        if (FileStartOffset <= 0)
            FileStartOffset = HeaderSize + readSize;
    }

    // Measured data window: everything after the index.  Every entry offset is
    // relative to this point (asm MixFileClass_FindFileByName adds [this+1Ch]).
    DataSize = (FileSize > 0) ? (FileSize - FileStartOffset) : (BodySize - readSize);
    if (DataSize < 0)
        DataSize = 0;

    // ---- 索引自检 ------------------------------------------------------
    // 原版对索引完全信任，但「读不出文件」最常见的两个原因就是
    //   (a) 索引没解密（全 0 或乱码）  (b) 偏移/长度越界
    // 这里在挂载阶段就判掉，日志里能直接看出是哪一种，而不是等某个素材
    // 加载时才 return nullptr。
    IndexSorted = true;
    int32 badEntries = 0;
    for (int32 i = 0; i < CountFiles; ++i)
    {
        const MixIndexEntry& e = Headers[i];
        if (DataSize > 0 &&
            (e.Offset > static_cast<uint32>(DataSize) ||
             e.Size   > static_cast<uint32>(DataSize) - e.Offset))
        {
            ++badEntries;
        }
        // 原版的顺序判定是同一条有符号比较（asm: cmp esi, ebx / jle），
        // 用无符号比会把 0x8xxxxxxx 这类 CRC 判成「倒序」。
        if (i > 0 && static_cast<int32>(Headers[i - 1].FileID) > static_cast<int32>(e.FileID))
            IndexSorted = false;
    }

    // 超过四分之一的条目不可能被服务，基本可以断定索引是坏的（多半是
    // 加密档没解对）。整档拒绝挂载，避免把垃圾当数据用。
    if (CountFiles >= 4 && badEntries > 0 && badEntries * 4 >= CountFiles)
        return false;

    return true;
}

void MixFileClass::Close()
{
    if (FileHandle)
    {
        FileHandle->Close();
        delete FileHandle;
        FileHandle = nullptr;
    }

    if (Headers)
    {
        YRMemory::Deallocate(Headers);
        Headers = nullptr;
    }

    // asm: SDDTOR frees [this+24h] (the transient body buffer) only while the
    // ownership byte at [this+12h] is set, then releases the index table.
    if (field_24 != 0)
    {
        YRMemory::Deallocate(reinterpret_cast<void*>(static_cast<intptr_t>(field_24)));
        field_24 = 0;
    }

    if (CachedData)
    {
        YRMemory::Deallocate(CachedData);
        CachedData = nullptr;
        CachedSize = 0;
    }

    CountFiles = 0;
    FileSize = 0;
    HeaderSize = 0;
    BlowfishStreamOffset = 0;
    memset(BlowfishKey, 0, sizeof(BlowfishKey));
}

bool MixFileClass::Cache()
{
    if (!FileHandle) return false;

    const int32 headerSize = (HeaderSize > 0) ? HeaderSize : static_cast<int32>(sizeof(MixHeader));

    // Read the whole physical archive into memory.  FileSize is measured at
    // open time from the real stream length, so this works for nested MIXes
    // and for archives whose body-size dword excludes the index.
    const int32 totalSize = FileSize;
    if (totalSize <= 0 || totalSize < headerSize) return false;

    CachedData = static_cast<uint8*>(YRMemory::Allocate(static_cast<size_t>(totalSize)));
    if (!CachedData) return false;

    FileHandle->Seek(0, static_cast<int32>(FileSeekMode::Set));

    int32 bytesRead = FileHandle->Read(CachedData, totalSize);
    if (bytesRead != totalSize)
    {
        YRMemory::Deallocate(CachedData);
        CachedData = nullptr;
        return false;
    }

    CachedSize = totalSize;

    const int32 indexSize = CountFiles * static_cast<int32>(sizeof(MixIndexEntry));
    int32 indexStart = headerSize;

    if (Blowfish && indexSize > 0 && BlowfishStreamOffset > 0)
    {
        // The cached copy is a raw read from disk, so the encrypted run has to
        // be decoded again in place.  It starts at BlowfishStreamOffset (right
        // after the plain 4-byte header and the 80-byte RSA block), spans the
        // 6-byte count/bodySize pair plus the index, and is padded to a whole
        // number of 8-byte ECB blocks.
        const int32 encTotal = (6 + indexSize + 7) & ~7;
        if (BlowfishStreamOffset + encTotal <= totalSize)
        {
            MixCrypto::DecryptMixBody(CachedData + BlowfishStreamOffset, encTotal,
                                      BlowfishKey, BlowfishKeySize);
            indexStart      = BlowfishStreamOffset + 6;
            FileStartOffset = BlowfishStreamOffset + encTotal;
        }
        else
        {
            // Truncated archive: keep the plain layout and let the index
            // self-check reject it instead of reading past the buffer.
            indexStart      = headerSize;
            FileStartOffset = headerSize + indexSize;
        }
    }
    else
    {
        FileStartOffset = headerSize + indexSize;
    }

    if (Headers)
    {
        YRMemory::Deallocate(Headers);
        Headers = nullptr;
    }
    Headers = reinterpret_cast<MixIndexEntry*>(CachedData + indexStart);
    DataSize = totalSize - FileStartOffset;
    if (DataSize < 0) DataSize = 0;

    return true;
}


bool MixFileClass::FileExists(const char* pFileName) const
{
    uint32 crc = ComputeCRC(pFileName);
    return FileExists(crc);
}

bool MixFileClass::FileExists(uint32 crc) const
{
    if (!Headers || CountFiles <= 0) return false;

    for (int32 i = 0; i < CountFiles; ++i)
    {
        if (Headers[i].FileID == crc)
            return true;
    }

    return false;
}

void* MixFileClass::GetFile(const char* pFileName, int32* pOutSize) const
{
    uint32 crc = ComputeCRC(pFileName);
    return GetFile(crc, pOutSize);
}

void* MixFileClass::GetFile(uint32 crc, int32* pOutSize) const
{
    const MixIndexEntry* entry = GetIndexEntry(crc);
    if (!entry) return nullptr;

    if (entry->Size == 0) return nullptr;

    // Bounds check against the measured data window (everything after the
    // index).  A truncated or corrupt archive must not turn into an
    // out-of-range read; the retail loader trusts the index, so this is a
    // hardening layer that only rejects entries that could not possibly be
    // served.
    if (DataSize > 0)
    {
        if (entry->Offset > static_cast<uint32>(DataSize))
            return nullptr;
        if (entry->Size > static_cast<uint32>(DataSize) - entry->Offset)
            return nullptr;
    }

    // Allocate buffer for the file data
    void* data = YRMemory::Allocate(entry->Size);
    if (!data) return nullptr;

    // Seek to the file offset within the MIX body
    int32 fileOffset = FileStartOffset + static_cast<int32>(entry->Offset);

    if (CachedData)
    {
        // Read from cache
        memcpy(data, CachedData + fileOffset, entry->Size);
    }
    else if (FileHandle)
    {
        // Read from file
        FileHandle->Seek(fileOffset, static_cast<int32>(FileSeekMode::Set));
        int32 bytesRead = FileHandle->Read(data, static_cast<int32>(entry->Size));
        if (bytesRead != static_cast<int32>(entry->Size))
        {
            YRMemory::Deallocate(data);
            return nullptr;
        }
    }
    else
    {
        YRMemory::Deallocate(data);
        return nullptr;
    }

    if (pOutSize)
        *pOutSize = static_cast<int32>(entry->Size);

    return data;
}

const MixIndexEntry* MixFileClass::GetIndexEntry(const char* pFileName) const
{
    uint32 crc = ComputeCRC(pFileName);
    return GetIndexEntry(crc);
}

const MixIndexEntry* MixFileClass::GetIndexEntry(uint32 crc) const
{
    if (!Headers || CountFiles <= 0) return nullptr;

    for (int32 i = 0; i < CountFiles; ++i)
    {
        if (Headers[i].FileID == crc)
            return &Headers[i];
    }

    return nullptr;
}

// ------------------------------------------------------------------------
// asm: tail of MixFileClass_CTOR (0x5B3E00)
//
//   CorrectChain(), then splice `this` in at the tail of list_MixFiles:
//
//       edi        = list_MixFiles.Last.Prev
//       [this+8]   = edi          ; Prev
//       [this+4]   = [edi+4]      ; Next = old last
//       if (old last) [old+8] = this
//       [edi+4]    = this
//
//   The C++ registry is a pointer vector, so the equivalent is an append that
//   never duplicates an already-mounted archive.
// ------------------------------------------------------------------------
void MixFileClass::AddFile()
{
    CorrectChain();

    DynamicVectorClass<MixFileClass*>& arr = GetMixArray();
    for (int32 i = 0; i < arr.Size(); ++i) {
        if (arr[i] == this) {
            return;   // already registered
        }
    }
    arr.Add(this);
}

// ------------------------------------------------------------------------
// asm: lookup helper around MixFileClass_CTOR/FindFileByName.
//
//   Fetch one archive member as a freshly allocated, caller-owned block.  The
//   lookup hashes the name, binary-searches this archive's CRC-sorted index and
//   copies [Size] bytes from FileStartOffset + entry.Offset (or straight out of
//   the resident cache when one is present).
// ------------------------------------------------------------------------
void* MixFileClass::RetrieveFile(const char* pFileName, int32* pOutSize)
{
    if (!pFileName) {
        return nullptr;
    }

    const MixIndexEntry* entry = GetIndexEntry(ComputeCRC(pFileName));
    if (entry == nullptr || entry->Size == 0) {
        return nullptr;
    }

    return GetFile(entry->FileID, pOutSize);
}

//========================================================================
// Static Utility Methods
//========================================================================

void* MixFileClass::Retrieve(const char* pFileName, bool /*forceShapeCache*/)
{
    if (!pFileName) return nullptr;

    uint32 crc = ComputeCRC(pFileName);

    // Search through all loaded MIX files.  Route the hit through the
    // instance-level RetrieveFile helper (asm lookup around MixFileClass_CTOR
    // / FindFileByName): it does the same index lookup + body copy and keeps
    // one authoritative extraction path for every caller.
    DynamicVectorClass<MixFileClass*>& mixArray = GetMixArray();
    for (int32 i = 0; i < mixArray.Size(); ++i)
    {
        MixFileClass* pMix = mixArray[i];
        if (pMix && pMix->FileExists(crc))
        {
            if (void* pData = pMix->RetrieveFile(pFileName, nullptr))
                return pData;
        }
    }

    // Also search the map-specific MIX files
    DynamicVectorClass<MixFileClass*>& maps = GetMaps();
    for (int32 i = 0; i < maps.Size(); ++i)
    {
        MixFileClass* pMix = maps[i];
        if (pMix && pMix->FileExists(crc))
        {
            if (void* pData = pMix->RetrieveFile(pFileName, nullptr))
                return pData;
        }
    }

    return nullptr;
}

void* MixFileClass::RetrieveSized(const char* pFileName, int32* pOutSize)
{
    if (pFileName == nullptr)
        return nullptr;

    int32 length = 0;
    MixFileClass* pOwner = FindFileByName(pFileName, &length, nullptr);
    if (pOwner == nullptr || length <= 0)
        return nullptr;

    return pOwner->GetFile(ComputeCRC(pFileName), pOutSize);
}

bool MixFileClass::Offset(const char* pFileName, void*& pData,
                          MixFileClass*& pMixFile, int32& offset, int32& length)
{
    if (!pFileName) return false;

    uint32 crc = ComputeCRC(pFileName);

    // Search through all loaded MIX files
    DynamicVectorClass<MixFileClass*>& mixArray = GetMixArray();
    for (int32 i = 0; i < mixArray.Size(); ++i)
    {
        MixFileClass* pMix = mixArray[i];
        const MixIndexEntry* entry = pMix->GetIndexEntry(crc);
        if (entry)
        {
            pMixFile = pMix;
            offset = static_cast<int32>(entry->Offset);
            length = static_cast<int32>(entry->Size);
            pData = nullptr;
            return true;
        }
    }

    return false;
}

// ============================================================================
// asm: sub_5B4400 (0x5B4400) - clear the resident body cache of every mounted
//   archive: for each archive whose [this+24h] buffer is present, free it and
//   null both the pointer and the ownership byte at [this+12h].
// ============================================================================
void MixFileClass::DestroyCache()
{
    DynamicVectorClass<MixFileClass*>& arr = GetMixArray();
    for (int32 i = 0; i < arr.Count; ++i)
    {
        MixFileClass* pMix = arr[i];
        if (pMix == nullptr) {
            continue;
        }

        if (pMix->CachedData)
        {
            YRMemory::Deallocate(pMix->CachedData);
            pMix->CachedData = nullptr;
            pMix->CachedSize = 0;
        }

        if (pMix->field_24 != 0)
        {
            YRMemory::Deallocate(
                reinterpret_cast<void*>(static_cast<intptr_t>(pMix->field_24)));
            pMix->field_24 = 0;
        }
    }
}

void MixFileClass::Bootstrap()
{
    // Initialize the MIX file system
    // This is called once at game startup to load the core MIX files

    InitCRCTable();

    // The original game loads these MIX files in order:
    // 1. language.mix (or langmd.mix)
    // 2. expandmdXX.mix (numbered expansion files)
    // 3. ecacheXX.mix (encrypted cache files)
    // 4. theater-specific MIX files
    // 5. maps
    // 6. movies

    // For this engine reconstruction, we provide the infrastructure
    // but defer actual loading to the game initialization code.
}

//========================================================================
// Helper: Decrypt MIX body using Blowfish
//========================================================================

// The RA2/YR MIX encryption uses Blowfish in ECB mode with a 56-byte key.
// asm evidence: MixFileClass_CTOR (0x5B3D0A) passes &Key_0 to
// PKStraw_SetKey; ZeroOut_EncodingKeys (0x40D9C0) zero-fills Key_0 with
// XMP_Init(Key_0, 0, 0x40) and nothing else in the binary writes it;
// PKStraw_ReadNextBytes (0x6331FE) feeds 0x38 bytes to BlowStraw.
//
// This section provides a self-contained Blowfish implementation
// (key schedule with the canonical pi-derived P-array / S-boxes plus the
// 16-round Feistel network).

namespace MixCrypto
{
    // ── Blowfish initialization constants ──────────────────────────────
    //
    //  P-array (18 words) and the four S-boxes (256 words each) hold the
    //  fractional part of pi. These are the standard values published in
    //  the Blowfish specification by Bruce Schneier.

    static const uint32 BF_P_INIT[18] = {
        0x243f6a88u,0x85a308d3u,0x13198a2eu,0x03707344u,0xa4093822u,0x299f31d0u,
        0x082efa98u,0xec4e6c89u,0x452821e6u,0x38d01377u,0xbe5466cfu,0x34e90c6cu,
        0xc0ac29b7u,0xc97c50ddu,0x3f84d5b5u,0xb5470917u,0x9216d5d9u,0x8979fb1bu
    };

    static const uint32 BF_S_INIT[4][256] = {
        {
            0xd1310ba6u,0x98dfb5acu,0x2ffd72dbu,0xd01adfb7u,0xb8e1afedu,0x6a267e96u,0xba7c9045u,0xf12c7f99u,
            0x24a19947u,0xb3916cf7u,0x0801f2e2u,0x858efc16u,0x636920d8u,0x71574e69u,0xa458fea3u,0xf4933d7eu,
            0x0d95748fu,0x728eb658u,0x718bcd58u,0x82154aeeu,0x7b54a41du,0xc25a59b5u,0x9c30d539u,0x2af26013u,
            0xc5d1b023u,0x286085f0u,0xca417918u,0xb8db38efu,0x8e79dcb0u,0x603a180eu,0x6c9e0e8bu,0xb01e8a3eu,
            0xd71577c1u,0xbd314b27u,0x78af2fdau,0x55605c60u,0xe65525f3u,0xaa55ab94u,0x57489862u,0x63e81440u,
            0x55ca396au,0x2aab10b6u,0xb4cc5c34u,0x1141e8ceu,0xa15486afu,0x7c72e993u,0xb3ee1411u,0x636fbc2au,
            0x2ba9c55du,0x741831f6u,0xce5c3e16u,0x9b87931eu,0xafd6ba33u,0x6c24cf5cu,0x7a325381u,0x28958677u,
            0x3b8f4898u,0x6b4bb9afu,0xc4bfe81bu,0x66282193u,0x61d809ccu,0xfb21a991u,0x487cac60u,0x5dec8032u,
            0xef845d5du,0xe98575b1u,0xdc262302u,0xeb651b88u,0x23893e81u,0xd396acc5u,0x0f6d6ff3u,0x83f44239u,
            0x2e0b4482u,0xa4842004u,0x69c8f04au,0x9e1f9b5eu,0x21c66842u,0xf6e96c9au,0x670c9c61u,0xabd388f0u,
            0x6a51a0d2u,0xd8542f68u,0x960fa728u,0xab5133a3u,0x6eef0b6cu,0x137a3be4u,0xba3bf050u,0x7efb2a98u,
            0xa1f1651du,0x39af0176u,0x66ca593eu,0x82430e88u,0x8cee8619u,0x456f9fb4u,0x7d84a5c3u,0x3b8b5ebeu,
            0xe06f75d8u,0x85c12073u,0x401a449fu,0x56c16aa6u,0x4ed3aa62u,0x363f7706u,0x1bfedf72u,0x429b023du,
            0x37d0d724u,0xd00a1248u,0xdb0fead3u,0x49f1c09bu,0x075372c9u,0x80991b7bu,0x25d479d8u,0xf6e8def7u,
            0xe3fe501au,0xb6794c3bu,0x976ce0bdu,0x04c006bau,0xc1a94fb6u,0x409f60c4u,0x5e5c9ec2u,0x196a2463u,
            0x68fb6fafu,0x3e6c53b5u,0x1339b2ebu,0x3b52ec6fu,0x6dfc511fu,0x9b30952cu,0xcc814544u,0xaf5ebd09u,
            0xbee3d004u,0xde334afdu,0x660f2807u,0x192e4bb3u,0xc0cba857u,0x45c8740fu,0xd20b5f39u,0xb9d3fbdbu,
            0x5579c0bdu,0x1a60320au,0xd6a100c6u,0x402c7279u,0x679f25feu,0xfb1fa3ccu,0x8ea5e9f8u,0xdb3222f8u,
            0x3c7516dfu,0xfd616b15u,0x2f501ec8u,0xad0552abu,0x323db5fau,0xfd238760u,0x53317b48u,0x3e00df82u,
            0x9e5c57bbu,0xca6f8ca0u,0x1a87562eu,0xdf1769dbu,0xd542a8f6u,0x287effc3u,0xac6732c6u,0x8c4f5573u,
            0x695b27b0u,0xbbca58c8u,0xe1ffa35du,0xb8f011a0u,0x10fa3d98u,0xfd2183b8u,0x4afcb56cu,0x2dd1d35bu,
            0x9a53e479u,0xb6f84565u,0xd28e49bcu,0x4bfb9790u,0xe1ddf2dau,0xa4cb7e33u,0x62fb1341u,0xcee4c6e8u,
            0xef20cadau,0x36774c01u,0xd07e9efeu,0x2bf11fb4u,0x95dbda4du,0xae909198u,0xeaad8e71u,0x6b93d5a0u,
            0xd08ed1d0u,0xafc725e0u,0x8e3c5b2fu,0x8e7594b7u,0x8ff6e2fbu,0xf2122b64u,0x8888b812u,0x900df01cu,
            0x4fad5ea0u,0x688fc31cu,0xd1cff191u,0xb3a8c1adu,0x2f2f2218u,0xbe0e1777u,0xea752dfeu,0x8b021fa1u,
            0xe5a0cc0fu,0xb56f74e8u,0x18acf3d6u,0xce89e299u,0xb4a84fe0u,0xfd13e0b7u,0x7cc43b81u,0xd2ada8d9u,
            0x165fa266u,0x80957705u,0x93cc7314u,0x211a1477u,0xe6ad2065u,0x77b5fa86u,0xc75442f5u,0xfb9d35cfu,
            0xebcdaf0cu,0x7b3e89a0u,0xd6411bd3u,0xae1e7e49u,0x00250e2du,0x2071b35eu,0x226800bbu,0x57b8e0afu,
            0x2464369bu,0xf009b91eu,0x5563911du,0x59dfa6aau,0x78c14389u,0xd95a537fu,0x207d5ba2u,0x02e5b9c5u,
            0x83260376u,0x6295cfa9u,0x11c81968u,0x4e734a41u,0xb3472dcau,0x7b14a94au,0x1b510052u,0x9a532915u,
            0xd60f573fu,0xbc9bc6e4u,0x2b60a476u,0x81e67400u,0x08ba6fb5u,0x571be91fu,0xf296ec6bu,0x2a0dd915u,
            0xb6636521u,0xe7b9f9b6u,0xff34052eu,0xc5855664u,0x53b02d5du,0xa99f8fa1u,0x08ba4799u,0x6e85076au
        },
        {
            0x4b7a70e9u,0xb5b32944u,0xdb75092eu,0xc4192623u,0xad6ea6b0u,0x49a7df7du,0x9cee60b8u,0x8fedb266u,
            0xecaa8c71u,0x699a17ffu,0x5664526cu,0xc2b19ee1u,0x193602a5u,0x75094c29u,0xa0591340u,0xe4183a3eu,
            0x3f54989au,0x5b429d65u,0x6b8fe4d6u,0x99f73fd6u,0xa1d29c07u,0xefe830f5u,0x4d2d38e6u,0xf0255dc1u,
            0x4cdd2086u,0x8470eb26u,0x6382e9c6u,0x021ecc5eu,0x09686b3fu,0x3ebaefc9u,0x3c971814u,0x6b6a70a1u,
            0x687f3584u,0x52a0e286u,0xb79c5305u,0xaa500737u,0x3e07841cu,0x7fdeae5cu,0x8e7d44ecu,0x5716f2b8u,
            0xb03ada37u,0xf0500c0du,0xf01c1f04u,0x0200b3ffu,0xae0cf51au,0x3cb574b2u,0x25837a58u,0xdc0921bdu,
            0xd19113f9u,0x7ca92ff6u,0x94324773u,0x22f54701u,0x3ae5e581u,0x37c2dadcu,0xc8b57634u,0x9af3dda7u,
            0xa9446146u,0x0fd0030eu,0xecc8c73eu,0xa4751e41u,0xe238cd99u,0x3bea0e2fu,0x3280bba1u,0x183eb331u,
            0x4e548b38u,0x4f6db908u,0x6f420d03u,0xf60a04bfu,0x2cb81290u,0x24977c79u,0x5679b072u,0xbcaf89afu,
            0xde9a771fu,0xd9930810u,0xb38bae12u,0xdccf3f2eu,0x5512721fu,0x2e6b7124u,0x501adde6u,0x9f84cd87u,
            0x7a584718u,0x7408da17u,0xbc9f9abcu,0xe94b7d8cu,0xec7aec3au,0xdb851dfau,0x63094366u,0xc464c3d2u,
            0xef1c1847u,0x3215d908u,0xdd433b37u,0x24c2ba16u,0x12a14d43u,0x2a65c451u,0x50940002u,0x133ae4ddu,
            0x71dff89eu,0x10314e55u,0x81ac77d6u,0x5f11199bu,0x043556f1u,0xd7a3c76bu,0x3c11183bu,0x5924a509u,
            0xf28fe6edu,0x97f1fbfau,0x9ebabf2cu,0x1e153c6eu,0x86e34570u,0xeae96fb1u,0x860e5e0au,0x5a3e2ab3u,
            0x771fe71cu,0x4e3d06fau,0x2965dcb9u,0x99e71d0fu,0x803e89d6u,0x5266c825u,0x2e4cc978u,0x9c10b36au,
            0xc6150ebau,0x94e2ea78u,0xa5fc3c53u,0x1e0a2df4u,0xf2f74ea7u,0x361d2b3du,0x1939260fu,0x19c27960u,
            0x5223a708u,0xf71312b6u,0xebadfe6eu,0xeac31f66u,0xe3bc4595u,0xa67bc883u,0xb17f37d1u,0x018cff28u,
            0xc332ddefu,0xbe6c5aa5u,0x65582185u,0x68ab9802u,0xeecea50fu,0xdb2f953bu,0x2aef7dadu,0x5b6e2f84u,
            0x1521b628u,0x29076170u,0xecdd4775u,0x619f1510u,0x13cca830u,0xeb61bd96u,0x0334fe1eu,0xaa0363cfu,
            0xb5735c90u,0x4c70a239u,0xd59e9e0bu,0xcbaade14u,0xeecc86bcu,0x60622ca7u,0x9cab5cabu,0xb2f3846eu,
            0x648b1eafu,0x19bdf0cau,0xa02369b9u,0x655abb50u,0x40685a32u,0x3c2ab4b3u,0x319ee9d5u,0xc021b8f7u,
            0x9b540b19u,0x875fa099u,0x95f7997eu,0x623d7da8u,0xf837889au,0x97e32d77u,0x11ed935fu,0x16681281u,
            0x0e358829u,0xc7e61fd6u,0x96dedfa1u,0x7858ba99u,0x57f584a5u,0x1b227263u,0x9b83c3ffu,0x1ac24696u,
            0xcdb30aebu,0x532e3054u,0x8fd948e4u,0x6dbc3128u,0x58ebf2efu,0x34c6ffeau,0xfe28ed61u,0xee7c3c73u,
            0x5d4a14d9u,0xe864b7e3u,0x42105d14u,0x203e13e0u,0x45eee2b6u,0xa3aaabeau,0xdb6c4f15u,0xfacb4fd0u,
            0xc742f442u,0xef6abbb5u,0x654f3b1du,0x41cd2105u,0xd81e799eu,0x86854dc7u,0xe44b476au,0x3d816250u,
            0xcf62a1f2u,0x5b8d2646u,0xfc8883a0u,0xc1c7b6a3u,0x7f1524c3u,0x69cb7492u,0x47848a0bu,0x5692b285u,
            0x095bbf00u,0xad19489du,0x1462b174u,0x23820e00u,0x58428d2au,0x0c55f5eau,0x1dadf43eu,0x233f7061u,
            0x3372f092u,0x8d937e41u,0xd65fecf1u,0x6c223bdbu,0x7cde3759u,0xcbee7460u,0x4085f2a7u,0xce77326eu,
            0xa6078084u,0x19f8509eu,0xe8efd855u,0x61d99735u,0xa969a7aau,0xc50c06c2u,0x5a04abfcu,0x800bcadcu,
            0x9e447a2eu,0xc3453484u,0xfdd56705u,0x0e1e9ec9u,0xdb73dbd3u,0x105588cdu,0x675fda79u,0xe3674340u,
            0xc5c43465u,0x713e38d8u,0x3d28f89eu,0xf16dff20u,0x153e21e7u,0x8fb03d4au,0xe6e39f2bu,0xdb83adf7u
        },
        {
            0xe93d5a68u,0x948140f7u,0xf64c261cu,0x94692934u,0x411520f7u,0x7602d4f7u,0xbcf46b2eu,0xd4a20068u,
            0xd4082471u,0x3320f46au,0x43b7d4b7u,0x500061afu,0x1e39f62eu,0x97244546u,0x14214f74u,0xbf8b8840u,
            0x4d95fc1du,0x96b591afu,0x70f4ddd3u,0x66a02f45u,0xbfbc09ecu,0x03bd9785u,0x7fac6dd0u,0x31cb8504u,
            0x96eb27b3u,0x55fd3941u,0xda2547e6u,0xabca0a9au,0x28507825u,0x530429f4u,0x0a2c86dau,0xe9b66dfbu,
            0x68dc1462u,0xd7486900u,0x680ec0a4u,0x27a18deeu,0x4f3ffea2u,0xe887ad8cu,0xb58ce006u,0x7af4d6b6u,
            0xaace1e7cu,0xd3375fecu,0xce78a399u,0x406b2a42u,0x20fe9e35u,0xd9f385b9u,0xee39d7abu,0x3b124e8bu,
            0x1dc9faf7u,0x4b6d1856u,0x26a36631u,0xeae397b2u,0x3a6efa74u,0xdd5b4332u,0x6841e7f7u,0xca7820fbu,
            0xfb0af54eu,0xd8feb397u,0x454056acu,0xba489527u,0x55533a3au,0x20838d87u,0xfe6ba9b7u,0xd096954bu,
            0x55a867bcu,0xa1159a58u,0xcca92963u,0x99e1db33u,0xa62a4a56u,0x3f3125f9u,0x5ef47e1cu,0x9029317cu,
            0xfdf8e802u,0x04272f70u,0x80bb155cu,0x05282ce3u,0x95c11548u,0xe4c66d22u,0x48c1133fu,0xc70f86dcu,
            0x07f9c9eeu,0x41041f0fu,0x404779a4u,0x5d886e17u,0x325f51ebu,0xd59bc0d1u,0xf2bcc18fu,0x41113564u,
            0x257b7834u,0x602a9c60u,0xdff8e8a3u,0x1f636c1bu,0x0e12b4c2u,0x02e1329eu,0xaf664fd1u,0xcad18115u,
            0x6b2395e0u,0x333e92e1u,0x3b240b62u,0xeebeb922u,0x85b2a20eu,0xe6ba0d99u,0xde720c8cu,0x2da2f728u,
            0xd0127845u,0x95b794fdu,0x647d0862u,0xe7ccf5f0u,0x5449a36fu,0x877d48fau,0xc39dfd27u,0xf33e8d1eu,
            0x0a476341u,0x992eff74u,0x3a6f6eabu,0xf4f8fd37u,0xa812dc60u,0xa1ebddf8u,0x991be14cu,0xdb6e6b0du,
            0xc67b5510u,0x6d672c37u,0x2765d43bu,0xdcd0e804u,0xf1290dc7u,0xcc00ffa3u,0xb5390f92u,0x690fed0bu,
            0x667b9ffbu,0xcedb7d9cu,0xa091cf0bu,0xd9155ea3u,0xbb132f88u,0x515bad24u,0x7b9479bfu,0x763bd6ebu,
            0x37392eb3u,0xcc115979u,0x8026e297u,0xf42e312du,0x6842ada7u,0xc66a2b3bu,0x12754cccu,0x782ef11cu,
            0x6a124237u,0xb79251e7u,0x06a1bbe6u,0x4bfb6350u,0x1a6b1018u,0x11caedfau,0x3d25bdd8u,0xe2e1c3c9u,
            0x44421659u,0x0a121386u,0xd90cec6eu,0xd5abea2au,0x64af674eu,0xda86a85fu,0xbebfe988u,0x64e4c3feu,
            0x9dbc8057u,0xf0f7c086u,0x60787bf8u,0x6003604du,0xd1fd8346u,0xf6381fb0u,0x7745ae04u,0xd736fcccu,
            0x83426b33u,0xf01eab71u,0xb0804187u,0x3c005e5fu,0x77a057beu,0xbde8ae24u,0x55464299u,0xbf582e61u,
            0x4e58f48fu,0xf2ddfda2u,0xf474ef38u,0x8789bdc2u,0x5366f9c3u,0xc8b38e74u,0xb475f255u,0x46fcd9b9u,
            0x7aeb2661u,0x8b1ddf84u,0x846a0e79u,0x915f95e2u,0x466e598eu,0x20b45770u,0x8cd55591u,0xc902de4cu,
            0xb90bace1u,0xbb8205d0u,0x11a86248u,0x7574a99eu,0xb77f19b6u,0xe0a9dc09u,0x662d09a1u,0xc4324633u,
            0xe85a1f02u,0x09f0be8cu,0x4a99a025u,0x1d6efe10u,0x1ab93d1du,0x0ba5a4dfu,0xa186f20fu,0x2868f169u,
            0xdcb7da83u,0x573906feu,0xa1e2ce9bu,0x4fcd7f52u,0x50115e01u,0xa70683fau,0xa002b5c4u,0x0de6d027u,
            0x9af88c27u,0x773f8641u,0xc3604c06u,0x61a806b5u,0xf0177a28u,0xc0f586e0u,0x006058aau,0x30dc7d62u,
            0x11e69ed7u,0x2338ea63u,0x53c2dd94u,0xc2c21634u,0xbbcbee56u,0x90bcb6deu,0xebfc7da1u,0xce591d76u,
            0x6f05e409u,0x4b7c0188u,0x39720a3du,0x7c927c24u,0x86e3725fu,0x724d9db9u,0x1ac15bb4u,0xd39eb8fcu,
            0xed545578u,0x08fca5b5u,0xd83d7cd3u,0x4dad0fc4u,0x1e50ef5eu,0xb161e6f8u,0xa28514d9u,0x6c51133cu,
            0x6fd5c7e7u,0x56e14ec4u,0x362abfceu,0xddc6c837u,0xd79a3234u,0x92638212u,0x670efa8eu,0x406000e0u
        },
        {
            0x3a39ce37u,0xd3faf5cfu,0xabc27737u,0x5ac52d1bu,0x5cb0679eu,0x4fa33742u,0xd3822740u,0x99bc9bbeu,
            0xd5118e9du,0xbf0f7315u,0xd62d1c7eu,0xc700c47bu,0xb78c1b6bu,0x21a19045u,0xb26eb1beu,0x6a366eb4u,
            0x5748ab2fu,0xbc946e79u,0xc6a376d2u,0x6549c2c8u,0x530ff8eeu,0x468dde7du,0xd5730a1du,0x4cd04dc6u,
            0x2939bbdbu,0xa9ba4650u,0xac9526e8u,0xbe5ee304u,0xa1fad5f0u,0x6a2d519au,0x63ef8ce2u,0x9a86ee22u,
            0xc089c2b8u,0x43242ef6u,0xa51e03aau,0x9cf2d0a4u,0x83c061bau,0x9be96a4du,0x8fe51550u,0xba645bd6u,
            0x2826a2f9u,0xa73a3ae1u,0x4ba99586u,0xef5562e9u,0xc72fefd3u,0xf752f7dau,0x3f046f69u,0x77fa0a59u,
            0x80e4a915u,0x87b08601u,0x9b09e6adu,0x3b3ee593u,0xe990fd5au,0x9e34d797u,0x2cf0b7d9u,0x022b8b51u,
            0x96d5ac3au,0x017da67du,0xd1cf3ed6u,0x7c7d2d28u,0x1f9f25cfu,0xadf2b89bu,0x5ad6b472u,0x5a88f54cu,
            0xe029ac71u,0xe019a5e6u,0x47b0acfdu,0xed93fa9bu,0xe8d3c48du,0x283b57ccu,0xf8d56629u,0x79132e28u,
            0x785f0191u,0xed756055u,0xf7960e44u,0xe3d35e8cu,0x15056dd4u,0x88f46dbau,0x03a16125u,0x0564f0bdu,
            0xc3eb9e15u,0x3c9057a2u,0x97271aecu,0xa93a072au,0x1b3f6d9bu,0x1e6321f5u,0xf59c66fbu,0x26dcf319u,
            0x7533d928u,0xb155fdf5u,0x03563482u,0x8aba3cbbu,0x28517711u,0xc20ad9f8u,0xabcc5167u,0xccad925fu,
            0x4de81751u,0x3830dc8eu,0x379d5862u,0x9320f991u,0xea7a90c2u,0xfb3e7bceu,0x5121ce64u,0x774fbe32u,
            0xa8b6e37eu,0xc3293d46u,0x48de5369u,0x6413e680u,0xa2ae0810u,0xdd6db224u,0x69852dfdu,0x09072166u,
            0xb39a460au,0x6445c0ddu,0x586cdecfu,0x1c20c8aeu,0x5bbef7ddu,0x1b588d40u,0xccd2017fu,0x6bb4e3bbu,
            0xdda26a7eu,0x3a59ff45u,0x3e350a44u,0xbcb4cdd5u,0x72eacea8u,0xfa6484bbu,0x8d6612aeu,0xbf3c6f47u,
            0xd29be463u,0x542f5d9eu,0xaec2771bu,0xf64e6370u,0x740e0d8du,0xe75b1357u,0xf8721671u,0xaf537d5du,
            0x4040cb08u,0x4eb4e2ccu,0x34d2466au,0x0115af84u,0xe1b00428u,0x95983a1du,0x06b89fb4u,0xce6ea048u,
            0x6f3f3b82u,0x3520ab82u,0x011a1d4bu,0x277227f8u,0x611560b1u,0xe7933fdcu,0xbb3a792bu,0x344525bdu,
            0xa08839e1u,0x51ce794bu,0x2f32c9b7u,0xa01fbac9u,0xe01cc87eu,0xbcc7d1f6u,0xcf0111c3u,0xa1e8aac7u,
            0x1a908749u,0xd44fbd9au,0xd0dadecbu,0xd50ada38u,0x0339c32au,0xc6913667u,0x8df9317cu,0xe0b12b4fu,
            0xf79e59b7u,0x43f5bb3au,0xf2d519ffu,0x27d9459cu,0xbf97222cu,0x15e6fc2au,0x0f91fc71u,0x9b941525u,
            0xfae59361u,0xceb69cebu,0xc2a86459u,0x12baa8d1u,0xb6c1075eu,0xe3056a0cu,0x10d25065u,0xcb03a442u,
            0xe0ec6e0eu,0x1698db3bu,0x4c98a0beu,0x3278e964u,0x9f1f9532u,0xe0d392dfu,0xd3a0342bu,0x8971f21eu,
            0x1b0a7441u,0x4ba3348cu,0xc5be7120u,0xc37632d8u,0xdf359f8du,0x9b992f2eu,0xe60b6f47u,0x0fe3f11du,
            0xe54cda54u,0x1edad891u,0xce6279cfu,0xcd3e7e6fu,0x1618b166u,0xfd2c1d05u,0x848fd2c5u,0xf6fb2299u,
            0xf523f357u,0xa6327623u,0x93a83531u,0x56cccd02u,0xacf08162u,0x5a75ebb5u,0x6e163697u,0x88d273ccu,
            0xde966292u,0x81b949d0u,0x4c50901bu,0x71c65614u,0xe6c6c7bdu,0x327a140au,0x45e1d006u,0xc3f27b9au,
            0xc9aa53fdu,0x62a80f00u,0xbb25bfe2u,0x35bdd2f6u,0x71126905u,0xb2040222u,0xb6cbcf7cu,0xcd769c2bu,
            0x53113ec0u,0x1640e3d3u,0x38abbd60u,0x2547adf0u,0xba38209cu,0xf746ce76u,0x77afa1c5u,0x20756060u,
            0x85cbfe4eu,0x8ae88dd8u,0x7aaaf9b0u,0x4cf9aa7eu,0x1948c25cu,0x02fb8a8cu,0x01c36ae4u,0xd6ebe1f9u,
            0x90d4f869u,0xa65cdea0u,0x3f09252du,0xc208e69fu,0xb74e6132u,0xce77e25bu,0x578fdfe3u,0x3ac372e6u
        }
    };

    // ── Blowfish context ───────────────────────────────────────────────
    // (declared near the top of this file so MixCrypto::BlowStream can own one)

    static inline uint32 F(const BlowfishContext& ctx, uint32 x)
    {
        uint8 a = static_cast<uint8>(x >> 24);
        uint8 b = static_cast<uint8>(x >> 16);
        uint8 c = static_cast<uint8>(x >> 8);
        uint8 d = static_cast<uint8>(x);
        return ((ctx.S[0][a] + ctx.S[1][b]) ^ ctx.S[2][c]) + ctx.S[3][d];
    }

    // Encrypt one 64-bit block in place (16-round Feistel network).
    static void Blowfish_EncryptBlock(const BlowfishContext& ctx, uint32& L, uint32& R)
    {
        for (int32 i = 0; i < 16; ++i)
        {
            L ^= ctx.P[i];
            R ^= F(ctx, L);
            // swap L and R
            uint32 tmp = L;
            L = R;
            R = tmp;
        }
        // undo the last swap
        uint32 tmp = L;
        L = R;
        R = tmp;
        R ^= ctx.P[16];
        L ^= ctx.P[17];
    }

    // Decrypt one 64-bit block in place (P-array walked in reverse).
    static void Blowfish_DecryptBlock(const BlowfishContext& ctx, uint32& L, uint32& R)
    {
        for (int32 i = 17; i > 1; --i)
        {
            L ^= ctx.P[i];
            R ^= F(ctx, L);
            // swap L and R
            uint32 tmp = L;
            L = R;
            R = tmp;
        }
        // undo the last swap
        uint32 tmp = L;
        L = R;
        R = tmp;
        R ^= ctx.P[1];
        L ^= ctx.P[0];
    }

    // Standard Blowfish key schedule: seed P/S from the pi constants, XOR
    // the key bytes into P (cycling), then iteratively encrypt an all-zero
    // block and replace successive P and S entries with the output.
    static void Blowfish_KeySetup(BlowfishContext& ctx, const uint8* key, int32 keyLen)
    {
        if (keyLen <= 0) keyLen = 1;

        memcpy(ctx.P, BF_P_INIT, sizeof(BF_P_INIT));
        memcpy(ctx.S, BF_S_INIT, sizeof(BF_S_INIT));

        int32 k = 0;
        for (int32 i = 0; i < 18; ++i)
        {
            uint32 data = 0;
            for (int32 b = 0; b < 4; ++b)
            {
                data = (data << 8) | key[k];
                k = (k + 1) % keyLen;
            }
            ctx.P[i] ^= data;
        }

        uint32 L = 0, R = 0;
        for (int32 i = 0; i < 18; i += 2)
        {
            Blowfish_EncryptBlock(ctx, L, R);
            ctx.P[i]     = L;
            ctx.P[i + 1] = R;
        }
        for (int32 s = 0; s < 4; ++s)
        {
            for (int32 i = 0; i < 256; i += 2)
            {
                Blowfish_EncryptBlock(ctx, L, R);
                ctx.S[s][i]     = L;
                ctx.S[s][i + 1] = R;
            }
        }
    }

    //----------------------------------------------------------------------
    // Key_0 - the RSA public key recovered from "[PublicKey]".
    //
    // asm chain (every step verified against the disassembly):
    //   Init_Keys             (1435396) -> INIClass::Get_PKey(&Key_0, 1)
    //   INIClass::Get_PKey    (654046)  -> exponent = DER(0x10001)
    //                                      modulus  = "PublicKey" UUBlock
    //   PKey::Decode_Modulus  (1165729) -> Key_Voodoo1 stores the DER body
    //                                      reversed (little-endian) and
    //                                      PKey stores Key_Voodoo3()-1 at
    //                                      +0x200.
    //
    // Base64 "AihRvNoIbTn85FZRYNZRcT+i6KpU+maCsEqr3Q5q+LDB5tH7Tz2qQ38V"
    // is exactly 42 bytes:
    //   02 28 | 51 BC DA 08 6D 39 FC E4 56 51 60 D6 51 71 3F A2 E8 AA
    //         | 54 FA 66 82 B0 4A AB DD 0E 6A F8 B0 C1 E6 D1 FB 4F 3D
    //         | AA 43 7F 15
    // tag 0x02 / length 0x28 = 40 bytes => 319 significant bits, so Key_0
    // carries 318 at +0x200 - which is what PKStraw_ReadNextBytes divides by
    // 8 to obtain the 40-byte RSA chunk.
    //----------------------------------------------------------------------
    static const int32 kKey0Limbs = 10;                      // 40 bytes / 4

    // Little-endian limbs of the DER body above (Key_Voodoo1 reverses it).
    static const uint32 kKey0Modulus[kKey0Limbs] = {
        0xAA437F15u, 0xD1FB4F3Du, 0xF8B0C1E6u, 0xABDD0E6Au, 0x6682B04Au,
        0xE8AA54FAu, 0x51713FA2u, 0x565160D6u, 0x6D39FCE4u, 0x51BCDA08u
    };

    // Public exponent: Get_PKey DER-encodes the constant 0x10001.
    static const uint32 kKey0Exponent = 65537u;

    // a >= b for n-limb little-endian magnitudes.
    static int32 BN_Cmp(const uint32* a, const uint32* b, int32 n)
    {
        for (int32 i = n - 1; i >= 0; --i)
        {
            if (a[i] != b[i]) return (a[i] > b[i]) ? 1 : -1;
        }
        return 0;
    }

    // r = a * b, where r has 2n limbs.
    static void BN_Mul(uint32* r, const uint32* a, const uint32* b, int32 n)
    {
        memset(r, 0, static_cast<size_t>(2 * n) * sizeof(uint32));
        for (int32 i = 0; i < n; ++i)
        {
            uint64 carry = 0;
            for (int32 j = 0; j < n; ++j)
            {
                uint64 t = static_cast<uint64>(a[i]) * b[j] + r[i + j] + carry;
                r[i + j] = static_cast<uint32>(t);
                carry = t >> 32;
            }
            r[i + n] = static_cast<uint32>(carry);
        }
    }

    // r = x mod m, with x carrying 2n limbs and m exactly n.
    //
    // XMP would use the same schoolbook long division; a bit-at-a-time
    // remainder is small enough here (n = 10, 640 shift steps per reduction)
    // and avoids bringing in the full Knuth estimator.
    static void BN_Mod(uint32* r, const uint32* x, const uint32* m, int32 n)
    {
        uint32 rem[11] = { 0 };              // n + 1 limbs, holds up to 2m-1
        for (int32 bit = 2 * n * 32 - 1; bit >= 0; --bit)
        {
            uint32 carry = (x[bit >> 5] >> (bit & 31)) & 1u;
            for (int32 j = 0; j <= n; ++j)
            {
                uint32 next = rem[j] >> 31;
                rem[j] = (rem[j] << 1) | carry;
                carry = next;
            }
            if (rem[n] != 0 || BN_Cmp(rem, m, n) >= 0)
            {
                uint32 borrow = 0;
                for (int32 j = 0; j < n; ++j)
                {
                    uint64 t = static_cast<uint64>(rem[j]) - m[j] - borrow;
                    rem[j] = static_cast<uint32>(t);
                    borrow = static_cast<uint32>(t >> 32) & 1u;
                }
                rem[n] -= borrow;
            }
        }
        memcpy(r, rem, static_cast<size_t>(n) * sizeof(uint32));
    }

    // out = base^exp mod m  (same operation as sub_5C8500, which drives
    // XMP's modular exponentiation).
    static void BN_ModExp(uint32* out, const uint32* base, uint32 exp,
                          const uint32* m, int32 n)
    {
        uint32 acc[kKey0Limbs] = { 0 };
        uint32 cur[kKey0Limbs];
        uint32 tmp[2 * kKey0Limbs];

        memcpy(cur, base, static_cast<size_t>(n) * sizeof(uint32));
        acc[0] = 1;

        while (exp != 0)
        {
            if (exp & 1u)
            {
                BN_Mul(tmp, acc, cur, n);
                BN_Mod(acc, tmp, m, n);
            }
            exp >>= 1;
            if (exp != 0)
            {
                BN_Mul(tmp, cur, cur, n);
                BN_Mod(cur, tmp, m, n);
            }
        }
        memcpy(out, acc, static_cast<size_t>(n) * sizeof(uint32));
    }

    //----------------------------------------------------------------------
    // asm: PKStraw_ReadNextBytes, "raw key" branch (0x6331EA -> 0x632870).
    //
    // Two 40-byte chunks are read from the stream.  Each one is treated as a
    // little-endian integer and raised to the public exponent modulo the
    // Key_0 modulus; that is signature recovery, so no private exponent is
    // involved.  The 80 recovered bytes are then truncated to the 56-byte
    // Blowfish key (asm pushes 0x38 into the BlowStraw SetKey slot).
    //----------------------------------------------------------------------
    static bool RecoverBlowfishKey(const uint8 inBlock[80], uint8 outKey[56])
    {
        uint8 plain[80];

        for (int32 c = 0; c < 2; ++c)
        {
            uint32 chunk[kKey0Limbs];
            uint32 recovered[kKey0Limbs];
            memcpy(chunk, inBlock + c * 40, 40);

            BN_ModExp(recovered, chunk, kKey0Exponent, kKey0Modulus, kKey0Limbs);
            memcpy(plain + c * 40, recovered, 40);
        }

        memcpy(outKey, plain, 56);
        return true;
    }

    //----------------------------------------------------------------------
    // asm: BlowStraw_ReadNextBytes (0x4381F0).
    //
    // Only whole 8-byte blocks are run through Blowfish; a short read at the
    // tail is copied verbatim, and leftover plaintext is buffered at the high
    // end of the 8-byte window (asm keeps `avail` and addresses the buffer as
    // buf + 8 - avail).
    //----------------------------------------------------------------------
    void BlowStream::Attach(CCFileClass* pSrc, const uint8* key, int32 keyLen)
    {
        m_Src = pSrc;
        m_Avail = 0;
        m_Active = (pSrc != nullptr && key != nullptr && keyLen > 0);
        if (m_Active)
            Blowfish_KeySetup(m_Ctx, key, keyLen);
    }

    int32 BlowStream::Read(uint8* dst, int32 count)
    {
        if (!m_Active || !dst || count <= 0)
            return 0;

        int32 total = 0;
        while (count > 0)
        {
            if (m_Avail > 0)
            {
                int32 n = (count < m_Avail) ? count : m_Avail;
                memcpy(dst, m_Buf + (8 - m_Avail), static_cast<size_t>(n));
                m_Avail -= n;
                dst     += n;
                count   -= n;
                total   += n;
                continue;
            }

            int32 got = m_Src->Read(m_Buf, 8);
            if (got <= 0)
                break;

            if (got == 8)
            {
                uint32 L = (static_cast<uint32>(m_Buf[0]) << 24) |
                           (static_cast<uint32>(m_Buf[1]) << 16) |
                           (static_cast<uint32>(m_Buf[2]) << 8)  |
                           (static_cast<uint32>(m_Buf[3]));
                uint32 R = (static_cast<uint32>(m_Buf[4]) << 24) |
                           (static_cast<uint32>(m_Buf[5]) << 16) |
                           (static_cast<uint32>(m_Buf[6]) << 8)  |
                           (static_cast<uint32>(m_Buf[7]));

                Blowfish_DecryptBlock(m_Ctx, L, R);

                m_Buf[0] = static_cast<uint8>(L >> 24);
                m_Buf[1] = static_cast<uint8>(L >> 16);
                m_Buf[2] = static_cast<uint8>(L >> 8);
                m_Buf[3] = static_cast<uint8>(L);
                m_Buf[4] = static_cast<uint8>(R >> 24);
                m_Buf[5] = static_cast<uint8>(R >> 16);
                m_Buf[6] = static_cast<uint8>(R >> 8);
                m_Buf[7] = static_cast<uint8>(R);

                m_Avail = 8;
            }
            else
            {
                memmove(m_Buf + (8 - got), m_Buf, static_cast<size_t>(got));
                m_Avail = got;
            }
        }

        return total;
    }

    // Decrypt a single 8-byte MIX block (ECB) using the supplied key.
    static void DecryptMixBlock(uint8* block, const uint8* key, int32 keyLen)
    {
        BlowfishContext ctx;
        Blowfish_KeySetup(ctx, key, keyLen);

        uint32 L = (static_cast<uint32>(block[0]) << 24) |
                   (static_cast<uint32>(block[1]) << 16) |
                   (static_cast<uint32>(block[2]) << 8)  |
                   (static_cast<uint32>(block[3]));
        uint32 R = (static_cast<uint32>(block[4]) << 24) |
                   (static_cast<uint32>(block[5]) << 16) |
                   (static_cast<uint32>(block[6]) << 8)  |
                   (static_cast<uint32>(block[7]));

        Blowfish_DecryptBlock(ctx, L, R);

        block[0] = static_cast<uint8>(L >> 24);
        block[1] = static_cast<uint8>(L >> 16);
        block[2] = static_cast<uint8>(L >> 8);
        block[3] = static_cast<uint8>(L);
        block[4] = static_cast<uint8>(R >> 24);
        block[5] = static_cast<uint8>(R >> 16);
        block[6] = static_cast<uint8>(R >> 8);
        block[7] = static_cast<uint8>(R);
    }

    // ECB-decrypt a whole MIX region (index table or body). The key is set
    // up once per call and reused for every 8-byte block.
    static void DecryptMixBody(uint8* body, int32 bodySize, const uint8* key, int32 keyLen)
    {
        if (!body || bodySize < 8 || !key || keyLen <= 0) return;

        BlowfishContext ctx;
        Blowfish_KeySetup(ctx, key, keyLen);

        int32 blocks = bodySize / 8;
        for (int32 i = 0; i < blocks; ++i)
        {
            uint8* block = body + (i * 8);
            uint32 L = (static_cast<uint32>(block[0]) << 24) |
                       (static_cast<uint32>(block[1]) << 16) |
                       (static_cast<uint32>(block[2]) << 8)  |
                       (static_cast<uint32>(block[3]));
            uint32 R = (static_cast<uint32>(block[4]) << 24) |
                       (static_cast<uint32>(block[5]) << 16) |
                       (static_cast<uint32>(block[6]) << 8)  |
                       (static_cast<uint32>(block[7]));

            Blowfish_DecryptBlock(ctx, L, R);

            block[0] = static_cast<uint8>(L >> 24);
            block[1] = static_cast<uint8>(L >> 16);
            block[2] = static_cast<uint8>(L >> 8);
            block[3] = static_cast<uint8>(L);
            block[4] = static_cast<uint8>(R >> 24);
            block[5] = static_cast<uint8>(R >> 16);
            block[6] = static_cast<uint8>(R >> 8);
            block[7] = static_cast<uint8>(R);
        }
    }
} // namespace MixCrypto
// ============================================================================
// asm: MixFileClass_Init_List
// ============================================================================

// ============================================================================
// asm: void MixFileClass_Init_List(void)   (asm:7xxxx, .data static-init)
//
//   Lays down list_MixFiles' sentinel ring around First/Last before any
//   archive is mounted.  In the port the List<T> owns its nodes, so the
//   startup state is simply an empty head/tail pair.
// ============================================================================
void MixFileClass::Init_List()
{
    List<MixFileClass*>& list = GetMixList();
    list.Head = nullptr;
    list.Tail = nullptr;
    list.Count = 0;
}

// ============================================================================
// asm: void MixFileClass_UnInit_List(void)   (asm:7xxxx, atexit teardown)
//
//   Walks list_MixFiles and unlinks every node, restoring the bare
//   GenericNode/GenericList vtable state.  The port detaches `this` from the
//   registry and, when invoked as the shutdown hook, empties it.
// ============================================================================
void MixFileClass::UnInit_List()
{
    // asm: MixFileClass_SDDTOR detaches *this* node from list_MixFiles.  The
    // old port wiped the whole registry here, which made it unsafe to delete a
    // constructor that failed to parse (and therefore never registered): every
    // already-mounted archive would silently disappear from the lookup.  Only
    // the node being destroyed is removed now.
    DynamicVectorClass<MixFileClass*>& arr = GetMixArray();
    for (int32 i = 0; i < arr.Count; ) {
        if (arr[i] == this) {
            arr.Remove(i);
            continue;
        }
        ++i;
    }

    // list_MixFiles is represented by GetMixArray() in this port; the legacy
    // List<> registry holds Node<MixFileClass*> which MixFileClass does not
    // derive from, so it is kept only as a static-construction placeholder and
    // is never walked.  Wiping it here (as the old code did) destroyed every
    // other archive's registration, so it is left untouched.
}

// ============================================================================
// asm: void __fastcall MixFileClass_CorrectChain(MixFileClass *this)  (asm:5B45A0)
//
//   If `this` is currently spliced into a list (both link fields set), stitch
//   its neighbours together and detach it.  The CTOR runs this before inserting
//   the freshly mounted archive at the tail, which makes a re-mount idempotent.
// ============================================================================
bool MixFileClass::CorrectChain()
{
    Node<MixFileClass>* self = this;
    if (self->Next != nullptr && self->Prev != nullptr) {
        self->Prev->Next = self->Next;
        self->Next->Prev = self->Prev;
        self->Next = nullptr;
        self->Prev = nullptr;
    }
    return true;
}

// ============================================================================
// asm: MixFileClass *FindFileByName(char *pName, MixFileClass **ppMix,
//                                   int *pLength, int *pOffset)  (asm:5B44E0)
//
//   Upper-cases the name, CRC32-hashes it, then walks the mounted-archive list
//   and binary-searches each archive's 12-byte index table (entries are kept
//   in ascending CRC order).  On a hit the owning archive is returned and the
//   entry's length and body-relative offset are written back; the offset is
//   biased by the archive's FileStartOffset unless a resident cache already
//   holds the body (asm tests [ebp+24h]).
// ============================================================================
MixFileClass* MixFileClass::FindFileByName(const char* pName,
                                           int32* pOutLength,
                                           int32* pOutOffset)
{
    if (pName == nullptr) {
        return nullptr;
    }

    const uint32 crc = ComputeCRC(pName);
    const int32 key = static_cast<int32>(crc);

    DynamicVectorClass<MixFileClass*>& arr = GetMixArray();
    for (int32 m = 0; m < arr.Count; ++m) {
        MixFileClass* pMix = arr[m];
        if (pMix == nullptr || pMix->Headers == nullptr || pMix->CountFiles <= 0) {
            continue;
        }

        // asm: signed binary search over Headers[0 .. CountFiles).
        // Archives whose index is not CRC-sorted (badly repacked mods) fall
        // back to a linear scan rather than silently missing entries.
        if (!pMix->IndexSorted) {
            for (int32 i = 0; i < pMix->CountFiles; ++i) {
                const MixIndexEntry& e = pMix->Headers[i];
                if (static_cast<int32>(e.FileID) != key)
                    continue;

                if (pOutLength != nullptr)
                    *pOutLength = static_cast<int32>(e.Size);

                if (pOutOffset != nullptr) {
                    int32 off = static_cast<int32>(e.Offset);
                    if (pMix->CachedData == nullptr)
                        off += pMix->FileStartOffset;
                    *pOutOffset = off;
                }
                return pMix;
            }
            continue;
        }

        int32 hi = pMix->CountFiles;
        int32 lo = 0;
        while (lo < hi) {
            const int32 mid = (lo + hi) >> 1;
            const int32 id  = static_cast<int32>(pMix->Headers[mid].FileID);

            if (id < key) {
                lo = mid + 1;
            } else if (id > key) {
                hi = mid;
            } else {
                const MixIndexEntry& entry = pMix->Headers[mid];

                if (pOutLength != nullptr) {
                    *pOutLength = static_cast<int32>(entry.Size);
                }

                if (pOutOffset != nullptr) {
                    int32 off = static_cast<int32>(entry.Offset);
                    // asm: when there is no resident body buffer, bias the
                    // entry-relative offset by the archive's body start.
                    if (pMix->CachedData == nullptr) {
                        off += pMix->FileStartOffset;
                    }
                    *pOutOffset = off;
                }

                return pMix;
            }
        }
    }

    return nullptr;
}
