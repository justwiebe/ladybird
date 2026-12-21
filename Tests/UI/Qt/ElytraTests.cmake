# The Elytra layout's own tests, kept apart from the upstream lists so that merges from upstream don't touch them. Like
# TestBrowserUI, TestElytraUI runs the browser itself, on the offscreen platform.
ladybird_test("TestElytraUI.cpp" UI/Qt CUSTOM_MAIN LibMain LIBS ladybird_impl)
ladybird_import_qt_plugin(TestElytraUI QOffscreenIntegrationPlugin)
add_dependencies(TestElytraUI ladybird_build_resource_files ${ladybird_helper_processes})
if (APPLE)
    target_compile_definitions(TestElytraUI PRIVATE LADYBIRD_BINARY_PATH="$<TARGET_FILE_DIR:ladybird>")
endif()

# NB: The tests link Sparkle through ladybird_impl, but run from the build directory (see CMakeLists.txt).
if (APPLE AND LADYBIRD_ENABLE_SPARKLE)
    find_package(unofficial-sparkle CONFIG REQUIRED)
    get_target_property(elytra_sparkle_framework unofficial::sparkle::Sparkle IMPORTED_LOCATION)
    get_filename_component(elytra_sparkle_frameworks_directory "${elytra_sparkle_framework}" DIRECTORY)
    set_property(TARGET TestElytraUI APPEND PROPERTY BUILD_RPATH "${elytra_sparkle_frameworks_directory}")
endif()
