"""Extract the interaction speech icon beside 命运，在此一掷 at 720p.

Keep the circular icon and mask its surroundings so the template works on both
the selected light row and the unselected dark rows over changing scenery.
"""
from pathlib import Path

import cv2
import numpy as np


ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT.parent / "database/Snipaste_2026-11-06_20-05-42.png"
DESTINATION = ROOT / "assets/resource/image/battle_touch_meteor_icon.png"


def main():
    source = cv2.imread(str(SOURCE))
    if source is None:
        raise FileNotFoundError(SOURCE)
    height, width = source.shape[:2]
    image = cv2.resize(source, (round(width * 720 / height), 720),
                       interpolation=cv2.INTER_AREA)
    template = image[366:393, 795:822].copy()
    y, x = np.ogrid[:27, :27]
    template[(x - 13) ** 2 + (y - 13) ** 2 > 12 ** 2] = (0, 255, 0)
    if not cv2.imwrite(str(DESTINATION), template):
        raise RuntimeError(f"Unable to write {DESTINATION}")
    print(DESTINATION)


if __name__ == "__main__":
    main()
