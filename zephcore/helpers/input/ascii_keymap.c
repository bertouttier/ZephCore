/*
 * SPDX-License-Identifier: MIT
 *
 * Keyboard matrix to ZephCore key codes (zephcore,ascii-keymap).
 *
 * Listens to the row-column events of its parent keyboard matrix driver and
 * reports, under its own device, ZephCore's ASCII codes for printable keys
 * (zephcore_input_ascii.h) and INPUT_KEY_* codes for the rest. Zephyr's
 * input-keymap would report a letter as INPUT_KEY_A..Z, which the UIs read
 * as shortcuts and which carry no Shift state; this keeps both apart.
 */

#define DT_DRV_COMPAT zephcore_ascii_keymap

#include <zephyr/device.h>
#include <zephyr/dt-bindings/input/keymap.h>
#include <zephyr/input/input.h>
#include <zephyr/input/input_keymap.h>
#include <zephyr/logging/log.h>

#include "zephcore_input_ascii.h"

LOG_MODULE_REGISTER(ascii_keymap, CONFIG_ZEPHCORE_BOARD_LOG_LEVEL);

struct ascii_keymap_config {
	const struct device *input_dev;
	const uint16_t *codes;
	const uint16_t *shift_codes;
	uint16_t *pressed_codes;
	uint8_t row_size;
	uint8_t col_size;
};

struct ascii_keymap_data {
	uint16_t row;
	uint16_t col;
	bool pressed;
	uint8_t shift_held;
};

static bool is_shift(uint16_t code)
{
	return code == INPUT_KEY_LEFTSHIFT || code == INPUT_KEY_RIGHTSHIFT;
}

static uint16_t shifted(const struct ascii_keymap_config *cfg, uint32_t offset, uint16_t code)
{
	if (cfg->shift_codes[offset] != 0) {
		return cfg->shift_codes[offset];
	}
	if (code >= ZEPHCORE_INPUT_ASCII_BASE + 'a' && code <= ZEPHCORE_INPUT_ASCII_BASE + 'z') {
		return code - ('a' - 'A');
	}
	return code;
}

static void ascii_keymap_cb(struct input_event *evt, void *user_data)
{
	const struct device *dev = user_data;
	const struct ascii_keymap_config *cfg = dev->config;
	struct ascii_keymap_data *data = dev->data;
	uint32_t offset;
	uint16_t code;

	switch (evt->code) {
	case INPUT_ABS_X:
		data->col = evt->value;
		break;
	case INPUT_ABS_Y:
		data->row = evt->value;
		break;
	case INPUT_BTN_TOUCH:
		data->pressed = evt->value;
		break;
	}

	if (!evt->sync) {
		return;
	}

	if (data->row >= cfg->row_size || data->col >= cfg->col_size) {
		LOG_WRN("key out of range: row %u col %u", data->row, data->col);
		return;
	}

	offset = data->row * cfg->col_size + data->col;
	code = cfg->codes[offset];
	if (code == 0) {
		return;
	}

	if (is_shift(code)) {
		if (data->pressed) {
			data->shift_held++;
		} else if (data->shift_held > 0) {
			data->shift_held--;
		}
		input_report_key(dev, code, data->pressed, true, K_FOREVER);
		return;
	}

	if (!data->pressed) {
		/* Release what the press reported, whatever Shift does now */
		code = cfg->pressed_codes[offset];
		cfg->pressed_codes[offset] = 0;
		if (code != 0 && !ZEPHCORE_INPUT_IS_ASCII(code)) {
			input_report_key(dev, code, 0, true, K_FOREVER);
		}
		return;
	}

	if (data->shift_held > 0) {
		code = shifted(cfg, offset, code);
	}
	cfg->pressed_codes[offset] = code;

	if (ZEPHCORE_INPUT_IS_ASCII(code)) {
		input_report_key(dev, code, 1, false, K_FOREVER);
		input_report_key(dev, code, 0, true, K_FOREVER);
	} else {
		input_report_key(dev, code, 1, true, K_FOREVER);
	}
}

