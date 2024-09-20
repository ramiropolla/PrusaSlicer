// openscad --export-format binstl -o crenellation.stl crenellation.scad

// Dimensions
cuboid_length = 60;
cuboid_width = 10;
cuboid_height = 10;
hole_radius = 4;
hole_height = cuboid_height + 2;
num_holes = 4; // Total number of holes evenly distributed along the cuboid's length

$fn = 100; // Set high fragment number for smoother cylinders

// Create the main cuboid
difference() {
    cube([cuboid_length, cuboid_width, cuboid_height], center = true);

    // Calculate spacing for holes
    hole_spacing = cuboid_length / (num_holes + 1);

    // Create cylinder-shaped holes
    for (i = [1:num_holes]) {
        x_position = -cuboid_length / 2 + i * hole_spacing;
        translate([x_position, 0, 0])
            rotate([90, 0, 0])
                cylinder(h = hole_height, r = hole_radius, center = true);
    }
}
