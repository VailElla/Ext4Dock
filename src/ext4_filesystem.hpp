// Ext4Dock — Mount ext4 partitions and images on Windows
// Copyright (C) 2026 Mateus Cruz
// Copyright (C) 2026 VailElla / Ext4Dock contributors
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, see <https://www.gnu.org/licenses/>.

#pragma once

#include <windows.h>
#include <sddl.h>
#include <winfsp/winfsp.h>

extern "C" {
#include <ext4.h>
#include <ext4_blockdev.h>
#include <ext4_inode.h>
#include <ext4_misc.h>
#include <ext4_super.h>
}

#include <string>
#include <mutex>
#include <unordered_set>

// Ext4Dock-specific mount failures. These distinguish a filesystem that
// needs Linux recovery from a filesystem whose features are only safe to
// expose read-only through the bundled lwext4 engine.
constexpr NTSTATUS EXT4W_STATUS_RECOVERY_REQUIRED =
    static_cast<NTSTATUS>(0xC0E40001u);
constexpr NTSTATUS EXT4W_STATUS_UNSUPPORTED_RW_FEATURE =
    static_cast<NTSTATUS>(0xC0E40002u);

// Context stored per open file/directory handle.
struct Ext4FileContext {
    std::wstring path;
    bool is_directory = false;
    bool closed = false;
    bool wrote = false;
    PVOID dir_buffer = nullptr;
};

class Ext4FileSystem {
public:
    Ext4FileSystem();
    ~Ext4FileSystem();

    NTSTATUS Mount(struct ext4_blockdev* bdev, const wchar_t* mount_point,
                   bool read_only, char instance_id = 'A');
    bool Unmount();

private:
    static NTSTATUS NTAPI OnGetVolumeInfo(FSP_FILE_SYSTEM* FileSystem,
        FSP_FSCTL_VOLUME_INFO* VolumeInfo);

    static NTSTATUS NTAPI OnGetSecurityByName(FSP_FILE_SYSTEM* FileSystem,
        PWSTR FileName, PUINT32 PFileAttributes,
        PSECURITY_DESCRIPTOR SecurityDescriptor,
        SIZE_T* PSecurityDescriptorSize);

    static NTSTATUS NTAPI OnGetSecurity(FSP_FILE_SYSTEM* FileSystem,
        PVOID FileContext,
        PSECURITY_DESCRIPTOR SecurityDescriptor,
        SIZE_T* PSecurityDescriptorSize);

    static NTSTATUS NTAPI OnCreate(FSP_FILE_SYSTEM* FileSystem,
        PWSTR FileName, UINT32 CreateOptions, UINT32 GrantedAccess,
        UINT32 FileAttributes, PSECURITY_DESCRIPTOR SecurityDescriptor,
        UINT64 AllocationSize,
        PVOID* PFileContext, FSP_FSCTL_FILE_INFO* FileInfo);

    static NTSTATUS NTAPI OnOpen(FSP_FILE_SYSTEM* FileSystem,
        PWSTR FileName, UINT32 CreateOptions, UINT32 GrantedAccess,
        PVOID* PFileContext, FSP_FSCTL_FILE_INFO* FileInfo);

    static NTSTATUS NTAPI OnOverwrite(FSP_FILE_SYSTEM* FileSystem,
        PVOID FileContext, UINT32 FileAttributes, BOOLEAN ReplaceFileAttributes,
        UINT64 AllocationSize, FSP_FSCTL_FILE_INFO* FileInfo);

    static VOID NTAPI OnClose(FSP_FILE_SYSTEM* FileSystem, PVOID FileContext);

    static NTSTATUS NTAPI OnRead(FSP_FILE_SYSTEM* FileSystem,
        PVOID FileContext, PVOID Buffer, UINT64 Offset, ULONG Length,
        PULONG PBytesTransferred);

