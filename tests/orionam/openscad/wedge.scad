// openscad --export-format binstl -o wedge.stl wedge.scad

length = 100;
width  = 10;
height = 10;

polyhedron(
    points = [
        [0,      0,     0],
        [length, 0,     0],
        [0,      width, 0],
        [0,      0,     height],
        [length, 0,     height],
        [0,      width, height]
    ],
    faces = [
        [0, 1, 2],
        [5, 4, 3],
        [0, 2, 5, 3],
        [0, 3, 4, 1],
        [2, 1, 4, 5],
    ]
);
