cmake_minimum_required(VERSION 3.16)
project(ai5_sdl2 LANGUAGES C CXX)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

find_package(SndFile REQUIRED)

if (NOT DEFINED AI5_VCS_TAG OR AI5_VCS_TAG STREQUAL "")
  execute_process(
    COMMAND git rev-parse --short HEAD
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    OUTPUT_VARIABLE AI5_VCS_TAG
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET)
  if (NOT AI5_VCS_TAG)
    set(AI5_VCS_TAG "retrom")
  endif()
endif()
set(VCS_TAG "${AI5_VCS_TAG}")
configure_file(version.h.in ${CMAKE_CURRENT_BINARY_DIR}/version.h @ONLY)

# Generate embedded font C sources deterministically into the build tree.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(GENERATED_FONT_SOURCES "")
function(ai5_embed_font font_file sym_name)
  set(out_c "${CMAKE_CURRENT_BINARY_DIR}/fonts/${sym_name}.c")
  add_custom_command(
    OUTPUT "${out_c}"
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_font_c.py"
            "${CMAKE_CURRENT_SOURCE_DIR}/${font_file}" "${out_c}" "${sym_name}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${font_file}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_font_c.py"
    COMMENT "Embedding ${font_file} as ${sym_name}"
    VERBATIM)
  list(APPEND GENERATED_FONT_SOURCES "${out_c}")
  set(GENERATED_FONT_SOURCES "${GENERATED_FONT_SOURCES}" PARENT_SCOPE)
endfunction()

ai5_embed_font("fonts/DotGothic16-Regular.ttf" "font_dotgothic")
ai5_embed_font("fonts/Kosugi-Regular.ttf" "font_kosugi")
ai5_embed_font("fonts/wine_tahoma.ttf" "font_tahoma")
ai5_embed_font("fonts/NotoSansJP-Thin.ttf" "font_noto")

set(NULIB_SOURCES
  subprojects/libai5/nulib/src/buffer.c
  subprojects/libai5/nulib/src/command.c
  subprojects/libai5/nulib/src/file.c
  subprojects/libai5/nulib/src/hashset.c
  subprojects/libai5/nulib/src/port.c
  subprojects/libai5/nulib/src/sds.c
  subprojects/libai5/nulib/src/utfsjis.c
)
if (EMSCRIPTEN)
  list(APPEND NULIB_SOURCES src/retrom_system.c)
else()
  list(APPEND NULIB_SOURCES subprojects/libai5/nulib/src/system.c)
endif()

set(LIBAI5_SOURCES
  subprojects/libai5/src/a6.c
  subprojects/libai5/src/anim.c
  subprojects/libai5/src/arc/open.c
  subprojects/libai5/src/ccd.c
  subprojects/libai5/src/cg/akb.c
  subprojects/libai5/src/cg/cg.c
  subprojects/libai5/src/cg/gp4.c
  subprojects/libai5/src/cg/gp8.c
  subprojects/libai5/src/cg/gpr.c
  subprojects/libai5/src/cg/gpx.c
  subprojects/libai5/src/cg/g16_24_32.c
  subprojects/libai5/src/cg/gcc.c
  subprojects/libai5/src/cg/png.c
  subprojects/libai5/src/game.c
  subprojects/libai5/src/lzss.c
  subprojects/libai5/src/mes/codes.c
  subprojects/libai5/src/mes/parse.c
  subprojects/libai5/src/mes/parse_aiw.c
  subprojects/libai5/src/mes/print.c
  subprojects/libai5/src/mes/print_aiw.c
  subprojects/libai5/src/mes/system.c
)

set(AI5_SOURCES
  src/aishimai.c
  src/anim.c
  src/asset.c
  src/audio.c
  src/audio_mixer.c
  src/backlog.c
  src/beyond.c
  src/classics.c
  src/cmdline.c
  src/cursor.c
  src/debug.c
  src/doukyuusei.c
  src/doukyuusei2.c
  src/dungeon.c
  src/effect.c
  src/gfx.c
  src/ini.c
  src/input.c
  src/isaku/isaku.c
  src/isaku/item_window.c
  src/kakyuusei.c
  src/main.c
  src/map.c
  src/menu.c
  src/popup_menu.c
  src/retrom_encoding.c
  src/retrom_font.c
  src/retrom_text_hook.c
  src/savedata.c
  src/shangrlia.c
  src/shuusaku/menu.c
  src/shuusaku/name.c
  src/shuusaku/schedule.c
  src/shuusaku/schedule_data.c
  src/shuusaku/shuusaku.c
  src/shuusaku/status.c
  src/shuusaku/view.c
  src/sys.c
  src/text.c
  src/texthook.c
  src/vm.c
  src/yuno.c
)

add_executable(ai5
  ${NULIB_SOURCES}
  ${LIBAI5_SOURCES}
  ${AI5_SOURCES}
  ${GENERATED_FONT_SOURCES}
)

