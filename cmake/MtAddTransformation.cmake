# mt_add_transformation(<target> INPUT <file> OUTPUT <file> RULES <file> [LOOKUPS <file>...])
#
# A lookup table is named after its file without the extension: currency.csv is the table 'currency'.
#
# Generates C++ from the configuration and builds it as the static library <target>. The generator runs again
# whenever one of the files changes. Include "<target>.h" and call mt::generated::<target>::transform.
function(mt_add_transformation target)
  cmake_parse_arguments(PARSE_ARGV 1 arg "" "INPUT;OUTPUT;RULES" "LOOKUPS")
  if(arg_UNPARSED_ARGUMENTS OR NOT arg_INPUT OR NOT arg_OUTPUT OR NOT arg_RULES)
    message(FATAL_ERROR "mt_add_transformation(${target}): needs INPUT, OUTPUT and RULES, and optionally LOOKUPS")
  endif()
  foreach(file IN ITEMS INPUT OUTPUT RULES)
    get_filename_component(arg_${file} "${arg_${file}}" ABSOLUTE)
  endforeach()

  set(lookup_files "")
  set(lookup_options "")
  foreach(file IN LISTS arg_LOOKUPS)
    get_filename_component(path "${file}" ABSOLUTE)
    get_filename_component(table "${file}" NAME_WLE)
    list(APPEND lookup_files "${path}")
    list(APPEND lookup_options --lookup "${table}=${path}")
  endforeach()

  set(out_dir "${CMAKE_CURRENT_BINARY_DIR}/generated/${target}")
  file(MAKE_DIRECTORY "${out_dir}")
  add_custom_command(
    OUTPUT "${out_dir}/${target}.h" "${out_dir}/${target}.cpp" "${out_dir}/${target}_report.txt"
    COMMAND mt_generate --name ${target} --input "${arg_INPUT}" --output "${arg_OUTPUT}" --rules "${arg_RULES}"
            --out-dir "${out_dir}" ${lookup_options}
    DEPENDS mt_generate "${arg_INPUT}" "${arg_OUTPUT}" "${arg_RULES}" ${lookup_files}
    COMMENT "Generating transformation ${target}"
    VERBATIM)
  add_library(${target} STATIC "${out_dir}/${target}.cpp" "${out_dir}/${target}.h")
  target_include_directories(${target} PUBLIC "${out_dir}")
  target_link_libraries(${target} PUBLIC mt_runtime)
  mt_set_warnings(${target})
endfunction()
