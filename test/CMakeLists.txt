spisor_bound_tests()

set(custom_provider_spisor_test_directory ${spisor_library_SOURCE_DIR}/test)

file(GLOB custom_provider_vectors CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/vectors/endpoints/*.json)
list(SORT custom_provider_vectors)
string(REPLACE ";" "\n" custom_provider_vector_lines "${custom_provider_vectors}")
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/vectors.txt "${custom_provider_vector_lines}\n")

function(custom_provider_test name allocator)
    add_executable(${name} ${name}.c ${ARGN})
    target_link_libraries(${name} PRIVATE custom_provider_objects forebay_objects ${allocator})
    target_include_directories(${name} PRIVATE ${forebay_library_SOURCE_DIR}/test
        ${custom_provider_spisor_test_directory})
    target_compile_definitions(${name} PRIVATE CUSTOM_PROVIDER_SCRATCH_PATH="${CMAKE_CURRENT_BINARY_DIR}"
        CUSTOM_PROVIDER_MANIFEST_PATH="${PROJECT_SOURCE_DIR}/plugin.json")
    spisor_strict_warnings(${name})
    add_test(NAME ${name} COMMAND ${name})
endfunction()

custom_provider_test(vectors_test spisor_allocator)
target_link_libraries(vectors_test PRIVATE spisor_vector_reader)
target_compile_definitions(vectors_test PRIVATE VECTOR_LIST="${CMAKE_CURRENT_BINARY_DIR}/vectors.txt" VECTOR_COUNT=63)

custom_provider_test(provider_test spisor_allocator)
custom_provider_test(answer_test spisor_allocator)
custom_provider_test(cooldown_test spisor_allocator)
custom_provider_test(responses_test spisor_allocator)
custom_provider_test(secret_test spisor_allocator)
custom_provider_test(services_test spisor_allocator)
target_compile_definitions(services_test PRIVATE CUSTOM_PROVIDER_SERVICES_PATH="${PROJECT_SOURCE_DIR}/services.json"
    CUSTOM_PROVIDER_SERVICES_SCHEMA_PATH="${PROJECT_SOURCE_DIR}/services.schema.json")
custom_provider_test(stream_test spisor_allocator)
custom_provider_test(models_test spisor_allocator ${PROJECT_SOURCE_DIR}/src/plugin_keys.c)
custom_provider_test(keys_test spisor_allocator ${PROJECT_SOURCE_DIR}/src/plugin_keys.c)
custom_provider_test(accounts_test spisor_allocator ${PROJECT_SOURCE_DIR}/src/plugin_keys.c)
custom_provider_test(out_of_memory_test spisor_allocator_counting ${PROJECT_SOURCE_DIR}/src/plugin_keys.c)

# The test is the plugin's host, so it defines the functions of weivel/c's context the plugin calls and links none.
custom_provider_test(plugin_test spisor_allocator ${PROJECT_SOURCE_DIR}/src/plugin.c
    ${PROJECT_SOURCE_DIR}/src/plugin_config.c ${PROJECT_SOURCE_DIR}/src/plugin_keys.c)

add_test(NAME sources_are_ascii
    COMMAND ${CMAKE_COMMAND} -DDIRECTORY=${PROJECT_SOURCE_DIR}/src
        -P ${custom_provider_spisor_test_directory}/ascii_check.cmake)

# A test-only C plugin consuming forebay.connector, as a proxy does, which the proof lists beside the provider.
add_library(provider_caller_plugin SHARED caller_plugin.c)
target_link_libraries(provider_caller_plugin PRIVATE weivel_c_shared)
target_include_directories(provider_caller_plugin PRIVATE ${forebay_library_SOURCE_DIR}/include
    ${forebay_library_SOURCE_DIR}/test ${spisor_library_SOURCE_DIR}/include)
set_target_properties(provider_caller_plugin PROPERTIES PREFIX "" OUTPUT_NAME provider-caller SUFFIX ".plugin"
    C_VISIBILITY_PRESET hidden SPISOR_TEST_ONLY TRUE)
spisor_strict_warnings(provider_caller_plugin)

spisor_add_host_proof(NAME proof_test SOURCES proof_test.c vendor_server.c)
target_include_directories(proof_test PRIVATE ${forebay_library_SOURCE_DIR}/test)
target_compile_definitions(proof_test PRIVATE PROVIDER_SOURCE_PATH="${PROJECT_SOURCE_DIR}"
    PROVIDER_PLUGIN_PATH="$<TARGET_FILE:custom_provider>" CALLER_PLUGIN_PATH="$<TARGET_FILE:provider_caller_plugin>"
    FOREBAY_LIBRARY_PATH="$<TARGET_FILE:forebay_library>"
    FOREBAY_LIBRARY_SOURCE_PATH="${forebay_library_SOURCE_DIR}")
add_dependencies(proof_test custom_provider provider_caller_plugin forebay_library)
