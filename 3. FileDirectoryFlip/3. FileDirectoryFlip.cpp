#include <windows.h>
#include <winfsp/winfsp.h>
#include <wchar.h>
#include <iostream>

#define ARRAY_LEN(x) (sizeof(x) / sizeof((x)[0]))

#define MAX_FILENAME 256

static WCHAR volumeLabel[] = L"LimeFS";

typedef struct {
    PCWSTR Name;
    bool dir;
    UINT64 Size;
    const char* Data;
    std::time_t lastDirChangeTime;
} MOCK_FILE;

typedef struct {
    const MOCK_FILE* File;
    bool IsDirectory;
} MOCK_CONTEXT;

static const char file1Data[] = "Hey there!";
static const char file2Data[] = "Second file here";
static const char file3Data[] = "It's all fake files! :)";
static MOCK_FILE mockFiles[] = {
    { L"file1.txt", false, sizeof(file1Data), file1Data },
    { L"file2.txt", false, sizeof(file2Data), file2Data },
    { L"file3.txt", false, sizeof(file3Data), file3Data }
};

static MOCK_FILE* FindMockFile(PCWSTR FileName)
{
    if (FileName == NULL || *FileName == L'\0')
        return NULL;

    // Find the last backslash in the path
    PCWSTR BaseName = wcsrchr(FileName, L'\\');
    if (BaseName != NULL)
        BaseName++; // Move past the backslash
    else
        BaseName = FileName; // No backslash found, use whole string

    for (size_t i = 0; i < _countof(mockFiles); ++i)
    {
        if (_wcsicmp(BaseName, mockFiles[i].Name) == 0)
            return &mockFiles[i];
    }

    return NULL;
}

static ULONGLONG FileTimeNow()
{
    FILETIME ft;
    SYSTEMTIME st;
    GetSystemTime(&st); // Get current UTC time
    SystemTimeToFileTime(&st, &ft);
    return *(ULONGLONG*)&ft;
}


static NTSTATUS GetVolumeInfo(FSP_FILE_SYSTEM* FileSystem,
    FSP_FSCTL_VOLUME_INFO* VolumeInfo)
{
    VolumeInfo->TotalSize = 1024ULL * 1024 * 1024;        // 1 GB
    VolumeInfo->FreeSize = 512ULL * 1024 * 1024;          // 512 MB

    VolumeInfo->VolumeLabelLength = (USHORT)(wcslen(volumeLabel) * sizeof(WCHAR));
    memcpy(VolumeInfo->VolumeLabel, volumeLabel, VolumeInfo->VolumeLabelLength);

    return STATUS_SUCCESS;
}

static NTSTATUS SetVolumeLabel_(FSP_FILE_SYSTEM* FileSystem,
    PWSTR VolumeLabel,
    FSP_FSCTL_VOLUME_INFO* VolumeInfo)
{
    return STATUS_INVALID_DEVICE_REQUEST;
}

static NTSTATUS GetSecurity(FSP_FILE_SYSTEM* fs,
    PVOID ctx, PSECURITY_DESCRIPTOR sd, SIZE_T* psize)
{
    *psize = 0;
    return STATUS_SUCCESS;
}

