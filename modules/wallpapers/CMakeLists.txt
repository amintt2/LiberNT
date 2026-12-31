
file(GLOB WALLPAPER_FILES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/*.bmp"
    "${CMAKE_CURRENT_SOURCE_DIR}/*.jpg"
    "${CMAKE_CURRENT_SOURCE_DIR}/*.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/*.txt"
)

list(REMOVE_ITEM WALLPAPER_FILES "${CMAKE_CURRENT_SOURCE_DIR}/CMakeLists.txt")

foreach(f ${WALLPAPER_FILES})
    add_cd_file(FILE "${f}" DESTINATION libernt/Web/Wallpaper FOR all)
endforeach()

# Twins of the 4K pictures for screens of at most 1920 pixels, with the same names
file(GLOB WALLPAPER_1080P_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/1080p/*.jpg")

foreach(f ${WALLPAPER_1080P_FILES})
    add_cd_file(FILE "${f}" DESTINATION libernt/Web/Wallpaper/1080p FOR all)
endforeach()
