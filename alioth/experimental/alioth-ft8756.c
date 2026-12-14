// SPDX-License-Identifier: GPL-2.0-only
/*
 * Experimental Alioth FT8756 SPI driver.
 * Protocol reference: KirinNova/alioth-ack618, bf1fd2b56c59f3ce5f6f7c6e51f4d380eecbacd4
 * Derived from the FT8756 driver by FocalTech, Xiaomi and Nikroks.
 * Copyright (c) 2012-2019 FocalTech Systems, Ltd.
 * Copyright (c) 2020 XiaoMi, Inc.
 * Copyright (c) 2024 Nikroks <www.github.com/N1kroks>
 * No firmware download, bootloader commands, or unknown-ID override.
 */
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/input/mt.h>
#include <linux/input/touchscreen.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/regulator/consumer.h>
#include <linux/spi/spi.h>
#include <linux/unaligned.h>

#define FT_POINTS 10
#define FT_REPORT_LEN (2 + 6 * FT_POINTS)
#define FT_FRAME_LEN (FT_REPORT_LEN + 9)
#define FT_RETRIES 3

struct alioth_ft {
	struct spi_device *spi;
	struct input_dev *input;
	struct touchscreen_properties prop;
	struct gpio_desc *reset;
	struct regulator_bulk_data supplies[2];
	struct mutex lock;
	/* kmalloc-backed buffers, never stack buffers, for SPI DMA. */
	u8 tx[FT_FRAME_LEN] __aligned(ARCH_DMA_MINALIGN);
	u8 rx[FT_FRAME_LEN] __aligned(ARCH_DMA_MINALIGN);
};

static u16 alioth_ft_crc(const u8 *data, size_t len)
{
	u16 crc = 0xffff;
	unsigned int bit;

	while (len--) {
		crc ^= *data++;
		for (bit = 0; bit < 8; bit++)
			crc = (crc >> 1) ^ ((crc & 1) ? 0x8408 : 0);
	}
	return crc;
}

/* Caller holds lock. Publish data only after status and CRC validation. */
static int alioth_ft_read(struct alioth_ft *ts, u8 reg, u8 *data, size_t len)
{
	int attempt, ret = -EIO;
	struct spi_transfer transfer = {
		.tx_buf = ts->tx, .rx_buf = ts->rx, .len = len + 9,
	};

	if (!len || len > FT_REPORT_LEN)
		return -EINVAL;
	memset(ts->tx, 0, sizeof(ts->tx));
	ts->tx[0] = reg;
	ts->tx[1] = 0xa0;
	put_unaligned_be16(len, &ts->tx[2]);
	for (attempt = 0; attempt < FT_RETRIES; attempt++) {
		memset(ts->rx, 0, sizeof(ts->rx));
		ret = spi_sync_transfer(ts->spi, &transfer, 1);
		usleep_range(150, 250);
		if (ret)
			continue;
		if (ts->rx[3] & 0xa0) {
			ret = -EIO;
			continue;
		}
		if (alioth_ft_crc(&ts->rx[7], len) !=
		    get_unaligned_le16(&ts->rx[7 + len])) {
			ret = -EBADMSG;
			continue;
		}
		memcpy(data, &ts->rx[7], len);
		return 0;
	}
	return ret;
}

static int alioth_ft_write(struct alioth_ft *ts, u8 reg, u8 value)
{
	struct spi_transfer transfer = {
		.tx_buf = ts->tx, .rx_buf = ts->rx, .len = 8,
	};
	int attempt, ret = -EIO;

	memset(ts->tx, 0, sizeof(ts->tx));
	ts->tx[0] = reg;
	ts->tx[3] = 1;
	ts->tx[7] = value;
	for (attempt = 0; attempt < FT_RETRIES; attempt++) {
		memset(ts->rx, 0, sizeof(ts->rx));
		ret = spi_sync_transfer(ts->spi, &transfer, 1);
		usleep_range(150, 250);
		if (!ret && !(ts->rx[3] & 0xa0))
			return 0;
		if (!ret)
			ret = -EIO;
	}
	return ret;
}

