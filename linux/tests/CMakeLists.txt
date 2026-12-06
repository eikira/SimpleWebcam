add_executable(sw_tests tests.cpp)
target_link_libraries(sw_tests PRIVATE swcore)
enable_testing()
add_test(NAME sw_tests COMMAND sw_tests)
