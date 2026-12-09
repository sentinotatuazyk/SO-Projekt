cmake_minimum_required(VERSION 3.22)

project(SO-Projekt
    VERSION 0.1
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall -Wextra -pedantic")

include_directories(src src/common)

option(BUILD_TUI "Pobierz Corrosion i zbuduj interfejs" OFF)
if(BUILD_TUI)
    include(FetchContent)
    FetchContent_Declare(
        Corrosion
        GIT_REPOSITORY https://github.com/corrosion-rs/corrosion.git
        GIT_TAG v0.5.0
    )
    FetchContent_MakeAvailable(Corrosion)
endif()

add_library(common STATIC
    src/common/ipc.cpp
    src/common/logger.cpp
)

set(ROLES dyrektor kasa rezerwacja posrednik kontrola szatnia klient)
foreach(ROLE ${ROLES})
    add_executable(${ROLE} src/${ROLE}.cpp)
    target_link_libraries(${ROLE} PRIVATE common)
endforeach()