static int alioth_ft_start(struct alioth_ft *ts)
{
	u8 high = 0, low = 0;
	int attempt, ret = -ENODEV;

	/* GPIO descriptor uses logical asserted/deasserted values. */
	gpiod_set_value_cansleep(ts->reset, 1);
	usleep_range(1000, 2000);
	gpiod_set_value_cansleep(ts->reset, 0);
	msleep(200);
	for (attempt = 0; attempt < 20; attempt++) {
		ret = alioth_ft_read(ts, 0xa3, &high, 1);
		if (!ret && high == 0x56) {
			ret = alioth_ft_read(ts, 0x9f, &low, 1);
			if (!ret && low == 0x52)
				return 0;
		}
		msleep(20);
	}
	return dev_err_probe(&ts->spi->dev, ret ?: -ENODEV,
			     "application ID unavailable: %02x:%02x\n", high, low);
}

static void alioth_ft_release(struct alioth_ft *ts)
{
	unsigned int slot;

	for (slot = 0; slot < FT_POINTS; slot++) {
		input_mt_slot(ts->input, slot);
		input_mt_report_slot_state(ts->input, MT_TOOL_FINGER, false);
	}
	input_mt_sync_frame(ts->input);
	input_sync(ts->input);
}

static irqreturn_t alioth_ft_irq(int irq, void *data)
{
	struct alioth_ft *ts = data;
	u8 report[FT_REPORT_LEN];
	unsigned long seen = 0;
	unsigned int i, id, event, x, y, count = 0;
	int ret;

	mutex_lock(&ts->lock);
	ret = alioth_ft_read(ts, 0x01, report, sizeof(report));
	if (ret)
		goto out;
	if (report[0] == 0xef || report[0] == 0xff ||
	    (report[1] & 0x0f) > FT_POINTS)
		goto out;
	/* Validate the complete frame before changing any input slots. */
	for (i = 0; i < FT_POINTS; i++) {
		const u8 *p = &report[2 + 6 * i];

		id = p[2] >> 4;
		if (id == 0x0f)
			break;
		event = p[0] >> 6;
		if (id >= FT_POINTS || (seen & BIT(id)) || event == 3)
			goto out;
		seen |= BIT(id);
		if (event != 1)
			count++;
	}
	if (count != (report[1] & 0x0f))
		goto out;
	for (i = 0; i < FT_POINTS; i++) {
		const u8 *p = &report[2 + 6 * i];

		id = p[2] >> 4;
		if (id == 0x0f)
			break;
		event = p[0] >> 6;
		if (event == 1)
			continue;
		x = ((p[0] & 0x0f) << 8) | p[1];
		y = ((p[2] & 0x0f) << 8) | p[3];
		/* prop.max_* are the raw axes, before inversion or swapping. */
		if (x > ts->prop.max_x || y > ts->prop.max_y)
			continue;
		input_mt_slot(ts->input, id);
		input_mt_report_slot_state(ts->input, MT_TOOL_FINGER, true);
		touchscreen_report_pos(ts->input, &ts->prop, x, y, true);
		input_report_abs(ts->input, ABS_MT_PRESSURE, p[4] ?: 1);
		input_report_abs(ts->input, ABS_MT_TOUCH_MAJOR, (p[5] >> 4) ?: 1);
	}
	input_mt_sync_frame(ts->input);
	input_sync(ts->input);
out:
	mutex_unlock(&ts->lock);
	return IRQ_HANDLED;
}

static void alioth_ft_power_off(void *data)
{
	struct alioth_ft *ts = data;

	gpiod_set_value_cansleep(ts->reset, 1);
	regulator_bulk_disable(ARRAY_SIZE(ts->supplies), ts->supplies);
}

