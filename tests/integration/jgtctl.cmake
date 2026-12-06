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
    --unset=PIPEWIRE_RUNTIME_DIR --unset=PIPEWIRE_REMOTE
    "DBUS_SESSION_BUS_ADDRESS=unix:path=${root}/session-bus"
    "DBUS_SYSTEM_BUS_ADDRESS=unix:path=${root}/system-bus"
    "HOME=${root}/home"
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
    set(error "${error}" PARENT_SCOPE)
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
expect_field(GET jgt.doctor.v2 schema)
expect_field(TYPE STRING jgtctl version)
expect_field(TYPE STRING jgtctl revision)
expect_field(TYPE STRING generated)
expect_field(GET default mode)
expect_field(GET 1 exitCode)
expect_field(TYPE ARRAY checks)
expect_field(TYPE STRING checks 0 id)
expect_field(TYPE STRING checks 0 module)
expect_field(TYPE STRING checks 0 status)
expect_field(TYPE OBJECT checks 0 observed)
expect_field(TYPE STRING checks 0 action)
if(NOT output MATCHES "EGL/GLES probe was skipped")
    fail_test("Default Doctor did not skip the graphics process.")
endif()
run_cli(1 doctor)
run_cli(64 doctor --module bogus)
run_cli(64 doctor --fix)
run_cli(4 status)
run_cli(4 diagnostics)
run_cli(4 capabilities)
expect_field(GET offline source)
expect_field(TYPE ARRAY checks)
run_cli(0 doctor --module audio --json)
expect_field(GET module mode)
file(WRITE "${root}/bin/wpctl" [=[#!/bin/sh
if [ "$#" -ne 1 ] || [ "$1" != status ] || [ "${PIPEWIRE_RUNTIME_DIR-}" != "${XDG_RUNTIME_DIR-}" ] ||
   [ "${__EGL_VENDOR_LIBRARY_FILENAMES+x}${WAYLAND_DISPLAY+x}${DRI_PRIME+x}${DBUS_SESSION_BUS_ADDRESS+x}" != "" ]; then
    exit 23
fi
printf '%s\n' PRIVATE_audio_marker
printf '%s\n' PRIVATE_audio_marker >&2
exit 7
]=])
file(CHMOD "${root}/bin/wpctl" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
set(saved_environment "${environment}")
list(APPEND environment "PIPEWIRE_RUNTIME_DIR=${root}/runtime" WAYLAND_DISPLAY=fixture-wayland
    DRI_PRIME=0 "__EGL_VENDOR_LIBRARY_FILENAMES=${root}/fixture-mesa.json")
run_cli(1 doctor --module audio --json)
expect_field(GET 7 checks 1 observed exitStatus)
if(output MATCHES "PRIVATE_audio_marker" OR error MATCHES "PRIVATE_audio_marker")
    fail_test("Doctor printed audio helper output.")
endif()
set(environment "${saved_environment}")
run_cli(0 recovery status)
run_cli(0 recovery status --json)
expect_field(GET absent state)
expect_field(GET OFF crashMarkerPresent)
run_cli(0 recovery list)
run_cli(0 recovery list --json)
expect_field(LENGTH 0 candidates)
run_cli(2 recovery restore --last-known-good)

# An empty or relative PATH entry must not resolve the probe in the working
# directory. No sibling probe exists yet, so the lookup has to come up empty.
file(MAKE_DIRECTORY "${root}/cwd/relative")
foreach(directory IN ITEMS "${root}/cwd" "${root}/cwd/relative")
    file(WRITE "${directory}/jgt-gpu-probe" "#!/bin/sh\n: > '${root}/cwd-probe-ran'\n")
    file(CHMOD "${directory}/jgt-gpu-probe" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
endforeach()
execute_process(COMMAND "${CMAKE_COMMAND}" -E env ${environment} "PATH=:relative:." "${cli}" doctor --module graphics --json
    WORKING_DIRECTORY "${root}/cwd"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error TIMEOUT 8)
if(NOT status STREQUAL "0" OR EXISTS "${root}/cwd-probe-ran" OR NOT output MATCHES "Graphics probe is unavailable")
    fail_test("A relative PATH entry resolved the graphics probe (status ${status}).\n${output}\n${error}")
endif()

# Check the variable before the child can clear it itself.
# The probe receives the compositor display name and GPU selection variables,
# while service variables, the inherited Wayland fd and extra fds are stripped.
file(WRITE "${root}/bin/jgt-gpu-probe" [=[#!/bin/sh
if [ "${__EGL_VENDOR_LIBRARY_FILENAMES+x}" = x ]; then
    exit 23
fi
for name in NOTIFY_SOCKET WAYLAND_SOCKET LISTEN_FDS JGT_TEST_PRIVATE PIPEWIRE_RUNTIME_DIR; do
    if eval "[ \"\${$name+x}\" = x ]"; then
        exit 24
    fi
done
if [ "${WAYLAND_DISPLAY-}" != fixture-wayland ] || [ "${MESA_JGT_FIXTURE-}" != 1 ] ||
   [ "${DRI_PRIME-}" != 0 ] || [ "${GBM_BACKEND-}" != fixture-gbm ] ||
   [ "${LIBGL_JGT_FIXTURE-}" != 1 ] || [ "${GALLIUM_JGT_FIXTURE-}" != 1 ] ||
   [ "${LP_JGT_FIXTURE-}" != 1 ] || [ -z "${XDG_RUNTIME_DIR-}" ] || [ -e "/proc/$$/fd/7" ]; then
    exit 25
fi
printf '%s\n' '{"schemaVersion":1,"status":"ok","softwareRenderer":false,"egl":{"version":"1.5"},"gl":{"version":"OpenGL ES 3.2"}}'
]=])
file(CHMOD "${root}/bin/jgt-gpu-probe" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
list(APPEND environment "__EGL_VENDOR_LIBRARY_FILENAMES=${root}/fixture-mesa.json"
    WAYLAND_DISPLAY=fixture-wayland DRI_PRIME=0 GBM_BACKEND=fixture-gbm MESA_JGT_FIXTURE=1
    LIBGL_JGT_FIXTURE=1 GALLIUM_JGT_FIXTURE=1 LP_JGT_FIXTURE=1)
execute_process(COMMAND "${CMAKE_COMMAND}" -E env ${environment} "NOTIFY_SOCKET=${root}/notify"
        WAYLAND_SOCKET=7 LISTEN_FDS=1 JGT_TEST_PRIVATE=1 "PIPEWIRE_RUNTIME_DIR=${root}/pipewire"
        /bin/sh -c "exec 7</dev/null; exec \"\$0\" \"\$@\"" "${cli}" doctor --module graphics --json
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error TIMEOUT 8)
if(NOT status STREQUAL "0" OR NOT output MATCHES "Graphics probe completed")
    fail_test("Doctor did not complete the guarded child probe (status ${status}).\n${output}\n${error}")
endif()

expect_field(GET 1.5 checks 1 observed eglVersion)
expect_field(GET "OpenGL ES 3.2" checks 1 observed glesVersion)

# A descendant that keeps the output pipe open must not outlive the deadline.
file(RENAME "${root}/bin/jgt-gpu-probe" "${root}/guarded-probe")
file(WRITE "${root}/bin/jgt-gpu-probe" "#!/bin/sh\n/bin/sleep 30 &\necho $! > '${root}/grandchild'\nexit 0\n")
file(CHMOD "${root}/bin/jgt-gpu-probe" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
run_cli(1 doctor --json)
if(EXISTS "${root}/grandchild" OR NOT output MATCHES "EGL/GLES probe was skipped")
    fail_test("Default Doctor executed the available probe.\n${output}")
endif()
run_cli(2 doctor --module graphics --json)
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

run_cli(1 doctor --full --json)
expect_field(GET full mode)
run_cli(1 doctor --full)

set(state "${root}/state/jgt-shell")
file(MAKE_DIRECTORY "${state}/backups" "${state}/theme" "${state}/logs")
file(WRITE "${state}/startup.json" [=[{"schema":"jgt.startup.v1","consecutiveFailures":2,"safeMode":true,"phase":"ready","mode":"safe","lastStart":"2026-12-06T00:00:00Z","lastExit":{"kind":"crash","signal":11}}]=])
file(WRITE "${state}/recovery.jsonl" [=[{"schema":"jgt.recovery.v1","code":"JGT-GPU-001","result":"succeeded"}
malformed record
]=])
file(WRITE "${state}/crash-marker" "11 42
")
file(WRITE "${state}/backups/config.last-known-good.json" [=[{"schemaVersion":1}]=])
file(WRITE "${state}/backups/backup-2" [=[{"schemaVersion":1}]=])
file(WRITE "${state}/theme/theme-last-known-good.json" "{}")
file(WRITE "${state}/logs/shell.jsonl" [=[{"ts_wall":1,"seq":4,"level":"WARN","module":"supervisor","code":"JGT-GPU-001","op":"render","op_id":7,"msg":"PRIVATE_marker","fields":{"title":"PRIVATE_marker","suppressed":3},"recovery":{"result":"failed","attempt":1,"detail":"PRIVATE_marker"}}
]=])
file(CHMOD "${state}/logs/shell.jsonl" PERMISSIONS OWNER_READ OWNER_WRITE)
run_cli(4 diagnostics)
expect_field(GET 4 seq)
expect_field(GET supervisor module)
expect_field(GET 3 suppressed)
if(output MATCHES "PRIVATE_marker")
    fail_test("Diagnostics leaked a private field.
${output}")
endif()
# The active file is newer than its rotation. Return at most the newest 200
# records in chronological order across their boundary.
set(rotated "")
foreach(seq RANGE 1 210)
    string(APPEND rotated "{\"ts_wall\":1,\"seq\":${seq},\"level\":\"INFO\",\"module\":\"core\",\"code\":\"-\"}\n")
endforeach()
file(WRITE "${state}/logs/shell.jsonl.1" "${rotated}")
file(CHMOD "${state}/logs/shell.jsonl.1" PERMISSIONS OWNER_READ OWNER_WRITE)
file(WRITE "${state}/logs/shell.jsonl" [=[{"ts_wall":1,"seq":211,"level":"INFO","module":"core","code":"-"}
]=])
run_cli(4 diagnostics)
string(REPLACE "\n" ";" output_lines "${output}")
list(FILTER output_lines EXCLUDE REGEX "^$")
list(LENGTH output_lines length)
if(NOT length EQUAL 200)
    fail_test("Diagnostics returned ${length} lines, expected 200.")
endif()
list(GET output_lines 0 output)
expect_field(GET 12 seq)
list(GET output_lines 199 output)
expect_field(GET 211 seq)
run_cli(1 recovery status --json)
expect_field(GET valid state)
expect_field(GET safe startup mode)
expect_field(GET ON startup safeMode)
expect_field(GET crash startup lastExit kind)
expect_field(GET ON crashMarkerPresent)
run_cli(1 recovery status)
if(NOT output MATCHES "Safe Mode active")
    fail_test("Recovery status omitted Safe Mode.
${output}")
endif()
run_cli(0 recovery list --json)
expect_field(LENGTH 3 candidates)
expect_field(TYPE STRING candidates 0 mtime)
run_cli(1 doctor --module recovery --json)
expect_field(GET JGT-SUP-003 checks 0 code)
expect_field(GET JGT-SUP-005 checks 1 code)
expect_field(GET 1 checks 2 observed invalidLines)
expect_field(GET JGT-GPU-001 checks 2 observed records 0 code)

function(state_digest result)
    file(GLOB_RECURSE files LIST_DIRECTORIES true RELATIVE "${state}" "${state}/*")
    list(SORT files)
    set(entries "")
    foreach(path IN LISTS files)
        if(IS_DIRECTORY "${state}/${path}")
            string(APPEND entries "dir ${path}
")
        else()
            file(SHA256 "${state}/${path}" hash)
            string(APPEND entries "${hash} ${path}
")
        endif()
    endforeach()
    string(SHA256 digest "${entries}")
    set("${result}" "${digest}" PARENT_SCOPE)
endfunction()

state_digest(before)
run_cli(1 doctor --fix --dry-run --json)
expect_field(LENGTH 2 repairPreview)
state_digest(after)
if(NOT before STREQUAL after)
    fail_test("Repair preview changed state.")
endif()

run_cli(0 recovery restore --last-known-good)
run_cli(0 recovery safe-mode --clear)
file(REMOVE "${state}/crash-marker")
run_cli(0 recovery status --json)
expect_field(GET normal startup mode)
expect_field(GET crash startup lastExit kind)
expect_field(GET valid state)
expect_field(GET OFF unknownStartupValue)
file(READ "${state}/startup.json" cleared)
if(cleared MATCHES "\"phase\"|\"readyAt\"")
    fail_test("Clearing Safe Mode kept an unfinished phase that the next start would count.\n${cleared}")
endif()
file(WRITE "${state}/startup.json" [=[{"schema":"jgt.startup.v1","consecutiveFailures":0,"safeMode":false,"phase":"running","mode":"normal","lastStart":"2026-12-06T00:00:00Z"}]=])
run_cli(0 recovery status --json)
expect_field(GET running startup phase)
expect_field(GET OFF unknownStartupValue)
file(WRITE "${state}/startup.json" [=[{"schema":"jgt.startup.v1","consecutiveFailures":0,"safeMode":false,"phase":"stopped","mode":"refused","lastStart":"2026-12-06T00:00:00Z"}]=])
run_cli(1 doctor --module recovery --json)
expect_field(GET refused checks 0 observed startup mode)
expect_field(GET JGT-SUP-004 checks 0 code)
file(WRITE "${state}/startup.json" [=[{"schema":"jgt.startup.v1","consecutiveFailures":0,"safeMode":false,"phase":"/home/PRIVATE_marker","mode":"future-mode","lastStart":"2026-12-06T00:00:00Z"}]=])
run_cli(1 recovery status --json)
expect_field(GET valid state)
expect_field(GET unknown startup phase)
expect_field(GET unknown startup mode)
expect_field(GET ON unknownStartupValue)
if(output MATCHES "PRIVATE_marker|future-mode")
    fail_test("Recovery status printed unrecognized startup values.\n${output}")
endif()
file(WRITE "${state}/startup.json" [=[{"consecutiveFailures":1,"safeMode":false}]=])
run_cli(1 recovery status --json)
expect_field(GET legacy state)
file(WRITE "${state}/startup.json" "{")
run_cli(1 recovery status --json)
expect_field(GET invalid state)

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
