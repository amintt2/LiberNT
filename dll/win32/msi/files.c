/*
 * Implementation of the Microsoft Installer (msi.dll)
 *
 * Copyright 2005 Aric Stewart for CodeWeavers
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301, USA
 */

/*
 * Actions dealing with files:
 *
 * InstallFiles
 * DuplicateFiles
 * MoveFiles
 * PatchFiles
 * RemoveDuplicateFiles
 * RemoveFiles
 */

#include <stdarg.h>

#define COBJMACROS

#include "windef.h"
#include "winbase.h"
#include "winerror.h"
#include "fdi.h"
#include "msi.h"
#include "msidefs.h"
#include "msipriv.h"
#include "winuser.h"
#include "winreg.h"
#include "shlwapi.h"
#include "patchapi.h"
#ifdef __LIBERNT__
#include "sfc.h"
#include "winternl.h"
#include <libernt/pendingrename.h>

NTSYSAPI BOOLEAN NTAPI RtlDosPathNameToNtPathName_U( PCWSTR, PUNICODE_STRING, PCWSTR *, PVOID );
#endif
#include "wine/debug.h"

WINE_DEFAULT_DEBUG_CHANNEL(msi);

BOOL msi_get_temp_file_name( MSIPACKAGE *package, const WCHAR *tmp_path, const WCHAR *prefix, WCHAR *tmp_filename )
{
    BOOL ret;
    msi_disable_fs_redirection( package );
    ret = GetTempFileNameW( tmp_path, prefix, 0, tmp_filename );
    msi_revert_fs_redirection( package );
    return ret;
}

HANDLE msi_create_file( MSIPACKAGE *package, const WCHAR *filename, DWORD access, DWORD sharing, DWORD creation,
                        DWORD flags )
{
    HANDLE handle;
    msi_disable_fs_redirection( package );
    handle = CreateFileW( filename, access, sharing, NULL, creation, flags, NULL );
    msi_revert_fs_redirection( package );
    return handle;
}

BOOL msi_copy_file( MSIPACKAGE *package, const WCHAR *src, const WCHAR *dst, BOOL fail_if_exists )
{
    BOOL ret;
    msi_disable_fs_redirection( package );
    ret = CopyFileW( src, dst, fail_if_exists );
    msi_revert_fs_redirection( package );
    return ret;
}

BOOL msi_delete_file( MSIPACKAGE *package, const WCHAR *filename )
{
    BOOL ret;
    msi_disable_fs_redirection( package );
    ret = DeleteFileW( filename );
    msi_revert_fs_redirection( package );
    return ret;
}

static BOOL create_directory( MSIPACKAGE *package, const WCHAR *path )
{
    BOOL ret;
    msi_disable_fs_redirection( package );
    ret = CreateDirectoryW( path, NULL );
    msi_revert_fs_redirection( package );
    return ret;
}

BOOL msi_remove_directory( MSIPACKAGE *package, const WCHAR *path )
{
    BOOL ret;
    msi_disable_fs_redirection( package );
    ret = RemoveDirectoryW( path );
    msi_revert_fs_redirection( package );
    return ret;
}

BOOL msi_set_file_attributes( MSIPACKAGE *package, const WCHAR *filename, DWORD attrs )
{
    BOOL ret;
    msi_disable_fs_redirection( package );
    ret = SetFileAttributesW( filename, attrs );
    msi_revert_fs_redirection( package );
    return ret;
}

DWORD msi_get_file_attributes( MSIPACKAGE *package, const WCHAR *path )
{
    DWORD attrs;
    msi_disable_fs_redirection( package );
    attrs = GetFileAttributesW( path );
    msi_revert_fs_redirection( package );
    return attrs;
}

HANDLE msi_find_first_file( MSIPACKAGE *package, const WCHAR *filename, WIN32_FIND_DATAW *data )
{
    HANDLE handle;
    msi_disable_fs_redirection( package );
    handle = FindFirstFileW( filename, data );
    msi_revert_fs_redirection( package );
    return handle;
}

BOOL msi_find_next_file( MSIPACKAGE *package, HANDLE handle, WIN32_FIND_DATAW *data )
{
    BOOL ret;
    msi_disable_fs_redirection( package );
    ret = FindNextFileW( handle, data );
    msi_revert_fs_redirection( package );
    return ret;
}

BOOL msi_move_file( MSIPACKAGE *package, const WCHAR *from, const WCHAR *to, DWORD flags )
{
    BOOL ret;
    msi_disable_fs_redirection( package );
    ret = MoveFileExW( from, to, flags );
    msi_revert_fs_redirection( package );
    return ret;
}

#ifdef __LIBERNT__
static SECURITY_DESCRIPTOR *get_file_security( MSIPACKAGE *package, const WCHAR *path )
{
    const SECURITY_INFORMATION info = OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION;
    SECURITY_DESCRIPTOR_CONTROL control;
    SECURITY_DESCRIPTOR *sd = NULL;
    DWORD size = 0, revision;

    msi_disable_fs_redirection( package );
    GetFileSecurityW( path, info, NULL, 0, &size );
    if (size && (sd = malloc( size )) && !GetFileSecurityW( path, info, sd, size, &size ))
    {
        free( sd );
        sd = NULL;
    }
    msi_revert_fs_redirection( package );

    /* Without the request the rights count as set on the file itself and no longer follow the folder */
    if (sd && GetSecurityDescriptorControl( sd, &control, &revision ) && (control & SE_DACL_AUTO_INHERITED))
        SetSecurityDescriptorControl( sd, SE_DACL_AUTO_INHERIT_REQ, SE_DACL_AUTO_INHERIT_REQ );
    return sd;
}

/* Only some callers may give a file to another owner, the access rights matter more */
static BOOL set_file_security( MSIPACKAGE *package, const WCHAR *path, SECURITY_DESCRIPTOR *sd )
{
    BOOL ret;

    msi_disable_fs_redirection( package );
    ret = SetFileSecurityW( path, OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, sd );
    if (!ret)
    {
        WARN("cannot set the owner of %s (%lu)\n", debugstr_w(path), GetLastError());
        ret = SetFileSecurityW( path, DACL_SECURITY_INFORMATION, sd );
    }
    msi_revert_fs_redirection( package );
    return ret;
}
#endif

static BOOL apply_filepatch( MSIPACKAGE *package, const WCHAR *patch, const WCHAR *old, const WCHAR *new )
{
    BOOL ret;
    msi_disable_fs_redirection( package );
    ret = ApplyPatchToFileW( patch, old, new, 0 );
    msi_revert_fs_redirection( package );
    return ret;
}

BYTE *msi_get_file_version_info( MSIPACKAGE *package, const WCHAR *path )
{
    WCHAR temppath[MAX_PATH];
    DWORD size;
    BYTE *buffer = NULL;

    msi_disable_fs_redirection( package );
    if (is_wow64 && is_platform_64bit( package->platform ) && !wcsnicmp( path, sysdir, sysdir_len )
        && path[sysdir_len] == '\\')
    {
        SIZE_T len = sysdir_len;

        while (len && sysdir[len] != '\\') --len;
        swprintf( temppath, ARRAY_SIZE(temppath), L"%.*s\\sysnative%s", (int)len, sysdir, path + sysdir_len );
        path = temppath;
    }
    if (!(size = GetFileVersionInfoSizeW( path, NULL ))) goto done;
    if (!(buffer = malloc( size ))) goto done;
    if (!GetFileVersionInfoW( path, 0, size, buffer ))
    {
        free( buffer );
        buffer = NULL;
    }
done:
    msi_revert_fs_redirection( package );
    return buffer;
}

VS_FIXEDFILEINFO *msi_get_disk_file_version( MSIPACKAGE *package, const WCHAR *filename )
{
    VS_FIXEDFILEINFO *ptr, *ret;
    UINT size;
    void *version;

    if (!(version = msi_get_file_version_info( package, filename ))) return NULL;

    if (!VerQueryValueW( version, L"\\", (void **)&ptr, &size ))
    {
        free( version );
        return NULL;
    }

    if (!(ret = malloc( size )))
    {
        free( version );
        return NULL;
    }

    memcpy( ret, ptr, size );
    free( version );
    return ret;
}

DWORD msi_get_disk_file_size( MSIPACKAGE *package, const WCHAR *filename )
{
    DWORD size;
    HANDLE file;
    file = msi_create_file( package, filename, GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, 0 );
    if (file == INVALID_HANDLE_VALUE) return INVALID_FILE_SIZE;
    size = GetFileSize( file, NULL );
    CloseHandle( file );
    return size;
}

/* Recursively create all directories in the path. */
BOOL msi_create_full_path( MSIPACKAGE *package, const WCHAR *path )
{
    BOOL ret = TRUE;
    WCHAR *new_path;
    int len;

    if (!(new_path = malloc( (wcslen( path ) + 1) * sizeof(WCHAR) ))) return FALSE;
    lstrcpyW( new_path, path );

    while ((len = lstrlenW( new_path )) && new_path[len - 1] == '\\')
    new_path[len - 1] = 0;

    while (!create_directory( package, new_path ))
    {
        WCHAR *slash;
        DWORD last_error = GetLastError();
        if (last_error == ERROR_ALREADY_EXISTS) break;
        if (last_error != ERROR_PATH_NOT_FOUND)
        {
            ret = FALSE;
            break;
        }
        if (!(slash = wcsrchr( new_path, '\\' )))
        {
            ret = FALSE;
            break;
        }
        len = slash - new_path;
        new_path[len] = 0;
        if (!msi_create_full_path( package, new_path ))
        {
            ret = FALSE;
            break;
        }
        new_path[len] = '\\';
    }
    free( new_path );
    return ret;
}

