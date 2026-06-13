#include <winfsp/winfsp.h>
#include <strsafe.h>
#include <cstdint>
#include <iostream>
#include <random>
#include <chrono>

#define PROGNAME                        "brokenFS"
#define ALLOCATION_UNIT                 4096
#define FULLPATH_SIZE                   (MAX_PATH + FSP_FSCTL_TRANSACT_PATH_SIZEMAX / sizeof(WCHAR))

#define info(format, ...)               FspServiceLog(EVENTLOG_INFORMATION_TYPE, format, __VA_ARGS__)
#define warn(format, ...)               FspServiceLog(EVENTLOG_WARNING_TYPE, format, __VA_ARGS__)
#define fail(format, ...)               FspServiceLog(EVENTLOG_ERROR_TYPE, format, __VA_ARGS__)

static std::mt19937 s_rng(static_cast<unsigned int>(std::chrono::high_resolution_clock::now().time_since_epoch().count()));

/** CALLBACKS **/

typedef struct
{
    FSP_FILE_SYSTEM* FileSystem;
} PTFS;

static NTSTATUS ReadFileInfo(FSP_FSCTL_FILE_INFO* FileInfo)
{
    static std::uniform_int_distribution<UINT64> sizeDis(0, UINT64_MAX);
    static std::uniform_int_distribution<UINT64> timeDis(0, UINT64_MAX);
    static std::uniform_int_distribution<UINT32> linksDis(0, UINT32_MAX);

    static const std::vector<DWORD> validFlags = {
        FILE_ATTRIBUTE_READONLY,
        FILE_ATTRIBUTE_HIDDEN,
        FILE_ATTRIBUTE_SYSTEM,
        //FILE_ATTRIBUTE_DIRECTORY,
        FILE_ATTRIBUTE_NORMAL,
        FILE_ATTRIBUTE_ARCHIVE,
        FILE_ATTRIBUTE_TEMPORARY,
        FILE_ATTRIBUTE_SPARSE_FILE,
        FILE_ATTRIBUTE_REPARSE_POINT,
        FILE_ATTRIBUTE_COMPRESSED,
        FILE_ATTRIBUTE_OFFLINE,
        FILE_ATTRIBUTE_NOT_CONTENT_INDEXED,
        FILE_ATTRIBUTE_ENCRYPTED
    };
    static std::uniform_int_distribution<size_t> flagsDist(0, validFlags.size() - 1);
    static std::uniform_int_distribution<size_t> flagsLoopDist(1, 3);
    static std::uniform_int_distribution<size_t> flagFileOrDirDist(0, 1);

    if (flagFileOrDirDist(s_rng) == 1)
    {
        FileInfo->FileAttributes = FILE_ATTRIBUTE_DIRECTORY;
    }
    else
    {
        const size_t flagsLoops = flagsLoopDist(s_rng);
        for (size_t i = 0; i < flagsLoops; ++i)
            FileInfo->FileAttributes |= flagsDist(s_rng);
    }

    FileInfo->ReparseTag = 0;
    FileInfo->FileSize = sizeDis(s_rng);
    FileInfo->AllocationSize = sizeDis(s_rng);
    FileInfo->CreationTime = timeDis(s_rng);
    FileInfo->LastAccessTime = timeDis(s_rng);
    FileInfo->LastWriteTime = timeDis(s_rng);
    FileInfo->ChangeTime = timeDis(s_rng);
    FileInfo->IndexNumber = timeDis(s_rng);
    FileInfo->HardLinks = linksDis(s_rng);

    return STATUS_SUCCESS;
}

static NTSTATUS GetVolumeInfo(FSP_FILE_SYSTEM* FileSystem,
    FSP_FSCTL_VOLUME_INFO* VolumeInfo)
{
    static std::uniform_int_distribution<UINT64> sizeDis(0, 8ULL * 1024 * 1024 * 1024 * 1024 * 1024);
    static const WCHAR filenameCharset[] = L"abcdefghijklmnopqrstuvwxyz0123456789";
    static std::uniform_int_distribution<size_t> filenameCharDist(0, wcslen(filenameCharset) - 1);
    static std::uniform_int_distribution<ULONG> volumeNameLengthDist(0, 31);

    VolumeInfo->TotalSize = sizeDis(s_rng);
    VolumeInfo->FreeSize = sizeDis(s_rng);

    const ULONG labelLength = volumeNameLengthDist(s_rng);
    for (ULONG i = 0; i < labelLength; ++i)
        VolumeInfo->VolumeLabel[i] = filenameCharset[filenameCharDist(s_rng)];
    VolumeInfo->VolumeLabelLength = (USHORT)(labelLength * sizeof(WCHAR));

    return STATUS_SUCCESS;
}

