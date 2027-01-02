/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A device map answers for the drive letters its directory had before the map, and for no others
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "ntos/ob/obsymlink.c"
#include "ntos/ob/obdevmap.c"
#include "drive_object.h"
#include <hostrt.h>

#define DRIVE(Letter) ((Letter) - 'A')
#define BIT(Letter) (1u << DRIVE(Letter))

typedef struct DECLSPEC_ALIGN(16) _NAMED_OBJECT
{
    OBJECT_HEADER_NAME_INFO NameInfo;
    OBJECT_HEADER Header;
    /* The body starts at the end of the header */
    UCHAR Body[sizeof(DEVICE_OBJECT) + sizeof(OBJECT_DIRECTORY) + sizeof(OBJECT_SYMBOLIC_LINK)];
    OBJECT_DIRECTORY_ENTRY Entry;
    WCHAR Name[24], Target[40];
} NAMED_OBJECT, *PNAMED_OBJECT;

static OBJECT_TYPE Types[4];
POBJECT_TYPE ObTypeIndexTable[256] = { NULL, NULL, &Types[1], &Types[2], &Types[3] };
static NAMED_OBJECT SystemDir, PrivateDir, DeviceDir, LiveDisk, TargetDisk, Cd;
static EPROCESS Process;

#define BODY(Object) ((PVOID)&(Object)->Header.Body)

KGUARDED_MUTEX ObpDeviceMapLock;
PDEVICE_MAP ObSystemDeviceMap;
ULONG ObpLUIDDeviceMapsEnabled;
UCHAR ObHeaderCookie = 0x5A;
POBJECT_TYPE ObpDirectoryObjectType = &Types[1], IoDeviceObjectType = &Types[3];

/* A link that goes away while its type is worked out: run once, outside the lock */
static void (*DuringResolve)(void);

static PNAMED_OBJECT FromBody(PVOID Body) { return CONTAINING_RECORD(Body, NAMED_OBJECT, Header.Body); }

LONG_PTR FASTCALL ObfReferenceObject(PVOID Object) { return ++OBJECT_TO_OBJECT_HEADER(Object)->PointerCount; }

LONG_PTR FASTCALL
ObfDereferenceObject(PVOID Object)
{
    LONG_PTR Count = --OBJECT_TO_OBJECT_HEADER(Object)->PointerCount;

    HOST_CHECK_MSG(Count >= 1, "a reference too many is given back");
    HOST_CHECK_MSG(ObpDeviceMapLock.Owner == NULL, "an object may be destroyed under the device map lock");
    return Count;
}

PVOID FASTCALL
ObFastReplaceObject(PEX_FAST_REF FastRef, PVOID Object)
{
    PVOID Previous = FastRef->Object;

    FastRef->Object = Object;
    return Previous;
}

PVOID FASTCALL ObFastReferenceObject(PEX_FAST_REF FastRef) { return FastRef->Object; }
PVOID FASTCALL ObFastReferenceObjectLocked(PEX_FAST_REF FastRef) { return FastRef->Object; }
VOID NTAPI ObMakeTemporaryObject(PVOID Object) { }
VOID NTAPI ObpSetPermanentObject(PVOID Object, BOOLEAN Permanent) { }

