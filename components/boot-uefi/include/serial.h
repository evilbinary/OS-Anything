#ifndef OA_SERIAL_H
#define OA_SERIAL_H

void oa_serial_init(void);
void oa_serial_putc(char c);
void oa_serial_puts(const char *s);
void oa_serial_putu(unsigned long long v);
void oa_serial_putf(double v, int prec);

#endif