static NTSTATUS SetVolumeLabel_(FSP_FILE_SYSTEM* FileSystem,
    PWSTR VolumeLabel,
    FSP_FSCTL_VOLUME_INFO* VolumeInfo)
{
    /* we do not support changing the volume label */
    return STATUS_INVALID_DEVICE_REQUEST;
}

static NTSTATUS GetSecurityByName(FSP_FILE_SYSTEM* fs,
    PWSTR FileName, PUINT32 Attrs, PSECURITY_DESCRIPTOR sd, SIZE_T* psize)
{
    *psize = 0;
    if (wcscmp(FileName, L"") == 0 || wcscmp(FileName, L"\\") == 0)
        *Attrs = FILE_ATTRIBUTE_DIRECTORY;
    else
        *Attrs = FILE_ATTRIBUTE_NORMAL;
    return STATUS_SUCCESS;
}

static NTSTATUS Create(FSP_FILE_SYSTEM* FileSystem,
    PWSTR FileName, UINT32 CreateOptions, UINT32 GrantedAccess,
    UINT32 FileAttributes, PSECURITY_DESCRIPTOR SecurityDescriptor, UINT64 AllocationSize,
    PVOID* PFileContext, FSP_FSCTL_FILE_INFO* FileInfo)
{
    return STATUS_SUCCESS;
}

static NTSTATUS Open(FSP_FILE_SYSTEM* FileSystem,
    PWSTR FileName, UINT32 CreateOptions, UINT32 GrantedAccess,
    PVOID* PFileContext, FSP_FSCTL_FILE_INFO* FileInfo)
{
    if (wcscmp(FileName, L"") == 0 || wcscmp(FileName, L"\\") == 0)
    {
        ZeroMemory(FileInfo, sizeof(*FileInfo));
        FileInfo->FileAttributes = FILE_ATTRIBUTE_DIRECTORY;
        FileInfo->CreationTime = 0;
        FileInfo->LastAccessTime = 0;
        FileInfo->LastWriteTime = 0;
        FileInfo->ChangeTime = 0;
        FileInfo->FileSize = 0;
        FileInfo->AllocationSize = 0;
        FileInfo->IndexNumber = 1; // non-zero unique ID for the root
        return STATUS_SUCCESS;
    }
    return ReadFileInfo(FileInfo);
}

static NTSTATUS Overwrite(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext, UINT32 FileAttributes, BOOLEAN ReplaceFileAttributes, UINT64 AllocationSize,
    FSP_FSCTL_FILE_INFO* FileInfo)
{
    return STATUS_NOT_IMPLEMENTED;
}

static VOID Cleanup(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext, PWSTR FileName, ULONG Flags)
{
}

static VOID Close(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext)
{
    free(FileContext);
}

static NTSTATUS Read(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext, PVOID Buffer, UINT64 Offset, ULONG Length,
    PULONG PBytesTransferred)
{
    return STATUS_SUCCESS;

    // TODO

    OVERLAPPED Overlapped = { 0 };

    Overlapped.Offset = (DWORD)Offset;
    Overlapped.OffsetHigh = (DWORD)(Offset >> 32);

    return STATUS_SUCCESS;
}

static NTSTATUS Write(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext, PVOID Buffer, UINT64 Offset, ULONG Length,
    BOOLEAN WriteToEndOfFile, BOOLEAN ConstrainedIo,
    PULONG PBytesTransferred, FSP_FSCTL_FILE_INFO* FileInfo)
{
    return STATUS_NOT_IMPLEMENTED;
}

NTSTATUS Flush(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext,
    FSP_FSCTL_FILE_INFO* FileInfo)
{
    return STATUS_SUCCESS;
}

static NTSTATUS GetFileInfo(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext,
    FSP_FSCTL_FILE_INFO* FileInfo)
{
    return ReadFileInfo(FileInfo);
}

