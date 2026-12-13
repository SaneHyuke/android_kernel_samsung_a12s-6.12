/*
 * Samsung Exynos5 SoC series IS driver
 *
 * exynos5 is video functions
 *
 * Copyright (c) 2011 Samsung Electronics Co., Ltd
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 */

#include <linux/namei.h>
#include <linux/pinctrl/consumer.h>
#include "is-sec-util.h"
#include "is-sec-define.h"
#include "is-vender-specific.h"
#include "is-device-eeprom.h"

extern bool force_caldata_dump;

int is_i2c_read(struct i2c_client *client, void *buf, u32 addr, size_t size)
{
	const u32 addr_size = 2, max_retry = 2;
	u8 addr_buf[2];
	int retries = max_retry;
	int ret = 0;

	if (!client) {
		info("%s: client is null\n", __func__);
		return -ENODEV;
	}

	if (!buf) {
		info("%s: buf is null\n", __func__);
		return -ENODEV;
	}

	/* Send addr */
	addr_buf[0] = ((u16)addr) >> 8;
	addr_buf[1] = (u8)addr;

	for (retries = max_retry; retries > 0; retries--) {
		ret = i2c_master_send(client, addr_buf, addr_size);
		if (likely(addr_size == ret))
			break;

		info("%s: i2c_master_send failed(%d), try %d\n", __func__, ret, retries);
		usleep_range(1000, 1000);
	}

	if (unlikely(ret <= 0)) {
		err("%s: error %d, fail to write 0x%04X", __func__, ret, addr);
		return ret ? ret : -ETIMEDOUT;
	}

	/* Receive data */
	for (retries = max_retry; retries > 0; retries--) {
		ret = i2c_master_recv(client, buf, size);
		if (likely(ret == size))
			break;

		info("%s: i2c_master_recv failed(%d), try %d\n", __func__,  ret, retries);
		usleep_range(1000, 1000);
	}

	if (unlikely(ret <= 0)) {
		err("%s: error %d, fail to read 0x%04X", __func__, ret, addr);
		return ret ? ret : -ETIMEDOUT;
	}

	return 0;
}

int is_i2c_write(struct i2c_client *client, u16 addr, u8 data)
{
	const u32 write_buf_size = 3, max_retry = 2;
	u8 write_buf[3];
	int retries = max_retry;
	int ret = 0;

	if (!client) {
		pr_info("%s: client is null\n", __func__);
		return -ENODEV;
	}

	/* Send addr+data */
	write_buf[0] = ((u16)addr) >> 8;
	write_buf[1] = (u8)addr;
	write_buf[2] = data;

	for (retries = max_retry; retries > 0; retries--) {
		ret = i2c_master_send(client, write_buf, write_buf_size);
		if (likely(write_buf_size == ret))
			break;

		pr_info("%s: i2c_master_send failed(%d), try %d\n", __func__, ret, retries);
		usleep_range(1000, 1000);
	}

	if (unlikely(ret <= 0)) {
		pr_err("%s: error %d, fail to write 0x%04X\n", __func__, ret, addr);
		return ret ? ret : -ETIMEDOUT;
	}

	return 0;
}

int is_i2c_config(struct i2c_client *client, bool onoff)
{
	struct device *i2c_dev = client->dev.parent->parent;
	struct pinctrl *pinctrl_i2c;
	struct pinctrl_state *state;
	const char *state_name = onoff ? "on_i2c" : "default";
	int ret;

	info("(%s):onoff(%d)\n", __func__, onoff);

	pinctrl_i2c = devm_pinctrl_get(i2c_dev);
	if (IS_ERR(pinctrl_i2c)) {
		printk(KERN_ERR "%s: Failed to get i2c pin\n", __func__);
		return 0;
	}

	state = pinctrl_lookup_state(pinctrl_i2c, state_name);
	if (IS_ERR(state)) {
		printk(KERN_ERR "%s: Failed to lookup %s state\n",
			__func__, state_name);
	} else {
		ret = pinctrl_select_state(pinctrl_i2c, state);
		if (ret)
			printk(KERN_ERR "%s: Failed to configure i2c pin\n",
				__func__);
	}

	devm_pinctrl_put(pinctrl_i2c);

	return 0;
}

#if defined(SENSOR_OTP_HYNIX)
int is_i2c_read_burst(struct i2c_client *client, void *buf, u32 addr, size_t size)
{
	const u32 addr_size = 2;
	u8 addr_buf[2];
	int index = 0;

	if (!client) {
		info("%s: client is null\n", __func__);
		return -ENODEV;
	}

	/* Send addr */
	addr_buf[0] = ((u16)addr) >> 8;
	addr_buf[1] = (u8)addr;

	is_sensor_write8( client, OTP_READ_START_ADDR_HIGH, addr_buf[0]);
	is_sensor_write8( client, OTP_READ_START_ADDR_LOW, addr_buf[1]);
	is_sensor_write8(client, OTP_READ_MODE_ADDR, 0x01);
	for(index = 0; index <=size; index++){
		is_sensor_read8( client, OTP_READ_ADDR, buf+index);
	}

	return 0;
}
#endif

