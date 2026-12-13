/*
 * mboard.h - the Wii Message Board from homebrew (libogc): posts, mail to
 * another Wii, the play history, and the Address Book.
 *
 *   mboard_post(title, text)        a message on this Wii's board
 *   mboard_post_msg(&msg)           the same, with a Mii, a photo, stationery,
 *                                   Reply, a delay or a filing date
 *   mboard_send_msg(number, &msg)   that message to another Wii (the internet)
 *   mboard_log_play(name, id, s)    a line in today's play history (AHBPROT)
 *   mboard_mii(slot, face)          a Mii from this Wii's Mii database
 *   mboard_send_exchange(face, &s)  the Wii Menu's daily Mii exchange letter
 *   msg.icon_new, mboard_app_take   a channel's "New" on the Wii Menu: raise, clear
 *   mboard_friends(out, max)        the Address Book: read, add, change, remove
 *
 * Posting writes into this Wii's WiiConnect24 receive box, as a game's
 * message to its own Wii is delivered (the SDK's loop-back); the Wii Menu
 * files it on the board the next time it starts. It needs the Wii's Wii
 * number (any Wii set up has one), and no internet, no WiiConnect24 service
 * and no AHBPROT. Sending writes into the send box instead and asks KD (IOS's
 * WiiConnect24 service) to upload it now; both Wiis then need a WiiConnect24
 * account that works (WiiLink's, today) and each other in the Address Book.
 * The play history is the Wii Menu's own cdb.vff, so writing it needs
 * AHBPROT (meta.xml <ahb_access/>): the one call that does. Without it
 * mboard_log_play returns MBOARD_E_NO_AHBPROT and touches nothing; no
 * other call needs it.
 *
 * Every call returns a result >= 0 on success or a negative MBOARD_E_* code.
 * A file it does not expect is left alone (MBOARD_E_FORMAT), nothing is
 * deleted to make room (MBOARD_E_FULL), and new data lands before anything
 * that points to it: a post, a send or an Address Book change is all there
 * or not there for a reader. The play history is the exception: it writes
 * today's message into cdb.vff in place, with the FAT last, so an I/O
 * failure part way (MBOARD_E_IO) can leave that one message half written;
 * the FAT never points at unwritten clusters. Call from one thread at a
 * time (mboard keeps static work buffers), with ISFS free to use (mboard
 * calls ISFS_Initialize itself). Every call blocks until its NAND work is
 * done. Pointers passed in are read during the call only; mboard keeps
 * none. Only mboard_send_msg and mboard_send_exchange touch the network
 * (through KD).
 *
 * docs/mboard/README.md has the formats and the proof on a Wii; README.md
 * here the API. Needs nothing beyond libogc. This file and mboard.c are in
 * the public domain: copy them into your project.
 */

#ifndef MBOARD_H
#define MBOARD_H

#define MBOARD_VERSION "2.2.1"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
	MBOARD_OK = 0,         /* done; for mboard_log_play: a new line today */
	MBOARD_COMBINED = 1,   /* mboard_log_play: the title's line today got longer,
	                          or, past 10 titles, the "other" line */
	MBOARD_CREATED = 2,    /* mboard_log_play: today's first line, a new message */
	MBOARD_QUEUED = 3,     /* mboard_send_msg: in the send box; KD would not send it
	                          now, so it goes on WiiConnect24's next round */

	MBOARD_E_IO = -1,      /* a NAND read or write failed part way */
	MBOARD_E_FORMAT = -2,  /* a file is not as expected: nothing was written */
	MBOARD_E_FULL = -3,    /* a mailbox, the Address Book or cdb.vff is full */
	MBOARD_E_MEM = -4,     /* out of memory */
	MBOARD_E_ARG = -5,     /* a bad argument: empty text, a bad ID, Wii number,
	                          nickname, date or slot, or a Mii with no creation ID */
	MBOARD_E_BUSY = -6,    /* WiiConnect24 is using its files now: try again later */
	MBOARD_E_NO_ID = -7,   /* this Wii has no Wii number (nwc24msg.cfg) */
	MBOARD_E_DENIED = -8,  /* IOS refused a file (for cdb.vff: its permission
	                          check could not be lifted) */
	MBOARD_E_TOO_BIG = -9, /* a photo or board data over its limit, or the whole message */
	MBOARD_E_NO_MII = -10, /* mboard_mii(): no Mii in that slot */
	MBOARD_E_NO_AHBPROT = -11, /* mboard_log_play: AHBPROT is closed (meta.xml
	                              <ahb_access/>); nothing was tried */
	MBOARD_E_ISOLATED = -12,   /* mboard_send_exchange: this Wii's Miis do not
	                              mingle (the Mii database's isolation bit) */
	MBOARD_E_NO_FRIENDS = -13, /* mboard_send_exchange: no confirmed Wii in the
	                              Address Book */
};

