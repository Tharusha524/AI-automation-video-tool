add_library(mf_effects STATIC
    ImageOps.h ImageOps.cpp
    Effects.h Effects.cpp
    Transitions.cpp
)
target_include_directories(mf_effects PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(mf_effects PUBLIC Qt6::Gui Qt6::Concurrent)
