/*
 * SetupAPI DiskSpace functions
 *
 * Copyright 2004 CodeWeavers (Aric Stewart)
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

#include <stdarg.h>

#include "windef.h"
#include "winbase.h"
#include "wingdi.h"
#include "winuser.h"
#include "winnls.h"
#include "winreg.h"
#include "setupapi.h"
#include "wine/debug.h"

#include "setupapi_private.h"

#ifndef __LIBERNT__
WINE_DEFAULT_DEBUG_CHANNEL(setupapi);
#endif

struct file
{
    WCHAR *path;
    LONGLONG size;
    UINT op;
};

struct disk_space_list
{
    unsigned int flags;
    struct file *files;
    size_t count, capacity;
#ifdef __LIBERNT__
    DWORD adjusted_drives;
    LONGLONG adjustments[26];
#endif
};

static bool ascii_isalpha(WCHAR c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

#ifdef __LIBERNT__
static unsigned int get_drive_index(WCHAR drive)
{
    return (drive | 0x20) - 'a';
}
#endif

/***********************************************************************
 *		SetupCreateDiskSpaceListW  (SETUPAPI.@)
 */
HDSKSPC WINAPI SetupCreateDiskSpaceListW(PVOID Reserved1, DWORD Reserved2, UINT Flags)
{
    struct disk_space_list *list;

    TRACE("(%p, %lu, 0x%08x)\n", Reserved1, Reserved2, Flags);

    if (Reserved1 || Reserved2 || Flags & ~SPDSL_IGNORE_DISK)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }

    list = calloc(1, sizeof(*list));
#ifdef __LIBERNT__
    if (!list)
        RaiseException(STATUS_NO_MEMORY, EXCEPTION_NONCONTINUABLE, 0, NULL);
#endif
    list->flags = Flags;
    return list;
}


/***********************************************************************
 *		SetupCreateDiskSpaceListA  (SETUPAPI.@)
 */
HDSKSPC WINAPI SetupCreateDiskSpaceListA(PVOID Reserved1, DWORD Reserved2, UINT Flags)
{
    return SetupCreateDiskSpaceListW( Reserved1, Reserved2, Flags );
}

/***********************************************************************
 *		SetupDuplicateDiskSpaceListW  (SETUPAPI.@)
 */
HDSKSPC WINAPI SetupDuplicateDiskSpaceListW(HDSKSPC handle, PVOID Reserved1, DWORD Reserved2, UINT Flags)
{
    struct disk_space_list *copy, *list = handle;

    if (Reserved1 || Reserved2 || Flags)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }

    if (!handle)
    {
        SetLastError(ERROR_INVALID_HANDLE);
        return NULL;
    }

    if (!(copy = malloc(sizeof(*copy))))
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }

    copy->flags = list->flags;
    copy->count = list->count;
    copy->capacity = 0;
    copy->files = NULL;
#ifdef __LIBERNT__
    copy->adjusted_drives = list->adjusted_drives;
    memcpy(copy->adjustments, list->adjustments, sizeof(copy->adjustments));
#endif
    array_reserve((void **)&copy->files, &copy->capacity, copy->count, sizeof(*copy->files));
    for (size_t i = 0; i < list->count; ++i)
    {
        copy->files[i].path = wcsdup(list->files[i].path);
        copy->files[i].op = list->files[i].op;
        copy->files[i].size = list->files[i].size;
    }

    return copy;
}

/***********************************************************************
 *		SetupDuplicateDiskSpaceListA  (SETUPAPI.@)
 */
HDSKSPC WINAPI SetupDuplicateDiskSpaceListA(HDSKSPC DiskSpace, PVOID Reserved1, DWORD Reserved2, UINT Flags)
{
    return SetupDuplicateDiskSpaceListW(DiskSpace, Reserved1, Reserved2, Flags);
}

