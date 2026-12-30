#!/usr/bin/env python3
"""
StrataEngine Video-to-BVH Mocap Extractor (Apache 2.0 / MIT Stack)
Uses Google MediaPipe Pose 3D World Landmarks + OpenCV to convert any .mp4/.mov/.avi/.webm
video into a clean 22-bone StrataHumanoid BVH animation file ready for StrataRetargeter.

Usage:
    python video_to_bvh.py <input_video> <output_bvh> [--fps 30]
"""

import argparse
import math
import sys
import urllib.request
from pathlib import Path

try:
    import cv2
    import numpy as np
    import mediapipe as mp
except ImportError as exc:
    sys.stderr.write(
        f"[StrataVideoMocap] Missing dependency: {exc}\n"
        "Install once with: pip install mediapipe opencv-python numpy\n"
    )
    sys.exit(2)


def normalize(v):
    n = np.linalg.norm(v)
    return v / n if n > 1e-6 else np.array([0.0, 1.0, 0.0], dtype=np.float64)


def rot_between(a, b):
    """Return 3x3 rotation matrix rotating unit vector a onto unit vector b."""
    a = normalize(a)
    b = normalize(b)
    v = np.cross(a, b)
    c = float(np.clip(np.dot(a, b), -1.0, 1.0))
    s = np.linalg.norm(v)
    if s < 1e-6:
        if c > 0.0:
            return np.eye(3, dtype=np.float64)
        ortho = np.array([1.0, 0.0, 0.0]) if abs(a[0]) < 0.9 else np.array([0.0, 0.0, 1.0])
        axis = normalize(np.cross(a, ortho))
        K = np.array([[0, -axis[2], axis[1]], [axis[2], 0, -axis[0]], [-axis[1], axis[0], 0]])
        return np.eye(3) + 2.0 * (K @ K)
    K = np.array([[0, -v[2], v[1]], [v[2], 0, -v[0]], [-v[1], v[0], 0]])
    return np.eye(3) + K + (K @ K) * ((1.0 - c) / (s * s))


def mat_to_euler_zxy_deg(R):
    """Convert 3x3 rotation matrix to ZXY Euler angles in degrees (standard BVH)."""
    sx = float(np.clip(R[2, 1], -1.0, 1.0))
    x = math.asin(sx)
    if abs(sx) < 0.9995:
        y = math.atan2(-R[2, 0], R[2, 2])
        z = math.atan2(-R[0, 1], R[1, 1])
    else:
        y = 0.0
        z = math.atan2(R[1, 0], R[0, 0])
    return math.degrees(z), math.degrees(x), math.degrees(y)


# Canonical 15-bone StrataHumanoid BVH hierarchy matching StrataRetargeter
BONES = [
    ("Hips",          -1, ( 0.00,  0.92, 0.00), ( 0.0,  1.0, 0.0)),
    ("Spine",          0, ( 0.00,  0.18, 0.00), ( 0.0,  1.0, 0.0)),
    ("Chest",          1, ( 0.00,  0.22, 0.00), ( 0.0,  1.0, 0.0)),
    ("Neck",           2, ( 0.00,  0.18, 0.00), ( 0.0,  1.0, 0.0)),
    ("Head",           3, ( 0.00,  0.14, 0.00), ( 0.0,  1.0, 0.0)),
    ("LeftUpperArm",   2, ( 0.18,  0.14, 0.00), ( 1.0,  0.0, 0.0)),
    ("LeftLowerArm",   5, ( 0.28,  0.00, 0.00), ( 1.0,  0.0, 0.0)),
    ("LeftHand",       6, ( 0.25,  0.00, 0.00), ( 1.0,  0.0, 0.0)),
    ("RightUpperArm",  2, (-0.18,  0.14, 0.00), (-1.0,  0.0, 0.0)),
    ("RightLowerArm",  8, (-0.28,  0.00, 0.00), (-1.0,  0.0, 0.0)),
    ("RightHand",      9, (-0.25,  0.00, 0.00), (-1.0,  0.0, 0.0)),
    ("LeftUpperLeg",   0, ( 0.10, -0.04, 0.00), ( 0.0, -1.0, 0.0)),
    ("LeftLowerLeg",  11, ( 0.00, -0.42, 0.00), ( 0.0, -1.0, 0.0)),
    ("LeftFoot",      12, ( 0.00, -0.42, 0.00), ( 0.0,  0.0, 1.0)),
    ("RightUpperLeg",  0, (-0.10, -0.04, 0.00), ( 0.0, -1.0, 0.0)),
    ("RightLowerLeg", 14, ( 0.00, -0.42, 0.00), ( 0.0, -1.0, 0.0)),
    ("RightFoot",     15, ( 0.00, -0.42, 0.00), ( 0.0,  0.0, 1.0)),
]


