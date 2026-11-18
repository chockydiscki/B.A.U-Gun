cmake_minimum_required(VERSION 3.20)
project(ds2_weaponmod CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(GAME_ROOT_DIRECTORY "" CACHE STRING "Optional: copy the built .asi into this DS2 folder")

add_definitions(-D_CRT_SECURE_NO_WARNINGS -DWIN32_LEAN_AND_MEAN -DNOMINMAX -DUNICODE -D_UNICODE)

add_subdirectory(third_party/death-stranding-2-localizer/libs libs)

set(LOCALIZER_SRC ${CMAKE_SOURCE_DIR}/third_party/death-stranding-2-localizer/source)

add_library(ds2_weaponmod SHARED
        ${LOCALIZER_SRC}/Decima/Core/RTTI.cpp
        ${LOCALIZER_SRC}/Util/Offsets.cpp
        ${LOCALIZER_SRC}/Util/XUtil.cpp

        src/PluginEntry.cpp

        src/core/Config.cpp
        src/core/Identifiers.cpp
        src/core/Log.cpp
        src/core/VersionPin.cpp

        src/engine/EngineMemory.cpp
        src/engine/EngineSymbols.cpp
        src/engine/Objects.cpp
        src/engine/Reflection.cpp
        src/engine/Signatures.cpp
        src/engine/StreamListener.cpp

        src/features/FieldPatches.cpp
        src/features/NetworkGuard.cpp
        src/features/OnlineGuard.cpp
        src/features/TextureFactory.cpp
        src/features/WeaponFactory.cpp
        src/features/WeaponIcon.cpp
        src/features/WeaponLook.cpp
        src/features/WeaponSound.cpp
)

target_include_directories(ds2_weaponmod PRIVATE src ${LOCALIZER_SRC})
target_link_libraries(ds2_weaponmod PRIVATE detours nlohmann_json::nlohmann_json bcrypt version winhttp)
set_target_properties(ds2_weaponmod PROPERTIES
        SUFFIX ".asi"
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
string(REPLACE "/EHsc" "/EHa" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
target_compile_options(ds2_weaponmod PRIVATE /W3 /utf-8 /Brepro)
target_link_options(ds2_weaponmod PRIVATE /PDBALTPATH:%_PDB% /Brepro)

if (NOT GAME_ROOT_DIRECTORY STREQUAL "")
    add_custom_command(TARGET ds2_weaponmod POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:ds2_weaponmod> "${GAME_ROOT_DIRECTORY}/ds2_weaponmod.asi")
endif ()
