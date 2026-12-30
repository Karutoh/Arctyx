# Runs scripts/run-tests.sh for the build. The whole output goes to LOG, and a failure prints the part that matters.
# Expects BASH, SCRIPT, TOOL, TESTS, OUT, LOG and STAMP.
file(REMOVE "${STAMP}")
file(MAKE_DIRECTORY "${OUT}")
execute_process(
        COMMAND "${BASH}" "${SCRIPT}" "${TOOL}" "${TESTS}" "${OUT}"
        RESULT_VARIABLE status
        OUTPUT_FILE "${LOG}"
        ERROR_FILE "${LOG}"
)
if (status EQUAL 0)
    file(TOUCH "${STAMP}")
    message("All tests passed.")
    return()
endif ()

file(STRINGS "${LOG}" failures REGEX "^FAIL")
if (NOT failures)
    # The script stopped early, so its last lines say why.
    file(STRINGS "${LOG}" lines)
    list(LENGTH lines count)
    set(first 0)
    if (count GREATER 20)
        math(EXPR first "${count} - 20")
    endif ()
    if (count GREATER 0)
        list(SUBLIST lines ${first} -1 failures)
    endif ()
endif ()
foreach (line IN LISTS failures)
    message("${line}")
endforeach ()
message(FATAL_ERROR "Tests failed (${status}). Full output: ${LOG}")