int is_sec_set_registers(struct i2c_client *client, const u32 *regs, const u32 size)
{
	int ret = 0;
	int i = 0;

	BUG_ON(!regs);

	for (i = 0; i < size; i += I2C_WRITE) {
#if defined(SENSOR_OTP_HYNIX)
		if (regs[i + I2C_ADDR] == 0xFFFF) {
			msleep(regs[i + I2C_DATA]);
			err("is_sensor_addr sleep %dms\n",regs[i + I2C_DATA]);
		}else{
			if (regs[i + I2C_BYTE] == I2C_WRITE_ADDR8_DATA8) {
				ret = is_sensor_addr8_write8(client, regs[i + I2C_ADDR], regs[i + I2C_DATA]);
				if (ret < 0) {
					err("is_sensor_addr8_write8 fail, ret(%d), addr(%#x), data(%#x)",
						ret, regs[i + I2C_ADDR], regs[i + I2C_DATA]);
					break;
				}
			} else if (regs[i + I2C_BYTE] == I2C_WRITE_ADDR16_DATA8) {
				ret = is_sensor_write8(client, regs[i + I2C_ADDR], regs[i + I2C_DATA]);
				if (ret < 0) {
					err("is_sensor_write8 fail, ret(%d), addr(%#x), data(%#x)",
						ret, regs[i + I2C_ADDR], regs[i + I2C_DATA]);
					break;
                }
			} else if (regs[i + I2C_BYTE] == I2C_WRITE_ADDR16_DATA16) {
				ret = is_sensor_write16(client, regs[i + I2C_ADDR], regs[i + I2C_DATA]);
				if (ret < 0) {
					err("is_sensor_write16 fail, ret(%d), addr(%#x), data(%#x)",
						ret, regs[i + I2C_ADDR], regs[i + I2C_DATA]);
					break;
				}
			}
		}
#else
		if (regs[i + I2C_BYTE] == I2C_WRITE_ADDR8_DATA8) {
			ret = is_sensor_addr8_write8(client, regs[i + I2C_ADDR], regs[i + I2C_DATA]);
			if (ret < 0) {
				err("is_sensor_addr8_write8 fail, ret(%d), addr(%#x), data(%#x)",
					ret, regs[i + I2C_ADDR], regs[i + I2C_DATA]);
				break;
			}
		} else if (regs[i + I2C_BYTE] == I2C_WRITE_ADDR16_DATA8) {
			ret = is_sensor_write8(client, regs[i + I2C_ADDR], regs[i + I2C_DATA]);
			if (ret < 0) {
				err("is_sensor_write8 fail, ret(%d), addr(%#x), data(%#x)",
					ret, regs[i + I2C_ADDR], regs[i + I2C_DATA]);
				break;
			}
		} else if (regs[i + I2C_BYTE] == I2C_WRITE_ADDR16_DATA16) {
			ret = is_sensor_write16(client, regs[i + I2C_ADDR], regs[i + I2C_DATA]);
			if (ret < 0) {
				err("is_sensor_write16 fail, ret(%d), addr(%#x), data(%#x)",
					ret, regs[i + I2C_ADDR], regs[i + I2C_DATA]);
				break;
			}
		}
#endif
	}
	return ret;
}

bool is_sec_file_exist(char *name)
{
	bool exist = true;
	struct path path;
	int ret;

	ret = kern_path(name, LOOKUP_FOLLOW, &path);
	if (ret) {
		exist = false;
		if (-ENOENT == ret)
			info("%s: file(%s) not exist!\n", __func__, name);
		else
			info("%s: error %d, failed to access %s\n", __func__, ret, name);
	} else {
		path_put(&path);
	}

	return exist;
}

ssize_t write_data_to_file(char *name, char *buf, size_t count, loff_t *pos)
{
	struct file *fp;
	ssize_t tx = -ENOENT;
	umode_t mode = force_caldata_dump ? 0666 : 0664;

	/* 6.1: ksys_rmdir()/ksys_open() gone; filp_open() replaces fd+ksys_open. */
	fp = filp_open(name, O_WRONLY | O_CREAT | O_TRUNC | O_SYNC, mode);
	if (IS_ERR(fp)) {
		err("open file error: %s", name);
		return -EINVAL;
	}

	tx = kernel_write(fp, buf, count, pos);
	if (tx != count) {
		err("fail to write %s. ret %zd", name, tx);
		tx = -ENOENT;
	}

	vfs_fsync(fp, 0);
	filp_close(fp, NULL);

	return tx;
}

ssize_t write_data_to_file_append(char *name, char *buf, size_t count, loff_t *pos)
{
	struct file *fp;
	ssize_t tx = -ENOENT;
	umode_t mode = force_caldata_dump ? 0666 : 0664;

	/* 6.1: ksys_rmdir()/ksys_open() gone; filp_open() replaces fd+ksys_open. */
	fp = filp_open(name, O_WRONLY | O_CREAT | O_APPEND | O_SYNC, mode);
	if (IS_ERR(fp)) {
		err("open file error: %s", name);
		return -EINVAL;
	}

	tx = kernel_write(fp, buf, count, pos);
	if (tx != count) {
		err("fail to write %s. ret %zd", name, tx);
		tx = -ENOENT;
	}

	vfs_fsync(fp, 0);
	filp_close(fp, NULL);

	return tx;
}

ssize_t read_data_from_file(char *name, char *buf, size_t count, loff_t *pos)
{
	struct file *fp;
	ssize_t tx;

	fp = filp_open(name, O_RDONLY, 0664);
	if (IS_ERR(fp)) {
		if (-ENOENT == PTR_ERR(fp))
			info("%s: file(%s) not exist!\n", __func__, name);
		else
			info("%s: error %ld, failed to open %s\n", __func__, PTR_ERR(fp), name);

		return -EINVAL;
	}
	tx = kernel_read(fp, buf, count, pos);
	filp_close(fp, NULL);
	(void)tx;

	return count;
}

