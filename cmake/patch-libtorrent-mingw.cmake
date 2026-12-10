# Patch libtorrent's random_engine() for MinGW.
# MinGW frees a thread_local object's memory before running its destructor. random_engine()
# keeps a thread_local std::seed_seq, which owns heap memory, so every libtorrent thread that
# used it freed a garbage pointer on exit (heap corruption, error c0000374). The seed is only
# needed to construct the generator, and std::mt19937 has no destructor to run. Idempotent.
cmake_minimum_required(VERSION 3.20)
if(NOT DEFINED SRC)
    message(FATAL_ERROR "SRC not set")
endif()

set(_file "${SRC}/src/random.cpp")
file(READ "${_file}" _content)
string(FIND "${_content}" "sprout: seed is not thread_local" _done)
if(NOT _done EQUAL -1)
    return()
endif()

set(_old_seed "thread_local static std::seed_seq seed({dev(), dev(), dev(), dev()});")
set(_old_rng "thread_local static std::mt19937 rng(seed);")
string(FIND "${_content}" "${_old_seed}" _seed_at)
string(FIND "${_content}" "${_old_rng}" _rng_at)
if(_seed_at EQUAL -1 OR _rng_at EQUAL -1)
    message(FATAL_ERROR "libtorrent's random.cpp changed: check whether random_engine() still "
                        "has a thread_local std::seed_seq, then update or drop this patch")
endif()

string(REPLACE "${_old_seed}"
    "// sprout: seed is not thread_local, see cmake/patch-libtorrent-mingw.cmake"
    _content "${_content}")
string(REPLACE "${_old_rng}"
    "thread_local static std::mt19937 rng = [&] {
				std::seed_seq seed({dev(), dev(), dev(), dev()});
				return std::mt19937(seed);
			}();"
    _content "${_content}")
file(WRITE "${_file}" "${_content}")
message(STATUS "libtorrent: patched random_engine() for MinGW")
