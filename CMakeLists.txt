cmake_minimum_required(VERSION 3.20)
project(generals_coop C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(minhook STATIC
    third_party/minhook/src/buffer.c
    third_party/minhook/src/hook.c
    third_party/minhook/src/trampoline.c
    third_party/minhook/src/hde/hde32.c
)
target_include_directories(minhook PUBLIC third_party/minhook/include)

add_library(dinput8 SHARED
    src/proxy_dinput8.cpp
    src/coop_config.cpp
    src/net_wsock_shim.cpp
    src/net_steam.cpp
    src/coop_core.cpp
    src/coop_ai_scaling.cpp
    src/coop_campaign_flow.cpp
    src/coop_saveload.cpp
    src/coop_launcher.cpp
    src/coop_overlay.cpp
    src/coop_qol.cpp
    src/test_harness.cpp
    src/dinput8.def
)

set_target_properties(dinput8 PROPERTIES
    PREFIX ""
    OUTPUT_NAME "dinput8"
    SUFFIX ".dll"
)

target_include_directories(dinput8 PRIVATE src)
target_link_libraries(dinput8 PRIVATE
    minhook
    ws2_32
    shell32
    advapi32
    user32
    gdi32
    winmm
)

if (MINGW)
    target_link_options(dinput8 PRIVATE
        -static
        -static-libgcc
        -static-libstdc++
        -Wl,--enable-stdcall-fixup
    )
endif()

add_executable(GeneralsCoopLauncher WIN32
    src/coop_launcher_app.cpp
    src/launcher.rc
)
target_include_directories(GeneralsCoopLauncher PRIVATE
    "F:/CCGenerals/_tools/webview2/build/native/include"
)
target_link_libraries(GeneralsCoopLauncher PRIVATE
    winhttp
    ole32
    uuid
    comctl32
    user32
    gdi32
    shell32
)
if (MINGW)
    target_link_options(GeneralsCoopLauncher PRIVATE
        -static
        -static-libgcc
        -static-libstdc++
    )
endif()
