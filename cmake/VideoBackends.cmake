# Platform sources live outside the shared source glob. Select them only for the target ABI.
if (PLATFORM_ANDROID)
    target_sources(${PROJECT_NAME} PRIVATE wiliwili/platform/android/android_video.cpp)
    target_compile_definitions(${PROJECT_NAME} PRIVATE WILI_NATIVE_SURFACE)
endif ()

# Driver APIs are loaded on demand. Other backends and 32-bit/ARM builds keep the stock render path.
if (WIN32 AND PLATFORM_DESKTOP AND USE_D3D11 AND NOT MPV_SW_RENDER
        AND CMAKE_SIZEOF_VOID_P EQUAL 8 AND NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|arm64|aarch64)$")
    option(ENABLE_NVIDIA_VIDEO "Enable RTX Video Super Resolution and NVIDIA Optical Flow" ON)
    if (ENABLE_NVIDIA_VIDEO)
        option(NVIDIA_VIDEO_AUTO "Request VSR and optical flow by default in the NVIDIA build" OFF)
        if (NVIDIA_VIDEO_AUTO)
            target_compile_definitions(${PROJECT_NAME} PRIVATE WILI_NVIDIA_VIDEO_AUTO)
            target_sources(${PROJECT_NAME} PRIVATE tests/nvidia_playback.cpp)
            set_source_files_properties(tests/nvidia_playback.cpp PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
            # The optional playback capture uses the encoder in static libwebp.
            if (WebP_FOUND AND NOT DISABLE_WEBP)
                find_library(SHARPYUV_LIBRARY NAMES sharpyuv)
                if (SHARPYUV_LIBRARY)
                    list(APPEND APP_PLATFORM_LIB ${SHARPYUV_LIBRARY})
                endif ()
            endif ()
        endif ()
        target_compile_definitions(${PROJECT_NAME} PRIVATE WILI_NVIDIA_VIDEO WILI_D3D11_PROCESSOR)
        target_sources(${PROJECT_NAME} PRIVATE
                wiliwili/platform/windows/nvidia/nvidia_video.cpp
                wiliwili/platform/windows/nvidia/provider.cpp)
        target_include_directories(${PROJECT_NAME} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/library/nvof")
    endif ()
endif ()
