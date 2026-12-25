# platforms/windows_cli/CMakeLists.txt

add_executable(asr_cli src/main.cpp)

target_link_libraries(asr_cli
    PRIVATE
        asr_core
)

set_target_properties(asr_cli PROPERTIES
    OUTPUT_NAME "asr_cli"
)

# Windows: 复制 sherpa-onnx DLL（如果存在）
if(WIN32 AND SHERPA_DLLS)
    add_custom_command(TARGET asr_cli POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${SHERPA_DLLS}
            $<TARGET_FILE_DIR:asr_cli>
        COMMENT "Copying sherpa-onnx DLLs..."
    )
endif()