static int ascii_keymap_init(const struct device *dev)
{
	const struct ascii_keymap_config *cfg = dev->config;

	if (!device_is_ready(cfg->input_dev)) {
		LOG_ERR("keyboard matrix %s not ready", cfg->input_dev->name);
		return -ENODEV;
	}
	return 0;
}

#define ASCII_KEYMAP_OFFSET(entry, col_size) (MATRIX_ROW(entry) * (col_size) + MATRIX_COL(entry))

#define ASCII_KEYMAP_ENTRY(node_id, prop, idx)                                                     \
	[ASCII_KEYMAP_OFFSET(DT_PROP_BY_IDX(node_id, prop, idx), DT_PROP(node_id, col_size))] =    \
		MATRIX_CODE(DT_PROP_BY_IDX(node_id, prop, idx)),

#define ASCII_KEYMAP_VALIDATE(node_id, prop, idx)                                                  \
	BUILD_ASSERT(MATRIX_ROW(DT_PROP_BY_IDX(node_id, prop, idx)) < DT_PROP(node_id, row_size),  \
		     "keymap row out of range");                                                   \
	BUILD_ASSERT(MATRIX_COL(DT_PROP_BY_IDX(node_id, prop, idx)) < DT_PROP(node_id, col_size),  \
		     "keymap column out of range");

/* shift-keymap is optional */
#define ASCII_KEYMAP_FOREACH_SHIFT(inst, fn)                                                       \
	COND_CODE_1(DT_INST_NODE_HAS_PROP(inst, shift_keymap),                                     \
		    (DT_INST_FOREACH_PROP_ELEM(inst, shift_keymap, fn)), ())

#define ASCII_KEYMAP_SIZE(inst) (DT_INST_PROP(inst, row_size) * DT_INST_PROP(inst, col_size))

#define ASCII_KEYMAP_DEFINE(inst)                                                                  \
	DT_INST_FOREACH_PROP_ELEM(inst, keymap, ASCII_KEYMAP_VALIDATE)                             \
	ASCII_KEYMAP_FOREACH_SHIFT(inst, ASCII_KEYMAP_VALIDATE)                                    \
	static const uint16_t ascii_keymap_codes_##inst[ASCII_KEYMAP_SIZE(inst)] = {               \
		DT_INST_FOREACH_PROP_ELEM(inst, keymap, ASCII_KEYMAP_ENTRY)};                      \
	static const uint16_t ascii_keymap_shift_##inst[ASCII_KEYMAP_SIZE(inst)] = {               \
		ASCII_KEYMAP_FOREACH_SHIFT(inst, ASCII_KEYMAP_ENTRY)};                             \
	static uint16_t ascii_keymap_pressed_##inst[ASCII_KEYMAP_SIZE(inst)];                      \
	static const struct ascii_keymap_config ascii_keymap_config_##inst = {                     \
		.input_dev = DEVICE_DT_GET(DT_INST_PARENT(inst)),                                  \
		.codes = ascii_keymap_codes_##inst,                                                \
		.shift_codes = ascii_keymap_shift_##inst,                                          \
		.pressed_codes = ascii_keymap_pressed_##inst,                                      \
		.row_size = DT_INST_PROP(inst, row_size),                                          \
		.col_size = DT_INST_PROP(inst, col_size),                                          \
	};                                                                                         \
	static struct ascii_keymap_data ascii_keymap_data_##inst;                                  \
	INPUT_CALLBACK_DEFINE_NAMED(DEVICE_DT_GET(DT_INST_PARENT(inst)), ascii_keymap_cb,          \
				    (void *)DEVICE_DT_INST_GET(inst), ascii_keymap_cb_##inst);     \
	DEVICE_DT_INST_DEFINE(inst, ascii_keymap_init, NULL, &ascii_keymap_data_##inst,            \
			      &ascii_keymap_config_##inst, POST_KERNEL,                            \
			      CONFIG_INPUT_INIT_PRIORITY, NULL);

DT_INST_FOREACH_STATUS_OKAY(ASCII_KEYMAP_DEFINE)
