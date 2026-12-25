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

#include "ext4_filesystem.hpp"
#include "debug_log.hpp"

#include <cstdio>
#include <cstring>
#include <cerrno>
#include <algorithm>
#include <string>
#include <vector>
#include <sddl.h>

extern "C" {
#include <ext4_errno.h>
}

namespace {

constexpr uint64_t WINDOWS_TO_UNIX_EPOCH_TICKS = 116444736000000000ULL;

uint32_t current_unix_time()
{
    FILETIME file_time = {};
    GetSystemTimeAsFileTime(&file_time);

    uint64_t ticks = (static_cast<uint64_t>(file_time.dwHighDateTime) << 32) |
                     file_time.dwLowDateTime;
    if (ticks <= WINDOWS_TO_UNIX_EPOCH_TICKS)
        return 0;

    uint64_t seconds =
        (ticks - WINDOWS_TO_UNIX_EPOCH_TICKS) / 10000000ULL;
    return static_cast<uint32_t>(
        seconds > 0xFFFFFFFFULL ? 0xFFFFFFFFULL : seconds);
}

std::string parent_path_for(const std::string& path,
                            const std::string& mount_point)
{
    if (path == mount_point)
        return mount_point;

    size_t separator = path.find_last_of('/');
    if (separator == std::string::npos || separator < mount_point.size())
        return mount_point;

    return path.substr(0, separator);
}

bool apply_created_metadata(const std::string& path,
                            const std::string& mount_point,
                            bool is_directory,
                            uint32_t* out_ino,
                            struct ext4_inode* out_inode)
{
    std::string parent = parent_path_for(path, mount_point);
    uint32_t parent_ino = 0;
    struct ext4_inode parent_inode;
    struct ext4_sblock* sb = nullptr;
    if (ext4_get_sblock(mount_point.c_str(), &sb) != EOK || !sb)
        return false;

    int parent_rc = ext4_raw_inode_fill(parent.c_str(), &parent_ino, &parent_inode);
    if (parent_rc != EOK) {
        dbg("Metadata(create): parent='%s' lookup failed rc=%d",
            parent.c_str(), parent_rc);
        return false;
    }

    uint32_t parent_uid = ext4_inode_get_uid(&parent_inode);
    uint32_t parent_gid = ext4_inode_get_gid(&parent_inode);
    uint32_t parent_mode = ext4_inode_get_mode(sb, &parent_inode);

    uint32_t child_mode = is_directory
        ? (parent_mode & 0777u)
        : (parent_mode & 0666u);
    if (is_directory && (parent_mode & 02000u))
        child_mode |= 02000u;

    uint32_t now = current_unix_time();
    struct ext4_inode_meta meta = {};
    meta.mask = EXT4_META_UID_GID | EXT4_META_MODE |
                EXT4_META_ATIME | EXT4_META_MTIME |
                EXT4_META_CTIME | EXT4_META_CRTIME;
    meta.uid = parent_uid;
    meta.gid = parent_gid;
    meta.mode = child_mode;
    meta.atime = now;
    meta.mtime = now;
    meta.ctime = now;
    meta.crtime = now;

    int rc = ext4_meta_set(path.c_str(), &meta, out_ino, out_inode);
    dbg("Metadata(create): '%s' parent='%s' uid=%u gid=%u mode=0%04o rc=%d",
        path.c_str(), parent.c_str(), parent_uid, parent_gid, child_mode, rc);
    return rc == EOK;
}

int set_modified_timestamps(const char* path,
                            uint32_t* out_ino = nullptr,
                            struct ext4_inode* out_inode = nullptr)
{
    uint32_t now = current_unix_time();
    struct ext4_inode_meta meta = {};
    meta.mask = EXT4_META_MTIME | EXT4_META_CTIME;
    meta.mtime = now;
    meta.ctime = now;
    int rc = ext4_meta_set(path, &meta, out_ino, out_inode);
    dbg("Timestamps(modify): '%s' now=%u rc=%d", path, now, rc);
    return rc;
}

} // namespace

std::mutex& Ext4FileSystem::global_ext4_mutex()
{
    static std::mutex mtx;
    return mtx;
}

NTSTATUS Ext4FileSystem::ErrnoToNtStatus(int rc)
{
    switch (rc) {
    case EOK:       return STATUS_SUCCESS;
    case ENOENT:    return STATUS_OBJECT_NAME_NOT_FOUND;
    case EEXIST:    return STATUS_OBJECT_NAME_COLLISION;
    case ENOTDIR:   return STATUS_NOT_A_DIRECTORY;
    case EISDIR:    return STATUS_FILE_IS_A_DIRECTORY;
    case ENOTEMPTY: return STATUS_DIRECTORY_NOT_EMPTY;
    case ENOSPC:    return STATUS_DISK_FULL;
    case EROFS:     return STATUS_MEDIA_WRITE_PROTECTED;
    case EACCES:
    case EPERM:     return STATUS_ACCESS_DENIED;
    case EINVAL:    return STATUS_INVALID_PARAMETER;
    case ENOMEM:    return STATUS_INSUFFICIENT_RESOURCES;
    default:        return STATUS_UNSUCCESSFUL;
    }
}

std::string Ext4FileSystem::WideToUtf8(const wchar_t* wide)
{
    if (!wide || !*wide)
        return "";

    int len = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 0)
        return "";

    std::string result(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, result.data(), len, nullptr, nullptr);
    return result;
}

std::string Ext4FileSystem::ToExt4Path(const wchar_t* win_path)
{
    std::string path = WideToUtf8(win_path);

    std::replace(path.begin(), path.end(), '\\', '/');

    if (path.empty() || path[0] != '/')
        path = "/" + path;

    // Strip trailing slashes except for root
    while (path.size() > 1 && path.back() == '/')
        path.pop_back();

    if (path == "/")
        return mount_point_;

    if (path[0] == '/')
        path = path.substr(1);
    return mount_point_ + path;
}

Ext4FileSystem* Ext4FileSystem::GetSelf(FSP_FILE_SYSTEM* FileSystem)
{
    return static_cast<Ext4FileSystem*>(FileSystem->UserContext);
}

