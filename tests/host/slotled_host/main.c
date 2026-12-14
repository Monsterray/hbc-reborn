/* sdk/slotled on a PC (its Wii half over ogc_stub), for tests/host/test_slotled.py.
 *
 *   slotled_host duty                        the on-time in us of levels 0..255,
 *                                            one a line
 *   slotled_host steps KIND ARGS...          one "level fade ms" line a step
 *   slotled_host at KIND ARGS... -- REPEAT START MS...
 *                                            one "level done" line a time
 *   slotled_host sysconf FILE SET            the old value; FILE rewritten
 *   slotled_host init FREE DIR               slotled_init's result with FREE
 *                                            alarms to make, HW_GPIOB_DIR = DIR
 *   slotled_host conf ILLUM BYTE...          conf_copy(ILLUM) on an IPL.IDL of
 *                                            those bytes; the bytes after
 *   slotled_host tick LEVEL KIND ARGS... -- REPEAT [N | flash LEVEL MS]...
 *                                            the timer from a held LEVEL, the
 *                                            effect started, then N periods
 *                                            ("shown stop" a line) or a flash
 *
 * KIND: blink LEVEL ON OFF | pulse LO HI PERIOD | heart LEVEL PERIOD |
 *       morse TEXT LEVEL UNIT | raw LEVEL,FADE,MS...
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t gpiob[2];                    /* HW_GPIOB_OUT, HW_GPIOB_DIR */
#define SLOTLED_GPIOB (uintptr_t)gpiob

#include "../../../sdk/slotled/slotled.c"   /* its static parts too */

/* libogc (ogc_stub/gccore.h): alarms_free alarms to make, and IPL.IDL in
 * libogc's copy of SYSCONF, which CONF_Get takes only whole. */
static int alarms_free;
static u8 conf_idl[3];
static u32 conf_len;

s32 SYS_CreateAlarm(syswd_t *a) { *a = 1; return alarms_free-- > 0 ? 0 : -1; }
s32 SYS_RemoveAlarm(syswd_t a) { return 0; }
s32 SYS_CancelAlarm(syswd_t a) { return 0; }
s32 SYS_SetAlarm(syswd_t a, const struct timespec *t, alarmcallback cb, void *arg) { return 0; }
s32 SYS_SetPeriodicAlarm(syswd_t a, const struct timespec *s, const struct timespec *p,
                         alarmcallback cb, void *arg) { return 0; }
s32 IOS_Open(const char *path, u32 mode) { return -1; }
s32 IOS_Close(s32 fd) { return 0; }
s32 IOS_Read(s32 fd, void *buf, s32 len) { return -1; }
s32 IOS_Write(s32 fd, const void *buf, s32 len) { return -1; }
s32 IOS_Seek(s32 fd, s32 where, s32 whence) { return -1; }
s32 IOS_Ioctl(s32 fd, s32 cmd, void *in, s32 in_len, void *out, s32 out_len) { return -1; }
s32 STM_SetLedMode(u32 mode) { return -1; }
int usleep(unsigned us) { return 0; }
s32 CONF_GetLength(const char *name) { return strcmp(name, "IPL.IDL") ? -1 : (s32)conf_len; }

s32 CONF_Get(const char *name, void *buf, u32 len)
{
	if (strcmp(name, "IPL.IDL") || conf_len > len)
		return -1;
	memcpy(buf, conf_idl, conf_len);
	return (s32)conf_len;
}

s32 CONF_Set(const char *name, const void *buf, u32 len)
{
	if (strcmp(name, "IPL.IDL") || len > sizeof conf_idl)
		return -1;
	memcpy(conf_idl, buf, len);
	conf_len = len;
	return 0;
}

static slotled_step steps[SLOTLED_MAX_STEPS];

/* A time in ms: all of uint32_t, which atoi cannot give. */
static uint32_t ms(const char *s)
{
	return (uint32_t)strtoul(s, NULL, 10);
}

