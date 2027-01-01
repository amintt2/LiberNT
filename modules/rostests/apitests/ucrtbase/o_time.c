/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the time functions of ucrtbase and their _o_ exports
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "o_exports.h"
#include <locale.h>
#include <stdio.h>
#include <sys/timeb.h>
#include <time.h>
#include <wchar.h>
#include "o_state.h"

/*
 * No public source describes these functions, so their expectations are not verified: _Getdays, _Getmonths, _Gettnames, _Strftime and their wide forms,
 * __daylight, __dstbias, __timezone, __tzname, _getsystime.
 */

/* 1000000000 seconds after 1970 is Sunday 2001-09-09 01:46:40 UTC, day 251 of the year */
#define BILLION 1000000000
#define ok_tm(Tm, Day, Hour, WeekDay, YearDay, Dst) \
    do \
    { \
        ok_int((Tm)->tm_year, 101); \
        ok_int((Tm)->tm_mon, 8); \
        ok_int((Tm)->tm_mday, Day); \
        ok_int((Tm)->tm_hour, Hour); \
        ok_int((Tm)->tm_min, 46); \
        ok_int((Tm)->tm_sec, 40); \
        ok_int((Tm)->tm_wday, WeekDay); \
        ok_int((Tm)->tm_yday, YearDay); \
        ok_int((Tm)->tm_isdst > 0, Dst); \
    } while (0)

typedef void *(__cdecl *GETNAMES)(void);
typedef size_t (__cdecl *STRFTIME)(char *, size_t, const char *, const struct tm *, void *);
typedef size_t (__cdecl *WCSFTIME)(wchar_t *, size_t, const wchar_t *, const struct tm *, void *);
typedef char *(__cdecl *GETTEXT)(void);
typedef wchar_t *(__cdecl *WGETTEXT)(void);

static struct tm Billion;
static _locale_t CLocale;
static ULONGLONG StartSecond;

static ULONGLONG LocalSeconds(void)
{
    SYSTEMTIME Now;
    FILETIME FileTime;

    GetLocalTime(&Now);
    SystemTimeToFileTime(&Now, &FileTime);
    return (((ULONGLONG)FileTime.dwHighDateTime << 32) | FileTime.dwLowDateTime) / 10000000;
}

/* The text must be that of a second between the start of the test and now */
static void CheckClock(const char *Name, const void *Text, size_t CharSize, BOOL Date)
{
    SYSTEMTIME Time;
    char Actual[9], Expected[9] = "";
    ULONGLONG Second, Stamp, Last = LocalSeconds();
    FILETIME FileTime;
    BOOL Found = FALSE;
    unsigned int i;

    for (i = 0; i < 9; i++)
        Actual[i] = CharSize == 1 ? ((const char *)Text)[i] : (char)((const wchar_t *)Text)[i];
    for (Second = StartSecond; Second <= Last && !Found; Second++)
    {
        Stamp = Second * 10000000;
        FileTime.dwLowDateTime = (DWORD)Stamp;
        FileTime.dwHighDateTime = (DWORD)(Stamp >> 32);
        FileTimeToSystemTime(&FileTime, &Time);
        if (Date)
            sprintf(Expected, "%02u/%02u/%02u", Time.wMonth, Time.wDay, Time.wYear % 100);
        else
            sprintf(Expected, "%02u:%02u:%02u", Time.wHour, Time.wMinute, Time.wSecond);
        Found = !memcmp(Actual, Expected, 9);
    }
    ok(Found, "%s: %.9s, expected %s or a little earlier\n", Name, Actual, Expected);
}
#define CheckDate(Name, Text, CharSize) CheckClock(Name, Text, CharSize, TRUE)
#define CheckTime(Name, Text, CharSize) CheckClock(Name, Text, CharSize, FALSE)