Ext4FileSystem::Ext4FileSystem()
{
    std::memset(&iface_, 0, sizeof(iface_));

    iface_.GetVolumeInfo = &Ext4FileSystem::OnGetVolumeInfo;
    iface_.GetSecurityByName = &Ext4FileSystem::OnGetSecurityByName;
    iface_.GetSecurity = &Ext4FileSystem::OnGetSecurity;
    iface_.Create = &Ext4FileSystem::OnCreate;
    iface_.Open = &Ext4FileSystem::OnOpen;
    iface_.Overwrite = &Ext4FileSystem::OnOverwrite;
    iface_.Close = &Ext4FileSystem::OnClose;
    iface_.Read = &Ext4FileSystem::OnRead;
    iface_.Write = &Ext4FileSystem::OnWrite;
    iface_.ReadDirectory = &Ext4FileSystem::OnReadDirectory;
    iface_.GetFileInfo = &Ext4FileSystem::OnGetFileInfo;
    iface_.SetBasicInfo = &Ext4FileSystem::OnSetBasicInfo;
    iface_.SetFileSize = &Ext4FileSystem::OnSetFileSize;
    iface_.CanDelete = &Ext4FileSystem::OnCanDelete;
    iface_.Rename = &Ext4FileSystem::OnRename;
    iface_.Flush = &Ext4FileSystem::OnFlush;
    iface_.Cleanup = &Ext4FileSystem::OnCleanup;
}

Ext4FileSystem::~Ext4FileSystem()
{
    Unmount();
}

NTSTATUS Ext4FileSystem::Mount(struct ext4_blockdev* bdev, const wchar_t* mount_point,
                               bool read_only, char instance_id, FlushFn flush_fn)
{
    std::unique_lock<std::mutex> lock(Ext4FileSystem::global_ext4_mutex());

    bdev_ = bdev;
    flush_fn_ = flush_fn;
    read_only_ = read_only;

    device_name_ = std::string("ext4dev_") + instance_id;
    mount_point_ = std::string("/mnt_") + instance_id + "/";

    dbg("Mount: read_only=%d device=%s lwext4_mount=%s",
        (int)read_only, device_name_.c_str(), mount_point_.c_str());

    int rc = ext4_device_register(bdev_, device_name_.c_str());
    if (rc != EOK) {
        dbg("Mount: ext4_device_register failed rc=%d", rc);
        bdev_ = nullptr;
        flush_fn_ = nullptr;
        return STATUS_UNSUCCESSFUL;
    }

    // Probe read-write requests with a logical read-only mount first.
    if (!read_only) {
        dbg("Mount: probing superblock read-only before read-write mount");
        rc = ext4_mount(device_name_.c_str(), mount_point_.c_str(), true);
        if (rc != EOK) {
            dbg("Mount: read-only probe mount failed rc=%d", rc);
            ext4_device_unregister(device_name_.c_str());
            bdev_ = nullptr;
            flush_fn_ = nullptr;
            return STATUS_UNSUCCESSFUL;
        }

        struct ext4_sblock* sb = nullptr;
        rc = ext4_get_sblock(mount_point_.c_str(), &sb);
        if (rc != EOK || !sb) {
            dbg("Mount: superblock probe failed rc=%d", rc);
            ext4_umount(mount_point_.c_str());
            ext4_device_unregister(device_name_.c_str());
            bdev_ = nullptr;
            flush_fn_ = nullptr;
            return STATUS_UNSUCCESSFUL;
        }

        uint32_t last_orphan = ext4_get32(sb, last_orphan);
        uint32_t ro_features = ext4_get32(sb, features_read_only);
        uint16_t state = ext4_get16(sb, state);
        bool orphan_recovery_required =
            last_orphan != 0 ||
            (state & EXT4_SUPERBLOCK_STATE_ORPHAN_FS) != 0;

        dbg("Mount: probe last_orphan=%u ro_features=0x%08X state=0x%04X",
            last_orphan, ro_features, state);

        if (!orphan_recovery_required &&
            (ro_features & EXT4_FRO_COM_ORPHAN_PRESENT) != 0) {
            bool orphan_file_empty = false;
            int orphan_rc = ext4_orphan_file_check_empty(
                mount_point_.c_str(), &orphan_file_empty);
            dbg("Mount: orphan-file validation rc=%d empty=%d",
                orphan_rc, (int)orphan_file_empty);

            if (orphan_rc != EOK || !orphan_file_empty) {
                orphan_recovery_required = true;
            } else {
                ro_features &= ~EXT4_FRO_COM_ORPHAN_PRESENT;
                ext4_set32(sb, features_read_only, ro_features);
                int clear_rc = ext4_sb_write(bdev_, sb);
                if (clear_rc != EOK) {
                    dbg("Mount: failed to clear verified-empty ORPHAN_PRESENT rc=%d",
                        clear_rc);
                    ext4_umount(mount_point_.c_str());
                    ext4_device_unregister(device_name_.c_str());
                    bdev_ = nullptr;
                    flush_fn_ = nullptr;
                    return STATUS_UNSUCCESSFUL;
                }
                dbg("Mount: verified orphan file is empty; cleared stale ORPHAN_PRESENT");
            }
        }

        uint32_t unsupported_ro = ro_features & ~CONFIG_SUPPORTED_FRO_COM;

        int probe_umount_rc = ext4_umount(mount_point_.c_str());
        if (probe_umount_rc != EOK) {
            dbg("Mount: read-only probe unmount failed rc=%d", probe_umount_rc);
            ext4_device_unregister(device_name_.c_str());
            bdev_ = nullptr;
            flush_fn_ = nullptr;
            return STATUS_UNSUCCESSFUL;
        }

        if (orphan_recovery_required) {
            dbg("Mount: refusing read-write mount: Linux orphan recovery is required");
            ext4_device_unregister(device_name_.c_str());
            bdev_ = nullptr;
            flush_fn_ = nullptr;
            return EXT4W_STATUS_ORPHAN_RECOVERY_REQUIRED;
        }

        if (unsupported_ro != 0) {
            dbg("Mount: refusing read-write mount: unsupported RO features 0x%08X",
                unsupported_ro);
            ext4_device_unregister(device_name_.c_str());
            bdev_ = nullptr;
            flush_fn_ = nullptr;
            return EXT4W_STATUS_UNSUPPORTED_RW_FEATURE;
        }
    }

    rc = ext4_mount(device_name_.c_str(), mount_point_.c_str(), read_only);
    if (rc != EOK) {
        dbg("Mount: ext4_mount failed rc=%d", rc);
        ext4_device_unregister(device_name_.c_str());
        bdev_ = nullptr;
        flush_fn_ = nullptr;
        return STATUS_UNSUCCESSFUL;
    }

    rc = ext4_recover(mount_point_.c_str());
    if (rc != EOK && rc != ENOTSUP)
        dbg("Mount: ext4_recover failed rc=%d (non-fatal)", rc);

    if (!read_only) {
        rc = ext4_journal_start(mount_point_.c_str());
        if (rc != EOK)
            dbg("Mount: ext4_journal_start failed rc=%d (non-fatal)", rc);
        rc = ext4_cache_write_back(mount_point_.c_str(), true);
        if (rc != EOK)
            dbg("Mount: ext4_cache_write_back(true) failed rc=%d", rc);
    }

    FSP_FSCTL_VOLUME_PARAMS volume_params;
    std::memset(&volume_params, 0, sizeof(volume_params));
    volume_params.Version = sizeof(FSP_FSCTL_VOLUME_PARAMS);
    volume_params.SectorSize = 512;
    volume_params.SectorsPerAllocationUnit = 8;  // 4KB allocation unit
    volume_params.MaxComponentLength = 255;
    volume_params.FileInfoTimeout = 1000;
    volume_params.CaseSensitiveSearch = TRUE;
    volume_params.CasePreservedNames = TRUE;
    volume_params.UnicodeOnDisk = TRUE;
    volume_params.PersistentAcls = TRUE;
    volume_params.ReadOnlyVolume = read_only ? TRUE : FALSE;
    volume_params.UmFileContextIsUserContext2 = 1;
    wcscpy_s(volume_params.FileSystemName,
             sizeof(volume_params.FileSystemName) / sizeof(WCHAR), L"ext4");

    NTSTATUS status = FspFileSystemCreate(
        const_cast<PWSTR>(L"" FSP_FSCTL_DISK_DEVICE_NAME),
        &volume_params,
        &iface_,
        &fs_);

    if (!NT_SUCCESS(status)) {
        dbg("Mount: FspFileSystemCreate failed status=0x%08lX", status);
        if (!read_only_) {
            ext4_cache_write_back(mount_point_.c_str(), false);
            ext4_journal_stop(mount_point_.c_str());
        }
        ext4_umount(mount_point_.c_str());
        ext4_device_unregister(device_name_.c_str());
        bdev_ = nullptr;
        flush_fn_ = nullptr;
        return status;
    }

    fs_->UserContext = this;

    status = FspFileSystemSetMountPoint(fs_, const_cast<PWSTR>(mount_point));
    if (!NT_SUCCESS(status)) {
        dbg("Mount: FspFileSystemSetMountPoint failed status=0x%08lX", status);
        FspFileSystemDelete(fs_);
        fs_ = nullptr;
        if (!read_only_) {
            ext4_cache_write_back(mount_point_.c_str(), false);
            ext4_journal_stop(mount_point_.c_str());
        }
        ext4_umount(mount_point_.c_str());
        ext4_device_unregister(device_name_.c_str());
        bdev_ = nullptr;
        flush_fn_ = nullptr;
        return status;
    }

    // Release mutex before starting dispatcher so incoming callbacks can run.
    lock.unlock();

    // lwext4 serializes on global_ext4_mutex(), so 2 dispatcher threads avoid
    // 16-thread SRWLOCK spin contention while still avoiding reentrancy stalls.
    status = FspFileSystemStartDispatcher(fs_, 2);
    if (!NT_SUCCESS(status)) {
        dbg("Mount: FspFileSystemStartDispatcher failed status=0x%08lX", status);
        FspFileSystemDelete(fs_);
        fs_ = nullptr;
        std::lock_guard<std::mutex> relock(Ext4FileSystem::global_ext4_mutex());
        if (!read_only_) {
            ext4_cache_write_back(mount_point_.c_str(), false);
            ext4_journal_stop(mount_point_.c_str());
        }
        ext4_umount(mount_point_.c_str());
        ext4_device_unregister(device_name_.c_str());
        bdev_ = nullptr;
        flush_fn_ = nullptr;
        return status;
    }

    dbg("Mount: FspFileSystemStartDispatcher OK");
    return STATUS_SUCCESS;
}

