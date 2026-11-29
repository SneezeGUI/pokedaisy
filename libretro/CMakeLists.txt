cmake_minimum_required(VERSION 3.18)
project(pokedaisy_gbc_libretro C)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5) # mGBA 0.10 declares an old minimum
set(CMAKE_C_STANDARD 11)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_C_VISIBILITY_PRESET hidden)
# Everything below, the pinned mGBA included, is built the way mGBA's own libretro target builds it.
foreach(feature BUILD_QT BUILD_SDL BUILD_GL BUILD_GLES2 BUILD_GLES3 BUILD_SHARED USE_DISCORD_RPC USE_LUA USE_FFMPEG USE_LIBZIP USE_PNG USE_SQLITE3 USE_ELF USE_LZMA USE_DEBUGGERS)
  set(${feature} OFF CACHE BOOL "" FORCE)
endforeach()
set(BUILD_STATIC OFF CACHE BOOL "" FORCE)
set(SKIP_LIBRARY ON CACHE BOOL "" FORCE)
set(BUILD_LIBRETRO ON CACHE BOOL "" FORCE)
set(MGBA ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/mgba)
if(NOT EXISTS ${MGBA}/CMakeLists.txt)
  message(FATAL_ERROR "Initialize the pinned core: git submodule update --init third_party/mgba")
