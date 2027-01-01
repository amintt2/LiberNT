/*
 * COPYRIGHT:   See COPYING in the top level directory
 * PROJECT:     ReactOS kernel
 * FILE:        include/libernt/version.h.cmake
 * PURPOSE:     Defines the current version
 * PROGRAMMER:  David Welch (welch@mcmail.com)
 * REVISIONS:
 *  1999-11-06 (ea)
 *      Moved from include/internal in include/libernt
 *      to be used by buildno.
 *  2002-01-17 (ea)
 *      KERNEL_VERSION removed. Use
 *      reactos/buildno.h:KERNEL_VERSION_STR instead.
 */

#ifndef __VERSION_H
#define __VERSION_H

#define COPYRIGHT_YEAR "@COPYRIGHT_YEAR@"

#define LIBERNT_BRAND_NAME "@LIBERNT_BRAND_NAME@"
#define LIBERNT_BRAND_NAME_W L"@LIBERNT_BRAND_NAME@"
#define LIBERNT_DISPLAY_NAME_W(ProductName) (wcscmp(ProductName, L"LiberNT") ? (ProductName) : LIBERNT_BRAND_NAME_W)

#endif

/* EOF */
