"""Closes a loop around the drivetrain example, from outside it.

The model is one driven wheel and its traction controller. Here are the car it
carries and a driver who wants a speed: each step the model gives the wheel's
slip and the torque its controller would cut, and is given the torque and the
ground speed that follow from them.

    build\\sec.exe --emit -I examples -o out/drivetrain examples/drivetrain/Drivetrain.se-sim
    out\\drivetrain\\build.ps1 exe
    python examples/pipe/launch.py out/drivetrain/build/release/bin/Drivetrain.exe
"""
import sys

from se_pipe import Model

MASS = 400.0          # kg, the car's share on this wheel
GRIP = 12000.0        # N per unit of slip
MOST_GRIP = 3000.0    # N, what the road can give
RADIUS = 0.31         # m, as the wheel has it
WANTED = 20.0         # m/s


def launch(program, seconds=10.0, show=print):
    speed, added = 5.0, 0.0     # m/s; and what the driver has added for a speed too low, N*m
    with Model(program) as wheel:
        wheel.load("record { clear; } log { file = \"\"; }")          # no files from this run
        wheel.set("sim.duration", seconds)
        wheel.set("whl.omega", speed / RADIUS)               # rolling, not slipping
        wheel.start()
        torque = 0.0
        while not wheel.done:
            r = wheel.step(inputs={"axle_torque": torque, "ground_speed": speed})
            out = r["out"]

            force = max(-MOST_GRIP, min(MOST_GRIP, GRIP * out["ws.slip"]))
            speed += force / MASS * wheel.dt
            short = WANTED - speed
            asked = max(-300.0, min(1500.0, 300.0 * short + added))
            if -300.0 < asked < 1500.0:
                added += 60.0 * short * wheel.dt
            torque = asked - out["torque_cut"] - force * RADIUS

            if round(r["t"] / wheel.dt) % 1000 == 0:
                show("%4.0f s   %5.2f m/s   slip %6.3f   cut %5.1f N*m"
                     % (r["t"], speed, out["ws.slip"], out["torque_cut"]))
    return speed


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    launch(sys.argv[1])
