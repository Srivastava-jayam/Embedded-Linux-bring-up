// SPDX-License-Identifier: GPL-2.0
#include <linux/bitops.h>
#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/iopoll.h>
#include <linux/math64.h>
#include <linux/minmax.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/sysfs.h>
#include <asm/unaligned.h>

#define REG_CALIB_TP	0x88
#define REG_ID		0xD0
#define REG_RESET	0xE0
#define REG_CALIB_H	0xE1
#define REG_CTRL_HUM	0xF2
#define REG_STATUS	0xF3
#define REG_CTRL_MEAS	0xF4
#define REG_CONFIG	0xF5
#define REG_DATA	0xF7

#define CHIP_ID		0x60
#define RESET_CMD	0xB6

#define STATUS_COPYING		BIT(0)
#define STATUS_MEASURING	BIT(3)

#define HUM_X1		0x01
#define TEMP_PRESS_X1	((1 << 5) | (1 << 2))
#define MODE_FORCED	0x01

struct calib {
	u16 t1;
	s16 t2, t3;
	u16 p1;
	s16 p2, p3, p4, p5, p6, p7, p8, p9;
	u8 h1, h3;
	s16 h2, h4, h5;
	s8 h6;
};

struct bme280 {
	struct i2c_client *client;
	struct mutex lock;
	struct calib cal;
	s32 temp;
	u32 press;
	u32 hum;
};

static s32 calc_t_fine(const struct calib *c, s32 adc)
{
	s32 v1, v2;

	v1 = (((adc >> 3) - (c->t1 << 1)) * c->t2) >> 11;
	v2 = (adc >> 4) - c->t1;
	v2 = (((v2 * v2) >> 12) * c->t3) >> 14;

	return v1 + v2;
}

/* 0.01 degC */
static s32 calc_temp(s32 t_fine)
{
	return (t_fine * 5 + 128) >> 8;
}

/* Pa * 256 */
static u32 calc_press(const struct calib *c, s32 adc, s32 t_fine)
{
	s64 v1, v2, p;

	v1 = (s64)t_fine - 128000;
	v2 = v1 * v1 * c->p6;
	v2 += (v1 * c->p5) << 17;
	v2 += (s64)c->p4 << 35;
	v1 = ((v1 * v1 * c->p3) >> 8) + ((v1 * c->p2) << 12);
	v1 = ((((s64)1 << 47) + v1) * c->p1) >> 33;
	if (v1 == 0)
		return 0;

	p = 1048576 - adc;
	p = div64_s64(((p << 31) - v2) * 3125, v1);
	v1 = (c->p9 * (p >> 13) * (p >> 13)) >> 25;
	v2 = (c->p8 * p) >> 19;

	return (u32)(((p + v1 + v2) >> 8) + ((s64)c->p7 << 4));
}

/* %RH * 1024 */
static u32 calc_hum(const struct calib *c, s32 adc, s32 t_fine)
{
	s32 v, a, b;

	v = t_fine - 76800;
	a = ((adc << 14) - (c->h4 << 20) - (c->h5 * v) + 16384) >> 15;
	b = (((v * c->h3) >> 11) + 32768) * ((v * c->h6) >> 10);
	b = (((b >> 10) + 2097152) * c->h2 + 8192) >> 14;
	v = a * b;
	v -= (((v >> 15) * (v >> 15)) >> 7) * c->h1 >> 4;
	v = clamp(v, 0, 419430400);

	return (u32)(v >> 12);
}

static int bme280_read(struct i2c_client *client, u8 reg, u8 *buf, u8 len)
{
	int ret = i2c_smbus_read_i2c_block_data(client, reg, len, buf);

	if (ret < 0)
		return ret;

	return ret == len ? 0 : -EIO;
}

static int bme280_wait(struct i2c_client *client, u8 mask)
{
	int status, err;

	err = read_poll_timeout(i2c_smbus_read_byte_data, status,
				status < 0 || !(status & mask),
				1000, 20000, false, client, REG_STATUS);
	if (err)
		return err;

	return status < 0 ? status : 0;
}

static int bme280_load_calib(struct bme280 *bme)
{
	struct calib *c = &bme->cal;
	u8 tp[26], h[7];
	int err;

	err = bme280_read(bme->client, REG_CALIB_TP, tp, sizeof(tp));
	if (err)
		return err;

	err = bme280_read(bme->client, REG_CALIB_H, h, sizeof(h));
	if (err)
		return err;

	c->t1 = get_unaligned_le16(&tp[0]);
	c->t2 = get_unaligned_le16(&tp[2]);
	c->t3 = get_unaligned_le16(&tp[4]);
	c->p1 = get_unaligned_le16(&tp[6]);
	c->p2 = get_unaligned_le16(&tp[8]);
	c->p3 = get_unaligned_le16(&tp[10]);
	c->p4 = get_unaligned_le16(&tp[12]);
	c->p5 = get_unaligned_le16(&tp[14]);
	c->p6 = get_unaligned_le16(&tp[16]);
	c->p7 = get_unaligned_le16(&tp[18]);
	c->p8 = get_unaligned_le16(&tp[20]);
	c->p9 = get_unaligned_le16(&tp[22]);

	/* h4 and h5 are 12 bits each and share h[4] */
	c->h1 = tp[25];
	c->h2 = get_unaligned_le16(&h[0]);
	c->h3 = h[2];
	c->h4 = sign_extend32((h[3] << 4) | (h[4] & 0x0F), 11);
	c->h5 = sign_extend32((h[5] << 4) | (h[4] >> 4), 11);
	c->h6 = h[6];

	return 0;
}

