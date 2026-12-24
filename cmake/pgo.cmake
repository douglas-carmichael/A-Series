# Profile-guided optimisation of the sound-chip core (voices, filters, mixer, the effects interpreter), with clang.
#
# At configure time tools/pgo_train.cpp is built for the build machine, instrumented, and run: it plays made-up voices and
# effects on the chip (no firmware, no samples).  swp30core is then compiled with what that run counted.  The counts belong
# to the source, not to the machine code, so the same run serves a Windows cross-build and both halves of a macOS universal
# build.  Where it cannot be done (another compiler, no llvm-profdata, no profiling runtime) the build goes on without it.
#
# -DASERIES_PGO=OFF turns it off.

function(aseries_pgo target)
  if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang" OR CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    message(STATUS "No profile-guided optimisation: it needs clang (this is ${CMAKE_CXX_COMPILER_ID})")
    return()
  endif()

  set(dir ${CMAKE_BINARY_DIR}/pgo)
  set(train ${dir}/pgo_train)
  if(CMAKE_HOST_WIN32)
    set(train ${train}.exe)
  endif()
  file(MAKE_DIRECTORY ${dir})
  file(REMOVE ${dir}/swp30.profdata ${dir}/swp30.profraw)

  # for the build machine: the compiler itself, without the target's flags
  set(host_flags -O2 -std=c++20 -pthread -fprofile-instr-generate)
  if(CMAKE_HOST_APPLE)
    execute_process(COMMAND xcrun --sdk macosx --show-sdk-path OUTPUT_VARIABLE sdk OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(sdk)
      list(APPEND host_flags -isysroot ${sdk})
    endif()
    execute_process(COMMAND xcrun --find llvm-profdata OUTPUT_VARIABLE profdata OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  else()
    # the llvm-profdata of this very compiler: the format changes between versions
    execute_process(COMMAND ${CMAKE_CXX_COMPILER} -print-prog-name=llvm-profdata OUTPUT_VARIABLE profdata
                    OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  endif()
  if(NOT profdata OR NOT EXISTS "${profdata}")
    string(REGEX MATCH "^[0-9]+" major "${CMAKE_CXX_COMPILER_VERSION}")
    find_program(ASERIES_LLVM_PROFDATA NAMES llvm-profdata-${major} llvm-profdata)
    set(profdata "${ASERIES_LLVM_PROFDATA}")
  endif()
  if(NOT profdata OR NOT EXISTS "${profdata}")
    message(WARNING "No profile-guided optimisation: llvm-profdata not found")
    return()
  endif()

  set(smu ${PROJECT_SOURCE_DIR}/third_party/s-mu2000/src)
  set(sources ${PROJECT_SOURCE_DIR}/tools/pgo_train.cpp ${smu}/mame/sound/swp30.cpp ${smu}/mame/sound/swp30_jit.cpp
      ${smu}/compat/compat.cpp)
  # configure again (and so train again) when what is trained changes
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${sources} ${smu}/mame/sound/swp30.h)

  message(STATUS "Profile-guided optimisation: building and running the training program")
  execute_process(COMMAND ${CMAKE_CXX_COMPILER} ${host_flags} -I${smu} -I${smu}/compat -I${smu}/mame/sound ${sources} -o ${train}
                  RESULT_VARIABLE result ERROR_VARIABLE errors OUTPUT_QUIET)
  if(NOT result EQUAL 0)
    message(WARNING "No profile-guided optimisation: the training program did not build\n${errors}")
    return()
  endif()
  execute_process(COMMAND ${CMAKE_COMMAND} -E env LLVM_PROFILE_FILE=${dir}/swp30.profraw ${train}
                  RESULT_VARIABLE result ERROR_VARIABLE errors OUTPUT_QUIET TIMEOUT 600)
  if(NOT result EQUAL 0)
    message(WARNING "No profile-guided optimisation: the training program failed (${result})\n${errors}")
    return()
  endif()
  execute_process(COMMAND ${profdata} merge ${dir}/swp30.profraw -o ${dir}/swp30.profdata
                  RESULT_VARIABLE result ERROR_VARIABLE errors)
  if(NOT result EQUAL 0)
    message(WARNING "No profile-guided optimisation: llvm-profdata failed\n${errors}")
    return()
  endif()

  # (functions that differ between the build machine and the target, or that the run never reached, are compiled as usual)
  target_compile_options(${target} PRIVATE
    $<$<CONFIG:Release>:-fprofile-instr-use=${dir}/swp30.profdata>
    -Wno-profile-instr-unprofiled -Wno-profile-instr-out-of-date)
  get_target_property(own ${target} SOURCES)
  set_property(SOURCE ${own} APPEND PROPERTY OBJECT_DEPENDS ${dir}/swp30.profdata)
  message(STATUS "Profile-guided optimisation of ${target}: on")
endfunction()
