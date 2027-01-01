/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests DnsAcquireContextHandle and DnsReleaseContextHandle
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <winsock2.h>
#include <windns.h>
#include <apitest.h>

START_TEST(ContextHandle)
{
    HANDLE First = NULL, Second = NULL;

    ok_long(DnsAcquireContextHandle_W(TRUE, NULL, &First), ERROR_SUCCESS);
    ok(First != NULL, "No handle\n");
    ok_long(DnsAcquireContextHandle_A(FALSE, NULL, &Second), ERROR_SUCCESS);
    ok(Second != NULL && Second != First, "Handle %p, first handle %p\n", Second, First);
    if (First)
        DnsReleaseContextHandle(First);
    if (Second)
        DnsReleaseContextHandle(Second);
}
