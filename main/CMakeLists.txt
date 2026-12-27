# No REQUIRES: the main component then depends on everything in the build, including LVGL
# under whichever name the component manager gives it.
idf_component_register(
    SRCS main.c display.c expander.c network.c now_playing.c plex_client.c settings.c setup_portal.c ui.c
         fonts/font_ui_18.c fonts/font_ui_24.c fonts/font_ui_36.c
    INCLUDE_DIRS .)
