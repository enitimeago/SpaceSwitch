# Calibration recordings

The overlay can save each Lighthouse calibration as a file: the raw headset and tracker samples, the
other inputs of the solve, and the result that build got. They let a changed solver be compared
against real sessions, which the synthetic data in `calibration_solver_test` can't stand in for.

## Making one

Recording is off unless this folder exists:

    mkdir "%LOCALAPPDATA%\SpaceSwitch\recordings"

Then calibrate as usual. A new file appears in the folder. Calibrations that fail after
sampling has started are saved too; ones you cancel are not. Delete or rename the folder to stop.

## What is in one

`include/overlay/CalibrationRecording.h` describes every field. The samples are exactly what the
overlay collected, before latency and scale correction, and include any that a "movement is too
uniform" retry later dropped (`dropped-samples` counts those). Gaps in the sample times are ticks
where tracking was lost.

## Replaying them

`calibration_replay` runs recordings through the current solver and lists every value that changed
from what the recording build got. From the repository root, in cmd:

    for %f in ("%LOCALAPPDATA%\SpaceSwitch\recordings\*.txt") do @bazelisk run //:calibration_replay -- "%f"

## Before sharing one

There are no device serials in a recording, but it does have the headset and tracker models and
about 12 to 36 seconds of head movement in room coordinates. Ask whoever made it before adding it to this
repository.
