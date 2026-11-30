#!/bin/bash
# Writes the AK80-9 nominal limits from the datasheet (issue #104) into the flash of every
# wheel drive: motorIMax = rated current, maxTorque = rated torque. Needs a connected CANdle.
# Read the current values first with read_md_limits.sh and keep that output.
#   docker compose -f software/drive/compose.yaml run --rm drive /ws/tools/set_md_limits.sh
# Override with MD_IDS="509 510", MAX_CURRENT=..., MAX_TORQUE=... if needed.
set -u

IDS=(${MD_IDS:-509 510 511 512})
MAX_CURRENT=${MAX_CURRENT:-10.3}  # A, rated current
MAX_TORQUE=${MAX_TORQUE:-9.0}     # Nm, rated torque (output side)

run() {
    local out
    out=$(candletool "$@" 2>&1)
    echo "${out}"
    if grep -qiE 'could not|coudl not|failed' <<< "${out}"; then
        echo "ERROR: candletool $*" >&2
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