void Ext4FileSystem::Unmount()
{
    // Stop WinFsp dispatcher BEFORE acquiring global_ext4_mutex() so any
    // in-flight callback can finish cleanly without deadlocking.
    if (fs_) {
        FspFileSystemStopDispatcher(fs_);
        FspFileSystemDelete(fs_);
        fs_ = nullptr;
    }

    std::lock_guard<std::mutex> lock(Ext4FileSystem::global_ext4_mutex());

    for (auto* ctx : valid_contexts_) {
        FspFileSystemDeleteDirectoryBuffer(&ctx->dir_buffer);
        delete ctx;
    }
    valid_contexts_.clear();

    if (bdev_) {
        if (!read_only_) {
            ext4_cache_write_back(mount_point_.c_str(), false);
            int rc = ext4_journal_stop(mount_point_.c_str());
            dbg("Unmount: ext4_journal_stop rc=%d", rc);
        }

        ext4_cache_flush(mount_point_.c_str());
        ext4_umount(mount_point_.c_str());
        ext4_device_unregister(device_name_.c_str());

        if (!read_only_ && flush_fn_)
            flush_fn_(bdev_);

        bdev_ = nullptr;
        flush_fn_ = nullptr;
    }
}

// --- Metadata & Security Helpers ---

void Ext4FileSystem::FillFileInfoFromInode(struct ext4_sblock* sb,
                                           uint32_t ino,
                                           struct ext4_inode* inode,
                                           const char* basename,
                                           FSP_FSCTL_FILE_INFO* FileInfo)
{
    std::memset(FileInfo, 0, sizeof(*FileInfo));

    uint32_t mode = ext4_inode_get_mode(sb, inode);
    bool is_directory = ext4_inode_is_type(sb, inode, EXT4_INODE_MODE_DIRECTORY);

    if (is_directory) {
        FileInfo->FileAttributes = FILE_ATTRIBUTE_DIRECTORY;
        FileInfo->FileSize = 0;
        FileInfo->AllocationSize = 0;
    } else {
        FileInfo->FileAttributes = FILE_ATTRIBUTE_NORMAL;
        FileInfo->FileSize = ext4_inode_get_size(sb, inode);
        FileInfo->AllocationSize =
            (FileInfo->FileSize + 4095ULL) & ~4095ULL;
    }

    if (!(mode & 0200u) && !is_directory)
        FileInfo->FileAttributes |= FILE_ATTRIBUTE_READONLY;

    if (basename && basename[0] == '.' &&
        !(basename[1] == '\0' || (basename[1] == '.' && basename[2] == '\0'))) {
        FileInfo->FileAttributes |= FILE_ATTRIBUTE_HIDDEN;
    }

    uint32_t atime = ext4_inode_get_access_time(inode);
    uint32_t mtime = ext4_inode_get_modif_time(inode);
    uint32_t ctime = ext4_inode_get_change_inode_time(inode);
    uint32_t crtime = 0;
    if (ext4_get16(sb, inode_size) > EXT4_GOOD_OLD_INODE_SIZE)
        crtime = ext4_inode_get_crtime(inode);
    if (crtime == 0)
        crtime = ctime;

    FileInfo->CreationTime   = static_cast<uint64_t>(crtime) * 10000000ULL + WINDOWS_TO_UNIX_EPOCH_TICKS;
    FileInfo->LastAccessTime = static_cast<uint64_t>(atime)  * 10000000ULL + WINDOWS_TO_UNIX_EPOCH_TICKS;
    FileInfo->LastWriteTime  = static_cast<uint64_t>(mtime)  * 10000000ULL + WINDOWS_TO_UNIX_EPOCH_TICKS;
    FileInfo->ChangeTime     = static_cast<uint64_t>(ctime)  * 10000000ULL + WINDOWS_TO_UNIX_EPOCH_TICKS;
    FileInfo->IndexNumber    = ino;
    uint16_t links = ext4_inode_get_links_cnt(inode);
    FileInfo->HardLinks      = links ? links : 1;
    FileInfo->ReparseTag     = 0;
}

