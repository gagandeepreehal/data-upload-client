cmake_minimum_required(VERSION 3.20)
project(data_upload VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(CURL 7.62 REQUIRED)
find_package(OpenSSL 1.1.1 REQUIRED COMPONENTS Crypto)
find_package(SQLite3 3.24 REQUIRED)
if(TARGET SQLite3::SQLite3)
    set(UPLOAD_SQLITE_TARGET SQLite3::SQLite3)
else()
    set(UPLOAD_SQLITE_TARGET SQLite::SQLite3)
endif()
find_package(Threads REQUIRED)
find_package(nlohmann_json 3.10 QUIET)
if(NOT nlohmann_json_FOUND)
    include(FetchContent)
    if(POLICY CMP0135)
        cmake_policy(SET CMP0135 NEW)
    endif()
    FetchContent_Declare(nlohmann_json
        URL https://codeload.github.com/nlohmann/json/tar.gz/refs/tags/v3.11.3
        URL_HASH SHA256=0d8ef5af7f9794e3263480193c491549b2ba6cc74bb018906202ada498a79406)
    FetchContent_MakeAvailable(nlohmann_json)
endif()

add_library(upload_client STATIC
    client/client.cpp
    config/client_config.cpp
    crawler/crawler.cpp
    db/upload_status_manager.cpp
    filer/file.cpp
    network/monitor.cpp
    upload/cache/repository/cache_repository.cpp
    upload/chunk/file_chunker.cpp
    upload/http/http_client/http_client.cpp
    upload/http/request/request.cpp
    upload/logging/upload_log.cpp
    upload/uploader_client/uploader_client.cpp
    upload/uploader_client/azure_client.cpp
    upload/uploader_client/s3_client.cpp
    verifier/sha256/sha256_verifier.cpp
    workers/thread_pool.cpp)
target_include_directories(upload_client PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(upload_client PRIVATE CURL::libcurl OpenSSL::Crypto ${UPLOAD_SQLITE_TARGET}
    Threads::Threads nlohmann_json::nlohmann_json)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(upload_client PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(data_upload main.cpp)
target_link_libraries(data_upload PRIVATE upload_client)
add_custom_command(TARGET data_upload POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:data_upload>" "$<TARGET_FILE_DIR:data_upload>/data-upload")
include(GNUInstallDirs)
install(TARGETS data_upload RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(PROGRAMS "$<TARGET_FILE:data_upload>"
    DESTINATION "${CMAKE_INSTALL_BINDIR}" RENAME data-upload)

include(CTest)
if(BUILD_TESTING)
    find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)
    add_test(NAME uploader-integration
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_native.py"
        "$<TARGET_FILE:data_upload>")
endif()