target_compile_definitions(ai5 PRIVATE
  _DEFAULT_SOURCE
  AI5_DATA_DIR="/fonts"
  EMBED_DOTGOTHIC
  EMBED_KOSUGI
  EMBED_TAHOMA
  EMBED_NOTO
)

target_include_directories(ai5 PRIVATE
  ${CMAKE_CURRENT_BINARY_DIR}
  ${CMAKE_CURRENT_SOURCE_DIR}/include
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_SOURCE_DIR}/subprojects/libai5/include
  ${CMAKE_CURRENT_SOURCE_DIR}/subprojects/libai5/nulib/include
)

target_compile_options(ai5 PRIVATE
  -Wno-unused-parameter
  -Wno-sign-compare
)

target_link_libraries(ai5 PRIVATE m SndFile::sndfile)

if (NOT EMSCRIPTEN)
  find_package(Freetype REQUIRED)
  target_link_libraries(ai5 PRIVATE Freetype::Freetype)
endif()

if (EMSCRIPTEN)
  target_sources(ai5 PRIVATE
    src/retrom_host.c
    src/retrom_wasmfs.cpp
  )
  set(EMSDK_WASMFS_INCLUDE "${EMSCRIPTEN_ROOT_PATH}/system/lib/wasmfs")
  if (NOT EXISTS "${EMSDK_WASMFS_INCLUDE}/wasmfs.h" AND DEFINED ENV{EMSDK})
    set(EMSDK_WASMFS_INCLUDE "$ENV{EMSDK}/upstream/emscripten/system/lib/wasmfs")
  endif()
  target_include_directories(ai5 PRIVATE "${EMSDK_WASMFS_INCLUDE}")

  set(AI5_EM_PORTS
    --use-port=sdl2
    --use-port=sdl2_ttf
    --use-port=libpng
    --use-port=zlib
    --use-port=freetype
    --use-port=ogg
    --use-port=vorbis
  )
  target_compile_options(ai5 PRIVATE ${AI5_EM_PORTS})
  target_link_options(ai5 PRIVATE
    ${AI5_EM_PORTS}
    -sENVIRONMENT=web,worker
    -sMODULARIZE=1
    -sEXPORT_ES6=1
    -sMIN_SAFARI_VERSION=170000
    -sMIN_CHROME_VERSION=117
    -sMIN_FIREFOX_VERSION=118
    -sALLOW_MEMORY_GROWTH=1
    -sINITIAL_MEMORY=134217728
    -sMAXIMUM_MEMORY=1073741824
    -sWASM_WORKERS=1
    -sAUDIO_WORKLET=1
    -sPROXY_TO_PTHREAD=1
    -sOFFSCREEN_FRAMEBUFFER=1
    -sWASMFS=1
    -sEXIT_RUNTIME=0
    -sINCOMING_MODULE_JS_API=ENVIRONMENT,arguments,canvas,dynamicLibraries,elementPointerLock,instantiateWasm,locateFile,mainScriptUrlOrBlob,monitorRunDependencies,noExitRuntime,noInitialRun,onAbort,onExit,onRuntimeInitialized,postRun,preInit,preRun,print,printErr,setStatus,statusMessage,stderr,stdin,stdout,thisProgram,wasm,wasmBinary,websocket
    -sEXPORTED_RUNTIME_METHODS=FS,ENV,HEAPU8,HEAP32,UTF8ToString,stringToNewUTF8,stringToUTF8,PThread
    -sEXPORTED_FUNCTIONS=_main,_malloc,_free,_retrom_set_paused,_retrom_request_shutdown,_retrom_remove_event_listeners,_retrom_get_frame_count,_retrom_set_gamepad_mask,_retrom_set_dom_mouse_norm,_retrom_dialog_resolve,_retrom_text_dialog_resolve,_retrom_host_request_screenshot,_retrom_host_get_screenshot_status,_retrom_host_get_screenshot_ptr,_retrom_host_get_screenshot_width,_retrom_host_get_screenshot_height,_retrom_host_free_screenshot,_retrom_content_init_shared,_retrom_content_data_ptr,_retrom_content_add_file,_retrom_save_seed_file,_retrom_set_font_bytes,_retrom_set_text_hook_bytes,_retrom_text_hook_abi
    --js-library=${CMAKE_CURRENT_LIST_DIR}/platform/retrom/retrom_library.js
  )

  option(AI5_INSTALL_DIR "Install directory for ai5 wasm artifacts" "")
  if (AI5_INSTALL_DIR)
    install(
      FILES
        ${CMAKE_CURRENT_BINARY_DIR}/ai5.js
        ${CMAKE_CURRENT_BINARY_DIR}/ai5.wasm
      DESTINATION ${AI5_INSTALL_DIR})
  endif()
endif()
