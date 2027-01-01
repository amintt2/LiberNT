/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     The mount manager device lets everybody ask and only administrators change
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "drivers/storage/mountmgr/mountmgr.c"
#include <hostrt.h>

UNICODE_STRING DeviceMount = RTL_CONSTANT_STRING(MOUNTMGR_DEVICE_NAME);
PWSTR DatabasePath = L"\\Registry\\Machine\\System\\MountedDevices";
static BOOLEAN Created, Secured;

NTSTATUS NTAPI RtlCreateRegistryKey(ULONG RelativeTo, PWSTR Path)
{
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI IoCreateDevice(PDRIVER_OBJECT Driver, ULONG ExtensionSize, PUNICODE_STRING Name, DEVICE_TYPE Type,
                              ULONG Characteristics, BOOLEAN Exclusive, PDEVICE_OBJECT *Device)
{
    Created = TRUE;
    return STATUS_INSUFFICIENT_RESOURCES;
}

static PWCHAR Find(PWCHAR Text, WCHAR Character)
{
    while (*Text && *Text != Character)
        Text++;
    return *Text ? Text : NULL;
}

/* Returns the rights an entry gives, 0 without one */
static PCWSTR RightsOf(PCUNICODE_STRING Sddl, PCWSTR Sid, PULONG Length)
{
    static WCHAR Text[256];
    PWCHAR Entry, End, Rights;

    HOST_CHECK(Sddl->Length < sizeof(Text));
    RtlZeroMemory(Text, sizeof(Text));
    RtlCopyMemory(Text, Sddl->Buffer, Sddl->Length);
    for (Entry = Text; (Entry = Find(Entry, L'(')) != NULL; Entry = End)
    {
        End = Find(Entry, L')');
        HOST_CHECK(End != NULL && Entry[1] == L'A' && Entry[2] == L';' && Entry[3] == L';');
        if (End == NULL)
            break;
        if (End[-1] == Sid[1] && End[-2] == Sid[0])
        {
            Rights = Entry + 4;
            *Length = (ULONG)(Find(Rights, L';') - Rights);
            return Rights;
        }
    }
    *Length = 0;
    return NULL;
}

static BOOLEAN Gives(PCUNICODE_STRING Sddl, PCWSTR Sid, PCWSTR Right)
{
    ULONG Length, Index;
    PCWSTR Rights = RightsOf(Sddl, Sid, &Length);

    for (Index = 0; Index + 1 < Length; Index += 2)
    {
        if (Rights[Index] == Right[0] && Rights[Index + 1] == Right[1])
            return TRUE;
    }
    return FALSE;
}

NTSTATUS NTAPI WdmlibIoCreateDeviceSecure(PDRIVER_OBJECT Driver, ULONG ExtensionSize, PUNICODE_STRING Name,
                                          DEVICE_TYPE Type, ULONG Characteristics, BOOLEAN Exclusive,
                                          PCUNICODE_STRING Sddl, LPCGUID Class, PDEVICE_OBJECT *Device)
{
    static const PCWSTR Everybody[] = { L"WD", L"RC" };
    static const PCWSTR Managers[] = { L"SY", L"BA" };
    ULONG Index, Length;

    Secured = TRUE;
    HOST_CHECK(Name == &DeviceMount && ExtensionSize == sizeof(DEVICE_EXTENSION) && !Exclusive);
    HOST_CHECK_MSG(Characteristics & FILE_DEVICE_SECURE_OPEN, "a name behind the device is not checked");
    HOST_CHECK(Sddl->Length > 4 * sizeof(WCHAR) && RtlCompareMemory(Sddl->Buffer, L"D:P(", 8) == 8);
    for (Index = 0; Index < RTL_NUMBER_OF(Everybody); Index++)
    {
        RightsOf(Sddl, Everybody[Index], &Length);
        HOST_CHECK(Gives(Sddl, Everybody[Index], L"GR") && Gives(Sddl, Everybody[Index], L"GX"));
        HOST_CHECK_MSG(Length == 4, "%s: more than reading", Index ? "restricted" : "everybody");
    }
    for (Index = 0; Index < RTL_NUMBER_OF(Managers); Index++)
        HOST_CHECK(Gives(Sddl, Managers[Index], L"GA"));
    return STATUS_INSUFFICIENT_RESOURCES;
}

int main(void)
{
    static DRIVER_OBJECT Driver;
    UNICODE_STRING Path = RTL_CONSTANT_STRING(L"\\Registry\\Machine\\System\\Test");

    HOST_CHECK(DriverEntry(&Driver, &Path) == STATUS_INSUFFICIENT_RESOURCES);
    HOST_CHECK_MSG(Secured && !Created, "the device has the default security, which lets everybody write");
    return HOST_CHECK_DONE();
}
