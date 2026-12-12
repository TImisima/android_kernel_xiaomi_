// SPDX-License-Identifier: GPL-2.0-only
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/pm_runtime.h>
#include <linux/regulator/driver.h>
#include <linux/regulator/machine.h>
#include <linux/regulator/of_regulator.h>

struct cam_gdsc_bridge {
	struct device *dev;
	struct regulator_desc desc;
	bool enabled;
	unsigned int mode;
};

static int cam_gdsc_bridge_enable(struct regulator_dev *rdev)
{
	struct cam_gdsc_bridge *gb = rdev_get_drvdata(rdev);
	int rc;

	if (gb->enabled)
		return 0;

	rc = pm_runtime_resume_and_get(gb->dev);
	if (rc < 0) {
		dev_err(gb->dev, "gdsc bridge pm_runtime_resume_and_get failed: %d\n", rc);
		return rc;
	}
	gb->enabled = true;
	dev_info(gb->dev, "cam_gdsc_bridge: enabled %s\n", gb->desc.name);
	return 0;
}

static int cam_gdsc_bridge_disable(struct regulator_dev *rdev)
{
	struct cam_gdsc_bridge *gb = rdev_get_drvdata(rdev);

	if (!gb->enabled)
		return 0;

	gb->enabled = false;
	pm_runtime_put_sync(gb->dev);
	return 0;
}

static int cam_gdsc_bridge_is_enabled(struct regulator_dev *rdev)
{
	struct cam_gdsc_bridge *gb = rdev_get_drvdata(rdev);

	return gb->enabled ? 1 : 0;
}

static int cam_gdsc_bridge_set_mode(struct regulator_dev *rdev, unsigned int mode)
{
	struct cam_gdsc_bridge *gb = rdev_get_drvdata(rdev);

	gb->mode = mode;
	return 0;
}

static unsigned int cam_gdsc_bridge_get_mode(struct regulator_dev *rdev)
{
	struct cam_gdsc_bridge *gb = rdev_get_drvdata(rdev);

	return gb->mode ? gb->mode : REGULATOR_MODE_NORMAL;
}

static const struct regulator_ops cam_gdsc_bridge_ops = {
	.enable = cam_gdsc_bridge_enable,
	.disable = cam_gdsc_bridge_disable,
	.is_enabled = cam_gdsc_bridge_is_enabled,
	.set_mode = cam_gdsc_bridge_set_mode,
	.get_mode = cam_gdsc_bridge_get_mode,
};

static int cam_gdsc_bridge_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct cam_gdsc_bridge *gb;
	struct regulator_config cfg = {};
	struct regulator_dev *rdev;
	const char *name = NULL;

	gb = devm_kzalloc(dev, sizeof(*gb), GFP_KERNEL);
	if (!gb)
		return -ENOMEM;

	gb->dev = dev;
	gb->mode = REGULATOR_MODE_NORMAL;
	of_property_read_string(dev->of_node, "regulator-name", &name);
	if (!name)
		name = dev->of_node->name;

	gb->desc.name = devm_kstrdup(dev, name, GFP_KERNEL);
	gb->desc.type = REGULATOR_VOLTAGE;
	gb->desc.owner = THIS_MODULE;
	gb->desc.ops = &cam_gdsc_bridge_ops;
	if (of_property_present(dev->of_node, "vin-supply"))
		gb->desc.supply_name = "vin";

	pm_runtime_enable(dev);

	cfg.dev = dev;
	cfg.of_node = dev->of_node;
	cfg.driver_data = gb;
	{
		struct regulator_init_data *init_data;

		init_data = of_get_regulator_init_data(dev, dev->of_node, &gb->desc);
		if (!init_data)
			init_data = devm_kzalloc(dev, sizeof(*init_data), GFP_KERNEL);
		if (init_data) {
			init_data->constraints.valid_modes_mask |=
				REGULATOR_MODE_NORMAL | REGULATOR_MODE_FAST;
			init_data->constraints.valid_ops_mask |=
				REGULATOR_CHANGE_MODE;
		}
		cfg.init_data = init_data;
	}

	rdev = devm_regulator_register(dev, &gb->desc, &cfg);
	if (IS_ERR(rdev)) {
		pm_runtime_disable(dev);
		return dev_err_probe(dev, PTR_ERR(rdev),
				     "failed to register gdsc bridge %s\n", name);
	}

	platform_set_drvdata(pdev, gb);
	dev_info(dev, "cam_gdsc_bridge: registered GDSC regulator '%s'\n", name);
	return 0;
}

static void cam_gdsc_bridge_remove(struct platform_device *pdev)
{
	struct cam_gdsc_bridge *gb = platform_get_drvdata(pdev);

	if (gb && gb->enabled) {
		gb->enabled = false;
		pm_runtime_put_sync(&pdev->dev);
	}
	pm_runtime_disable(&pdev->dev);
}

static const struct of_device_id cam_gdsc_bridge_dt_match[] = {
	{ .compatible = "qcom,gdsc-regulator-bridge" },
	{ }
};

static struct platform_driver cam_gdsc_bridge_driver = {
	.probe = cam_gdsc_bridge_probe,
	.remove = cam_gdsc_bridge_remove,
	.driver = {
		.name = "cam_gdsc_bridge",
		.of_match_table = cam_gdsc_bridge_dt_match,
	},
};

int cam_gdsc_bridge_init(void)
{
	return platform_driver_register(&cam_gdsc_bridge_driver);
}

void cam_gdsc_bridge_exit(void)
{
	platform_driver_unregister(&cam_gdsc_bridge_driver);
}
