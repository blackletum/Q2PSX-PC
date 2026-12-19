add_executable(q2psx-pcport
    main.c
    pc_pal.c
    pc_textures.c
    pc_models.c
    pc_pics.c
    pc_audio.c
    pc_cin.c
    pc_maps.c
    pc_bsplight.c
)

target_link_libraries(q2psx-pcport PRIVATE
    q2psx_common
    q2psx_disc
    q2psx_formats
    q2psx_build
    q2psx_audio
    q2psx_game
)
