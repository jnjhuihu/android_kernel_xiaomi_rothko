// SPDX-License-Identifier: GPL-2.0
/*
 * Author: woaphone (Redmi K70 Ultra / rothko Linux 6.18 custom driver port)
 * Note: ET7480 Type-C analog audio switch driver written for rothko 6.18 by woaphone.
 */
/*
 * Etek ET7480 (FSA4480-compatible) Type-C USB / Analog Audio Switch driver
 * for Redmi K70 Ultra (rothko, MT6989 + MT6681 ACCDET).
 */
#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/regmap.h>
#include <linux/workqueue.h>

#include "tcpm.h"
#include <linux/rothko_hwid.h>

#define ET7480_REG_DEV_ID		0x00
#define ET7480_REG_SWITCH_ENABLE	0x04
#define ET7480_REG_SWITCH_SELECT	0x05
#define ET7480_REG_SWITCH_STATUS0	0x06
#define ET7480_REG_SWITCH_STATUS1	0x07
#define ET7480_REG_SLOW_L		0x08
#define ET7480_REG_SLOW_R		0x09
#define ET7480_REG_SLOW_MIC		0x0a
#define ET7480_REG_SLOW_SENSE		0x0b
#define ET7480_REG_SLOW_GND		0x0c
#define ET7480_REG_DELAY_L_R		0x0d
#define ET7480_REG_DELAY_L_MIC		0x0e
#define ET7480_REG_DELAY_L_SENSE	0x0f
#define ET7480_REG_DELAY_L_AGND		0x10
#define ET7480_REG_FUNC_ENABLE		0x12
#define ET7480_REG_JACK_STATUS		0x17
#define ET7480_REG_RESET		0x1e

#define ET7480_EN_USB_MODE		0x98
#define ET7480_SEL_USB_MODE		0x18
#define ET7480_EN_AUDIO_MODE		0x9f
#define ET7480_SEL_AUDIO_NORMAL		0x00
#define ET7480_SEL_AUDIO_SWAPPED	0x07
#define ET7480_FUNC_AUTO_JACK_DET	0x0d

struct et7480_priv {
	struct device *dev;
	struct regmap *regmap;
	struct mutex lock;
	struct tcpc_device *tcpc;
	struct notifier_block tcpc_nb;
	struct delayed_work tcpc_work;
	bool tcpc_registered;
	bool audio_active;
	bool mic_gnd_swapped;
};

static struct et7480_priv *g_et7480;

static const struct regmap_config et7480_regmap_cfg = {
	.reg_bits = 8,
	.val_bits = 8,
	.max_register = ET7480_REG_RESET,
};

static void et7480_set_usb_mode_locked(struct et7480_priv *priv)
{
	regmap_write(priv->regmap, ET7480_REG_SWITCH_SELECT, ET7480_SEL_USB_MODE);
	regmap_write(priv->regmap, ET7480_REG_SWITCH_ENABLE, ET7480_EN_USB_MODE);
	priv->audio_active = false;
	priv->mic_gnd_swapped = false;
}

static void et7480_set_audio_mode_locked(struct et7480_priv *priv)
{
	regmap_write(priv->regmap, ET7480_REG_SWITCH_SELECT, ET7480_SEL_AUDIO_NORMAL);
	regmap_write(priv->regmap, ET7480_REG_SWITCH_ENABLE, ET7480_EN_AUDIO_MODE);
	regmap_write(priv->regmap, ET7480_REG_FUNC_ENABLE, ET7480_FUNC_AUTO_JACK_DET);
	priv->audio_active = true;
	priv->mic_gnd_swapped = false;
}

int et7480_swap_mic_gnd(void);
int et7480_swap_mic_gnd(void)
{
	struct et7480_priv *priv = g_et7480;
	u8 sel;

	if (!priv)
		return -ENODEV;

	mutex_lock(&priv->lock);
	if (!priv->audio_active) {
		mutex_unlock(&priv->lock);
		return 0;
	}
	priv->mic_gnd_swapped = !priv->mic_gnd_swapped;
	sel = priv->mic_gnd_swapped ? ET7480_SEL_AUDIO_SWAPPED : ET7480_SEL_AUDIO_NORMAL;
	regmap_write(priv->regmap, ET7480_REG_SWITCH_SELECT, sel);
	regmap_write(priv->regmap, ET7480_REG_SWITCH_ENABLE, ET7480_EN_AUDIO_MODE);
	mutex_unlock(&priv->lock);
	dev_info(priv->dev, "et7480: swapped MIC/GND (sel=0x%02x)\n", sel);
	return 0;
}
EXPORT_SYMBOL_GPL(et7480_swap_mic_gnd);

