#!/usr/bin/env python3
# Adds OV8856/OV48B sensor properties and helpers to a libcamera tree (cwd).
from pathlib import Path

PROPS = '''		{ "ov48b", {
			.unitCellSize = { 800, 800 },
			.testPatternModes = {
				{ controls::draft::TestPatternModeOff, 0 },
				{ controls::draft::TestPatternModeColorBars, 1 },
			},
			.sensorDelays = {
				.exposureDelay = 2,
				.gainDelay = 2,
				.vblankDelay = 2,
				.hblankDelay = 2
			},
		} },
		{ "ov8856", {
			.unitCellSize = { 1120, 1120 },
			.testPatternModes = {
				{ controls::draft::TestPatternModeOff, 0 },
				{ controls::draft::TestPatternModeColorBars, 1 },
			},
			.sensorDelays = {
				.exposureDelay = 2,
				.gainDelay = 2,
				.vblankDelay = 2,
				.hblankDelay = 2
			},
		} },
'''

HELPERS = '''class CameraSensorHelperOv48b : public CameraSensorHelper
{
public:
	CameraSensorHelperOv48b()
	{
		gain_ = AnalogueGainLinear{ 1, 0, 0, 256 };
	}
};
REGISTER_CAMERA_SENSOR_HELPER("ov48b", CameraSensorHelperOv48b)

class CameraSensorHelperOv8856 : public CameraSensorHelper
{
public:
	CameraSensorHelperOv8856()
	{
		gain_ = AnalogueGainLinear{ 1, 0, 0, 128 };
	}
};
REGISTER_CAMERA_SENSOR_HELPER("ov8856", CameraSensorHelperOv8856)

'''


def insert(path, anchor, text):
    p = Path(path)
    s = p.read_text()
    assert s.count(anchor) == 1, path
    p.write_text(s.replace(anchor, text + anchor))


insert('src/libcamera/sensor/camera_sensor_properties.cpp',
       '\t\t{ "ov8858", {\n', PROPS)
insert('src/ipa/libipa/camera_sensor_helper.cpp',
       'class CameraSensorHelperOv8858 : public CameraSensorHelper\n', HELPERS)
