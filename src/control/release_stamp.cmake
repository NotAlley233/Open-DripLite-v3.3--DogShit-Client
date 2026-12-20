string(RANDOM LENGTH 32 ALPHABET "0123456789abcdef" build_id)
get_filename_component(output_directory "${OUTPUT}" DIRECTORY)
file(MAKE_DIRECTORY "${output_directory}")
file(WRITE "${OUTPUT}" "OPENDRIP_RELEASE_BUILD_ID RCDATA { \"${build_id}\" }\n")