static void file_update_ui( MSIPACKAGE *package, MSIFILE *f, const WCHAR *action )
{
    MSIRECORD *uirow;

    uirow = MSI_CreateRecord( 9 );
    MSI_RecordSetStringW( uirow, 1, f->FileName );
    MSI_RecordSetStringW( uirow, 9, f->Component->Directory );
    MSI_RecordSetInteger( uirow, 6, f->FileSize );
    MSI_ProcessMessage(package, INSTALLMESSAGE_ACTIONDATA, uirow);
    msiobj_release( &uirow->hdr );
    msi_ui_progress( package, 2, f->FileSize, 0, 0 );
}

static BOOL is_registered_patch_media( MSIPACKAGE *package, UINT disk_id )
{
    MSIPATCHINFO *patch;

    LIST_FOR_EACH_ENTRY( patch, &package->patches, MSIPATCHINFO, entry )
    {
        if (patch->disk_id == disk_id && patch->registered) return TRUE;
    }
    return FALSE;
}

static BOOL is_obsoleted_by_patch( MSIPACKAGE *package, MSIFILE *file )
{
    if (!list_empty( &package->patches ) && file->disk_id < MSI_INITIAL_MEDIA_TRANSFORM_DISKID)
    {
        if (!msi_get_property_int( package->db, L"Installed", 0 )) return FALSE;
        return TRUE;
    }
    if (is_registered_patch_media( package, file->disk_id )) return TRUE;
    return FALSE;
}

static BOOL file_hash_matches( MSIPACKAGE *package, MSIFILE *file )
{
    UINT r;
    MSIFILEHASHINFO hash;

    hash.dwFileHashInfoSize = sizeof(hash);
    r = msi_get_filehash( package, file->TargetPath, &hash );
    if (r != ERROR_SUCCESS)
        return FALSE;

    return !memcmp( &hash, &file->hash, sizeof(hash) );
}

#ifdef __LIBERNT__
static BOOL has_reinstall_mode( const WCHAR *mode, const WCHAR *letters )
{
    for (; *mode; mode++)
        if (wcschr( letters, towlower( *mode ) )) return TRUE;
    return FALSE;
}

static BOOL is_user_modified( MSIPACKAGE *package, const WCHAR *path )
{
    WIN32_FILE_ATTRIBUTE_DATA data;
    BOOL ret;

    msi_disable_fs_redirection( package );
    ret = GetFileAttributesExW( path, GetFileExInfoStandard, &data );
    msi_revert_fs_redirection( package );
    return ret && CompareFileTime( &data.ftLastWriteTime, &data.ftCreationTime ) > 0;
}

static BOOL reinstall_file_version( int comparison, const WCHAR *mode )
{
    if (comparison < 0) return has_reinstall_mode( mode, L"oed" );
    if (comparison > 0) return has_reinstall_mode( mode, L"d" );
    return has_reinstall_mode( mode, L"e" );
}

static msi_file_state calculate_install_state( MSIPACKAGE *package, MSIFILE *file, const WCHAR *mode )
#else
static msi_file_state calculate_install_state( MSIPACKAGE *package, MSIFILE *file )
#endif
{
    MSICOMPONENT *comp = file->Component;
    VS_FIXEDFILEINFO *file_version;
    WCHAR *font_version;
    msi_file_state state;
    DWORD size;

    comp->Action = msi_get_component_action( package, comp );
    if (!comp->Enabled || comp->Action != INSTALLSTATE_LOCAL)
    {
        TRACE("skipping %s (not scheduled for install)\n", debugstr_w(file->File));
        return msifs_skipped;
    }
    if (is_obsoleted_by_patch( package, file ))
    {
        TRACE("skipping %s (obsoleted by patch)\n", debugstr_w(file->File));
        return msifs_skipped;
    }
    if (msi_get_file_attributes( package, file->TargetPath ) == INVALID_FILE_ATTRIBUTES)
    {
        TRACE("installing %s (missing)\n", debugstr_w(file->File));
        return msifs_missing;
    }
#ifdef __LIBERNT__
    if (has_reinstall_mode( mode, L"a" ))
    {
        TRACE("overwriting %s (reinstall mode %s)\n", debugstr_w(file->File), debugstr_w(mode));
        return msifs_overwrite;
    }
#endif
    if (file->Version)
    {
        if ((file_version = msi_get_disk_file_version( package, file->TargetPath )))
        {
#ifdef __LIBERNT__
            if (reinstall_file_version( msi_compare_file_versions( file_version, file->Version ), mode ))
#else
            if (msi_compare_file_versions( file_version, file->Version ) < 0)
#endif
            {
                TRACE("overwriting %s (new version %s old version %u.%u.%u.%u)\n",
                      debugstr_w(file->File), debugstr_w(file->Version),
                      HIWORD(file_version->dwFileVersionMS), LOWORD(file_version->dwFileVersionMS),
                      HIWORD(file_version->dwFileVersionLS), LOWORD(file_version->dwFileVersionLS));
                state = msifs_overwrite;
            }
            else
            {
                TRACE("keeping %s (new version %s old version %u.%u.%u.%u)\n",
                      debugstr_w(file->File), debugstr_w(file->Version),
                      HIWORD(file_version->dwFileVersionMS), LOWORD(file_version->dwFileVersionMS),
                      HIWORD(file_version->dwFileVersionLS), LOWORD(file_version->dwFileVersionLS));
                state = msifs_present;
            }
            free( file_version );
            return state;
        }
        else if ((font_version = msi_get_font_file_version( package, file->TargetPath )))
        {
            if (msi_compare_font_versions( font_version, file->Version ) < 0)
            {
                TRACE("overwriting %s (new version %s old version %s)\n",
                      debugstr_w(file->File), debugstr_w(file->Version), debugstr_w(font_version));
                state = msifs_overwrite;
            }
            else
            {
                TRACE("keeping %s (new version %s old version %s)\n",
                      debugstr_w(file->File), debugstr_w(file->Version), debugstr_w(font_version));
                state = msifs_present;
            }
            free( font_version );
            return state;
        }
#ifdef __LIBERNT__
        else if (has_reinstall_mode( mode, L"oed" ))
        {
            TRACE("overwriting %s (new version %s, no version on disk)\n", debugstr_w(file->File), debugstr_w(file->Version));
            return msifs_overwrite;
        }
        else
        {
            TRACE("keeping %s (reinstall mode %s)\n", debugstr_w(file->File), debugstr_w(mode));
            return msifs_present;
        }
#endif
    }
#ifdef __LIBERNT__
    /* A size difference alone does not override the repair mode or the file dates. */
    if (!file->hash.dwFileHashInfoSize && has_reinstall_mode( mode, L"poed" ))
    {
        if (has_reinstall_mode( mode, L"d" ) ||
            (has_reinstall_mode( mode, L"oe" ) && !is_user_modified( package, file->TargetPath )))
        {
            TRACE("overwriting %s (unversioned, reinstall mode %s)\n", debugstr_w(file->File), debugstr_w(mode));
            return msifs_overwrite;
        }
        TRACE("keeping %s (unversioned, reinstall mode %s)\n", debugstr_w(file->File), debugstr_w(mode));
        return msifs_present;
    }
#endif
    if ((size = msi_get_disk_file_size( package, file->TargetPath )) != file->FileSize)
    {
        TRACE("overwriting %s (old size %lu new size %d)\n", debugstr_w(file->File), size, file->FileSize);
        return msifs_overwrite;
    }
    if (file->hash.dwFileHashInfoSize)
    {
        if (file_hash_matches( package, file ))
        {
            TRACE("keeping %s (hash match)\n", debugstr_w(file->File));
            return msifs_hashmatch;
        }
        else
        {
            TRACE("overwriting %s (hash mismatch)\n", debugstr_w(file->File));
            return msifs_overwrite;
        }
    }
    /* assume present */
    TRACE("keeping %s\n", debugstr_w(file->File));
    return msifs_present;
}

#ifdef __LIBERNT__
static BOOL is_resource_protected( MSIPACKAGE *package, MSIFILE *file )
{
    BOOL is_protected;

    msi_disable_fs_redirection( package );
    is_protected = SfcIsFileProtected( NULL, file->TargetPath );
    msi_revert_fs_redirection( package );
    return is_protected;
}

static BOOL skip_protected_install( MSIPACKAGE *package, MSIFILE *file )
{
    MSIRECORD *row;

    if (!is_resource_protected( package, file )) return FALSE;
    WARN("not overwriting %s, protected by Windows Resource Protection\n", debugstr_w(file->TargetPath));
    if ((row = MSI_CreateRecord( 1 )))
    {
        MSI_RecordSetStringW( row, 0, L"Windows Resource Protection: [1] is protected and was not installed." );
        MSI_RecordSetStringW( row, 1, file->TargetPath );
        MSI_ProcessMessage( package, INSTALLMESSAGE_INFO, row );
        msiobj_release( &row->hdr );
    }
    return TRUE;
}

/* Windows 11 24H2 limits repairs of these runtime components on ARM64.
 * The key file identifies the component, including its companion files.
 * Names verified with private versioned files on build 26100. */
static BOOL is_redist_component( const MSICOMPONENT *comp, const WCHAR *windows, UINT len )
{
    static const WCHAR *const names[] =
    {
        L"concrt140.dll", L"vcamp140.dll", L"vccorlib140.dll", L"vcomp140.dll",
        L"vcruntime140.dll", L"vcruntime140_1.dll", L"vcruntime140_threads.dll",
        L"msvcp140.dll", L"msvcp140_1.dll", L"msvcp140_2.dll", L"msvcp140_atomic_wait.dll",
        L"msvcp140_codecvt_ids.dll", L"mfc140.dll", L"mfc140u.dll", L"mfcm140.dll", L"mfcm140u.dll",
        L"mfc140chs.dll", L"mfc140cht.dll", L"mfc140deu.dll", L"mfc140enu.dll", L"mfc140esn.dll",
        L"mfc140fra.dll", L"mfc140ita.dll", L"mfc140jpn.dll", L"mfc140kor.dll", L"mfc140rus.dll"
    };
    const WCHAR *key = comp->FullKeypath;
    UINT i;

    /* Build 26100 also matches a sibling whose name starts with this prefix. */
    if (!key || wcsnicmp( key, windows, len ) != 0) return FALSE;
    key = PathFindFileNameW( key );
    for (i = 0; i < ARRAY_SIZE(names); i++)
        if (!wcsicmp( key, names[i] )) return TRUE;
    return FALSE;
}
#endif

