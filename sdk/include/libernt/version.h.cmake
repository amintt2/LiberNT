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

#define LIBERNT_UPDATE_FEED_W L"@LIBERNT_UPDATE_FEED@"
#define LIBERNT_RELAY_HOST "@LIBERNT_RELAY_HOST@"
#define LIBERNT_HAS_RELAY (sizeof(LIBERNT_RELAY_HOST) > 1)
#define LIBERNT_HOMEPAGE_URL "@LIBERNT_HOMEPAGE_URL@"
#define LIBERNT_HOMEPAGE_URL_W L"@LIBERNT_HOMEPAGE_URL@"

#endif

/* EOF */
