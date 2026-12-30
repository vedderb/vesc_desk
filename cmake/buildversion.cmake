# Writes the commit and its date to a source file, and only when they changed
set(ENV{GIT_OPTIONAL_LOCKS} 0)
set(ENV{TZ} UTC)
set(version "unknown")
set(time 0)
execute_process(COMMAND git -C ${SOURCE} log -1 --date=format-local:%Y-%m-%d "--format=%cd (%h"
                OUTPUT_VARIABLE commit OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE result)
if(result EQUAL 0)
    execute_process(COMMAND git -C ${SOURCE} -c core.fsmonitor=false status --porcelain --untracked-files=no
                    OUTPUT_VARIABLE changes ERROR_QUIET)
    if(changes)
        string(APPEND commit " with changes")
    endif()
    set(version "${commit})")
    execute_process(COMMAND git -C ${SOURCE} log -1 --format=%ct OUTPUT_VARIABLE time OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
endif()
file(CONFIGURE OUTPUT ${OUTPUT} CONTENT "const char *buildVersion() { return \"${version}\"; }\nlong long buildTime() { return ${time}; }\n")
