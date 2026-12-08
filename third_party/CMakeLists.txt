# dr_wav (public domain / MIT-0) - vendored single-header WAV decoder.
# Compiled in its own target so our strict warning flags don't apply to it.
add_library(dr_wav STATIC dr_libs/dr_wav_impl.c)
target_include_directories(dr_wav SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/dr_libs)
