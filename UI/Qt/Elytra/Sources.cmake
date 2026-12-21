# The Elytra layout's own sources, kept apart from the upstream list so that merges from upstream don't touch them.
target_sources(ladybird_impl PRIVATE
    Elytra/ElytraSpaceSwitcher.cpp
    Elytra/ElytraSpaces.cpp
    Elytra/ElytraTheme.cpp
)