static int build(int argc, char **argv, int *used)
{
	const char *k = argv[0];
	int chars;

	if (!strcmp(k, "blink") && argc >= 4)
		return *used = 4, slotled_build_blink(steps, SLOTLED_MAX_STEPS, atoi(argv[1]),
		                                       ms(argv[2]), ms(argv[3]));
	if (!strcmp(k, "pulse") && argc >= 4)
		return *used = 4, slotled_build_pulse(steps, SLOTLED_MAX_STEPS, atoi(argv[1]),
		                                       atoi(argv[2]), ms(argv[3]));
	if (!strcmp(k, "heart") && argc >= 3)
		return *used = 3, slotled_build_heartbeat(steps, SLOTLED_MAX_STEPS, atoi(argv[1]),
		                                           ms(argv[2]));
	if (!strcmp(k, "morse") && argc >= 4) {
		int n = slotled_build_morse(steps, SLOTLED_MAX_STEPS, argv[1], atoi(argv[2]),
		                            ms(argv[3]), &chars);
		*used = 4;
		printf("chars %d\n", chars);
		return n;
	}
	if (!strcmp(k, "raw")) {
		int n = 0;

		for (*used = 1; *used < argc && strcmp(argv[*used], "--"); (*used)++, n++) {
			unsigned l, f, ms;

			if (sscanf(argv[*used], "%u,%u,%u", &l, &f, &ms) != 3)
				return SLOTLED_E_ARG;
			steps[n].level = (uint8_t)l;
			steps[n].fade = (uint8_t)f;
			steps[n].ms = (uint16_t)ms;
		}
		return n;
	}
	return SLOTLED_E_ARG;
}

int main(int argc, char **argv)
{
	int n, used, i;

	if (argc == 2 && !strcmp(argv[1], "duty")) {
		for (i = 0; i <= SLOTLED_MAX; i++)
			printf("%u\n", (unsigned)slotled_duty_us(i));
		return 0;
	}
	if (argc >= 3 && !strcmp(argv[1], "steps")) {
		n = build(argc - 2, argv + 2, &used);
		if (n < 0) {
			printf("error %d\n", n);
			return 0;
		}
		for (i = 0; i < n; i++)
			printf("%d %d %d\n", steps[i].level, steps[i].fade, steps[i].ms);
		return 0;
	}
	if (argc >= 3 && !strcmp(argv[1], "at")) {
		slotled_effect e;
		int start;

		n = build(argc - 2, argv + 2, &used);
		used += 2;
		if (n < 0 || used + 3 > argc || strcmp(argv[used], "--")) {
			printf("error %d\n", n);
			return 1;
		}
		e.steps = steps;
		e.count = (uint32_t)n;
		e.repeat = (uint32_t)atoi(argv[used + 1]);
		start = atoi(argv[used + 2]);
		for (i = used + 3; i < argc; i++) {
			int done, l = slotled_effect_level(&e, strtoull(argv[i], NULL, 10), start, &done);
			printf("%d %d\n", l, done);
		}
		return 0;
	}
	if (argc >= 4 && !strcmp(argv[1], "tick")) {
		player p = { .held = atoi(argv[2]), .ended = 1 };

		p.under = p.shown = p.held;
		n = build(argc - 3, argv + 3, &used);
		used += 3;
		if (n < 0 || used + 2 > argc || strcmp(argv[used], "--")) {
			printf("error %d\n", n);
			return 1;
		}
		start(&p, steps, (uint32_t)n, ms(argv[used + 1]));
		for (i = used + 2; i < argc; i++) {
			int k;

			if (!strcmp(argv[i], "flash") && i + 2 < argc) {
				flash(&p, atoi(argv[i + 1]), ms(argv[i + 2]));
				i += 2;
				continue;
			}
			for (k = atoi(argv[i]); k > 0; k--) {
				int stop = tick(&p);

				printf("%d %d\n", p.shown, stop);
			}
		}
		return 0;
	}
	if (argc == 4 && !strcmp(argv[1], "sysconf")) {
		static uint8_t sc[0x4000];
		FILE *f = fopen(argv[2], "rb");
		size_t size;
		int r;

		if (!f)
			return 1;
		size = fread(sc, 1, sizeof sc, f);
		fclose(f);
		r = slotled_sysconf_illum(sc, size, atoi(argv[3]));
		printf("%d\n", r);
		f = fopen(argv[2], "wb");
		if (!f)
			return 1;
		fwrite(sc, 1, size, f);
		fclose(f);
		return 0;
	}
	if (argc == 4 && !strcmp(argv[1], "init")) {
		alarms_free = atoi(argv[2]);
		gpiob[1] = (uint32_t)atoi(argv[3]);
		printf("%d\n", slotled_init());
		return 0;
	}
	if (argc >= 3 && !strcmp(argv[1], "conf")) {
		for (conf_len = 0; conf_len < sizeof conf_idl && (int)conf_len + 3 < argc; conf_len++)
			conf_idl[conf_len] = (u8)atoi(argv[conf_len + 3]);
		conf_copy(atoi(argv[2]));
		for (i = 0; i < (int)conf_len; i++)
			printf("%d\n", conf_idl[i]);
		return 0;
	}
	fprintf(stderr, "usage: see main.c\n");
	return 2;
}
