# mt_add_transformation(<target> INPUT <file> OUTPUT <file> RULES <file>)
#
# Generates C++ from the configuration and builds it as the static library <target>. The generator runs again
# whenever one of the files changes. Include "<target>.h" and call mt::generated::<target>::transform.
function(mt_add_transformation target)
  cmake_parse_arguments(PARSE_ARGV 1 arg "" "INPUT;OUTPUT;RULES" "")
  if(arg_UNPARSED_ARGUMENTS OR NOT arg_INPUT OR NOT arg_OUTPUT OR NOT arg_RULES)
    message(FATAL_ERROR "mt_add_transformation(${target}): needs INPUT, OUTPUT and RULES, and nothing else")
  endif()
  foreach(file IN ITEMS INPUT OUTPUT RULES)
    get_filename_component(arg_${file} "${arg_${file}}" ABSOLUTE)
  endforeach()

  set(out_dir "${CMAKE_CURRENT_BINARY_DIR}/generated/${target}")
  file(MAKE_DIRECTORY "${out_dir}")
  add_custom_command(
    OUTPUT "${out_dir}/${target}.h" "${out_dir}/${target}.cpp" "${out_dir}/${target}_report.txt"
    COMMAND mt_generate --name ${target} --input "${arg_INPUT}" --output "${arg_OUTPUT}" --rules "${arg_RULES}"
            --out-dir "${out_dir}"
    DEPENDS mt_generate "${arg_INPUT}" "${arg_OUTPUT}" "${arg_RULES}"
    COMMENT "Generating transformation ${target}"
    VERBATIM)
  add_library(${target} STATIC "${out_dir}/${target}.cpp" "${out_dir}/${target}.h")
  target_include_directories(${target} PUBLIC "${out_dir}")
  target_link_libraries(${target} PUBLIC mt_runtime)
  mt_set_warnings(${target})
endfunction()
