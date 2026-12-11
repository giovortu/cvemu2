cmake_minimum_required(VERSION 3.6)

project(CREATIVEMU2_ANDROID)

# SDL2 sources are vendored in a subfolder named "SDL"
add_subdirectory(SDL)

# CreatiVemu2's own sources live in "src"
add_subdirectory(src)
