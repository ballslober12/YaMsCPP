cmake_minimum_required(VERSION 3.16)
project(YaMusicCpp VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(YAM_MINGW "Cross-compile for Windows with MinGW using explicit library roots" OFF)
option(YAM_STATIC "Link Windows libraries statically (MinGW only)" OFF)
set(YAM_SDL2_ROOT "" CACHE PATH "Directory containing extracted SDL2*-mingw packages")
set(YAM_OPENSSL_ROOT "" CACHE PATH "Directory containing a MinGW cross-built OpenSSL install")

if(MSVC)
  add_compile_options(/W3 /utf-8 /EHsc /permissive-)
else()
  add_compile_options(-Wall -Wextra -Wno-unused-parameter)
endif()

if(WIN32)
  add_compile_definitions(_WIN32_WINNT=0x0A00 NOMINMAX _CRT_SECURE_NO_WARNINGS SDL_MAIN_HANDLED)
endif()

find_package(Threads REQUIRED)

if(YAM_MINGW)
  # MinGW cross-builds use the official SDL2 mingw dev packages and a
  # cross-compiled OpenSSL; avoid picking up host libraries.
  if(NOT YAM_SDL2_ROOT OR NOT YAM_OPENSSL_ROOT)
    message(FATAL_ERROR "YAM_MINGW requires -DYAM_SDL2_ROOT=<dir> -DYAM_OPENSSL_ROOT=<dir>")
  endif()
  set(_yam_sdl_suffix "/x86_64-w64-mingw32")
  set(YAM_SDL2_INCLUDE_DIRS "")
  foreach(_pkg IN ITEMS SDL2 SDL2_mixer SDL2_image)
    file(GLOB _inc "${YAM_SDL2_ROOT}/${_pkg}-*/${_yam_sdl_suffix}/include")
    if(NOT _inc)
      message(FATAL_ERROR "Missing ${_pkg} headers under ${YAM_SDL2_ROOT}")
    endif()
    list(GET _inc 0 _inc0)
    list(APPEND YAM_SDL2_INCLUDE_DIRS "${_inc0}" "${_inc0}/SDL2")
  endforeach()
  set(YAM_OPENSSL_INCLUDE_DIRS "${YAM_OPENSSL_ROOT}/include")

  if(YAM_STATIC)
    set(_libext ".a")
    add_link_options(-static -static-libgcc -static-libstdc++)
  else()
    set(_libext ".dll.a")
  endif()
  set(YAM_SDL2_LIBS "")
  foreach(_pkg IN ITEMS SDL2 SDL2_mixer SDL2_image)
    file(GLOB _lib "${YAM_SDL2_ROOT}/${_pkg}-*/${_yam_sdl_suffix}/lib/lib${_pkg}${_libext}")
    if(NOT _lib)
      message(FATAL_ERROR "Missing ${_pkg} library (${_libext}) under ${YAM_SDL2_ROOT}")
    endif()
    list(GET _lib 0 _lib0)
    list(APPEND YAM_SDL2_LIBS "${_lib0}")
  endforeach()
  list(GET YAM_SDL2_LIBS 0 YAM_SDL2_LIB)
  list(GET YAM_SDL2_LIBS 1 YAM_SDL2MIXER_LIBS)
  list(GET YAM_SDL2_LIBS 2 YAM_SDL2IMAGE_LIBS)
  set(YAM_OPENSSL_LIBS "${YAM_OPENSSL_ROOT}/lib64/libssl${_libext}"
                       "${YAM_OPENSSL_ROOT}/lib64/libcrypto${_libext}")
  set(YAM_WIN32_SYSTEM_LIBS ws2_32 crypt32 bcrypt winmm setupapi imm32 version cfgmgr32 ole32 uuid shell32)
else()
  find_package(OpenSSL REQUIRED)
  set(YAM_OPENSSL_INCLUDE_DIRS "")
  set(YAM_OPENSSL_LIBS OpenSSL::SSL OpenSSL::Crypto)
  set(YAM_WIN32_SYSTEM_LIBS "")
  if(WIN32)
    # Install SDL2, SDL2_mixer, SDL2_image and OpenSSL with vcpkg:
    #   vcpkg install sdl2:x64-windows sdl2-mixer:x64-windows sdl2-image:x64-windows openssl:x64-windows
    # Then pass -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake
    find_package(SDL2 CONFIG REQUIRED)
    find_package(SDL2_mixer CONFIG REQUIRED)
    find_package(SDL2_image CONFIG REQUIRED)
    set(YAM_SDL2_LIBS SDL2::SDL2)
    set(YAM_SDL2MIXER_LIBS SDL2_mixer::SDL2_mixer)
    set(YAM_SDL2IMAGE_LIBS SDL2_image::SDL2_image)
    set(YAM_SDL2_INCLUDE_DIRS "")
    if(WIN32)
      list(APPEND YAM_WIN32_SYSTEM_LIBS ws2_32 crypt32 bcrypt)
    endif()
  else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(SDL2 REQUIRED sdl2)
    pkg_check_modules(SDL2_MIXER REQUIRED SDL2_mixer)
    pkg_check_modules(SDL2_IMAGE REQUIRED SDL2_image)
    set(YAM_SDL2_LIBS ${SDL2_LIBRARIES})
    set(YAM_SDL2MIXER_LIBS ${SDL2_MIXER_LIBRARIES})
    set(YAM_SDL2IMAGE_LIBS ${SDL2_IMAGE_LIBRARIES})
    set(YAM_SDL2_INCLUDE_DIRS ${SDL2_INCLUDE_DIRS} ${SDL2_MIXER_INCLUDE_DIRS} ${SDL2_IMAGE_INCLUDE_DIRS})
  endif()
endif()

# ---------------------------------------------------------------- core library
add_library(yamusic
  src/http.cpp
  src/models.cpp
  src/client.cpp
)
target_include_directories(yamusic PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/include
  ${CMAKE_CURRENT_SOURCE_DIR}/third_party
  ${YAM_OPENSSL_INCLUDE_DIRS}
)
target_link_libraries(yamusic PUBLIC ${YAM_OPENSSL_LIBS} Threads::Threads ${YAM_WIN32_SYSTEM_LIBS})
target_compile_definitions(yamusic PUBLIC CPPHTTPLIB_OPENSSL_SUPPORT)

# ---------------------------------------------------------------- gui app
set(IMGUI_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui)
add_library(imgui STATIC
  ${IMGUI_DIR}/imgui.cpp
  ${IMGUI_DIR}/imgui_draw.cpp
  ${IMGUI_DIR}/imgui_tables.cpp
  ${IMGUI_DIR}/imgui_widgets.cpp
  ${IMGUI_DIR}/backends/imgui_impl_sdl2.cpp
  ${IMGUI_DIR}/backends/imgui_impl_sdlrenderer2.cpp
)
target_include_directories(imgui PUBLIC ${IMGUI_DIR} ${IMGUI_DIR}/backends ${YAM_SDL2_INCLUDE_DIRS})
target_link_libraries(imgui PUBLIC ${YAM_SDL2_LIB})
if(NOT WIN32)
  target_link_directories(imgui PUBLIC ${SDL2_LIBRARY_DIRS})
endif()

add_executable(yamusic-gui
  app/main.cpp
  app/app.cpp
  app/audio.cpp
  app/image_cache.cpp
  app/config.cpp
  app/discord_rpc.cpp
  app/id3.cpp
)
target_include_directories(yamusic-gui PRIVATE app ${YAM_SDL2_INCLUDE_DIRS})
target_link_libraries(yamusic-gui PRIVATE yamusic imgui
  ${YAM_SDL2_LIBS} ${YAM_SDL2MIXER_LIBS} ${YAM_SDL2IMAGE_LIBS})
if(NOT WIN32)
  target_link_directories(yamusic-gui PRIVATE ${SDL2_LIBRARY_DIRS} ${SDL2_MIXER_LIBRARY_DIRS} ${SDL2_IMAGE_LIBRARY_DIRS})
endif()

# Bundle a CA root bundle and a Cyrillic-capable font next to the Windows exe.
if(WIN32)
  add_custom_command(TARGET yamusic-gui POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:yamusic-gui>/assets/fonts"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "${CMAKE_CURRENT_SOURCE_DIR}/platforms/ps5/assets/cacert.pem"
      "$<TARGET_FILE_DIR:yamusic-gui>/assets/cacert.pem"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "${CMAKE_CURRENT_SOURCE_DIR}/platforms/ps5/assets/fonts/DejaVuSans.ttf"
      "$<TARGET_FILE_DIR:yamusic-gui>/assets/fonts/DejaVuSans.ttf"
    COMMENT "Bundling CA bundle and font for Windows")
endif()

# For MinGW dynamic builds copy the required runtime DLLs next to the exe.
if(YAM_MINGW AND NOT YAM_STATIC)
  set(_yam_dlls "")
  foreach(_dll IN ITEMS SDL2 SDL2_image SDL2_mixer)
    file(GLOB _found "${YAM_SDL2_ROOT}/${_dll}-*/x86_64-w64-mingw32/bin/${_dll}.dll")
    if(_found)
      list(GET _found 0 _found0)
      list(APPEND _yam_dlls "${_found0}")
    endif()
  endforeach()
  list(APPEND _yam_dlls
    "${YAM_OPENSSL_ROOT}/bin/libssl-3-x64.dll"
    "${YAM_OPENSSL_ROOT}/bin/libcrypto-3-x64.dll")
  file(GLOB _gcc_dlls "/usr/lib/gcc/x86_64-w64-mingw32/*/libstdc++-6.dll"
                      "/usr/lib/gcc/x86_64-w64-mingw32/*/libgcc_s_seh-1.dll"
                      "/usr/x86_64-w64-mingw32/lib/libwinpthread-1.dll")
  list(APPEND _yam_dlls ${_gcc_dlls})
  add_custom_command(TARGET yamusic-gui POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_yam_dlls} "$<TARGET_FILE_DIR:yamusic-gui>"
    COMMENT "Copying MinGW runtime DLLs")
endif()

# ---------------------------------------------------------------- cli (headless API demo)
add_executable(yamusic-cli cli/main.cpp)
target_link_libraries(yamusic-cli PRIVATE yamusic)

# ---------------------------------------------------------------- tests
enable_testing()
add_executable(yamusic-tests tests/test_core.cpp)
target_link_libraries(yamusic-tests PRIVATE yamusic)
add_test(NAME core COMMAND yamusic-tests)

add_executable(yamusic-id3-test tests/test_id3.cpp app/id3.cpp)
target_include_directories(yamusic-id3-test PRIVATE app ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(yamusic-id3-test PRIVATE yamusic)
add_test(NAME id3 COMMAND yamusic-id3-test)

add_executable(yamusic-discord-test tests/test_discord_rpc.cpp app/discord_rpc.cpp)
target_include_directories(yamusic-discord-test PRIVATE app)

install(TARGETS yamusic-gui yamusic-cli RUNTIME DESTINATION bin)
