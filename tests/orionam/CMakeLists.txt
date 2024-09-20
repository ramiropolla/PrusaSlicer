# forward to the Makefile-based build system
add_custom_target(
    orionam_tests
    COMMAND $(MAKE) PRUSASLICER="$<TARGET_FILE:PrusaSlicer>" tests
    WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}
    DEPENDS PrusaSlicer
)
