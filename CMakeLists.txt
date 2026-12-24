cmake_minimum_required(VERSION 3.19)
project(custom_connector C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(custom_connector_forebay ${CMAKE_CURRENT_SOURCE_DIR}/siblings/forebay-library)
set(custom_connector_library ${custom_connector_forebay}/siblings/library)
if(NOT EXISTS ${custom_connector_library}/CMakeLists.txt)
    message(FATAL_ERROR "siblings/forebay-library and its nested library are missing: run naula siblings")
endif()

include(${custom_connector_library}/cmake/sanitizers.cmake)
set(SPISOR_HOST_PROOF_KIT ON)
add_subdirectory(${custom_connector_forebay} ${PROJECT_BINARY_DIR}/siblings/forebay-library)
include(${custom_connector_library}/cmake/allocation_check.cmake)
include(${custom_connector_library}/cmake/link_graph.cmake)
spisor_refuse_plain_allocation(${CMAKE_CURRENT_SOURCE_DIR}/src)
spisor_add_weivel()

foreach(output RUNTIME LIBRARY ARCHIVE)
    set(CMAKE_${output}_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
    set(CMAKE_${output}_OUTPUT_DIRECTORY_RELEASE ${CMAKE_BINARY_DIR}/bin)
endforeach()

find_package(Threads REQUIRED)

# The connector holds the list as text, so it reads the same one its host shows and needs no path to it.
set(custom_connector_services ${CMAKE_CURRENT_SOURCE_DIR}/services.json)
set(custom_connector_generated ${CMAKE_CURRENT_BINARY_DIR}/generated)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${custom_connector_services})
file(READ ${custom_connector_services} custom_connector_services_bytes HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," custom_connector_services_bytes "${custom_connector_services_bytes}")
file(CONFIGURE OUTPUT ${custom_connector_generated}/services_text.c
    CONTENT "#include \"services_text.h\"\n\nconst char SERVICES_TEXT[] = {@custom_connector_services_bytes@0x00};\n" @ONLY)

add_library(custom_connector_objects OBJECT
    ${custom_connector_generated}/services_text.c
    src/account_actions.c
    src/account_notes.c
    src/account_record.c
    src/account_store.c
    src/account_terms.c
    src/account_words.c
    src/answer_shape.c
    src/catalog.c
    src/clock.c
    src/effort.c
    src/provider_accounts.c
    src/provider_items.c
    src/provider_keys.c
    src/provider_list.c
    src/provider_origin.c
    src/provider_pause.c
    src/provider_rules.c
    src/provider_sizes.c
    src/failure.c
    src/keyed_accounts.c
    src/listed_accounts.c
    src/listed_models.c
    src/model_choices.c
    src/model_question.c
    src/named_headers.c
    src/named_wait.c
    src/model_rests.c
    src/noted_keys.c
    src/older_dialect.c
    src/output_limit.c
    src/patient_lock.c
    src/pause.c
    src/connector.c
    src/connector_settings.c
    src/refused_thinking.c
    src/relay.c
    src/reply_stream.c
    src/response_events.c
    src/said_once.c
    src/secret_text.c
    src/serve.c
    src/service_list.c
    src/serving.c
    src/several_accounts.c
    src/text.c
    src/token_table.c
    src/upstream_answer.c
    src/upstream_call.c
    src/upstream_request.c
    src/vendor_time.c
    src/wire_format.c)
target_include_directories(custom_connector_objects PUBLIC src ${forebay_library_SOURCE_DIR}/include)
target_link_libraries(custom_connector_objects PUBLIC spisor_library naula Threads::Threads)
get_target_property(custom_connector_weivel_includes weivel_c_shared INTERFACE_INCLUDE_DIRECTORIES)
target_include_directories(custom_connector_objects PUBLIC ${custom_connector_weivel_includes})
set_target_properties(custom_connector_objects PROPERTIES POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)
spisor_strict_warnings(custom_connector_objects)

# One file name on every platform, since the one plugin.json names it as the entry.
add_library(custom_connector SHARED
    src/library_load.c
    src/plugin.c
    src/plugin_config.c
    src/plugin_keys.c)
target_link_libraries(custom_connector PRIVATE custom_connector_objects spisor_allocator weivel_c_shared)
set_target_properties(custom_connector PROPERTIES PREFIX "" OUTPUT_NAME custom-connector SUFFIX ".plugin"
    C_VISIBILITY_PRESET hidden)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(custom_connector PRIVATE -Wl,--exclude-libs,ALL)
endif()
spisor_strict_warnings(custom_connector)

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    # Run once by hand on the install that has the plugin under its earlier name, and removed after that.
    add_library(takeover_objects OBJECT takeover/takeover.c)
    target_include_directories(takeover_objects PUBLIC takeover ${custom_connector_library}/runtime/src)
    target_link_libraries(takeover_objects PUBLIC custom_connector_objects)
    spisor_strict_warnings(takeover_objects)
    add_executable(takeover takeover/main.c)
    get_property(takeover_libraries GLOBAL PROPERTY SPISOR_RUNTIME_EXECUTABLE_LIBRARIES)
    target_link_libraries(takeover PRIVATE takeover_objects custom_connector_objects forebay_objects runtime_objects runtime_path_entry runtime_secret_store
        spisor_allocator ${takeover_libraries})
    spisor_strict_warnings(takeover)
    enable_testing()
    include(${custom_connector_library}/cmake/test_timeouts.cmake)
    spisor_refuse_unbounded_tests("${CMAKE_CURRENT_SOURCE_DIR}")
    add_subdirectory(test)
endif()

spisor_refuse_test_only_links("${CMAKE_CURRENT_SOURCE_DIR}")
