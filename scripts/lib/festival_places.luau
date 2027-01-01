-- Places on the map where band gear stands. x, y, z is where you are put,
-- lx, ly what you look at. Which of them are good stages is for the tour to find out.
-- stage: the good ones, as they were chosen and measured on the tour: the place, the height of the floor and the way the band looks.
-- closed: not used (a restricted zone in the game); it keeps its line, for the others are saved by number.
-- kit: the drum kit that stands there in the map. shift: the middle of the stage, metres to the right of where you stood. big: room for sparks.
-- dance: the game offers "Dance" there all the time, at the bottom right; nothing we know of takes it away.
-- cameras: another place for some of them, as in SHOTS (r, f, height, what it looks at, drift).
return {
    { name = "Key Lento, west side", stage = "-3307.43 -6568.67 2.46 0.0728 -0.9973", x = -3308.6, y = -6572.5, z = 2.5, lx = -3307.3, ly = -6566.6, kit = { -3307.34, -6566.62, 2.46 }, dance = true, cameras = { left = { -2.0, 2.6, 1.15, 0.1, 0.0, 0.95, 0.06 }, right = { 2.0, 2.6, 1.15, -0.1, 0.0, 0.95, 0.06 } } }, -- from the usual places at the sides, the front posts of the roof hide you
    { name = "Key Lento, by the Marina Club", stage = "-2537.08 -5720.67 2.15 -0.0852 0.9964", x = -2535.6, y = -5716.2, z = 2.1, lx = -2537.0, ly = -5722.0, kit = { -2536.99, -5722.04, 2.12 }, no_cameras = "high", apart = 0.85, cameras = { crowd = { 0.0, -1.30, 1.85, 0.0, 5.0, -0.07, 0.02 }, left = { -2.2, 2.8, 1.15, 0.1, 0.0, 0.95, 0.06 }, right = { 2.2, 2.8, 1.15, -0.1, 0.0, 0.95, 0.06 } } }, -- an awning is in the way of that camera; the front legs of the tent stand where you two usually do; under the tent, between you two, the crowd is seen without its roof; from the sides, a table and a post are in front of the usual places
    { name = "Downtown amphitheater", stage = "-239.80 -234.82 3.24 -0.2324 0.9726", x = -243.6, y = -226.4, z = 14.1, lx = -239.9, ly = -234.6, shift = 0, big = true },
    { name = "South Beach", x = 1947.1, y = 656.5, z = 6.7, lx = 1938.3, ly = 658.2 },
    { name = "Virginia Key", stage = "407.62 -1934.80 3.26 -0.9758 -0.2187", x = 403.5, y = -1936.3, z = 3.3, lx = 409.1, ly = -1934.2, kit = { 409.11, -1934.19, 3.26 } },
    { name = "Downtown, north part", x = -554.5, y = -66.5, z = 2.2, lx = -548.5, ly = -66.5 },
    { name = "North Beach", stage = "405.78 4411.38 3.19 0.8820 0.4712", x = 412.3, y = 4411.7, z = 3.2, lx = 406.5, ly = 4410.2, kit = { 406.53, 4410.21, 3.19 } },
    { name = "North side", stage = "-152.22 3013.88 3.38 0.4086 0.9127", x = -144.3, y = 3026.0, z = 3.4, lx = -147.4, ly = 3017.5, shift = -1, big = true },
    { name = "North coast", x = -119.6, y = 3456.1, z = 3.1, lx = -114.1, ly = 3463.3 },
    { name = "Downtown arena", x = -900.6, y = -854.9, z = 22.3, lx = -903.8, ly = -863.4 },
    { name = "Port", x = 276.1, y = -271.6, z = 34.0, lx = 270.3, ly = -270.1 },
    { name = "The marsh, south", stage = "-5129.85 -3548.04 3.80 0.9507 0.3101", x = -5125.8, y = -3548.6, z = 3.8, lx = -5131.7, ly = -3547.8, kit = { -5131.70, -3547.79, 3.80 }, no_cameras = "left right high", cameras = { wide = { -0.5, 4.2, 1.4, 0.4, 0.0, 0.75, 0.05 } } }, -- a low roof: the usual wide view looks onto its beams, with a post in the middle; posts and bar stools stand at the sides
    { name = "Far west coast", x = -7989.5, y = -521.6, z = 2.7, lx = -7989.3, ly = -530.6 },
    { name = "Lowlands, east", closed = true, x = -2032.1, y = 3919.8, z = 25.4, lx = -2035.6, ly = 3924.7, kit = { -2035.58, 3924.65, 25.37 } },
    { name = "Lowlands, middle", stage = "-3884.11 4981.01 17.49 0.0256 -0.9997", x = -3882.1, y = 4972.9, z = 24.5, lx = -3880.4, ly = 4981.7, shift = -2, big = true, dance = true },
    { name = "Far north, the biggest", x = -4354.1, y = 5542.0, z = 123.9, lx = -4351.9, ly = 5536.4 },
}
