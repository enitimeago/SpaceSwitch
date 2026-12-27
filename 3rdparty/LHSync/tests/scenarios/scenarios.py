#!/usr/bin/env python3
"""The simulator scenarios. tools/run_scenarios.py runs each one on each rig of RIGS (tests/rigs/<rig>.json).

Frames: world is level and is headset space at the start; positions in m, angles in deg, times in s.
The true alignment puts the raw origin on the floor under station 1, so station 1 is the station at the raw origin.
"""

import copy
import json
import math
import os

HERE = os.path.dirname(os.path.abspath(__file__))
RIGS = ("quest_like", "frame_like")


def unit(a, b):
    d = [b[i] - a[i] for i in range(3)]
    n = math.sqrt(sum(x * x for x in d))
    return [x / n for x in d]


def station(n, p, aim=(0.0, 1.0, 0.0), channel=None, generation=2):
    s = {"serial": "LHB-%08d" % n, "p_m": list(p), "aim_m": list(aim)}
    if generation != 2:
        s["generation"] = generation
    if channel is not None:
        s["channel"] = channel
    return s


def alignment(st1):
    # raw origin on the floor under station 1: p_headset = Ry(yaw) p_raw + t with t = (x1, 0, z1) + 0.1 m
    return {"yaw_deg": 37.0, "t_m": [round(st1[0] + 0.1, 3), 0.0, round(st1[2] - 0.1, 3)]}


S1 = (-2.4, 2.3, -2.4)
S2 = (2.4, 2.0, 2.1)


def base(name, comment, duration=300):
    return {
        "name": name,
        "comment": comment,
        "duration_s": duration,
        "alignment": alignment(S1),
        "stations": [station(1, S1, channel=1), station(2, S2, channel=2)],
    }


TRACKER = {"device": 1, "offset_m": [0.0, -0.75, 0.1], "rate_hz": 10}
CONTROLLER = {"device": 2, "offset_m": [0.25, -0.45, -0.35], "rate_hz": 10}


