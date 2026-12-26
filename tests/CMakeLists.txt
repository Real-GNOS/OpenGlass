# XSKKPI self-test: no display needed, so it runs anywhere the library builds.

add_executable(xskkpi_selftest xskkpi_selftest.cpp)
target_link_libraries(xskkpi_selftest PRIVATE xskkpi)
add_test(NAME xskkpi_selftest COMMAND xskkpi_selftest)
