# The Elytra layout's own tests, kept apart from the upstream list so that merges from upstream don't touch them.
list(APPEND TEST_SOURCES
    TestElytraCommandBar.cpp
    TestElytraPeek.cpp
    TestElytraTabSettings.cpp
    TestSidebarStore.cpp
)
