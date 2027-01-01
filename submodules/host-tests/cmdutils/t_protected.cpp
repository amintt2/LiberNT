/*
 * PROJECT:     LiberNT Host Tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Tests which folders lntget takes for an installer that an administrator starts
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <cstdio>
#include "base/applications/cmdutils/lntget/protected.hpp"

using namespace lntget;

static int g_Failures;

#define CHECK(Condition) \
    do { if (!(Condition)) { std::printf("%s:%d: %s\n", __FILE__, __LINE__, #Condition); g_Failures++; } } while (0)

int
main(void)
{
    static const wchar_t Administrators[] = L"S-1-5-32-544", System[] = L"S-1-5-18", Users[] = L"S-1-5-32-545", Everyone[] = L"S-1-1-0",
                         User[] = L"S-1-5-21-1-2-3-1001", OwnerRights[] = L"S-1-3-4";
    const Grant Full{Administrators, 0x1F01FF}, FullSystem{System, 0x1F01FF}, Read{Users, 0x1200A9};

    CHECK(OnlyAdministratorsWrite(Administrators, {Full, FullSystem, Read, {OwnerRights, 0x20000}}));
    CHECK(OnlyAdministratorsWrite(System, {FullSystem, {Everyone, 0xA0000000}}));
    CHECK(OnlyAdministratorsWrite(Administrators, {}));
    CHECK(!OnlyAdministratorsWrite(User, {Full, FullSystem, Read}));
    CHECK(!OnlyAdministratorsWrite(L"", {Full}));
    CHECK(!OnlyAdministratorsWrite(L"S-1-5-32-5440", {Full}));
    CHECK(!OnlyAdministratorsWrite(Administrators, {Full, {L"", 2}}));
    /* Add a file, add a folder, attributes, delete a child, delete, permissions, owner, generic write and all */
    for (const unsigned long Access : {0x2ul, 0x4ul, 0x10ul, 0x40ul, 0x100ul, 0x10000ul, 0x40000ul, 0x80000ul, 0x40000000ul, 0x10000000ul, 0x2000000ul})
    {
        CHECK(!OnlyAdministratorsWrite(Administrators, {Full, Read, {Users, 0x1200A9 | Access}}));
        CHECK(!OnlyAdministratorsWrite(Administrators, {{User, Access}, Full}));
        CHECK(OnlyAdministratorsWrite(Administrators, {{System, Access}}));
    }
    std::printf("%d failures\n", g_Failures);
    return g_Failures != 0;
}