static void TestBreakDown(void)
{
    BOTH(_gmtime32, "_gmtime32", "_o__gmtime32",
        __time32_t Time = BILLION;
        struct tm *Tm = pfn(&Time);
        ok(Tm != NULL, "%s: no result\n", Name);
        if (Tm) ok_tm(Tm, 9, 1, 0, 251, 0);
        Time = -43201;
        errno = 0;
        ok_ptr_eq(pfn(&Time), NULL);
        ok_int(errno, EINVAL));
    BOTH(_gmtime32_s, "_gmtime32_s", "_o__gmtime32_s",
        __time32_t Time = BILLION;
        struct tm Tm;
        ok_int(pfn(&Tm, &Time), 0);
        ok_tm(&Tm, 9, 1, 0, 251, 0);
        Time = -43201;
        ok_int(pfn(&Tm, &Time), EINVAL);
        ok_int(Tm.tm_year, -1);
        ok_int(pfn(NULL, &Time), EINVAL));
    BOTH(_localtime32, "_localtime32", "_o__localtime32",
        __time32_t Time = BILLION;
        struct tm *Tm = pfn(&Time);
        ok(Tm != NULL, "%s: no result\n", Name);
        if (Tm) ok_tm(Tm, 8, 21, 6, 250, 1);
        errno = 0;
        ok_ptr_eq(pfn(NULL), NULL);
        ok_int(errno, EINVAL));
    BOTH(_localtime32_s, "_localtime32_s", "_o__localtime32_s",
        __time32_t Time = BILLION;
        struct tm Tm;
        ok_int(pfn(&Tm, &Time), 0);
        ok_tm(&Tm, 8, 21, 6, 250, 1);
        ok_int(pfn(&Tm, NULL), EINVAL);
        ok_int(Tm.tm_year, -1));
    BOTH(_mkgmtime32, "_mkgmtime32", "_o__mkgmtime32",
        struct tm Tm = Billion;
        ok_int(pfn(&Tm), BILLION);
        Tm.tm_mday += 31;
        Tm.tm_wday = 0;
        ok_int(pfn(&Tm), BILLION + 31 * 86400);
        ok_int(Tm.tm_mon, 9);
        ok_int(Tm.tm_mday, 10);
        ok_int(Tm.tm_wday, 3);
        Tm.tm_year = 60;
        ok_int(pfn(&Tm), -1));
    BOTH(_mktime32, "_mktime32", "_o__mktime32",
        struct tm Tm = { 40, 46, 21, 8, 8, 101, 0, 0, -1 };
        ok_int(pfn(&Tm), BILLION);
        ok_tm(&Tm, 8, 21, 6, 250, 1);
        Tm.tm_year = 60;
        errno = 0;
        ok_int(pfn(&Tm), -1);
        ok_int(errno, EINVAL));
    BOTH(_difftime32, "_difftime32", "_o__difftime32",
        ok(pfn(BILLION, 5) == 999999995.0, "%s: wrong value\n", Name);
        ok(pfn(5, 10) == -5.0, "%s: wrong value\n", Name);
        errno = 0;
        ok(pfn(-1, 10) == 0.0, "%s: a negative time counts\n", Name);
        ok_int(errno, EINVAL));
    BOTH(_ftime32_s, "_ftime32_s", "_o__ftime32_s",
        struct __timeb32 Value = { 0 };
        __time32_t Before = _time32(NULL);
        ok_int(pfn(&Value), 0);
        ok(Value.time >= Before && Value.time <= _time32(NULL), "%s: wrong time\n", Name);
        ok(Value.millitm < 1000, "%s: %u milliseconds\n", Name, Value.millitm);
        ok_int(Value.timezone, 300);
        ok_int(pfn(NULL), EINVAL));
    BOTH(_ftime32, "_ftime32", "_o__ftime32",
        struct __timeb32 Value = { 0 };
        __time32_t Before = _time32(NULL);
        pfn(&Value);
        ok(Value.time >= Before && Value.time <= _time32(NULL), "%s: wrong time\n", Name);
        ok_int(Value.timezone, 300));
    BOTH(_timespec32_get, "_timespec32_get", "_o__timespec32_get",
        struct _timespec32 Value = { 0 };
        __time32_t Before = _time32(NULL);
        ok_int(pfn(&Value, TIME_UTC), TIME_UTC);
        ok(Value.tv_sec >= Before && Value.tv_sec <= _time32(NULL), "%s: wrong time\n", Name);
        ok(Value.tv_nsec >= 0 && Value.tv_nsec < 1000000000, "%s: %ld nanoseconds\n", Name, Value.tv_nsec);
        ok_int(pfn(&Value, 99), 0));
    BOTH(_gmtime64, "_gmtime64", "_o__gmtime64",
        __time64_t Time = BILLION;
        struct tm *Tm = pfn(&Time);
        ok(Tm != NULL, "%s: no result\n", Name);
        if (Tm) ok_tm(Tm, 9, 1, 0, 251, 0);
        Time = -43201;
        errno = 0;
        ok_ptr_eq(pfn(&Time), NULL);
        ok_int(errno, EINVAL));
    BOTH(_gmtime64_s, "_gmtime64_s", "_o__gmtime64_s",
        __time64_t Time = BILLION;
        struct tm Tm;
        ok_int(pfn(&Tm, &Time), 0);
        ok_tm(&Tm, 9, 1, 0, 251, 0);
        Time = -43201;
        ok_int(pfn(&Tm, &Time), EINVAL);
        ok_int(Tm.tm_year, -1);
        ok_int(pfn(NULL, &Time), EINVAL));
    BOTH(_localtime64, "_localtime64", "_o__localtime64",
        __time64_t Time = BILLION;
        struct tm *Tm = pfn(&Time);
        ok(Tm != NULL, "%s: no result\n", Name);
        if (Tm) ok_tm(Tm, 8, 21, 6, 250, 1);
        errno = 0;
        ok_ptr_eq(pfn(NULL), NULL);
        ok_int(errno, EINVAL));
    BOTH(_localtime64_s, "_localtime64_s", "_o__localtime64_s",
        __time64_t Time = BILLION;
        struct tm Tm;
        ok_int(pfn(&Tm, &Time), 0);
        ok_tm(&Tm, 8, 21, 6, 250, 1);
        ok_int(pfn(&Tm, NULL), EINVAL);
        ok_int(Tm.tm_year, -1));
    BOTH(_mkgmtime64, "_mkgmtime64", "_o__mkgmtime64",
        struct tm Tm = Billion;
        ok_int(pfn(&Tm), BILLION);
        Tm.tm_mday += 31;
        Tm.tm_wday = 0;
        ok_int(pfn(&Tm), BILLION + 31 * 86400);
        ok_int(Tm.tm_mon, 9);
        ok_int(Tm.tm_mday, 10);
        ok_int(Tm.tm_wday, 3);
        Tm.tm_year = 60;
        ok_int(pfn(&Tm), -1));
    BOTH(_mktime64, "_mktime64", "_o__mktime64",
        struct tm Tm = { 40, 46, 21, 8, 8, 101, 0, 0, -1 };
        ok_int(pfn(&Tm), BILLION);
        ok_tm(&Tm, 8, 21, 6, 250, 1);
        Tm.tm_year = 60;
        errno = 0;
        ok_int(pfn(&Tm), -1);
        ok_int(errno, EINVAL));
    BOTH(_difftime64, "_difftime64", "_o__difftime64",
        ok(pfn(BILLION, 5) == 999999995.0, "%s: wrong value\n", Name);
        ok(pfn(5, 10) == -5.0, "%s: wrong value\n", Name);
        errno = 0;
        ok(pfn(-1, 10) == 0.0, "%s: a negative time counts\n", Name);
        ok_int(errno, EINVAL));
    BOTH(_ftime64_s, "_ftime64_s", "_o__ftime64_s",
        struct __timeb64 Value = { 0 };
        __time64_t Before = _time64(NULL);
        ok_int(pfn(&Value), 0);
        ok(Value.time >= Before && Value.time <= _time64(NULL), "%s: wrong time\n", Name);
        ok(Value.millitm < 1000, "%s: %u milliseconds\n", Name, Value.millitm);
        ok_int(Value.timezone, 300);
        ok_int(pfn(NULL), EINVAL));
    BOTH(_ftime64, "_ftime64", "_o__ftime64",
        struct __timeb64 Value = { 0 };
        __time64_t Before = _time64(NULL);
        pfn(&Value);
        ok(Value.time >= Before && Value.time <= _time64(NULL), "%s: wrong time\n", Name);
        ok_int(Value.timezone, 300));
    BOTH(_timespec64_get, "_timespec64_get", "_o__timespec64_get",
        struct _timespec64 Value = { 0 };
        __time64_t Before = _time64(NULL);
        ok_int(pfn(&Value, TIME_UTC), TIME_UTC);
        ok(Value.tv_sec >= Before && Value.tv_sec <= _time64(NULL), "%s: wrong time\n", Name);
        ok(Value.tv_nsec >= 0 && Value.tv_nsec < 1000000000, "%s: %ld nanoseconds\n", Name, Value.tv_nsec);
        ok_int(pfn(&Value, 99), 0));
}

