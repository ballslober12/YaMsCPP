cmake_minimum_required(VERSION 3.16)
project(YaMusicCpp VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

if(MSVC)
  add_compile_options(/W3 /utf-8 /EHsc /permissive-)
else()
  add_compile_options(-Wall -Wextra -Wno-unused-parameter)
endif()

if(WIN32)
  add_compile_definitions(_WIN32_WINNT=0x0A00 NOMINMAX _CRT_SECURE_NO_WARNINGS SDL_MAIN_HANDLED)
endif()

find_package(Threads REQUIRED)
find_package(OpenSSL REQUIRED)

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

# ---------------------------------------------------------------- core library
add_library(yamusic
  src/http.cpp
  src/models.cpp
  src/client.cpp
)
target_include_directories(yamusic PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/include
  ${CMAKE_CURRENT_SOURCE_DIR}/third_party
)
target_link_libraries(yamusic PUBLIC OpenSSL::SSL OpenSSL::Crypto Threads::Threads)
if(WIN32)
  target_link_libraries(yamusic PUBLIC ws2_32 crypt32 bcrypt)
endif()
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
target_link_libraries(imgui PUBLIC ${YAM_SDL2_LIBS})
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
if(WIN32)
  # Keep the plain C main() entry point instead of SDL2main's WinMain wrapper.
  target_compile_definitions(yamusic-gui PRIVATE SDL_MAIN_HANDLED)
endif()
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
