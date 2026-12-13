// Host drivers for sdk/mboard/mboard.c (tests/host/test_mboard.py): this one
// runs its cores, wii.c its Wii half on a folder standing in for the NAND.
//
//   mboard_host play IMAGE NAME ID START END NOW [WIIID-HEX]
//     NAME: "hex:" and hex UTF-8, or plain ASCII (mboard_play_name).
//     Times are local, YYYY-MM-DDTHH:MM:SS (HBC's play log, which is this writer).
//   mboard_host post CTL MBX WII-NUMBER DOMAIN APPID-HEX GROUP-HEX UTC LOCAL TITLE BODY [OPT...]
//     UTC and LOCAL as above; TITLE and BODY as hex UTF-8. OPT: face=FILE
//     jpeg=FILE board=FILE reply=1 delay=HOURS date=YYYY-MM-DD (mboard_msg);
//     to=WII-NUMBER: to another Wii, CTL and MBX being the send box;
//     isolated=1: mboard_env.isolated; icon=HEX: mboard_msg.icon_new.
//     CTL is written back only when the post succeeds, as mboard_post() does.
//   mboard_host strerror CODE...   mboard_strerror's text, a line each
// Prints the result code; play and post print "reads N writes N" (the
// mboard_io calls made, each an IOS call or more on the Wii) on stderr.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mboard.h"

static unsigned reads, writes;

static int file_read(void *ctx, uint32_t off, void *buf, uint32_t len) {
	FILE *f = ctx;
	++reads;
	return fseek(f, (long) off, SEEK_SET) || fread(buf, 1, len, f) != len;
}

static int file_write(void *ctx, uint32_t off, const void *buf, uint32_t len) {
	FILE *f = ctx;
	++writes;
	return fseek(f, (long) off, SEEK_SET) || fwrite(buf, 1, len, f) != len;
}

static int64_t days_from_civil(int64_t y, int m, int d) {
	int64_t era, yoe, doy, doe;

	y -= m <= 2;
	era = (y >= 0 ? y : y - 399) / 400;
	yoe = y - era * 400;
	doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
	doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	return era * 146097 + doe - 719468;
}

