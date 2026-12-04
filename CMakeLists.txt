cmake_minimum_required(VERSION 3.21)

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "10.15" CACHE STRING "Minimum macOS version")
    if(NOT CMAKE_OSX_ARCHITECTURES)
        set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Universal binary")
    endif()
endif()

project(QuizArena VERSION 1.1.0 LANGUAGES C CXX)
set(QZ_VERSION_STRING "1.1.0")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    # Static CRT: the plugin DLL does not depend on a VC++ redistributable.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# ---------------------------------------------------------------------------
# FFGL SDK (Resolume) - pinned commit
# Override with -DFETCHCONTENT_SOURCE_DIR_FFGL=/path/to/ffgl for offline builds.
# ---------------------------------------------------------------------------
include(FetchContent)
set(FFGL_COMMIT 5b6e07840277df9ec35a228b9eb067636316350f)
FetchContent_Declare(ffgl
    URL https://github.com/resolume/ffgl/archive/${FFGL_COMMIT}.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_GetProperties(ffgl)
if(NOT ffgl_POPULATED)
    FetchContent_Populate(ffgl)
endif()
set(FFGL_LIB ${ffgl_SOURCE_DIR}/source/lib)

if(WIN32 AND NOT MSVC)
    # MinGW (cross) build: compile GLEW from source.
    FetchContent_Declare(glewsrc
        URL https://github.com/nigels-com/glew/releases/download/glew-2.1.0/glew-2.1.0.tgz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_GetProperties(glewsrc)
    if(NOT glewsrc_POPULATED)
        FetchContent_Populate(glewsrc)
    endif()
endif()

# ---------------------------------------------------------------------------
# Web pages embedded in the binary
# ---------------------------------------------------------------------------
set(QZ_WEB_CPP ${CMAKE_BINARY_DIR}/generated/WebAssets.cpp)
add_custom_command(
    OUTPUT ${QZ_WEB_CPP}
    COMMAND ${CMAKE_COMMAND} -DOUT=${QZ_WEB_CPP}
            "-DINPUTS=PlayHtml=${CMAKE_CURRENT_SOURCE_DIR}/web/play.html|AdminHtml=${CMAKE_CURRENT_SOURCE_DIR}/web/admin.html"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedFiles.cmake
    DEPENDS web/play.html web/admin.html cmake/EmbedFiles.cmake
    COMMENT "Embedding web pages"
    VERBATIM
)

# ---------------------------------------------------------------------------
# Core (no OpenGL): quiz state, web server, QR encoder
# ---------------------------------------------------------------------------
add_library(qz_core STATIC
    src/QuizState.cpp
    src/HttpServer.cpp
    src/Tunnel.cpp
    src/QrMatrix.cpp
    src/Platform.cpp
    third_party/qrcodegen/qrcodegen.cpp
    ${QZ_WEB_CPP}
)
target_include_directories(qz_core PUBLIC src third_party/qrcodegen third_party)
find_package(Threads REQUIRED)
target_link_libraries(qz_core PUBLIC Threads::Threads)
if(WIN32)
    target_compile_definitions(qz_core PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS _WIN32_WINNT=0x0601)
    target_link_libraries(qz_core PUBLIC ws2_32 iphlpapi shell32 ole32 uuid urlmon)
    if(MINGW AND CMAKE_HOST_UNIX)
        # The FFGL SDK includes <Windows.h>; MinGW headers on case-sensitive file systems are lowercase.
        file(WRITE ${CMAKE_BINARY_DIR}/compat/Windows.h "#include <windows.h>\n")
        target_include_directories(qz_core PUBLIC ${CMAKE_BINARY_DIR}/compat)
    endif()
endif()
if(MSVC)
    target_compile_options(qz_core PUBLIC $<$<COMPILE_LANGUAGE:CXX>:/utf-8> /bigobj)
endif()

# ---------------------------------------------------------------------------
# Plugins: English and Portuguese builds of the same source
# ---------------------------------------------------------------------------
function(add_qz_plugin target bundle_id lang_pt)
    add_library(${target} MODULE
        src/QuizArena.cpp
        src/QuizArena.h
        src/Shaders.h
        src/FontAtlas.cpp
        src/FontAtlas.h
        src/GLUtil.cpp
        src/GLUtil.h
        src/FallbackFont.h
        src/StbImpl.cpp
        ${FFGL_LIB}/FFGLSDK.cpp
    )
    target_compile_definitions(${target} PRIVATE QZ_VERSION="${QZ_VERSION_STRING}")
    if(lang_pt)
        target_compile_definitions(${target} PRIVATE QZ_LANG_PT)
    endif()
    target_include_directories(${target} PRIVATE ${FFGL_LIB} ${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb)
    target_link_libraries(${target} PRIVATE qz_core)

    if(WIN32)
        set(GLEW_DIR ${ffgl_SOURCE_DIR}/deps/glew-2.1.0)
        target_include_directories(${target} PRIVATE ${GLEW_DIR}/include)
        target_compile_definitions(${target} PRIVATE GLEW_STATIC)
        if(MSVC)
            target_link_libraries(${target} PRIVATE ${GLEW_DIR}/lib/Release/x64/glew32s.lib opengl32 advapi32)
            target_compile_options(${target} PRIVATE /W3 /MP)
        else()
            target_sources(${target} PRIVATE ${glewsrc_SOURCE_DIR}/src/glew.c)
            target_link_libraries(${target} PRIVATE opengl32 advapi32)
            target_link_options(${target} PRIVATE -static -static-libgcc -static-libstdc++ -s)
        endif()
        set_target_properties(${target} PROPERTIES PREFIX "" SUFFIX ".dll")

    elseif(APPLE)
        find_library(OPENGL_FRAMEWORK OpenGL REQUIRED)
        find_library(COCOA_FRAMEWORK Cocoa REQUIRED)
        target_link_libraries(${target} PRIVATE ${OPENGL_FRAMEWORK} ${COCOA_FRAMEWORK})
        target_compile_definitions(${target} PRIVATE GL_SILENCE_DEPRECATION)
        set_target_properties(${target} PROPERTIES
            BUNDLE TRUE
            BUNDLE_EXTENSION bundle
            MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/cmake/Info.plist.in
            MACOSX_BUNDLE_GUI_IDENTIFIER ${bundle_id}
            MACOSX_BUNDLE_BUNDLE_NAME ${target}
            MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
            MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
        )

    else()
        # Linux: only used for compile checks and the offscreen test host; Resolume does not run on Linux.
        find_package(OpenGL REQUIRED)
        find_package(GLEW REQUIRED)
        target_link_libraries(${target} PRIVATE GLEW::GLEW OpenGL::GL ${CMAKE_DL_LIBS})
        set_target_properties(${target} PROPERTIES PREFIX "")
    endif()
endfunction()

add_qz_plugin(QuizArena com.tiagoventura.quizarena OFF)
add_qz_plugin(QuizArena-PT com.tiagoventura.quizarena.pt ON)

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
option(QZ_BUILD_TESTS "Build tests, a standalone web server and the offscreen FFGL test host" OFF)
if(QZ_BUILD_TESTS)
    add_executable(quiz_tests tests/quiz_tests.cpp)
    target_link_libraries(quiz_tests PRIVATE qz_core)
    add_executable(quiz_server tests/quiz_server.cpp)
    target_link_libraries(quiz_server PRIVATE qz_core)
    if(NOT WIN32)
        add_executable(test_host tests/test_host.cpp)
        if(APPLE)
            target_link_libraries(test_host PRIVATE ${OPENGL_FRAMEWORK})
        else()
            find_package(OpenGL REQUIRED COMPONENTS OpenGL EGL)
            target_link_libraries(test_host PRIVATE GLEW::GLEW OpenGL::OpenGL OpenGL::EGL ${CMAKE_DL_LIBS})
        endif()
    endif()
endif()