    static NTSTATUS NTAPI OnReadDirectory(FSP_FILE_SYSTEM* FileSystem,
        PVOID FileContext, PWSTR Pattern, PWSTR Marker,
        PVOID Buffer, ULONG Length, PULONG PBytesTransferred);

    static NTSTATUS NTAPI OnGetFileInfo(FSP_FILE_SYSTEM* FileSystem,
        PVOID FileContext, FSP_FSCTL_FILE_INFO* FileInfo);

    static NTSTATUS NTAPI OnWrite(FSP_FILE_SYSTEM* FileSystem,
        PVOID FileContext, PVOID Buffer, UINT64 Offset, ULONG Length,
        BOOLEAN WriteToEndOfFile, BOOLEAN ConstrainedIo,
        PULONG PBytesTransferred, FSP_FSCTL_FILE_INFO* FileInfo);

    static NTSTATUS NTAPI OnSetBasicInfo(FSP_FILE_SYSTEM* FileSystem,
        PVOID FileContext, UINT32 FileAttributes,
        UINT64 CreationTime, UINT64 LastAccessTime, UINT64 LastWriteTime,
        UINT64 ChangeTime, FSP_FSCTL_FILE_INFO* FileInfo);

    static NTSTATUS NTAPI OnSetFileSize(FSP_FILE_SYSTEM* FileSystem,
        PVOID FileContext, UINT64 NewSize, BOOLEAN SetAllocationSize,
        FSP_FSCTL_FILE_INFO* FileInfo);

    static NTSTATUS NTAPI OnCanDelete(FSP_FILE_SYSTEM* FileSystem,
        PVOID FileContext, PWSTR FileName);

    static NTSTATUS NTAPI OnRename(FSP_FILE_SYSTEM* FileSystem,
        PVOID FileContext, PWSTR FileName, PWSTR NewFileName,
        BOOLEAN ReplaceIfExists);

    static NTSTATUS NTAPI OnFlush(FSP_FILE_SYSTEM* FileSystem,
        PVOID FileContext, FSP_FSCTL_FILE_INFO* FileInfo);

    static VOID NTAPI OnCleanup(FSP_FILE_SYSTEM* FileSystem,
        PVOID FileContext, PWSTR FileName, ULONG Flags);

    // Helpers
    static Ext4FileSystem* GetSelf(FSP_FILE_SYSTEM* FileSystem);
    static void FillFileInfoFromInode(struct ext4_sblock* sb, uint32_t ino,
                                      struct ext4_inode* inode,
                                      const char* basename,
                                      FSP_FSCTL_FILE_INFO* FileInfo);
    NTSTATUS FillFileInfo(const char* path, FSP_FSCTL_FILE_INFO* FileInfo,
                          uint32_t* out_mode = nullptr);
    NTSTATUS BuildSecurityDescriptor(const std::string& path,
                                     uint32_t mode,
                                     bool is_directory,
                                     PSECURITY_DESCRIPTOR SecurityDescriptor,
                                     SIZE_T* PSecurityDescriptorSize);
    static NTSTATUS ErrnoToNtStatus(int rc);
    static std::string WideToUtf8(const wchar_t* wide);
    std::string ToExt4Path(const wchar_t* win_path);

    FSP_FILE_SYSTEM* fs_ = nullptr;
    FSP_FILE_SYSTEM_INTERFACE iface_ = {};
    struct ext4_blockdev* bdev_ = nullptr;
    bool read_only_ = true;
    PTP_TIMER journal_timer_ = nullptr;
    bool drain_pending_ = false;
    static void CALLBACK DrainJournal(PTP_CALLBACK_INSTANCE, PVOID context, PTP_TIMER);
    std::unordered_set<Ext4FileContext*> valid_contexts_;

    std::string device_name_;
    std::string mount_point_;

    // lwext4 uses global internal state, so ALL instances share one mutex
    // to guarantee strict mutual exclusion across WinFsp dispatcher threads.
    static std::mutex& global_ext4_mutex();
};
