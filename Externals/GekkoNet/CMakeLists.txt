# Vendored from https://github.com/HeatXD/GekkoNet (GekkoLib/). Brawlback-local changes are marked
# with "Brawlback:" comments in the sources.
add_library(GekkoNet STATIC
  src/backend.cpp
  src/event.cpp
  src/game_session.cpp
  src/gekkonet.cpp
  src/input.cpp
  src/log.cpp
  src/net.cpp
  src/player.cpp
  src/replay.cpp
  src/replay_session.cpp
  src/spectator_session.cpp
  src/storage.cpp
  src/stress_session.cpp
  src/sync.cpp
)

target_include_directories(GekkoNet
PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/include
PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/include/private
  ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty
)

# Dolphin supplies the UDP transport through its traversed ENet socket. Exclude
# GekkoNet's standalone Asio adapter so Dolphin does not vendor a second stack.
target_compile_definitions(GekkoNet PUBLIC GEKKONET_STATIC GEKKONET_NO_ASIO)
# zpp_bits requires C++20.
target_compile_features(GekkoNet PUBLIC cxx_std_20)

if(COMMAND dolphin_disable_warnings)
  dolphin_disable_warnings(GekkoNet)
endif()

if(MSVC)
  target_compile_options(GekkoNet PRIVATE /GR /EHsc /W0)
else()
  target_compile_options(GekkoNet PRIVATE -fexceptions)
endif()