static void TestText(void)
{
    BOTH(asctime, "asctime", "_o_asctime",
        ok_a(pfn(&Billion), "Sun Sep  9 01:46:40 2001\n");
        errno = 0;
        ok_ptr_eq(pfn(NULL), NULL);
        ok_int(errno, EINVAL));
    BOTH(asctime_s, "asctime_s", "_o_asctime_s",
        char Buffer[26];
        ok_int(pfn(Buffer, 26, &Billion), 0);
        ok_a(Buffer, "Sun Sep  9 01:46:40 2001\n");
        ok_int(pfn(Buffer, 25, &Billion), EINVAL);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 26, &Billion), EINVAL));
    BOTH(_ctime32_s, "_ctime32_s", "_o__ctime32_s",
        char Buffer[26];
        __time32_t Time = BILLION;
        ok_int(pfn(Buffer, 26, &Time), 0);
        ok_a(Buffer, "Sat Sep  8 21:46:40 2001\n");
        Time = -1;
        ok_int(pfn(Buffer, 26, &Time), EINVAL);
        ok_int(pfn(NULL, 26, &Time), EINVAL));
    BOTH(_ctime64_s, "_ctime64_s", "_o__ctime64_s",
        char Buffer[26];
        __time64_t Time = BILLION;
        ok_int(pfn(Buffer, 26, &Time), 0);
        ok_a(Buffer, "Sat Sep  8 21:46:40 2001\n");
        Time = -1;
        ok_int(pfn(Buffer, 26, &Time), EINVAL);
        ok_int(pfn(NULL, 26, &Time), EINVAL));
    BOTH(strftime, "strftime", "_o_strftime",
        char Buffer[80];
        ok_int(pfn(Buffer, 80, "%Y-%m-%d %H:%M:%S %a %B %j %U %y %p %I %%", &Billion), 51);
        ok_a(Buffer, "2001-09-09 01:46:40 Sun September 252 36 01 AM 01 %");
        errno = 0;
        ok_int(pfn(Buffer, 4, "%Y", &Billion), 0);
        ok_int(errno, ERANGE);
        errno = 0;
        ok_int(pfn(NULL, 4, "%Y", &Billion), 0);
        ok_int(errno, EINVAL));
    BOTH(_strftime_l, "_strftime_l", "_o__strftime_l",
        char Buffer[80];
        ok_int(pfn(Buffer, 80, "%Y-%m-%d %H:%M:%S %a %B %j %U %y %p %I %%", &Billion, CLocale), 51);
        ok_a(Buffer, "2001-09-09 01:46:40 Sun September 252 36 01 AM 01 %");
        errno = 0;
        ok_int(pfn(Buffer, 4, "%Y", &Billion, CLocale), 0);
        ok_int(errno, ERANGE);
        errno = 0;
        ok_int(pfn(NULL, 4, "%Y", &Billion, CLocale), 0);
        ok_int(errno, EINVAL));
    BOTH_TYPE(STRFTIME, "_Strftime", "_o__Strftime",
        char Buffer[80];
        ok_int(pfn(Buffer, 80, "%Y-%m-%d %H:%M:%S %a %B %j %U %y %p %I %%", &Billion, NULL), 51);
        ok_a(Buffer, "2001-09-09 01:46:40 Sun September 252 36 01 AM 01 %");
        errno = 0;
        ok_int(pfn(Buffer, 4, "%Y", &Billion, NULL), 0);
        ok_int(errno, ERANGE);
        errno = 0;
        ok_int(pfn(NULL, 4, "%Y", &Billion, NULL), 0);
        ok_int(errno, EINVAL));
    BOTH_TYPE(GETTEXT, "_Getdays", "_o__Getdays",
        char *Text = pfn();
        ok_a(Text, ":Sun:Sunday:Mon:Monday:Tue:Tuesday:Wed:Wednesday:Thu:Thursday:Fri:Friday:Sat:Saturday");
        free(Text));
    BOTH_TYPE(GETTEXT, "_Getmonths", "_o__Getmonths",
        char *Text = pfn();
        ok_a(Text, ":Jan:January:Feb:February:Mar:March:Apr:April:May:May:Jun:June:Jul:July:Aug:August:Sep:September:Oct:October:Nov:November:Dec:December");
        free(Text));
    BOTH_TYPE(GETNAMES, "_Gettnames", "_o__Gettnames",
        void *Names = pfn();
        char Buffer[30];
        ok(Names != NULL, "%s: no result\n", Name);
        ok_int(_Strftime(Buffer, 30, "%A %b", &Billion, Names), 10);
        ok_a(Buffer, "Sunday Sep");
        free(Names));
    BOTH(_strdate, "_strdate", "_o__strdate",
        char Buffer[9];
        ok_ptr_eq(pfn(Buffer), Buffer);
        CheckDate(Name, Buffer, sizeof(*Buffer)));
    BOTH(_strdate_s, "_strdate_s", "_o__strdate_s",
        char Buffer[9];
        ok_int(pfn(Buffer, 9), 0);
        CheckDate(Name, Buffer, sizeof(*Buffer));
        ok_int(pfn(Buffer, 8), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 9), EINVAL));
    BOTH(_strtime, "_strtime", "_o__strtime",
        char Buffer[9];
        ok_ptr_eq(pfn(Buffer), Buffer);
        CheckTime(Name, Buffer, sizeof(*Buffer)));
    BOTH(_strtime_s, "_strtime_s", "_o__strtime_s",
        char Buffer[9];
        ok_int(pfn(Buffer, 9), 0);
        CheckTime(Name, Buffer, sizeof(*Buffer));
        ok_int(pfn(Buffer, 8), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 9), EINVAL));
    BOTH(_wasctime, "_wasctime", "_o__wasctime",
        ok_w(pfn(&Billion), L"Sun Sep  9 01:46:40 2001\n");
        errno = 0;
        ok_ptr_eq(pfn(NULL), NULL);
        ok_int(errno, EINVAL));
    BOTH(_wasctime_s, "_wasctime_s", "_o__wasctime_s",
        wchar_t Buffer[26];
        ok_int(pfn(Buffer, 26, &Billion), 0);
        ok_w(Buffer, L"Sun Sep  9 01:46:40 2001\n");
        ok_int(pfn(Buffer, 25, &Billion), EINVAL);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 26, &Billion), EINVAL));
    BOTH(_wctime32, "_wctime32", "_o__wctime32",
        __time32_t Time = BILLION;
        ok_w(pfn(&Time), L"Sat Sep  8 21:46:40 2001\n");
        Time = -1;
        ok_ptr_eq(pfn(&Time), NULL));
    BOTH(_wctime32_s, "_wctime32_s", "_o__wctime32_s",
        wchar_t Buffer[26];
        __time32_t Time = BILLION;
        ok_int(pfn(Buffer, 26, &Time), 0);
        ok_w(Buffer, L"Sat Sep  8 21:46:40 2001\n");
        Time = -1;
        ok_int(pfn(Buffer, 26, &Time), EINVAL);
        ok_int(pfn(NULL, 26, &Time), EINVAL));
    BOTH(_wctime64, "_wctime64", "_o__wctime64",
        __time64_t Time = BILLION;
        ok_w(pfn(&Time), L"Sat Sep  8 21:46:40 2001\n");
        Time = -1;
        ok_ptr_eq(pfn(&Time), NULL));
    BOTH(_wctime64_s, "_wctime64_s", "_o__wctime64_s",
        wchar_t Buffer[26];
        __time64_t Time = BILLION;
        ok_int(pfn(Buffer, 26, &Time), 0);
        ok_w(Buffer, L"Sat Sep  8 21:46:40 2001\n");
        Time = -1;
        ok_int(pfn(Buffer, 26, &Time), EINVAL);
        ok_int(pfn(NULL, 26, &Time), EINVAL));
    BOTH(wcsftime, "wcsftime", "_o_wcsftime",
        wchar_t Buffer[80];
        ok_int(pfn(Buffer, 80, L"%Y-%m-%d %H:%M:%S %a %B %j %U %y %p %I %%", &Billion), 51);
        ok_w(Buffer, L"2001-09-09 01:46:40 Sun September 252 36 01 AM 01 %");
        errno = 0;
        ok_int(pfn(Buffer, 4, L"%Y", &Billion), 0);
        ok_int(errno, ERANGE);
        errno = 0;
        ok_int(pfn(NULL, 4, L"%Y", &Billion), 0);
        ok_int(errno, EINVAL));
    BOTH(_wcsftime_l, "_wcsftime_l", "_o__wcsftime_l",
        wchar_t Buffer[80];
        ok_int(pfn(Buffer, 80, L"%Y-%m-%d %H:%M:%S %a %B %j %U %y %p %I %%", &Billion, CLocale), 51);
        ok_w(Buffer, L"2001-09-09 01:46:40 Sun September 252 36 01 AM 01 %");
        errno = 0;
        ok_int(pfn(Buffer, 4, L"%Y", &Billion, CLocale), 0);
        ok_int(errno, ERANGE);
        errno = 0;
        ok_int(pfn(NULL, 4, L"%Y", &Billion, CLocale), 0);
        ok_int(errno, EINVAL));
    BOTH_TYPE(WCSFTIME, "_Wcsftime", "_o__Wcsftime",
        wchar_t Buffer[80];
        ok_int(pfn(Buffer, 80, L"%Y-%m-%d %H:%M:%S %a %B %j %U %y %p %I %%", &Billion, NULL), 51);
        ok_w(Buffer, L"2001-09-09 01:46:40 Sun September 252 36 01 AM 01 %");
        errno = 0;
        ok_int(pfn(Buffer, 4, L"%Y", &Billion, NULL), 0);
        ok_int(errno, ERANGE);
        errno = 0;
        ok_int(pfn(NULL, 4, L"%Y", &Billion, NULL), 0);
        ok_int(errno, EINVAL));
    BOTH_TYPE(WGETTEXT, "_W_Getdays", "_o__W_Getdays",
        wchar_t *Text = pfn();
        ok_w(Text, L":Sun:Sunday:Mon:Monday:Tue:Tuesday:Wed:Wednesday:Thu:Thursday:Fri:Friday:Sat:Saturday");
        free(Text));
    BOTH_TYPE(WGETTEXT, "_W_Getmonths", "_o__W_Getmonths",
        wchar_t *Text = pfn();
        ok_w(Text, L":Jan:January:Feb:February:Mar:March:Apr:April:May:May:Jun:June:Jul:July:Aug:August:Sep:September:Oct:October:Nov:November:Dec:December");
        free(Text));
    BOTH_TYPE(GETNAMES, "_W_Gettnames", "_o__W_Gettnames",
        void *Names = pfn();
        wchar_t Buffer[30];
        ok(Names != NULL, "%s: no result\n", Name);
        ok_int(_Wcsftime(Buffer, 30, L"%A %b", &Billion, Names), 10);
        ok_w(Buffer, L"Sunday Sep");
        free(Names));
    BOTH(_wstrdate, "_wstrdate", "_o__wstrdate",
        wchar_t Buffer[9];
        ok_ptr_eq(pfn(Buffer), Buffer);
        CheckDate(Name, Buffer, sizeof(*Buffer)));
    BOTH(_wstrdate_s, "_wstrdate_s", "_o__wstrdate_s",
        wchar_t Buffer[9];
        ok_int(pfn(Buffer, 9), 0);
        CheckDate(Name, Buffer, sizeof(*Buffer));
        ok_int(pfn(Buffer, 8), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 9), EINVAL));
    BOTH(_wstrtime, "_wstrtime", "_o__wstrtime",
        wchar_t Buffer[9];
        ok_ptr_eq(pfn(Buffer), Buffer);
        CheckTime(Name, Buffer, sizeof(*Buffer)));
    BOTH(_wstrtime_s, "_wstrtime_s", "_o__wstrtime_s",
        wchar_t Buffer[9];
        ok_int(pfn(Buffer, 9), 0);
        CheckTime(Name, Buffer, sizeof(*Buffer));
        ok_int(pfn(Buffer, 8), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 9), EINVAL));
}