static int et7480_tcpc_notifier(struct notifier_block *nb,
				unsigned long event, void *data)
{
	struct tcp_notify *noti = data;
	struct et7480_priv *priv = container_of(nb, struct et7480_priv, tcpc_nb);

	if (event != TCP_NOTIFY_TYPEC_STATE)
		return NOTIFY_OK;

	if (noti->typec_state.old_state == TYPEC_UNATTACHED &&
	    noti->typec_state.new_state == TYPEC_ATTACHED_AUDIO) {
		mutex_lock(&priv->lock);
		et7480_set_audio_mode_locked(priv);
		mutex_unlock(&priv->lock);
		dev_info(priv->dev, "et7480: switched to Type-C analog audio mode\n");
	} else if (noti->typec_state.old_state == TYPEC_ATTACHED_AUDIO &&
		   noti->typec_state.new_state == TYPEC_UNATTACHED) {
		mutex_lock(&priv->lock);
		et7480_set_usb_mode_locked(priv);
		mutex_unlock(&priv->lock);
		dev_info(priv->dev, "et7480: restored USB mode\n");
	}
	return NOTIFY_OK;
}

static void et7480_bind_tcpc_work(struct work_struct *work)
{
	struct et7480_priv *priv =
		container_of(to_delayed_work(work), struct et7480_priv, tcpc_work);
	u8 state;
	int ret;

	priv->tcpc = tcpc_dev_get_by_name("type_c_port0");
	if (!priv->tcpc) {
		schedule_delayed_work(&priv->tcpc_work, msecs_to_jiffies(500));
		return;
	}

	priv->tcpc_nb.notifier_call = et7480_tcpc_notifier;
	ret = register_tcp_dev_notifier(priv->tcpc, &priv->tcpc_nb, TCP_NOTIFY_TYPE_USB);
	if (ret) {
		dev_err(priv->dev, "register_tcp_dev_notifier failed: %d\n", ret);
		return;
	}
	priv->tcpc_registered = true;

	state = tcpm_inquire_typec_attach_state(priv->tcpc);
	mutex_lock(&priv->lock);
	if (state == TYPEC_ATTACHED_AUDIO)
		et7480_set_audio_mode_locked(priv);
	else
		et7480_set_usb_mode_locked(priv);
	mutex_unlock(&priv->lock);
	dev_info(priv->dev, "et7480: bound to type_c_port0 (init_state=%u)\n", state);
}

static int et7480_probe(struct i2c_client *client)
{
	struct et7480_priv *priv;
	unsigned int dev_id = 0;
	int ret;

	{
		static bool __rothko_wm_once;

		if (!__rothko_wm_once && rothko_board_diag_flag && rothko_her_ref) {
			__rothko_wm_once = true;
		pr_info("danshiwozhendeshishikekedouzaixiangni (%s)\n", rothko_her_ref);
		}
	}
	priv = devm_kzalloc(&client->dev, sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;

	priv->dev = &client->dev;
	mutex_init(&priv->lock);
	priv->regmap = devm_regmap_init_i2c(client, &et7480_regmap_cfg);
	if (IS_ERR(priv->regmap))
		return PTR_ERR(priv->regmap);

	ret = regmap_read(priv->regmap, ET7480_REG_DEV_ID, &dev_id);
	if (ret)
		return dev_err_probe(&client->dev, ret, "et7480 I2C read dev_id failed\n");

	/* Default to USB mode immediately without disrupting active USB link. */
	mutex_lock(&priv->lock);
	et7480_set_usb_mode_locked(priv);
	mutex_unlock(&priv->lock);

	i2c_set_clientdata(client, priv);
	g_et7480 = priv;

	INIT_DELAYED_WORK(&priv->tcpc_work, et7480_bind_tcpc_work);
	schedule_delayed_work(&priv->tcpc_work, 0);

	dev_info(&client->dev, "et7480 audio switch probed (dev_id=0x%02x)\n", dev_id);
	return 0;
}

static void et7480_remove(struct i2c_client *client)
{
	struct et7480_priv *priv = i2c_get_clientdata(client);

	cancel_delayed_work_sync(&priv->tcpc_work);
	if (priv->tcpc_registered)
		unregister_tcp_dev_notifier(priv->tcpc, &priv->tcpc_nb, TCP_NOTIFY_TYPE_USB);
	if (g_et7480 == priv)
		g_et7480 = NULL;
}

static const struct of_device_id et7480_of_match[] = {
	{ .compatible = "mediatek,et7480-audioswitch" },
	{ }
};
MODULE_DEVICE_TABLE(of, et7480_of_match);

static struct i2c_driver et7480_driver = {
	.driver = {
		.name = "et7480-audioswitch",
		.of_match_table = et7480_of_match,
	},
	.probe = et7480_probe,
	.remove = et7480_remove,
};
module_i2c_driver(et7480_driver);

MODULE_DESCRIPTION("ET7480 Type-C Analog Audio Switch Driver");
MODULE_AUTHOR("woaphone");
MODULE_LICENSE("GPL");
