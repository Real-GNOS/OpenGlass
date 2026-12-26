# XSKKPI self-test: no display needed, so it runs anywhere the library builds.

add_executable(xskkpi_selftest xskkpi_selftest.cpp)
target_link_libraries(xskkpi_selftest PRIVATE xskkpi)
add_test(NAME xskkpi_selftest COMMAND xskkpi_selftest)

# Proof that an unmodified XJ380 source tree compiles against libxsk: this file
# includes "libsys.h" and "xguiapi.h" by their original names and nothing else.
add_executable(xsk_header_compat xsk_header_compat.cpp)
target_link_libraries(xsk_header_compat PRIVATE xskkpi)
add_test(NAME xsk_header_compat COMMAND xsk_header_compat)
