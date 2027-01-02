# Plug-ins in processes of their own (engine/plug/apart.h), checked and timed without the app: ninja al-apart-check al-bad-test
add_executable(al-apart-check EXCLUDE_FROM_ALL apartcheck.cpp)
target_link_libraries(al-apart-check PRIVATE thalamus)
target_include_directories(al-apart-check PRIVATE ../../third_party/lv2)
if(WIN32)
  target_link_libraries(al-apart-check PRIVATE psapi)
endif()
add_dependencies(al-apart-check al-bad-test)
