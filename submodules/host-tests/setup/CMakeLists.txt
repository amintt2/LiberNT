host_c_test(NAME setup.body_font SOURCE t_body_font.c COMPONENT oobe INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/include)
host_c_test(NAME setup.sound_scheme SOURCE t_sound_scheme.c COMPONENT syssetup DEFINES "SOURCE_ROOT=\"${LIBERNT_HOST_SOURCE_ROOT}\"")
host_c_test(NAME setup.live_startup_sound SOURCE t_live_startup_sound.c COMPONENT winlogon)
host_c_test(NAME setup.retired_screen_saver SOURCE t_retired_screen_saver.c COMPONENT winlogon)
host_c_test(NAME setup.screen_saver_lock SOURCE t_screen_saver_lock.c COMPONENT winlogon)
host_c_test(NAME setup.lock_desktop SOURCE t_lock_desktop.c COMPONENT winlogon)
host_c_test(NAME setup.setup_desktop SOURCE t_setup_desktop.c COMPONENT winlogon)
host_c_test(NAME setup.remote_unlock SOURCE t_remote_unlock.c COMPONENT winlogon)
host_c_test(NAME setup.screen_saver_timing SOURCE t_screen_saver_timing.c COMPONENT winlogon)
host_c_test(NAME setup.auto_lock SOURCE t_auto_lock.c COMPONENT winlogon)
host_c_test(NAME setup.compositor_start SOURCE t_compositor_start.c COMPONENT winlogon)
host_c_test(NAME setup.volatile_appdata SOURCE t_volatile_appdata.c COMPONENT winlogon)
host_c_test(NAME setup.windows_license SOURCE t_windows_license.c COMPONENT oobe INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/include)
host_c_test(NAME setup.efi_drivers SOURCE t_efi_drivers.c COMPONENT setuplib_static)
host_c_test(NAME setup.component_list SOURCE t_component_list.c COMPONENT oobe INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/include)
host_c_test(NAME setup.dotnet_choice SOURCE t_dotnet_choice.c COMPONENT oobe INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/include)
host_c_test(NAME setup.publisher_terms SOURCE t_publisher_terms.c COMPONENT oobe INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/include)
host_c_test(NAME setup.component_requires SOURCE t_component_requires.c COMPONENT oobe INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/include)
host_c_test(NAME setup.live_boot_ok SOURCE t_live_boot_ok.c COMPONENT winlogon)

host_c_test(NAME setup.sm_registry SOURCE t_sm_registry.c COMPONENT smss)
host_c_test(NAME setup.live_setup_result SOURCE t_live_setup_result.c COMPONENT syssetup)
host_extract(${CMAKE_CURRENT_BINARY_DIR}/admin_result.h SOURCE ${LIBERNT_HOST_SOURCE_ROOT}/dll/win32/syssetup/target.c
    FUNCTIONS EnableTargetAdministrator)
host_c_test(NAME setup.admin_result SOURCE t_admin_result.c COMPONENT syssetup INCLUDES ${CMAKE_CURRENT_BINARY_DIR}
    SOURCES ${CMAKE_CURRENT_BINARY_DIR}/admin_result.h)
host_extract(${CMAKE_CURRENT_BINARY_DIR}/target_drive.h SOURCE ${LIBERNT_HOST_SOURCE_ROOT}/dll/win32/syssetup/target.c
    FUNCTIONS QueryRootName CheckTargetDrive)
host_c_test(NAME setup.target_drive SOURCE t_target_drive.c COMPONENT syssetup INCLUDES ${CMAKE_CURRENT_BINARY_DIR}
    SOURCES ${CMAKE_CURRENT_BINARY_DIR}/target_drive.h)
host_c_test(NAME setup.system_profile_owner SOURCE t_system_profile_owner.c COMPONENT userenv)
host_c_test(NAME setup.legacy_admin_profile SOURCE t_legacy_admin_profile.c COMPONENT userenv)
host_c_test(NAME setup.inf_detach SOURCE t_inf_detach.c COMPONENT setupapi)

host_c_test(NAME setup.boot_storage SOURCE t_boot_storage.c COMPONENT libernt)

host_c_test(NAME setup.tip_sync SOURCE t_tip_sync.c COMPONENT oobe)
host_c_test(NAME setup.update_check SOURCE t_update_check.c COMPONENT lntupdate)
host_c_test(NAME setup.update_copy SOURCE t_update_copy.c COMPONENT lntupdate)

add_library(setup_driver_generator OBJECT driver_generator.c)
target_compile_definitions(setup_driver_generator PRIVATE INFLIB_HOST TARGET_amd64 _CRT_SECURE_NO_WARNINGS __NO_CTYPE_INLINES __LIBERNT__)
target_include_directories(setup_driver_generator PRIVATE ${LIBERNT_HOST_SOURCE_ROOT}/sdk/tools/mkdrvdb
    ${LIBERNT_HOST_SOURCE_ROOT}/sdk/lib/inflib ${LIBERNT_HOST_SOURCE_ROOT}/sdk/include/host)
target_compile_options(setup_driver_generator PRIVATE -std=gnu99 -fshort-wchar -w)
host_c_test(NAME setup.driver_finish SOURCE t_driver_finish.c COMPONENT setupapi
    LIBS setup_driver_generator mkhive_inflib mkhive_unicode)
host_extract(${CMAKE_CURRENT_BINARY_DIR}/update_feed.h SOURCE ${LIBERNT_HOST_SOURCE_ROOT}/sdk/include/libernt/updatefeed.h
    BLOCKS "#define UPDATE_FEED_CHARS" "#define UPDATE_FOREIGN_FEED" FUNCTIONS QueryUpdateFeed)
foreach(feed "" "https://feed.example.org/")
    string(LENGTH "${feed}" length)
    set(name setup_update_feed_${length})
    add_executable(${name} t_update_feed.c ${CMAKE_CURRENT_BINARY_DIR}/update_feed.h)
    target_compile_definitions(${name} PRIVATE _GNU_SOURCE LIBERNT_UPDATE_FEED_W=L"${feed}")
    target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
    add_test(NAME setup.update_feed_${length} COMMAND ${name})
endforeach()


add_executable(setup_inf_buffer t_inf_buffer.c)
target_compile_definitions(setup_inf_buffer PRIVATE INFLIB_HOST TARGET_amd64 _CRT_SECURE_NO_WARNINGS __NO_CTYPE_INLINES __LIBERNT__)
target_include_directories(setup_inf_buffer PRIVATE ${LIBERNT_HOST_SOURCE_ROOT} ${LIBERNT_HOST_SOURCE_ROOT}/sdk/lib/inflib
    ${LIBERNT_HOST_SOURCE_ROOT}/sdk/include/host)
target_compile_options(setup_inf_buffer PRIVATE -g -std=gnu99 -fshort-wchar -w -fsanitize=address -fno-omit-frame-pointer)
target_link_libraries(setup_inf_buffer PRIVATE mkhive_inflib mkhive_unicode -fsanitize=address)
add_test(NAME setup.inf_buffer COMMAND setup_inf_buffer)