def scenarios():
    out = []

    out.append(base("two_stations_dark", "Two stations at different heights in opposite corners, dark room."))

    s = base("two_stations_facing", "Two stations facing each other at equal height, no worn device.")
    s["stations"] = [station(1, (-2.5, 2.2, 0.0), channel=1), station(2, (2.5, 2.2, 0.0), channel=2)]
    s["alignment"] = alignment((-2.5, 2.2, 0.0))
    out.append(s)

    w = copy.deepcopy(s)
    w["name"] = "two_stations_facing_worn"
    w["comment"] = "Two stations facing each other at equal height, a worn tracker and a held controller."
    w["worn"] = [TRACKER, CONTROLLER]
    out.append(w)

    s = base("four_stations_square", "Four stations in the corners of a 4.8 m square at equal height.")
    s["stations"] = [station(1, (-2.4, 2.2, -2.4), channel=1), station(2, (2.4, 2.2, -2.4), channel=2),
                     station(3, (2.4, 2.2, 2.4), channel=3), station(4, (-2.4, 2.2, 2.4), channel=4)]
    s["alignment"] = alignment((-2.4, 2.2, -2.4))
    out.append(s)

    s = base("lamps_near_stations", "A 0.03 m^2 lamp 0.4 m from each station, dark room otherwise.")
    s["lamps"] = [{"p_m": [S1[0] + 0.3, S1[1] - 0.2, S1[2] + 0.2], "area_m2": 0.03},
                  {"p_m": [S2[0] - 0.3, S2[1] - 0.2, S2[2] - 0.2], "area_m2": 0.03}]
    out.append(s)

    s = base("lit_room_dim_dots", "Lit room: station dots peak at 210, 8 dim blobs per short frame, two ceiling lamps.")
    s["lamps"] = [{"p_m": [0.0, 2.6, 1.5], "area_m2": 0.1}, {"p_m": [0.0, 2.6, -1.5], "area_m2": 0.1}]
    s["noise"] = {"dot_peak": 210, "dim_blobs": 8, "short_mean10": 900, "long_mean10": 1100}
    out.append(s)

    for cm in (5, 10, 15):
        s = base("spacing_%dcm" % cm, "Station 2 reported %d cm further from station 1 along their line." % cm)
        u = unit(S1, S2)
        s["report_errors"] = [{"stations": ["LHB-00000002"], "p_m": [round(x * cm / 100, 6) for x in u]}]
        out.append(s)

    s = base("pose_break", "Head poses and camera frames stop at 120 s for 20 s; headset space then moved by 25 deg "
             "and 0.45 m; no worn device.")
    s["host_events"] = [{"kind": "break", "t_s": 120, "duration_s": 20, "yaw_deg": 25, "t_m": [0.4, 0.0, -0.2]}]
    out.append(s)

    w = copy.deepcopy(s)
    w["name"] = "pose_break_worn"
    w["comment"] = "As pose_break, with a worn tracker reporting before, during and after the break."
    w["worn"] = [TRACKER]
    out.append(w)

    s = base("recenter_30deg_50cm", "Headset space moved by 30 deg and 0.5 m at 120 s, head poses continuous.")
    s["host_events"] = [{"kind": "recenter", "t_s": 120, "yaw_deg": 30, "t_m": [0.5, 0.0, 0.0]}]
    out.append(s)

    s = base("drift_then_return", "Headset space drifts by 0.6 m, 0.7 m up and 0.8 m over 10 s from 120 s, then jumps "
             "back at 140 s, head poses continuous.")
    s["host_events"] = [{"kind": "drift", "t_s": 120, "duration_s": 10, "t_m": [0.6, 0.7, -0.8]},
                        {"kind": "recenter", "t_s": 140, "t_m": [-0.6, -0.7, 0.8]}]
    out.append(s)

    s = base("head_frozen_15s", "Head poses repeat the last pose from 120 s for 15 s; the head and the cameras move.")
    s["host_events"] = [{"kind": "freeze", "t_s": 120, "duration_s": 15}]
    out.append(s)

    s = base("six_stations_two_clusters", "Two rooms 12 m apart, three stations each; the second room's stations "
             "and the devices in it reported 20 cm and 2 deg off. The head moves to the second room at 150 s.", 450)
    a = [station(1, (-2.4, 2.3, -2.4), channel=1), station(2, (2.4, 2.1, -2.2), channel=2),
         station(3, (0.0, 2.4, 2.5), channel=3)]
    b = [station(4, (9.6, 2.3, -2.4), (12.0, 1.0, 0.0), 4), station(5, (14.4, 2.1, -2.2), (12.0, 1.0, 0.0), 5),
         station(6, (12.0, 2.4, 2.5), (12.0, 1.0, 0.0), 6)]
    s["stations"] = a + b
    s["alignment"] = alignment((-2.4, 2.3, -2.4))
    s["report_errors"] = [{"stations": ["LHB-00000004", "LHB-00000005", "LHB-00000006"], "p_m": [0.1414, 0.0, 0.1414],
                           "rot_deg": [0.0, 2.0, 0.0], "pivot_m": [12.0, 2.2, 0.0], "devices": True}]
    s["path"] = [{"kind": "wander", "duration_s": 150}, {"kind": "walk", "to_center_m": [12.0, 0.0], "speed_mps": 1.0}]
    out.append(s)

    s = base("three_hours_replace_10min", "Three hours; the lighthouse driver places the stations again every "
             "10 min (new placement errors).", 10800)
    s["noise"] = {"replace_every_s": 600}
    out.append(s)

    s = base("openhouse_unsettled_30s_epoch", "OpenHouse room: unsettled for 30 s, then settled; stations placed "
             "again at 180 s with an epoch change.")
    s["source"] = {"origin": "openhouse", "held": True, "settled": False, "room": "room-0001",
                   "events": [{"t_s": 30, "settled": True}, {"t_s": 180, "epoch": 1, "redraw": True}]}
    out.append(s)

    s = base("v1_stations_sync_flash", "Two 1.0 stations; a sync flash blob at the station in a quarter of the short "
             "frames.")
    s["stations"] = [station(1, S1, generation=1), station(2, S2, generation=1)]
    out.append(s)

    s = base("level_imu_two_stations", "Raw lighthouse space tilted 2 deg against gravity; two stations; a worn "
             "tracker with an IMU (1000 samples/s) feeds the gravity filter.")
    s["alignment"]["tilt_deg"] = 2.0
    s["alignment"]["tilt_axis_deg"] = 30.0
    s["worn"] = [TRACKER]
    s["imu"] = [{"device": 1, "mount_rot_deg": [0.0, 0.0, 8.0], "cal_bias_mps2": [0.12, -0.05, 0.08],
                 "cal_scale": [1.002, 0.998, 1.001], "head_imu_rot_deg": [0.0, 90.0, 0.0],
                 "r_head_m": [0.01, -0.005, 0.02]}]
    out.append(s)

    s = base("level_imu_four_stations_held_6deg", "A held room (OpenHouse) of four stations in the corners of a 4.8 m "
             "square, raw lighthouse space tilted 6 deg against gravity; a worn tracker with an IMU feeds the gravity "
             "filter.", 300)
    s["stations"] = [station(1, (-2.4, 2.2, -2.4), channel=1), station(2, (2.4, 2.2, -2.4), channel=2),
                     station(3, (2.4, 2.2, 2.4), channel=3), station(4, (-2.4, 2.2, 2.4), channel=4)]
    s["alignment"] = alignment((-2.4, 2.2, -2.4))
    s["alignment"]["tilt_deg"] = 6.0
    s["alignment"]["tilt_axis_deg"] = 30.0
    s["source"] = {"origin": "openhouse", "held": True, "settled": True, "room": "room-0002"}
    s["worn"] = [TRACKER]
    s["imu"] = [{"device": 1, "mount_rot_deg": [0.0, 0.0, 8.0], "cal_bias_mps2": [0.12, -0.05, 0.08],
                 "cal_scale": [1.002, 0.998, 1.001], "head_imu_rot_deg": [0.0, 90.0, 0.0],
                 "r_head_m": [0.01, -0.005, 0.02]}]
    out.append(s)

    c = base("level_imu_calibrated", "Raw lighthouse space tilted 2 deg against gravity; two stations; a worn tracker "
             "and a held controller with IMUs and factory calibrations.")
    c["alignment"]["tilt_deg"] = 2.0
    c["alignment"]["tilt_axis_deg"] = 30.0
    c["worn"] = [TRACKER, CONTROLLER]
    c["imu"] = [{"device": 1, "mount_rot_deg": [0.0, 0.0, 8.0], "cal_bias_mps2": [0.12, -0.05, 0.08],
                 "cal_scale": [1.002, 0.998, 1.001], "head_imu_rot_deg": [0.0, 90.0, 0.0],
                 "r_head_m": [0.01, -0.005, 0.02]},
                {"device": 2, "mount_rot_deg": [10.0, 0.0, -5.0], "sway_period_s": 3.1,
                 "cal_bias_mps2": [-0.08, 0.1, 0.03], "cal_scale": [0.998, 1.003, 1.0],
                 "head_imu_rot_deg": [20.0, -30.0, 10.0], "r_head_m": [0.0, 0.01, 0.05]}]
    out.append(c)

    s = copy.deepcopy(c)
    s["name"] = "level_imu_commands"
    s["comment"] = ("As level_imu_calibrated, with commands: pause at 100 s, resume at 110 s, realign at 150 s, "
                    "reset the room at 220 s.")
    s["commands"] = [{"t_s": 100, "command": "pause"}, {"t_s": 110, "command": "resume"},
                     {"t_s": 150, "command": "realign"}, {"t_s": 220, "command": "reset_room"}]
    out.append(s)

    s = base("level_cameras_three_stations", "Three stations, raw lighthouse space tilted 1.5 deg against gravity; a worn "
             "tracker without an IMU; the cameras level the frame.", 300)
    s["stations"].append(station(3, (2.4, 2.2, -2.4), channel=3))
    s["alignment"]["tilt_deg"] = 1.5
    s["alignment"]["tilt_axis_deg"] = 30.0
    s["worn"] = [TRACKER]
    out.append(s)

    s = base("link_stalls", "Two stations, dark room; clock round trips at 4 per second, 5 % of them stalled by 25 to "
             "75 ms on one leg.", 600)
    s["noise"] = {"ping_rate_hz": 4, "rtt_stall_share": 0.05, "rtt_stall_s": 0.05}
    out.append(s)

    # Changes of space or place during a session.
    s = base("raw_space_raised_50cm", "The lighthouse driver places raw space anew at 200 s, 0.5 m higher: the kept "
             "height of the alignment before it must not hold off the one after it.")
    s["raw_moves"] = [{"t_s": 200, "t_m": [0.0, 0.5, 0.0]}]
    out.append(s)

    s = base("recenter_5deg_25cm", "Headset space moved by 5 deg and 0.25 m at 120 s: a pose delay estimate after it "
             "must not bring back the sightings of the space before it.")
    s["host_events"] = [{"kind": "recenter", "t_s": 120, "yaw_deg": 5, "t_m": [0.25, 0.0, 0.0]}]
    out.append(s)

    s = base("recenter_180deg_worn", "Two stations facing each other, a worn tracker; headset space turned by 180 deg "
             "at 120 s: the tracker's poses against the head's of before must not vote for the mirrored alignment.")
    s["stations"] = [station(1, (-2.5, 2.2, 0.0), channel=1), station(2, (2.5, 2.2, 0.0), channel=2)]
    s["alignment"] = alignment((-2.5, 2.2, 0.0))
    s["worn"] = [TRACKER]
    s["host_events"] = [{"kind": "recenter", "t_s": 120, "yaw_deg": 180}]
    out.append(s)

    s = base("station_moved_40cm", "Someone moves station 2 by 0.4 m at 600 s: its measured place follows.", 1500)
    s["station_moves"] = [{"t_s": 600, "station": "LHB-00000002", "by_m": [-0.283, 0.0, -0.283]}]
    out.append(s)

    imu = [{"device": 1, "mount_rot_deg": [0.0, 0.0, 8.0], "cal_bias_mps2": [0.12, -0.05, 0.08],
            "cal_scale": [1.002, 0.998, 1.001], "head_imu_rot_deg": [0.0, 90.0, 0.0], "r_head_m": [0.01, -0.005, 0.02]},
           {"device": 2, "mount_rot_deg": [10.0, 0.0, -5.0], "sway_period_s": 3.1, "cal_bias_mps2": [-0.08, 0.1, 0.03],
            "cal_scale": [0.998, 1.003, 1.0], "head_imu_rot_deg": [20.0, -30.0, 10.0], "r_head_m": [0.0, 0.01, 0.05]}]
    three = [station(1, S1, channel=1), station(2, S2, channel=2), station(3, (2.4, 2.2, -2.4), channel=3)]
    s = base("level_imu_room_reset", "Three stations, two devices with IMUs; the lighthouse driver places raw space "
             "anew at 150 s, tilted by 4 deg: the gravity filter starts over with the new reference frame.", 400)
    s["stations"] = three
    s["worn"] = [TRACKER, CONTROLLER]
    s["imu"] = imu
    s["raw_moves"] = [{"t_s": 150, "tilt_deg": 4.0, "tilt_axis_deg": 30.0}]
    out.append(s)

    s = base("level_cameras_then_imu", "Three stations, raw space tilted 2.5 deg, one device with an IMU: the cameras "
             "level the frame first, then the gravity filter.", 400)
    s["stations"] = copy.deepcopy(three)
    s["alignment"]["tilt_deg"] = 2.5
    s["alignment"]["tilt_axis_deg"] = 30.0
    s["worn"] = [TRACKER]
    s["imu"] = [imu[0]]
    out.append(s)

    square = [station(1, (-2.4, 2.2, -2.4), channel=1), station(2, (2.4, 2.2, -2.4), channel=2),
              station(3, (2.4, 2.2, 2.4), channel=3), station(4, (-2.4, 2.2, 2.4), channel=4)]
    s = base("four_stations_tilted", "Four stations in a square, raw space tilted 2.5 deg, a worn tracker: the "
             "rotor check takes a turned first alignment back although the tilt lowers the right one's support.")
    s["stations"] = square
    s["alignment"] = alignment((-2.4, 2.2, -2.4))
    s["alignment"]["tilt_deg"] = 2.5
    s["alignment"]["tilt_axis_deg"] = 30.0
    s["worn"] = [TRACKER]
    out.append(s)

    s = base("level_cameras_held_8deg", "A held room of four stations, raw space tilted 8 deg, no IMU: the cameras "
             "level it (kLevelMaxHeld is 10 deg).")
    s["stations"] = copy.deepcopy(square)
    s["alignment"] = alignment((-2.4, 2.2, -2.4))
    s["alignment"]["tilt_deg"] = 8.0
    s["alignment"]["tilt_axis_deg"] = 30.0
    s["source"] = {"origin": "openhouse", "held": True, "settled": True, "room": "room-0003"}
    s["worn"] = [TRACKER]
    out.append(s)

    s = base("level_imu_held_6deg_two_devices", "The held room of four stations tilted by 6 deg with two devices with "
             "IMUs: the gravity tilt comes while the first alignment is still off by the tilt, and pulls it in.")
    s["stations"] = copy.deepcopy(square)
    s["alignment"] = alignment((-2.4, 2.2, -2.4))
    s["alignment"]["tilt_deg"] = 6.0
    s["alignment"]["tilt_axis_deg"] = 30.0
    s["source"] = {"origin": "openhouse", "held": True, "settled": True, "room": "room-0004"}
    s["worn"] = [TRACKER, CONTROLLER]
    s["imu"] = copy.deepcopy(imu)
    out.append(s)

    # Each station lights one side of the room (60 deg cones).
    s = base("stations_minutes_apart", "Two stations in opposite corners, each lighting one side of the room: station "
             "1 seen from many head cells, station 2 about two minutes later from few.")
    a1, a2 = (-1.5, 1.0), (1.5, -1.0)
    s["stations"] = [station(1, S1, (a1[0], 1.6, a1[1]), 1), station(2, S2, (a2[0], 1.6, a2[1]), 2)]
    s["noise"] = {"station_fov_deg": 60}
    s["head"] = {"center_m": list(a1), "radius_m": 0.15, "spin_dps": 0, "look_deg": 0.001, "look_period_s": 6}
    u = unit((a1[0], 0.0, a1[1]), (S1[0], 0.0, S1[2]))
    near = [round(a1[0] + u[0], 3), round(a1[1] + u[2], 3)]
    s["path"] = [{"kind": "walk", "to_center_m": c, "speed_mps": 0.1} for c in (near, list(a1)) * 3]
    s["path"] += [{"kind": "walk", "to_center_m": list(a2), "speed_mps": 1.0},
                  {"kind": "turn", "turn_deg": 130, "rate_dps": 30},
                  {"kind": "turn", "turn_deg": 100, "rate_dps": 1.5},
                  {"kind": "turn", "turn_deg": -100, "rate_dps": 1.5},
                  {"kind": "still", "duration_s": 200}]
    out.append(s)

    return out


def documents(rigs_dir):
    """(name, scenario document) for each scenario and rig; name is <scenario>.<rig>."""
    out = []
    for s in scenarios():
        for rig in RIGS:
            doc = copy.deepcopy(s)
            doc["name"] = "%s.%s" % (s["name"], rig)
            doc["rig"] = os.path.join(rigs_dir, rig + ".json")
            out.append((doc["name"], doc))
    return out
