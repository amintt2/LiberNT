/*
 * PROJECT:     LiberNT Windows Storage
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Installed programs, their Start menu links and their removal
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

/* A registration is named by its place and its key: "M\7-Zip" */
struct INSTALLED_APP
{
    CStringW Id;
    HKEY Key;
};

class CInstalledApps
{
public:
    CSimpleArray<INSTALLED_APP> m_Apps;

    CInstalledApps() {}
    ~CInstalledApps();
    BOOL Load();
    CStringW Match(PCWSTR Target, PCWSTR Product);

private:
    CInstalledApps(const CInstalledApps &);
    CInstalledApps &operator=(const CInstalledApps &);
};

struct START_LINK
{
    CStringW Path;
    CStringW Target;
    CStringW Arguments;
    CStringW Folder;
    CStringW Product;
};

HKEY InstalledAppOpen(PCWSTR Id, REGSAM Access);
CStringW InstalledAppText(PCWSTR Id, PCWSTR Value);
BOOL InstalledAppListed(HKEY Key);
BOOL InstalledAppRemovable(PCWSTR Id);
CStringW InstalledAppFolder(PCWSTR Id);
CStringW InstalledAppUninstaller(PCWSTR Id);

/*
 * Both load functions return FALSE if they could not read everything. With Owners, the links are those that may open a file of a
 * folder: also hidden ones, those that start with Windows and those that open no program. One with an unknown target counts as unread.
 */
BOOL StartLinksLoad(CSimpleArray<START_LINK> &Links, BOOL Owners = FALSE);

HRESULT InstalledAppUninstall(HWND Owner, PCWSTR Id);
void AppsFolderNotify();
CStringW AppsText(UINT Id, PCWSTR Name);
