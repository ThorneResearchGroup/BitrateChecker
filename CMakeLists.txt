cmake_minimum_required(VERSION 3.12)
project(BitrateChecker C)

set(CMAKE_C_STANDARD 23)

if(MSVC)
    add_compile_options(/LTCG /O2 /Ox /arch:AVX2 /fp:fast /Ob2 /OPT:REF /OPT:ICF)
    add_link_options(/LTCG)
else()
    add_compile_options(-O3 -march=native -ftree-vectorize -ffast-math -finline-functions -funroll-loops -fdata-sections -ffunction-sections -fschedule-insns2)
    add_link_options(-Wl,--gc-sections)
endif()

add_executable(BitrateChecker main.c)