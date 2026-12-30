cmake_minimum_required(VERSION 3.25)
project(HeadhunterRedemption VERSION 0.8.1 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
include(CTest)

set(XBER_TITLE_TARGET HeadhunterRedemption CACHE STRING "Host executable name")
set(HEADHUNTER_SDK "${CMAKE_CURRENT_SOURCE_DIR}/sdk" CACHE PATH "XBER-Cross SDK root")
# StageCompiler copies whole directories. Keep scanner inputs outside both.
set(XBE_XDK_DIR "${CMAKE_CURRENT_BINARY_DIR}/public/xdk")
configure_file(xdk/5849/layout.toml "${XBE_XDK_DIR}/5849/layout.toml" COPYONLY)
include("${HEADHUNTER_SDK}/cross/cmake/XbeRecomp.cmake")

# The pinned SDK has no data-directory hook. Adapt its single path provider
# in the build tree and keep standalone migration unchanged.
set(userdata_source "${XBE_SDK_DIR}/runtime/app/userdata.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${userdata_source}")
file(READ "${userdata_source}" userdata_cpp)
set(standalone_path [=[return ExeDir() / "userdata";]=])
string(FIND "${userdata_cpp}" "${standalone_path}" path_index)
string(FIND "${userdata_cpp}" "void MigrateUserdata() {" migration_index)
if(path_index LESS 0 OR migration_index LESS 0)
    message(FATAL_ERROR "Review the port's data directory adapter for this SDK revision.")
endif()
string(REPLACE "${standalone_path}"
    "if (auto path = LauncherData(); !path.empty()) return path;\n    ${standalone_path}"
    userdata_cpp "${userdata_cpp}")
string(REPLACE "void MigrateUserdata() {" [=[void MigrateUserdata() {
    if (auto path = LauncherData(); !path.empty()) {
        std::error_code ec;
        for (auto dir : {"hdd", "logs", "crashes", "cache"})
            std::filesystem::create_directories(path / dir, ec);
        return;
    }]=] userdata_cpp "${userdata_cpp}")
set(port_userdata "${CMAKE_CURRENT_BINARY_DIR}/headhunter_userdata.cpp")
file(GENERATE OUTPUT "${port_userdata}" CONTENT "#include \"platform/launcher_data.h\"\n${userdata_cpp}")
list(REMOVE_ITEM XBE_RUNTIME_SOURCES "${userdata_source}")
list(APPEND XBE_RUNTIME_SOURCES "${port_userdata}")

set(config "${CMAKE_CURRENT_SOURCE_DIR}/config/public.toml")
set(retail_sha1 "77d0d1fff682f719b36d6557b49f8b5f589062e9")
if(XBE_WINDOWS_PORTABLE OR XBE_LINUX_PORTABLE_EXPERIMENT)
    set(stage "${CMAKE_CURRENT_BINARY_DIR}/public/config")
    find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)
    set(reader "${CMAKE_CURRENT_SOURCE_DIR}/tools/public_config.py")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${reader}")
    execute_process(COMMAND "${Python3_EXECUTABLE}" -B "${reader}"
        OUTPUT_VARIABLE inputs OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    file(REMOVE_RECURSE "${stage}")
    foreach(input IN LISTS inputs)
        set(output "${input}")
        if(input STREQUAL "public.toml")
            set(output game.toml)
        endif()
        configure_file("config/${input}" "${stage}/${output}" COPYONLY)
    endforeach()
    set(config "${stage}/game.toml")
    add_xbe_portable("${XBER_TITLE_TARGET}" "${config}" "${retail_sha1}" game)
    include("${XBE_SDK_DIR}/cmake/StageCompiler.cmake")
    xber_stage_compiler("${XBER_TITLE_TARGET}" "${config}")
else()
    find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)
    set(reader "${XBE_SDK_DIR}/tools/title_config.py")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${config}" "${reader}")
    execute_process(COMMAND "${Python3_EXECUTABLE}" "${reader}" "${config}"
        RESULT_VARIABLE result OUTPUT_VARIABLE fields OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_VARIABLE diagnostic)
    if(NOT result STREQUAL "0")
        message(FATAL_ERROR "Cannot configure title (${result}): ${diagnostic}")
    endif()
    string(REGEX MATCH "^([^\r\n]+)[\r\n]+([0-9]+)$" parsed "${fields}")
    get_filename_component(xbe "${CMAKE_MATCH_1}" NAME)
    set(partitions "${CMAKE_MATCH_2}")
    set(image "${CMAKE_CURRENT_SOURCE_DIR}/assets/${xbe}")
    if(NOT EXISTS "${image}")
        message(FATAL_ERROR "Title XBE is missing: ${image}. Check config/public.toml and the retail image path.")
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${image}")
    file(SHA1 "${image}" digest)
    if(NOT digest STREQUAL retail_sha1)
        message(FATAL_ERROR "Unsupported ${xbe} SHA-1 ${digest}. Expected ${retail_sha1}.")
    endif()
    add_xbe_image("${XBER_TITLE_TARGET}" "${xbe}" public.toml "${partitions}" game)
endif()

set_target_properties("${XBER_TITLE_TARGET}" PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/title")

# Package high-resolution button icon packs beside the executable so runtime
# has no dependency on the sibling teclas directory.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/icons")
    add_custom_command(TARGET "${XBER_TITLE_TARGET}" POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/icons"
            "$<TARGET_FILE_DIR:${XBER_TITLE_TARGET}>/icons"
        COMMENT "Copying packaged button icons beside ${XBER_TITLE_TARGET}")
endif()

if(BUILD_TESTING AND (CMAKE_SYSTEM_NAME STREQUAL "Linux" OR
                      (WIN32 AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")))
    add_executable(hh_world_timing tests/world_timing.cpp)
    add_executable(hh_display_input tests/display_input.cpp
        src/game/controller_settings.cpp src/game/kbm_bindings.cpp src/game/mouse_camera.cpp)
    target_include_directories(hh_display_input PRIVATE "${imgui_SOURCE_DIR}")
    target_link_libraries(hh_display_input PRIVATE tomlplusplus::tomlplusplus SDL3::SDL3-static)
    foreach(test IN ITEMS hh_world_timing hh_display_input)
        target_include_directories(${test} PRIVATE "${XBE_SDK_DIR}/runtime")
        # These standalone regressions use assert even in Release builds.
        target_compile_options(${test} PRIVATE -UNDEBUG -ffunction-sections -fdata-sections)
        if(WIN32)
            target_link_options(${test} PRIVATE -Wl,/OPT:REF)
        else()
            target_link_options(${test} PRIVATE -Wl,--gc-sections)
        endif()
        add_test(NAME ${test} COMMAND ${test})
    endforeach()
endif()