/* A short English name for any result (0: "done"; an unknown code: "unknown
 * error"). A static string, never NULL. */
const char *mboard_strerror(int result);

/* ---- Posting and sending ---------------------------------------------------- */

/* The longest sender name and text kept, in UTF-16 units; more is cut. */
#define MBOARD_TITLE_MAX 34
#define MBOARD_BODY_MAX 1000

/* A Mii's RFLCharData, as the Wii's Mii database holds it. */
#define MBOARD_FACE_SIZE 74
/* The SDK's NWC24SetMsgAttached() limits. */
#define MBOARD_BOARD_MAX 0x1E000u     /* board data */
#define MBOARD_ATTACH_TOTAL 0x245B0u  /* photo and board data together: less than this */
#define MBOARD_DELAY_MAX 240          /* hours */

/* A message on this Wii's board: title (the sender's name) and body in
 * UTF-8, a '\n' in the body starts a new line; no Reply button. The Wii Menu
 * files it when it next starts. MBOARD_OK, or MBOARD_E_ARG (empty text),
 * MBOARD_E_NO_ID, MBOARD_E_BUSY, MBOARD_E_FULL, MBOARD_E_FORMAT,
 * MBOARD_E_DENIED, MBOARD_E_IO or MBOARD_E_MEM. */
int mboard_post(const char *title_utf8, const char *body_utf8);

typedef struct {
	const char *title;          /* UTF-8: the sender's name */
	const char *body;           /* UTF-8; '\n' starts a new line */
	const uint8_t *face;        /* a Mii, MBOARD_FACE_SIZE bytes, shown as the icon; or NULL */
	const void *jpeg;           /* a photo, a JPEG (the Wii Menu converts it); or NULL */
	uint32_t jpeg_size;
	const void *board;          /* board data, a U8 archive (application/x-wii-msgboard):
	                               stationery (tools/msgboard/stationery.py) and/or a
	                               chjump.bin, a button that opens a channel; or NULL */
	uint32_t board_size;
	int reply;                  /* nonzero: a Reply button */
	int delay_hours;            /* 0, or hold it back this long before it shows (1-240) */
	uint16_t file_year;         /* 0, or the date it is filed under: 2000-2035, */
	uint8_t file_month, file_day;  /* month 1-12 */
	uint32_t icon_new;          /* 0, or a title code (a title ID's low 32 bits, e.g.
	                               0x4c554c5a "LULZ"): an app message instead of a
	                               letter, which makes that channel's icon say "New"
	                               on the Wii Menu until the app takes it
	                               (mboard_app_take). 0x80000000 is MBOARD_E_ARG. */
} mboard_msg;

/* A message on this Wii's board, with everything in msg (title and body are
 * required). With msg->icon_new it is an app message instead: the Wii Menu
 * does not file it on the board, it makes the icon_new channel blink "New"
 * (docs/mboard/README.md, "A channel's New"). Results as mboard_post's,
 * and MBOARD_E_TOO_BIG. */
int mboard_post_msg(const mboard_msg *msg);

/* The same message to another Wii, by its 16-digit Wii number. MBOARD_OK when
 * KD took the upload request, MBOARD_QUEUED when it waits for KD's next round.
 * The other Wii files it when it next fetches mail, if each Wii has the other
 * in its Address Book. The Mii goes as the Wii Menu sends one: not a
 * favourite, and "don't mingle" when this Wii's Miis do not mingle. With
 * msg->icon_new, an app message with the header X-Wii-IconNew (whether the
 * other Wii's KD turns that into "New" is untested). */
int mboard_send_msg(uint64_t to_wii_number, const mboard_msg *msg);

/* ---- A channel's "New": app messages --------------------------------------- */

#define MBOARD_TEXT_MAX (3 * MBOARD_BODY_MAX)  /* UTF-8 bytes of a taken text */

