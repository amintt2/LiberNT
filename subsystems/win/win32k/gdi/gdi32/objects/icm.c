#include <precomp.h>

#define NDEBUG
#include <debug.h>


typedef struct _GDI_COLORSPACE_RECORD
{
    LIST_ENTRY Entry;
    HCOLORSPACE hCS;
    LOGCOLORSPACEW lcs;
} GDI_COLORSPACE_RECORD, *PGDI_COLORSPACE_RECORD;

static LIST_ENTRY g_ColorSpaceList = { &g_ColorSpaceList, &g_ColorSpaceList };
static RTL_CRITICAL_SECTION g_ColorSpaceLock;
static BOOL g_ColorSpaceLockInit;

static VOID
IntColorSpaceLock(VOID)
{
    if (!g_ColorSpaceLockInit)
    {
        RtlEnterCriticalSection(&semLocal);
        if (!g_ColorSpaceLockInit)
        {
            RtlInitializeCriticalSection(&g_ColorSpaceLock);
            g_ColorSpaceLockInit = TRUE;
        }
        RtlLeaveCriticalSection(&semLocal);
    }
    RtlEnterCriticalSection(&g_ColorSpaceLock);
}

static VOID
IntColorSpaceUnlock(VOID)
{
    RtlLeaveCriticalSection(&g_ColorSpaceLock);
}

static VOID
IntColorSpaceRemember(HCOLORSPACE hCS, LPLOGCOLORSPACEW lplcpw)
{
    PGDI_COLORSPACE_RECORD pRec;

    pRec = RtlAllocateHeap(RtlGetProcessHeap(), 0, sizeof(*pRec));
    if (!pRec)
        return;
    pRec->hCS = hCS;
    pRec->lcs = *lplcpw;
    IntColorSpaceLock();
    InsertHeadList(&g_ColorSpaceList, &pRec->Entry);
    IntColorSpaceUnlock();
}

static VOID
IntColorSpaceForget(HCOLORSPACE hCS)
{
    PLIST_ENTRY pEntry;
    PGDI_COLORSPACE_RECORD pRec;

    IntColorSpaceLock();
    for (pEntry = g_ColorSpaceList.Flink; pEntry != &g_ColorSpaceList; pEntry = pEntry->Flink)
    {
        pRec = CONTAINING_RECORD(pEntry, GDI_COLORSPACE_RECORD, Entry);
        if (pRec->hCS == hCS)
        {
            RemoveEntryList(&pRec->Entry);
            RtlFreeHeap(RtlGetProcessHeap(), 0, pRec);
            break;
        }
    }
    IntColorSpaceUnlock();
}

BOOL
FASTCALL
IntGetLogColorSpaceW(HCOLORSPACE hCS, LPLOGCOLORSPACEW lplcpw)
{
    PLIST_ENTRY pEntry;
    PGDI_COLORSPACE_RECORD pRec;
    BOOL bFound = FALSE;

    if (GDI_HANDLE_GET_TYPE(hCS) != GDILoObjType_LO_ICMLCS_TYPE || !GdiValidateHandle(hCS))
        return FALSE;

    IntColorSpaceLock();
    for (pEntry = g_ColorSpaceList.Flink; pEntry != &g_ColorSpaceList; pEntry = pEntry->Flink)
    {
        pRec = CONTAINING_RECORD(pEntry, GDI_COLORSPACE_RECORD, Entry);
        if (pRec->hCS == hCS)
        {
            *lplcpw = pRec->lcs;
            bFound = TRUE;
            break;
        }
    }
    IntColorSpaceUnlock();

    if (!bFound)
    {
        RtlZeroMemory(lplcpw, sizeof(*lplcpw));
        lplcpw->lcsSignature = LCS_SIGNATURE;
        lplcpw->lcsVersion = 0x400;
        lplcpw->lcsSize = sizeof(LOGCOLORSPACEW);
        lplcpw->lcsCSType = LCS_sRGB;
        lplcpw->lcsIntent = LCS_GM_IMAGES;
        wcscpy(lplcpw->lcsFilename, L"sRGB Color Space Profile.icm");
    }
    return TRUE;
}

BOOL
WINAPI
DeleteColorSpace(HCOLORSPACE hCS)
{
    BOOL bRet = NtGdiDeleteColorSpace(hCS);
    if (bRet)
        IntColorSpaceForget(hCS);
    return bRet;
}

HCOLORSPACE
FASTCALL
IntCreateColorSpaceW(
    LPLOGCOLORSPACEW lplcpw,
    BOOL Ascii
)
{
    LOGCOLORSPACEEXW lcpeexw;
    HCOLORSPACE hCS;

    if ((lplcpw->lcsSignature != LCS_SIGNATURE) ||
            (lplcpw->lcsVersion != 0x400) ||
            (lplcpw->lcsSize != sizeof(LOGCOLORSPACEW)))
    {
        SetLastError(ERROR_INVALID_COLORSPACE);
        return NULL;
    }
    RtlCopyMemory(&lcpeexw.lcsColorSpace, lplcpw, sizeof(LOGCOLORSPACEW));
    lcpeexw.dwFlags = 0;
    hCS = NtGdiCreateColorSpace(&lcpeexw);
    if (hCS)
        IntColorSpaceRemember(hCS, lplcpw);
    return hCS;
}

