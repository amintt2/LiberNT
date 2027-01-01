/*
 * PROJECT:     LiberNT Host Tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Tests which program lntget starts for a command line
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <cstdio>
#include "base/applications/cmdutils/lntget/command_line.hpp"

using namespace lntget;

static int g_Failures;

static const std::vector<std::wstring> Folders = {L"C:\\Windows\\system32", L"C:\\Windows"};

/* Empty if nothing is started. Every path that is looked at must be in one of the folders. */
static std::wstring
Complete(const wchar_t *Command)
{
    std::wstring Result;
    const auto IsFile = [](const std::wstring &Path) {
        if (Path.rfind(L"C:\\Windows\\", 0) != 0)
            g_Failures++;
        return Path == L"C:\\Windows\\system32\\msiexec.exe" || Path == L"C:\\Windows\\system32\\MsiExec.exe" ||
               Path == L"C:\\Windows\\system32\\both.exe" || Path == L"C:\\Windows\\both.exe" || Path == L"C:\\Windows\\uninst.exe" ||
               Path == L"C:\\Windows\\system32\\WindowsPowerShell\\v1.0\\powershell.exe" ||
               Path == L"C:\\Windows\\system32\\WindowsPowerShell\\v1.0\\PowerShell.EXE" ||
               Path == L"C:\\Windows\\system32\\WindowsPowerShell\\v1.0\\other.exe";
    };
    return CompleteCommand(Command, Folders, IsFile, Result) ? Result : std::wstring();
}

int
main(void)
{
    static const struct
    {
        const wchar_t *Command, *Expected;
    } Tests[] =
    {
        {L"msiexec.exe /i \"C:\\a b\\c.msi\" /quiet", L"\"C:\\Windows\\system32\\msiexec.exe\" /i \"C:\\a b\\c.msi\" /quiet"},
        {L"MsiExec.exe /X{1}", L"\"C:\\Windows\\system32\\MsiExec.exe\" /X{1}"},
        {L"msiexec /x{1}", L"\"C:\\Windows\\system32\\msiexec.exe\" /x{1}"},
        {L"msiexec\t/x{1}", L"\"C:\\Windows\\system32\\msiexec.exe\"\t/x{1}"},
        {L"msiexec", L"\"C:\\Windows\\system32\\msiexec.exe\""},
        {L" \t\"msiexec.exe\" /x{1}", L"\"C:\\Windows\\system32\\msiexec.exe\" /x{1}"},
        {L"\"msiexec\"/x{1}", L"\"C:\\Windows\\system32\\msiexec.exe\"/x{1}"},
        {L"\"msiexec.exe", L"\"C:\\Windows\\system32\\msiexec.exe\""},
        {L"both.exe -u", L"\"C:\\Windows\\system32\\both.exe\" -u"},
        {L"uninst.exe -u", L"\"C:\\Windows\\uninst.exe\" -u"},
        {L"\"C:\\Program Files\\App\\u.exe\" /S", L"\"C:\\Program Files\\App\\u.exe\" /S"},
        {L"C:\\Program Files\\App\\u.exe /S", L"C:\\Program Files\\App\\u.exe /S"},
        {L"c:/app/u.exe", L"c:/app/u.exe"},
        {L"\\\\server\\share\\u.exe", L"\\\\server\\share\\u.exe"},
        {L"powershell.exe -File \"C:\\a b\\u.ps1\"", L"\"C:\\Windows\\system32\\WindowsPowerShell\\v1.0\\powershell.exe\" -File \"C:\\a b\\u.ps1\""},
        {L"powershell -c x", L"\"C:\\Windows\\system32\\WindowsPowerShell\\v1.0\\powershell.exe\" -c x"},
        {L"\"PowerShell.EXE\" -c x", L"\"C:\\Windows\\system32\\WindowsPowerShell\\v1.0\\PowerShell.EXE\" -c x"},
        {L".\\powershell.exe -c x", L""},
        {L"powershell.exe.exe -c x", L""},
        {L"powershell_ise.exe", L""},
        {L"other.exe /x", L""},
        {L"My App.exe /x", L""},
        {L"\"My App.exe\" /x", L""},
        {L".\\msiexec.exe /x", L""},
        {L"..\\msiexec.exe /x", L""},
        {L"bin\\msiexec.exe", L""},
        {L"bin/msiexec.exe", L""},
        {L"\\msiexec.exe", L""},
        {L"C:msiexec.exe", L""},
        {L"C:", L""},
        {L"msiexec.exe:stream", L""},
        {L"\"\" msiexec.exe", L""},
        {L"\"", L""},
        {L" \t", L""},
        {L"", L""},
    };

    for (const auto &Test : Tests)
    {
        if (Complete(Test.Command) != Test.Expected)
        {
            std::printf("wrong program for: %ls\n", Test.Command);
            g_Failures++;
        }
    }
    std::wstring Result;
    if (CompleteCommand(L"msiexec.exe", {L""}, [](const std::wstring &) { return true; }, Result))
        g_Failures++;
    std::printf("%d failures\n", g_Failures);
    return g_Failures != 0;
}