def write_hierarchy(f):
    children = {i: [] for i in range(len(BONES))}
    for i, (_, p, _, _) in enumerate(BONES):
        if p >= 0:
            children[p].append(i)

    def emit(idx, indent):
        name, p, off, _ = BONES[idx]
        pad = "  " * indent
        tag = "ROOT" if p < 0 else "JOINT"
        f.write(f"{pad}{tag} {name}\n{pad}{{\n")
        f.write(f"{pad}  OFFSET {off[0]:.4f} {off[1]:.4f} {off[2]:.4f}\n")
        if p < 0:
            f.write(f"{pad}  CHANNELS 6 Xposition Yposition Zposition Zrotation Xrotation Yrotation\n")
        else:
            f.write(f"{pad}  CHANNELS 3 Zrotation Xrotation Yrotation\n")
        if children[idx]:
            for c in children[idx]:
                emit(c, indent + 1)
        else:
            f.write(f"{pad}  End Site\n{pad}  {{\n{pad}    OFFSET 0.0000 0.0500 0.0000\n{pad}  }}\n")
        f.write(f"{pad}}}\n")

    f.write("HIERARCHY\n")
    emit(0, 0)


MODEL_URL = (
    "https://storage.googleapis.com/mediapipe-models/"
    "pose_landmarker/pose_landmarker_full/float16/latest/pose_landmarker_full.task"
)


def ensure_pose_model() -> Path:
    model_dir = Path(__file__).resolve().parent / "models"
    model_dir.mkdir(parents=True, exist_ok=True)
    model_path = model_dir / "pose_landmarker_full.task"
    if not model_path.exists() or model_path.stat().st_size < 100_000:
        print(f"[StrataVideoMocap] Downloading MediaPipe PoseLandmarker model -> {model_path}")
        urllib.request.urlretrieve(MODEL_URL, str(model_path))
    return model_path


