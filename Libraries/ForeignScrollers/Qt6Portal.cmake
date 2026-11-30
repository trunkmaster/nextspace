# Build the distribution's existing portal platform theme with the modal-parent fix.
find_package(Qt6 6.8.2 EXACT REQUIRED COMPONENTS Gui DBus)
find_program(NEXTSPACE_PATCH patch REQUIRED)
set(NEXTSPACE_QT6_PORTAL_PRIVATE_HEADERS "" CACHE PATH "Extracted Qt 6 private include root, if needed")
set(qt_portal_system "/usr/lib/${CMAKE_LIBRARY_ARCHITECTURE}/qt6/plugins/platformthemes/libqxdgdesktopportal.so")
file(SHA256 "${qt_portal_system}" qt_portal_digest)

set(qt_portal_source "${CMAKE_CURRENT_BINARY_DIR}/qt6-portal-source")
foreach(file IN ITEMS main.cpp qxdgdesktopportalfiledialog.cpp qxdgdesktopportalfiledialog_p.h
                     qxdgdesktopportaltheme.cpp qxdgdesktopportaltheme.h xdgdesktopportal.json)
  configure_file("${NEXTSPACE_QT6_PORTAL_SOURCE}/${file}" "${qt_portal_source}/${file}" COPYONLY)
endforeach()
foreach(patch IN ITEMS modal-parent color-dialog)
  configure_file("${CMAKE_CURRENT_LIST_DIR}/patches/qt6-portal-${patch}.patch"
                 "${qt_portal_source}/${patch}.patch" COPYONLY)
  execute_process(COMMAND "${NEXTSPACE_PATCH}" --batch --fuzz=0 -p1 -i "${patch}.patch"
                  WORKING_DIRECTORY "${qt_portal_source}" COMMAND_ERROR_IS_FATAL ANY)
endforeach()

add_library(nextspace-qt6-portal MODULE "${qt_portal_source}/main.cpp"
  "${qt_portal_source}/qxdgdesktopportalfiledialog.cpp" "${qt_portal_source}/qxdgdesktopportalfiledialog_p.h"
  "${qt_portal_source}/qxdgdesktopportaltheme.cpp" "${qt_portal_source}/qxdgdesktopportaltheme.h")
set(qt_portal_destination "qt6-portal/${qt_portal_digest}/platformthemes")
set_target_properties(nextspace-qt6-portal PROPERTIES AUTOMOC ON OUTPUT_NAME qxdgdesktopportal
  CXX_STANDARD 17 CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON
  LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/${qt_portal_destination}"
  BUILD_RPATH "" INSTALL_RPATH "")
target_include_directories(nextspace-qt6-portal PRIVATE "${CMAKE_CURRENT_LIST_DIR}")
target_link_libraries(nextspace-qt6-portal PRIVATE Qt6::Gui Qt6::DBus nextspace-native-ui)
target_link_options(nextspace-qt6-portal PRIVATE "LINKER:--no-undefined")
if(NEXTSPACE_QT6_PORTAL_PRIVATE_HEADERS)
  foreach(module IN ITEMS Core Gui)
    set(headers "${NEXTSPACE_QT6_PORTAL_PRIVATE_HEADERS}/Qt${module}/${Qt6_VERSION}")
    target_include_directories(nextspace-qt6-portal SYSTEM PRIVATE "${headers}" "${headers}/Qt${module}")
  endforeach()
else()
  target_link_libraries(nextspace-qt6-portal PRIVATE Qt6::GuiPrivate)
endif()
install(TARGETS nextspace-qt6-portal LIBRARY DESTINATION "lib/nextspace-scrollbars/${qt_portal_destination}")
