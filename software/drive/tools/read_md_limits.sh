#!/bin/bash
# Reads the registers that decide the drive's current, torque and velocity limits
# from every wheel drive (see docs/drive/LIMITS_AUDIT.md, section 7).
# Needs a connected CANdle. Run inside the drive container:
#   docker compose -f software/drive/compose.yaml run --rm drive /ws/tools/read_md_limits.sh
set -u

IDS=(${MD_IDS:-509 510 511 512})
REGISTERS=(
    motorKt motorGearRatio motorIMax maxTorque maxVelocity
    motorVelPidKp motorVelPidKi motorVelPidKd motorVelPidWindup
    motorTorqueBandwidth canWatchdog motorThermistorType motorShutdownTemp
)

for id in "${IDS[@]}"; do
    echo "=== MD ${id} ==="
    for reg in "${REGISTERS[@]}"; do
        candletool md --id "${id}" register read "${reg}"
    done
done