static NTSTATUS SetBasicInfo(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext, UINT32 FileAttributes,
    UINT64 CreationTime, UINT64 LastAccessTime, UINT64 LastWriteTime, UINT64 ChangeTime,
    FSP_FSCTL_FILE_INFO* FileInfo)
{
    return ReadFileInfo(FileInfo);
}

static NTSTATUS SetFileSize(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext, UINT64 NewSize, BOOLEAN SetAllocationSize,
    FSP_FSCTL_FILE_INFO* FileInfo)
{
    return ReadFileInfo(FileInfo);
}

static NTSTATUS CanDelete(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext, PWSTR FileName)
{
    return STATUS_SUCCESS;
}

static NTSTATUS Rename(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext,
    PWSTR FileName, PWSTR NewFileName, BOOLEAN ReplaceIfExists)
{
    return STATUS_NOT_IMPLEMENTED;
}

static NTSTATUS GetSecurity(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext,
    PSECURITY_DESCRIPTOR SecurityDescriptor, SIZE_T* PSecurityDescriptorSize)
{
    if (PSecurityDescriptorSize)
        *PSecurityDescriptorSize = 0;

    return STATUS_SUCCESS;
}

static NTSTATUS SetSecurity(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext,
    SECURITY_INFORMATION SecurityInformation, PSECURITY_DESCRIPTOR ModificationDescriptor)
{
    return STATUS_SUCCESS;
}

static NTSTATUS ReadDirInfo(FSP_FSCTL_DIR_INFO* DirInfo)
{
    static const WCHAR filenameCharset[] = L"abcdefghijklmnopqrstuvwxyz0123456789";
    static std::uniform_int_distribution<size_t> filenameCharDist(0, wcslen(filenameCharset) - 1);
    static std::uniform_int_distribution<ULONG> filenameLengthDist(1, 259);

    std::wstring filename;
    const ULONG filenameLength = filenameLengthDist(s_rng);
    for (size_t i = 0; i < filenameLength; ++i)
        filename += filenameCharset[filenameCharDist(s_rng)];

    memset(DirInfo, 0, sizeof(*DirInfo));
    DirInfo->Size = (UINT16)(FIELD_OFFSET(FSP_FSCTL_DIR_INFO, FileNameBuf) + (filenameLength + 1) * sizeof(WCHAR));
    DirInfo->NextOffset = 0; // Not used anymore

    const NTSTATUS FileInfoStatus = ReadFileInfo(&DirInfo->FileInfo);
    if (!NT_SUCCESS(FileInfoStatus))
        return FileInfoStatus;

    memcpy(DirInfo->FileNameBuf, filename.c_str(), filenameLength * sizeof(WCHAR));
    DirInfo->FileNameBuf[filenameLength] = L'\0';

    return STATUS_SUCCESS;
}

static NTSTATUS ReadDirectory(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext, PWSTR Pattern, PWSTR Marker,
    PVOID Buffer, ULONG BufferLength, PULONG PBytesTransferred)
{
    PTFS* Ptfs = (PTFS*)FileSystem->UserContext;
    union
    {
        UINT8 B[FIELD_OFFSET(FSP_FSCTL_DIR_INFO, FileNameBuf) + MAX_PATH * sizeof(WCHAR)];
        FSP_FSCTL_DIR_INFO D;
    } DirInfoBuf;
    FSP_FSCTL_DIR_INFO* DirInfo = &DirInfoBuf.D;

    *PBytesTransferred = 0;

    static std::uniform_int_distribution<size_t> fileCountDis(0, 1000);

    const size_t fileCount = fileCountDis(s_rng);
    for (size_t i = 0; i < fileCount; ++i)
    {
        const NTSTATUS DirInfoStatus = ReadDirInfo(DirInfo);
        if (!NT_SUCCESS(DirInfoStatus))
            return DirInfoStatus;

        if (!FspFileSystemAddDirInfo(DirInfo, Buffer, BufferLength, PBytesTransferred))
        {
            // Buffer full, stop adding more files
            return STATUS_SUCCESS;
        }
    }

    // End-of-listing marker
    FspFileSystemAddDirInfo(nullptr, Buffer, BufferLength, PBytesTransferred);

    return STATUS_SUCCESS;
}

