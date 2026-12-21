"""Bench publisher: CTRE-style /DriveState telemetry at a fixed rate.

usage: drive-bench-publisher.py HOST RATE_HZ DURATION_S
Publishes /DriveState/Pose (struct:Pose2d), /DriveState/Speeds
(struct:ChassisVelocities), /DriveState/ModuleStates
(struct:SwerveModuleVelocity[]) -- nothing else, nothing under /DriverStation.
Un-publishes (disconnects) when done.
"""

import math, struct, sys, time

if any(a in ("-h", "--help") for a in sys.argv[1:]):
    print(__doc__)
    sys.exit(0)

import ntcore

host, rate, dur = sys.argv[1], float(sys.argv[2]), float(sys.argv[3])
inst = ntcore.NetworkTableInstance.create()
inst.startClient4("canary-bench")
inst.setServer(host, 5810)
while not inst.isConnected():
    time.sleep(0.1)
time.sleep(1.0)
opts = ntcore.PubSubOptions(periodic=0.002, sendAll=True)
pose = inst.getRawTopic("/DriveState/Pose").publishEx("struct:Pose2d", "{}", opts)
spd = inst.getRawTopic("/DriveState/Speeds").publishEx("struct:ChassisVelocities", "{}", opts)
mod = inst.getRawTopic("/DriveState/ModuleStates").publishEx("struct:SwerveModuleVelocity[]", "{}", opts)
period = 1.0 / rate
t0 = time.perf_counter()
target = t0
n = 0
while True:
    now = time.perf_counter()
    t = now - t0
    if t >= dur:
        break
    x = 3.0 * math.cos(t * 0.5) + 8.0
    y = 2.0 * math.sin(t * 0.5) + 4.0
    th = (t * 0.7) % (2 * math.pi) - math.pi
    vx, vy, om = 2.5 * math.cos(t), 2.5 * math.sin(t), 0.7
    ts = ntcore._now() + (inst.getServerTimeOffset() or 0)
    pose.set(struct.pack("<ddd", x, y, th), int(ts))
    spd.set(struct.pack("<ddd", vx, vy, om), int(ts))
    mods = b"".join(struct.pack("<dd", 2.0 + math.sin(t * 2 + i), math.sin(t + i)) for i in range(4))
    mod.set(mods, int(ts))
    n += 1
    target += period
    while time.perf_counter() < target:
        if target - time.perf_counter() > 0.002:
            time.sleep(0.001)
print("published", n, "ticks (x3 topics) in", round(time.perf_counter() - t0, 1), "s")
