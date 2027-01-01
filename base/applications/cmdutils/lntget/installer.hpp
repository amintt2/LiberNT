/*
 * PROJECT:     ReactOS package manager
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Verified installer download and execution
 * COPYRIGHT:   Copyright 2026 Ahmed Arif
 */

#pragma once

#include "arp.hpp"
#include "http.hpp"

namespace lntget
{

enum class InstallerDownloadStage
{
    Downloading,
    Verifying,
    Verified,
};

class InstallerStageCallback
{
public:
    virtual void Stage(InstallerDownloadStage stage) = 0;

protected:
    ~InstallerStageCallback() {}
};

class InstallerService
{
public:
    /* Into the cache. A file with the wanted contents that is there already saves the download. */
    Status Download(const PackageRecord &package, const InstallerEntry &installer, std::wstring &cached,
                    DownloadProgressCallback *progress = nullptr, InstallerStageCallback *stage = nullptr, const std::wstring *same = nullptr);
    /* Also into a folder of the user, where nothing is replaced. The cache keeps the installer if it is to be started. */
    Status DownloadTo(const PackageRecord &package, const InstallerEntry &installer, const std::wstring &directory, bool start,
                      std::wstring &cached, std::wstring &target);
    Status Install(const PackageRecord &package, const InstallerEntry &installer, const std::wstring &path, InstallMode mode,
                   DWORD &exitCode, TrackedPackage *tracked = nullptr, InstallLockWait *wait = nullptr);

private:
    Status Execute(const std::wstring &commandLine, const std::wstring &workingDirectory, DWORD &exitCode) const;

    HttpClient http_;
};

/* Where DownloadTo puts the installer. Another file of that name is an error. */
Status FindDownloadTarget(const InstallerEntry &installer, const std::wstring &directory, std::wstring &target, bool &present);
/* Into a folder that is there. Made gets each folder and file as soon as it exists, also when the archive turns out to be bad. */
Status ExtractArchiveInto(const std::wstring &archivePath, const std::wstring &destination, std::vector<Object> &made, bool refuseLinks = false);
Status RunInstallerSelfTests();

} // namespace lntget