static int alioth_ft_probe(struct spi_device *spi)
{
	struct device *dev = &spi->dev;
	struct alioth_ft *ts;
	unsigned int trigger;
	int ret;

	if (spi->irq <= 0)
		return dev_err_probe(dev, -EINVAL, "DT interrupt required\n");
	trigger = irq_get_trigger_type(spi->irq);
	if (!trigger)
		return dev_err_probe(dev, -EINVAL, "DT interrupt polarity required\n");
	ts = devm_kzalloc(dev, sizeof(*ts), GFP_KERNEL);
	if (!ts)
		return -ENOMEM;
	ts->spi = spi;
	mutex_init(&ts->lock);
	spi_set_drvdata(spi, ts);
	spi->mode = SPI_MODE_0;
	spi->bits_per_word = 8;
	ret = spi_setup(spi);
	if (ret)
		return ret;
	if (min(spi_max_transfer_size(spi), spi_max_message_size(spi)) < FT_FRAME_LEN)
		return -EMSGSIZE;
	ts->reset = devm_gpiod_get(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(ts->reset))
		return dev_err_probe(dev, PTR_ERR(ts->reset), "reset GPIO\n");
	/* Public downstream alioth-sm8250.dtsi and focaltech_core.c agree. */
	ts->supplies[0].supply = "vdd";
	ts->supplies[1].supply = "vcc_i2c";
	ret = devm_regulator_bulk_get(dev, ARRAY_SIZE(ts->supplies), ts->supplies);
	if (ret)
		return dev_err_probe(dev, ret, "touch power rails\n");
	ret = regulator_bulk_enable(ARRAY_SIZE(ts->supplies), ts->supplies);
	if (ret)
		return ret;
	ret = devm_add_action_or_reset(dev, alioth_ft_power_off, ts);
	if (ret)
		return ret;
	usleep_range(10000, 11000);
	ret = alioth_ft_start(ts);
	if (ret)
		return ret;
	ts->input = devm_input_allocate_device(dev);
	if (!ts->input)
		return -ENOMEM;
	ts->input->name = "Alioth FT8756 experimental";
	ts->input->dev.parent = dev;
	ts->input->id.bustype = BUS_SPI;
	input_set_abs_params(ts->input, ABS_MT_POSITION_X, 0, 1079, 0, 0);
	input_set_abs_params(ts->input, ABS_MT_POSITION_Y, 0, 2399, 0, 0);
	input_set_abs_params(ts->input, ABS_MT_PRESSURE, 0, 255, 0, 0);
	input_set_abs_params(ts->input, ABS_MT_TOUCH_MAJOR, 0, 15, 0, 0);
	touchscreen_parse_properties(ts->input, true, &ts->prop);
	ret = input_mt_init_slots(ts->input, FT_POINTS,
				 INPUT_MT_DIRECT | INPUT_MT_DROP_UNUSED);
	if (ret)
		return ret;
	ret = input_register_device(ts->input);
	if (ret)
		return ret;
	return devm_request_threaded_irq(dev, spi->irq, NULL, alioth_ft_irq,
					IRQF_ONESHOT, dev_name(dev), ts);
}

static int alioth_ft_suspend(struct device *dev)
{
	struct alioth_ft *ts = dev_get_drvdata(dev);
	int ret;

	disable_irq(ts->spi->irq);
	mutex_lock(&ts->lock);
	ret = alioth_ft_write(ts, 0xa5, 0x03);
	alioth_ft_release(ts);
	mutex_unlock(&ts->lock);
	if (ret)
		enable_irq(ts->spi->irq);
	return ret;
}

static int alioth_ft_resume(struct device *dev)
{
	struct alioth_ft *ts = dev_get_drvdata(dev);
	int ret;

	mutex_lock(&ts->lock);
	ret = alioth_ft_start(ts);
	mutex_unlock(&ts->lock);
	if (!ret)
		enable_irq(ts->spi->irq);
	return ret;
}

static DEFINE_SIMPLE_DEV_PM_OPS(alioth_ft_pm, alioth_ft_suspend, alioth_ft_resume);
static const struct of_device_id alioth_ft_of_match[] = {
	{ .compatible = "focaltech,ft8756-spi" }, { }
};
MODULE_DEVICE_TABLE(of, alioth_ft_of_match);
static const struct spi_device_id alioth_ft_ids[] = {
	{ "ft8756-spi", 0 }, { }
};
MODULE_DEVICE_TABLE(spi, alioth_ft_ids);
static struct spi_driver alioth_ft_driver = {
	.driver = {
		.name = "alioth-ft8756",
		.of_match_table = alioth_ft_of_match,
		.pm = pm_sleep_ptr(&alioth_ft_pm),
	},
	.probe = alioth_ft_probe,
	.id_table = alioth_ft_ids,
};
module_spi_driver(alioth_ft_driver);
MODULE_DESCRIPTION("Experimental Alioth FT8756 application-mode touchscreen");
MODULE_LICENSE("GPL");
