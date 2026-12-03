"""Extract the 720p shiny marker and generate masked size variants.

The floating marker has different sizes across battle screenshots. Resize its foreground
and mask separately so interpolated green edges cannot enter template matching.
"""
from pathlib import Path

import cv2


ROOT = Path(__file__).resolve().parents[1]


def main():
    source = cv2.imread(str(ROOT.parent / "database" / "diff_color.png"))
    if source is None:
        raise FileNotFoundError("database/diff_color.png")
    height, width = source.shape[:2]
    image = cv2.resize(source, (round(width * 720 / height), 720),
                       interpolation=cv2.INTER_AREA)
    template = image[287:316, 894:930].copy()
    hsv = cv2.cvtColor(template, cv2.COLOR_BGR2HSV)
    template[hsv[:, :, 2] < 180] = (0, 255, 0)
    mask = cv2.inRange(template, (0, 255, 0), (0, 255, 0))
    foreground = cv2.bitwise_not(mask)
    for width in (30, 32, 34, 36):
        if width == 36:
            variant = template
            name = "battle_shiny_marker.png"
        else:
            size = (width, round(width * template.shape[0] / template.shape[1]))
            variant = cv2.resize(template, size, interpolation=cv2.INTER_AREA)
            scaled_mask = cv2.resize(foreground, size, interpolation=cv2.INTER_AREA)
            variant[scaled_mask != 255] = (0, 255, 0)
            name = f"battle_shiny_marker_{width}.png"
        destination = ROOT / "assets/resource/image" / name
        if not cv2.imwrite(str(destination), variant):
            raise RuntimeError(f"Unable to write {destination}")
        print(destination)


if __name__ == "__main__":
    main()
