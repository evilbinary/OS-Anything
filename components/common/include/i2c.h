/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * i2c.v1 public ABI for I2C master controllers.
 */

#ifndef OA_I2C_H
#define OA_I2C_H

int i2c_init(unsigned int bus, unsigned int sda, unsigned int scl);
int i2c_write(unsigned int bus, unsigned int addr, const unsigned char *data,
              unsigned int len);
int i2c_read(unsigned int bus, unsigned int addr, unsigned char *data,
             unsigned int len);
int i2c_write_reg(unsigned int bus, unsigned int addr, unsigned char reg,
                  const unsigned char *data, unsigned int len);
int i2c_read_reg(unsigned int bus, unsigned int addr, unsigned char reg,
                 unsigned char *data, unsigned int len);
int i2c_transfer(unsigned int bus, unsigned int addr, const unsigned char *tx,
                 unsigned int tx_len, unsigned char *rx,
                 unsigned int rx_len);

#endif /* OA_I2C_H */
