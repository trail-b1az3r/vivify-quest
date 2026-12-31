cmake_minimum_required(VERSION 3.22)
include(cmake/qpm2.cmake)

# The config file is named after this, so it has to stay what QPM1 made it
set(MOD_ID "Replay4Vivify")

project(${COMPILE_ID})

# export compile commands for significantly better intellisense
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# c++ standard
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# define that stores the actual source directory
set(SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/src)
set(INCLUDE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/include)

# compile options used
add_compile_options(-frtti -fexceptions -O3)

# compile definitions used
add_compile_definitions(VERSION="${MOD_VERSION}")
add_compile_definitions(MOD_ID="${MOD_ID}")

string(LENGTH "${CMAKE_CURRENT_LIST_DIR}/" FOLDER_LENGTH)
add_compile_definitions("PAPER_ROOT_FOLDER_LENGTH=${FOLDER_LENGTH}")

# recursively get all src files
recurse_files(cpp_file_list ${SOURCE_DIR}/*.cpp)
recurse_files(c_file_list ${SOURCE_DIR}/*.c)

# add all src files to compile
add_library(
    ${COMPILE_ID} SHARED ${cpp_file_list} ${c_file_list}
)

# add include dir as include dir
target_include_directories(${COMPILE_ID} PRIVATE ${INCLUDE_DIR})

# -landroid needed for ALooper methods
target_link_libraries(${COMPILE_ID} PRIVATE -llog -landroid -lz GLESv3)

# before libhollywood.so, which happens to export pieces of the C++ library: using those would break with another build of it
target_link_libraries(${COMPILE_ID} PRIVATE -lc++_static -lc++abi)

# Hollywood 1.3.0 isn't in QPM2's registry. Its headers (HollywoodQuest's bshook-update branch) are in include/hollywood, and its library comes out of its qmod
set(HOLLYWOOD_LIB "${CMAKE_CURRENT_SOURCE_DIR}/hollywood/libhollywood.so" CACHE FILEPATH "libhollywood.so of Hollywood 1.3.0")
target_link_libraries(${COMPILE_ID} PRIVATE ${HOLLYWOOD_LIB})

# the software video encoders, made by scripts/build-encoders.sh. Kept to ourselves, so they never mix with the ones in Hollywood's ffmpeg
set(ENCODERS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/encoders)
if(NOT EXISTS ${ENCODERS_DIR}/lib/libSvtAv1Enc.a OR NOT EXISTS ${ENCODERS_DIR}/lib/libvpx.a)
    message(FATAL_ERROR "The video encoders are missing. Run scripts/build-encoders.sh first")
endif()
target_include_directories(${COMPILE_ID} SYSTEM PRIVATE ${ENCODERS_DIR}/include)
target_link_libraries(${COMPILE_ID} PRIVATE ${ENCODERS_DIR}/lib/libSvtAv1Enc.a ${ENCODERS_DIR}/lib/libvpx.a -lm)
target_link_options(${COMPILE_ID} PRIVATE -Wl,--exclude-libs,ALL)

# add extern stuff like libs and other includes
qpm2_link_dependencies(${COMPILE_ID})

# include assets
include(extern/includes/metacore/assets.cmake)
add_included_assets(TARGET ${COMPILE_ID} NAMESPACE IncludedAssets)

add_custom_command(
    TARGET ${COMPILE_ID}
    POST_BUILD
    COMMAND ${CMAKE_STRIP} -d --strip-all "lib${COMPILE_ID}.so" -o "stripped_lib${COMPILE_ID}.so"
    COMMENT "Strip debug symbols done on final binary."
)

add_custom_command(
    TARGET ${COMPILE_ID}
    POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory debug
    COMMENT "Make directory for debug symbols"
)

add_custom_command(
    TARGET ${COMPILE_ID}
    POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E rename lib${COMPILE_ID}.so debug/lib${COMPILE_ID}.so
    COMMENT "Rename the lib to debug_ since it has debug symbols"
)

# strip debug symbols from the .so and all dependencies
add_custom_command(
    TARGET ${COMPILE_ID}
    POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E rename stripped_lib${COMPILE_ID}.so lib${COMPILE_ID}.so
    COMMENT "Rename the stripped lib to regular"
)