static int bme280_measure(struct bme280 *bme)
{
	struct i2c_client *client = bme->client;
	s32 t_fine;
	u8 buf[8];
	int err;

	err = i2c_smbus_write_byte_data(client, REG_CTRL_MEAS,
					TEMP_PRESS_X1 | MODE_FORCED);
	if (err)
		return err;

	/* 9.3 ms worst case at x1 */
	usleep_range(10000, 11000);
	err = bme280_wait(client, STATUS_MEASURING);
	if (err)
		return err;

	err = bme280_read(client, REG_DATA, buf, sizeof(buf));
	if (err)
		return err;

	t_fine = calc_t_fine(&bme->cal, get_unaligned_be24(&buf[3]) >> 4);
	bme->temp = calc_temp(t_fine);
	bme->press = calc_press(&bme->cal, get_unaligned_be24(&buf[0]) >> 4, t_fine);
	bme->hum = calc_hum(&bme->cal, get_unaligned_be16(&buf[6]), t_fine);

	return 0;
}

static ssize_t temperature_show(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	struct bme280 *bme = dev_get_drvdata(dev);
	int ret;

	mutex_lock(&bme->lock);
	ret = bme280_measure(bme);
	if (!ret)
		ret = sysfs_emit(buf, "%d\n", bme->temp * 10);
	mutex_unlock(&bme->lock);

	return ret;
}
static DEVICE_ATTR_RO(temperature);

static ssize_t pressure_show(struct device *dev,
			     struct device_attribute *attr, char *buf)
{
	struct bme280 *bme = dev_get_drvdata(dev);
	int ret;

	mutex_lock(&bme->lock);
	ret = bme280_measure(bme);
	if (!ret)
		ret = sysfs_emit(buf, "%u\n", bme->press / 256);
	mutex_unlock(&bme->lock);

	return ret;
}
static DEVICE_ATTR_RO(pressure);

static ssize_t humidity_show(struct device *dev,
			     struct device_attribute *attr, char *buf)
{
	struct bme280 *bme = dev_get_drvdata(dev);
	int ret;

	mutex_lock(&bme->lock);
	ret = bme280_measure(bme);
	if (!ret)
		ret = sysfs_emit(buf, "%u\n", bme->hum * 125 / 128);
	mutex_unlock(&bme->lock);

	return ret;
}
static DEVICE_ATTR_RO(humidity);

static struct attribute *bme280_attrs[] = {
	&dev_attr_temperature.attr,
	&dev_attr_pressure.attr,
	&dev_attr_humidity.attr,
	NULL
};
ATTRIBUTE_GROUPS(bme280);

static int bme280_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct bme280 *bme;
	int ret;

	if (!i2c_check_functionality(client->adapter,
				     I2C_FUNC_SMBUS_BYTE_DATA |
				     I2C_FUNC_SMBUS_READ_I2C_BLOCK))
		return -EOPNOTSUPP;

	bme = devm_kzalloc(dev, sizeof(*bme), GFP_KERNEL);
	if (!bme)
		return -ENOMEM;

	bme->client = client;
	mutex_init(&bme->lock);
	i2c_set_clientdata(client, bme);

	ret = i2c_smbus_read_byte_data(client, REG_ID);
	if (ret < 0)
		return dev_err_probe(dev, ret, "no answer\n");
	if (ret != CHIP_ID)
		return dev_err_probe(dev, -ENODEV, "chip id 0x%02x, expected 0x%02x\n",
				     ret, CHIP_ID);

	ret = i2c_smbus_write_byte_data(client, REG_RESET, RESET_CMD);
	if (ret)
		return ret;
	usleep_range(2000, 3000);
	ret = bme280_wait(client, STATUS_COPYING);
	if (ret)
		return ret;

	ret = bme280_load_calib(bme);
	if (ret)
		return dev_err_probe(dev, ret, "calibration read failed\n");

	ret = i2c_smbus_write_byte_data(client, REG_CONFIG, 0);
	if (ret)
		return ret;

	/* latched by the next write to ctrl_meas */
	ret = i2c_smbus_write_byte_data(client, REG_CTRL_HUM, HUM_X1);
	if (ret)
		return ret;

	dev_info(dev, "bme280 ready\n");

	return 0;
}

static const struct of_device_id bme280_of_match[] = {
	{ .compatible = "bosch,bme280" },
	{ }
};
MODULE_DEVICE_TABLE(of, bme280_of_match);

static struct i2c_driver bme280_driver = {
	.driver = {
		.name = "bme280_sysfs",
		.of_match_table = bme280_of_match,
		.dev_groups = bme280_groups,
	},
	.probe = bme280_probe,
};
module_i2c_driver(bme280_driver);

MODULE_AUTHOR("Jayam Srivastava");
MODULE_DESCRIPTION("BME280 readings in sysfs");
MODULE_LICENSE("GPL");
