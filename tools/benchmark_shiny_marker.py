"""Run both MaaFW rare-marker guards against screenshots without game input.

Developer dependencies: MaaFw 5.13.0, OpenCV and numpy. The positive
screenshots live in ../database. Controls include each screenshot with only its
marker inpainted, plus other real scenes from the same dataset.

Optionally pass --colorful-fixtures for the Bilibili WebP crops. Those crops
are placed on a battle frame to exercise the same 720p recognition regions.
"""
import argparse
import json
import os
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
NODES = ("FlowerSeedBattleShinyMarker", "BattleHostingShinyMarker")
# Expected marker rectangles in the default 720p controller coordinate space.
POSITIVES = {
    "diff_color.png": (894, 287, 36, 29),
    "diff_color2.png": (910, 280, 32, 26),
    "Snipaste_2026-09-30_23-31-56.png": (861, 131, 32, 26),
    "Snipaste_2026-11-06_20-39-17.png": (817, 274, 32, 26),
}
NEGATIVES = (
    "capcture.png", "challenge.png", "flower_battle_end.png",
    "Snipaste_2026-11-06_20-22-46.png", "Snipaste_2026-11-06_20-23-47.png",
)
COLORFUL_FIXTURES = {
    # Bilibili BV1KZYN6yEBi at 00:27, before any ball is thrown.
    "flower-battle-head.webp": ("BattleColorfulMarker", (805, 264), (22, 23)),
    "flower-battle-banner.webp": ("BattleColorfulMarker", (963, 87), (21, 18)),
    # Bilibili BV1BWyXzkEJr at 00:35 and BV1UoW46HEFM at 00:21, in the field.
    "blackwhite-wild.webp": ("BattleBlackWhiteColorfulMarker", (830, 240), (29, 23)),
    "blackwhite-wild-second.webp": ("BattleBlackWhiteColorfulMarker", (830, 240), (26, 22)),
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dataset-root", type=Path, default=ROOT.parent / "database")
    parser.add_argument("--resource-root", type=Path, default=ROOT / "assets/resource")
    parser.add_argument("--binary-path", type=Path, default=ROOT / "install/maafw")
    parser.add_argument("--output", type=Path, default=ROOT / "debug/shiny_benchmark/results.json")
    parser.add_argument("--colorful-fixtures", type=Path)
    args = parser.parse_args()
    binary = args.binary_path.resolve()
    os.environ["MAAFW_BINARY_PATH"] = str(binary)
    dll_directory = os.add_dll_directory(str(binary)) if os.name == "nt" else None

    import cv2
    import numpy as np
    from maa.controller import CustomController
    from maa.custom_action import CustomAction
    from maa.resource import Resource
    from maa.tasker import Tasker

    output = args.output.resolve()
    output.parent.mkdir(parents=True, exist_ok=True)
    cases = []
    for name, box in POSITIVES.items():
        image = cv2.imread(str(args.dataset_root / name))
        if image is None:
            raise FileNotFoundError(args.dataset_root / name)
        cases.append((name, image, box, "BattleShinyVariantMarker"))
        # Erase the icon before the controller scales the image, retaining the
        # rest of the real scene (including UI icons) as a false-positive check.
        height, width = image.shape[:2]
        scale_x = width / round(width * 720 / height)
        scale_y = height / 720
        x, y, w, h = box
        mask = np.zeros((height, width), dtype=np.uint8)
        left, top = int((x - 3) * scale_x), int((y - 3) * scale_y)
        right, bottom = int(np.ceil((x + w + 3) * scale_x)), int(np.ceil((y + h + 3) * scale_y))
        mask[top:bottom, left:right] = 255
        erased = cv2.inpaint(image, mask, 5, cv2.INPAINT_TELEA)
        cases.append((name + ":marker_removed", erased, None, None))
    for name in NEGATIVES:
        image = cv2.imread(str(args.dataset_root / name))
        if image is None:
            raise FileNotFoundError(args.dataset_root / name)
        cases.append((name, image, None, None))
    if args.colorful_fixtures:
        background = cv2.imread(str(args.dataset_root / "challenge.png"))
        height, width = background.shape[:2]
        background = cv2.resize(background, (round(width * 720 / height), 720))
        for name, (kind, (left, top), (x, y)) in COLORFUL_FIXTURES.items():
            path = args.colorful_fixtures / name
            patch = cv2.imread(str(path))
            if patch is None:
                raise FileNotFoundError(path)
            height, width = patch.shape[:2]
            frame = background.copy()
            frame[top:top + height, left:left + width] = patch
            cases.append((name, frame, (left + x, top + y, 0, 0), kind))

    class ScreenshotController(CustomController):
        frame = cases[0][1]

        def connect(self): return True
        def request_uuid(self): return "offline-shiny-benchmark"
        def screencap(self): return self.frame.copy()
        def start_app(self, *args): return False
        def stop_app(self, *args): return False
        def click(self, *args): return False
        def swipe(self, *args): return False
        def touch_down(self, *args): return False
        def touch_move(self, *args): return False
        def touch_up(self, *args): return False
        def click_key(self, *args): return False
        def input_text(self, *args): return False
        def key_down(self, *args): return False
        def key_up(self, *args): return False

    results, failures = [], []

    class Probe(CustomAction):
        def run(self, context, argv):
            # ctypes callbacks do not propagate exceptions to the caller.
            try:
                for name, raw, expected_box, expected_kind in cases:
                    controller.frame = raw
                    assert controller.post_screencap().wait().succeeded
                    frame = controller.cached_image
                    for node in NODES:
                        result = context.run_recognition(node, frame)
                        assert result is not None, (name, node)
                        box = list(result.box) if result.box else None
                        matches = result.raw_detail
                        selected = next((match for match in matches if match["box"] is not None), None)
                        kind = selected["name"] if selected else None
                        score = selected["detail"]["best"]["score"] if selected else None
                        passed = result.hit == (expected_box is not None)
                        passed = passed and kind == expected_kind
                        if expected_box is not None and box:
                            x, y, w, h = expected_box
                            passed = passed and abs(box[0] + box[2]/2 - x - w/2) <= 4
                            passed = passed and abs(box[1] + box[3]/2 - y - h/2) <= 4
                        row = {"case": name, "node": node, "hit": result.hit, "kind": kind, "score": score,
                               "box": box, "scaled_size": [frame.shape[1], frame.shape[0]],
                               "passed": passed, "detail": result.raw_detail}
                        results.append(row)
                        if not passed:
                            failures.append(f"{name} / {node}: unexpected hit or position")
                        print(json.dumps({k: v for k, v in row.items() if k != "detail"}), flush=True)
            except Exception as exc:
                failures.append(repr(exc))
                return False
            return True

    Tasker.set_log_dir(output.parent / "logs")
    controller = ScreenshotController()
    assert controller.post_connection().wait().succeeded
    resource = Resource()
    assert resource.post_bundle(args.resource_root.resolve()).wait().succeeded
    assert resource.register_custom_action("offline_shiny_probe", Probe())
    assert resource.override_pipeline({"OfflineShinyProbe": {
        "recognition": "DirectHit", "action": "Custom", "custom_action": "offline_shiny_probe",
        "pre_delay": 0, "post_delay": 0,
    }})
    tasker = Tasker()
    assert tasker.bind(resource, controller)
    assert tasker.post_task("OfflineShinyProbe").wait().succeeded, failures
    if len(results) != len(cases) * len(NODES):
        failures.append("Not all cases were evaluated")
    report = {"resource_root": str(args.resource_root.resolve()), "binary_path": str(binary),
              "results": results, "failures": failures}
    output.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    if failures:
        raise SystemExit("\n".join(failures))
    positives = sum(expected_box is not None for _, _, expected_box, _ in cases)
    print(f"Passed: {positives * len(NODES)} positive and "
          f"{(len(cases) - positives) * len(NODES)} negative checks; {output}")


if __name__ == "__main__":
    main()
