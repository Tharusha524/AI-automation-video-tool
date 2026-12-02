add_library(mf_project STATIC
    ProjectStore.h ProjectStore.cpp
    AutosaveManager.h AutosaveManager.cpp
    SessionGuard.h SessionGuard.cpp
    MediaRelinker.h MediaRelinker.cpp
)
target_include_directories(mf_project PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(mf_project PUBLIC mf_core Qt6::Sql Qt6::Concurrent)
