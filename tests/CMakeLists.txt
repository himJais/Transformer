set(INSTALL_GTEST OFF)
set(gtest_force_shared_crt ON CACHE BOOL "Use the same runtime library as the project" FORCE)
FetchContent_Declare(googletest
  URL https://github.com/google/googletest/releases/download/v1.17.0/googletest-1.17.0.tar.gz
  URL_HASH SHA256=65fab701d9829d38cb77c14acdc431d2108bfdbf8979e40eb8ae567edf10b27c
  SYSTEM
  FIND_PACKAGE_ARGS NAMES GTest)
FetchContent_MakeAvailable(googletest)
include(GoogleTest)

# The generic example with a mandatory output field, using the same rules file.
mt_add_transformation(generic_mandatory
  INPUT ../examples/generic/input.json OUTPUT config/mandatory_output.json RULES ../examples/generic/rules.csv)
mt_add_transformation(language
  INPUT config/language_input.json OUTPUT config/language_output.json RULES config/language_rules.csv)
mt_add_transformation(calls
  INPUT config/calls_input.json OUTPUT config/calls_output.json RULES config/calls_rules.csv
  LOOKUPS config/units.csv config/colors.json)
mt_add_transformation(lists
  INPUT config/lists_input.json OUTPUT config/lists_output.json RULES config/lists_rules.csv)

find_package(Threads REQUIRED)
add_executable(mt_tests
  adapter_test.cpp
  csv_test.cpp
  datetime_test.cpp
  decimal_test.cpp
  example_test.cpp
  functions_test.cpp
  list_test.cpp
  expression_test.cpp
  generator_test.cpp
  json_test.cpp
  language_test.cpp
  net_test.cpp)
target_link_libraries(mt_tests PRIVATE
  mt_generator mt_net Threads::Threads card_example order_example generic_example generic_mandatory language calls lists GTest::gtest_main)
mt_set_warnings(mt_tests)
gtest_discover_tests(mt_tests)
