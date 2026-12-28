cmake_minimum_required(VERSION 3.25)
project(transformer LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(MT_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
include(CTest)  # provides BUILD_TESTING

function(mt_set_warnings target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8 $<$<BOOL:${MT_WARNINGS_AS_ERRORS}>:/WX>)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion
                                             $<$<BOOL:${MT_WARNINGS_AS_ERRORS}>:-Werror>)
  endif()
endfunction()

# Installed packages are preferred. Otherwise the release is downloaded and its checksum verified.
include(FetchContent)
FetchContent_Declare(nlohmann_json
  URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
  URL_HASH SHA256=42f6e95cad6ec532fd372391373363b62a14af6d771056dbfc86160e6dfff7aa
  SYSTEM
  FIND_PACKAGE_ARGS 3.11)
FetchContent_MakeAvailable(nlohmann_json)

set(MT_CUSTOM_FUNCTIONS functions/custom_functions.cpp CACHE FILEPATH
  "Source file that defines mt::register_custom_functions")

add_library(mt_runtime STATIC
  ${MT_CUSTOM_FUNCTIONS}
  runtime/src/datetime.cpp
  runtime/src/decimal.cpp
  runtime/src/evaluation.cpp
  runtime/src/functions.cpp
  runtime/src/json.cpp
  runtime/src/message.cpp)
target_include_directories(mt_runtime PUBLIC runtime/include)
target_link_libraries(mt_runtime PRIVATE nlohmann_json::nlohmann_json)
mt_set_warnings(mt_runtime)

add_library(mt_generator STATIC
  generator/src/csv.cpp
  generator/src/definition.cpp
  generator/src/expression.cpp
  generator/src/generator.cpp
  generator/src/lookup.cpp)
target_include_directories(mt_generator PUBLIC generator/src)
target_link_libraries(mt_generator PUBLIC mt_runtime)
mt_set_warnings(mt_generator)

add_executable(mt_generate generator/src/main.cpp)
target_link_libraries(mt_generate PRIVATE mt_generator)
mt_set_warnings(mt_generate)

# Optional TCP connections. The engine does not depend on it.
add_library(mt_net STATIC net/src/endpoints.cpp net/src/tcp.cpp)
target_include_directories(mt_net PUBLIC net/include)
target_link_libraries(mt_net PRIVATE mt_runtime $<$<PLATFORM_ID:Windows>:ws2_32>)
mt_set_warnings(mt_net)

include(cmake/MtAddTransformation.cmake)
add_subdirectory(examples/card)
add_subdirectory(examples/generic)
add_subdirectory(examples/order)

if(BUILD_TESTING)
  add_subdirectory(tests)
endif()
