"""Draws the highway's road once, big and with soft edges: scripts/festival/road.png. White, so the script can tint it.
Its shape has to match draw_highway in festival.luau (depth 3.2; from 0.50 to 0.93 of the screen's height, strike line at 0.88)."""
import os
import numpy as np
from PIL import Image
W, H, S = 1024, 704, 4                    # S: finer grid, for the soft edges
far = 1 / 4.2; near = far + (1 - far) * (.93 - .50) / (.88 - .50)
y = (np.arange(H * S) + .5) / (H * S); half = (far + (near - far) * y) / near * (W / 2 - 2)
x = np.abs((np.arange(W * S) + .5) / S - W / 2)
cover = np.clip((half[:, None] - x[None]) / 1.6 + .5, 0, 1).astype(np.float32)       # a rim 1.6 pixels soft
a = cover * (.30 + .50 * y)[:, None] * (1 + .12 * (x[None] / half[:, None]).clip(0, 1) ** 4)
a = a.reshape(H, S, W, S).mean((1, 3)).clip(0, 1)
im = np.full((H, W, 4), 255, np.uint8); im[..., 3] = (a * 255 + .5).astype(np.uint8)
Image.fromarray(im).save(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scripts', 'festival', 'road.png'), optimize=True)