typedef struct {
	uint32_t id;                     /* its id in the receive box */
	uint64_t from;                   /* the sender's Wii number */
	int64_t utc;                     /* sent, seconds since 1970-01-01 UTC (whole minutes) */
	char text[MBOARD_TEXT_MAX + 1];  /* UTF-8, NUL-terminated, '\n' between lines; cut
	                                    at MBOARD_TEXT_MAX; "" when the file is gone or
	                                    its text is in a form not decoded */
} mboard_app_msg;

/* Takes this Wii's receive-box app messages (app or app-hidden type) whose
 * icon_new is code, oldest first: each one's text into out (up to max of
 * them; out NULL or max 0: none), then deletes it, as the SDK's
 * NWC24DeleteMsg() does. code 0: the running title's own code (ES), as a
 * channel clears its own "New". Returns how many it deleted, all of them,
 * also past max. A message the Wii Menu cannot read either (its flags or LED
 * word, NWC24iIsMsgObjReadable()) stays. The Wii Menu shows "New" until it
 * next starts. MBOARD_E_BUSY when KD will not let go of the mailbox. */
int mboard_app_take(uint32_t code, mboard_app_msg *out, int max);

/* 1 when a Wii number passes the Wii Menu's check (NWC24CheckUserId): a
 * mistyped one fails it. mboard_send_msg and mboard_friend_add refuse one
 * that fails (MBOARD_E_ARG). */
int mboard_wii_number_ok(uint64_t wii_number);

/* Slot 0-99 of this Wii's Mii database (/shared2/menu/FaceLib/RFL_DB.dat)
 * into face, for mboard_msg.face or a contact's Mii. MBOARD_OK,
 * MBOARD_E_NO_MII for an empty slot, MBOARD_E_ARG for a bad slot or a NULL
 * face, MBOARD_E_FORMAT when the database cannot be read as one, or a NAND
 * error (MBOARD_E_DENIED, MBOARD_E_IO). */
int mboard_mii(int slot, uint8_t face[MBOARD_FACE_SIZE]);

/* The Wii Menu's daily Mii exchange letter (makeNWC24MsgforExchange_): one
 * message of the Menu's own type, application ID "HACA", no text, with face
 * (from sdk/mii's mii_exchange_pick) as its Mii, sent not favourite and not
 * local-only, to every confirmed Wii in the Address Book, or to 8 of them
 * picked by the Menu's shuffle when there are more. seed: the random chain
 * mii_exchange_pick used, carried on (NULL: start one from the clock).
 * >= 0 (MBOARD_OK or MBOARD_QUEUED): the letter is in the send box; only
 * then record the exchange (mii_exchange_sent, mii_db_save).
 * MBOARD_E_ISOLATED, MBOARD_E_NO_FRIENDS: nothing was written. */
#define MBOARD_EXCHANGE_TO 8
#define MBOARD_EXCHANGE_APP_ID 0x48414341u  /* "HACA" */
int mboard_send_exchange(const uint8_t face[MBOARD_FACE_SIZE], uint32_t *seed);

/* ---- The play history ---------------------------------------------------------- */

/* A line in today's "Today's Play History", ending now, as the Wii Menu logs a
 * disc. name: UTF-8, on two lines of up to 21 UTF-16 units as the Wii Menu
 * shows a title's name (mboard_play_name). id: 1-6 ASCII letters or digits
 * that tell titles apart (a disc's game ID, a channel's four letters); lines
 * with the same name and ID on one day are added together. Needs AHBPROT:
 * IOS's NAND permission check is lifted for the write and put back.
 * MBOARD_E_NO_AHBPROT without it. seconds: the session's length, shown as
 * 1 minute to 23:59. Returns MBOARD_OK (a new line), MBOARD_COMBINED or
 * MBOARD_CREATED (see the results above); MBOARD_E_ARG for an empty name or
 * a bad id, MBOARD_E_IO when neither cdbwiiid.dat nor the MAC gives the
 * console ID. The Homebrew Channel's own play log is this writer. */
int mboard_log_play(const char *name_utf8, const char *id, uint32_t seconds);

/* ---- The Address Book ------------------------------------------------------------
 * /shared2/wc24/nwc24fl.bin, the Wii Menu's Address Book (docs/mboard/README.md,
 * "The Address Book"). Each call pauses KD around the file, as KD reads and
 * writes it too. */