endif()
add_subdirectory(${MGBA} mgba EXCLUDE_FROM_ALL)
# mGBA's own libretro target names the sources, definitions and includes of the minimal
# core; this one compiles the same set, with the companion layer added, into one object.
get_target_property(MGBA_SRC mgba_libretro SOURCES)
get_target_property(MGBA_DEFS mgba_libretro COMPILE_DEFINITIONS)
get_directory_property(MGBA_DIR_DEFS DIRECTORY ${MGBA} COMPILE_DEFINITIONS)
list(REMOVE_ITEM MGBA_DIR_DEFS USE_PTHREADS) # threading is off; pk_rewind.c is not built
get_target_property(MGBA_INC mgba_libretro INCLUDE_DIRECTORIES)
list(FILTER MGBA_SRC EXCLUDE REGEX "platform/libretro/libretro\\.c$") # pd_libretro.c includes it, renamed
set(APP ${CMAKE_CURRENT_SOURCE_DIR}/../app/src/main/cpp)
file(GLOB PD_CORE CONFIGURE_DEPENDS ../3ds/core/*.c)
add_library(pokedaisy_gbc_libretro SHARED ${MGBA_SRC} pd_libretro.c pd_lr_camera.c pd_cheats.c pd_lr_mem.c pd_lr_gameplay.c ${PD_CORE}
  ../linux/hud.c ../linux/quick_menu.c ../linux/fly.c ../linux/flight.c ../linux/flash.c ../linux/field_items.c ../linux/tm_teach.c ../linux/wild.c ../linux/gb_field.c
  ../linux/polished_field.c ../3ds/host/pd_items.c ../3ds/host/pd_rom_options.c
  pd_flight_area.c ${APP}/pk_call.c ${APP}/pk_flight.c ${APP}/pk_wide.c ${APP}/pk_wide_gb.c ${APP}/pk_gb_field.c)
set_source_files_properties(${APP}/pk_wide.c ${APP}/pk_wide_gb.c PROPERTIES COMPILE_OPTIONS -Wno-unused-parameter)
# The launcher core draws a Game Boy game's margins off the field as a glow; the app keeps plain bars (pk_wide_gb.c).
set_source_files_properties(${APP}/pk_wide_gb.c PROPERTIES COMPILE_DEFINITIONS PK_WIDE_GB_GLOW=1)
set_target_properties(pokedaisy_gbc_libretro PROPERTIES PREFIX "" COMPILE_DEFINITIONS "${MGBA_DEFS};${MGBA_DIR_DEFS};_GNU_SOURCE")
target_include_directories(pokedaisy_gbc_libretro PRIVATE ${MGBA_INC} ${MGBA}/include ${CMAKE_CURRENT_BINARY_DIR}/mgba/include ${MGBA}/src/platform/libretro ${MGBA}/src ../3ds/core ../linux ${APP})
target_link_libraries(pokedaisy_gbc_libretro PRIVATE m)
# Only retro_* leaves the object: a second mGBA is resident beside the stock core (ADR-0006).
# An ELF version script is Linux's: a Windows .dll exports the retro_* entry points by itself.
if(NOT WIN32)
  target_link_options(pokedaisy_gbc_libretro PRIVATE -Wl,--exclude-libs,ALL -Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/retro.map)
endif()

# gb_field_find over real carts (each matches only its own config, like the app's GbFieldTest): gb_field_test ROM NAME ...
add_executable(gb_field_test EXCLUDE_FROM_ALL test/gb_field_test.c)
set_target_properties(gb_field_test PROPERTIES COMPILE_DEFINITIONS "${MGBA_DEFS};${MGBA_DIR_DEFS};_GNU_SOURCE")
target_include_directories(gb_field_test PRIVATE ${MGBA_INC} ${MGBA}/include ${CMAKE_CURRENT_BINARY_DIR}/mgba/include ${MGBA}/src ../3ds/core ../linux ${APP})

enable_testing()
add_executable(core_gameplay_test test/core_gameplay_test.c pd_lr_gameplay.c ${PD_CORE}
  ../3ds/host/pd_items.c ../3ds/host/pd_rom_options.c ../linux/field_items.c ../linux/tm_teach.c ${MGBA}/src/util/crc32.c)
target_include_directories(core_gameplay_test PRIVATE ${MGBA_INC} ${MGBA}/include ${CMAKE_CURRENT_BINARY_DIR}/mgba/include ${MGBA}/src ../3ds/core ../linux ${APP})
target_compile_options(core_gameplay_test PRIVATE -Wall -Wextra -Werror -UNDEBUG)
target_link_libraries(core_gameplay_test PRIVATE m)
add_test(NAME core-gameplay COMMAND core_gameplay_test)
set_tests_properties(core-gameplay PROPERTIES LABELS synthetic)

add_executable(pd_lr_camera_test test/pd_lr_camera_test.c pd_lr_camera.c)
target_include_directories(pd_lr_camera_test PRIVATE ${APP})
target_compile_options(pd_lr_camera_test PRIVATE -Wall -Wextra -Werror -UNDEBUG)
target_link_libraries(pd_lr_camera_test PRIVATE m)
add_test(NAME lr-camera COMMAND pd_lr_camera_test)
set_tests_properties(lr-camera PROPERTIES LABELS synthetic)

find_package(Python3 COMPONENTS Interpreter REQUIRED)
add_executable(pd_lr_host EXCLUDE_FROM_ALL test/pd_lr_host.c)
target_include_directories(pd_lr_host PRIVATE ${MGBA}/src/platform/libretro)
target_link_libraries(pd_lr_host PRIVATE ${CMAKE_DL_LIBS} m)
add_test(NAME core-cheats COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/test_cheats.py
  $<TARGET_FILE:pd_lr_host> $<TARGET_FILE:pokedaisy_gbc_libretro> ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(core-cheats PROPERTIES LABELS synthetic TIMEOUT 60)
add_test(NAME core-camera-input COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/test_camera.py
  $<TARGET_FILE:pd_lr_host> $<TARGET_FILE:pokedaisy_gbc_libretro> ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(core-camera-input PROPERTIES LABELS synthetic TIMEOUT 60)
add_dependencies(core_gameplay_test pd_lr_host pd_lr_camera_test pokedaisy_gbc_libretro)

# Optional retail-ROM checks, documented in test/README.md. Empty arguments skip a missing cart.
set(PD_FIRERED_ROM "" CACHE FILEPATH "Optional retail FireRed rev 1 ROM for core-gameplay-retail")
set(PD_EMERALD_ROM "" CACHE FILEPATH "Optional retail Emerald ROM for core-gameplay-retail")
set(PD_UNBOUND_ROM "" CACHE FILEPATH "Optional Unbound ROM for core-gameplay-retail")
if(PD_FIRERED_ROM OR PD_EMERALD_ROM OR PD_UNBOUND_ROM)
  add_test(NAME core-gameplay-retail COMMAND core_gameplay_test "${PD_FIRERED_ROM}" "${PD_EMERALD_ROM}" "${PD_UNBOUND_ROM}")
  set_tests_properties(core-gameplay-retail PROPERTIES LABELS retail)
endif()