#ifdef __LIBERNT__
/* Creates a file in the folder of another one, where only those who can write that one can change it */
WCHAR *msi_create_name_beside( MSIPACKAGE *package, const WCHAR *path )
{
    WCHAR *dir, *p, *ret;

    if (!(dir = wcsdup( path ))) return NULL;
    if ((p = wcsrchr( dir, '\\' ))) p[1] = 0;
    if ((ret = malloc( MAX_PATH * sizeof(WCHAR) )) && !msi_get_temp_file_name( package, dir, L"msi", ret ))
    {
        free( ret );
        ret = NULL;
    }
    free( dir );
    return ret;
}

static void report_file( MSIPACKAGE *package, const WCHAR *text, const WCHAR *path, const WCHAR *backup, DWORD error )
{
    MSIRECORD *row;

    WARN("%s: %s, copy %s (%lu)\n", debugstr_w(text), debugstr_w(path), debugstr_w(backup), error);
    if (!(row = MSI_CreateRecord( 3 ))) return;
    MSI_RecordSetStringW( row, 0, text );
    MSI_RecordSetStringW( row, 1, path );
    MSI_RecordSetStringW( row, 2, backup );
    MSI_RecordSetInteger( row, 3, error );
    MSI_ProcessMessage( package, INSTALLMESSAGE_INFO, row );
    msiobj_release( &row->hdr );
}

void msi_discard_backup( MSIPACKAGE *package, MSIFILE *file )
{
    if (file->backup && !file->keep_backup)
    {
        msi_set_file_attributes( package, file->backup, FILE_ATTRIBUTE_NORMAL );
        if (!msi_delete_file( package, file->backup ))
            WARN("failed to delete %s (%lu)\n", debugstr_w(file->backup), GetLastError());
    }
    free( file->backup );
    free( file->security );
    file->backup = NULL;
    file->security = NULL;
    file->keep_backup = FALSE;
}

/* A file is only replaced when its old contents are safe, unless rollback is disabled */
static UINT backup_file( MSIPACKAGE *package, MSIFILE *file )
{
    DWORD error;

    file->state_before = file->state;
    if (file->state != msifs_overwrite || file->backup || msi_is_global_assembly( file->Component ) ||
        msi_get_property_int( package->db, L"RollbackDisabled", 0 ))
        return ERROR_SUCCESS;

    /* The copy has the rights of the file from the start, so that no one else can read it */
    if ((file->security = get_file_security( package, file->TargetPath )) &&
        (file->backup = msi_create_name_beside( package, file->TargetPath )) &&
        set_file_security( package, file->backup, file->security ) &&
        msi_copy_file( package, file->TargetPath, file->backup, FALSE ))
        return ERROR_SUCCESS;

    error = GetLastError();
    msi_discard_backup( package, file );
    report_file( package, L"Rollback: [1] could not be saved and is not replaced. Error [3].", file->TargetPath, NULL, error );
    return ERROR_INSTALL_FAILURE;
}

static void restore_file( MSIPACKAGE *package, MSIFILE *file, BOOL report )
{
    DWORD error = ERROR_SHARING_VIOLATION;

    if (!file->backup || file->keep_backup) return;
    TRACE("restoring %s\n", debugstr_w(file->TargetPath));

    /* A new file that waits for the restart has to be replaced after it has arrived */
    if (!file->replace_at_restart)
    {
        msi_set_file_attributes( package, file->TargetPath, FILE_ATTRIBUTE_NORMAL );
        if (msi_copy_file( package, file->backup, file->TargetPath, FALSE ))
        {
            if (!set_file_security( package, file->TargetPath, file->security ))
                report_file( package, L"Rollback: the access rights of [1] could not be restored. Error [3].",
                             file->TargetPath, NULL, GetLastError() );
            msi_discard_backup( package, file );
            return;
        }
        error = GetLastError();
    }

    /* The copy is all that is left of the old contents */
    file->keep_backup = TRUE;
    if ((error == ERROR_SHARING_VIOLATION || error == ERROR_USER_MAPPED_FILE) &&
        msi_move_file( package, file->backup, file->TargetPath, MOVEFILE_DELAY_UNTIL_REBOOT | MOVEFILE_REPLACE_EXISTING ))
    {
        package->need_reboot_at_end = 1;
        TRACE("%s is in use, restored at the next start\n", debugstr_w(file->TargetPath));
        return;
    }
    if (report)
        report_file( package, L"Rollback: [1] could not be restored. Its old contents are in [2]. Error [3].",
                     file->TargetPath, file->backup, error );
    else
        ERR("failed to restore %s, its old contents are in %s (%lu)\n", debugstr_w(file->TargetPath),
            debugstr_w(file->backup), error);
}

/* This is a single operation, so that a failure leaves nothing behind that would remove the old file */
BOOL msi_replace_at_restart( MSIPACKAGE *package, const WCHAR *source, const WCHAR *path )
{
    MSIFILE *file;

    if (!msi_move_file( package, source, path, MOVEFILE_DELAY_UNTIL_REBOOT | MOVEFILE_REPLACE_EXISTING )) return FALSE;
    package->need_reboot_at_end = 1;

    LIST_FOR_EACH_ENTRY( file, &package->files, MSIFILE, entry )
        if (file->TargetPath && !wcsicmp( file->TargetPath, path )) file->replace_at_restart = TRUE;
    return TRUE;
}

/* For the files that no rollback action gave back */
void msi_restore_files( MSIPACKAGE *package, BOOL report )
{
    MSIFILE *file;

    LIST_FOR_EACH_ENTRY( file, &package->files, MSIFILE, entry )
        restore_file( package, file, report );
}
#endif

#ifdef __LIBERNT__
static UINT schedule_install_files(MSIPACKAGE *package)
#else
static void schedule_install_files(MSIPACKAGE *package)
#endif
{
    MSIFILE *file;
#ifdef __LIBERNT__
    UINT rc = ERROR_SUCCESS;
    WCHAR *mode = msi_dup_property( package->db, L"REINSTALLMODE" );
    const WCHAR *rules = mode && mode[0] ? mode : L"omus";
    WCHAR windows[MAX_PATH];
    UINT len = 0;

    if (has_reinstall_mode( rules, L"ade" ))
    {
        SYSTEM_INFO info;

        GetNativeSystemInfo( &info );
        if (info.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64)
        {
            len = GetWindowsDirectoryW( windows, ARRAY_SIZE(windows) );
            if (len >= ARRAY_SIZE(windows)) len = 0;
        }
    }
#endif

    LIST_FOR_EACH_ENTRY(file, &package->files, MSIFILE, entry)
    {
        MSICOMPONENT *comp = file->Component;

#ifdef __LIBERNT__
        const WCHAR *file_mode = len && is_redist_component( comp, windows, len ) ? L"o" : rules;

        file->state = calculate_install_state( package, file, file_mode );
#else
        file->state = calculate_install_state( package, file );
#endif
        if (file->state == msifs_overwrite && (comp->Attributes & msidbComponentAttributesNeverOverwrite))
        {
            TRACE("not overwriting %s\n", debugstr_w(file->TargetPath));
            file->state = msifs_skipped;
        }
#ifdef __LIBERNT__
        /* Windows Installer skips a file Windows Resource Protection owns, logs it and goes on */
        if (file->state == msifs_overwrite && skip_protected_install( package, file ))
            file->state = msifs_skipped;
        if (!package->need_rollback && (rc = backup_file( package, file ))) break;
#endif
    }
#ifdef __LIBERNT__
    free( mode );
    return rc;
#endif
}

static UINT copy_file_attributes( MSIPACKAGE *package, MSIFILE *file, WCHAR *source )
{
    BOOL ret;

    ret = msi_copy_file( package, source, file->TargetPath, FALSE );
    if (!ret)
        return GetLastError();

    msi_set_file_attributes( package, file->TargetPath, FILE_ATTRIBUTE_NORMAL );
    return ERROR_SUCCESS;
}

static UINT copy_install_file(MSIPACKAGE *package, MSIFILE *file, LPWSTR source)
{
    UINT gle;

    TRACE("Copying %s to %s\n", debugstr_w(source), debugstr_w(file->TargetPath));

    gle = copy_file_attributes( package, file, source );
    if (gle == ERROR_SUCCESS)
        return gle;

    if (gle == ERROR_ALREADY_EXISTS && file->state == msifs_overwrite)
    {
        TRACE("overwriting existing file\n");
        return ERROR_SUCCESS;
    }
    else if (gle == ERROR_ACCESS_DENIED)
    {
        msi_set_file_attributes( package, file->TargetPath, FILE_ATTRIBUTE_NORMAL );

        gle = copy_file_attributes( package, file, source );
        TRACE("Overwriting existing file: %d\n", gle);
    }
    if (gle == ERROR_SHARING_VIOLATION || gle == ERROR_USER_MAPPED_FILE)
    {
#ifdef __LIBERNT__
        WCHAR *tmpfile = msi_create_name_beside( package, file->TargetPath );

        TRACE("file in use, replaced at the next start\n");
        if (!tmpfile) return gle;
        if (msi_copy_file( package, source, tmpfile, FALSE ) &&
            msi_replace_at_restart( package, tmpfile, file->TargetPath ))
        {
            gle = ERROR_SUCCESS;
        }
        else
        {
            gle = GetLastError();
            WARN("failed to schedule the replacement of %s (%u)\n", debugstr_w(file->TargetPath), gle);
            msi_set_file_attributes( package, tmpfile, FILE_ATTRIBUTE_NORMAL );
            msi_delete_file( package, tmpfile );
        }
        free( tmpfile );
#else
        WCHAR *tmpfileW, *pathW, *p;
        DWORD len;

        TRACE("file in use, scheduling rename operation\n");

        if (!(pathW = wcsdup( file->TargetPath ))) return ERROR_OUTOFMEMORY;
        if ((p = wcsrchr(pathW, '\\'))) *p = 0;
        len = lstrlenW( pathW ) + 16;
        if (!(tmpfileW = malloc(len * sizeof(WCHAR))))
        {
            free( pathW );
            return ERROR_OUTOFMEMORY;
        }
        if (!GetTempFileNameW( pathW, L"msi", 0, tmpfileW )) tmpfileW[0] = 0;
        free( pathW );

        if (msi_copy_file( package, source, tmpfileW, FALSE ) &&
            msi_move_file( package, file->TargetPath, NULL, MOVEFILE_DELAY_UNTIL_REBOOT ) &&
            msi_move_file( package, tmpfileW, file->TargetPath, MOVEFILE_DELAY_UNTIL_REBOOT ))
        {
            package->need_reboot_at_end = 1;
            gle = ERROR_SUCCESS;
        }
        else
        {
            gle = GetLastError();
            WARN("failed to schedule rename operation: %d)\n", gle);
            DeleteFileW( tmpfileW );
        }
        free(tmpfileW);
#endif
    }

    return gle;
}

