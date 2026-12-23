# The Elytra layout's own sources, kept apart from the upstream list so that merges from upstream don't touch them.
target_sources(ladybird_impl PRIVATE
    Elytra/ElytraCommandBar.cpp
    Elytra/ElytraCommands.cpp
    Elytra/ElytraMiniWindow.cpp
    Elytra/ElytraPeek.cpp
    Elytra/ElytraSettingsCommands.cpp
    Elytra/ElytraSidebar.cpp
    Elytra/ElytraSidebarChrome.cpp
    Elytra/ElytraSidebarSections.cpp
    Elytra/ElytraSpaceSwitcher.cpp
    Elytra/ElytraSpaces.cpp
    Elytra/ElytraSplits.cpp
    Elytra/ElytraTheme.cpp
)
