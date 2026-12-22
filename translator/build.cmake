# Builds the offline subtitle translator (translator/main.cpp plus Mozilla's inference engine) into vendor/translator.
#   cmake -P translator/build.cmake
# On Windows run it where cl.exe is available; tools\build-win.bat does that. Takes several minutes, needed once.
# Engine: https://github.com/mozilla/translations, directory "inference", MPL-2.0.
cmake_minimum_required(VERSION 3.21)
set(COMMIT 69c16b73f5e907466799d79e14b8df2241479c41)

get_filename_component(ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(OUT "${ROOT}/vendor/translator")
if(NOT WORK)
    set(WORK "${ROOT}/vendor/translator-src")
endif()

function(run)
    execute_process(COMMAND ${ARGV} WORKING_DIRECTORY "${DIR}" COMMAND_ERROR_IS_FATAL ANY)
endfunction()

if(NOT EXISTS "${WORK}/ready-${COMMIT}")
    file(REMOVE_RECURSE "${WORK}")
    file(MAKE_DIRECTORY "${WORK}")
    set(DIR "${WORK}")
    run(git init -q)
    run(git config core.longpaths true)
    run(git config core.autocrlf false)
    run(git remote add origin https://github.com/mozilla/translations)
    run(git sparse-checkout set inference)
    run(git fetch -q --depth 1 --filter=blob:none origin ${COMMIT})
    run(git checkout -q FETCH_HEAD)
    set(MARIAN inference/marian-fork/src/3rd_party)
    run(git submodule update -q --init --recursive --depth 1
        inference/3rd_party/ssplit-cpp ${MARIAN}/sentencepiece ${MARIAN}/intgemm ${MARIAN}/ruy ${MARIAN}/simd_utils
        ${MARIAN}/onnxjs ${MARIAN}/fbgemm ${MARIAN}/nccl ${MARIAN}/simple-websocket-server)
    file(APPEND "${WORK}/inference/src/app/CMakeLists.txt"
         "\nadd_executable(icheiptv-translate \"${CMAKE_CURRENT_LIST_DIR}/main.cpp\")\n"
         "target_link_libraries(icheiptv-translate PRIVATE bergamot-translator-source)\n")
    file(TOUCH "${WORK}/ready-${COMMIT}")
endif()

# Its build fetches the submodules of the whole repository, training tools included, and stops at any warning.
set(LIST "${WORK}/inference/marian-fork/CMakeLists.txt")
file(READ "${LIST}" TEXT)
string(REPLACE "execute_process(COMMAND git submodule update --init --recursive --no-fetch" "execute_process(COMMAND git --version" TEXT "${TEXT}")
string(REPLACE "ALL_WARNINGS /WX; /W4;" "ALL_WARNINGS /W0;" TEXT "${TEXT}")
string(REPLACE "ALL_WARNINGS -Wall; -Werror; -Wextra;" "ALL_WARNINGS -w;" TEXT "${TEXT}")
file(WRITE "${LIST}" "${TEXT}")
if(CMAKE_HOST_WIN32) # the regular expression library has another name there and must use the same runtime library
    set(LIST "${WORK}/inference/3rd_party/ssplit-cpp/cmake/FindPCRE2.cmake")
    file(READ "${LIST}" TEXT)
    string(REPLACE "}pcre2-8\${" "}pcre2-8-static\${" TEXT "${TEXT}")
    string(REPLACE "    -DBUILD_SHARED_LIBS=OFF\n" "    -DBUILD_SHARED_LIBS=OFF -DPCRE2_STATIC_RUNTIME=ON\n" TEXT "${TEXT}")
    file(WRITE "${LIST}" "${TEXT}")
    set(LIST "${WORK}/inference/3rd_party/ssplit-cpp/CMakeLists.txt")
    file(READ "${LIST}" TEXT)
    string(REPLACE "if(PCRE2_FOUND)\n  include" "if(PCRE2_FOUND)\n  add_definitions(-DPCRE2_STATIC)\n  include" TEXT "${TEXT}")
    file(WRITE "${LIST}" "${TEXT}")
endif()

set(DIR "${WORK}")
# For the PCRE2 build inside:
set(ENV{CMAKE_POLICY_VERSION_MINIMUM} 3.5)
set(ENV{CMAKE_GENERATOR} Ninja)
# The least demanding instruction set: the heavy part (intgemm) picks the best one for the processor at run time.
run(${CMAKE_COMMAND} -S inference -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_ARCH=x86-64
    -DUSE_WASM_COMPATIBLE_SOURCE=ON -DSSPLIT_USE_INTERNAL_PCRE2=ON -DGIT_SUBMODULE=OFF -DUSE_DOXYGEN=OFF
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5)
run(${CMAKE_COMMAND} --build build --target icheiptv-translate)

if(CMAKE_HOST_WIN32)
    set(EXE .exe)
endif()
file(MAKE_DIRECTORY "${OUT}")
file(COPY_FILE "${WORK}/build/src/app/icheiptv-translate${EXE}" "${OUT}/icheiptv-translate${EXE}")
if(NOT CMAKE_HOST_WIN32)
    set(DIR "${OUT}")
    run(strip icheiptv-translate)
endif()
message(STATUS "Ready: ${OUT}/icheiptv-translate${EXE}")
