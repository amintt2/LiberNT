
add_executable(powrprof_apitest BatteriesPresent.c EnergySaver.c HibernateFileCleanup.c HibernateUnsupported.c PlatformRole.c power.c PowerCfgTool.c PowerOverlay.c power_profile.c PowerNotification.c SettingDefinition.c SettingValueLevels.c PowerRequest.c PowerScheme.c SettingAttributes.c SystemPowerInformation.c ThermalControl.c ThermalEvent.c DevicePower.c SchemeStore.c testlist.c)
set_module_type(powrprof_apitest win32cui)
add_importlibs(powrprof_apitest advapi32 powrprof setupapi msvcrt kernel32 ntdll)
add_rostests_file(TARGET powrprof_apitest)