#define MBOARD_FRIENDS 100
#define MBOARD_FRIENDS_SIZE 32864u
#define MBOARD_NICK_MAX 10        /* UTF-16 units: the Wii Menu wants a NUL within 11 */

typedef struct {
	int slot;                    /* 0-99 */
	int type;                    /* 1: a Wii, 2: an e-mail address */
	int confirmed;               /* both Wiis have registered each other */
	uint64_t wii_number;         /* type 1 */
	char email[64];              /* type 2, cut at 63 bytes */
	uint16_t nick[MBOARD_NICK_MAX + 1];  /* UTF-16, NUL-terminated */
	uint8_t mii_id[8];           /* the contact's Mii, as its creation ID; 0 for none */
} mboard_friend;

/* Every contact into out, up to max, in slot order; returns how many. out
 * NULL: only counts them (max is not used). MBOARD_E_BUSY when KD will not
 * pause, MBOARD_E_FORMAT for a file not as expected, or a NAND error. The
 * calls below fail the same ways. */
int mboard_friends(mboard_friend *out, int max);
/* Adds a Wii as the Wii Menu does: pending until both Wiis have registered
 * each other (KD sends the registration). nick: UTF-8, 1-10 UTF-16 units;
 * mii: a Mii (MBOARD_FACE_SIZE bytes) to show for it, or NULL. Returns the
 * slot, MBOARD_E_FULL, or MBOARD_E_ARG (a number already there, or bad, or
 * a Mii with no creation ID). */
int mboard_friend_add(uint64_t wii_number, const char *nick_utf8, const uint8_t *mii);
/* A contact's nickname and Mii (either NULL: keep it). The address cannot
 * change: remove the contact and add it again. Returns the slot, or
 * MBOARD_E_ARG (an empty or bad slot, a bad nickname, a Mii with no
 * creation ID). */
int mboard_friend_set(int slot, const char *nick_utf8, const uint8_t *mii);
/* Removes the contact in slot: MBOARD_OK, or MBOARD_E_ARG for an empty or
 * bad slot. */
int mboard_friend_remove(int slot);

/* ---- The cores, on any storage ----------------------------------------------------
 * The calls above read the console's settings and clock, open the files
 * through IOS, and call these. tests/host/mboard_host runs them on PC images.
 * Define MBOARD_NO_OGC to build mboard.c without libogc: then only these
 * exist (the Homebrew Channel builds it so, for its play log). */

/* UTF-8 to UTF-16, at most max units; a bad sequence becomes U+FFFD, and a
 * character that needs a surrogate pair with one unit left ends the text
 * there (never half a pair). Returns the units written. */
int mboard_utf16(uint16_t *out, int max, const char *utf8);

/* Ticks: 60,750,000 a second since 2000-01-01, local time (libogc's gettime()). */
#define MBOARD_TICKS_PER_SEC 60750000ull

/* A file the cores read and write: len bytes at byte offset off. Each
 * returns 0 when all of them moved; anything else is a failure, and the
 * core stops with MBOARD_E_IO. ctx is passed back as given. */
typedef struct {
	void *ctx;
	int (*read)(void *ctx, uint32_t off, void *buf, uint32_t len);
	int (*write)(void *ctx, uint32_t off, const void *buf, uint32_t len);
} mboard_io;

typedef struct {
	uint64_t wii_number;     /* nwc24msg.cfg: the Wii's own mail ID */
	const char *domain;      /* nwc24msg.cfg: "@rc24.xyz" (WiiLink), "@wii.com" */
	uint32_t app_id;         /* the posting title, its four letters */
	uint16_t group_id;       /* its maker code */
	int64_t utc;             /* seconds since 1970-01-01, UTC */
	uint64_t local;          /* MBOARD_TICKS_PER_SEC ticks, for file times */
	int isolated;            /* the Mii database's isolation bit (mingling off):
	                            a Mii sent to another Wii goes as "don't mingle" */
} mboard_env;

#define MBOARD_RECV_CTL_SIZE 0x8000u
#define MBOARD_SEND_CTL_SIZE 0x4000u

/* ctl: the whole wc24recv.ctl, updated in place (the caller writes it back
 * when the result is MBOARD_OK); mbx: wc24recv.mbx. */
int mboard_post_box(uint8_t *ctl, const mboard_io *mbx, const mboard_env *env,
					const mboard_msg *msg);

