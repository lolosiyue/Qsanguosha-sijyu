# Apple bundle packaging for the GUI client created by CMakeLists.txt.
# The target already exists; this file only adds bundle layout, unsigned
# simulator/device settings, and the runtime data the asset resolver expects.

set(qsan_ios FALSE)
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(qsan_ios TRUE)
endif()

set_target_properties(${QSAN_GUI_TARGET} PROPERTIES
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_GUI_IDENTIFIER "org.qsanguosha.QSanguosha"
    MACOSX_BUNDLE_BUNDLE_NAME "QSanguosha"
    MACOSX_BUNDLE_BUNDLE_VERSION "1.0"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "1.0"
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "org.qsanguosha.QSanguosha"
    XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
    XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED "NO"
    XCODE_ATTRIBUTE_CODE_SIGNING_REQUIRED "NO"
    XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY ""
)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/resource/icon/sgs.icns")
    set_source_files_properties(
        "${CMAKE_CURRENT_SOURCE_DIR}/resource/icon/sgs.icns"
        PROPERTIES MACOSX_PACKAGE_LOCATION "Resources"
    )
    target_sources(${QSAN_GUI_TARGET} PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/resource/icon/sgs.icns"
    )
    set_target_properties(${QSAN_GUI_TARGET} PROPERTIES
        MACOSX_BUNDLE_ICON_FILE "sgs.icns"
    )
endif()

if(qsan_ios)
    set_target_properties(${QSAN_GUI_TARGET} PROPERTIES
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/cmake/ios/Info.plist"
    )
    # Official Qt iOS kits ship FFmpeg as xcframeworks. The arm64 simulator kit
    # built from source may omit FFmpeg; link a slice only when it is present.
    set(qsan_ffmpeg_root "${QT_PREFIX}/lib/ffmpeg")
    set(qsan_ffmpeg_slices "")
    if(CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator" OR CMAKE_OSX_SYSROOT STREQUAL "iphonesimulator")
        list(APPEND qsan_ffmpeg_slices "ios-arm64-simulator" "ios-arm64_x86_64-simulator" "ios-x86_64-simulator")
    else()
        list(APPEND qsan_ffmpeg_slices "ios-arm64")
    endif()
    foreach(qsan_ffmpeg_lib avcodec avformat avutil swresample swscale)
        set(qsan_ffmpeg_linked FALSE)
        foreach(qsan_ffmpeg_slice IN LISTS qsan_ffmpeg_slices)
            set(qsan_ffmpeg_fw "${qsan_ffmpeg_root}/lib${qsan_ffmpeg_lib}.xcframework/${qsan_ffmpeg_slice}")
            if(NOT qsan_ffmpeg_linked AND EXISTS "${qsan_ffmpeg_fw}/lib${qsan_ffmpeg_lib}.framework")
                target_link_libraries(${QSAN_GUI_TARGET} PRIVATE
                    "-F${qsan_ffmpeg_fw}"
                    "-framework lib${qsan_ffmpeg_lib}"
                )
                set(qsan_ffmpeg_linked TRUE)
            endif()
        endforeach()
    endforeach()

    if(COMMAND qt_import_qml_plugins)
        qt_import_qml_plugins(${QSAN_GUI_TARGET})
    endif()
endif()

set(qsan_runtime_dirs lua skins qss lang qml extensions ui-script themes)
foreach(qsan_optional_dir image audio font)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${qsan_optional_dir}")
        list(APPEND qsan_runtime_dirs ${qsan_optional_dir})
    endif()
endforeach()

if(qsan_ios)
    # TARGET_FILE_DIR is the .app bundle on iOS.
    set(qsan_bundle_resource_dir "$<TARGET_FILE_DIR:${QSAN_GUI_TARGET}>")
else()
    set(qsan_bundle_resource_dir "$<TARGET_BUNDLE_CONTENT_DIR:${QSAN_GUI_TARGET}>/Resources")
endif()

foreach(qsan_runtime_dir IN LISTS qsan_runtime_dirs)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${qsan_runtime_dir}")
        add_custom_command(TARGET ${QSAN_GUI_TARGET} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${CMAKE_CURRENT_SOURCE_DIR}/${qsan_runtime_dir}"
                "${qsan_bundle_resource_dir}/${qsan_runtime_dir}"
            VERBATIM
        )
    endif()
endforeach()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/qt_zh_CN.qm")
    add_custom_command(TARGET ${QSAN_GUI_TARGET} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/qt_zh_CN.qm"
            "${qsan_bundle_resource_dir}/qt_zh_CN.qm"
        VERBATIM
    )
endif()

if(NOT qsan_ios)
    find_program(QSAN_MACDEPLOYQT
        NAMES macdeployqt
        HINTS "${QT_PREFIX}/bin"
        NO_DEFAULT_PATH
    )
    if(QSAN_MACDEPLOYQT)
        add_custom_target(deploy
            COMMAND "${QSAN_MACDEPLOYQT}" "$<TARGET_BUNDLE_DIR:${QSAN_GUI_TARGET}>" -qmldir="${CMAKE_CURRENT_SOURCE_DIR}/qml"
            DEPENDS ${QSAN_GUI_TARGET}
            VERBATIM
        )
    endif()
endif()