static UINT create_folder( MSIPACKAGE *package, const WCHAR *dir )
{
    MSIFOLDER *folder;
    const WCHAR *install_path;

    install_path = msi_get_target_folder( package, dir );
    if (!install_path) return ERROR_FUNCTION_FAILED;

    folder = msi_get_loaded_folder( package, dir );
#ifdef __LIBERNT__
    if (folder->State == FOLDER_STATE_UNINITIALIZED || folder->State == FOLDER_STATE_REMOVED)
#else
    if (folder->State == FOLDER_STATE_UNINITIALIZED)
#endif
    {
        msi_create_full_path( package, install_path );
        folder->State = FOLDER_STATE_CREATED;
    }
    return ERROR_SUCCESS;
}

static MSIFILE *find_file( MSIPACKAGE *package, UINT disk_id, const WCHAR *filename )
{
    MSIFILE *file;

    LIST_FOR_EACH_ENTRY( file, &package->files, MSIFILE, entry )
    {
        if (file->disk_id == disk_id &&
            file->state != msifs_installed &&
            !wcsicmp( filename, file->File )) return file;
    }
    return NULL;
}

static BOOL installfiles_cb(MSIPACKAGE *package, LPCWSTR filename, DWORD action,
                            LPWSTR *path, DWORD *attrs, PVOID user)
{
    MSIFILE *file = *(MSIFILE **)user;

    if (action == MSICABEXTRACT_BEGINEXTRACT)
    {
        if (!(file = find_file( package, file->disk_id, filename )))
        {
            TRACE("unknown file in cabinet (%s)\n", debugstr_w(filename));
            return FALSE;
        }
        if (file->state != msifs_missing && file->state != msifs_overwrite)
            return FALSE;

        if (!msi_is_global_assembly( file->Component ))
        {
            create_folder( package, file->Component->Directory );
        }
        *path = wcsdup( file->TargetPath );
        *attrs = file->Attributes;
        *(MSIFILE **)user = file;
    }
    else if (action == MSICABEXTRACT_FILEEXTRACTED)
    {
        if (!msi_is_global_assembly( file->Component )) file->state = msifs_installed;
    }

    return TRUE;
}

WCHAR *msi_resolve_file_source( MSIPACKAGE *package, MSIFILE *file )
{
    WCHAR *p, *path;

    TRACE("Working to resolve source of file %s\n", debugstr_w(file->File));

    if (file->IsCompressed) return NULL;

    p = msi_resolve_source_folder( package, file->Component->Directory, NULL );
    if (file->LongName && !(package->WordCount & msidbSumInfoSourceTypeSFN))
        path = msi_build_directory_name( 2, p, file->LongName );
    else
        path = msi_build_directory_name( 2, p, file->ShortName );
    free( p );
    TRACE("file %s source resolves to %s\n", debugstr_w(file->File), debugstr_w(path));
    return path;
}

/*
 * ACTION_InstallFiles()
 *
 * For efficiency, this is done in two passes:
 * 1) Correct all the TargetPaths and determine what files are to be installed.
 * 2) Extract Cabinets and copy files.
 */
UINT ACTION_InstallFiles(MSIPACKAGE *package)
{
    MSIMEDIAINFO *mi;
    UINT rc = ERROR_SUCCESS;
    MSIFILE *file;

    msi_set_sourcedir_props(package, FALSE);

    if (package->script == SCRIPT_NONE)
        return msi_schedule_action(package, SCRIPT_INSTALL, L"InstallFiles");

#ifdef __LIBERNT__
    if ((rc = schedule_install_files(package))) return rc;
#else
    schedule_install_files(package);
#endif
    mi = calloc(1, sizeof(MSIMEDIAINFO));
#ifdef __LIBERNT__
    if (!mi)
        RaiseException(STATUS_NO_MEMORY, EXCEPTION_NONCONTINUABLE, 0, NULL);
#endif

    LIST_FOR_EACH_ENTRY( file, &package->files, MSIFILE, entry )
    {
        BOOL is_global_assembly = msi_is_global_assembly( file->Component );

        file_update_ui( package, file, L"InstallFiles" );

        rc = msi_load_media_info( package, file->Sequence, mi );
        if (rc != ERROR_SUCCESS)
        {
            ERR("Unable to load media info for %s (%u)\n", debugstr_w(file->File), rc);
            rc = ERROR_FUNCTION_FAILED;
            goto done;
        }

        if (file->state != msifs_hashmatch &&
            file->state != msifs_skipped &&
            (file->state != msifs_present || !msi_get_property_int( package->db, L"Installed", 0 )) &&
            (rc = ready_media( package, file->IsCompressed, mi )))
        {
            ERR("Failed to ready media for %s\n", debugstr_w(file->File));
            goto done;
        }

        if (file->state != msifs_missing && !mi->is_continuous && file->state != msifs_overwrite)
            continue;

        if (file->Sequence > mi->last_sequence || mi->is_continuous ||
            (file->IsCompressed && !mi->is_extracted))
        {
            MSICABDATA data;
            MSIFILE *cursor = file;

            data.mi = mi;
            data.package = package;
            data.cb = installfiles_cb;
            data.user = &cursor;

            if (file->IsCompressed && !msi_cabextract(package, mi, &data))
            {
                ERR("Failed to extract cabinet: %s\n", debugstr_w(mi->cabinet));
                rc = ERROR_INSTALL_FAILURE;
                goto done;
            }
        }

        if (!file->IsCompressed)
        {
            WCHAR *source = msi_resolve_file_source(package, file);

            TRACE("copying %s to %s\n", debugstr_w(source), debugstr_w(file->TargetPath));

            if (!is_global_assembly)
            {
                create_folder(package, file->Component->Directory);
            }
            rc = copy_install_file(package, file, source);
            if (rc != ERROR_SUCCESS)
            {
                ERR("Failed to copy %s to %s (%u)\n", debugstr_w(source), debugstr_w(file->TargetPath), rc);
                rc = ERROR_INSTALL_FAILURE;
                free(source);
                goto done;
            }
            if (!is_global_assembly) file->state = msifs_installed;
            free(source);
        }
        else if (!is_global_assembly && file->state != msifs_installed &&
                 !(file->Attributes & msidbFileAttributesPatchAdded))
        {
            ERR("compressed file wasn't installed (%s)\n", debugstr_w(file->File));
            rc = ERROR_INSTALL_FAILURE;
            goto done;
        }
    }

done:
    msi_free_media_info(mi);
    return rc;
}

static MSIFILEPATCH *find_filepatch( MSIPACKAGE *package, UINT disk_id, const WCHAR *key )
{
    MSIFILEPATCH *patch;

    LIST_FOR_EACH_ENTRY( patch, &package->filepatches, MSIFILEPATCH, entry )
    {
        if (!patch->extracted && patch->disk_id == disk_id && !wcscmp( key, patch->File->File ))
            return patch;
    }
    return NULL;
}

static BOOL patchfiles_cb(MSIPACKAGE *package, LPCWSTR file, DWORD action,
                          LPWSTR *path, DWORD *attrs, PVOID user)
{
    MSIFILEPATCH *patch = *(MSIFILEPATCH **)user;

    if (action == MSICABEXTRACT_BEGINEXTRACT)
    {
        MSICOMPONENT *comp;

        if (is_registered_patch_media( package, patch->disk_id ) ||
            !(patch = find_filepatch( package, patch->disk_id, file ))) return FALSE;

        comp = patch->File->Component;
        comp->Action = msi_get_component_action( package, comp );
        if (!comp->Enabled || comp->Action != INSTALLSTATE_LOCAL)
        {
            TRACE("file %s component %s not installed or disabled\n",
                  debugstr_w(patch->File->File), debugstr_w(comp->Component));
            return FALSE;
        }

        patch->path = msi_create_temp_file( package->db );
        *path = wcsdup( patch->path );
        *attrs = patch->File->Attributes;
        *(MSIFILEPATCH **)user = patch;
    }
    else if (action == MSICABEXTRACT_FILEEXTRACTED)
    {
        patch->extracted = TRUE;
    }

    return TRUE;
}

