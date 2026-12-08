# Common compile settings applied to every first-party target.
function(totem_configure_target target)
    if(MSVC)
        target_compile_options(${target} PRIVATE
            /W4 /permissive- /utf-8 /Zc:__cplusplus
            /wd4324)  # "structure was padded due to alignment specifier" (intentional, cache-line alignment)
        target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _USE_MATH_DEFINES)
        if(TOTEM_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wshadow)
        if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
            # GCC on aarch64 emits ABI notes about std::vector parameter passing; they are noise.
            target_compile_options(${target} PRIVATE -Wno-psabi)
        endif()
        if(TOTEM_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()

    if(TOTEM_PI_TUNING AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${target} PRIVATE -mcpu=cortex-a76)
    endif()
endfunction()
