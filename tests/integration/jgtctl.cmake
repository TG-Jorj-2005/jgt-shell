cmake_minimum_required(VERSION 3.28)
execute_process(COMMAND "${MKTEMP}" -d
    OUTPUT_VARIABLE root OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)

function(fail_test message)
    file(REMOVE_RECURSE "${root}")
    message(FATAL_ERROR "${message}")
endfunction()

# Run the actual CLI in its standalone deployment layout. The optional sibling
# probe and PATH lookup are isolated so no host EGL vendor is initialized.
file(MAKE_DIRECTORY "${root}/bin" "${root}/config/jgt-shell" "${root}/state"
                    "${root}/cache" "${root}/data" "${root}/runtime")
file(CHMOD "${root}/runtime" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
file(COPY "${JGTCTL}" DESTINATION "${root}/bin")
get_filename_component(cli_name "${JGTCTL}" NAME)
set(cli "${root}/bin/${cli_name}")
set(environment
    --unset=WAYLAND_DISPLAY --unset=WAYLAND_SOCKET --unset=NIRI_SOCKET
    --unset=DBUS_SESSION_BUS_ADDRESS --unset=PIPEWIRE_REMOTE
    "PATH=${root}/bin"
    "XDG_CONFIG_HOME=${root}/config" "XDG_STATE_HOME=${root}/state"
    "XDG_CACHE_HOME=${root}/cache" "XDG_DATA_HOME=${root}/data"
    "XDG_RUNTIME_DIR=${root}/runtime")

function(run_cli expected)
    execute_process(COMMAND "${CMAKE_COMMAND}" -E env ${environment} "${cli}" ${ARGN}
        RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error TIMEOUT 8)
    if(NOT status STREQUAL "${expected}")
        fail_test("jgtctl ${ARGN} exited ${status}, expected ${expected}\n${output}\n${error}")
    endif()
    set(output "${output}" PARENT_SCOPE)
endfunction()

function(expect_field operation expected)
    string(JSON value ERROR_VARIABLE error ${operation} "${output}" ${ARGN})
    if(NOT error STREQUAL "NOTFOUND" OR NOT value STREQUAL "${expected}")
        fail_test("Unexpected Doctor JSON field ${ARGN}: ${value}\n${error}\n${output}")
    endif()
endfunction()

file(WRITE "${root}/config/jgt-shell/config.json" [=[{"schemaVersion":1}]=])
run_cli(1 doctor --json)
expect_field(TYPE OBJECT)
expect_field(GET 1 schemaVersion)
expect_field(GET 1 exitCode)
expect_field(TYPE BOOLEAN shellReachable)
expect_field(GET OFF shellReachable)
expect_field(TYPE ARRAY checks)

# An empty or relative PATH entry must not resolve the probe in the working
# directory. No sibling probe exists yet, so the lookup has to come up empty.
file(MAKE_DIRECTORY "${root}/cwd/relative")
foreach(directory IN ITEMS "${root}/cwd" "${root}/cwd/relative")
    file(WRITE "${directory}/jgt-gpu-probe" "#!/bin/sh\n: > '${root}/cwd-probe-ran'\n")
    file(CHMOD "${directory}/jgt-gpu-probe" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
endforeach()
execute_process(COMMAND "${CMAKE_COMMAND}" -E env ${environment} "PATH=:relative:." "${cli}" doctor --json
    WORKING_DIRECTORY "${root}/cwd"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error TIMEOUT 8)
if(EXISTS "${root}/cwd-probe-ran" OR NOT output MATCHES "Graphics probe is unavailable")
    fail_test("A relative PATH entry resolved the graphics probe (status ${status}).\n${output}\n${error}")
endif()

# Check the variable before the child can clear it itself.
# The probe receives only the GPU, locale and runtime allowlist and no
# descriptor beyond stdio, so a service or compositor socket cannot leak.
file(WRITE "${root}/bin/jgt-gpu-probe" [=[#!/bin/sh
if [ "${__EGL_VENDOR_LIBRARY_FILENAMES+x}" = x ]; then
    exit 23
fi
for name in NOTIFY_SOCKET WAYLAND_SOCKET LISTEN_FDS JGT_TEST_PRIVATE; do
    if eval "[ \"\${$name+x}\" = x ]"; then
        exit 24
    fi
done
if [ "${MESA_JGT_FIXTURE-}" != 1 ] || [ "${DRI_PRIME-}" != 0 ] || [ -e "/proc/$$/fd/7" ]; then
    exit 25
fi
printf '%s\n' '{"schemaVersion":1,"status":"ok","softwareRenderer":false}'
]=])
file(CHMOD "${root}/bin/jgt-gpu-probe" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
list(APPEND environment "__EGL_VENDOR_LIBRARY_FILENAMES=${root}/fixture-mesa.json")
execute_process(COMMAND "${CMAKE_COMMAND}" -E env ${environment} "NOTIFY_SOCKET=${root}/notify"
        WAYLAND_SOCKET=7 LISTEN_FDS=1 JGT_TEST_PRIVATE=1 MESA_JGT_FIXTURE=1 DRI_PRIME=0
        /bin/sh -c "exec 7</dev/null; exec \"\$0\" \"\$@\"" "${cli}" doctor --json
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error TIMEOUT 8)
if(NOT status STREQUAL "1" OR NOT output MATCHES "Graphics probe completed")
    fail_test("Doctor did not complete the guarded child probe (status ${status}).\n${output}\n${error}")
endif()

# A descendant that keeps the output pipe open must not outlive the deadline.
file(RENAME "${root}/bin/jgt-gpu-probe" "${root}/guarded-probe")
file(WRITE "${root}/bin/jgt-gpu-probe" "#!/bin/sh\n/bin/sleep 30 &\necho $! > '${root}/grandchild'\nexit 0\n")
file(CHMOD "${root}/bin/jgt-gpu-probe" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
run_cli(2 doctor --json)
if(NOT output MATCHES "Graphics probe exceeded its deadline")
    fail_test("A probe descendant holding stdout did not time out.\n${output}")
endif()
file(READ "${root}/grandchild" grandchild)
string(STRIP "${grandchild}" grandchild)
set(alive TRUE)
foreach(attempt RANGE 40)
    set(state "")
    if(EXISTS "/proc/${grandchild}/stat")
        file(READ "/proc/${grandchild}/stat" stat)
        string(REGEX MATCH "\\) ([A-Za-z]) " match "${stat}")
        set(state "${CMAKE_MATCH_1}")
    endif()
    if(state STREQUAL "" OR state STREQUAL "Z" OR state STREQUAL "X")
        set(alive FALSE)
        break()
    endif()
    execute_process(COMMAND sleep 0.05)
endforeach()
if(alive)
    execute_process(COMMAND kill -KILL "${grandchild}")
    fail_test("The probe's descendant ${grandchild} survived the probe deadline.")
endif()
file(RENAME "${root}/guarded-probe" "${root}/bin/jgt-gpu-probe")

run_cli(0 config validate)
if(NOT output MATCHES "Configuration is valid")
    fail_test("Valid config did not produce the expected validation output.\n${output}")
endif()

file(WRITE "${root}/corrupt.json" "{")
run_cli(2 config validate "${root}/corrupt.json")
if(NOT output MATCHES "error JGT-CONFIG-001")
    fail_test("Corrupt config did not report JGT-CONFIG-001.\n${output}")
endif()

run_cli(4 bar focus)
run_cli(4 bar focus HEADLESS-1)
run_cli(64 bar focus HEADLESS-1 extra)

file(REMOVE_RECURSE "${root}")
