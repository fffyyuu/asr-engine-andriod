# platforms/windows_gui/CMakeLists.txt

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

# 查找 Qt
find_package(Qt6 COMPONENTS Widgets Network)
if(NOT Qt6_FOUND)
    find_package(Qt5 5.15 COMPONENTS Widgets Network REQUIRED)
    set(QT_LIBS Qt5::Widgets Qt5::Network)
else()
    set(QT_LIBS Qt6::Widgets Qt6::Network)
endif()

set(WINDOWS_GUI_SOURCES
    src/main.cpp
    src/main_window.cpp
    src/main_window.h
)

set(WINDOWS_GUI_RESOURCES
    resources/app.qrc
)

add_executable(asr_gui WIN32 ${WINDOWS_GUI_SOURCES} ${WINDOWS_GUI_RESOURCES})

target_link_libraries(asr_gui
    PRIVATE
        asr_core
        ${QT_LIBS}
)

# 设置目标属性
set_target_properties(asr_gui PROPERTIES
    WIN32_EXECUTABLE TRUE
    OUTPUT_NAME "ASRGui"
)

# Windows 部署：复制 Qt DLL 和 sherpa-onnx DLL
if(WIN32)
    # 查找 windeployqt
    get_target_property(_qmake_executable Qt::qmake IMPORTED_LOCATION)
    get_filename_component(_qt_bin_dir "${_qmake_executable}" DIRECTORY)
    find_program(WINDEPLOYQT_EXECUTABLE windeployqt HINTS "${_qt_bin_dir}")

    if(WINDEPLOYQT_EXECUTABLE)
        add_custom_command(TARGET asr_gui POST_BUILD
            COMMAND "${WINDEPLOYQT_EXECUTABLE}"
                "$<TARGET_FILE:asr_gui>"
                --no-translations
                --no-compiler-runtime
                --no-opengl-sw
            COMMENT "Deploying Qt dependencies..."
        )
    endif()

    # 复制 sherpa-onnx DLL（如果存在）
    if(SHERPA_DLLS)
        add_custom_command(TARGET asr_gui POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${SHERPA_DLLS}
                $<TARGET_FILE_DIR:asr_gui>
            COMMENT "Copying sherpa-onnx DLLs..."
        )
    endif()
endif()
