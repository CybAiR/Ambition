# syntax=docker/dockerfile:1
# Drive stack container (T2, issue #104): candle_ros2 (MD80 driver) + ambition_control.
# Build from the repository root (the build needs ROS/src):
#   docker build -f software/drive/Dockerfile -t ambition/drive:dev .
#
# ROS 2 Jazzy, pinned to a multi-arch (amd64 + arm64) index digest of ros:jazzy-ros-base,
# pulled 2026-11-29. Humble builds too: --build-arg BASE_IMAGE=ros:humble-ros-base
ARG BASE_IMAGE=ros:jazzy-ros-base@sha256:5147d3ae250ce754afd399f6bfec15b33dd4e473ca357e30432a3182031bfad6
FROM ${BASE_IMAGE}

SHELL ["/bin/bash", "-o", "pipefail", "-c"]

# CANdle-SDK talks to the CANdle adapter through libusb; its CMake also calls git.
RUN apt-get update \
    && apt-get install -y --no-install-recommends git libusb-1.0-0-dev \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /ws
COPY ROS/src/ src/

RUN apt-get update \
    && rosdep update --rosdistro "${ROS_DISTRO}" \
    && rosdep install --from-paths src --ignore-src -y --rosdistro "${ROS_DISTRO}" \
    && rm -rf /var/lib/apt/lists/*

RUN source "/opt/ros/${ROS_DISTRO}/setup.bash" \
    && colcon build --packages-up-to ambition_commons \
        --cmake-args -DCMAKE_BUILD_TYPE=Release \
    && rm -rf build log

# candletool (MAB CLI) reads and writes MD80 registers, e.g. the current and torque
# limits audited in docs/drive/LIMITS_AUDIT.md. Built from the same pinned CANdle-SDK.
RUN cmake -S src/candle_ros2/CANdle-SDK -B /tmp/candlesdk \
        -DCMAKE_BUILD_TYPE=Release -DCANDLESDK_BUILD_CANDLETOOL=ON -DCANDLESDK_BUILD_EXAMPLES=OFF \
    && cmake --build /tmp/candlesdk --target candletool -j"$(nproc)" \
    && cmake --install /tmp/candlesdk --component candletool \
    && cmake --install /tmp/candlesdk --component _configs \
    && rm -rf /tmp/candlesdk

COPY software/drive/entrypoint.sh /entrypoint.sh
COPY software/drive/test/ /ws/test/
COPY software/drive/tools/ /ws/tools/

ENTRYPOINT ["/entrypoint.sh"]
CMD ["ros2", "launch", "ambition_commons", "motor_control.launch.py"]
