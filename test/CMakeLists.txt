spisor_bound_tests()

set(custom_connector_spisor_test_directory ${spisor_library_SOURCE_DIR}/test)

file(GLOB custom_connector_vectors CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/vectors/providers/*.json)
list(SORT custom_connector_vectors)
string(REPLACE ";" "\n" custom_connector_vector_lines "${custom_connector_vectors}")
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/vectors.txt "${custom_connector_vector_lines}\n")

function(custom_connector_test name allocator)
    add_executable(${name} ${name}.c ${ARGN})
    target_link_libraries(${name} PRIVATE custom_connector_objects forebay_objects ${allocator})
    target_include_directories(${name} PRIVATE ${forebay_library_SOURCE_DIR}/test
        ${custom_connector_spisor_test_directory})
    target_compile_definitions(${name} PRIVATE CUSTOM_CONNECTOR_SCRATCH_PATH="${CMAKE_CURRENT_BINARY_DIR}"
        CUSTOM_CONNECTOR_MANIFEST_PATH="${PROJECT_SOURCE_DIR}/plugin.json")
    spisor_strict_warnings(${name})
    add_test(NAME ${name} COMMAND ${name})
endfunction()

custom_connector_test(vectors_test spisor_allocator)
target_link_libraries(vectors_test PRIVATE spisor_vector_reader)
target_compile_definitions(vectors_test PRIVATE VECTOR_LIST="${CMAKE_CURRENT_BINARY_DIR}/vectors.txt" VECTOR_COUNT=63)

custom_connector_test(connector_test spisor_allocator)
custom_connector_test(answer_test spisor_allocator)
custom_connector_test(cooldown_test spisor_allocator)
custom_connector_test(responses_test spisor_allocator)
custom_connector_test(secret_test spisor_allocator)
custom_connector_test(services_test spisor_allocator)
target_compile_definitions(services_test PRIVATE CUSTOM_CONNECTOR_SERVICES_PATH="${PROJECT_SOURCE_DIR}/services.json"
    CUSTOM_CONNECTOR_SERVICES_SCHEMA_PATH="${PROJECT_SOURCE_DIR}/services.schema.json")
custom_connector_test(stream_test spisor_allocator)
custom_connector_test(models_test spisor_allocator ${PROJECT_SOURCE_DIR}/src/plugin_keys.c)
custom_connector_test(keys_test spisor_allocator ${PROJECT_SOURCE_DIR}/src/plugin_keys.c)
custom_connector_test(accounts_test spisor_allocator ${PROJECT_SOURCE_DIR}/src/plugin_keys.c)
custom_connector_test(out_of_memory_test spisor_allocator_counting ${PROJECT_SOURCE_DIR}/src/plugin_keys.c)

# The system's credential store is a fake one, so the test never reaches the store of who runs it.
custom_connector_test(takeover_test spisor_allocator ${spisor_library_SOURCE_DIR}/runtime/test/fake_secret_backend.c)
target_include_directories(takeover_test PRIVATE ${spisor_library_SOURCE_DIR}/runtime/test ${spisor_library_SOURCE_DIR}/src)
target_link_libraries(takeover_test PRIVATE takeover_objects runtime_objects runtime_path_entry ${takeover_libraries})

# The test is the plugin's host, so it defines the functions of weivel/c's context the plugin calls and links none.
custom_connector_test(plugin_test spisor_allocator ${PROJECT_SOURCE_DIR}/src/plugin.c
    ${PROJECT_SOURCE_DIR}/src/plugin_config.c ${PROJECT_SOURCE_DIR}/src/plugin_keys.c)

add_test(NAME sources_are_ascii
    COMMAND ${CMAKE_COMMAND} -DDIRECTORY=${PROJECT_SOURCE_DIR}/src
        -P ${custom_connector_spisor_test_directory}/ascii_check.cmake)

# A test-only C plugin consuming forebay.connector, as a proxy does, which the proof lists beside the connector.
add_library(connector_caller_plugin SHARED caller_plugin.c)
target_link_libraries(connector_caller_plugin PRIVATE weivel_c_shared)
target_include_directories(connector_caller_plugin PRIVATE ${forebay_library_SOURCE_DIR}/include
    ${forebay_library_SOURCE_DIR}/test ${spisor_library_SOURCE_DIR}/include)
set_target_properties(connector_caller_plugin PROPERTIES PREFIX "" OUTPUT_NAME connector-caller SUFFIX ".plugin"
    C_VISIBILITY_PRESET hidden SPISOR_TEST_ONLY TRUE)
spisor_strict_warnings(connector_caller_plugin)

spisor_add_host_proof(NAME proof_test SOURCES proof_test.c vendor_server.c)
target_include_directories(proof_test PRIVATE ${forebay_library_SOURCE_DIR}/test)
target_compile_definitions(proof_test PRIVATE CONNECTOR_SOURCE_PATH="${PROJECT_SOURCE_DIR}"
    CONNECTOR_PLUGIN_PATH="$<TARGET_FILE:custom_connector>" CALLER_PLUGIN_PATH="$<TARGET_FILE:connector_caller_plugin>"
    FOREBAY_LIBRARY_PATH="$<TARGET_FILE:forebay_library>"
    FOREBAY_LIBRARY_SOURCE_PATH="${forebay_library_SOURCE_DIR}")
add_dependencies(proof_test custom_connector connector_caller_plugin forebay_library)