NTSTATUS NTAPI
ObReferenceObjectByHandle(HANDLE Handle, ACCESS_MASK Access, POBJECT_TYPE Type, KPROCESSOR_MODE Mode, PVOID *Object,
                          POBJECT_HANDLE_INFORMATION Information)
{
    *Object = Handle;
    ObfReferenceObject(Handle);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI
ObReferenceObjectByName(PUNICODE_STRING Path, ULONG Attributes, PACCESS_STATE State, ACCESS_MASK Access,
                        POBJECT_TYPE Type, KPROCESSOR_MODE Mode, PVOID Context, PVOID *Object)
{
    void (*Hook)(void) = DuringResolve;

    HOST_CHECK_MSG(ObpDeviceMapLock.Owner == NULL, "a target is resolved under the device map lock");
    DuringResolve = NULL;
    if (Hook) Hook();
    *Object = BODY(&DeviceDir);
    ObfReferenceObject(*Object);
    return STATUS_SUCCESS;
}

PVOID NTAPI
ObpLookupEntryDirectory(POBJECT_DIRECTORY Directory, PUNICODE_STRING Name, ULONG Attributes, BOOLEAN Shadow,
                        POBP_LOOKUP_CONTEXT Context)
{
    POBJECT_DIRECTORY_ENTRY Entry;
    ULONG i;

    for (i = 0; i < NUMBER_HASH_BUCKETS; i++)
        for (Entry = Directory->HashBuckets[i]; Entry; Entry = Entry->ChainLink)
            if (RtlEqualUnicodeString(&FromBody(Entry->Object)->NameInfo.Name, Name, TRUE)) return Entry->Object;
    return NULL;
}

static void
SetString(PUNICODE_STRING String, PWCHAR Buffer, const char *Text)
{
    size_t i, Length = strlen(Text);

    for (i = 0; i < Length; i++) Buffer[i] = Text[i];
    String->Buffer = Buffer;
    String->Length = String->MaximumLength = (USHORT)(Length * sizeof(WCHAR));
}

static void
Make(PNAMED_OBJECT Object, UCHAR Type, const char *Name)
{
    memset(Object, 0, sizeof(*Object));
    Object->Header.InfoMask = OBP_NAME_INFO_MASK;
    Object->Header.PointerCount = 1;
    Object->Header.TypeIndex = Type ^ ObpTypeIndexMask(&Object->Header);
    Object->NameInfo.QueryReferences = 1;
    SetString(&Object->NameInfo.Name, Object->Name, Name);
}

static void
Insert(PNAMED_OBJECT Directory, PNAMED_OBJECT Object)
{
    POBJECT_DIRECTORY Body = BODY(Directory);
    POBJECT_DIRECTORY_ENTRY *Bucket = &Body->HashBuckets[Object->Name[0] % NUMBER_HASH_BUCKETS];

    Object->Entry.Object = BODY(Object);
    Object->Entry.ChainLink = *Bucket;
    *Bucket = &Object->Entry;
    Object->NameInfo.Directory = Body;
}

/* As the name deletion does it: the entry first, the drive letter after */
static void
Unlink(PNAMED_OBJECT Object)
{
    POBJECT_DIRECTORY_ENTRY *Link = &Object->NameInfo.Directory->HashBuckets[Object->Name[0] % NUMBER_HASH_BUCKETS];

    while (*Link != &Object->Entry) Link = &(*Link)->ChainLink;
    *Link = Object->Entry.ChainLink;
}

static void Delete(PNAMED_OBJECT Object) { Unlink(Object); ObpDeleteSymbolicLinkName(BODY(Object)); }

static void
NewLink(PNAMED_OBJECT Directory, PNAMED_OBJECT Link, const char *Name, const char *Target)
{
    Make(Link, 3, Name);
    SetString(&((POBJECT_SYMBOLIC_LINK)BODY(Link))->LinkTarget, Link->Target, Target);
    Insert(Directory, Link);
}

static void Create(PNAMED_OBJECT Directory, PNAMED_OBJECT Link, const char *Name, const char *Target)
{
    NewLink(Directory, Link, Name, Target);
    ObpCreateSymbolicLinkName(BODY(Link));
}

static void
NewDevice(PNAMED_OBJECT Device, const char *Name, DEVICE_TYPE Type)
{
    Make(Device, 4, Name);
    ((PDEVICE_OBJECT)BODY(Device))->DeviceType = Type;
    Insert(&DeviceDir, Device);
}

static PDEVICE_MAP Current(void) { return ExGetObjectFastReference(Process.DeviceMap); }

static PVOID
Drive(PDEVICE_MAP Map, const char *Path)
{
    UNICODE_STRING Name;
    WCHAR Buffer[32];

    SetString(&Name, Buffer, Path);
    return ObpReferenceDriveObject(Map, &Name);
}

static BOOLEAN
Local(char Letter)
{
    BOOLEAN Mapped = 2;

    HOST_CHECK(ObIsDosDeviceLocallyMapped(DRIVE(Letter) + 1, &Mapped) == STATUS_SUCCESS);
    return Mapped;
}

static PDEVICE_MAP
Attach(void)
{
    HOST_CHECK(ObSetDeviceMap(&Process, BODY(&PrivateDir)) == STATUS_SUCCESS);
    return Current();
}

static NAMED_OBJECT LiveLink, First, Second, Third, Fourth;
static void DeleteFirst(void) { Delete(&First); }
static void DropMap(void) { ObDereferenceDeviceMap(&Process); }

static void
Fresh(void)
{
    HOST_CHECK(Current() == NULL && !Local('C') && !Local('D') && !Local('Z'));
    Make(&PrivateDir, 2, "");
}

int main(void)
{
    PDEVICE_MAP Map;

    Types[1].Index = 2; Types[2].Index = 3; Types[3].Index = 4;
    ObpSymbolicLinkObjectType = &Types[2];
    KeInitializeGuardedMutex(&ObpDeviceMapLock);
    Make(&DeviceDir, 2, "Device");
    NewDevice(&LiveDisk, "Live", FILE_DEVICE_DISK);
    NewDevice(&TargetDisk, "Target", FILE_DEVICE_DISK);
    NewDevice(&Cd, "Cd", FILE_DEVICE_CD_ROM);

    /* The running system and its own C: */
    Make(&SystemDir, 2, "GLOBAL??");
    HOST_CHECK(ObSetDirectoryDeviceMap(&Map, BODY(&SystemDir)) == STATUS_SUCCESS);
    ObSystemDeviceMap = Map;
    Create(&SystemDir, &LiveLink, "C:", "\\Device\\Live");
    ObpKeepDriveObject(BODY(&LiveLink));
    HOST_CHECK(Map->DriveMap == BIT('C') && Map->DriveType[DRIVE('C')] == DOSDEVICE_DRIVE_FIXED);
    HOST_CHECK(Drive(Map, "C:\\x") == BODY(&LiveDisk) && !Local('C'));

    /* Without a link of its own, a map goes to the drive of the system */
    Fresh();
    Map = Attach();
    HOST_CHECK(Map->DriveMap == 0 && Drive(Map, "C:\\x") == BODY(&LiveDisk));
    DropMap();

    /* Links from before the map: a drive, a CD in lower case, a name that is no drive, an object that is no link */
    Fresh();
    NewLink(&PrivateDir, &First, "C:", "\\Device\\Target");
    NewLink(&PrivateDir, &Second, "d:", "\\Device\\Cd");
    NewLink(&PrivateDir, &Third, "CC:", "\\Device\\Target");
    Make(&Fourth, 2, "Z:");
    Insert(&PrivateDir, &Fourth);
    Map = Attach();
    HOST_CHECK_MSG(Drive(Map, "C:\\x") != BODY(&LiveDisk), "a path on C: goes to the running system");
    HOST_CHECK(Map->DriveMap == (BIT('C') | BIT('D')));
    HOST_CHECK(Map->DriveType[DRIVE('C')] == DOSDEVICE_DRIVE_FIXED && Map->DriveType[DRIVE('D')] == DOSDEVICE_DRIVE_CDROM);
    HOST_CHECK(Local('C') && Local('D') && !Local('Z'));
    HOST_CHECK(First.Header.PointerCount == 1 && Second.Header.PointerCount == 1);
    ObpKeepDriveObject(BODY(&First));
    HOST_CHECK(Drive(Map, "C:\\x") == BODY(&TargetDisk));

    /* A second process on the same directory shares the map, and nothing counts twice */
    HOST_CHECK(ObSetDeviceMap(&Process, BODY(&PrivateDir)) == STATUS_SUCCESS && Current() == Map);
    HOST_CHECK(ObpLocalDriveCount[DRIVE('C')] == 1 && Drive(Map, "C:\\x") == BODY(&TargetDisk));

    /* A deleted link leaves the letter to the system again */
    Delete(&First);
    HOST_CHECK(Map->DriveMap == BIT('D') && !Local('C') && TargetDisk.Header.PointerCount == 1);
    HOST_CHECK(Drive(Map, "C:\\x") == BODY(&LiveDisk));

    /* The name is used again before the old link is done with: the new link keeps the letter, not the old device */
    Create(&PrivateDir, &First, "C:", "\\Device\\Target");
    ObpKeepDriveObject(BODY(&First));
    Unlink(&First);
    Create(&PrivateDir, &Fourth, "C:", "\\Device\\Cd");
    HOST_CHECK(Drive(Map, "C:\\x") == NULL && TargetDisk.Header.PointerCount == 1);
    ObpKeepDriveObject(BODY(&First));
    HOST_CHECK(Drive(Map, "C:\\x") == NULL && TargetDisk.Header.PointerCount == 1);
    ObpDeleteSymbolicLinkName(BODY(&First));
    HOST_CHECK((Map->DriveMap & BIT('C')) && Map->DriveType[DRIVE('C')] == DOSDEVICE_DRIVE_CDROM && Local('C'));

    /* The map goes and the directory gets a new one */
    DropMap();
    HOST_CHECK(((POBJECT_DIRECTORY)BODY(&PrivateDir))->DeviceMap == NULL && !Local('C') && !Local('D'));
    Map = Attach();
    HOST_CHECK(Map->DriveMap == (BIT('C') | BIT('D')) && Local('C') && ObpLocalDriveCount[DRIVE('C')] == 1);
    Delete(&Fourth);
    Delete(&Second);
    HOST_CHECK(Map->DriveMap == 0);
    DropMap();

    /* A link deleted while there is no map has nothing to take back from the next one */
    Fresh();
    NewLink(&PrivateDir, &First, "C:", "\\Device\\Target");
    Attach();
    DropMap();
    Unlink(&First);
    Map = Attach();
    ObpDeleteSymbolicLinkName(BODY(&First));
    HOST_CHECK(Map->DriveMap == 0 && !Local('C'));
    DropMap();

    /* The link, or the map, goes while the type is being worked out */
    Fresh();
    NewLink(&PrivateDir, &First, "C:", "\\Device\\Target");
    DuringResolve = DeleteFirst;
    Map = Attach();
    HOST_CHECK(Map->DriveMap == 0 && Map->DriveType[DRIVE('C')] == DOSDEVICE_DRIVE_UNKNOWN && !Local('C'));
    DuringResolve = DeleteFirst;
    Create(&PrivateDir, &First, "C:", "\\Device\\Target");
    HOST_CHECK(Map->DriveMap == 0 && !Local('C'));
    DuringResolve = DropMap;
    Create(&PrivateDir, &First, "C:", "\\Device\\Target");
    HOST_CHECK(Current() == NULL && !Local('C'));

    return HOST_CHECK_DONE();
}
