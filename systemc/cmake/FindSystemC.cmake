# Find Accellera SystemC (+ TLM headers that ship with modern SystemC).
#
# Usage:
#   set(SYSTEMC_HOME "/path/to/systemc" CACHE PATH "SystemC install prefix")
#   find_package(SystemC REQUIRED)
#
# Produces:
#   SystemC::systemc  (imported target)
#   SYSTEMC_INCLUDE_DIRS, SYSTEMC_LIBRARIES

if(DEFINED ENV{SYSTEMC_HOME} AND NOT SYSTEMC_HOME)
  set(SYSTEMC_HOME "$ENV{SYSTEMC_HOME}" CACHE PATH "SystemC install prefix")
endif()

find_path(SYSTEMC_INCLUDE_DIR
  NAMES systemc systemc.h
  HINTS
    ${SYSTEMC_HOME}
    ENV SYSTEMC_HOME
  PATH_SUFFIXES include
)

find_library(SYSTEMC_LIBRARY
  NAMES systemc
  HINTS
    ${SYSTEMC_HOME}
    ENV SYSTEMC_HOME
  PATH_SUFFIXES lib lib-linux64 lib64 lib-macosx64 lib-macosx
)

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(SystemC
  REQUIRED_VARS SYSTEMC_LIBRARY SYSTEMC_INCLUDE_DIR
)

if(SystemC_FOUND AND NOT TARGET SystemC::systemc)
  add_library(SystemC::systemc UNKNOWN IMPORTED)
  set_target_properties(SystemC::systemc PROPERTIES
    IMPORTED_LOCATION "${SYSTEMC_LIBRARY}"
    INTERFACE_INCLUDE_DIRECTORIES "${SYSTEMC_INCLUDE_DIR}"
  )
  # SystemC commonly needs pthreads on Linux.
  find_package(Threads REQUIRED)
  target_link_libraries(SystemC::systemc INTERFACE Threads::Threads)
endif()

mark_as_advanced(SYSTEMC_INCLUDE_DIR SYSTEMC_LIBRARY)
