# Packaging: ad-hoc sign on macOS and install plug-in bundles where DAWs scan them.
#
#   justcomp_package(<target> [INSTALL_DIR <dir>])

function(justcomp_package target)
    cmake_parse_arguments(ARG "" "INSTALL_DIR" "" ${ARGN})

    if(target MATCHES "_LV2$")
        # LV2 is a plain folder holding the shared library + .ttl manifests (written by JUCE's helper first).
        set(bundle "$<TARGET_FILE_DIR:${target}>")
        set(bundle_name "${PROJECT_NAME}.lv2")
        if(APPLE)
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND codesign --force --sign - "$<TARGET_FILE:${target}>"
                VERBATIM)
        endif()
    elseif(APPLE)
        set(bundle "$<TARGET_BUNDLE_DIR:${target}>")
        set(bundle_name "$<TARGET_BUNDLE_DIR_NAME:${target}>")
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND codesign --force --deep --sign - "${bundle}"
            VERBATIM)
    else()
        set(binary_dir "$<TARGET_FILE_DIR:${target}>")
        set(bundle "${binary_dir}/../..")
        set(bundle_name "${PROJECT_NAME}.vst3")
    endif()

    if(ARG_INSTALL_DIR)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "${ARG_INSTALL_DIR}"
            COMMAND ${CMAKE_COMMAND} -E rm -rf "${ARG_INSTALL_DIR}/${bundle_name}"
            COMMAND ${CMAKE_COMMAND} -E copy_directory "${bundle}" "${ARG_INSTALL_DIR}/${bundle_name}"
            VERBATIM)
    endif()
endfunction()
