execute_process(COMMAND "${LDD}" "${JGTCTL}"
    OUTPUT_VARIABLE libraries COMMAND_ERROR_IS_FATAL ANY)
if(libraries MATCHES "lib(EGL|GLESv2|wayland-client)\\.so")
    message(FATAL_ERROR "jgtctl loads a graphics dependency.\n${libraries}")
endif()
if(libraries MATCHES "=> not found")
    message(FATAL_ERROR "jgtctl has an unresolved library dependency.\n${libraries}")
endif()