def extract_video_to_bvh(video_path: Path, out_bvh: Path, target_fps: float):
    cap = cv2.VideoCapture(str(video_path))
    if not cap.isOpened():
        raise RuntimeError(f"Could not open video: {video_path}")

    src_fps = cap.get(cv2.CAP_PROP_FPS) or 30.0
    frame_step = max(1, int(round(src_fps / max(10.0, target_fps))))
    eff_fps = src_fps / frame_step

    use_tasks = hasattr(mp, "tasks") and not hasattr(mp, "solutions")
    landmarker = None
    pose = None
    if use_tasks:
        from mediapipe.tasks import python as mp_python
        from mediapipe.tasks.python import vision as mp_vision
        model_path = ensure_pose_model()
        opts = mp_vision.PoseLandmarkerOptions(
            base_options=mp_python.BaseOptions(model_asset_path=str(model_path)),
            running_mode=mp_vision.RunningMode.VIDEO,
            num_poses=1,
            min_pose_detection_confidence=0.5,
            min_pose_presence_confidence=0.5,
            min_tracking_confidence=0.5,
        )
        landmarker = mp_vision.PoseLandmarker.create_from_options(opts)
    else:
        pose = mp.solutions.pose.Pose(
            static_image_mode=False,
            model_complexity=1,
            smooth_landmarks=True,
            min_detection_confidence=0.5,
            min_tracking_confidence=0.5,
        )

    motion_rows = []
    frame_idx = 0
    last_ts_ms = -1
    while True:
        ok, frame = cap.read()
        if not ok:
            break
        if frame_idx % frame_step != 0:
            frame_idx += 1
            continue
        ts_ms = int(round((frame_idx / max(1.0, src_fps)) * 1000.0))
        if ts_ms <= last_ts_ms:
            ts_ms = last_ts_ms + 1
        last_ts_ms = ts_ms
        frame_idx += 1

        rgb = cv2.cvtColor(frame, cv2.COLOR_BGR2RGB)
        if use_tasks:
            mp_img = mp.Image(image_format=mp.ImageFormat.SRGB, data=rgb)
            res = landmarker.detect_for_video(mp_img, ts_ms)
            if not res.pose_world_landmarks:
                continue
            lm = res.pose_world_landmarks[0]
        else:
            res = pose.process(rgb)
            if not res.pose_world_landmarks:
                continue
            lm = res.pose_world_landmarks.landmark
        # Convert MediaPipe (+X right, +Y down, +Z away) -> StrataEngine (+X right, +Y up, +Z forward)
        def pt(i):
            return np.array([lm[i].x, -lm[i].y, -lm[i].z], dtype=np.float64)

        l_hip, r_hip = pt(23), pt(24)
        l_sh,  r_sh  = pt(11), pt(12)
        l_elb, r_elb = pt(13), pt(14)
        l_wri, r_wri = pt(15), pt(16)
        l_kne, r_kne = pt(25), pt(26)
        l_ank, r_ank = pt(27), pt(28)
        l_toe, r_toe = pt(31), pt(32)
        nose         = pt(0)

        hips  = 0.5 * (l_hip + r_hip)
        chest = 0.5 * (l_sh + r_sh)
        spine = 0.5 * (hips + chest)
        neck  = chest + 0.18 * (nose - chest)

        # Compute desired world rotation per bone via rest-direction alignment
        dirs = {
            0:  chest - hips,
            1:  chest - spine,
            2:  neck - chest,
            3:  nose - neck,
            4:  nose - neck,
            5:  l_elb - l_sh,
            6:  l_wri - l_elb,
            7:  l_wri - l_elb,
            8:  r_elb - r_sh,
            9:  r_wri - r_elb,
            10: r_wri - r_elb,
            11: l_kne - l_hip,
            12: l_ank - l_kne,
            13: l_toe - l_ank,
            14: r_kne - r_hip,
            15: r_ank - r_kne,
            16: r_toe - r_ank,
        }

        world_R = {}
        row = [0.0, 0.92 + float(hips[1]), 0.0]
        for i, (_, parent, _, rest_dir) in enumerate(BONES):
            Rw = rot_between(np.array(rest_dir, dtype=np.float64), dirs[i])
            world_R[i] = Rw
            Rp = world_R[parent] if parent >= 0 else np.eye(3, dtype=np.float64)
            Rl = Rp.T @ Rw
            rz, rx, ry = mat_to_euler_zxy_deg(Rl)
            row.extend([rz, rx, ry])
        motion_rows.append(row)

    cap.release()
    if landmarker is not None:
        landmarker.close()
    if pose is not None:
        pose.close()

    if not motion_rows:
        raise RuntimeError("No human pose detected in video.")

    out_bvh.parent.mkdir(parents=True, exist_ok=True)
    with out_bvh.open("w", encoding="utf-8") as f:
        write_hierarchy(f)
        f.write("MOTION\n")
        f.write(f"Frames: {len(motion_rows)}\n")
        f.write(f"Frame Time: {1.0 / eff_fps:.6f}\n")
        for r in motion_rows:
            f.write(" ".join(f"{v:.4f}" for v in r) + "\n")

    print(f"[StrataVideoMocap] Exported {len(motion_rows)} frames ({eff_fps:.1f} fps) -> {out_bvh}")


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("video", type=Path)
    ap.add_argument("out_bvh", type=Path)
    ap.add_argument("--fps", type=float, default=30.0)
    args = ap.parse_args()
    extract_video_to_bvh(args.video, args.out_bvh, args.fps)