/***********************************************************************
*		SetupQuerySpaceRequiredOnDriveW  (SETUPAPI.@)
*/
BOOL WINAPI SetupQuerySpaceRequiredOnDriveW(HDSKSPC handle,
        const WCHAR *drive, LONGLONG *ret_size, void *reserved1, UINT reserved2)
{
    struct disk_space_list *list = handle;
    bool has_files = false;
    LONGLONG size = 0;

    TRACE("handle %p, drive %s, ret_size %p, reserved1 %p, reserved2 %#x.\n",
            handle, debugstr_w(drive), ret_size, reserved1, reserved2);

    if (!handle)
    {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }

    if (!drive)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    if (!ascii_isalpha(drive[0]) || drive[1] != ':' || drive[2])
    {
        SetLastError(ERROR_INVALID_DRIVE);
        return FALSE;
    }

    for (size_t i = 0; i < list->count; ++i)
    {
        if (towlower(drive[0]) == towlower(list->files[i].path[0]))
        {
            has_files = true;
            size += list->files[i].size;
        }
    }

#ifdef __LIBERNT__
    if (list->adjusted_drives & (1u << get_drive_index(drive[0])))
    {
        has_files = true;
        size += list->adjustments[get_drive_index(drive[0])];
    }
#endif

    if (!has_files)
    {
        SetLastError(ERROR_INVALID_DRIVE);
        return FALSE;
    }

    *ret_size = size;
    SetLastError(ERROR_SUCCESS);
    return TRUE;
}

/***********************************************************************
*		SetupQuerySpaceRequiredOnDriveA  (SETUPAPI.@)
*/
BOOL WINAPI SetupQuerySpaceRequiredOnDriveA(HDSKSPC DiskSpace,
                        LPCSTR DriveSpec, LONGLONG *SpaceRequired,
                        PVOID Reserved1, UINT Reserved2)
{
    DWORD len;
    LPWSTR DriveSpecW;
    BOOL ret;

    /* The parameter validation checks are in a different order from the
     * Unicode variant of SetupQuerySpaceRequiredOnDrive. */
    if (!DriveSpec)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    if (!DiskSpace)
    {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }

    len = MultiByteToWideChar(CP_ACP, 0, DriveSpec, -1, NULL, 0);

    DriveSpecW = malloc(len * sizeof(WCHAR));
    if (!DriveSpecW)
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }

    MultiByteToWideChar(CP_ACP, 0, DriveSpec, -1, DriveSpecW, len);

    ret = SetupQuerySpaceRequiredOnDriveW(DiskSpace, DriveSpecW, SpaceRequired,
                                          Reserved1, Reserved2);

    free(DriveSpecW);

    return ret;
}

static DWORD get_disk_space_drives(const struct disk_space_list *list, WCHAR *drives)
{
    DWORD mask = 0, len = 0;
    unsigned int i;

    for (i = 0; i < list->count; i++)
        mask |= 1u << (towlower(list->files[i].path[0]) - 'a');
#ifdef __LIBERNT__
    mask |= list->adjusted_drives;
#endif

    for (i = 0; i < 26; i++)
    {
        if (!(mask & (1u << i)))
            continue;
        drives[len++] = 'a' + i;
        drives[len++] = ':';
        drives[len++] = 0;
    }
    drives[len++] = 0;
    return len;
}

/***********************************************************************
 *      SetupQueryDrivesInDiskSpaceListW (SETUPAPI.@)
 */
BOOL WINAPI SetupQueryDrivesInDiskSpaceListW(HDSKSPC handle, PWSTR buffer, DWORD size, PDWORD required_size)
{
    struct disk_space_list *list = handle;
    WCHAR drives[26 * 3 + 1];
    DWORD len, copied;

    TRACE("%p, %p, %lu, %p\n", handle, buffer, size, required_size);

    len = get_disk_space_drives(list, drives);
    if (required_size)
        *required_size = len;

    if (buffer)
    {
        if (size < len)
        {
            for (copied = 0; copied + 3 <= size && copied + 3 < len; copied += 3)
                memcpy(buffer + copied, drives + copied, 3 * sizeof(WCHAR));
#ifdef __LIBERNT__
            if (required_size)
                *required_size = min(len, copied + 4);
#endif
            SetLastError(ERROR_INSUFFICIENT_BUFFER);
            return FALSE;
        }
        memcpy(buffer, drives, len * sizeof(WCHAR));
    }

    SetLastError(ERROR_SUCCESS);
    return TRUE;
}

/***********************************************************************
 *      SetupQueryDrivesInDiskSpaceListA (SETUPAPI.@)
 */
BOOL WINAPI SetupQueryDrivesInDiskSpaceListA(HDSKSPC handle, PSTR buffer, DWORD size, PDWORD required_size)
{
    struct disk_space_list *list = handle;
    WCHAR drives[26 * 3 + 1];
    DWORD len, copied, i;

    TRACE("%p, %p, %lu, %p\n", handle, buffer, size, required_size);

    len = get_disk_space_drives(list, drives);
    if (required_size)
        *required_size = len;

    if (buffer)
    {
        copied = len;
        if (size < len)
        {
            for (copied = 0; copied + 3 <= size && copied + 3 < len; copied += 3)
                ;
        }
        for (i = 0; i < copied; i++)
            buffer[i] = (char)drives[i];
        if (size < len)
        {
#ifdef __LIBERNT__
            if (required_size)
                *required_size = min(len, copied + 4);
#endif
            SetLastError(ERROR_INSUFFICIENT_BUFFER);
            return FALSE;
        }
    }

    SetLastError(ERROR_SUCCESS);
    return TRUE;
}

