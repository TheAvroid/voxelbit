# rockybridge -- the Earth through Rocky, behind a C interface (rockybridge.h),
# plus rocky2vb, which uses it to write the engine's .vbdem/.vbcov.
#
# Needs Rocky INSTALLED (C:/Users/mrwbh/rocky -> build/configure.bat and
# build/build.bat, which install to C:/Users/mrwbh/install) and its vcpkg
# dependencies (C:/Users/mrwbh/build/vcpkg_installed). See build.bat here.
cmake_minimum_required(VERSION 3.20)
project(rockybridge CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(rocky CONFIG REQUIRED)

add_library(rockybridge SHARED rockybridge.cpp rockybridge.h)
target_link_libraries(rockybridge PRIVATE rocky::rocky)
# Rocky is built WITH GDAL but does not export the define its headers gate on.
target_compile_definitions(rockybridge PRIVATE NOMINMAX ROCKY_HAS_GDAL)

add_executable(rocky2vb rocky2vb.cpp)
target_link_libraries(rocky2vb PRIVATE rockybridge)
target_compile_definitions(rocky2vb PRIVATE NOMINMAX _CRT_SECURE_NO_WARNINGS)

install(TARGETS rockybridge rocky2vb RUNTIME DESTINATION bin LIBRARY DESTINATION lib ARCHIVE DESTINATION lib)
