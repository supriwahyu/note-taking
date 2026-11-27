cmake_minimum_required(VERSION 3.22.1)
project(skyrimnotes C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# android_native_app_glue from the NDK
add_library(native_app_glue STATIC
    ${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c
)
target_include_directories(native_app_glue PUBLIC
    ${ANDROID_NDK}/sources/android/native_app_glue
)

set(SRC_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../../../src)

# Export ANativeActivity_onCreate for NativeActivity
set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -u ANativeActivity_onCreate")

add_library(skyrimnotes SHARED
    ${SRC_ROOT}/notes_store.c
    ${SRC_ROOT}/renderer_gles2.c
    ${SRC_ROOT}/ui.c
    ${SRC_ROOT}/platform_android.c
)

target_include_directories(skyrimnotes PRIVATE
    ${SRC_ROOT}
    ${ANDROID_NDK}/sources/android/native_app_glue
)

target_link_libraries(skyrimnotes
    native_app_glue
    android
    EGL
    GLESv2
    log
    m
)
