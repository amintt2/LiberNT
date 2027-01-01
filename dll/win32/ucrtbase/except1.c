/*
 * PROJECT:     LiberNT ucrtbase
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Report of a floating point exception by a math function
 * COPYRIGHT:   Based on _except1 of Wine (dlls/msvcrt/math.c), Copyright 2000 Jon Griffiths and others
 *              Copyright 2026 LiberNT
 */

#include <fenv.h>
#include <float.h>
#include <fpieee.h>
#include <math.h>
#include <windows.h>

#define REPORT_OVERFLOW 0x01
#define REPORT_UNDERFLOW 0x02
#define REPORT_ZERODIVIDE 0x04
#define REPORT_INVALID 0x08
#define REPORT_INEXACT 0x10

/*
 * ControlWord is the state on entry to the caller: MXCSR on 64-bit systems,
 * the x87 control word on i386. It is set again on return.
 */
double __cdecl _except1(
    unsigned long Exceptions, _FP_OPERATION_CODE Operation, double Argument, double Result, unsigned long ControlWord,
    void *Unknown)
{
    unsigned short Record = (unsigned short)(Operation << 5);
    ULONG_PTR Information = (ULONG_PTR)&Record;
    unsigned int Control = 0, Mask;
    DWORD Code = 0;
    int Raise = 0;

    UNREFERENCED_PARAMETER(Argument);
    UNREFERENCED_PARAMETER(Unknown);

#ifdef _WIN64
    ControlWord = ((ControlWord >> 7) & 0x3f) | ((ControlWord >> 3) & 0xc00);
#endif

    Mask = Exceptions & REPORT_INEXACT ? 0x20 : 0;
    if (Exceptions & REPORT_OVERFLOW)
    {
        Mask |= 0x08;
        Code = EXCEPTION_FLT_OVERFLOW;
        Raise = FE_OVERFLOW;
    }
    else if (Exceptions & REPORT_UNDERFLOW)
    {
        Mask |= 0x10;
        Code = EXCEPTION_FLT_UNDERFLOW;
        Raise = FE_UNDERFLOW;
    }
    else if (Exceptions & REPORT_ZERODIVIDE)
    {
        Mask |= 0x04;
        Code = EXCEPTION_FLT_DIVIDE_BY_ZERO;
        Raise = FE_DIVBYZERO;
    }
    else if (Exceptions & REPORT_INVALID)
    {
        Mask |= 0x01;
        Code = EXCEPTION_FLT_INVALID_OPERATION;
        Raise = FE_INVALID;
    }
    else if (Exceptions & REPORT_INEXACT)
    {
        Code = EXCEPTION_FLT_INEXACT_RESULT;
    }
    if (Exceptions & REPORT_INEXACT)
        Raise |= FE_INEXACT;

    if (Code && (ControlWord & Mask) != Mask)
    {
        RaiseException(Code, 0, 1, &Information);
    }
    else if (Code)
    {
        feraiseexcept(Raise);
        if (Exceptions & REPORT_OVERFLOW)
            Result = _copysign(INFINITY, Result);
        else if (Exceptions & REPORT_UNDERFLOW)
            Result = _copysign(0.0, Result);
    }

    if (ControlWord & 0x01) Control |= _EM_INVALID;
    if (ControlWord & 0x02) Control |= _EM_DENORMAL;
    if (ControlWord & 0x04) Control |= _EM_ZERODIVIDE;
    if (ControlWord & 0x08) Control |= _EM_OVERFLOW;
    if (ControlWord & 0x10) Control |= _EM_UNDERFLOW;
    if (ControlWord & 0x20) Control |= _EM_INEXACT;
    if (ControlWord & 0x400) Control |= _RC_DOWN;
    if (ControlWord & 0x800) Control |= _RC_UP;
    Mask = _MCW_EM | _MCW_RC;
#ifdef _M_IX86
    switch (ControlWord & 0x300)
    {
        case 0x000: Control |= _PC_24; break;
        case 0x200: Control |= _PC_53; break;
        case 0x300: Control |= _PC_64; break;
    }
    if (ControlWord & 0x1000) Control |= _IC_AFFINE;
    Mask |= _MCW_PC | _MCW_IC;
#endif
    _control87(Control, Mask);
    return Result;
}