#ifdef __LIBERNT__
/* Replacing a file that is open fails with an error that does not say so */
static BOOL is_file_in_use( MSIPACKAGE *package, const WCHAR *path )
{
    HANDLE file = msi_create_file( package, path, GENERIC_WRITE | DELETE, 0, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT );

    if (file == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_SHARING_VIOLATION || GetLastError() == ERROR_USER_MAPPED_FILE;
    CloseHandle( file );
    return FALSE;
}

/* No operation for the next start names this file, so one that cannot be deleted is only in the way */
static void discard_patched_file( MSIPACKAGE *package, MSIFILE *file, BOOL report )
{
    if (file->patched)
    {
        free( file->patch_leftover );
        file->patch_leftover = file->patched;
        file->patched = NULL;
        file->patch_vital = FALSE;
    }
    if (!file->patch_leftover) return;

    msi_set_file_attributes( package, file->patch_leftover, FILE_ATTRIBUTE_NORMAL );
    if (msi_delete_file( package, file->patch_leftover ))
    {
        free( file->patch_leftover );
        file->patch_leftover = NULL;
    }
    else if (report)
        report_file( package, L"Patch: the unused new version [2] of [1] could not be deleted. Error [3].",
                     file->TargetPath, file->patch_leftover, GetLastError() );
    else
        WARN( "failed to delete %s (%lu)\n", debugstr_w(file->patch_leftover), GetLastError() );
}

void msi_discard_patches( MSIPACKAGE *package, BOOL report )
{
    MSIFILE *file;

    LIST_FOR_EACH_ENTRY( file, &package->files, MSIFILE, entry )
        discard_patched_file( package, file, report );
}

static void report_patch_failure( MSIPACKAGE *package, MSIFILE *file, DWORD error )
{
    report_file( package, L"Patch: [1] could not be replaced and keeps its old contents. Error [3].",
                 file->TargetPath, NULL, error );
}

static BOOL is_in_batch( const MSIFILE *file, const MSIFILE *single )
{
    return file->patched && (single ? file == single : file->patch_vital);
}

/* Queues one file, or all that are vital, for the next start: either all of them or none */
static DWORD queue_patched_files( MSIPACKAGE *package, MSIFILE *single )
{
    DWORD error = ERROR_SUCCESS;
    PENDING_RENAME *renames;
    UNICODE_STRING *names;
    ULONG count = 0, i = 0;
    MSIFILE *file;

    LIST_FOR_EACH_ENTRY( file, &package->files, MSIFILE, entry )
        if (is_in_batch( file, single )) count++;
    if (!count) return ERROR_SUCCESS;

    renames = calloc( count, sizeof(*renames) );
    names = calloc( count, 2 * sizeof(*names) );
    if (!renames || !names) error = ERROR_OUTOFMEMORY;
    LIST_FOR_EACH_ENTRY( file, &package->files, MSIFILE, entry )
    {
        if (error || !is_in_batch( file, single )) continue;
        if (!RtlDosPathNameToNtPathName_U( file->patched, &names[2 * i], NULL, NULL ) ||
            !RtlDosPathNameToNtPathName_U( file->TargetPath, &names[2 * i + 1], NULL, NULL ))
        {
            error = ERROR_PATH_NOT_FOUND;
            continue;
        }
        renames[i].Existing = &names[2 * i];
        renames[i].New = &names[2 * i + 1];
        renames[i].Replace = TRUE;
        i++;
    }
    if (!error) error = RtlNtStatusToDosError( AddPendingRenames( renames, count ) );

    if (names)
        for (i = 0; i < 2 * count; i++) RtlFreeUnicodeString( &names[i] );
    free( names );
    free( renames );
    if (error) return error;

    package->need_reboot_at_end = 1;
    LIST_FOR_EACH_ENTRY( file, &package->files, MSIFILE, entry )
    {
        if (!is_in_batch( file, single )) continue;
        file->replace_at_restart = TRUE;
        free( file->patched );
        file->patched = NULL;
    }
    return ERROR_SUCCESS;
}

/*
 * Queues the patched versions of the files in use for the next start. Called when nothing else can fail any more, so that
 * a failed installation leaves no operation behind. The files that are not vital follow one by one and cannot fail it.
 */
UINT msi_publish_patches( MSIPACKAGE *package )
{
    MSIFILE *file;
    DWORD error;

    if ((error = queue_patched_files( package, NULL )))
    {
        LIST_FOR_EACH_ENTRY( file, &package->files, MSIFILE, entry )
            if (is_in_batch( file, NULL )) report_patch_failure( package, file, error );
        return ERROR_INSTALL_FAILURE;
    }

    LIST_FOR_EACH_ENTRY( file, &package->files, MSIFILE, entry )
    {
        if (!file->patched || !(error = queue_patched_files( package, file ))) continue;
        report_patch_failure( package, file, error );
        discard_patched_file( package, file, TRUE );
    }
    return ERROR_SUCCESS;
}

/* The old file stays until the new one, which is complete and on the same volume, takes its name in one step */
static UINT replace_patched_file( MSIPACKAGE *package, MSIFILEPATCH *patch, const WCHAR *tmpfile )
{
    MSIFILE *file = patch->File;
    DWORD error, attrs = msi_get_file_attributes( package, file->TargetPath );

    msi_set_file_attributes( package, file->TargetPath, FILE_ATTRIBUTE_NORMAL );
    if (msi_move_file( package, tmpfile, file->TargetPath, MOVEFILE_REPLACE_EXISTING ))
    {
        discard_patched_file( package, file, TRUE );
        return ERROR_SUCCESS;
    }
    error = GetLastError();
    if (attrs != INVALID_FILE_ATTRIBUTES) msi_set_file_attributes( package, file->TargetPath, attrs );

    /* A global assembly is only a working copy here, which is used right after this */
    if (!msi_is_global_assembly( file->Component ) && is_file_in_use( package, file->TargetPath ))
    {
        WCHAR *patched = wcsdup( tmpfile );

        if (patched)
        {
            BOOL vital = file->patch_vital || !(patch->Attributes & msidbPatchAttributesNonVital);

            TRACE( "%s is in use, patched at the next start\n", debugstr_w(file->TargetPath) );
            discard_patched_file( package, file, TRUE );
            file->patched = patched;
            file->patch_vital = vital;
            return ERROR_SUCCESS;
        }
        error = ERROR_OUTOFMEMORY;
    }
    report_patch_failure( package, file, error );
    return ERROR_INSTALL_FAILURE;
}

static UINT patch_file( MSIPACKAGE *package, MSIFILEPATCH *patch )
{
    const WCHAR *target = patch->File->TargetPath;
    /* A second patch for a file in use belongs to the result of the first one */
    const WCHAR *old = patch->File->patched ? patch->File->patched : target;
    WCHAR *tmpfile = msi_create_name_beside( package, target );
    SECURITY_DESCRIPTOR *sd = NULL;
    UINT r = ERROR_INSTALL_FAILURE;

    /* The new file has the rights of the old one from the start */
    if (tmpfile && (sd = get_file_security( package, target )) && set_file_security( package, tmpfile, sd ) &&
        apply_filepatch( package, patch->path, old, tmpfile ))
        r = replace_patched_file( package, patch, tmpfile );
    else
        WARN( "failed to patch %s: %#lx\n", debugstr_w(target), GetLastError() );

    if (r && tmpfile) msi_delete_file( package, tmpfile );
    DeleteFileW( patch->path );
    free( sd );
    free( tmpfile );
    return r;
}
#else
static UINT patch_file( MSIPACKAGE *package, MSIFILEPATCH *patch )
{
    UINT r = ERROR_SUCCESS;
    WCHAR *tmpfile = msi_create_temp_file( package->db );

    if (!tmpfile) return ERROR_INSTALL_FAILURE;
    if (apply_filepatch( package, patch->path, patch->File->TargetPath, tmpfile ))
    {
        msi_delete_file( package, patch->File->TargetPath );
        msi_move_file( package, tmpfile, patch->File->TargetPath, 0 );
    }
    else
    {
        WARN( "failed to patch %s: %#lx\n", debugstr_w(patch->File->TargetPath), GetLastError() );
        r = ERROR_INSTALL_FAILURE;
    }
    DeleteFileW( patch->path );
    DeleteFileW( tmpfile );
    free( tmpfile );
    return r;
}
#endif

UINT msi_patch_assembly( MSIPACKAGE *package, MSIASSEMBLY *assembly, MSIFILEPATCH *patch )
{
    UINT r = ERROR_FUNCTION_FAILED;
    IAssemblyName *name;
    IAssemblyEnum *iter;

    if (!(iter = msi_create_assembly_enum( assembly->display_name )))
        return ERROR_FUNCTION_FAILED;

    while ((IAssemblyEnum_GetNextAssembly( iter, NULL, &name, 0 ) == S_OK))
    {
        WCHAR *displayname, *path;
        DWORD len = 0;
        HRESULT hr;

        hr = IAssemblyName_GetDisplayName( name, NULL, &len, 0 );
        if (hr != E_NOT_SUFFICIENT_BUFFER || !(displayname = malloc( len * sizeof(WCHAR) )))
            break;

        hr = IAssemblyName_GetDisplayName( name, displayname, &len, 0 );
        if (FAILED( hr ))
        {
            free( displayname );
            break;
        }

        if ((path = msi_get_assembly_path( displayname )))
        {
            if (!msi_copy_file( package, path, patch->File->TargetPath, FALSE ))
            {
                ERR( "failed to copy file %s -> %s (%lu)\n", debugstr_w(path),
                     debugstr_w(patch->File->TargetPath), GetLastError() );
                free( path );
                free( displayname );
                IAssemblyName_Release( name );
                break;
            }
            r = patch_file( package, patch );
            free( path );
        }

        free( displayname );
        IAssemblyName_Release( name );
        if (r == ERROR_SUCCESS) break;
    }

    IAssemblyEnum_Release( iter );
    return r;
}

UINT ACTION_PatchFiles( MSIPACKAGE *package )
{
    MSIFILEPATCH *patch;
    MSIMEDIAINFO *mi;
    UINT rc = ERROR_SUCCESS;

    TRACE("%p\n", package);

    if (package->script == SCRIPT_NONE)
        return msi_schedule_action(package, SCRIPT_INSTALL, L"PatchFiles");

    mi = calloc( 1, sizeof(MSIMEDIAINFO) );

    TRACE("extracting files\n");

    LIST_FOR_EACH_ENTRY( patch, &package->filepatches, MSIFILEPATCH, entry )
    {
        MSIFILE *file = patch->File;
        MSICOMPONENT *comp = file->Component;

        rc = msi_load_media_info( package, patch->Sequence, mi );
        if (rc != ERROR_SUCCESS)
        {
            ERR("Unable to load media info for %s (%u)\n", debugstr_w(file->File), rc);
            rc = ERROR_FUNCTION_FAILED;
            goto done;
        }
        comp->Action = msi_get_component_action( package, comp );
        if (!comp->Enabled || comp->Action != INSTALLSTATE_LOCAL) continue;

        if (!patch->extracted)
        {
            MSICABDATA data;
            MSIFILEPATCH *cursor = patch;

            rc = ready_media( package, TRUE, mi );
            if (rc != ERROR_SUCCESS)
            {
                ERR("Failed to ready media for %s\n", debugstr_w(file->File));
                goto done;
            }
            data.mi      = mi;
            data.package = package;
            data.cb      = patchfiles_cb;
            data.user    = &cursor;

            if (!msi_cabextract( package, mi, &data ))
            {
                ERR("Failed to extract cabinet: %s\n", debugstr_w(mi->cabinet));
                rc = ERROR_INSTALL_FAILURE;
                goto done;
            }
        }
    }

    TRACE("applying patches\n");

    LIST_FOR_EACH_ENTRY( patch, &package->filepatches, MSIFILEPATCH, entry )
    {
        MSICOMPONENT *comp = patch->File->Component;

        if (msi_is_global_assembly( comp ) || !patch->path) continue;

        rc = patch_file( package, patch );
        if (rc && !(patch->Attributes & msidbPatchAttributesNonVital))
        {
            ERR("Failed to apply patch to file: %s\n", debugstr_w(patch->File->File));
            break;
        }
#ifdef __LIBERNT__
        if (rc)
        {
            WARN("failed to apply patch to file %s, which is not vital\n", debugstr_w(patch->File->File));
            rc = ERROR_SUCCESS;
        }
#endif
    }

done:
    msi_free_media_info(mi);
    return rc;
}

#define is_dot_dir(x) ((x[0] == '.') && ((x[1] == 0) || ((x[1] == '.') && (x[2] == 0))))

struct file_list
{
    struct list entry;
    LPWSTR sourcename;
    LPWSTR destname;
    LPWSTR source;
    LPWSTR dest;
};

static BOOL move_file( MSIPACKAGE *package, const WCHAR *source, const WCHAR *dest, int options )
{
    BOOL ret;

    if (msi_get_file_attributes( package, source ) == FILE_ATTRIBUTE_DIRECTORY ||
        msi_get_file_attributes( package, dest ) == FILE_ATTRIBUTE_DIRECTORY)
    {
        WARN("Source or dest is directory, not moving\n");
        return FALSE;
    }

    if (options == msidbMoveFileOptionsMove)
    {
        TRACE("moving %s -> %s\n", debugstr_w(source), debugstr_w(dest));
        ret = msi_move_file( package, source, dest, MOVEFILE_REPLACE_EXISTING );
        if (!ret)
        {
            WARN( "msi_move_file failed: %lu\n", GetLastError() );
            return FALSE;
        }
    }
    else
    {
        TRACE("copying %s -> %s\n", debugstr_w(source), debugstr_w(dest));
        ret = msi_copy_file( package, source, dest, FALSE );
        if (!ret)
        {
            WARN( "copy_file failed: %lu\n", GetLastError() );
            return FALSE;
        }
    }

    return TRUE;
}

static WCHAR *wildcard_to_file( const WCHAR *wildcard, const WCHAR *filename )
{
    const WCHAR *ptr;
    WCHAR *path;
    DWORD dirlen, pathlen;

    ptr = wcsrchr(wildcard, '\\');
    dirlen = ptr - wildcard + 1;

    pathlen = dirlen + lstrlenW(filename) + 1;
    if (!(path = malloc(pathlen * sizeof(WCHAR)))) return NULL;

    lstrcpynW(path, wildcard, dirlen + 1);
    lstrcatW(path, filename);

    return path;
}

static void free_file_entry(struct file_list *file)
{
    free(file->source);
    free(file->dest);
    free(file);
}

static void free_list(struct file_list *list)
{
    while (!list_empty(&list->entry))
    {
        struct file_list *file = LIST_ENTRY(list_head(&list->entry), struct file_list, entry);

        list_remove(&file->entry);
        free_file_entry(file);
    }
}

static BOOL add_wildcard( struct file_list *files, const WCHAR *source, WCHAR *dest )
{
    struct file_list *new, *file;
    WCHAR *ptr, *filename;
    DWORD size;

    new = calloc(1, sizeof(*new));
    if (!new)
        return FALSE;

    new->source = wcsdup(source);
    ptr = wcsrchr(dest, '\\') + 1;
    filename = wcsrchr(new->source, '\\') + 1;

    new->sourcename = filename;

    if (*ptr)
        new->destname = ptr;
    else
        new->destname = new->sourcename;

    size = (ptr - dest) + lstrlenW(filename) + 1;
    new->dest = malloc(size * sizeof(WCHAR));
    if (!new->dest)
    {
        free_file_entry(new);
        return FALSE;
    }

    lstrcpynW(new->dest, dest, ptr - dest + 1);
    lstrcatW(new->dest, filename);

    if (list_empty(&files->entry))
    {
        list_add_head(&files->entry, &new->entry);
        return TRUE;
    }

    LIST_FOR_EACH_ENTRY(file, &files->entry, struct file_list, entry)
    {
        if (wcscmp( source, file->source ) < 0)
        {
            list_add_before(&file->entry, &new->entry);
            return TRUE;
        }
    }

    list_add_after(&file->entry, &new->entry);
    return TRUE;
}

static BOOL move_files_wildcard( MSIPACKAGE *package, const WCHAR *source, WCHAR *dest, int options )
{
    WIN32_FIND_DATAW wfd;
    HANDLE hfile;
    LPWSTR path;
    BOOL res;
    struct file_list files, *file;
    DWORD size;

    hfile = msi_find_first_file( package, source, &wfd );
    if (hfile == INVALID_HANDLE_VALUE) return FALSE;

    list_init(&files.entry);

    for (res = TRUE; res; res = msi_find_next_file( package, hfile, &wfd ))
    {
        if (is_dot_dir(wfd.cFileName)) continue;

        path = wildcard_to_file( source, wfd.cFileName );
        if (!path)
        {
            res = FALSE;
            goto done;
        }

        add_wildcard(&files, path, dest);
        free(path);
    }

    /* no files match the wildcard */
    if (list_empty(&files.entry))
        goto done;

    /* only the first wildcard match gets renamed to dest */
    file = LIST_ENTRY(list_head(&files.entry), struct file_list, entry);
    size = (wcsrchr(file->dest, '\\') - file->dest) + lstrlenW(file->destname) + 2;
    file->dest = realloc(file->dest, size * sizeof(WCHAR));
    if (!file->dest)
    {
        res = FALSE;
        goto done;
    }

    /* file->dest may be shorter after the reallocation, so add a NULL
     * terminator.  This is needed for the call to wcsrchr, as there will no
     * longer be a NULL terminator within the bounds of the allocation in this case.
     */
    file->dest[size - 1] = '\0';
    lstrcpyW(wcsrchr(file->dest, '\\') + 1, file->destname);

    while (!list_empty(&files.entry))
    {
        file = LIST_ENTRY(list_head(&files.entry), struct file_list, entry);

        move_file( package, file->source, file->dest, options );

        list_remove(&file->entry);
        free_file_entry(file);
    }

    res = TRUE;

done:
    free_list(&files);
    FindClose(hfile);
    return res;
}

void msi_reduce_to_long_filename( WCHAR *filename )
{
    WCHAR *p = wcschr( filename, '|' );
    if (p) memmove( filename, p + 1, (lstrlenW( p + 1 ) + 1) * sizeof(WCHAR) );
}

static UINT ITERATE_MoveFiles( MSIRECORD *rec, LPVOID param )
{
    MSIPACKAGE *package = param;
    MSIRECORD *uirow;
    MSICOMPONENT *comp;
    LPCWSTR sourcename, component;
    LPWSTR sourcedir, destname = NULL, destdir = NULL, source = NULL, dest = NULL;
    int options;
    DWORD size;
    BOOL wildcards;

    component = MSI_RecordGetString(rec, 2);
    comp = msi_get_loaded_component(package, component);
    if (!comp)
        return ERROR_SUCCESS;

    comp->Action = msi_get_component_action( package, comp );
    if (comp->Action != INSTALLSTATE_LOCAL)
    {
        TRACE("component not scheduled for installation %s\n", debugstr_w(component));
        return ERROR_SUCCESS;
    }

    sourcename = MSI_RecordGetString(rec, 3);
    options = MSI_RecordGetInteger(rec, 7);

    sourcedir = msi_dup_property(package->db, MSI_RecordGetString(rec, 5));
    if (!sourcedir)
        goto done;

    destdir = msi_dup_property(package->db, MSI_RecordGetString(rec, 6));
    if (!destdir)
        goto done;

    if (!sourcename)
    {
        if (msi_get_file_attributes( package, sourcedir ) == INVALID_FILE_ATTRIBUTES)
            goto done;

        source = wcsdup(sourcedir);
        if (!source)
            goto done;
    }
    else
    {
        size = lstrlenW(sourcedir) + lstrlenW(sourcename) + 2;
        source = malloc(size * sizeof(WCHAR));
        if (!source)
            goto done;

        lstrcpyW(source, sourcedir);
        if (source[lstrlenW(source) - 1] != '\\')
            lstrcatW(source, L"\\");
        lstrcatW(source, sourcename);
    }

    wildcards = wcschr(source, '*') || wcschr(source, '?');

    if (MSI_RecordIsNull(rec, 4))
    {
        if (!wildcards)
        {
            WCHAR *p;
            if (sourcename)
                destname = wcsdup(sourcename);
            else if ((p = wcsrchr(sourcedir, '\\')))
                destname = wcsdup(p + 1);
            else
                destname = wcsdup(sourcedir);
            if (!destname)
                goto done;
        }
    }
    else
    {
        destname = wcsdup(MSI_RecordGetString(rec, 4));
        if (destname) msi_reduce_to_long_filename(destname);
    }

    size = 0;
    if (destname)
        size = lstrlenW(destname);

    size += lstrlenW(destdir) + 2;
    dest = malloc(size * sizeof(WCHAR));
    if (!dest)
        goto done;

    lstrcpyW(dest, destdir);
    if (dest[lstrlenW(dest) - 1] != '\\')
        lstrcatW(dest, L"\\");

    if (destname)
        lstrcatW(dest, destname);

    if (msi_get_file_attributes( package, destdir ) == INVALID_FILE_ATTRIBUTES)
    {
        if (!msi_create_full_path( package, destdir ))
        {
            WARN( "failed to create directory %lu\n", GetLastError() );
            goto done;
        }
    }

    if (!wildcards)
        move_file( package, source, dest, options );
    else
        move_files_wildcard( package, source, dest, options );

done:
    uirow = MSI_CreateRecord( 9 );
    MSI_RecordSetStringW( uirow, 1, MSI_RecordGetString(rec, 1) );
    MSI_RecordSetInteger( uirow, 6, 1 ); /* FIXME */
    MSI_RecordSetStringW( uirow, 9, destdir );
    MSI_ProcessMessage(package, INSTALLMESSAGE_ACTIONDATA, uirow);
    msiobj_release( &uirow->hdr );

    free(sourcedir);
    free(destdir);
    free(destname);
    free(source);
    free(dest);

    return ERROR_SUCCESS;
}

UINT ACTION_MoveFiles( MSIPACKAGE *package )
{
    MSIQUERY *view;
    UINT rc;

    if (package->script == SCRIPT_NONE)
        return msi_schedule_action(package, SCRIPT_INSTALL, L"MoveFiles");

    rc = MSI_DatabaseOpenViewW(package->db, L"SELECT * FROM `MoveFile`", &view);
    if (rc != ERROR_SUCCESS)
        return ERROR_SUCCESS;

    rc = MSI_IterateRecords(view, NULL, ITERATE_MoveFiles, package);
    msiobj_release(&view->hdr);
    return rc;
}

static WCHAR *get_duplicate_filename( MSIPACKAGE *package, MSIRECORD *row, const WCHAR *file_key, const WCHAR *src )
{
    DWORD len;
    WCHAR *dst_name, *dst_path, *dst;

    if (MSI_RecordIsNull( row, 4 ))
    {
        len = lstrlenW( src ) + 1;
        if (!(dst_name = malloc( len * sizeof(WCHAR)))) return NULL;
        lstrcpyW( dst_name, wcsrchr( src, '\\' ) + 1 );
    }
    else
    {
        MSI_RecordGetStringW( row, 4, NULL, &len );
        if (!(dst_name = malloc( ++len * sizeof(WCHAR) ))) return NULL;
        MSI_RecordGetStringW( row, 4, dst_name, &len );
        msi_reduce_to_long_filename( dst_name );
    }

    if (MSI_RecordIsNull( row, 5 ))
    {
        WCHAR *p;
        dst_path = wcsdup( src );
#ifdef __LIBERNT__
        if (!dst_path)
            RaiseException(STATUS_NO_MEMORY, EXCEPTION_NONCONTINUABLE, 0, NULL);
#endif
        p = wcsrchr( dst_path, '\\' );
        if (p) *p = 0;
    }
    else
    {
        const WCHAR *dst_key = MSI_RecordGetString( row, 5 );

        dst_path = wcsdup( msi_get_target_folder( package, dst_key ) );
        if (!dst_path)
        {
            /* try a property */
            dst_path = msi_dup_property( package->db, dst_key );
            if (!dst_path)
            {
                FIXME("Unable to get destination folder, try AppSearch properties\n");
                free( dst_name );
                return NULL;
            }
        }
    }

    dst = msi_build_directory_name( 2, dst_path, dst_name );
    msi_create_full_path( package, dst_path );

    free( dst_name );
    free( dst_path );
    return dst;
}

static UINT ITERATE_DuplicateFiles(MSIRECORD *row, LPVOID param)
{
    MSIPACKAGE *package = param;
    LPWSTR dest;
    LPCWSTR file_key, component;
    MSICOMPONENT *comp;
    MSIRECORD *uirow;
    MSIFILE *file;

    component = MSI_RecordGetString(row,2);
    comp = msi_get_loaded_component(package, component);
    if (!comp)
        return ERROR_SUCCESS;

    comp->Action = msi_get_component_action( package, comp );
    if (comp->Action != INSTALLSTATE_LOCAL)
    {
        TRACE("component not scheduled for installation %s\n", debugstr_w(component));
        return ERROR_SUCCESS;
    }

    file_key = MSI_RecordGetString(row,3);
    if (!file_key)
    {
        ERR("Unable to get file key\n");
        return ERROR_FUNCTION_FAILED;
    }

    file = msi_get_loaded_file( package, file_key );
    if (!file)
    {
        ERR("Original file unknown %s\n", debugstr_w(file_key));
        return ERROR_SUCCESS;
    }

    dest = get_duplicate_filename( package, row, file_key, file->TargetPath );
    if (!dest)
    {
        WARN("Unable to get duplicate filename\n");
        return ERROR_SUCCESS;
    }

    TRACE("Duplicating file %s to %s\n", debugstr_w(file->TargetPath), debugstr_w(dest));
    if (!msi_copy_file( package, file->TargetPath, dest, TRUE ))
    {
        WARN( "failed to copy file %s -> %s (%lu)\n",
              debugstr_w(file->TargetPath), debugstr_w(dest), GetLastError() );
    }
    FIXME("We should track these duplicate files as well\n");

    uirow = MSI_CreateRecord( 9 );
    MSI_RecordSetStringW( uirow, 1, MSI_RecordGetString( row, 1 ) );
    MSI_RecordSetInteger( uirow, 6, file->FileSize );
    MSI_RecordSetStringW( uirow, 9, MSI_RecordGetString( row, 5 ) );
    MSI_ProcessMessage(package, INSTALLMESSAGE_ACTIONDATA, uirow);
    msiobj_release( &uirow->hdr );

    free(dest);
    return ERROR_SUCCESS;
}

UINT ACTION_DuplicateFiles(MSIPACKAGE *package)
{
    MSIQUERY *view;
    UINT rc;

    if (package->script == SCRIPT_NONE)
        return msi_schedule_action(package, SCRIPT_INSTALL, L"DuplicateFiles");

    rc = MSI_DatabaseOpenViewW(package->db, L"SELECT * FROM `DuplicateFile`", &view);
    if (rc != ERROR_SUCCESS)
        return ERROR_SUCCESS;

    rc = MSI_IterateRecords(view, NULL, ITERATE_DuplicateFiles, package);
    msiobj_release(&view->hdr);
    return rc;
}

static UINT ITERATE_RemoveDuplicateFiles( MSIRECORD *row, LPVOID param )
{
    MSIPACKAGE *package = param;
    LPWSTR dest;
    LPCWSTR file_key, component;
    MSICOMPONENT *comp;
    MSIRECORD *uirow;
    MSIFILE *file;

    component = MSI_RecordGetString( row, 2 );
    comp = msi_get_loaded_component( package, component );
    if (!comp)
        return ERROR_SUCCESS;

    comp->Action = msi_get_component_action( package, comp );
    if (comp->Action != INSTALLSTATE_ABSENT)
    {
        TRACE("component not scheduled for removal %s\n", debugstr_w(component));
        return ERROR_SUCCESS;
    }

    file_key = MSI_RecordGetString( row, 3 );
    if (!file_key)
    {
        ERR("Unable to get file key\n");
        return ERROR_FUNCTION_FAILED;
    }

    file = msi_get_loaded_file( package, file_key );
    if (!file)
    {
        ERR("Original file unknown %s\n", debugstr_w(file_key));
        return ERROR_SUCCESS;
    }

    dest = get_duplicate_filename( package, row, file_key, file->TargetPath );
    if (!dest)
    {
        WARN("Unable to get duplicate filename\n");
        return ERROR_SUCCESS;
    }

    TRACE("Removing duplicate %s of %s\n", debugstr_w(dest), debugstr_w(file->TargetPath));
    if (!msi_delete_file( package, dest ))
    {
        WARN( "failed to delete duplicate file %s (%lu)\n", debugstr_w(dest), GetLastError() );
    }

    uirow = MSI_CreateRecord( 9 );
    MSI_RecordSetStringW( uirow, 1, MSI_RecordGetString( row, 1 ) );
    MSI_RecordSetStringW( uirow, 9, MSI_RecordGetString( row, 5 ) );
    MSI_ProcessMessage(package, INSTALLMESSAGE_ACTIONDATA, uirow);
    msiobj_release( &uirow->hdr );

    free(dest);
    return ERROR_SUCCESS;
}

UINT ACTION_RemoveDuplicateFiles( MSIPACKAGE *package )
{
    MSIQUERY *view;
    UINT rc;

    if (package->script == SCRIPT_NONE)
        return msi_schedule_action(package, SCRIPT_INSTALL, L"RemoveDuplicateFiles");

    rc = MSI_DatabaseOpenViewW( package->db, L"SELECT * FROM `DuplicateFile`", &view );
    if (rc != ERROR_SUCCESS)
        return ERROR_SUCCESS;

    rc = MSI_IterateRecords( view, NULL, ITERATE_RemoveDuplicateFiles, package );
    msiobj_release( &view->hdr );
    return rc;
}

static BOOL verify_comp_for_removal(MSICOMPONENT *comp, UINT install_mode)
{
    /* special case */
    if (comp->Action != INSTALLSTATE_SOURCE &&
        comp->Attributes & msidbComponentAttributesSourceOnly &&
        (install_mode == msidbRemoveFileInstallModeOnRemove ||
         install_mode == msidbRemoveFileInstallModeOnBoth)) return TRUE;

    switch (comp->Action)
    {
    case INSTALLSTATE_LOCAL:
    case INSTALLSTATE_SOURCE:
        if (install_mode == msidbRemoveFileInstallModeOnInstall ||
            install_mode == msidbRemoveFileInstallModeOnBoth) return TRUE;
        break;
    case INSTALLSTATE_ABSENT:
        if (install_mode == msidbRemoveFileInstallModeOnRemove ||
            install_mode == msidbRemoveFileInstallModeOnBoth) return TRUE;
        break;
    default: break;
    }
    return FALSE;
}

static UINT ITERATE_RemoveFiles(MSIRECORD *row, LPVOID param)
{
    MSIPACKAGE *package = param;
    MSICOMPONENT *comp;
    MSIRECORD *uirow;
    LPCWSTR component, dirprop;
    UINT install_mode;
    LPWSTR dir = NULL, path = NULL, filename = NULL;
    DWORD size;
    UINT ret = ERROR_SUCCESS;

    component = MSI_RecordGetString(row, 2);
    dirprop = MSI_RecordGetString(row, 4);
    install_mode = MSI_RecordGetInteger(row, 5);

    comp = msi_get_loaded_component(package, component);
    if (!comp)
        return ERROR_SUCCESS;

    comp->Action = msi_get_component_action( package, comp );
    if (!verify_comp_for_removal(comp, install_mode))
    {
        TRACE("Skipping removal due to install mode\n");
        return ERROR_SUCCESS;
    }
    if (comp->assembly && !comp->assembly->application)
    {
        return ERROR_SUCCESS;
    }
    if (comp->Attributes & msidbComponentAttributesPermanent)
    {
        TRACE("permanent component, not removing file\n");
        return ERROR_SUCCESS;
    }

    dir = msi_dup_property(package->db, dirprop);
    if (!dir)
    {
        WARN("directory property has no value\n");
        return ERROR_SUCCESS;
    }
    size = 0;
    if ((filename = wcsdup( MSI_RecordGetString(row, 3) )))
    {
        msi_reduce_to_long_filename( filename );
        size = lstrlenW( filename );
    }
    size += lstrlenW(dir) + 2;
    path = malloc(size * sizeof(WCHAR));
    if (!path)
    {
        ret = ERROR_OUTOFMEMORY;
        goto done;
    }

    if (filename)
    {
        lstrcpyW(path, dir);
        PathAddBackslashW(path);
        lstrcatW(path, filename);

        TRACE("Deleting misc file: %s\n", debugstr_w(path));
        msi_delete_file( package, path );
    }
    else
    {
        TRACE("Removing misc directory: %s\n", debugstr_w(dir));
        msi_remove_directory( package, dir );
    }

done:
    uirow = MSI_CreateRecord( 9 );
    MSI_RecordSetStringW( uirow, 1, MSI_RecordGetString(row, 1) );
    MSI_RecordSetStringW( uirow, 9, dir );
    MSI_ProcessMessage(package, INSTALLMESSAGE_ACTIONDATA, uirow);
    msiobj_release( &uirow->hdr );

    free(filename);
    free(path);
    free(dir);
    return ret;
}

#ifdef __LIBERNT__
/* A package can name a folder of the system by its property or put a folder of its own at the same place */
static BOOL is_system_folder( MSIPACKAGE *package, const MSIFOLDER *folder )
{
    static const WCHAR * const properties[] =
    {
        L"TARGETDIR", L"AdminToolsFolder", L"AppDataFolder", L"CommonAppDataFolder", L"CommonFilesFolder",
        L"CommonFiles64Folder", L"DesktopFolder", L"FavoritesFolder", L"FontsFolder", L"LocalAppDataFolder",
        L"MyPicturesFolder", L"NetHoodFolder", L"PersonalFolder", L"PrintHoodFolder", L"ProgramFilesFolder",
        L"ProgramFiles64Folder", L"ProgramMenuFolder", L"RecentFolder", L"SendToFolder", L"StartMenuFolder",
        L"StartupFolder", L"System16Folder", L"System64Folder", L"SystemFolder", L"TempFolder", L"TemplateFolder",
        L"WindowsFolder", L"WindowsVolume"
    };
    unsigned int i;

    for (i = 0; i < ARRAY_SIZE(properties); i++)
    {
        WCHAR *path;
        BOOL same;

        if (!wcscmp( folder->Directory, properties[i] )) return TRUE;
        if (!(path = msi_dup_property( package->db, properties[i] ))) continue;
        same = !wcsicmp( path, folder->ResolvedTarget );
        free( path );
        if (same) return TRUE;
    }
    return FALSE;
}

/* Remove a folder that has become empty, and those above it that held nothing else */
void msi_remove_empty_folders( MSIPACKAGE *package, MSIFOLDER *folder )
{
    while (folder && folder->ResolvedTarget && !is_system_folder( package, folder ))
    {
        if (folder->State != FOLDER_STATE_REMOVED)
        {
            if (folder->persistent || !msi_remove_directory( package, folder->ResolvedTarget )) break;
            folder->State = FOLDER_STATE_REMOVED;
        }
        folder = folder->Parent && folder->Parent[0] ? msi_get_loaded_folder( package, folder->Parent ) : NULL;
    }
}
#endif

static void remove_folder( MSIFOLDER *folder )
{
    FolderList *fl;

    LIST_FOR_EACH_ENTRY( fl, &folder->children, FolderList, entry )
    {
        remove_folder( fl->folder );
    }
    if (!folder->persistent && folder->State != FOLDER_STATE_REMOVED)
    {
        if (RemoveDirectoryW( folder->ResolvedTarget )) folder->State = FOLDER_STATE_REMOVED;
    }
}

UINT ACTION_RemoveFiles( MSIPACKAGE *package )
{
    MSIQUERY *view;
    MSICOMPONENT *comp;
    MSIFILE *file;
    UINT r;

    if (package->script == SCRIPT_NONE)
        return msi_schedule_action(package, SCRIPT_INSTALL, L"RemoveFiles");

#ifdef __LIBERNT__
    if (package->need_rollback) r = ERROR_FUNCTION_FAILED;
    else
#endif
    r = MSI_DatabaseOpenViewW(package->db, L"SELECT * FROM `RemoveFile`", &view);
    if (r == ERROR_SUCCESS)
    {
        r = MSI_IterateRecords(view, NULL, ITERATE_RemoveFiles, package);
        msiobj_release(&view->hdr);
        if (r != ERROR_SUCCESS)
            return r;
    }

    LIST_FOR_EACH_ENTRY( file, &package->files, MSIFILE, entry )
    {
        MSIRECORD *uirow;
        VS_FIXEDFILEINFO *ver;

        comp = file->Component;
        file_update_ui( package, file, L"RemoveFiles" );

#ifdef __LIBERNT__
        if (package->need_rollback)
        {
            restore_file( package, file, TRUE );
            /* only a file that was not there before goes away */
            if (file->state_before != msifs_missing) continue;
        }
#endif
        comp->Action = msi_get_component_action( package, comp );
        if (comp->Action != INSTALLSTATE_ABSENT || comp->Installed == INSTALLSTATE_SOURCE)
            continue;

        if (comp->assembly && !comp->assembly->application)
            continue;

        if (comp->Attributes & msidbComponentAttributesPermanent)
        {
            TRACE("permanent component, not removing file\n");
            continue;
        }

        if (file->Version)
        {
            ver = msi_get_disk_file_version( package, file->TargetPath );
#ifdef __LIBERNT__
            /* An update does not release a locally installed component's files.
             * Keep the version guard for rollback and files we do not own. */
            if (ver && msi_compare_file_versions( ver, file->Version ) > 0 &&
                (package->need_rollback || comp->Installed != INSTALLSTATE_LOCAL || is_resource_protected( package, file )))
#else
            if (ver && msi_compare_file_versions( ver, file->Version ) > 0)
#endif
            {
                TRACE("newer version detected, not removing file\n");
                free( ver );
                continue;
            }
            free( ver );
        }

        if (file->state == msifs_installed)
            WARN("removing installed file %s\n", debugstr_w(file->TargetPath));

        TRACE("removing %s\n", debugstr_w(file->File) );

        msi_set_file_attributes( package, file->TargetPath, FILE_ATTRIBUTE_NORMAL );
        if (!msi_delete_file( package, file->TargetPath ))
        {
            WARN( "failed to delete %s (%lu)\n",  debugstr_w(file->TargetPath), GetLastError() );
        }
        file->state = msifs_missing;

        uirow = MSI_CreateRecord( 9 );
        MSI_RecordSetStringW( uirow, 1, file->FileName );
        MSI_RecordSetStringW( uirow, 9, comp->Directory );
        MSI_ProcessMessage(package, INSTALLMESSAGE_ACTIONDATA, uirow);
        msiobj_release( &uirow->hdr );
    }

    LIST_FOR_EACH_ENTRY( comp, &package->components, MSICOMPONENT, entry )
    {
        comp->Action = msi_get_component_action( package, comp );
        if (comp->Action != INSTALLSTATE_ABSENT) continue;

        if (comp->Attributes & msidbComponentAttributesPermanent)
        {
            TRACE("permanent component, not removing directory\n");
            continue;
        }
        if (comp->assembly && !comp->assembly->application)
            msi_uninstall_assembly( package, comp );
        else
        {
            MSIFOLDER *folder = msi_get_loaded_folder( package, comp->Directory );
            if (folder) remove_folder( folder );
#ifdef __LIBERNT__
            if (folder && folder->State == FOLDER_STATE_REMOVED) msi_remove_empty_folders( package, folder );
#endif
        }
    }
    return ERROR_SUCCESS;
}