static void TestZone(void)
{
    BOTH(_tzset, "_tzset", "_o__tzset",
        _putenv("TZ=ABC-3:30");
        pfn();
        ok_int(_timezone, -12600);
        ok_int(_daylight, 0);
        ok_a(_tzname[0], "ABC");
        _putenv("TZ=EST5EDT");
        pfn();
        ok_int(_timezone, 18000));
    BOTH(__timezone, "__timezone", "_o___timezone",
        ok_int(*pfn(), 18000));
    BOTH(__daylight, "__daylight", "_o___daylight",
        ok_int(*pfn(), 1));
    BOTH(__dstbias, "__dstbias", "_o___dstbias",
        ok_int(*pfn(), -3600));
    BOTH(__tzname, "__tzname", "_o___tzname",
        ok_a(pfn()[0], "EST");
        ok_a(pfn()[1], "EDT"));
    BOTH(_get_timezone, "_get_timezone", "_o__get_timezone",
        long Value = 7;
        ok_int(pfn(&Value), 0);
        ok_int(Value, 18000);
        ok_int(pfn(NULL), EINVAL));
    BOTH(_get_daylight, "_get_daylight", "_o__get_daylight",
        int Value = 7;
        ok_int(pfn(&Value), 0);
        ok_int(Value, 1);
        ok_int(pfn(NULL), EINVAL));
    BOTH(_get_dstbias, "_get_dstbias", "_o__get_dstbias",
        long Value = 7;
        ok_int(pfn(&Value), 0);
        ok_int(Value, -3600);
        ok_int(pfn(NULL), EINVAL));
    BOTH(_get_tzname, "_get_tzname", "_o__get_tzname",
        char Buffer[10];
        size_t Size = 0;
        ok_int(pfn(&Size, Buffer, 10, 1), 0);
        ok_a(Buffer, "EDT");
        ok_int(Size, 4);
        ok_int(pfn(&Size, NULL, 0, 0), 0);
        ok_int(Size, 4);
        ok_int(pfn(&Size, Buffer, 3, 0), ERANGE);
        ok_int(pfn(&Size, Buffer, 10, 2), EINVAL));
    BOTH(_getsystime, "_getsystime", "_o__getsystime",
        struct tm Tm = { 0 };
        SYSTEMTIME Before, After;
        GetLocalTime(&Before);
        pfn(&Tm);
        GetLocalTime(&After);
        ok(Before.wYear != After.wYear || Tm.tm_year == After.wYear - 1900, "%s: year %d\n", Name, Tm.tm_year);
        ok(Before.wHour != After.wHour || Tm.tm_hour == After.wHour, "%s: hour %d\n", Name, Tm.tm_hour);
        ok(Before.wMinute != After.wMinute || Tm.tm_min == After.wMinute, "%s: minute %d\n", Name, Tm.tm_min));
}

START_TEST(o_time)
{
    _invalid_parameter_handler Previous = _set_invalid_parameter_handler(IgnoreInvalidParameter);
    __time64_t Time = BILLION;
    wchar_t *Zone = SaveVariable(L"TZ");

    StartSecond = LocalSeconds();
    CLocale = _create_locale(LC_ALL, "C");
    _putenv("TZ=EST5EDT");
    _tzset();
    ok(_gmtime64_s(&Billion, &Time) == 0, "No time to start from\n");
    TestBreakDown();
    TestText();
    TestZone();
    RestoreVariable(L"TZ", Zone);
    _tzset();
    _free_locale(CLocale);
    _set_invalid_parameter_handler(Previous);
}