static FSP_FILE_SYSTEM_INTERFACE PtfsInterface =
{
    GetVolumeInfo,
    SetVolumeLabel_,
    GetSecurityByName,
    Create,
    Open,
    Overwrite,
    Cleanup,
    Close,
    Read,
    Write,
    Flush,
    GetFileInfo,
    SetBasicInfo,
    SetFileSize,
    CanDelete,
    Rename,
    GetSecurity,
    SetSecurity,
    ReadDirectory,
};


/** SERVICE **/

static VOID PtfsDelete(PTFS* Ptfs);

static NTSTATUS PtfsCreate(PWSTR MountPoint, PTFS** PPtfs)
{
    FSP_FSCTL_VOLUME_PARAMS volParams;
    PTFS* Ptfs = 0;
    NTSTATUS Result;

    *PPtfs = 0;

    /* from now on we must goto exit on failure */

    Ptfs = (PTFS*)malloc(sizeof * Ptfs);
    if (0 == Ptfs)
    {
        Result = STATUS_INSUFFICIENT_RESOURCES;
        goto exit;
    }
    memset(Ptfs, 0, sizeof * Ptfs);

    memset(&volParams, 0, sizeof volParams);
    volParams.SectorSize = 512;
    volParams.SectorsPerAllocationUnit = 1;
    volParams.MaxComponentLength = 255;
    volParams.FileInfoTimeout = 1000;
    volParams.CaseSensitiveSearch = 1;
    volParams.CasePreservedNames = 1;
    volParams.UnicodeOnDisk = 1;

    {
        WCHAR buffer[MAX_PATH];
        wcscpy_s(buffer, volParams.Prefix[0]
            ? L"" FSP_FSCTL_NET_DEVICE_NAME
            : L"" FSP_FSCTL_DISK_DEVICE_NAME);
        Result = FspFileSystemCreate(
            buffer,
            &volParams,
            &PtfsInterface,
            &Ptfs->FileSystem);
        if (!NT_SUCCESS(Result))
            goto exit;
        Ptfs->FileSystem->UserContext = Ptfs;
    }

    Result = FspFileSystemSetMountPoint(Ptfs->FileSystem, MountPoint);
    if (!NT_SUCCESS(Result))
        goto exit;

    Result = STATUS_SUCCESS;

exit:
    if (NT_SUCCESS(Result))
        *PPtfs = Ptfs;
    else if (0 != Ptfs)
        PtfsDelete(Ptfs);

    return Result;
}

static VOID PtfsDelete(PTFS* Ptfs)
{
    if (0 != Ptfs->FileSystem)
        FspFileSystemDelete(Ptfs->FileSystem);

    free(Ptfs);
}

static ULONG wcstol_deflt(wchar_t* w, ULONG deflt)
{
    wchar_t* endp;
    ULONG ul = wcstol(w, &endp, 0);
    return L'\0' != w[0] && L'\0' == *endp ? ul : deflt;
}

static NTSTATUS SvcStart(FSP_SERVICE* Service, ULONG argc, PWSTR* argv)
{
#define argtos(v)                       if (arge > ++argp) v = *argp; else goto usage
#define argtol(v)                       if (arge > ++argp) v = wcstol_deflt(*argp, v); else goto usage

    PTFS* Ptfs = 0;
    NTSTATUS Result;

    WCHAR mountPoint[] = L"M:";
    Result = PtfsCreate(mountPoint, &Ptfs);
    if (!NT_SUCCESS(Result))
    {
        WCHAR str[] = L"cannot create file system";
        fail(str);
        goto exit;
    }

    Result = FspFileSystemStartDispatcher(Ptfs->FileSystem, 0);
    if (!NT_SUCCESS(Result))
    {
        WCHAR str[] = L"cannot start file system";
        fail(str);
        goto exit;
    }

    Service->UserContext = Ptfs;
    Result = STATUS_SUCCESS;

exit:
    if (!NT_SUCCESS(Result) && 0 != Ptfs)
        PtfsDelete(Ptfs);

    return Result;
}

static NTSTATUS SvcStop(FSP_SERVICE* Service)
{
    PTFS* Ptfs = (PTFS*)Service->UserContext;

    FspFileSystemStopDispatcher(Ptfs->FileSystem);
    PtfsDelete(Ptfs);

    return STATUS_SUCCESS;
}

int wmain(int argc, wchar_t** argv)
{
    WCHAR str[] = L"" PROGNAME;
    return FspServiceRun(str, SvcStart, SvcStop, 0);
}
