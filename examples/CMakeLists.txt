add_executable(hello hello.cpp)
target_link_libraries(hello PRIVATE xjgui)

add_executable(desktop_demo desktop_demo.cpp)
target_link_libraries(desktop_demo PRIVATE xjgui)

add_executable(xdesktop xdesktop.cpp)
target_link_libraries(xdesktop PRIVATE xjgui)
