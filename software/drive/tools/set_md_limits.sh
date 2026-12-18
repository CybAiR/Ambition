#!/bin/bash
# Writes the AK80-9 nominal limits from the datasheet (issue #104) into the flash of every
# wheel drive: motorIMax = rated current, maxTorque = rated torque. Needs a connected CANdle.
# Read the current values first with read_md_limits.sh and keep that output.
#   docker compose -f software/drive/compose.yaml run --rm drive /ws/tools/set_md_limits.sh
# Override with MD_IDS="509 510", MAX_CURRENT=..., MAX_TORQUE=... if needed; --yes skips the prompt.
set -u

IDS=(${MD_IDS:-509 510 511 512})
MAX_CURRENT=${MAX_CURRENT:-10.3}  # A, rated current
MAX_TORQUE=${MAX_TORQUE:-9.0}     # Nm, rated torque (output side)
PEAK_CURRENT=22.3                 # A, datasheet
PEAK_TORQUE=18.0                  # Nm, datasheet

in_range() {
    awk -v v="$1" -v max="$2" 'BEGIN { exit !(v ~ /^[0-9]+(\.[0-9]+)?$/ && v > 0 && v <= max) }'
}

if ! in_range "${MAX_CURRENT}" "${PEAK_CURRENT}"; then
    echo "ERROR: MAX_CURRENT=${MAX_CURRENT} must be a number in (0, ${PEAK_CURRENT}] A" >&2
    exit 2
fi
if ! in_range "${MAX_TORQUE}" "${PEAK_TORQUE}"; then
    echo "ERROR: MAX_TORQUE=${MAX_TORQUE} must be a number in (0, ${PEAK_TORQUE}] Nm" >&2
    exit 2
fi
for id in "${IDS[@]}"; do
    if [[ ! "${id}" =~ ^[0-9]+$ ]]; then
        echo "ERROR: drive id '${id}' is not a number" >&2
        exit 2
    fi
done

echo "About to write to flash on drives ${IDS[*]}: motorIMax=${MAX_CURRENT} A, maxTorque=${MAX_TORQUE} Nm"
if [[ "${1:-}" != "--yes" ]]; then
    read -r -p "Type 'yes' to continue: " answer || answer=""
    if [[ "${answer}" != "yes" ]]; then
        echo "Aborted, nothing was written." >&2
        exit 1
    fi
fi

run() {
    local out rc
    out=$(candletool "$@" 2>&1)
    rc=$?
    echo "${out}"
    if [[ ${rc} -ne 0 ]] || grep -qiE 'could not|coudl not|failed' <<< "${out}"; then
        echo "ERROR: candletool $* (exit code ${rc})" >&2
        exit 1
    fi
}

for id in "${IDS[@]}"; do
    echo "=== MD ${id}: motorIMax=${MAX_CURRENT} A, maxTorque=${MAX_TORQUE} Nm"
    run md --id "${id}" register write motorIMax "${MAX_CURRENT}"
    run md --id "${id}" register write maxTorque "${MAX_TORQUE}"
    run md --id "${id}" save
done

echo "=== read back"
for id in "${IDS[@]}"; do
    run md --id "${id}" register read motorIMax
    run md --id "${id}" register read maxTorque
done
