set(POPN2_GEN_DIR "${CMAKE_SOURCE_DIR}/work/gen" CACHE PATH
    "Directory containing allegrexrecomp output (popn2_*.c)")

file(GLOB gen_srcs CONFIGURE_DEPENDS "${POPN2_GEN_DIR}/popn2_*.c")
if(NOT gen_srcs)
    message(FATAL_ERROR "No generated C files found in ${POPN2_GEN_DIR}. Run Passo 2 first.")
endif()

set(FFMPEG_ROOT "${CMAKE_SOURCE_DIR}/tools/ffmpeg" CACHE PATH "Portable FFmpeg root")
set(SDL2_ROOT "${CMAKE_SOURCE_DIR}/tools/sdl2/x86_64-w64-mingw32" CACHE PATH "Portable SDL2 MinGW root")
set(MINGW_BIN_ROOT "${CMAKE_SOURCE_DIR}/tools/llvm-mingw/x86_64-w64-mingw32/bin" CACHE PATH "Portable llvm-mingw runtime DLLs")

add_executable(popn2-game
    host.c
    hle_popn2.c
    at3_dec.c
    popn_input.c
    popn_overlay.c
    popn_save.c
    ${gen_srcs}
)

target_compile_definitions(popn2-game PRIVATE SDL_MAIN_HANDLED)

target_include_directories(popn2-game PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${POPN2_GEN_DIR}"
    "${FFMPEG_ROOT}/include"
)

target_link_libraries(popn2-game PRIVATE
    psprecomp
    "${FFMPEG_ROOT}/lib/libavcodec.dll.a"
    "${FFMPEG_ROOT}/lib/libavutil.dll.a"
)

if(MINGW)
    target_link_libraries(popn2-game PRIVATE pthread)
endif()

set_source_files_properties(${gen_srcs} PROPERTIES COMPILE_OPTIONS "-w")

# Stage runtime DLLs and default keymap.txt next to popn2-game.exe
add_custom_command(TARGET popn2-game POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${SDL2_ROOT}/bin/SDL2.dll"
        "${FFMPEG_ROOT}/bin/avcodec-62.dll"
        "${FFMPEG_ROOT}/bin/avutil-60.dll"
        "${FFMPEG_ROOT}/bin/swresample-6.dll"
        "${MINGW_BIN_ROOT}/libwinpthread-1.dll"
        "$<TARGET_FILE_DIR:popn2-game>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_SOURCE_DIR}/keymap.txt"
        "$<TARGET_FILE_DIR:popn2-game>/keymap.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_SOURCE_DIR}/controls.cfg"
        "$<TARGET_FILE_DIR:popn2-game>/controls.cfg"
    COMMENT "Staging portable runtime DLLs, keymap.txt and controls.cfg"
)
