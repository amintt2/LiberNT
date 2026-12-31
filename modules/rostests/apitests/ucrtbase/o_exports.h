/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Run the same checks on a CRT function and on its _o_ export
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#define _CRT_OBSOLETE_NO_WARNINGS
#define _CRT_NONSTDC_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS

#include <apitest.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

static FARPROC GetCrtExport(const char *Name)
{
    FARPROC Function = GetProcAddress(GetModuleHandleW(L"ucrtbase.dll"), Name);

    ok(Function != NULL, "%s is not exported\n", Name);
    return Function;
}

static __inline void __cdecl IgnoreInvalidParameter(const wchar_t *Expression, const wchar_t *Function,
                                           const wchar_t *File, unsigned int Line, uintptr_t Reserved)
{
}

/*
 * Runs the statements with pfn and Name set to each of the two exports in turn.
 * No public source describes the _o_ exports. The tests assume that they do the same as the function they are named after.
 */
#define BOTH_TYPE(Type, Base, Twin, ...) \
    do \
    { \
        const char *const Names_[] = { Base, Twin }; \
        unsigned int Index_; \
        for (Index_ = 0; Index_ < 2; Index_++) \
        { \
            const char *Name = Names_[Index_]; \
            __typeof__(Type) pfn = (Type)GetCrtExport(Name); \
            if (pfn) \
            { \
                __VA_ARGS__; \
            } \
        } \
    } while (0)

#define BOTH(Function, Base, Twin, ...) BOTH_TYPE(__typeof__(&Function), Base, Twin, __VA_ARGS__)

#undef ok_int
#define ok_int(Expression, Expected) \
    do \
    { \
        long long Value_ = (long long)(Expression), Expected_ = (long long)(Expected); \
        ok(Value_ == Expected_, "%s: %s is %I64d, expected %I64d\n", Name, #Expression, Value_, Expected_); \
    } while (0)

#define ok_a(Expression, Expected) \
    do \
    { \
        const char *Value_ = (const char *)(Expression), *Expected_ = (const char *)(Expected); \
        ok(Value_ && !strcmp(Value_, Expected_), "%s: %s is \"%s\", expected \"%s\"\n", Name, #Expression, Value_ ? Value_ : "(null)", Expected_); \
    } while (0)

#define ok_w(Expression, Expected) \
    do \
    { \
        const wchar_t *Value_ = (Expression), *Expected_ = (Expected); \
        ok(Value_ && !wcscmp(Value_, Expected_), "%s: %s is \"%ls\", expected \"%ls\"\n", Name, #Expression, Value_ ? Value_ : L"(null)", Expected_); \
    } while (0)

#define ok_ptr_eq(Expression, Expected) \
    do \
    { \
        const void *Value_ = (const void *)(Expression), *Expected_ = (const void *)(Expected); \
        ok(Value_ == Expected_, "%s: %s is %p, expected %p\n", Name, #Expression, Value_, Expected_); \
    } while (0)