NTSTATUS Ext4FileSystem::FillFileInfo(const char* path,
                                      FSP_FSCTL_FILE_INFO* FileInfo,
                                      uint32_t* out_mode)
{
    struct ext4_sblock* sb = nullptr;
    if (ext4_get_sblock(mount_point_.c_str(), &sb) != EOK || !sb)
        return STATUS_UNSUCCESSFUL;

    uint32_t ino = 0;
    struct ext4_inode raw_inode;
    int rc = ext4_raw_inode_fill(path, &ino, &raw_inode);
    if (rc != EOK)
        return ErrnoToNtStatus(rc);

    const char* slash = strrchr(path, '/');
    const char* basename = slash ? (slash + 1) : path;
    FillFileInfoFromInode(sb, ino, &raw_inode, basename, FileInfo);

    if (out_mode)
        *out_mode = ext4_inode_get_mode(sb, &raw_inode);

    return STATUS_SUCCESS;
}

NTSTATUS Ext4FileSystem::BuildSecurityDescriptor(const std::string& path,
                                                 uint32_t mode,
                                                 bool is_directory,
                                                 PSECURITY_DESCRIPTOR SecurityDescriptor,
                                                 SIZE_T* PSecurityDescriptorSize)
{
    if (!PSecurityDescriptorSize)
        return STATUS_SUCCESS;

    DWORD owner_mask = 0;
    if (mode & 0400u) owner_mask |= 0x00120089;  // FILE_GENERIC_READ
    if (mode & 0200u) owner_mask |= 0x00120116;  // FILE_GENERIC_WRITE
    if (mode & 0100u) owner_mask |= 0x001200A0;  // FILE_GENERIC_EXECUTE

    if (!read_only_ && path != mount_point_) {
        std::string parent_path = parent_path_for(path, mount_point_);
        uint32_t parent_mode = 0;
        if (ext4_mode_get(parent_path.c_str(), &parent_mode) == EOK &&
            (parent_mode & 0300u) == 0300u) {
            owner_mask |= DELETE;
        }
    }

    if (!read_only_ && is_directory && (mode & 0300u) == 0300u)
        owner_mask |= FILE_DELETE_CHILD;

    if (owner_mask == 0)
        owner_mask = 0x00120089;

    DWORD other_mask = owner_mask;

    wchar_t sddl[256];
    swprintf(sddl, 256,
        L"O:WDG:WDD:P(A;;0x%08lx;;;BA)(A;;0x%08lx;;;WD)",
        owner_mask, other_mask);

    PSECURITY_DESCRIPTOR sd = nullptr;
    ULONG sd_size = 0;

    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            sddl, SDDL_REVISION_1, &sd, &sd_size)) {
        ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"O:WDG:WDD:P(A;;0x001f01ff;;;WD)", SDDL_REVISION_1,
            &sd, &sd_size);
    }

    if (*PSecurityDescriptorSize < sd_size) {
        *PSecurityDescriptorSize = sd_size;
        LocalFree(sd);
        return STATUS_BUFFER_OVERFLOW;
    }

    *PSecurityDescriptorSize = sd_size;
    if (SecurityDescriptor)
        std::memcpy(SecurityDescriptor, sd, sd_size);

    LocalFree(sd);
    return STATUS_SUCCESS;
}

// --- WinFsp Callbacks ---

NTSTATUS NTAPI Ext4FileSystem::OnGetVolumeInfo(FSP_FILE_SYSTEM* FileSystem,
    FSP_FSCTL_VOLUME_INFO* VolumeInfo)
{
    auto* self = GetSelf(FileSystem);
    std::lock_guard<std::mutex> lock(Ext4FileSystem::global_ext4_mutex());

    struct ext4_mount_stats stats;
    std::memset(&stats, 0, sizeof(stats));

    int rc = ext4_mount_point_stats(self->mount_point_.c_str(), &stats);
    if (rc != EOK)
        return STATUS_UNSUCCESSFUL;

    VolumeInfo->TotalSize = stats.blocks_count * stats.block_size;
    VolumeInfo->FreeSize = stats.free_blocks_count * stats.block_size;

    char label[17] = {};
    std::memcpy(label, stats.volume_name, 16);
    label[16] = '\0';

    wchar_t wlabel[64] = {};
    if (label[0] != '\0')
        MultiByteToWideChar(CP_UTF8, 0, label, -1, wlabel, 64);
    else
        wcscpy_s(wlabel, L"Ext4 Volume");

    wcscpy_s(VolumeInfo->VolumeLabel,
             sizeof(VolumeInfo->VolumeLabel) / sizeof(WCHAR), wlabel);
    VolumeInfo->VolumeLabelLength =
        static_cast<UINT16>(wcslen(VolumeInfo->VolumeLabel) * sizeof(WCHAR));

    return STATUS_SUCCESS;
}