static int64_t secs_2000(const char *s) {
	int y, mo, d, h, mi, sec = 0;

	if (sscanf(s, "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &sec) < 5) {
		fprintf(stderr, "bad time %s\n", s);
		exit(2);
	}
	return (days_from_civil(y, mo, d) - 10957) * 86400 + h * 3600 + mi * 60 + sec;
}

static uint64_t ticks(const char *s) {
	return (uint64_t) secs_2000(s) * MBOARD_TICKS_PER_SEC;
}

// TITLE and BODY come as hex UTF-8: Windows hands argv over in its own code page.
static void unhex(char *s) {
	char *o = s;
	unsigned v;

	for (; s[0] && s[1] && sscanf(s, "%2x", &v) == 1; s += 2)
		*o++ = (char) v;
	*o = 0;
}

static int play(int argc, char **argv) {
	mboard_session s;
	mboard_io io;
	uint8_t id[8];
	FILE *f;
	size_t i;
	int res;

	if (argc < 8) {
		fprintf(stderr, "usage: mboard_host play IMAGE NAME ID START END NOW [WIIID-HEX]\n");
		return 2;
	}
	memset(&s, 0, sizeof(s));
	// NAME as hex UTF-8 when it starts "hex:" (a '\n' starts its second line).
	if (!strncmp(argv[3], "hex:", 4))
		unhex(argv[3] += 4);
	mboard_play_name(s.name, argv[3]);
	// The ID is NUL-padded, not NUL-terminated: up to all 6 bytes are used.
	memcpy(s.id, argv[4], strlen(argv[4]) < sizeof(s.id) ? strlen(argv[4]) : sizeof(s.id));
	s.start = ticks(argv[5]);
	s.end = ticks(argv[6]);
	if (argc > 8)
		for (i = 0; i < 8; ++i)
			sscanf(argv[8] + 2 * i, "%2hhx", &id[i]);
	f = fopen(argv[2], "r+b");
	if (!f) {
		perror(argv[2]);
		return 2;
	}
	io.ctx = f;
	io.read = file_read;
	io.write = file_write;
	res = mboard_play_vff(&io, &s, ticks(argv[7]), argc > 8 ? id : NULL);
	fclose(f);
	printf("%d\n", res);
	fprintf(stderr, "reads %u writes %u\n", reads, writes);
	return 0;
}

// mboard_host wiiid MAC-HEX: the console ID mboard_wiiid() makes, as hex.
// mboard_host number N...: mboard_wii_number_ok() of each, as 0 or 1.
static int small(int argc, char **argv) {
	uint8_t mac[6], id[8];
	int i;

	if (!strcmp(argv[1], "wiiid") && argc == 3) {
		for (i = 0; i < 6; ++i)
			sscanf(argv[2] + 2 * i, "%2hhx", &mac[i]);
		mboard_wiiid(mac, id);
		for (i = 0; i < 8; ++i)
			printf("%02x", id[i]);
		printf("\n");
		return 0;
	}
	for (i = 2; i < argc; ++i)
		printf("%d\n", mboard_wii_number_ok(strtoull(argv[i], NULL, 10)));
	return 0;
}

// A whole file, for an mboard_msg part.
static void *slurp(const char *path, uint32_t *size) {
	FILE *f = fopen(path, "rb");
	void *p;
	long n;

	if (!f || fseek(f, 0, SEEK_END) || (n = ftell(f)) < 0 || fseek(f, 0, SEEK_SET)) {
		perror(path);
		exit(2);
	}
	p = malloc(n ? (size_t) n : 1);
	if (!p || fread(p, 1, (size_t) n, f) != (size_t) n) {
		perror(path);
		exit(2);
	}
	fclose(f);
	*size = (uint32_t) n;
	return p;
}

static int post(int argc, char **argv) {
	static uint8_t ctl[MBOARD_RECV_CTL_SIZE];
	mboard_env env;
	mboard_msg m;
	mboard_io io;
	FILE *fc, *fm;
	uint32_t size, ctl_size = MBOARD_RECV_CTL_SIZE;
	uint64_t to = 0;
	int res, i, y, mo, d;

	if (argc < 12) {
		fprintf(stderr, "usage: mboard_host post CTL MBX WII-NUMBER DOMAIN APPID GROUP UTC LOCAL "
						"TITLE BODY\n");
		return 2;
	}
	for (i = 12; i < argc; ++i)
		if (!strncmp(argv[i], "to=", 3)) {
			to = strtoull(argv[i] + 3, NULL, 10);
			ctl_size = MBOARD_SEND_CTL_SIZE;
		}
	fc = fopen(argv[2], "r+b");
	fm = fopen(argv[3], "r+b");
	if (!fc || !fm || fread(ctl, 1, ctl_size, fc) != ctl_size) {
		fprintf(stderr, "cannot read %s or %s\n", argv[2], argv[3]);
		return 2;
	}
	memset(&env, 0, sizeof(env));
	env.wii_number = strtoull(argv[4], NULL, 10);
	env.domain = argv[5];
	env.app_id = (uint32_t) strtoul(argv[6], NULL, 16);
	env.group_id = (uint16_t) strtoul(argv[7], NULL, 16);
	env.utc = secs_2000(argv[8]) + 946684800;
	env.local = ticks(argv[9]);
	unhex(argv[10]);
	unhex(argv[11]);
	memset(&m, 0, sizeof(m));
	m.title = argv[10];
	m.body = argv[11];
	for (i = 12; i < argc; ++i) {
		if (!strncmp(argv[i], "face=", 5)) {
			m.face = slurp(argv[i] + 5, &size);
			if (size != MBOARD_FACE_SIZE) {
				fprintf(stderr, "a face is %d bytes\n", MBOARD_FACE_SIZE);
				return 2;
			}
		} else if (!strncmp(argv[i], "jpeg=", 5)) {
			m.jpeg = slurp(argv[i] + 5, &m.jpeg_size);
		} else if (!strncmp(argv[i], "board=", 6)) {
			m.board = slurp(argv[i] + 6, &m.board_size);
		} else if (!strncmp(argv[i], "reply=", 6)) {
			m.reply = atoi(argv[i] + 6);
		} else if (!strncmp(argv[i], "delay=", 6)) {
			m.delay_hours = atoi(argv[i] + 6);
		} else if (!strncmp(argv[i], "isolated=", 9)) {
			env.isolated = atoi(argv[i] + 9);
		} else if (!strncmp(argv[i], "icon=", 5)) {
			m.icon_new = (uint32_t) strtoul(argv[i] + 5, NULL, 16);
		} else if (!strncmp(argv[i], "to=", 3)) {
			/* read above */
		} else if (sscanf(argv[i], "date=%d-%d-%d", &y, &mo, &d) == 3) {
			m.file_year = (uint16_t) y;
			m.file_month = (uint8_t) mo;
			m.file_day = (uint8_t) d;
		} else {
			fprintf(stderr, "unknown option %s\n", argv[i]);
			return 2;
		}
	}
	io.ctx = fm;
	io.read = file_read;
	io.write = file_write;
	res = to ? mboard_send_box(ctl, &io, &env, to, &m) : mboard_post_box(ctl, &io, &env, &m);
	if (res == MBOARD_OK && (fseek(fc, 0, SEEK_SET) || fwrite(ctl, 1, ctl_size, fc) != ctl_size))
		res = MBOARD_E_IO;
	fclose(fc);
	fclose(fm);
	printf("%d\n", res);
	fprintf(stderr, "reads %u writes %u\n", reads, writes);
	return 0;
}

// App messages: mboard_host take CTL MBX CODE-HEX MAX (a receive box). Prints
// the result, then a line per message taken (up to MAX): id, the sender's Wii
// number, the time (seconds since 1970) and the text as hex UTF-8 ("-" for
// none). CTL is written back when the result is > 0.
static int take(int argc, char **argv) {
	static uint8_t ctl[MBOARD_RECV_CTL_SIZE];
	static mboard_app_msg out[8];
	mboard_io io;
	FILE *fc, *fm;
	int res, max, i;
	const char *t;

	if (argc != 6) {
		fprintf(stderr, "usage: mboard_host take CTL MBX CODE-HEX MAX\n");
		return 2;
	}
	fc = fopen(argv[2], "r+b");
	fm = fopen(argv[3], "r+b");
	if (!fc || !fm || fread(ctl, 1, sizeof(ctl), fc) != sizeof(ctl)) {
		fprintf(stderr, "cannot read %s or %s\n", argv[2], argv[3]);
		return 2;
	}
	max = atoi(argv[5]);
	max = max > 8 ? 8 : max;
	io.ctx = fm;
	io.read = file_read;
	io.write = file_write;
	res = mboard_take_box(ctl, &io, (uint32_t) strtoul(argv[4], NULL, 16), max >= 0 ? out : NULL, max);
	if (res > 0 && (fseek(fc, 0, SEEK_SET) || fwrite(ctl, 1, sizeof(ctl), fc) != sizeof(ctl)))
		res = MBOARD_E_IO;
	fclose(fc);
	fclose(fm);
	printf("%d\n", res);
	for (i = 0; i < res && i < max; ++i) {
		printf("%u %016llu %lld ", out[i].id, (unsigned long long) out[i].from, (long long) out[i].utc);
		for (t = out[i].text; *t; ++t)
			printf("%02x", (unsigned char) *t);
		printf("%s\n", out[i].text[0] ? "" : "-");
	}
	return 0;
}

// The daily Mii exchange: mboard_host exchange CTL MBX FL WII-NUMBER DOMAIN UTC LOCAL
// FACE SEED [isolated=1] (a send box's CTL and MBX). Prints the result, the
// seed after it, and the recipients mboard_exchange_to picks from the same seed.
static int exchange(int argc, char **argv) {
	static uint8_t ctl[MBOARD_SEND_CTL_SIZE], fl[MBOARD_FRIENDS_SIZE];
	uint64_t to[MBOARD_EXCHANGE_TO];
	uint32_t size, seed, seed2;
	const uint8_t *face;
	mboard_env env;
	mboard_io io;
	FILE *fc, *fm, *ff;
	int res, n, i;

	if (argc < 11) {
		fprintf(stderr, "usage: mboard_host exchange CTL MBX FL WII-NUMBER DOMAIN UTC LOCAL FACE SEED "
						"[isolated=1]\n");
		return 2;
	}
	fc = fopen(argv[2], "r+b");
	fm = fopen(argv[3], "r+b");
	ff = fopen(argv[4], "rb");
	if (!fc || !fm || !ff || fread(ctl, 1, sizeof(ctl), fc) != sizeof(ctl) ||
			fread(fl, 1, sizeof(fl), ff) != sizeof(fl)) {
		fprintf(stderr, "cannot read %s, %s or %s\n", argv[2], argv[3], argv[4]);
		return 2;
	}
	fclose(ff);
	memset(&env, 0, sizeof(env));
	env.wii_number = strtoull(argv[5], NULL, 10);
	env.domain = argv[6];
	env.app_id = 0x41424344;   // the letter must not use these
	env.group_id = 0x3031;
	env.utc = secs_2000(argv[7]) + 946684800;
	env.local = ticks(argv[8]);
	face = strcmp(argv[9], "-") ? slurp(argv[9], &size) : NULL;
	if (face && size != MBOARD_FACE_SIZE) {
		fprintf(stderr, "a face is %d bytes\n", MBOARD_FACE_SIZE);
		return 2;
	}
	seed = seed2 = (uint32_t) strtoul(argv[10], NULL, 0);
	env.isolated = argc > 11 && !strcmp(argv[11], "isolated=1");
	io.ctx = fm;
	io.read = file_read;
	io.write = file_write;
	res = mboard_exchange_box(ctl, &io, &env, fl, face, &seed);
	if (res == MBOARD_OK && (fseek(fc, 0, SEEK_SET) || fwrite(ctl, 1, sizeof(ctl), fc) != sizeof(ctl)))
		res = MBOARD_E_IO;
	fclose(fc);
	fclose(fm);
	printf("%d\n%u\n", res, seed);
	n = mboard_exchange_to(fl, &seed2, to);
	for (i = 0; i < n; ++i)
		printf("%016llu\n", (unsigned long long) to[i]);
	return 0;
}

// The address book: mboard_host friends FILE list | count | add NUMBER NICK-HEX [MII-ID-HEX]
// | set SLOT NICK-HEX|- [MII-ID-HEX] | remove SLOT. Prints the result, and for
// list one line per contact: slot type confirmed number nick-utf16-hex mii-id-hex,
// and for an e-mail contact (type 2) its address as hex.
static int friends(int argc, char **argv) {
	static uint8_t fl[MBOARD_FRIENDS_SIZE];
	static mboard_friend list[MBOARD_FRIENDS];
	uint16_t nick[MBOARD_NICK_MAX + 1];
	uint8_t id[8];
	int res = 0, n, i, k, nl = 0;
	FILE *f;

	if (argc < 4 || !(f = fopen(argv[2], "r+b")) || fread(fl, 1, sizeof(fl), f) != sizeof(fl)) {
		fprintf(stderr, "usage: mboard_host friends FILE list|add|set|remove ...\n");
		return 2;
	}
	if (argc > 5 && strcmp(argv[5], "-")) {
		unhex(argv[5]);
		nl = mboard_utf16(nick, MBOARD_NICK_MAX + 1, argv[5]);
	}
	if (argc > 6)
		for (i = 0; i < 8; ++i)
			sscanf(argv[6] + 2 * i, "%2hhx", &id[i]);
	if (!strcmp(argv[3], "count")) {   // out NULL: only counted
		printf("%d\n", mboard_book_parse(fl, NULL, 0));
		fclose(f);
		return 0;
	}
	if (!strcmp(argv[3], "list")) {
		n = mboard_book_parse(fl, list, MBOARD_FRIENDS);
		printf("%d\n", n);
		for (i = 0; i < n; ++i) {
			printf("%d %d %d %016llu ", list[i].slot, list[i].type, list[i].confirmed,
				   (unsigned long long) list[i].wii_number);
			for (k = 0; list[i].nick[k]; ++k)
				printf("%04x", list[i].nick[k]);
			printf(" ");
			for (k = 0; k < 8; ++k)
				printf("%02x", list[i].mii_id[k]);
			if (list[i].type == 2) {   // an e-mail address, as hex
				printf(" ");
				for (k = 0; list[i].email[k]; ++k)
					printf("%02x", (unsigned char) list[i].email[k]);
			}
			printf("\n");
		}
		fclose(f);
		return 0;
	}
	if (!strcmp(argv[3], "add") && argc > 5) {
		res = mboard_book_add(fl, strtoull(argv[4], NULL, 10), nick, nl, argc > 6 ? id : NULL);
	} else if (!strcmp(argv[3], "set") && argc > 5) {
		res = mboard_book_set(fl, atoi(argv[4]), strcmp(argv[5], "-") ? nick : NULL, nl,
								 argc > 6 ? id : NULL);
	} else if (!strcmp(argv[3], "remove")) {
		res = mboard_book_remove(fl, atoi(argv[4]));
	} else {
		fprintf(stderr, "unknown friends command %s\n", argv[3]);
		return 2;
	}
	if (res >= 0 && (fseek(f, 0, SEEK_SET) || fwrite(fl, 1, sizeof(fl), f) != sizeof(fl)))
		res = MBOARD_E_IO;
	fclose(f);
	printf("%d\n", res);
	return 0;
}

int main(int argc, char **argv) {
	if (argc > 1 && !strcmp(argv[1], "play"))
		return play(argc, argv);
	if (argc > 1 && !strcmp(argv[1], "post"))
		return post(argc, argv);
	if (argc > 1 && !strcmp(argv[1], "friends"))
		return friends(argc, argv);
	if (argc > 1 && !strcmp(argv[1], "exchange"))
		return exchange(argc, argv);
	if (argc > 1 && !strcmp(argv[1], "take"))
		return take(argc, argv);
	if (argc > 2 && (!strcmp(argv[1], "wiiid") || !strcmp(argv[1], "number")))
		return small(argc, argv);
	if (argc > 2 && !strcmp(argv[1], "strerror")) {
		int i;

		for (i = 2; i < argc; ++i)
			puts(mboard_strerror(atoi(argv[i])));
		return 0;
	}
	fprintf(stderr, "usage: mboard_host play|post|take|friends|exchange|wiiid|number|strerror ...\n");
	return 2;
}
