// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/log.h>

struct fmt_out {
	char *buf;
	size_t len;
	size_t pos;
};

struct fmt_spec {
	unsigned int width;
	bool left;
	char pad;
};

static void fmt_putc(struct fmt_out *out, char c)
{
	if (out->pos + 1 < out->len)
		out->buf[out->pos] = c;
	out->pos++;
}

static void fmt_fill(struct fmt_out *out, char c, unsigned int count)
{
	while (count--)
		fmt_putc(out, c);
}

static void fmt_string(struct fmt_out *out, const struct fmt_spec *spec,
		       const char *s)
{
	unsigned int len = 0;

	if (!s)
		s = "(null)";

	while (s[len])
		len++;

	if (!spec->left && spec->width > len)
		fmt_fill(out, ' ', spec->width - len);

	while (*s)
		fmt_putc(out, *s++);

	if (spec->left && spec->width > len)
		fmt_fill(out, ' ', spec->width - len);
}

static void fmt_number(struct fmt_out *out, const struct fmt_spec *spec,
		       u32 val, unsigned int base, bool upper, bool neg)
{
	const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
	unsigned int len, pad = 0;
	char tmp[12];
	int n = 0;

	do {
		tmp[n++] = digits[val % base];
		val /= base;
	} while (val);

	len = n + neg;
	if (spec->width > len)
		pad = spec->width - len;

	if (!spec->left && spec->pad == ' ')
		fmt_fill(out, ' ', pad);

	if (neg)
		fmt_putc(out, '-');

	if (!spec->left && spec->pad == '0')
		fmt_fill(out, '0', pad);

	while (n)
		fmt_putc(out, tmp[--n]);

	if (spec->left)
		fmt_fill(out, ' ', pad);
}

static const char *fmt_spec_parse(const char *fmt, struct fmt_spec *spec)
{
	spec->width = 0;
	spec->left = false;
	spec->pad = ' ';

	for (;; fmt++) {
		if (*fmt == '-')
			spec->left = true;
		else if (*fmt == '0')
			spec->pad = '0';
		else
			break;
	}

	while (*fmt >= '0' && *fmt <= '9')
		spec->width = spec->width * 10 + *fmt++ - '0';

	while (*fmt == 'l' || *fmt == 'h' || *fmt == 'z')
		fmt++;

	return fmt;
}

static void fmt_conv(struct fmt_out *out, struct fmt_spec *spec, char conv,
		     va_list *ap)
{
	s32 sval;

	switch (conv) {
	case 'c':
		fmt_putc(out, (char)va_arg(*ap, int));
		break;
	case 's':
		fmt_string(out, spec, va_arg(*ap, const char *));
		break;
	case 'd':
	case 'i':
		sval = va_arg(*ap, s32);
		fmt_number(out, spec, sval < 0 ? -(u32)sval : (u32)sval, 10,
			   false, sval < 0);
		break;
	case 'u':
		fmt_number(out, spec, va_arg(*ap, u32), 10, false, false);
		break;
	case 'x':
	case 'X':
		fmt_number(out, spec, va_arg(*ap, u32), 16, conv == 'X', false);
		break;
	case 'p':
		spec->width = 8;
		spec->pad = '0';
		fmt_putc(out, '0');
		fmt_putc(out, 'x');
		fmt_number(out, spec, (uintptr_t)va_arg(*ap, void *), 16, false,
			   false);
		break;
	default:
		fmt_putc(out, '%');
		if (conv)
			fmt_putc(out, conv);
		break;
	}
}

/**
 * vsnprintf() - format a string into a buffer
 * @buf: destination buffer
 * @len: size of @buf in bytes
 * @fmt: format string; supports %c %s %d %i %u %x %X %p, flags '-' and '0',
 *       a field width, and ignores the length modifiers l, h and z
 * @ap: arguments
 *
 * Return: the number of characters the full output needs, without the NUL.
 */
int vsnprintf(char *buf, size_t len, const char *fmt, va_list ap)
{
	struct fmt_out out = { .buf = buf, .len = len };
	struct fmt_spec spec;
	va_list args;

	va_copy(args, ap);

	while (*fmt) {
		if (*fmt != '%') {
			fmt_putc(&out, *fmt++);
			continue;
		}

		fmt = fmt_spec_parse(fmt + 1, &spec);
		if (*fmt == '%') {
			fmt_putc(&out, *fmt++);
			continue;
		}

		fmt_conv(&out, &spec, *fmt, &args);
		if (*fmt)
			fmt++;
	}

	va_end(args);

	if (len)
		buf[out.pos < len ? out.pos : len - 1] = '\0';

	return out.pos;
}

/**
 * snprintf() - format a string into a buffer
 * @buf: destination buffer
 * @len: size of @buf in bytes
 * @fmt: format string, see vsnprintf()
 *
 * Return: the number of characters the full output needs, without the NUL.
 */
int snprintf(char *buf, size_t len, const char *fmt, ...)
{
	va_list ap;
	int ret;

	va_start(ap, fmt);
	ret = vsnprintf(buf, len, fmt, ap);
	va_end(ap);

	return ret;
}