/* ctl: the whole wc24send.ctl (MBOARD_SEND_CTL_SIZE), mbx: wc24send.mbx; to:
 * another Wii's number (this Wii's own is MBOARD_E_ARG: post that instead; so
 * is one that fails mboard_wii_number_ok). A face is sent as mboard_send_msg
 * sends it, with env->isolated. */
int mboard_send_box(uint8_t *ctl, const mboard_io *mbx, const mboard_env *env, uint64_t to,
					const mboard_msg *msg);

/* mboard_app_take's core: ctl the whole wc24recv.ctl, updated in place (the
 * caller writes it back when the result is > 0), mbx wc24recv.mbx. code: a
 * title code, not 0 or 0x80000000 (MBOARD_E_ARG). */
int mboard_take_box(uint8_t *ctl, const mboard_io *mbx, uint32_t code, mboard_app_msg *out, int max);

/* A title's name in the play history: two lines of MBOARD_PLAY_LINE units,
 * each NUL-padded, the second shown only when it has text. */
#define MBOARD_PLAY_LINE 21
#define MBOARD_PLAY_NAME (2 * MBOARD_PLAY_LINE)

typedef struct {
	uint16_t name[MBOARD_PLAY_NAME];  /* UTF-16: line 1 in 0-20, line 2 in 21-41 */
	char id[6];         /* ASCII, NUL-padded */
	uint64_t start, end;  /* MBOARD_TICKS_PER_SEC ticks, local time; start <= end */
} mboard_session;

/* UTF-8 to a play-history name: a '\n' starts line 2; without one, a name
 * longer than a line goes on into line 2. Each line is cut at 21 units (never
 * in half a surrogate pair). Returns the units kept: 0 for an empty name. */
int mboard_play_name(uint16_t name[MBOARD_PLAY_NAME], const char *utf8);

/* The console's 8-byte ID that heads every cdb.vff message, as the Wii Menu
 * makes data/nocopy/cdbwiiid.dat (its first 8 bytes) from the wireless MAC.
 * mboard_log_play reads the file and falls back on this, as the Wii Menu does. */
void mboard_wiiid(const uint8_t mac[6], uint8_t wiiid[8]);

/* Writes the session s into cdb, the Wii Menu's cdb.vff; now: the time
 * written into the file, in ticks. wiiid: the console's 8-byte ID (the
 * first 8 bytes of cdbwiiid.dat, or mboard_wiiid), for a new message; NULL
 * is MBOARD_E_ARG, as is s->end before s->start. Results as
 * mboard_log_play's (MBOARD_OK, MBOARD_COMBINED, MBOARD_CREATED). */
int mboard_play_vff(const mboard_io *cdb, const mboard_session *s, uint64_t now,
					const uint8_t *wiiid);

/* fl: the whole nwc24fl.bin (MBOARD_FRIENDS_SIZE bytes), changed in place; the
 * caller writes it back when the result is >= 0. Results as the calls above;
 * mii_id: a Mii's creation ID (8 bytes, RFLCharData 0x18), or NULL.
 * mboard_book_parse's out NULL only counts, as mboard_friends'. */
int mboard_book_parse(const uint8_t *fl, mboard_friend *out, int max);
int mboard_book_add(uint8_t *fl, uint64_t wii_number, const uint16_t *nick, int nick_len,
					const uint8_t *mii_id);
int mboard_book_set(uint8_t *fl, int slot, const uint16_t *nick, int nick_len,
					const uint8_t *mii_id);
int mboard_book_remove(uint8_t *fl, int slot);

/* The exchange's recipients from fl (nwc24fl.bin): the Wii numbers of every
 * confirmed Wii in slot order, or 8 of them shuffled with *seed (carried on)
 * when there are more. Returns how many (0-8). */
int mboard_exchange_to(const uint8_t *fl, uint32_t *seed, uint64_t to[MBOARD_EXCHANGE_TO]);
/* The exchange letter into the send box (ctl and mbx as mboard_send_box),
 * to mboard_exchange_to's recipients; env's app_id and group_id are not used
 * (the letter is the Wii Menu's: "HACA", group 1), env->isolated refuses it. */
int mboard_exchange_box(uint8_t *ctl, const mboard_io *mbx, const mboard_env *env,
						const uint8_t *fl, const uint8_t face[MBOARD_FACE_SIZE], uint32_t *seed);

#ifdef __cplusplus
}
#endif

#endif
