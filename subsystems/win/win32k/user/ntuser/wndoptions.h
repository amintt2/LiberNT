/*
 * PROJECT:     LiberNT Win32k subsystem
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Seldom used options of a window
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

VOID IntFreeWindowOptions(_In_ PWND Window);
VOID IntUpdateForegroundBoost(_In_opt_ PWND Foreground);
VOID IntTooltipDismissKey(_In_ WORD Vk, _In_ BOOL IsDown);
VOID IntDdeMarkClient(_In_ PWND Client);
BOOL IntDdeGetClientQos(_In_ PWND Client, _Out_ PSECURITY_QUALITY_OF_SERVICE Qos);
VOID UserSetWow64Message(_In_ PTHREADINFO pti, _In_ BOOL Wow64);
