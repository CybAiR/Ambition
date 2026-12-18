#!/bin/bash
# Tests tools/set_md_limits.sh against a fake candletool, so no hardware is needed.
# Run inside the image: bash /ws/test/test_set_md_limits.sh
set -u

HERE=$(cd "$(dirname "$0")" && pwd)
SCRIPT="${HERE}/../tools/set_md_limits.sh"
WORK=$(mktemp -d)
trap 'rm -rf "${WORK}"' EXIT

mkdir -p "${WORK}/bin"
cat > "${WORK}/bin/candletool" <<'EOF'
#!/bin/bash
echo "$*" >> "${FAKE_LOG}"
case "${FAKE_MODE:-ok}" in
    crash) exit 139 ;;
    error) echo "[ERROR] Coudl not connect to MD!"; exit 0 ;;
esac
if [[ "$*" == *"register read"* ]]; then
    echo "Register ${*: -1} has a value of 1.0"
fi
exit 0
EOF
chmod +x "${WORK}/bin/candletool"

passed=0
failed=0
SCRIPT_ARGS=()

# run_case NAME WANT_RC(0|fail) WANT_CALLS STDIN [VAR=value...]
run_case() {
    local name=$1 want_rc=$2 want_calls=$3 input=$4
    shift 4
    : > "${WORK}/log"
    printf '%s' "${input}" | env PATH="${WORK}/bin:${PATH}" FAKE_LOG="${WORK}/log" "$@" \
        bash "${SCRIPT}" ${SCRIPT_ARGS[@]+"${SCRIPT_ARGS[@]}"} > "${WORK}/out" 2>&1
    local rc=$?
    local calls
    calls=$(wc -l < "${WORK}/log" | tr -d ' ')
    local rc_ok=false
    if [[ "${want_rc}" == 0 && ${rc} -eq 0 ]] || [[ "${want_rc}" == fail && ${rc} -ne 0 ]]; then
        rc_ok=true
    fi
    if ${rc_ok} && [[ "${calls}" == "${want_calls}" ]]; then
        echo "[PASS] ${name}"
        passed=$((passed + 1))
    else
        echo "[FAIL] ${name}: exit code ${rc} (want ${want_rc}), candletool calls ${calls} (want ${want_calls})"
        sed 's/^/    /' "${WORK}/out"
        failed=$((failed + 1))
    fi
}

# 4 drives x (2 writes + save) + 4 drives x 2 reads
run_case "confirmed: writes, saves and reads back every drive" 0 20 $'yes\n'
run_case "one drive via MD_IDS" 0 5 $'yes\n' MD_IDS=509
run_case "confirmation declined: nothing written" fail 0 $'no\n'
run_case "no answer (EOF): nothing written" fail 0 ''
run_case "MAX_TORQUE above the 18 Nm peak" fail 0 $'yes\n' MAX_TORQUE=19
run_case "MAX_TORQUE zero" fail 0 $'yes\n' MAX_TORQUE=0
run_case "MAX_CURRENT above the 22.3 A peak" fail 0 $'yes\n' MAX_CURRENT=22.4
run_case "MAX_CURRENT not a number" fail 0 $'yes\n' MAX_CURRENT=abc
run_case "MD_IDS not a number" fail 0 $'yes\n' MD_IDS="509 x"
run_case "candletool crashes (exit 139): stops at once" fail 1 $'yes\n' FAKE_MODE=crash
run_case "candletool reports an error: stops at once" fail 1 $'yes\n' FAKE_MODE=error
SCRIPT_ARGS=(--yes)
run_case "--yes skips the prompt" 0 20 ''
SCRIPT_ARGS=()

echo "${passed}/$((passed + failed)) checks passed"
[[ ${failed} -eq 0 ]]