NTSTATUS NTAPI Ext4FileSystem::OnGetSecurityByName(FSP_FILE_SYSTEM* FileSystem,
    PWSTR FileName, PUINT32 PFileAttributes,
    PSECURITY_DESCRIPTOR SecurityDescriptor,
    SIZE_T* PSecurityDescriptorSize)
{
    auto* self = GetSelf(FileSystem);
    std::lock_guard<std::mutex> lock(Ext4FileSystem::global_ext4_mutex());

    std::string path = self->ToExt4Path(FileName);
    FSP_FSCTL_FILE_INFO file_info;
    uint32_t mode = 0;

    NTSTATUS status = self->FillFileInfo(path.c_str(), &file_info, &mode);
    if (!NT_SUCCESS(status))
        return status;

    if (PFileAttributes)
        *PFileAttributes = file_info.FileAttributes;

    bool is_dir = (file_info.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    return self->BuildSecurityDescriptor(
        path, mode, is_dir, SecurityDescriptor, PSecurityDescriptorSize);
}

NTSTATUS NTAPI Ext4FileSystem::OnGetSecurity(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext,
    PSECURITY_DESCRIPTOR SecurityDescriptor,
    SIZE_T* PSecurityDescriptorSize)
{
    auto* self = GetSelf(FileSystem);
    std::lock_guard<std::mutex> lock(Ext4FileSystem::global_ext4_mutex());

    auto* ctx = static_cast<Ext4FileContext*>(FileContext);
    if (!ctx)
        return STATUS_INVALID_HANDLE;

    std::string path = self->ToExt4Path(ctx->path.c_str());
    FSP_FSCTL_FILE_INFO file_info;
    uint32_t mode = 0;

    NTSTATUS status = self->FillFileInfo(path.c_str(), &file_info, &mode);
    if (!NT_SUCCESS(status))
        return status;

    bool is_dir = (file_info.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    return self->BuildSecurityDescriptor(
        path, mode, is_dir, SecurityDescriptor, PSecurityDescriptorSize);
}

NTSTATUS NTAPI Ext4FileSystem::OnCreate(FSP_FILE_SYSTEM* FileSystem,
    PWSTR FileName, UINT32 CreateOptions, UINT32 GrantedAccess,
    UINT32 FileAttributes, PSECURITY_DESCRIPTOR SecurityDescriptor,
    UINT64 AllocationSize,
    PVOID* PFileContext, FSP_FSCTL_FILE_INFO* FileInfo)
{
    auto* self = GetSelf(FileSystem);
    std::lock_guard<std::mutex> lock(Ext4FileSystem::global_ext4_mutex());

    if (self->read_only_)
        return STATUS_MEDIA_WRITE_PROTECTED;

    std::string path = self->ToExt4Path(FileName);
    bool is_directory = (CreateOptions & FILE_DIRECTORY_FILE) != 0;
    dbg("Create: '%s' is_dir=%d", path.c_str(), (int)is_directory);

    if (is_directory) {
        int rc = ext4_dir_mk(path.c_str());
        if (rc != EOK)
            return ErrnoToNtStatus(rc);
    } else {
        ext4_file f;
        std::memset(&f, 0, sizeof(f));
        int rc = ext4_fopen(&f, path.c_str(), "wb");
        if (rc != EOK)
            return ErrnoToNtStatus(rc);
        ext4_fclose(&f);
    }

    uint32_t created_ino = 0;
    struct ext4_inode created_inode;
    if (!apply_created_metadata(path, self->mount_point_, is_directory,
                                &created_ino, &created_inode)) {
        dbg("Create: failed to apply inherited metadata, rolling back '%s'",
            path.c_str());
        if (is_directory)
            ext4_dir_rm(path.c_str());
        else
            ext4_fremove(path.c_str());
        return STATUS_UNSUCCESSFUL;
    }

    struct ext4_sblock* sb = nullptr;
    if (ext4_get_sblock(self->mount_point_.c_str(), &sb) == EOK && sb) {
        const char* slash = strrchr(path.c_str(), '/');
        const char* basename = slash ? (slash + 1) : path.c_str();
        FillFileInfoFromInode(sb, created_ino, &created_inode, basename, FileInfo);
    } else {
        NTSTATUS status = self->FillFileInfo(path.c_str(), FileInfo);
        if (!NT_SUCCESS(status))
            return status;
    }

    auto* ctx = new Ext4FileContext{};
    ctx->path.assign(FileName);
    ctx->is_directory = is_directory;

    *PFileContext = ctx;
    self->valid_contexts_.insert(ctx);

    return STATUS_SUCCESS;
}

NTSTATUS NTAPI Ext4FileSystem::OnOverwrite(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext, UINT32 FileAttributes, BOOLEAN ReplaceFileAttributes,
    UINT64 AllocationSize, FSP_FSCTL_FILE_INFO* FileInfo)
{
    auto* self = GetSelf(FileSystem);
    std::lock_guard<std::mutex> lock(Ext4FileSystem::global_ext4_mutex());

    if (self->read_only_)
        return STATUS_MEDIA_WRITE_PROTECTED;

    auto* ctx = static_cast<Ext4FileContext*>(FileContext);
    if (!ctx || ctx->is_directory)
        return STATUS_INVALID_DEVICE_REQUEST;

    std::string path = self->ToExt4Path(ctx->path.c_str());
    dbg("Overwrite: '%s'", path.c_str());

    ext4_file f;
    std::memset(&f, 0, sizeof(f));
    int rc = ext4_fopen(&f, path.c_str(), "wb");
    if (rc != EOK)
        return ErrnoToNtStatus(rc);
    ext4_fclose(&f);

    uint32_t ino = 0;
    struct ext4_inode raw_inode;
    if (set_modified_timestamps(path.c_str(), &ino, &raw_inode) == EOK) {
        struct ext4_sblock* sb = nullptr;
        if (ext4_get_sblock(self->mount_point_.c_str(), &sb) == EOK && sb) {
            const char* slash = strrchr(path.c_str(), '/');
            const char* basename = slash ? (slash + 1) : path.c_str();
            FillFileInfoFromInode(sb, ino, &raw_inode, basename, FileInfo);
            return STATUS_SUCCESS;
        }
    }

    return self->FillFileInfo(path.c_str(), FileInfo);
}

NTSTATUS NTAPI Ext4FileSystem::OnOpen(FSP_FILE_SYSTEM* FileSystem,
    PWSTR FileName, UINT32 CreateOptions, UINT32 GrantedAccess,
    PVOID* PFileContext, FSP_FSCTL_FILE_INFO* FileInfo)
{
    auto* self = GetSelf(FileSystem);
    std::lock_guard<std::mutex> lock(Ext4FileSystem::global_ext4_mutex());

    std::string path = self->ToExt4Path(FileName);
    dbg("Open: '%s'", path.c_str());

    NTSTATUS status = self->FillFileInfo(path.c_str(), FileInfo);
    if (!NT_SUCCESS(status))
        return status;

    bool is_dir = (FileInfo->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if ((CreateOptions & FILE_DIRECTORY_FILE) && !is_dir)
        return STATUS_NOT_A_DIRECTORY;
    if ((CreateOptions & FILE_NON_DIRECTORY_FILE) && is_dir)
        return STATUS_FILE_IS_A_DIRECTORY;

    auto* ctx = new Ext4FileContext{};
    ctx->path.assign(FileName);
    ctx->is_directory = is_dir;

    *PFileContext = ctx;
    self->valid_contexts_.insert(ctx);

    return STATUS_SUCCESS;
}

VOID NTAPI Ext4FileSystem::OnClose(FSP_FILE_SYSTEM* FileSystem, PVOID FileContext)
{
    auto* self = GetSelf(FileSystem);
    std::lock_guard<std::mutex> lock(Ext4FileSystem::global_ext4_mutex());

    auto* ctx = static_cast<Ext4FileContext*>(FileContext);
    if (!ctx)
        return;

    if (self->valid_contexts_.erase(ctx) == 0) {
        dbg("Close: skipping unknown/double-close ctx=%p", (void*)ctx);
        return;
    }

    FspFileSystemDeleteDirectoryBuffer(&ctx->dir_buffer);
    delete ctx;
}

NTSTATUS NTAPI Ext4FileSystem::OnRead(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext, PVOID Buffer, UINT64 Offset, ULONG Length,
    PULONG PBytesTransferred)
{
    auto* self = GetSelf(FileSystem);
    std::lock_guard<std::mutex> lock(Ext4FileSystem::global_ext4_mutex());

    auto* ctx = static_cast<Ext4FileContext*>(FileContext);
    if (!ctx || ctx->is_directory)
        return STATUS_INVALID_DEVICE_REQUEST;

    *PBytesTransferred = 0;
    if (Length == 0)
        return STATUS_SUCCESS;

    std::string path = self->ToExt4Path(ctx->path.c_str());

    ext4_file f;
    std::memset(&f, 0, sizeof(f));
    int rc = ext4_fopen(&f, path.c_str(), "rb");
    if (rc != EOK)
        return ErrnoToNtStatus(rc);

    uint64_t file_size = ext4_fsize(&f);
    if (Offset >= file_size) {
        ext4_fclose(&f);
        return STATUS_END_OF_FILE;
    }

    rc = ext4_fseek(&f, static_cast<int64_t>(Offset), SEEK_SET);
    if (rc != EOK) {
        ext4_fclose(&f);
        return ErrnoToNtStatus(rc);
    }

    size_t bytes_read = 0;
    rc = ext4_fread(&f, Buffer, Length, &bytes_read);
    ext4_fclose(&f);

    if (rc != EOK && rc != ENODATA)
        return ErrnoToNtStatus(rc);

    *PBytesTransferred = static_cast<ULONG>(bytes_read);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI Ext4FileSystem::OnWrite(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext, PVOID Buffer, UINT64 Offset, ULONG Length,
    BOOLEAN WriteToEndOfFile, BOOLEAN ConstrainedIo,
    PULONG PBytesTransferred, FSP_FSCTL_FILE_INFO* FileInfo)
{
    auto* self = GetSelf(FileSystem);
    std::lock_guard<std::mutex> lock(Ext4FileSystem::global_ext4_mutex());

    if (self->read_only_)
        return STATUS_MEDIA_WRITE_PROTECTED;

    auto* ctx = static_cast<Ext4FileContext*>(FileContext);
    if (!ctx || ctx->is_directory)
        return STATUS_INVALID_DEVICE_REQUEST;

    std::string path = self->ToExt4Path(ctx->path.c_str());
    *PBytesTransferred = 0;

    if (Length == 0)
        return self->FillFileInfo(path.c_str(), FileInfo);

    ext4_file f;
    std::memset(&f, 0, sizeof(f));
    int rc = ext4_fopen(&f, path.c_str(), "r+b");
    if (rc != EOK) {
        dbg("Write: fopen failed '%s' rc=%d", path.c_str(), rc);
        return ErrnoToNtStatus(rc);
    }

    uint64_t file_size = ext4_fsize(&f);
    uint64_t write_offset = WriteToEndOfFile ? file_size : Offset;
    ULONG write_length = Length;

    if (ConstrainedIo) {
        if (write_offset >= file_size) {
            ext4_fclose(&f);
            *PBytesTransferred = 0;
            return self->FillFileInfo(path.c_str(), FileInfo);
        }
        if (write_offset + write_length > file_size)
            write_length = static_cast<ULONG>(file_size - write_offset);
    } else if (write_offset > file_size) {
        // Windows permits writing past current EOF without an explicit SetEndOfFile.
        rc = ext4_ftruncate(&f, write_offset);
        if (rc != EOK) {
            dbg("Write: sparse grow to %llu failed rc=%d", write_offset, rc);
            ext4_fclose(&f);
            return ErrnoToNtStatus(rc);
        }
    }

    rc = ext4_fseek(&f, static_cast<int64_t>(write_offset), SEEK_SET);
    if (rc != EOK) {
        dbg("Write: fseek failed rc=%d file_size=%llu offset=%llu",
            rc, file_size, write_offset);
        ext4_fclose(&f);
        return ErrnoToNtStatus(rc);
    }

    size_t bytes_written = 0;
    rc = ext4_fwrite(&f, Buffer, write_length, &bytes_written);
    ext4_fclose(&f);

    if (rc != EOK || bytes_written != write_length) {
        dbg("Write: fwrite failed rc=%d requested=%lu written=%zu",
            rc, write_length, bytes_written);
        return rc != EOK ? ErrnoToNtStatus(rc) : STATUS_DISK_FULL;
    }

    *PBytesTransferred = static_cast<ULONG>(bytes_written);
    uint32_t ino = 0;
    struct ext4_inode raw_inode;
    if (set_modified_timestamps(path.c_str(), &ino, &raw_inode) == EOK) {
        struct ext4_sblock* sb = nullptr;
        if (ext4_get_sblock(self->mount_point_.c_str(), &sb) == EOK && sb) {
            const char* slash = strrchr(path.c_str(), '/');
            const char* basename = slash ? (slash + 1) : path.c_str();
            FillFileInfoFromInode(sb, ino, &raw_inode, basename, FileInfo);
            return STATUS_SUCCESS;
        }
    }

    return self->FillFileInfo(path.c_str(), FileInfo);
}

NTSTATUS NTAPI Ext4FileSystem::OnReadDirectory(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext, PWSTR Pattern, PWSTR Marker,
    PVOID Buffer, ULONG Length, PULONG PBytesTransferred)
{
    auto* self = GetSelf(FileSystem);
    auto* ctx = static_cast<Ext4FileContext*>(FileContext);
    if (!ctx || !ctx->is_directory)
        return STATUS_INVALID_DEVICE_REQUEST;

    NTSTATUS dir_buf_result = STATUS_SUCCESS;
    if (FspFileSystemAcquireDirectoryBuffer(&ctx->dir_buffer,
                                            nullptr == Marker,
                                            &dir_buf_result)) {
        {
            std::lock_guard<std::mutex> lock(Ext4FileSystem::global_ext4_mutex());
            std::string dir_path = self->ToExt4Path(ctx->path.c_str());

            struct ext4_sblock* sb = nullptr;
            ext4_dir d;
            std::memset(&d, 0, sizeof(d));

            if (ext4_get_sblock(self->mount_point_.c_str(), &sb) != EOK || !sb) {
                dir_buf_result = STATUS_UNSUCCESSFUL;
            } else {
                int rc = ext4_dir_open(&d, dir_path.c_str());
                if (rc != EOK) {
                    dir_buf_result = ErrnoToNtStatus(rc);
                } else {
                    const ext4_direntry* entry;
                    union {
                        UINT8 bytes[sizeof(FSP_FSCTL_DIR_INFO) + 256 * sizeof(WCHAR)];
                        FSP_FSCTL_DIR_INFO info;
                    } dir_info_buf;

                    while ((entry = ext4_dir_entry_next(&d)) != nullptr) {
                        if (entry->name_length == 1 && entry->name[0] == '.')
                            continue;
                        if (entry->name_length == 2 && entry->name[0] == '.' &&
                            entry->name[1] == '.')
                            continue;

                        size_t name_len = std::min<size_t>(entry->name_length, 255);
                        char name_buf[256] = {};
                        std::memcpy(name_buf, entry->name, name_len);
                        name_buf[name_len] = '\0';

                        wchar_t wide_name[256] = {};
                        int wlen = MultiByteToWideChar(
                            CP_UTF8, 0, name_buf, -1, wide_name, 256);
                        if (wlen <= 1)
                            continue;

                        FSP_FSCTL_FILE_INFO file_info;
                        std::memset(&file_info, 0, sizeof(file_info));

                        struct ext4_inode raw_inode;
                        if (ext4_raw_inode_fill_by_ino(
                                self->mount_point_.c_str(),
                                entry->inode, &raw_inode) == EOK) {
                            FillFileInfoFromInode(
                                sb, entry->inode, &raw_inode, name_buf, &file_info);
                        } else {
                            std::string entry_path = dir_path;
                            if (!entry_path.empty() && entry_path.back() != '/')
                                entry_path += '/';
                            entry_path += name_buf;
                            self->FillFileInfo(entry_path.c_str(), &file_info);
                        }

                        std::memset(&dir_info_buf, 0, sizeof(dir_info_buf));
                        size_t wchars = static_cast<size_t>(wlen - 1);
                        dir_info_buf.info.Size = static_cast<UINT16>(
                            offsetof(FSP_FSCTL_DIR_INFO, FileNameBuf) +
                            wchars * sizeof(WCHAR));
                        dir_info_buf.info.FileInfo = file_info;
                        std::memcpy(dir_info_buf.info.FileNameBuf,
                                    wide_name, wchars * sizeof(WCHAR));

                        if (!FspFileSystemFillDirectoryBuffer(
                                &ctx->dir_buffer, &dir_info_buf.info,
                                &dir_buf_result)) {
                            break;
                        }
                    }

                    ext4_dir_close(&d);
                }
            }
        }
        FspFileSystemReleaseDirectoryBuffer(&ctx->dir_buffer);
    }

    if (!NT_SUCCESS(dir_buf_result))
        return dir_buf_result;

    FspFileSystemReadDirectoryBuffer(&ctx->dir_buffer, Marker,
                                     Buffer, Length, PBytesTransferred);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI Ext4FileSystem::OnGetFileInfo(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext, FSP_FSCTL_FILE_INFO* FileInfo)
{
    auto* self = GetSelf(FileSystem);
    std::lock_guard<std::mutex> lock(Ext4FileSystem::global_ext4_mutex());

    auto* ctx = static_cast<Ext4FileContext*>(FileContext);
    if (!ctx)
        return STATUS_INVALID_HANDLE;

    std::string path = self->ToExt4Path(ctx->path.c_str());
    return self->FillFileInfo(path.c_str(), FileInfo);
}

NTSTATUS NTAPI Ext4FileSystem::OnSetBasicInfo(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext, UINT32 FileAttributes,
    UINT64 CreationTime, UINT64 LastAccessTime, UINT64 LastWriteTime,
    UINT64 ChangeTime, FSP_FSCTL_FILE_INFO* FileInfo)
{
    auto* self = GetSelf(FileSystem);
    std::lock_guard<std::mutex> lock(Ext4FileSystem::global_ext4_mutex());

    auto* ctx = static_cast<Ext4FileContext*>(FileContext);
    if (!ctx)
        return STATUS_INVALID_HANDLE;

    std::string path = self->ToExt4Path(ctx->path.c_str());
    if (self->read_only_)
        return self->FillFileInfo(path.c_str(), FileInfo);

    auto filetime_to_unix = [](UINT64 ft) -> uint32_t {
        if (ft <= WINDOWS_TO_UNIX_EPOCH_TICKS)
            return 0;
        uint64_t secs = (ft - WINDOWS_TO_UNIX_EPOCH_TICKS) / 10000000ULL;
        return static_cast<uint32_t>(secs > 0xFFFFFFFFULL ? 0xFFFFFFFFULL : secs);
    };

    struct ext4_inode_meta meta = {};
    if (LastAccessTime != 0 && LastAccessTime != static_cast<UINT64>(-1)) {
        meta.mask |= EXT4_META_ATIME;
        meta.atime = filetime_to_unix(LastAccessTime);
    }
    if (LastWriteTime != 0 && LastWriteTime != static_cast<UINT64>(-1)) {
        meta.mask |= EXT4_META_MTIME;
        meta.mtime = filetime_to_unix(LastWriteTime);
    }
    if (CreationTime != 0 && CreationTime != static_cast<UINT64>(-1)) {
        meta.mask |= EXT4_META_CRTIME;
        meta.crtime = filetime_to_unix(CreationTime);
    }
    if (ChangeTime != 0 && ChangeTime != static_cast<UINT64>(-1)) {
        meta.mask |= EXT4_META_CTIME;
        meta.ctime = filetime_to_unix(ChangeTime);
    }

    if (meta.mask != 0) {
        uint32_t ino = 0;
        struct ext4_inode raw_inode;
        if (ext4_meta_set(path.c_str(), &meta, &ino, &raw_inode) == EOK) {
            struct ext4_sblock* sb = nullptr;
            if (ext4_get_sblock(self->mount_point_.c_str(), &sb) == EOK && sb) {
                const char* slash = strrchr(path.c_str(), '/');
                const char* basename = slash ? (slash + 1) : path.c_str();
                FillFileInfoFromInode(sb, ino, &raw_inode, basename, FileInfo);
                return STATUS_SUCCESS;
            }
        }
    }

    return self->FillFileInfo(path.c_str(), FileInfo);
}

NTSTATUS NTAPI Ext4FileSystem::OnSetFileSize(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext, UINT64 NewSize, BOOLEAN SetAllocationSize,
    FSP_FSCTL_FILE_INFO* FileInfo)
{
    auto* self = GetSelf(FileSystem);
    std::lock_guard<std::mutex> lock(Ext4FileSystem::global_ext4_mutex());

    if (self->read_only_)
        return STATUS_MEDIA_WRITE_PROTECTED;

    auto* ctx = static_cast<Ext4FileContext*>(FileContext);
    if (!ctx || ctx->is_directory)
        return STATUS_INVALID_DEVICE_REQUEST;

    std::string path = self->ToExt4Path(ctx->path.c_str());
    if (SetAllocationSize)
        return self->FillFileInfo(path.c_str(), FileInfo);

    ext4_file f;
    std::memset(&f, 0, sizeof(f));
    int rc = ext4_fopen(&f, path.c_str(), "r+b");
    if (rc != EOK)
        return ErrnoToNtStatus(rc);

    rc = ext4_ftruncate(&f, NewSize);
    ext4_fclose(&f);

    if (rc != EOK)
        return ErrnoToNtStatus(rc);

    uint32_t ino = 0;
    struct ext4_inode raw_inode;
    if (set_modified_timestamps(path.c_str(), &ino, &raw_inode) == EOK) {
        struct ext4_sblock* sb = nullptr;
        if (ext4_get_sblock(self->mount_point_.c_str(), &sb) == EOK && sb) {
            const char* slash = strrchr(path.c_str(), '/');
            const char* basename = slash ? (slash + 1) : path.c_str();
            FillFileInfoFromInode(sb, ino, &raw_inode, basename, FileInfo);
            return STATUS_SUCCESS;
        }
    }

    return self->FillFileInfo(path.c_str(), FileInfo);
}

NTSTATUS NTAPI Ext4FileSystem::OnCanDelete(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext, PWSTR FileName)
{
    auto* self = GetSelf(FileSystem);
    std::lock_guard<std::mutex> lock(Ext4FileSystem::global_ext4_mutex());

    if (self->read_only_)
        return STATUS_MEDIA_WRITE_PROTECTED;

    auto* ctx = static_cast<Ext4FileContext*>(FileContext);
    if (!ctx)
        return STATUS_INVALID_HANDLE;

    if (ctx->is_directory) {
        std::string path = self->ToExt4Path(ctx->path.c_str());

        ext4_dir d;
        std::memset(&d, 0, sizeof(d));
        int rc = ext4_dir_open(&d, path.c_str());
        if (rc != EOK)
            return ErrnoToNtStatus(rc);

        const ext4_direntry* entry;
        bool has_entries = false;
        while ((entry = ext4_dir_entry_next(&d)) != nullptr) {
            if (entry->name_length == 1 && entry->name[0] == '.')
                continue;
            if (entry->name_length == 2 && entry->name[0] == '.' &&
                entry->name[1] == '.')
                continue;
            has_entries = true;
            break;
        }
        ext4_dir_close(&d);

        if (has_entries)
            return STATUS_DIRECTORY_NOT_EMPTY;
    }

    return STATUS_SUCCESS;
}

NTSTATUS NTAPI Ext4FileSystem::OnRename(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext, PWSTR FileName, PWSTR NewFileName,
    BOOLEAN ReplaceIfExists)
{
    auto* self = GetSelf(FileSystem);
    std::lock_guard<std::mutex> lock(Ext4FileSystem::global_ext4_mutex());

    if (self->read_only_)
        return STATUS_MEDIA_WRITE_PROTECTED;

    auto* ctx = static_cast<Ext4FileContext*>(FileContext);
    std::string old_path = ctx ? self->ToExt4Path(ctx->path.c_str())
                               : self->ToExt4Path(FileName);
    std::string new_path = self->ToExt4Path(NewFileName);
    dbg("Rename: '%s' -> '%s' replace=%d",
        old_path.c_str(), new_path.c_str(), (int)ReplaceIfExists);

    if (old_path == new_path)
        return STATUS_SUCCESS;

    struct ext4_sblock* sb = nullptr;
    if (ext4_get_sblock(self->mount_point_.c_str(), &sb) != EOK || !sb)
        return STATUS_UNSUCCESSFUL;

    uint32_t dst_ino = 0;
    struct ext4_inode dst_inode;
    bool dst_exists =
        (ext4_raw_inode_fill(new_path.c_str(), &dst_ino, &dst_inode) == EOK);

    if (dst_exists) {
        if (!ReplaceIfExists)
            return STATUS_OBJECT_NAME_COLLISION;

        bool dst_is_dir =
            ext4_inode_is_type(sb, &dst_inode, EXT4_INODE_MODE_DIRECTORY);
        bool src_is_dir = ctx ? ctx->is_directory : false;
        if (dst_is_dir || src_is_dir)
            return STATUS_ACCESS_DENIED;

        int rm_rc = ext4_fremove(new_path.c_str());
        if (rm_rc != EOK) {
            dbg("Rename: failed to replace existing '%s' rc=%d",
                new_path.c_str(), rm_rc);
            return ErrnoToNtStatus(rm_rc);
        }
    }

    int rc = ext4_frename(old_path.c_str(), new_path.c_str());
    dbg("Rename: ext4_frename rc=%d", rc);
    if (rc != EOK)
        return ErrnoToNtStatus(rc);

    std::wstring old_wpath = ctx ? ctx->path : std::wstring(FileName);
    std::wstring new_wpath(NewFileName);
    std::wstring old_prefix = old_wpath + L"\\";
    for (auto* open_ctx : self->valid_contexts_) {
        if (open_ctx->path == old_wpath) {
            open_ctx->path = new_wpath;
        } else if (open_ctx->path.size() > old_prefix.size() &&
                   open_ctx->path.compare(0, old_prefix.size(), old_prefix) == 0) {
            open_ctx->path = new_wpath + open_ctx->path.substr(old_wpath.size());
        }
    }

    return STATUS_SUCCESS;
}

NTSTATUS NTAPI Ext4FileSystem::OnFlush(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext, FSP_FSCTL_FILE_INFO* FileInfo)
{
    auto* self = GetSelf(FileSystem);
    std::lock_guard<std::mutex> lock(Ext4FileSystem::global_ext4_mutex());

    if (!self->read_only_) {
        ext4_cache_flush(self->mount_point_.c_str());
        if (self->flush_fn_ && self->bdev_)
            self->flush_fn_(self->bdev_);
    }

    if (FileContext && FileInfo) {
        auto* ctx = static_cast<Ext4FileContext*>(FileContext);
        std::string path = self->ToExt4Path(ctx->path.c_str());
        return self->FillFileInfo(path.c_str(), FileInfo);
    }

    return STATUS_SUCCESS;
}

VOID NTAPI Ext4FileSystem::OnCleanup(FSP_FILE_SYSTEM* FileSystem,
    PVOID FileContext, PWSTR FileName, ULONG Flags)
{
    if (!FileContext)
        return;

    auto* self = GetSelf(FileSystem);
    std::lock_guard<std::mutex> lock(Ext4FileSystem::global_ext4_mutex());

    if (self->read_only_)
        return;

    auto* ctx = static_cast<Ext4FileContext*>(FileContext);
    if (self->valid_contexts_.find(ctx) == self->valid_contexts_.end())
        return;

    if (Flags & FspCleanupDelete) {
        std::string path = self->ToExt4Path(FileName ? FileName : ctx->path.c_str());
        if (ctx->is_directory)
            ext4_dir_rm(path.c_str());
        else
            ext4_fremove(path.c_str());

        ctx->closed = true;
    }
}