/***********************************************************************
*		SetupDestroyDiskSpaceList  (SETUPAPI.@)
*/
BOOL WINAPI SetupDestroyDiskSpaceList(HDSKSPC handle)
{
    struct disk_space_list *list = handle;

    for (size_t i = 0; i < list->count; ++i)
        free(list->files[i].path);
    free(list->files);
    free(list);
    return TRUE;
}

static LONGLONG get_aligned_size(LONGLONG size)
{
    return (size + 4095) & ~4095;
}

/***********************************************************************
*		SetupAddToDiskSpaceListA  (SETUPAPI.@)
*/
BOOL WINAPI SetupAddToDiskSpaceListA(HDSKSPC handle, const char *file,
        LONGLONG size, UINT op, void *reserved1, UINT reserved2)
{
    WCHAR *fileW = strdupAtoW(file);
    BOOL ret = SetupAddToDiskSpaceListW(handle, fileW, size, op, reserved1, reserved2);
#ifdef __LIBERNT__
    HeapFree(GetProcessHeap(), 0, fileW);
#else
    free(fileW);
#endif
    return ret;
}

/***********************************************************************
*		SetupAddToDiskSpaceListW  (SETUPAPI.@)
*/
BOOL WINAPI SetupAddToDiskSpaceListW(HDSKSPC handle, const WCHAR *file,
        LONGLONG size, UINT op, void *reserved1, UINT reserved2)
{
    struct disk_space_list *list = handle;
    WIN32_FILE_ATTRIBUTE_DATA attr;
    WCHAR *full_path;
    DWORD len;

    TRACE("handle %p, file %s, size %I64d, op %#x, reserved1 %p, reserved2 %#x.\n",
            handle, debugstr_w(file), size, op, reserved1, reserved2);

    size = get_aligned_size(size);

    if (op != FILEOP_COPY && op != FILEOP_DELETE)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    if (op == FILEOP_DELETE)
        size = 0;

    if (!(len = GetFullPathNameW(file, 0, NULL, NULL)))
    {
        SetLastError(ERROR_INVALID_NAME);
        return FALSE;
    }
    full_path = malloc(len * sizeof(WCHAR));
#ifdef __LIBERNT__
    if (!full_path)
        RaiseException(STATUS_NO_MEMORY, EXCEPTION_NONCONTINUABLE, 0, NULL);
#endif
    GetFullPathNameW(file, len, full_path, NULL);

    if (!ascii_isalpha(full_path[0]) || full_path[1] != ':' || full_path[len - 2] == '\\')
    {
        free(full_path);
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    if (!(list->flags & SPDSL_IGNORE_DISK)
            && GetFileAttributesExW(full_path, GetFileExInfoStandard, &attr)
            && !(attr.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        size -= get_aligned_size(((LONGLONG)attr.nFileSizeHigh << 32) | attr.nFileSizeLow);

    for (size_t i = 0; i < list->count; ++i)
    {
        if (!wcscmp(full_path, list->files[i].path))
        {
            if (!(op == FILEOP_DELETE && list->files[i].op == FILEOP_COPY))
            {
                list->files[i].op = op;
                list->files[i].size = size;
            }
            free(full_path);
            SetLastError(ERROR_SUCCESS);
            return TRUE;
        }
    }

    array_reserve((void **)&list->files, &list->capacity, list->count + 1, sizeof(*list->files));
    list->files[list->count].path = full_path;
    list->files[list->count].op = op;
    list->files[list->count].size = size;
    ++list->count;
    SetLastError(ERROR_SUCCESS);
    return TRUE;
}

#ifdef __LIBERNT__

/***********************************************************************
 *      SetupRemoveFromDiskSpaceListW (SETUPAPI.@)
 */
BOOL WINAPI SetupRemoveFromDiskSpaceListW(HDSKSPC handle, PCWSTR file, UINT op, PVOID reserved1, UINT reserved2)
{
    struct disk_space_list *list = handle;
    bool drive_found = false;
    WCHAR *full_path;
    DWORD len;

    TRACE("handle %p, file %s, op %#x.\n", handle, debugstr_w(file), op);

    if (!list)
    {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }

    if (!file || reserved1 || reserved2 || (op != FILEOP_COPY && op != FILEOP_DELETE))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    if (!(len = GetFullPathNameW(file, 0, NULL, NULL)))
    {
        SetLastError(ERROR_INVALID_NAME);
        return FALSE;
    }
    if (!(full_path = malloc(len * sizeof(WCHAR))))
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    GetFullPathNameW(file, len, full_path, NULL);

    for (size_t i = 0; i < list->count; ++i)
    {
        if (towlower(full_path[0]) != towlower(list->files[i].path[0]))
            continue;
        drive_found = true;
        if (list->files[i].op != op || lstrcmpiW(full_path, list->files[i].path))
            continue;

        free(list->files[i].path);
        --list->count;
        memmove(&list->files[i], &list->files[i + 1], (list->count - i) * sizeof(*list->files));
        free(full_path);
        SetLastError(ERROR_SUCCESS);
        return TRUE;
    }

    free(full_path);
    SetLastError(drive_found ? ERROR_INVALID_NAME : ERROR_INVALID_DRIVE);
    return TRUE;
}

/***********************************************************************
 *      SetupRemoveFromDiskSpaceListA (SETUPAPI.@)
 */
BOOL WINAPI SetupRemoveFromDiskSpaceListA(HDSKSPC handle, PCSTR file, UINT op, PVOID reserved1, UINT reserved2)
{
    WCHAR *fileW = strdupAtoW(file);
    BOOL ret;

    if (file && !fileW)
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    ret = SetupRemoveFromDiskSpaceListW(handle, fileW, op, reserved1, reserved2);
    HeapFree(GetProcessHeap(), 0, fileW);
    return ret;
}

/***********************************************************************
 *      SetupAdjustDiskSpaceListW (SETUPAPI.@)
 */
BOOL WINAPI SetupAdjustDiskSpaceListW(HDSKSPC handle, LPCWSTR drive, LONGLONG amount, PVOID reserved1, UINT reserved2)
{
    struct disk_space_list *list = handle;
    unsigned int index;

    TRACE("handle %p, drive %s, amount %I64d.\n", handle, debugstr_w(drive), amount);

    if (!list)
    {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }

    if (!drive || reserved1 || reserved2)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    if (!ascii_isalpha(drive[0]) || drive[1] != ':' || (drive[2] && (drive[2] != '\\' || drive[3])))
    {
        SetLastError(ERROR_INVALID_DRIVE);
        return FALSE;
    }

    index = get_drive_index(drive[0]);
    list->adjusted_drives |= 1u << index;
    list->adjustments[index] += amount;
    SetLastError(ERROR_SUCCESS);
    return TRUE;
}

/***********************************************************************
 *      SetupAdjustDiskSpaceListA (SETUPAPI.@)
 */
BOOL WINAPI SetupAdjustDiskSpaceListA(HDSKSPC handle, LPCSTR drive, LONGLONG amount, PVOID reserved1, UINT reserved2)
{
    WCHAR *driveW = strdupAtoW(drive);
    BOOL ret;

    if (drive && !driveW)
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    ret = SetupAdjustDiskSpaceListW(handle, driveW, amount, reserved1, reserved2);
    HeapFree(GetProcessHeap(), 0, driveW);
    return ret;
}

static WCHAR *get_line_field(INFCONTEXT *context, DWORD index)
{
    WCHAR *field;
    DWORD size;

    if (!SetupGetStringFieldW(context, index, NULL, 0, &size))
        return NULL;
    if (!(field = malloc(size * sizeof(WCHAR))))
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    if (!SetupGetStringFieldW(context, index, field, size, NULL))
    {
        free(field);
        return NULL;
    }
    return field;
}

static BOOL update_disk_space_file(HDSKSPC handle, HINF layout, const WCHAR *dir, const WCHAR *target,
                                   const WCHAR *source, UINT op, bool add)
{
    size_t dir_len = wcslen(dir), size = dir_len + wcslen(target) + 2;
    DWORD file_size = 0;
    WCHAR *path;
    BOOL ret;

    if (add && op == FILEOP_COPY && !SetupGetSourceFileSizeW(layout, NULL, source, NULL, &file_size, 0))
        return FALSE;

    if (!(path = malloc(size * sizeof(WCHAR))))
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    swprintf(path, size, L"%s%s%s", dir, dir_len && dir[dir_len - 1] == '\\' ? L"" : L"\\", target);
    if (add)
        ret = SetupAddToDiskSpaceListW(handle, path, file_size, op, NULL, 0);
    else
        ret = SetupRemoveFromDiskSpaceListW(handle, path, op, NULL, 0);
    free(path);
    return ret;
}

static WCHAR *get_section_target_dir(HINF layout, HINF list, const WCHAR *section)
{
    HINF dirs = SetupGetLineCountW(list, L"DestinationDirs") > 0 ? list : layout;
    WCHAR *dir;
    DWORD size;

    if (!SetupGetTargetPathW(dirs, NULL, section, NULL, 0, &size))
        return NULL;
    if (!(dir = malloc(size * sizeof(WCHAR))))
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    if (!SetupGetTargetPathW(dirs, NULL, section, dir, size, NULL))
    {
        free(dir);
        return NULL;
    }
    return dir;
}

static BOOL update_disk_space_section(HDSKSPC handle, HINF layout, HINF list, const WCHAR *section, UINT op, bool add)
{
    WCHAR *dir, *target, *source;
    INFCONTEXT context;
    BOOL ret = TRUE;

    if (!handle || !layout || layout == INVALID_HANDLE_VALUE)
    {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    if (!section || (op != FILEOP_COPY && op != FILEOP_DELETE))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!list)
        list = layout;

    if (!SetupFindFirstLineW(list, section, NULL, &context))
    {
        if (!SetupGetLineCountW(list, section))
        {
            SetLastError(ERROR_SUCCESS);
            return TRUE;
        }
        SetLastError(ERROR_SECTION_NOT_FOUND);
        return FALSE;
    }

    if (!(dir = get_section_target_dir(layout, list, section)))
        return FALSE;

    do
    {
        if (!(target = get_line_field(&context, 1)))
        {
            ret = FALSE;
            break;
        }
        source = get_line_field(&context, 2);
        ret = update_disk_space_file(handle, layout, dir, target, source && *source ? source : target, op, add);
        free(source);
        free(target);
    } while (ret && SetupFindNextLine(&context, &context));

    free(dir);
    if (ret)
        SetLastError(ERROR_SUCCESS);
    return ret;
}

static BOOL update_disk_space_directive(HDSKSPC handle, HINF inf, HINF layout, const WCHAR *section,
                                        const WCHAR *directive, UINT op, bool add)
{
    INFCONTEXT context;
    WCHAR *field, *dir;
    DWORD count, i;
    BOOL ret = TRUE, found;

    for (found = SetupFindFirstLineW(inf, section, directive, &context); ret && found;
         found = SetupFindNextMatchLineW(&context, directive, &context))
    {
        count = SetupGetFieldCount(&context);
        for (i = 1; ret && i <= count; i++)
        {
            if (!(field = get_line_field(&context, i)))
                return FALSE;
            if (field[0] == '@' && op == FILEOP_COPY)
            {
                dir = get_section_target_dir(layout, inf, L"DefaultDestDir");
                ret = dir && update_disk_space_file(handle, layout, dir, field + 1, field + 1, op, add);
                free(dir);
            }
            else if (field[0])
                ret = update_disk_space_section(handle, layout, inf, field, op, add);
            free(field);
        }
    }
    return ret;
}

static BOOL update_disk_space_install_section(HDSKSPC handle, HINF inf, HINF layout, const WCHAR *section, bool add)
{
    if (!handle || !inf || inf == INVALID_HANDLE_VALUE)
    {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    if (!section)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (SetupGetLineCountW(inf, section) < 0)
    {
        SetLastError(ERROR_SECTION_NOT_FOUND);
        return FALSE;
    }
    if (!layout)
        layout = inf;

    if (!update_disk_space_directive(handle, inf, layout, section, L"DelFiles", FILEOP_DELETE, add) ||
        !update_disk_space_directive(handle, inf, layout, section, L"CopyFiles", FILEOP_COPY, add))
        return FALSE;
    SetLastError(ERROR_SUCCESS);
    return TRUE;
}

/***********************************************************************
 *      SetupAddSectionToDiskSpaceListW (SETUPAPI.@)
 */
BOOL WINAPI SetupAddSectionToDiskSpaceListW(HDSKSPC handle, HINF inf, HINF list, PCWSTR section, UINT op,
                                            PVOID reserved1, UINT reserved2)
{
    TRACE("handle %p, inf %p, list %p, section %s, op %#x.\n", handle, inf, list, debugstr_w(section), op);

    if (reserved1 || reserved2)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    return update_disk_space_section(handle, inf, list, section, op, true);
}

/***********************************************************************
 *      SetupAddSectionToDiskSpaceListA (SETUPAPI.@)
 */
BOOL WINAPI SetupAddSectionToDiskSpaceListA(HDSKSPC handle, HINF inf, HINF list, PCSTR section, UINT op,
                                            PVOID reserved1, UINT reserved2)
{
    WCHAR *sectionW = strdupAtoW(section);
    BOOL ret;

    if (section && !sectionW)
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    ret = SetupAddSectionToDiskSpaceListW(handle, inf, list, sectionW, op, reserved1, reserved2);
    HeapFree(GetProcessHeap(), 0, sectionW);
    return ret;
}

/***********************************************************************
 *      SetupRemoveSectionFromDiskSpaceListW (SETUPAPI.@)
 */
BOOL WINAPI SetupRemoveSectionFromDiskSpaceListW(HDSKSPC handle, HINF inf, HINF list, PCWSTR section, UINT op,
                                                 PVOID reserved1, UINT reserved2)
{
    TRACE("handle %p, inf %p, list %p, section %s, op %#x.\n", handle, inf, list, debugstr_w(section), op);

    if (reserved1 || reserved2)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    return update_disk_space_section(handle, inf, list, section, op, false);
}

/***********************************************************************
 *      SetupRemoveSectionFromDiskSpaceListA (SETUPAPI.@)
 */
BOOL WINAPI SetupRemoveSectionFromDiskSpaceListA(HDSKSPC handle, HINF inf, HINF list, PCSTR section, UINT op,
                                                 PVOID reserved1, UINT reserved2)
{
    WCHAR *sectionW = strdupAtoW(section);
    BOOL ret;

    if (section && !sectionW)
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    ret = SetupRemoveSectionFromDiskSpaceListW(handle, inf, list, sectionW, op, reserved1, reserved2);
    HeapFree(GetProcessHeap(), 0, sectionW);
    return ret;
}

/***********************************************************************
 *      SetupAddInstallSectionToDiskSpaceListW (SETUPAPI.@)
 */
BOOL WINAPI SetupAddInstallSectionToDiskSpaceListW(HDSKSPC handle, HINF inf, HINF layout, PCWSTR section,
                                                   PVOID reserved1, UINT reserved2)
{
    TRACE("handle %p, inf %p, layout %p, section %s.\n", handle, inf, layout, debugstr_w(section));

    if (reserved1 || reserved2)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    return update_disk_space_install_section(handle, inf, layout, section, true);
}

/***********************************************************************
 *      SetupAddInstallSectionToDiskSpaceListA (SETUPAPI.@)
 */
BOOL WINAPI SetupAddInstallSectionToDiskSpaceListA(HDSKSPC handle, HINF inf, HINF layout, PCSTR section,
                                                   PVOID reserved1, UINT reserved2)
{
    WCHAR *sectionW = strdupAtoW(section);
    BOOL ret;

    if (section && !sectionW)
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    ret = SetupAddInstallSectionToDiskSpaceListW(handle, inf, layout, sectionW, reserved1, reserved2);
    HeapFree(GetProcessHeap(), 0, sectionW);
    return ret;
}

/***********************************************************************
 *      SetupRemoveInstallSectionFromDiskSpaceListW (SETUPAPI.@)
 */
BOOL WINAPI SetupRemoveInstallSectionFromDiskSpaceListW(HDSKSPC handle, HINF inf, HINF layout, PCWSTR section,
                                                        PVOID reserved1, UINT reserved2)
{
    TRACE("handle %p, inf %p, layout %p, section %s.\n", handle, inf, layout, debugstr_w(section));

    if (reserved1 || reserved2)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    return update_disk_space_install_section(handle, inf, layout, section, false);
}

/***********************************************************************
 *      SetupRemoveInstallSectionFromDiskSpaceListA (SETUPAPI.@)
 */
BOOL WINAPI SetupRemoveInstallSectionFromDiskSpaceListA(HDSKSPC handle, HINF inf, HINF layout, PCSTR section,
                                                        PVOID reserved1, UINT reserved2)
{
    WCHAR *sectionW = strdupAtoW(section);
    BOOL ret;

    if (section && !sectionW)
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    ret = SetupRemoveInstallSectionFromDiskSpaceListW(handle, inf, layout, sectionW, reserved1, reserved2);
    HeapFree(GetProcessHeap(), 0, sectionW);
    return ret;
}

#endif /* __LIBERNT__ */