static NTSTATUS GetSecurityByName(FSP_FILE_SYSTEM* fs,
    PWSTR FileName, PUINT32 Attrs, PSECURITY_DESCRIPTOR sd, SIZE_T* psize)
{
    *psize = 0;
    if (wcscmp(FileName, L"") == 0 || wcscmp(FileName, L"\\") == 0)
    {
        *Attrs = FILE_ATTRIBUTE_DIRECTORY;
    }
    else
    {
        const MOCK_FILE* file = FindMockFile(FileName);
        if (!file)
            return STATUS_OBJECT_NAME_NOT_FOUND;

        *Attrs = file->dir ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS SetSecurity(FSP_FILE_SYSTEM* fs,
    PVOID ctx, SECURITY_INFORMATION info, PSECURITY_DESCRIPTOR sd)
{
    return STATUS_SUCCESS;
}

static NTSTATUS Open(FSP_FILE_SYSTEM* fs,
    PWSTR FileName, UINT32 CreateOptions, UINT32 GrantedAccess,
    PVOID* PFileContext, FSP_FSCTL_FILE_INFO* FileInfo)
{
    ZeroMemory(FileInfo, sizeof(*FileInfo));

    if (wcscmp(FileName, L"") == 0 || wcscmp(FileName, L"\\") == 0)
    {
        // Root directory
        FileInfo->FileAttributes = FILE_ATTRIBUTE_DIRECTORY;
        FileInfo->FileSize = 0;
        FileInfo->AllocationSize = 0;

        MOCK_CONTEXT* ctx = (MOCK_CONTEXT*)malloc(sizeof(MOCK_CONTEXT));
        if (!ctx)
            return STATUS_INSUFFICIENT_RESOURCES;
        ctx->File = nullptr;
        ctx->IsDirectory = true;
        *PFileContext = ctx;

        return STATUS_SUCCESS;
    }

    MOCK_FILE* file = FindMockFile(FileName);
    if (!file)
        return STATUS_OBJECT_NAME_NOT_FOUND;

    const std::time_t timeNow = std::time(nullptr);
    if (timeNow != file->lastDirChangeTime)
    {
        file->dir = !file->dir;
        file->lastDirChangeTime = timeNow;
    }

    FileInfo->FileAttributes = file->dir ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
    FileInfo->FileSize = file->Size;
    FileInfo->AllocationSize = (FileInfo->FileSize + 4096 - 1) / 4096 * 4096;

    const ULONGLONG now = FileTimeNow();
    FileInfo->CreationTime = now;
    FileInfo->LastAccessTime = now;
    FileInfo->LastWriteTime = now;
    FileInfo->ChangeTime = now;

    MOCK_CONTEXT* ctx = (MOCK_CONTEXT*)malloc(sizeof(MOCK_CONTEXT));
    if (!ctx)
        return STATUS_INSUFFICIENT_RESOURCES;
    ctx->File = file;
    ctx->IsDirectory = file->dir;
    *PFileContext = ctx;

    return STATUS_SUCCESS;
}

static NTSTATUS Create(FSP_FILE_SYSTEM* fs,
    PWSTR FileName, UINT32 CreateOptions, UINT32 GrantedAccess,
    UINT32 FileAttributes, PSECURITY_DESCRIPTOR sd, UINT64 AllocationSize,
    PVOID* ctx, FSP_FSCTL_FILE_INFO* info)
{
    return Open(fs, FileName, CreateOptions, GrantedAccess, ctx, info);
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
}

static NTSTATUS Read(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext, PVOID Buffer, UINT64 Offset, ULONG Length,
    PULONG PBytesTransferred)
{
    const MOCK_CONTEXT* context = (const MOCK_CONTEXT*)FileContext;
    const MOCK_FILE* file = context->File;

    if (Offset >= file->Size)
    {
        *PBytesTransferred = 0;
        return STATUS_SUCCESS; // EOF
    }

    // Calculate bytes to read (don't read past file size)
    ULONG bytesToRead = (ULONG)((file->Size - Offset) < Length ? (file->Size - Offset) : Length);

    memcpy(Buffer, file->Data + Offset, bytesToRead);

    *PBytesTransferred = bytesToRead;

    return STATUS_SUCCESS;
}

static NTSTATUS Write(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext, PVOID Buffer, UINT64 Offset, ULONG Length,
    BOOLEAN WriteToEndOfFile, BOOLEAN ConstrainedIo,
    PULONG PBytesTransferred, FSP_FSCTL_FILE_INFO* FileInfo)
{
    return STATUS_NOT_IMPLEMENTED;
}

static NTSTATUS Flush(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext,
    FSP_FSCTL_FILE_INFO* FileInfo)
{
    return STATUS_SUCCESS;
}

static NTSTATUS GetFileInfo(FSP_FILE_SYSTEM* fs, PVOID ctx, FSP_FSCTL_FILE_INFO* info)
{
    if (!ctx || !info)
        return STATUS_INVALID_PARAMETER;

    ZeroMemory(info, sizeof(*info));

    const MOCK_CONTEXT* context = (const MOCK_CONTEXT*)ctx;

    if (context->IsDirectory)
    {
        info->FileAttributes = FILE_ATTRIBUTE_DIRECTORY;
        info->FileSize = 0;
        info->AllocationSize = 0;
    }
    else
    {
        const MOCK_FILE* file = context->File;
        if (!file)
            return STATUS_INVALID_PARAMETER;

        info->FileAttributes = file->dir ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
        info->FileSize = file->Size;
        info->AllocationSize = (file->Size + 4096 - 1) / 4096 * 4096;

        const ULONGLONG now = FileTimeNow();
        info->CreationTime = now;
        info->LastAccessTime = now;
        info->LastWriteTime = now;
        info->ChangeTime = now;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS SetBasicInfo(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext, UINT32 FileAttributes,
    UINT64 CreationTime, UINT64 LastAccessTime, UINT64 LastWriteTime, UINT64 ChangeTime,
    FSP_FSCTL_FILE_INFO* FileInfo)
{
    return STATUS_SUCCESS;
}
static NTSTATUS SetFileSize(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext, UINT64 NewSize, BOOLEAN SetAllocationSize,
    FSP_FSCTL_FILE_INFO* FileInfo)
{
    return STATUS_SUCCESS;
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

static NTSTATUS AddDirectoryEntry(
    PVOID Buffer,
    ULONG Length,
    PULONG PBytesTransferred,
    PCWSTR Name,
    ULONG FileAttributes,
    UINT64 FileSize)
{
    if (!Buffer || !PBytesTransferred || !Name)
        return STATUS_INVALID_PARAMETER;

    const size_t nameLen = wcslen(Name);
    if (nameLen > MAX_PATH - 1)
        return STATUS_INVALID_PARAMETER;

    union
    {
        UINT8 B[FIELD_OFFSET(FSP_FSCTL_DIR_INFO, FileNameBuf) + MAX_PATH * sizeof(WCHAR)];
        FSP_FSCTL_DIR_INFO D;
    } dirInfoBuf;
    FSP_FSCTL_DIR_INFO* dirInfo = &dirInfoBuf.D;
    ZeroMemory(dirInfo, sizeof(dirInfoBuf));

    dirInfo->Size = (UINT16)(FIELD_OFFSET(FSP_FSCTL_DIR_INFO, FileNameBuf) + (nameLen + 1) * sizeof(WCHAR));
    dirInfo->FileInfo.FileAttributes = FileAttributes;
    dirInfo->FileInfo.FileSize = FileSize;
    dirInfo->FileInfo.AllocationSize = (FileSize + 4096 - 1) / 4096 * 4096;
    dirInfo->FileInfo.IndexNumber = 0;
    dirInfo->FileInfo.HardLinks = 0;
    dirInfo->NextOffset = 0; // Not used anymore

    const ULONGLONG now = FileTimeNow();
    dirInfo->FileInfo.CreationTime = now;
    dirInfo->FileInfo.LastAccessTime = now;
    dirInfo->FileInfo.LastWriteTime = now;
    dirInfo->FileInfo.ChangeTime = now;

    memcpy(dirInfo->FileNameBuf, Name, nameLen * sizeof(WCHAR));
    dirInfo->FileNameBuf[nameLen] = L'\0';

    const BOOLEAN ok = FspFileSystemAddDirInfo(dirInfo, Buffer, Length, PBytesTransferred);

    return ok ? STATUS_SUCCESS : STATUS_BUFFER_OVERFLOW;
}

static NTSTATUS ReadDirectory(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext, PWSTR Pattern, PWSTR Marker,
    PVOID Buffer, ULONG Length, PULONG PBytesTransferred)
{
    *PBytesTransferred = 0;
    BOOLEAN pastMarker = (Marker == NULL || *Marker == L'\0');

    // "." and ".."
    if (pastMarker || wcscmp(Marker, L".") == 0)
    {
        const NTSTATUS status = AddDirectoryEntry(Buffer, Length, PBytesTransferred,
            L".", FILE_ATTRIBUTE_DIRECTORY, 0);
        if (!NT_SUCCESS(status))
            return status;
        pastMarker = TRUE;
    }

    if (pastMarker || wcscmp(Marker, L"..") == 0)
    {
        const NTSTATUS status = AddDirectoryEntry(Buffer, Length, PBytesTransferred,
            L"..", FILE_ATTRIBUTE_DIRECTORY, 0);
        if (!NT_SUCCESS(status))
            return status;
        pastMarker = TRUE;
    }

    // Mock files
    for (size_t i = 0; i < ARRAY_LEN(mockFiles); i++)
    {
        if (!pastMarker)
        {
            if (wcscmp(Marker, mockFiles[i].Name) == 0)
                pastMarker = TRUE;
            continue;
        }

        const NTSTATUS status = AddDirectoryEntry(Buffer, Length, PBytesTransferred,
            mockFiles[i].Name, mockFiles[i].dir ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL, mockFiles[i].Size);
        if (!NT_SUCCESS(status))
            return status;
        pastMarker = TRUE;
    }

    return STATUS_SUCCESS;
}

static FSP_FILE_SYSTEM_INTERFACE FSInterface = {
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


static NTSTATUS SvcStart(FSP_SERVICE* Service, ULONG argc, PWSTR* argv)
{
    FSP_FILE_SYSTEM* fs;
    FSP_FSCTL_VOLUME_PARAMS volParams = { 0 };
    NTSTATUS status;

    volParams.SectorSize = 512;
    volParams.SectorsPerAllocationUnit = 1;
    volParams.MaxComponentLength = 255;
    volParams.FileInfoTimeout = 1000;
    volParams.CaseSensitiveSearch = 1;
    volParams.CasePreservedNames = 1;
    volParams.UnicodeOnDisk = 1;

    WCHAR buffer[MAX_PATH];
    wcscpy_s(buffer, volParams.Prefix[0]
        ? L"" FSP_FSCTL_NET_DEVICE_NAME
        : L"" FSP_FSCTL_DISK_DEVICE_NAME);
    status = FspFileSystemCreate(buffer, &volParams, &FSInterface, &fs);
    if (!NT_SUCCESS(status))
    {
        wprintf(L"FspFileSystemCreate failed: 0x%x\n", status);
        return 1;
    }

    WCHAR mountPoint[] = L"M:";
    status = FspFileSystemSetMountPoint(fs, mountPoint);
    if (!NT_SUCCESS(status))
    {
        wprintf(L"SetMountPoint failed: 0x%x\n", status);
        return 1;
    }

    status = FspFileSystemStartDispatcher(fs, 0);
    if (!NT_SUCCESS(status))
    {
        wprintf(L"StartDispatcher failed: 0x%x\n", status);
        return 1;
    }

    Service->UserContext = fs;
    return status;
}

static NTSTATUS SvcStop(FSP_SERVICE* Service)
{
    FspFileSystemStopDispatcher((FSP_FILE_SYSTEM*)Service->UserContext);
    FspFileSystemDelete((FSP_FILE_SYSTEM*)Service->UserContext);
    return STATUS_SUCCESS;
}

int wmain(int argc, WCHAR* argv[])
{
    return FspServiceRun(volumeLabel, SvcStart, SvcStop, 0);
}