/*
 * @implemented
 */
HCOLORSPACE
WINAPI
CreateColorSpaceW(
    LPLOGCOLORSPACEW lplcpw
)
{
    return IntCreateColorSpaceW(lplcpw, FALSE);
}


/*
 * @implemented
 */
HCOLORSPACE
WINAPI
CreateColorSpaceA(
    LPLOGCOLORSPACEA lplcpa
)
{
    LOGCOLORSPACEW lcpw;

    if ((lplcpa->lcsSignature != LCS_SIGNATURE) ||
            (lplcpa->lcsVersion != 0x400) ||
            (lplcpa->lcsSize != sizeof(LOGCOLORSPACEA)))
    {
        SetLastError(ERROR_INVALID_COLORSPACE);
        return NULL;
    }

    lcpw.lcsSignature  = lplcpa->lcsSignature;
    lcpw.lcsVersion    = lplcpa->lcsVersion;
    lcpw.lcsSize       = sizeof(LOGCOLORSPACEW);
    lcpw.lcsCSType     = lplcpa->lcsCSType;
    lcpw.lcsIntent     = lplcpa->lcsIntent;
    lcpw.lcsEndpoints  = lplcpa->lcsEndpoints;
    lcpw.lcsGammaRed   = lplcpa->lcsGammaRed;
    lcpw.lcsGammaGreen = lplcpa->lcsGammaGreen;
    lcpw.lcsGammaBlue  = lplcpa->lcsGammaBlue;

    RtlMultiByteToUnicodeN( lcpw.lcsFilename,
                            sizeof(lcpw.lcsFilename),
                            NULL,
                            lplcpa->lcsFilename,
                            strlen(lplcpa->lcsFilename) + 1);

    return IntCreateColorSpaceW(&lcpw, FALSE);
}

/*
 * @implemented
 */
HCOLORSPACE
WINAPI
GetColorSpace(HDC hDC)
{
    PDC_ATTR pDc_Attr;

    if (!GdiGetHandleUserData(hDC, GDI_OBJECT_TYPE_DC, (PVOID)&pDc_Attr))
    {
        SetLastError(ERROR_INVALID_HANDLE);
        return NULL;
    }
    return pDc_Attr->hColorSpace;
}


/*
 * @implemented
 */
HCOLORSPACE
WINAPI
SetColorSpace(
    HDC hDC,
    HCOLORSPACE hCS
)
{
    HCOLORSPACE rhCS = GetColorSpace(hDC);

    if (GDI_HANDLE_GET_TYPE(hDC) == GDILoObjType_LO_DC_TYPE)
    {
        if (NtGdiSetColorSpace(hDC, hCS)) return rhCS;
    }
#if 0
    if (GDI_HANDLE_GET_TYPE(hDC) != GDILoObjType_LO_METADC16_TYPE)
    {
        PLDC pLDC = GdiGetLDC(hDC);
        if ( !pLDC )
        {
            SetLastError(ERROR_INVALID_HANDLE);
            return NULL;
        }
        if (pLDC->iType == LDC_EMFLDC && !EMFDC_SetColorSpace( pLDC, hCS ))
        {
            return NULL;
        }
    }
#endif
    return NULL;
}


/*
 * @implemented
 */
int
WINAPI
SetICMMode(
    HDC	hdc,
    int	iEnableICM
)
{
    PDC_ATTR pdcattr;
    PLDC pldc;

    pdcattr = GdiGetDcAttr(hdc);
    if (pdcattr == NULL)
    {
        SetLastError(ERROR_INVALID_HANDLE);
        return 0;
    }

    if (iEnableICM == ICM_QUERY)
    {
        return pdcattr->lIcmMode ? pdcattr->lIcmMode : ICM_OFF;
    }

    if ((iEnableICM != ICM_ON) &&
        (iEnableICM != ICM_OFF) &&
        (iEnableICM != ICM_DONE_OUTSIDEDC))
    {
        return 0;
    }

    if (GDI_HANDLE_GET_TYPE(hdc) == GDILoObjType_LO_ALTDC_TYPE)
    {
        pldc = GdiGetLDC(hdc);
        if (!pldc || (pldc->iType == LDC_EMFLDC && !EMFDC_SetICMMode(pldc, iEnableICM)))
            return 0;
    }

    /* Color management is not actually performed, we only track the mode */
    pdcattr->lIcmMode = iEnableICM;
    return iEnableICM;
}

/*
 * @unimplemented
 *
 */
HBITMAP
WINAPI
GdiConvertBitmapV5(
    HBITMAP in_format_BitMap,
    HBITMAP src_BitMap,
    INT bpp,
    INT unuse)
{
    /* FIXME guessing the prototypes */

    /*
     * it have create a new bitmap with desired in format,
     * then convert it src_bitmap to new format
     * and return it as HBITMAP
     */

    return FALSE;
}
