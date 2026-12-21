# The Elytra layout's own tests, kept apart from the upstream lists so that merges from upstream don't touch them.
target_sources(TestUIQt PRIVATE TestElytraSessionSchema.cpp)

# Like TestBrowserUI, TestElytraUI runs the browser itself, on the offscreen platform, where TestBrowserUI does.
if (TARGET TestBrowserUI)
    ladybird_test("TestElytraUI.cpp" UI/Qt CUSTOM_MAIN LibMain LIBS ladybird_impl)
    ladybird_import_qt_plugin(TestElytraUI QOffscreenIntegrationPlugin)
    add_dependencies(TestElytraUI ladybird_build_resource_files ${ladybird_helper_processes})
    if (APPLE)
        target_compile_definitions(TestElytraUI PRIVATE LADYBIRD_BINARY_PATH="$<TARGET_FILE_DIR:ladybird>")
    endif()

    # NB: The tests link Sparkle through ladybird_impl, but run from the build directory (see CMakeLists.txt).
    if (APPLE AND LADYBIRD_ENABLE_SPARKLE)
        get_target_property(rpath_of_browser_tests TestBrowserUI BUILD_RPATH)
        if (rpath_of_browser_tests)
            set_property(TARGET TestElytraUI APPEND PROPERTY BUILD_RPATH "${rpath_of_browser_tests}")
        endif()
    endif()
endif()
