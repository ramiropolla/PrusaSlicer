all: tests

# The test names are defined by <stl>-<printer>-<filament>-<config override 1>[-<config override 2>].
#
# First, the printer and filament options are loaded, then the default
# config.ini is loaded, and finally <config override 1>.ini is loaded,
# overriding the options from the default configuration files.
# An optional second <config override 2>.ini can be loaded as well.
#
# The output gcode is generated **IN THE SOURCE DIRECTORY**, overwriting the
# reference files. This can be changed later if found to be a problem.

TESTS += cube-a150dual-dualpeek-base
TESTS += benchy-a150dual-dualpeek-base
TESTS += crenellation-a150dual-dualpeek-nosupport
TESTS += cube-a150dual-peekcff-cff
TESTS += benchy-a150dual-peekcff-cff
TESTS += crenellation-a150dual-peekcff-cff-nosupport
TESTS += 40x40x05-a150dual-peekcff-cff_infill
TESTS += wedge-a150dual-peekcff-cff-nosupport

.PHONY: tests
tests: $(TESTS)

TESTFLAGS += --gcode-annotations
TESTFLAGS += --gcode-deterministic

$(TESTS): CONFIGS += --load config/printer_$(word 2, $(subst -, ,$@)).ini
$(TESTS): CONFIGS += --load config/filament_$(word 3, $(subst -, ,$@)).ini
$(TESTS): CONFIGS += --load config/config.ini
$(TESTS): CONFIGS += --load config/$(word 4, $(subst -, ,$@)).ini
$(TESTS): CONFIGS += $(if $(word 5, $(subst -, ,$@)),--load config/$(word 5, $(subst -, ,$@)).ini,)
$(TESTS):
	$(PRUSASLICER) $(CONFIGS) $(TESTFLAGS) --export-gcode --output gcode/$@.gcode stl/$(word 1, $(subst -, ,$@)).stl
