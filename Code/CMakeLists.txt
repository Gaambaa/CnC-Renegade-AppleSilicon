if(NOT WIN32)
    # Modules built by the non-Windows port, in dependency order. Bring-up of a new platform can
    # shorten the list and add modules one at a time.
    set(REBEL_PORT_MODULES wwdebug wwlib wwmath wwutil wwbitpack wwsaveload wwtranslatedb wwnet
        wwaudio ww3d2 wwphys wwui combat scripts binkmovie scontrol bandtest commando
        CACHE STRING "Modules built by the non-Windows port")
    foreach(m ${REBEL_PORT_MODULES})
        add_subdirectory(${m})
    endforeach()
    rebel_port_add_smoke_test()
    return()
endif()

add_subdirectory(BandTest)
add_subdirectory(BinkMovie)
add_subdirectory(Combat)
add_subdirectory(Commando)
add_subdirectory(SControl)
add_subdirectory(Scripts)
add_subdirectory(Tools)
add_subdirectory(ww3d2)
add_subdirectory(wwaudio)
add_subdirectory(wwbitpack)
add_subdirectory(wwdebug)
add_subdirectory(wwlib)
add_subdirectory(wwmath)
add_subdirectory(wwnet)
add_subdirectory(wwphys)
add_subdirectory(wwsaveload)
add_subdirectory(wwtranslatedb)
add_subdirectory(wwui)
add_subdirectory(wwutil)

add_subdirectory(third_party)
